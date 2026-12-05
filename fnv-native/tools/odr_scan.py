#!/usr/bin/env python3
"""Count class/struct names defined (with a body) in more than one file of the decomp: each unit may re-declare a
partial view of a class, which a single native link (one layout per class) cannot accept.
Usage: python3 -I tools/odr_scan.py <fnv_decomp root>"""
import os, re, sys, json
from collections import defaultdict
sys.path.insert(0, os.path.dirname(__file__))
from pattern_scan import strip_comments_and_strings
root = sys.argv[1]
DEF = re.compile(r"^\s*(?:template\s*<[^>]*>\s*)?(?:class|struct|union)\s+(?:__declspec\([^)]*\)\s*)?([A-Za-z_]\w*)\s*(?:final\s*)?(?::[^;{]*)?\{", re.M)
HERE = re.compile(r"pdb: (?:class|struct) (\w+), size (0x[0-9a-f]+) \(here (0x[0-9a-f]+)\)")
defs = defaultdict(set); here = []
for base in ("src", "include"):
    for dp, _, fns in os.walk(os.path.join(root, base)):
        for fn in fns:
            if not fn.endswith((".cpp", ".h", ".inl", ".c")): continue
            p = os.path.join(dp, fn); raw = open(p, encoding="utf-8", errors="replace").read()
            here += HERE.findall(raw)
            code = strip_comments_and_strings(raw)
            for m in DEF.finditer(code):
                defs[m.group(1)].add(os.path.relpath(p, root))
multi = {k: v for k, v in defs.items() if len(v) > 1}
inc_names = {k for k, v in defs.items() if any(x.startswith("include/") for x in v)}
print("distinct class/struct names with a body:", len(defs))
print("names defined in >1 file:", len(multi), " total redefinitions:", sum(len(v) - 1 for v in multi.values()))
print("  of which also defined in include/ (shared header exists, units re-declare anyway):", len(set(multi) & inc_names))
top = sorted(multi.items(), key=lambda kv: -len(kv[1]))[:25]
for k, v in top: print(f"  {len(v):5}  {k}")
partial = [h for h in here if h[1] != h[2]]
print("'pdb: size X (here Y)' notes:", len(here), " with a local size differing from the real one:", len(partial))
json.dump({"names": len(defs), "multi": len(multi), "redefs": sum(len(v)-1 for v in multi.values()),
           "multi_with_include": len(set(multi) & inc_names), "here_notes": len(here), "partial_layouts": len(partial),
           "top": [(k, len(v)) for k, v in top]}, open(os.path.join(os.path.dirname(__file__), "..", "data", "odr_counts.json"), "w"), indent=1)
