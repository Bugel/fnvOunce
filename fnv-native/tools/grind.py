#!/usr/bin/env python3
"""The auto-port grinder over UNPORTED functions: for each target, synthesize the LP64 slot, fill it from the
candidate sources (the rewriter, then the local model), and grade every candidate with the generated differential
oracle (tools/difforacle.py). Bit-exact or rejected; a function the oracle cannot fully capture is excluded, never
passed.

Slot synthesis, fail-closed:
- free functions and static methods only (a method needs its class in the port: a layout decision, not ours);
- every parameter and the return type are scalars of fixed size, or classes the port has decided (include/fnv),
  by value, reference or pointer.
The slot (declaration in include/fnv/autoport_slots.h, placeholder definition carrying its `// @fnv` address in
src/autoport_slots.cpp) lives only in a scratch copy of the port. Passing candidates are written to
data/grind/<address>.cpp for the porting session to place; the port tree is not touched.

usage: python3 -I tools/grind.py --targets FILE.json|0xADDR,... [--sources rewriter,ai] [--json OUT]
  ai: FNV_AI_ENABLE=1 FNV_AI_BASE_URL=... FNV_AI_KEY=... (and --ai-probe for the model id); FNV_AI_TIMEOUT caps it
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import autoport    # noqa: E402
import difforacle  # noqa: E402

SCRATCH = os.path.join(ROOT, "build", "grind", "p%d" % os.getpid())   # per process: several grinders may run
GRADE = None                                               # set in main: the oracle every candidate is graded by
GRADE_REFERENCE = "lifted"
LOCK, WANT = os.path.expanduser("~/.cpu-heavy.lock"), os.path.expanduser("~/.cpu-heavy.want")
SELF_LOCK = False


class cpu_turn:
    """The shared CPU lock (run/bench/heavy.sh's protocol: announce in .want, flock .lock, wait out a fable_3 run),
    held only around CPU-heavy steps; model calls run without it. A no-op unless --self-lock."""
    def __enter__(self):
        if not SELF_LOCK:
            return self
        import fcntl
        import subprocess
        open(WANT, "w").write(f"fnv grind {int(time.time())}\n")
        self.fd = os.open(LOCK, os.O_RDWR | os.O_CREAT, 0o644)
        fcntl.flock(self.fd, fcntl.LOCK_EX)
        while subprocess.run(["pgrep", "-x", "fable_3"], capture_output=True).returncode == 0:
            time.sleep(10)
        return self

    def __exit__(self, *exc):
        if SELF_LOCK:
            import fcntl
            fcntl.flock(self.fd, fcntl.LOCK_UN)
            os.close(self.fd)
            try:
                os.remove(WANT)
            except OSError:
                pass
        return False
OUT = os.path.join(ROOT, "data", "grind")


def decided_classes():
    out = set()
    for f in os.listdir(os.path.join(ROOT, "include", "fnv")):
        if f.endswith(".h"):
            out |= set(re.findall(r"^\s*(?:class|struct)\s+(?:alignas\([^)]*\)\s+)?([A-Za-z_]\w+)\s*(?::[^;{]*)?(?:\{|$)",
                                  open(os.path.join(ROOT, "include", "fnv", f)).read(), re.M))
    return out


def port_type(qt, decided):
    """The LP64 spelling of a decomp parameter/return type, or (None, reason)."""
    k = difforacle.classify(qt)
    if k[0] is None:
        return None, k[1]
    if k[0] == "void":
        return "void", None
    const = "const " if re.search(r"\bconst\b", qt) else ""
    suffix = {"val": "", "ref": "&", "ptr": "*"}[k[2]]
    if k[0] == "scalar":
        return f"{const}{k[1]}{suffix}", None
    name = k[1].split("::")[-1]
    if name not in decided:
        return None, f"type {k[1]} is not decided in the port"
    return f"{const}fnv::{name}{suffix}", None


def synthesize_from_symbol(addr, units, decided):
    """The slot from the exact MSVC symbol (units.json): what the lifted oracle needs; the decomp need not compile."""
    import liftoracle
    if addr not in units.at:
        return None, ["not in units.json"]
    unit, sym = units.at[addr]
    a, why = liftoracle.abi(sym)
    if not a:
        return None, [why]
    if a["method"]:
        return None, ["a method of " + a["qname"].rsplit("::", 1)[0] + ": its class is not in the port"]
    if "::" in a["qname"]:
        return None, ["a static method or namespaced function: naming it in the port is the porting session's call"]
    name = a["qname"]
    if not re.fullmatch(r"[A-Za-z_]\w*", name):
        return None, ["not a plain function name: " + name]
    rt, bad = port_type(a["ret"] or "void", decided)
    if bad:
        return None, ["return: " + bad]
    ps = []
    for i, qt in enumerate(a["params"]):
        t, bad = port_type(qt, decided)
        if bad:
            return None, [f"parameter {i}: {bad}"]
        ps.append(f"{t} a{i}")
    return (name, f"{rt} {name}({', '.join(ps)})", {"unit": unit}), None


def synthesize(addr, units, decided):
    """(declaration name, port signature text, decomp side) or (None, reasons)."""
    if GRADE_REFERENCE == "lifted":
        return synthesize_from_symbol(addr, units, decided)
    d, why = difforacle.decomp_side(addr, units)
    if d is None:
        return None, why
    if why:
        return None, why
    if d["cls"]:
        return None, ["a method of " + d["cls"] + ": its class is not in the port"]
    if d["fn"]["kind"] == "CXXMethodDecl":
        return None, ["a static method: naming it in the port is a decision for the porting session"]
    rt, bad = port_type(d["ret"] or "void", decided)
    if bad:
        return None, ["return: " + bad]
    ps = []
    for i, qt in enumerate(d["params"]):
        t, bad = port_type(qt, decided)
        if bad:
            return None, [f"parameter {i}: {bad}"]
        ps.append(f"{t} a{i}")
    name = d["simple"]
    if not re.fullmatch(r"[A-Za-z_]\w*", name):
        return None, ["not a plain function name: " + name]
    return (name, f"{rt} {name}({', '.join(ps)})", d), None


def scratch_with_slot(addr, sig, body):
    """A scratch copy of the port with the slot added; returns (root, slot) where slot = (rel, i, j)."""
    root = os.path.join(SCRATCH, "%08x" % addr)
    shutil.rmtree(root, ignore_errors=True)
    for sub in ("src", "include", "tests"):
        shutil.copytree(os.path.join(ROOT, sub), os.path.join(root, sub), ignore=shutil.ignore_patterns("lifted", "*.o"))
    hdrs = sorted(f for f in os.listdir(os.path.join(root, "include", "fnv")) if f.endswith(".h") and f != "jobs.h")
    open(os.path.join(root, "include", "fnv", "autoport_slots.h"), "w").write(
        "// generated by tools/grind.py (scratch only)\n#pragma once\n" +
        "".join(f'#include "{h}"\n' for h in hdrs) + f"namespace fnv {{\n{sig};\n}}\n")
    pre = '// generated by tools/grind.py (scratch only)\n#include "fnv/autoport_slots.h"\n\nnamespace fnv {\n\n'
    defn = f"// 0x{addr:08x}\n{sig}\n{{\n{body}\n}}"
    open(os.path.join(root, "src", "autoport_slots.cpp"), "w").write(pre + defn + "\n\n}  // namespace fnv\n")
    i = pre.count("\n")
    return root, ("src/autoport_slots.cpp", i, i + defn.count("\n") + 1)


def with_root(root):
    """Point autoport's slot helpers at a scratch port."""
    autoport.ROOT = root
    autoport.PORT_FILES = sorted([os.path.join("src", f) for f in os.listdir(os.path.join(root, "src"))
                                  if f.endswith((".cpp", ".h"))] +
                                 [os.path.join("include", "fnv", f) for f in os.listdir(os.path.join(root, "include", "fnv"))])


def splice(root, slot, text):
    rel, i, j = slot
    p = os.path.join(root, rel)
    lines = open(p).read().split("\n")
    lines[i:j] = text.split("\n")
    open(p, "w").write("\n".join(lines))


def x87_text(root, slot):
    """The slot's definition after tools/x87eval.py (iterated to a fixed point), or None if it cannot run."""
    import x87eval
    rel, i, j = slot
    path = os.path.join(root, rel)
    data = open(path, "rb").read()
    lines = data.split(b"\n")
    lo = sum(len(l) + 1 for l in lines[:i])
    hi = lo + len(b"\n".join(lines[i:j]))
    args = ["-std=c++20", "-I" + os.path.join(root, "include")]
    for _ in range(4):
        cur = open(path, "rb").read()
        new = x87eval.transform(path, lo, hi, args)
        if new is None:
            return None
        nb = new.encode("utf-8")
        if nb == cur[lo:hi]:
            break
        open(path, "wb").write(cur[:lo] + nb + cur[hi:])
        hi = lo + len(nb)
    return open(path, "rb").read()[lo:hi].decode("utf-8", "replace")


def mutation_gate(addr, sig, text, base, units, vectors, limit=12):
    """Kill check for a passing candidate: each single-point mutant must fail (or be equivalent: byte-identical
    port output). Returns {"mutants", "killed", "equivalent", "survivors", "no_compile"}."""
    import difforacle_validate as v
    ops = v.MUTATIONS + [(r"\b0\b", "1"), (r"\b1\b", "2"), (r"return true", "return false"),
                         (r"return false", "return true"), (r"\b(\d+)\b", r"(\1+1)")]
    head, brace, body = text.partition("{")
    ms, seen = [], set()
    for pat, rep in ops:
        for m in list(re.finditer(pat, body))[:2]:
            mt = head + brace + body[:m.start()] + re.sub(pat, rep, body[m.start():m.end()]) + body[m.end():]
            if mt != text and mt not in seen:
                seen.add(mt)
                ms.append((f"{pat}->{rep}@{m.start()}", mt))
    ms = ms[:limit] + [m for m in v.composition_mutants(text) if m[1] not in seen]
    out = {"mutants": len(ms), "killed": 0, "equivalent": 0, "no_compile": 0, "survivors": []}
    if not ms:
        out["survivors"] = ["no mutable operator or constant: the gate cannot test this candidate"]
        return out
    for desc, mt in ms:
        root, slot = scratch_with_slot(addr, sig, "    __builtin_trap();")
        splice(root, slot, f"// 0x{addr:08x}\n" + mt if "0x%08x" % addr not in mt.lower() else mt)
        g = GRADE(addr, units, root, vectors)
        cc = g.get("caveat_check") or {}
        # accepted by the oracle: a clean pass, or a NaN-only difference meeting guards (a) and (b) of the caveat rule
        acceptable = g["verdict"] in ("pass", "pass_nan_caveat") or (
            g["verdict"] == "manual_nan" and (cc.get("a_b") == "hold" or (cc.get("a") == "hold" and cc.get("b") == "hold")))
        if any("does not compile" in r for r in g.get("reasons", [])):
            out["no_compile"] += 1
        elif g.get("lp64_sha1") and g.get("lp64_sha1") == base.get("lp64_sha1"):
            out["equivalent"] += 1                         # byte-identical port output: the same behaviour
        elif acceptable:
            out["survivors"].append(desc + " (" + g["verdict"] + ")")
        else:
            out["killed"] += 1
    if out["killed"] == 0:
        out["survivors"].append("no mutant was killed: the gate proves nothing for this candidate")
    return out


_LIFTED = None


def small_leaf(addr, max_lines):
    """A target sized for the model: its lifted body is at most max_lines lines and calls nothing."""
    global _LIFTED
    import liftoracle
    if _LIFTED is None:
        _LIFTED = liftoracle.Lifted()
    k, t = _LIFTED.body(addr)
    if not t:
        return False
    body = t.split("\n", 3)[-1]
    return len(t.split("\n")) <= max_lines and not re.search(r"\bf_[0-9a-f]{8}\(s\)|RCALL|FNV_DISPATCH|CALLI|fnv_call", body)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--targets", required=True)
    ap.add_argument("--sources", default="rewriter,ai")
    ap.add_argument("--json")
    ap.add_argument("--ai-probe", action="store_true")
    ap.add_argument("--vectors", type=int, default=2048)
    ap.add_argument("--reference", choices=["lifted", "decomp"], default="lifted",
                    help="the oracle: the recomp's lifted code (default, the deployment target) or the decomp rebuild")
    ap.add_argument("--self-lock", action="store_true", help="take the shared CPU lock per step, not per run")
    ap.add_argument("--ai-max-lines", type=int, default=0,
                    help="ask the model only for small leaves: lifted body at most this many lines and no call-out "
                         "(0 = any size; the 2026-11-30 experiment, the user's option (b))")
    a = ap.parse_args()
    global SELF_LOCK, GRADE, GRADE_REFERENCE
    SELF_LOCK = a.self_lock
    GRADE_REFERENCE = a.reference
    if a.reference == "lifted":
        # the recomp's lifted code: the deployment target (tools/liftoracle.py)
        import liftoracle
        lifted = liftoracle.Lifted()
        liftoracle.write_rdata()
        GRADE = lambda addr, units, root, vectors: liftoracle.grade(addr, units, lifted, root, vectors)
    else:
        GRADE = lambda addr, units, root, vectors: difforacle.grade(addr, units, root, vectors)
    if a.targets.endswith(".json"):
        addrs = [int(x, 16) for x in json.load(open(a.targets))]
    else:
        addrs = [int(x, 16) for x in a.targets.split(",")]
    # keep src/grind (the placed, verified auto-ports) current with the merged results of earlier runs
    subprocess.run([sys.executable, "-I", os.path.join(HERE, "place_grind.py")], capture_output=True)
    units = difforacle.Units()
    difforacle.EXE_DATA = difforacle.Exe()
    decided = decided_classes()
    ledger = json.load(open(os.path.join(ROOT, "data", "ledger.json")))["functions"]
    os.makedirs(OUT, exist_ok=True)
    import rewrite_lp64
    results = {}
    for addr in addrs:
        A = "0x%08x" % addr
        rec = {"name": ledger.get(A, {}).get("name"), "attempts": [], "verdict": None, "reference": GRADE_REFERENCE}
        results[A] = rec
        with cpu_turn():
            syn, why = synthesize(addr, units, decided)
        if not syn:
            rec.update(verdict="no_slot", reasons=why)
            print(f"{A} {str(rec['name'])[:44]:44} no_slot   {'; '.join(why)[:110]}", flush=True)
            continue
        name, sig, d = syn
        rec["signature"] = sig
        root, slot = scratch_with_slot(addr, sig, "    __builtin_trap();")
        with_root(root)
        env = rewrite_lp64.Context(difforacle.DECOMP, root)
        where = difforacle.fnv_index().get(addr, [])
        if not where:
            rec.update(verdict="no_slot", reasons=["no @fnv definition for the rewriter"])
            continue
        dfile = os.path.relpath(where[0], os.path.join(difforacle.DECOMP, "src"))
        fn = {"address": A, "name": name, "decomp_file": dfile, "hand_label": ledger.get(A, {}).get("effort", "")}
        ctx = {"slot": slot, "env": env, "ai_probe": a.ai_probe}
        for s in a.sources.split(","):
            t0 = time.monotonic()
            if s == "ai" and a.ai_max_lines and not small_leaf(addr, a.ai_max_lines):
                rec["attempts"].append({"source": s, "verdict": "skipped", "notes": [f"ai: not a small leaf (> {a.ai_max_lines} lifted lines or a call-out)"]})
                continue
            if s == "ai":
                text, notes = autoport.SOURCES[s](fn, ctx)    # a model call: no CPU lock held while waiting
            else:
                with cpu_turn():
                    text, notes = autoport.SOURCES[s](fn, ctx)
            att = {"source": s, "notes": notes, "seconds": round(time.monotonic() - t0, 1)}
            if text is None:
                att["verdict"] = "no_candidate"
            else:
                att["sha1"] = hashlib.sha1(text.encode()).hexdigest()[:12]
                cand_root, _ = scratch_with_slot(addr, sig, "    __builtin_trap();")
                spliced = f"// 0x{addr:08x}\n" + text if A not in text.lower() else text
                splice(cand_root, slot, spliced)
                if GRADE_REFERENCE == "lifted":
                    # the recomp's float model: evaluate in double, round at stores (tools/x87eval.py); the transformed
                    # text is what is graded, gated and kept
                    xt = x87_text(cand_root, (slot[0], slot[1], slot[1] + len(spliced.split("\n"))))
                    if xt is not None and xt != text:
                        att["x87eval"] = True
                        text = xt
                        cand_root, _ = scratch_with_slot(addr, sig, "    __builtin_trap();")
                        splice(cand_root, slot, text)
                with cpu_turn():
                    g = GRADE(addr, units, cand_root, a.vectors)
                att.update(verdict=g["verdict"], reasons=g["reasons"][:3], diff_kind=g.get("diff_kind"),
                           ftz_modes=g.get("ftz_modes"))
                if g["verdict"] == "manual_nan" and GRADE_REFERENCE == "lifted":
                    # the user's float bar (2026-11-28): tame-exact, NaN-payload-only, and the mutation gate admits
                    # nothing; then the remaining guards decide (tools/liftoracle.py classify_caveat)
                    with cpu_turn():
                        mg = mutation_gate(addr, sig, text, g, units, a.vectors)
                    att["mutation_gate"] = mg
                    import liftoracle
                    liftoracle.classify_caveat(addr, g, mutant_result="hold" if not mg["survivors"] else
                                               f"{len(mg['survivors'])} mutants admitted: {mg['survivors'][:3]}")
                    att.update(verdict=g["verdict"], reasons=g["reasons"][:3], caveat_check=g.get("caveat_check"))
                    if g["verdict"] == "pass_nan_caveat":
                        open(os.path.join(OUT, A + ".cpp"), "w").write(
                            f"// {A} {rec['name']}: auto-ported by tools/grind.py ({s}), pass_nan_caveat against the "
                            f"lifted code ({a.vectors} vectors; NaN payload bits only)\n// slot: {sig}\n" + text + "\n")
                if g["verdict"] == "pass":
                    # required gate (no hand oracle for unported code): the oracle must also kill every mutant of
                    # the candidate whose behaviour differs from the candidate's (equal output = equivalent)
                    with cpu_turn():
                        mg = mutation_gate(addr, sig, text, g, units, a.vectors)
                    att["mutation_gate"] = mg
                    if mg["survivors"]:
                        att["verdict"] = "unverified"
                        att["reasons"] = [f"mutation gate: {len(mg['survivors'])} mutants survive: {mg['survivors'][:3]}"]
                if att["verdict"] == "pass":
                    open(os.path.join(OUT, A + ".cpp"), "w").write(
                        f"// {A} {rec['name']}: auto-ported by tools/grind.py ({s}), passes tools/difforacle.py "
                        f"bit for bit ({a.vectors} vectors, modes {g.get('ftz_modes')})\n// slot: {sig}\n" + text + "\n")
            modes = (g.get("modes") or {}) if text is not None else {}
            ftz_only = (modes.get("default", {}).get("verdict") == "pass"
                        and modes.get("ftz", {}).get("verdict") not in (None, "pass"))
            if att["verdict"] == "fail" and (ftz_only or any("SetThreadFtz" in r for r in att.get("reasons", []))):
                att["verdict"] = "blocked_ftz"   # right in default mode, not flushed in FTZ mode: the FTZ policy, not the code
            rec["attempts"].append(att)
            if att["verdict"] in ("pass", "pass_nan_caveat", "excluded", "unverified", "blocked_ftz"):
                break                                      # excluded: the oracle cannot judge it, by any source
        real = [x for x in rec["attempts"] if x["verdict"] != "skipped"]
        last = real[-1]["verdict"] if real else "no_candidate"
        passed = next((x["source"] for x in rec["attempts"] if x["verdict"] == "pass"), None)
        caveat = next((x["source"] for x in rec["attempts"] if x["verdict"] == "pass_nan_caveat"), None)
        rec["verdict"] = "pass:" + passed if passed else ("pass_nan_caveat:" + caveat if caveat else last)
        print(f"{A} {str(rec['name'])[:44]:44} {rec['verdict']:12} " +
              " | ".join(f"{x['source']}={x['verdict']}" for x in rec["attempts"]), flush=True)
    if a.json:
        json.dump(results, open(a.json, "w"), indent=1, sort_keys=True)
    shutil.rmtree(SCRATCH, ignore_errors=True)


if __name__ == "__main__":
    main()
