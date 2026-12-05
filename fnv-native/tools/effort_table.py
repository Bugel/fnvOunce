#!/usr/bin/env python3
"""Per-function effort for the sample port: decomp body lines (from fnv_decomp), port lines, lines changed, categories.
Usage: python3 -I tools/effort_table.py <fnv_decomp root> docs/effort_input.csv > docs/EFFORT.md"""
import csv
import difflib
import glob
import os
import re
import sys

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "tests", "oracle"))
root, inp = sys.argv[1], sys.argv[2]
here = os.path.join(os.path.dirname(__file__), "..")
port_files = glob.glob(os.path.join(here, "src", "*.cpp")) + glob.glob(os.path.join(here, "include", "fnv", "*.h"))
port_text = {f: open(f).read().split("\n") for f in port_files}


def body_from(lines, i):
    """Function text starting at line i (skips leading comments) until braces balance."""
    while i < len(lines) and (lines[i].strip().startswith("//") or not lines[i].strip()):
        i += 1
    out, depth, seen = [], 0, False
    for l in lines[i:]:
        out.append(l)
        code = re.sub(r"//.*", "", l)
        depth += code.count("{") - code.count("}")
        seen = seen or "{" in code
        if seen and depth <= 0:
            break
    return out


def decomp_body(rel, addr):
    lines = open(os.path.join(root, "src", rel), encoding="utf-8", errors="replace").read().split("\n")
    pat = re.compile(r"//\s*@fnv\s+" + re.escape(addr) + r"\b", re.I)
    for i, l in enumerate(lines):
        if pat.search(l):
            return body_from(lines, i + 1)
    return None


def port_body(addr):
    a = addr.lower()
    for f, lines in port_text.items():
        # skip the file's leading comment block (it lists addresses as provenance, not definitions)
        start = 0
        while start < len(lines) and (not lines[start].strip() or lines[start].lstrip().startswith(("//", "#"))):
            start += 1
        for i, l in enumerate(lines):
            if i < start:
                continue
            if a in l.lower():
                if "{" in re.sub(r"//.*", "", l):  # one-line member with the address in a trailing comment
                    return body_from(lines, i)
                return body_from(lines, i + 1)
    return None


def norm(l):
    return re.sub(r"\s+", "", re.sub(r"//.*", "", l))


rows = list(csv.DictReader(open(inp)))
print("| address | port | decomp lines | port lines | port lines changed | categories | auto |")
print("|---|---|---:|---:|---:|---|:-:|")
tot = {"d": 0, "p": 0, "c": 0}
by_auto = {}
for r in rows:
    d = decomp_body(r["decomp_file"], r["address"])
    p = port_body(r["address"])
    dn = [norm(x) for x in d or [] if norm(x)]
    pn = [norm(x) for x in p or [] if norm(x)]
    sm = difflib.SequenceMatcher(None, dn, pn, autojunk=False)
    same = sum(b.size for b in sm.get_matching_blocks())
    changed = len(pn) - same
    tot["d"] += len(dn); tot["p"] += len(pn); tot["c"] += changed
    by_auto.setdefault(r["automation"], 0)
    by_auto[r["automation"]] += 1
    print(f"| {r['address']} | {r['port']} | {len(dn) if d else '?'} | {len(pn) if p else 'inline'} | {changed if p else '-'} "
          f"| {r['categories'].replace(';', ', ')} | {r['automation']} |")
print(f"| **total** | {len(rows)} functions | **{tot['d']}** | **{tot['p']}** | **{tot['c']}** | | |")
print()
print("Automation: " + ", ".join(f"{k} = {v}" for k, v in sorted(by_auto.items()))
      + "  (A: a converter can do it, P: converter + review, M: manual rewrite)")
