#!/usr/bin/env python3
"""pass_nan_caveat for guest-layout results (data/guest/results.json), under the user's bar of 2026-11-28.

A manual_nan result is granted when every guard holds mechanically:
  (a) the tame half is bit-exact (tame_diff 0, no value diff);
  (b) every difference is NaN against NaN on a float leaf (the verdict manual_nan itself);
  (c) the mutation gate killed >= 1, admitted none and left no survivor (equivalent-by-construction mutants are not
      generated; a mutant equal to the base in value is equivalent);
  (d) the bit-view census finds no reader of the function's float types (difforacle.census_consumers), and no direct
      caller views the result as integer bits (difforacle.bitview_consumers, the callee matched by every decomp name).
Results that fail only (d) are listed for review by reading the callers (a reviewed caveat is written by hand, as for
the earlier ones in caveats.md); nothing is granted on a failed guard.
usage: python3 -I tools/guest_caveats.py [--apply]
"""
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import difforacle as do                                    # noqa: E402

RESULTS = os.path.join(ROOT, "data", "guest", "results.json")


def types_of(sym):
    t = do.undname(sym) or ""
    names = set(re.findall(r"\b([A-Za-z_]\w*)\s*(?:const\s*)?[*&]", t))
    m = re.match(r"^(?:.*?\s)?([\w:]+)::\w+\(", t)
    if m:
        names.add(m.group(1).split("::")[-1])
    names.discard("void")
    return sorted(names | {"float"})


def main():
    apply = "--apply" in sys.argv
    res = json.load(open(RESULTS))
    units = do.Units()
    do._UNITS_FOR_BITVIEW.append(units)
    granted, review = [], []
    for a, r in sorted(res.items()):
        if r.get("verdict") != "manual_nan":
            continue
        st = r.get("stats") or next((m["stats"] for m in r.get("models", []) if m.get("verdict") == "manual_nan"), {})
        g = r.get("gate") or {}
        why = []
        if st.get("tame_diff") or st.get("diff"):
            why.append("(a) value or tame differences")
        if not g.get("killed") or g.get("survivors") or g.get("admitted"):
            why.append(f"(c) gate killed {g.get('killed')}, admitted {g.get('admitted')}, survivors {g.get('survivors')}")
        if why:
            review.append((a, r.get("name"), why))
            continue
        sym = (units.at.get(int(a, 16)) or (None, None))[1]
        ty = types_of(sym) if sym else ["float"]
        cen = do.census_consumers(ty, r.get("name", ""), int(a, 16))
        callers = do.bitview_consumers(int(a, 16))
        if cen or callers:
            review.append((a, r.get("name"), [f"(d) census {cen}" if cen else "", f"(d) callers {callers}" if callers else ""]))
            continue
        text = ("pass_nan_caveat against the recomp's lifted code (tools/guestoracle.py, guest layout), under the user's "
                f"bar of 2026-11-28, all guards mechanical (tools/guest_caveats.py): (a) tame half bit-exact "
                f"({st.get('exact')} exact of 2048); (b) {st.get('nan')} vectors differ only NaN against NaN on float "
                f"leaves; (c) mutation gate {g.get('killed')} of {g.get('mutants')} killed, 0 admitted, 0 survivors; "
                f"(d) census over {', '.join(ty)} clear, no direct caller views the result as integer bits.")
        granted.append((a, r.get("name")))
        if apply:
            r["verdict"] = "pass_nan_caveat"
            r["caveat"] = text
            r["granted"] = "2026-11-28"
    if apply:
        json.dump(res, open(RESULTS, "w"), indent=1, sort_keys=True)
    print(f"granted {len(granted)}{'' if apply else ' (dry run: --apply to write)'}:")
    for a, n in granted:
        print("  ", a, n)
    print(f"review {len(review)}:")
    for a, n, w in review:
        print("  ", a, n, "; ".join(x for x in w if x))


if __name__ == "__main__":
    main()
