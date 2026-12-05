#!/usr/bin/env python3
"""Per-path symbolic x87 (tools/symx87.py) for a lifted body with branches: enumerates the paths through its control flow
(conditional and plain gotos, labels; a path ends at RETURN; a loop back-edge ends the path, so a loop shows one trip),
and for each path prints the branch decisions (the asm of each jump, taken or not) and symx87's stores along that path.
usage: python3 -I tools/symx87_paths.py <lifted body .txt> <rdata.bin> [max paths, default 24]
"""
import re
import subprocess
import sys
import os

HERE = os.path.dirname(os.path.abspath(__file__))
src, rdata = sys.argv[1], sys.argv[2]
cap = int(sys.argv[3]) if len(sys.argv) > 3 else 24
lines = open(src).read().split("\n")
label = {}
for i, l in enumerate(lines, 1):
    m = re.match(r"^\s*(L_[0-9a-f]+):", l)
    if m:
        label[m.group(1)] = i
paths = []


def walk(i, path, dec):
    if len(paths) >= cap:
        return
    while i <= len(lines):
        if i in path:                                      # a back-edge: one trip of the loop is enough
            paths.append((path, dec + [f"(loop back-edge to line {i}: path cut)"]))
            return
        path = path + [i]
        st = lines[i - 1].split("  //")[0].strip()
        asm = lines[i - 1].split("//")[-1].strip() if "//" in lines[i - 1] else ""
        if "RETURN(" in st or "fnv_trap(" in st:
            paths.append((path, dec))
            return
        m = re.match(r"^if \((.*)\) goto (L_[0-9a-f]+);", st)
        if m:
            walk(label[m.group(2)], path, dec + [f"line {i}: {asm} -> TAKEN"])
            dec = dec + [f"line {i}: {asm} -> not taken"]
            i += 1
            continue
        m = re.match(r"^goto (L_[0-9a-f]+);", st)
        if m:
            i = label[m.group(1)]
            continue
        i += 1
    paths.append((path, dec))


walk(1, [], [])
print(f"{len(paths)} path(s){' (capped)' if len(paths) >= cap else ''}")
for k, (path, dec) in enumerate(paths, 1):
    rng, a = [], None
    for ln in path:
        if a is None:
            a = b = ln
        elif ln == b + 1:
            b = ln
        else:
            rng.append(f"{a}-{b}")
            a = b = ln
    if a is not None:
        rng.append(f"{a}-{b}")
    r = subprocess.run([sys.executable, "-I", os.path.join(HERE, "symx87.py"), src, ",".join(rng), rdata],
                       capture_output=True, text=True)
    print(f"\n### path {k}: lines {','.join(rng)}")
    for d in dec:
        print("  - " + d)
    print(r.stdout.rstrip())
    un = [l for l in r.stderr.split("\n") if l.startswith("UNHANDLED")]
    if un:
        print(f"  ({len(un)} statements not modelled on this path; e.g. {un[0][10:90]})")
