#!/usr/bin/env python3
"""Curate a batch of guest-layout hand-port targets for a porting session, and claim them.

Picks from the codegen's refusals in data/guest/results.json (tools/guestoracle.py already tried them) the leaves a hand
port can take: lifted body present, no call-out (no f_XXXXXXXX(s), RCALL, FNV_DISPATCH), no .data/.bss global, not
claimed (data/guest/hand_claims.json), not in the grinder's results (data/grind/results.json), not a constructor or a
void-pointer interface. Order: the x87/SSE-heavy ones first (higher value), then by size.
Writes one markdown file per batch: per target the interface the oracle will use (conv, result, regions), the decomp's
fields, the codegen's refusal reason, the decomp C, the lifted listing, and per-path symx87 (tools/symx87_paths.py) for
x87 bodies. Claims every target it writes (claimed_by = the batch name).

usage: python3 -I tools/hand_batch.py <out.md> <batch name> [count, default 15] [--x87-first|--small-first]
"""
import json
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import difforacle as do                                    # noqa: E402
import guestgen as gg                                      # noqa: E402
import liftoracle as lo                                    # noqa: E402

BAD = ("CXXConstructorDecl", "CXXDestructorDecl", "a void pointer parameter", "definition not in the clang AST",
       "not in units.json", "no symbol")
CLAIMS = os.path.join(ROOT, "data", "guest", "hand_claims.json")
RDATA = os.path.join(ROOT, "build", "liftoracle", "rdata.bin")
HELD = {"0x00a7fdd0"}        # NiBound::Update: the held manual_nan floor (NiBound's union fails caveat guard (d))


def candidates(order):
    G = json.load(open(os.path.join(ROOT, "data", "guest", "results.json")))
    cl = json.load(open(CLAIMS)) if os.path.isfile(CLAIMS) else {"addresses": []}
    C = set(cl["addresses"])
    gp = os.path.join(ROOT, "data", "grind", "results.json")
    grind = json.load(open(gp)) if os.path.isfile(gp) else {}
    L = lo.Lifted()
    rows = []
    for a, x in G.items():
        if x.get("verdict") != "refused" or a in C or a in grind or x.get("origin") == "hand" or a in HELD:
            continue
        why = (x.get("reasons") or [""])[0]
        if any(why.startswith(b) for b in BAD):
            continue
        k, t = L.body(int(a, 16))
        if not t:
            continue
        body = t.split("\n", 3)[-1]
        if any(0x01183000 <= int(h, 16) < 0x02000000 for h in re.findall(r"\b0x([0-9a-f]{7,8})u\b", t)):
            continue
        if re.search(r"\bf_[0-9a-f]{8}\(s\)|RCALL|FNV_DISPATCH|CALLI|fnv_call", body):
            continue
        n = len(t.split("\n"))
        heavy = bool(re.search(r"x87_\d|xmm", t)) and n >= 25
        rows.append(((0 if heavy else 1) if order == "x87" else 0, n, a, t, why))
    rows.sort()
    return rows


def interface(a, units, text):
    unit, sym = units.at[a]
    ab, why = lo.abi(sym)
    rec = {"conv": ab and ab["conv"], "qname": ab and ab["qname"], "unit": unit}
    gg.HAND_TOLERATE = True
    try:
        g = gg.generate(a, units, text, "x87", body=False)
        rec.update(rhost=g["rhost"], regions=[(w, s, len(l)) for w, s, l in g["regions"]], cls=g["cls"])
        fn, srcb, Ly, info = gg.unit_ast(a, units)
        r = Ly.get(g["cls"]) if g["cls"] else None
        rec["fields"] = {n: hex(v[0]) for n, v in ((r or {}).get("fields") or {}).items()}
    except gg.Refuse as e:
        rec["iface_refused"] = str(e)
    finally:
        gg.HAND_TOLERATE = False
    src = open(os.path.join(do.DECOMP, unit), errors="replace").read()
    i = src.find("// @fnv 0x%08x" % a)
    b = src[i:i + 2500] if i >= 0 else ""
    j = b.find("// @fnv", 10)
    rec["decomp"] = (b[:j] if j > 0 else b).strip()
    return rec


def main():
    out, name = sys.argv[1], sys.argv[2]
    count = int(sys.argv[3]) if len(sys.argv) > 3 and sys.argv[3].isdigit() else 15
    order = "small" if "--small-first" in sys.argv else "x87"
    rows = candidates(order)[:count]
    units = do.Units()
    tmp = os.path.join(ROOT, "build", "hand_batch")
    os.makedirs(tmp, exist_ok=True)
    o = [f"# Guest-layout hand-port {name} ({len(rows)} targets) — curated by engine-port (tools/hand_batch.py)\n",
         "Rules as in batches 1-4. Each port goes in src/guest/hand_<yours>.cpp after `// @fnv 0xADDR [hints]`, signature",
         "(fnvg::Mem m, [self,] params...) in the exe's order; float result as double (ST0); hkBool via hidden pointer",
         "(return the value); plain bool as uint8_t. Hints on the @fnv line: size=/floats=/ptrs=/ints= (self layout),",
         "ret=x87|int|void, args=i,f,r0xNN[:p|:f|:i] (the exe's real parameters), regs=stack|ecx|edx|eax per parameter.",
         "The lifted listing is ground truth; symx87 per path is attached to the x87/SSE bodies. All targets are claimed",
         f"for {name}; hand finished files to engine-port, who runs the oracle.\n"]
    claims = []
    for _, n, a, t, why in rows:
        x = interface(int(a, 16), units, t)
        claims.append(a)
        model = "sse" if "xmm" in t and not re.search(r"x87_\d", t) else "x87"
        o.append(f"## {a}  {x.get('qname')}\n- {x.get('conv')}, decomp result `{x.get('rhost')}`, FP model **{model}**; "
                 f"regions (what, bytes, leaves): {x.get('regions')}"
                 f"{'; interface: ' + x['iface_refused'] if x.get('iface_refused') else ''}")
        if x.get("fields"):
            o.append("- self `%s` decomp fields: %s" % (x.get("cls"), ", ".join(f"{k}@{v}" for k, v in
                                                                                 list(x["fields"].items())[:30])))
        o.append(f"- codegen refused: {why}")
        o.append("```cpp\n" + x["decomp"][:1500] + "\n```")
        if re.search(r"x87_\d", t):
            p = os.path.join(tmp, a[2:] + ".txt")
            open(p, "w").write(t)
            r = subprocess.run([sys.executable, "-I", os.path.join(HERE, "symx87_paths.py"), p, RDATA, "12"],
                               capture_output=True, text=True)
            o.append("<details><summary>symx87 per path</summary>\n\n```\n" + r.stdout.strip() + "\n```\n</details>\n")
        o.append("<details><summary>lifted f_%s (%d lines)</summary>\n\n```cpp\n%s\n```\n</details>\n"
                 % (a[2:], n, t.strip()))
    open(out, "w").write("\n".join(o))
    cl = json.load(open(CLAIMS)) if os.path.isfile(CLAIMS) else {"addresses": []}
    cl["addresses"] = sorted(set(cl["addresses"]) | set(claims))
    cl.setdefault("batches", {})[name] = claims
    json.dump(cl, open(CLAIMS, "w"), indent=1)
    print(f"{out}: {len(claims)} targets claimed for {name}")


if __name__ == "__main__":
    main()
