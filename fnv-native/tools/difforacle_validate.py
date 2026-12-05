#!/usr/bin/env python3
"""Validate tools/difforacle.py against the hand-written standalone oracle (make vectors), per function:
- the port as it is: the generator's verdict next to the hand oracle's;
- planted single-point mutants of the port's definition: the generator must reject every mutant that changes
  behaviour. Any mutant it passes is listed for manual inspection (it may be equivalent).

usage: python3 -I tools/difforacle_validate.py [--targets sample|0xADDR,...] [--mutants N] [--json OUT]
"""
import argparse
import json
import os
import re
import shutil
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import autoport    # noqa: E402
import difforacle  # noqa: E402

SCRATCH = os.path.join(ROOT, "build", "dovalidate")

# (pattern, replacement): one occurrence per mutant, in the body only
MUTATIONS = [
    (r" \+ ", " - "), (r" - ", " + "), (r" \* ", " + "), (r" / ", " * "),
    (r" < ", " <= "), (r" <= ", " < "), (r" > ", " >= "), (r" >= ", " > "),
    (r" == ", " != "), (r" != ", " == "), (r"&&", "||"), (r"\|\|", "&&"),
    (r"\.x\b", ".y"), (r"\.y\b", ".z"), (r"\[0\]", "[1]"), (r"\[1\]", "[2]"),
    (r"return 1;", "return 0;"), (r"return 2;", "return 1;"), (r"\b1\.0f\b", "1.0000001f"), (r"\b0\.5f?\b", "0.25f"),
    (r"!\(", "("),
    (r"= (\w)", r"= -\1"), (r"\bm_fRadius\b", "m_kCenter.x"),
]


def composition_mutants(text):
    """Mutants of composition: bodies made of calls and operators on objects, where the operator/constant mutants
    find nothing to change (a vacuous battery). For non-commuting operands each is non-equivalent:
    - which rotation axis a Make*Rotation call builds; the angle argument swapped with another float parameter;
    - a product chain re-ordered or re-associated; a factor dropped;
    - a Make*Rotation statement dropped."""
    head, brace, body = text.partition("{")
    params = re.findall(r"\bfloat\s+(\w+)", head)
    out = []
    for m in re.finditer(r"Make([XYZ])Rotation\(", body):
        nxt = {"X": "Y", "Y": "Z", "Z": "X"}[m.group(1)]
        out.append((f"axis {m.group(1)}->{nxt}@{m.start()}", head + brace + body[:m.start() + 4] + nxt + body[m.start() + 5:]))
    for m in re.finditer(r"(Make[XYZ]Rotation\()(\w+)\)", body):
        for q in params:
            if q != m.group(2):
                out.append((f"arg {m.group(2)}->{q}@{m.start()}", head + brace + body[:m.start(2)] + q + body[m.end(2):]))
                break
    for m in re.finditer(r"\b(\w+)\s*\*\s*\(\s*(\w+)\s*\*\s*(\w+)\s*\)", body):
        a, b, c = m.groups()
        for desc, rep in ((f"swap {a}*({b}*{c})", f"({b} * {c}) * {a}"), (f"reassociate", f"({a} * {b}) * {c}"),
                          (f"inner swap", f"{a} * ({c} * {b})"), (f"drop {a}", f"({b} * {c})")):
            out.append((desc + f"@{m.start()}", head + brace + body[:m.start()] + rep + body[m.end():]))
    for m in re.finditer(r"^[ \t]*\w+\.Make[XYZ]Rotation\([^;]*\);[ \t]*\n", body, re.M):
        out.append((f"drop call@{m.start()}", head + brace + body[:m.start()] + body[m.end():]))
    return out


def mutants(text, limit):
    head, brace, body = text.partition("{")
    out = []
    for pat, rep in MUTATIONS:
        for m in list(re.finditer(pat, body))[:2]:
            out.append((f"{pat!r}->{rep!r}@{m.start()}", head + brace + body[:m.start()] + re.sub(pat, rep, body[m.start():m.end()]) + body[m.end():]))
    comp = composition_mutants(text)
    return out[:max(0, limit - len(comp))] + comp if comp else out[:limit]


def scratch_root(tag, slot, text):
    d = os.path.join(SCRATCH, tag)
    shutil.rmtree(d, ignore_errors=True)
    for sub in ("src", "include", "tests"):
        shutil.copytree(os.path.join(ROOT, sub), os.path.join(d, sub),
                        ignore=shutil.ignore_patterns("lifted", "*.o"))
    if slot is not None:
        rel, i, j = slot
        p = os.path.join(d, rel)
        lines = open(p).read().split("\n")
        lines[i:j] = text.split("\n")
        open(p, "w").write("\n".join(lines))
    return d


def main():
    global ROOT
    ap = argparse.ArgumentParser()
    ap.add_argument("--targets", default="sample")
    ap.add_argument("--mutants", type=int, default=10)
    ap.add_argument("--vectors", type=int, default=2048)
    ap.add_argument("--json")
    ap.add_argument("--reference", choices=["decomp", "lifted"], default="decomp",
                    help="lifted: grade against the recomp's lifted code (tools/liftoracle.py)")
    ap.add_argument("--port-root", default=ROOT, help="the port tree to mutate (default: this one)")
    ap.add_argument("--ftz", choices=["auto", "off"], default="auto",
                    help="off: grade the default MXCSR mode only (an experiment; acceptance still needs auto)")
    ap.add_argument("--record", action="store_true", help="write the caveat rule's mutant evidence, data/difforacle_mutants.json")
    a = ap.parse_args()
    if a.targets == "sample":
        import csv
        rows = list(csv.DictReader(open(os.path.join(ROOT, "docs", "effort_input.csv"))))
        addrs = [int(r["address"], 16) for r in rows]
    else:
        addrs = [int(x, 16) for x in a.targets.split(",")]
    units = difforacle.Units()
    difforacle.EXE_DATA = difforacle.Exe()
    ref = autoport.oracle_ref()                            # the hand oracle's reference, from this tree
    if a.port_root != ROOT:
        import grind
        ROOT = a.port_root
        grind.with_root(ROOT)
    lifted = None
    if a.reference == "lifted":
        import liftoracle
        lifted = liftoracle.Lifted()
        liftoracle.write_rdata()

    def GRADE(addr, root, vectors, ftz=None):
        if lifted is not None:
            return liftoracle.grade(addr, units, lifted, root, vectors)
        return difforacle.grade(addr, units, root, vectors, ftz=ftz)
    report = {}
    for addr in addrs:
        A = "0x%08x" % addr
        FTZ = None if a.ftz == "auto" else False
        base = GRADE(addr, ROOT, a.vectors, ftz=FTZ)
        rec = {"name": base.get("decomp"), "generator": base["verdict"], "reasons": base["reasons"]}
        report[A] = rec
        if base["verdict"] not in ("pass", "fail", "manual_nan", "pass_nan_caveat"):
            print(f"{A} {str(rec['name'])[:36]:36} {base['verdict']}", flush=True)
            continue
        slot = autoport.port_slot(A, "")
        if not slot:
            rec["mutants"] = "no slot"
            continue
        text = autoport.slot_text(slot)
        rec["hand_oracle"] = autoport.build_and_compare(None, "", "dov_base", ref)["result"]
        rec["base_diff_kind"] = base.get("diff_kind")
        rec["base_nan_select"] = base.get("nan_select")
        rec["mutants"] = []
        for k, (desc, mt) in enumerate(mutants(text, a.mutants)):
            root = scratch_root("m", slot, mt)
            g = GRADE(addr, root, a.vectors, ftz=FTZ)
            h = autoport.build_and_compare(slot, mt, "dov_m", ref)["result"]
            # killed by the generator: it compiles and differs beyond what the unmutated port already differs in
            killed = g["verdict"] == "fail" and (g.get("diff_tame", 0) > 0 or g.get("diff_kind") == "value"
                                                or base["verdict"] == "pass")
            # admitted by the caveat rule: it would pass under (a)+(b) and it does something the port does not
            cc = g.get("caveat_check") or {}
            caveat_ok = cc.get("a_b") == "hold" or (cc.get("a") == "hold" and cc.get("b") == "hold")
            admit = ((g["verdict"] == "pass" or (g["verdict"] in ("manual_nan", "pass_nan_caveat") and caveat_ok))
                     and g.get("lp64_sha1") != base.get("lp64_sha1"))
            rec["mutants"].append({"mutation": desc, "generator": g["verdict"], "diff_kind": g.get("diff_kind"),
                                   "nan_select": g.get("nan_select"), "caveat_admits": admit,
                                   "equivalent": g.get("lp64_sha1") == base.get("lp64_sha1"),
                                   "diff_tame": g.get("diff_tame"), "killed": killed, "hand_oracle": h,
                                   "reasons": g["reasons"][:2]})
        ms = rec["mutants"]
        comp = [m for m in ms if not any("does not compile" in r for r in m["reasons"])]
        surv = [m for m in comp if not m["killed"]]
        print(f"{A} {str(rec['name'])[:36]:36} {base['verdict']:5} ({base.get('diff_kind') or ''}) hand={rec['hand_oracle']}"
              f" mutants: {len(ms)} ({len(comp)} compile), generator kills {len(comp) - len(surv)}, "
              f"hand oracle kills {sum(1 for m in comp if m['hand_oracle'] != 'pass')}", flush=True)
        for m in surv:
            print(f"    SURVIVED {m['mutation']}  generator={m['generator']} hand={m['hand_oracle']}", flush=True)
    if a.json:
        json.dump(report, open(a.json, "w"), indent=1, sort_keys=True)
    if a.record:
        p = os.path.join(ROOT, "data", "liftoracle_mutants.json" if a.reference == "lifted" else "difforacle_mutants.json")
        ev = json.load(open(p)) if os.path.isfile(p) else {}
        for A, rec in report.items():
            ms = [m for m in (rec.get("mutants") or []) if isinstance(m, dict)]
            if ms:
                comp = [m for m in ms if not any("does not compile" in x for x in m.get("reasons", []))]
                ev[A] = {"mutants": len(ms), "compiling": len(comp),
                         "killed": sum(1 for m in comp if m["generator"] == "fail"),
                         "admitted": sum(1 for m in ms if m["caveat_admits"]),
                         "equivalent": sum(1 for m in ms if m["equivalent"]),
                         "admitted_list": [m["mutation"] for m in ms if m["caveat_admits"]]}
        json.dump(ev, open(p, "w"), indent=1, sort_keys=True)
    shutil.rmtree(SCRATCH, ignore_errors=True)
    shutil.rmtree(os.path.join(ROOT, "build", "autoport"), ignore_errors=True)


if __name__ == "__main__":
    main()
