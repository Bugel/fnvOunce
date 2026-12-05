#!/usr/bin/env python3
"""Generate hook adapters for verified guest-layout HAND ports (src/guest/hand_*.cpp), so they replace the lifted
originals in the hooked build (docs/PORT_PLAN.md §3). For each target address it emits, into hook/hook_guest_ported.cpp:
  - a forward declaration of the hand function (fnvg::hand::<name>, exact source signature),
  - the MSVC-ABI adapter tools/guestoracle.py adapter() produces (self/regs/stack args, sret, ret kind, esp pop),
    routed to call the hand function instead of g_<addr>,
  - FNV_HOOK(addr, name) and the f_<addr>(FnvCpu&) entry (native_on -> lifted fallback fo_<addr>, else native).
Only clean-verified ports are emitted (verdict==pass, mutation gate killed with no survivors), matching place_guest.py.
Prints the source files to add to tools/switch2/Makefile PORT and tools/hooks.py ENGINE.

usage: python3 -I tools/gen_hand_hooks.py <addr|file-stem> ...   (e.g. hand_b36_me hand_b37_me hand_b38_me cd54d0 ...)
       addresses already hooked elsewhere (deab10) are skipped automatically.
"""
import glob
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import guestoracle as go  # noqa: E402

RESULTS = os.path.join(ROOT, "data", "guest", "results.json")
OUT = os.path.join(ROOT, "hook", "hook_guest_ported.cpp")
RECOMP = os.path.join(ROOT, "..", "fnv-web-recomp", "out", "recomp")
ALREADY = {0x00deab10}   # hooked by a dedicated adapter already (hook_trianglesect.cpp)


def recomp_functions():
    """addresses defined as void f_XXXXXXXX(FnvCpu& s_) in the recomp shards (only these can be overlaid/hooked)."""
    present = set()
    rx = re.compile(r"\bvoid f_([0-9a-f]{8})\(FnvCpu& s_\)")
    for f in glob.glob(os.path.join(RECOMP, "recomp_*.cpp")):
        present.update(int(a, 16) for a in rx.findall(open(f).read()))
    return present


def source_index():
    """addr -> (file_rel, name, ret, params) parsed from each @fnv's following definition."""
    idx = {}
    defre = re.compile(r"\n\s*([A-Za-z_][\w:<>\*&]*)\s+([A-Za-z_]\w*)\s*\(([^{};]*?\bfnvg::Mem\b[^{};]*?)\)\s*\{", re.S)
    fnvre = re.compile(r"//\s*@fnv\s+0x([0-9a-fA-F]{8})")
    for f in sorted(glob.glob(os.path.join(ROOT, "src", "guest", "hand_*.cpp"))):
        text = open(f).read()
        hits = list(fnvre.finditer(text))
        for i, m in enumerate(hits):
            addr = int(m.group(1), 16)
            end = hits[i + 1].start() if i + 1 < len(hits) else len(text)
            d = defre.search(text, m.end(), end)
            if not d:
                continue
            ret, name, params = d.group(1), d.group(2), " ".join(d.group(3).split())
            idx[addr] = (os.path.relpath(f, ROOT), name, ret, params)
    return idx


def gdict(e, params):
    # cls (this-pointer in ecx) is decided by the SOURCE signature, not results.json metadata: a noself port
    # (cdecl-declared-as-method) or an explicit-sret port has no `self` first parameter even if the pdb says method.
    sd = e.get("self_declared") or {}
    after_mem = [p.strip() for p in params.split(",")][1:]        # params after fnvg::Mem m
    cls = bool(after_mem) and after_mem[0].startswith("fnvg::gaddr self")
    return {"cls": cls, "pk": e["pk"], "argregs": sd.get("regs"),
            "ret_kind": e["ret_kind"], "sret": e.get("sret"), "ret_size": e["ret_size"]}


def call_argc(ad, name):
    """number of arguments in the generated `fnvg::hand::<name>(...)` call (incl. m), or -1 if absent."""
    i = ad.find(f"fnvg::hand::{name}(")
    if i < 0:
        return -1
    j = ad.index("(", i)
    depth, k = 0, j
    for k in range(j, len(ad)):
        if ad[k] == "(":
            depth += 1
        elif ad[k] == ")":
            depth -= 1
            if depth == 0:
                break
    inner = ad[j + 1:k].strip()
    return 0 if not inner else inner.count(",") + 1


def main():
    sel = sys.argv[1:]
    if not sel:
        print(__doc__)
        return
    res = json.load(open(RESULTS))
    by_addr = {}
    for k, e in res.items():
        by_addr[int(k, 16)] = e
    idx = source_index()
    present = recomp_functions()

    want = set()
    if "all" in sel:                                           # every hand port that has a source definition
        want.update(idx)
    for s in sel:
        if re.fullmatch(r"[0-9a-fA-F]{6,8}", s):
            want.add(int(s, 16) & 0xffffffff | 0x00000000)
    # file-stem selectors: every @fnv addr whose source file stem matches
    stems = {s for s in sel if s != "all" and not re.fullmatch(r"[0-9a-fA-F]{6,8}", s)}
    for addr, (frel, *_ ) in idx.items():
        if os.path.splitext(os.path.basename(frel))[0] in stems:
            want.add(addr)

    picked, skipped, files = [], [], set()
    for addr in sorted(want):
        if addr in ALREADY:
            skipped.append((addr, "already hooked"))
            continue
        e = by_addr.get(addr)
        if not e or e.get("origin") != "hand":
            skipped.append((addr, "not a hand port in results"))
            continue
        g = e.get("gate") or {}
        if not (e.get("verdict") == "pass" and g.get("killed") and not g.get("survivors")):
            skipped.append((addr, "not clean-verified (parked/caveat)"))
            continue
        if addr not in idx:
            skipped.append((addr, "no source definition found"))
            continue
        if addr not in present:
            skipped.append((addr, "not a recomp function (inlined/absent) — would be undefined fo_"))
            continue
        picked.append(addr)
        files.add(idx[addr][0])

    # emit
    chunks = []
    decls = []
    emitted = []
    for addr in picked:
        e = by_addr[addr]
        frel, name, ret, params = idx[addr]
        ad, _ = go.adapter(addr, gdict(e, params), 0, e["conv"])
        ad = ad.replace("static void n_%d(FnvCpu& s)" % 0, "static void n_%08x(FnvCpu& s)" % addr)
        ad = ad.replace("g_%08x_0(" % addr, f"fnvg::hand::{name}(")
        want_argc = len([p for p in params.split(",") if p.strip()])   # incl. fnvg::Mem m
        got = call_argc(ad, name)
        if got != want_argc:                                           # metadata/source ABI mismatch — don't risk it
            skipped.append((addr, f"adapter arg-count {got} != source {want_argc} (sret/self/regs mismatch)"))
            continue
        decls.append(f"{ret} {name}({params});")
        emitted.append(addr)
        nm = (e.get("name") or name).replace('"', "'")
        chunks.append(
            f'// {addr:#010x} {nm}  [{frel}]\n'
            f'void fo_{addr:08x}(FnvCpu& s);\n'
            f'FNV_HOOK({addr:08x}, "{nm}");\n'
            f'{ad}'
            f'void f_{addr:08x}(FnvCpu& s_)\n{{\n'
            f'    FNV_ENTER(0x{addr:08x}u);\n    FnvCpu& s = s_;\n'
            f'    if (!fnvhook::native_on(fnv_hook_{addr:08x})) fo_{addr:08x}(s); else n_{addr:08x}(s);\n'
            f'    FNV_PROF_LEAVE();\n}}\n')

    body = ('// GENERATED by tools/gen_hand_hooks.py; do not edit. Hook adapters for verified guest-layout hand ports:\n'
            '// each FNV_HOOK replaces the lifted original (renamed fo_ by the overlay) with fnvg::hand\'s native code.\n'
            '// ABI marshalling is tools/guestoracle.py adapter() output, routed to the hand symbol. Fallback: fo_ (lifted).\n'
            '#include "fnv_hook.h"\n#include <string.h>\n\n'
            'namespace fnvg { namespace hand {\n' + "\n".join(decls) + '\n} }  // namespace fnvg::hand\n\n'
            + "\n".join(chunks))
    open(OUT, "w").write(body)
    efiles = sorted({idx[a][0] for a in emitted})

    print(f"generated {OUT}: {len(emitted)} hooks ({len(skipped)} skipped)")
    from collections import Counter
    for why, c in Counter(w for _, w in skipped).most_common():
        print(f"  {c:4d} skipped: {why}")
    print(f"\nhand source files with a hook: {len(efiles)}")


if __name__ == "__main__":
    main()
