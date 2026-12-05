#!/usr/bin/env python3
"""Compare two vector outputs line by line; report per test name how many lines differ and the max ULP distance.
Exit 1 on any difference. Usage: compare.py reference.txt candidate.txt"""
import struct
import sys
from collections import defaultdict


def ulp(a, b):
    def key(u):
        return u if u < 0x80000000 else 0x80000000 - u
    return abs(key(a) - key(b))


ref = open(sys.argv[1]).read().splitlines()
cand = open(sys.argv[2]).read().splitlines()
if len(ref) != len(cand):
    print(f"line count differs: {len(ref)} vs {len(cand)}")
total = defaultdict(int)
bad = defaultdict(int)
worst = defaultdict(int)
example = {}
for r, c in zip(ref, cand):
    name = r.split(" ", 1)[0]
    total[name] += 1
    if r != c:
        bad[name] += 1
        rw, cw = r.split(":", 1)[1].split(), c.split(":", 1)[1].split()
        d = max((ulp(int(x, 16), int(y, 16)) for x, y in zip(rw, cw)), default=0)
        worst[name] = max(worst[name], d)
        example.setdefault(name, (r[:160], c[:160]))
for name in total:
    status = "ok" if not bad[name] else f"DIFF {bad[name]}/{total[name]} (max {worst[name]} ulp/units)"
    print(f"  {name:16} {total[name]:5} lines  {status}")
for name, (r, c) in example.items():
    print(f"first diff in {name}:\n  ref  {r}\n  cand {c}")
n_bad = sum(bad.values())
print(f"{sum(total.values())} lines, {n_bad} differ")
sys.exit(1 if n_bad or len(ref) != len(cand) else 0)
