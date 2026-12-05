#!/usr/bin/env python3
"""x87 evaluation for float code: rewrite a C++ function so float arithmetic is evaluated in double (as the exe's
x87 code and therefore the recomp evaluate it) and rounded to float only where the source stores a float:
assignment, initialisation, return, a float argument. Products of two floats are exact in double; operand order is
kept; build with -ffp-contract=off. Comparisons see the unrounded double, as an x87 fcomp does.

This models SOURCE-level store points. Where MSVC kept a value on the x87 stack across a source-level store, or
spilled mid-expression, the result differs from the exe: the lifted oracle (tools/liftoracle.py) decides, and the
lifted listing shows the real store points.

API: transform(path, lo, hi, compile_args) -> new text of the BYTE range path[lo:hi], or None if the
transform cannot be applied (no AST, macros in the expressions, an unsupported compound assignment).
"""
import json
import re
import subprocess

ARITH = {"+", "-", "*", "/"}
SKIPPED = []                                               # trees left as written (macros, computed lvalues)
COMPARE = {"<", ">", "<=", ">=", "==", "!="}


def is_float(n):
    qt = n.get("type", {}).get("desugaredQualType") or n.get("type", {}).get("qualType", "")
    return re.sub(r"\b(const|volatile)\b", "", qt).strip() == "float"


def strip(n):
    """Through implicit casts that do not change the value class (LValueToRValue, NoOp)."""
    while n.get("kind") == "ImplicitCastExpr" and n.get("castKind") in ("LValueToRValue", "NoOp") and n.get("inner"):
        n = n["inner"][0]
    return n


def rng(n):
    r = n.get("range", {})
    b, e = r.get("begin", {}), r.get("end", {})
    if "spellingLoc" in b or "spellingLoc" in e or "expansionLoc" in b or "expansionLoc" in e:
        return None                                        # a macro: not rewritten
    if "offset" not in b or "offset" not in e:
        return None
    return b["offset"], e["offset"] + e.get("tokLen", 0)


class Rewriter:
    def __init__(self, src):
        self.src, self.fail = src, None

    def text(self, n):                                    # self.src is bytes: clang offsets count bytes
        r = rng(n)
        if r is None:                                      # a macro leaf: its expansion's text in this file
            rr = n.get("range", {})
            b, e = rr.get("begin", {}).get("expansionLoc", {}), rr.get("end", {}).get("expansionLoc", {})
            if "offset" in b and "offset" in e and "includedFrom" not in b:
                return self.src[b["offset"]:e["offset"] + e.get("tokLen", 0)].decode("utf-8", "replace")
            self.fail = "a macro or an unlocated expression in float arithmetic"
            return ""
        return self.src[r[0]:r[1]].decode("utf-8", "replace")

    def is_arith(self, n):
        n = strip(n)
        k = n.get("kind")
        if k == "BinaryOperator" and n.get("opcode") in ARITH and is_float(n):
            return True
        if k == "UnaryOperator" and n.get("opcode") == "-" and is_float(n):
            return True
        if k == "ParenExpr" and n.get("inner") and self.is_arith(n["inner"][0]):
            return True
        return False

    def emit(self, n):
        """The double-evaluated text of a float arithmetic tree."""
        n = strip(n)
        k = n.get("kind")
        if k == "ParenExpr" and self.is_arith(n["inner"][0]):
            return self.emit(n["inner"][0])
        if k == "BinaryOperator" and n.get("opcode") in ARITH and is_float(n):
            a, b = n["inner"]
            return "(" + self.emit(a) + " " + n["opcode"] + " " + self.emit(b) + ")"
        if k == "UnaryOperator" and n.get("opcode") == "-" and is_float(n):
            return "(-" + self.emit(n["inner"][0]) + ")"
        # a leaf: its value as a double (exact for float and 32-bit integer values)
        t = self.text(n)
        return "(double)(" + t + ")"


def walk_parents(n, parent=None):
    yield n, parent
    for c in n.get("inner", []) or []:
        yield from walk_parents(c, n)


def transform(path, lo, hi, compile_args):
    raw = open(path, "rb").read()
    src = raw                                              # bytes: clang's offsets are byte offsets
    r = subprocess.run(["clang++", "-fsyntax-only", "-Xclang", "-ast-dump=json", "-w"] + compile_args + [path],
                       capture_output=True, text=True)
    if r.returncode:
        return None
    try:
        tu = json.loads(r.stdout)
    except ValueError:
        return None
    rw = Rewriter(src)
    edits = []                                             # (begin, end, new text)
    cur_file = None
    for n, parent in walk_parents(tu):
        loc = n.get("loc", {})
        if "file" in loc:
            cur_file = loc["file"]
        b = n.get("range", {}).get("begin", {})
        if "includedFrom" in b or "includedFrom" in b.get("expansionLoc", {}) or "includedFrom" in b.get("spellingLoc", {}):
            continue                                       # a node of an included file: its offsets are that file's
        rg = rng(n)
        if rg is None:
            if n.get("kind") in ("BinaryOperator", "UnaryOperator", "CompoundAssignOperator") and is_float(n) \
                    and "range" in n and "expansionLoc" in n["range"].get("begin", {}):
                eo = n["range"]["begin"]["expansionLoc"].get("offset")
                if eo is not None and lo <= eo <= hi and "includedFrom" not in n["range"]["begin"]["expansionLoc"]:
                    SKIPPED.append("float arithmetic inside a macro expansion")
            continue
        if not (lo <= rg[0] and rg[1] <= hi):
            continue
        k = n.get("kind")
        if k == "CompoundAssignOperator" and n.get("opcode") in ("+=", "-=", "*=", "/=") and is_float(n):
            lhs, rhs = n["inner"]
            rw.fail = None
            lt = rw.text(lhs)
            if strip(lhs).get("kind") in ("DeclRefExpr", "MemberExpr"):
                t = f"{lt} = (float)((double)({lt}) {n['opcode'][0]} {rw.emit(rhs)})"
            else:
                # a computed lvalue (a[i] -= ...): bind it once; the right side first, as C++17 sequences E2 before E1
                t = (f"[&]() -> float& {{ const double r_ = {rw.emit(rhs)}; float& l_ = {lt}; "
                     f"l_ = (float)((double)l_ {n['opcode'][0]} r_); return l_; }}()")
            if rw.fail:
                SKIPPED.append(rw.fail)
            else:
                edits.append((rg[0], rg[1], t))
            continue
        if not rw.is_arith(n) or (parent is not None and rw.is_arith(parent)):
            continue                                       # only maximal trees
        if parent is not None and strip(parent).get("kind") == "CompoundAssignOperator":
            continue
        rw.fail = None
        new = rw.emit(n)
        if rw.fail:
            SKIPPED.append(rw.fail)                        # this tree stays as written; the oracle judges
            continue
        if parent is not None and parent.get("kind") == "BinaryOperator" and parent.get("opcode") in COMPARE:
            edits.append((rg[0], rg[1], new))              # compared unrounded, as fcomp does
        else:
            edits.append((rg[0], rg[1], "(float)" + new))  # rounded where it is stored
    # apply outermost-first edits only (an edit inside another edit's range is already covered by its text)
    edits.sort(key=lambda e: (e[0], -(e[1] - e[0])))
    kept, end = [], -1
    for e in edits:
        if e[0] >= end:
            kept.append(e)
            end = e[1]
    out, pos = [], lo
    for b, e, t in kept:
        out.append(src[pos:b])
        out.append(t.encode("utf-8"))
        pos = e
    out.append(src[pos:hi])
    return b"".join(out).decode("utf-8", "replace")
