#!/usr/bin/env python3
"""Census of float bit-views in the decomp, for guard (d) of the pass_nan_caveat rule: where does game code observe
a float's bits as an integer? A bit-view (*(int*)&x, reinterpret_cast<int&>(x), *Bits()) OBSERVES the bits when its
value feeds an integer operator, a comparison, a condition or a return, or its address is passed to a function that
is not a byte mover (memcpy, endian swap, save/load chunk I/O). Copies and writes carry the bits unchanged; they do
not observe them. Unions that overlay a float with an integer view mark their class as observed (e.g. NiBound's
m_fRadius/m_iRadius).

Output: data/bitview_census.json: {"fields": {member: [sites]}, "union_classes": [...], "locals": N}.
usage: python3 -I tools/bitview_census.py
"""
import json
import os
import re

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
DECOMP = os.path.join(os.path.dirname(ROOT), "fnv_decomp")
INT = r"(?:const\s+)?(?:unsigned\s+)?(?:int|long|short|__int64|uint32_t|int32_t|DWORD|UInt32|SInt32)"
CAST = re.compile(r"\*\s*\(\s*" + INT + r"\s*\*\s*\)\s*\(?\s*&\s*([A-Za-z_][\w.\->\[\]]*)"
                  r"|reinterpret_cast\s*<\s*" + INT + r"\s*[&*]\s*>\s*\(\s*&?\s*([A-Za-z_][\w.\->\[\]]*)\s*\)")
BYTE_MOVERS = re.compile(r"(?:memcpy|memmove|BSEndian\w*|\w*Endian\w*|\w*AddChunk\w*|\w*Read\w*|\w*Write\w*|"
                         r"\w*Save\w*|\w*Load\w*|\w*Serial\w*|\w*Copy\w*)\s*$")
OPS = re.compile(r"^(?:&(?!&)|\||\^|<<|>>|\+|-|\*|/|%|<|>|==|!=|\?)")
OPS_BEFORE = re.compile(r"(?:&(?!&)|\||\^|<<|>>|\+|-|\*|/|%|<|>|==|!=|!|~|\breturn|\bif\s*\(|\bwhile\s*\(|\?|:)\s*$")


def observing(st, m):
    after = re.sub(r"^[\s)]*", "", st[m.end():])
    before = re.sub(r"[\s(]*$", "", st[:m.start()])
    if m.group(2) is not None and before.endswith("*") and re.search(r"\*\s*>", m.group(0)):
        before = re.sub(r"\*\s*$", "", before).rstrip()   # *reinterpret_cast<int*>(&x): the deref is part of the view
        before = re.sub(r"[\s(]*$", "", before)
    if after.startswith("=") and not after.startswith("=="):
        return False                                       # a write through the view
    if before.endswith("&") and not before.endswith("&&"):
        before = re.sub(r"[\s(]*$", "", before[:-1])       # &view: its address, passed on: an argument
    if OPS.match(after) or OPS_BEFORE.search(before):
        return True
    if before.endswith(("(", ",")) or re.search(r"[(,]\s*&?\s*$", st[:m.start()]):
        call = re.search(r"([A-Za-z_][\w:]*)\s*\([^()]*$", before.rstrip("(, "))
        if call is None:
            call = re.search(r"([A-Za-z_][\w:]*)\s*\([^()]*$", before)
        if call is None:
            call = re.search(r"([A-Za-z_][\w:]*)\s*$", before)      # the view is the first argument: f(view, ...)
        return not (call and BYTE_MOVERS.search(call.group(1)))
    return False                                           # a copy, a write, a declaration initializer copy


def main():
    fields, locals_, union_classes = {}, 0, set()
    for root, _, fs in os.walk(os.path.join(DECOMP, "src")):
        for f in fs:
            if not f.endswith((".cpp", ".h", ".inl")):
                continue
            path = os.path.join(root, f)
            t = re.sub(r"//.*", "", open(path, errors="replace").read())
            for st in re.split(r"[;{}]", t):
                for m in CAST.finditer(st):
                    if not observing(st, m):
                        continue
                    x = m.group(1) or m.group(2)
                    if re.search(r"\.|->", x):
                        fld = re.sub(r"\[.*", "", re.split(r"\.|->", x)[-1])
                        obj = re.split(r"\.(?=[^.]*$)|->(?=[^>]*$)", x)[0]
                        fields.setdefault(fld, []).append({"file": os.path.relpath(path, DECOMP), "object": obj,
                                                           "site": st.strip()[:100]})
                    else:
                        locals_ += 1
    # classes whose union overlays a float with an integer view
    for root, _, fs in os.walk(os.path.join(DECOMP, "include")):
        for f in fs:
            if f.endswith(".h"):
                t = re.sub(r"//.*", "", open(os.path.join(root, f), errors="replace").read())
                for m in re.finditer(r"\bunion\s*\{([^{}]*)\}", t):
                    body = m.group(1)
                    if re.search(r"\bfloat\b", body) and re.search(r"\b(?:unsigned\s+)?int\b|\bUInt32\b|\bDWORD\b", body):
                        cls = re.findall(r"\b(?:class|struct)\s+(\w+)\b[^;{]*\{", t[:m.start()])
                        if cls:
                            union_classes.add(cls[-1])
    out = {"fields": {k: sorted(v, key=lambda e: (e["file"], e["site"])) for k, v in sorted(fields.items())},
           "field_counts": {k: len(v) for k, v in sorted(fields.items())},
           "union_classes": sorted(union_classes), "locals": locals_}
    json.dump(out, open(os.path.join(ROOT, "data", "bitview_census.json"), "w"), indent=1, sort_keys=True)
    top = sorted(out["field_counts"].items(), key=lambda kv: -kv[1])[:20]
    print("observing bit-views by field:", top)
    print("union classes (float overlaid by an int view):", out["union_classes"][:30], len(out["union_classes"]))
    print("observing bit-views of plain variables:", locals_)


if __name__ == "__main__":
    main()
