#!/usr/bin/env python3
"""Guest-layout code generation for leaf methods (docs/PORT_PLAN.md §2: every engine object keeps FalloutNV.exe's
32-bit layout in the guest window; native code reaches it through fnvg::Mem).

A leaf is a function the exe implements with no calls: field reads and writes, arithmetic, compares, control flow.
This tool translates its decomp body (fnv_decomp, compiled by clang for i686-pc-windows-msvc, which gives the exe's
record layouts) into a native function over guest memory:
- every object is a guest address (gaddr); a field is Mem::ld/st at the field's i686 offset (clang's MSVC-target
  record layout dump); pointers are 32-bit guest addresses; references are guest addresses;
- integers keep their MSVC widths (long is 32 bits), with wrap-around arithmetic and x86 shift counts;
- float arithmetic as the recomp evaluates x87 code: in double, rounded to float (rf) where the source stores a
  float; or, for code the exe runs on SSE scalars (the lifted body has no x87), rounded after every operation;
- a float result is returned as the double the exe leaves in ST(0).
Anything outside that subset (calls, record temporaries, globals, intrinsics, bit-fields, ...) is refused with a
reason: the escalation list for the porting session.

The generated function is graded by tools/guestoracle.py against the recomp's lifted original on one guest arena.

usage: python3 -I tools/guestgen.py 0xADDR [--model x87|sse]   (prints the generated code or the refusal)
"""
import json
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import difforacle as do  # noqa: E402

# MSVC i686 scalar types -> (host type, size, kind: f float, i integer, b bool)
SCAL = {
    "bool": ("uint8_t", 1, "b"), "char": ("int8_t", 1, "i"), "signed char": ("int8_t", 1, "i"),
    "unsigned char": ("uint8_t", 1, "i"), "short": ("int16_t", 2, "i"), "unsigned short": ("uint16_t", 2, "i"),
    "wchar_t": ("uint16_t", 2, "i"), "int": ("int32_t", 4, "i"), "unsigned int": ("uint32_t", 4, "i"),
    "long": ("int32_t", 4, "i"), "unsigned long": ("uint32_t", 4, "i"), "long long": ("int64_t", 8, "i"),
    "unsigned long long": ("uint64_t", 8, "i"), "__int64": ("int64_t", 8, "i"),
    "unsigned __int64": ("uint64_t", 8, "i"), "float": ("float", 4, "f"), "double": ("double", 8, "f"),
    "long double": ("double", 8, "f"),
}


class Refuse(Exception):
    pass


def norm(t):
    t = re.sub(r"\b(const|volatile|struct|class|union|enum)\b", "", t or "")
    t = re.sub(r"__attribute__\(\([^)]*\)\)", "", t)
    t = re.sub(r"\s+", " ", t).strip()
    t = re.sub(r"\s*([*&])", r"\1", t)
    return t


def qtype(n):
    t = n.get("type", {})
    return t.get("desugaredQualType") or t.get("qualType", "")


# ---- record layouts (clang -fdump-record-layouts-complete, MSVC target) ------------------------------------------
def parse_layouts(dump):
    """name -> {size, fields: {name: (offset, type, bitfield)}, bases: {name: offset}, rows: [(offset, type)]}."""
    out = {}
    for block in dump.split("*** Dumping AST Record Layout")[1:]:
        rows = [l for l in block.split("\n") if "|" in l]
        if not rows:
            continue
        m = re.match(r"^\s*0 \| (?:class|struct|union) (.+?)\s*$", rows[0])
        if not m:
            continue
        name = norm(m.group(1))
        rec = {"size": None, "fields": {}, "bases": {}, "leaves": [], "union": " union " in " " + rows[0] + " "}
        for l in rows:
            s = re.search(r"\[sizeof=(\d+)", l)
            if s:
                rec["size"] = int(s.group(1))
        for l in rows[1:]:
            mm = re.match(r"^\s*(\S+) \| ( *)(.*?)\s*$", l)
            if not mm or mm.group(3).startswith("["):
                continue
            off, depth, decl = mm.group(1), len(mm.group(2)) // 2, mm.group(3)
            bit = ":" in off
            o = int(off.split(":")[0]) if off.split(":")[0].isdigit() else None
            if o is None:
                continue
            bm = re.match(r"^(?:class|struct|union) (.+?) \((?:primary )?(?:virtual )?base\)$", decl)
            if "vftable pointer" in decl or "vfptr" in decl or "vbtable pointer" in decl or "vbptr" in decl:
                if depth == 1:
                    rec["vfptr"] = o
                rec["leaves"].append((o, 4, "p"))
                continue
            if bm:
                if depth == 1:
                    rec["bases"][norm(bm.group(1))] = o
                continue
            fm = re.match(r"^(.*\S)\s+(\w+)$", decl)
            if not fm:
                continue
            ty, fname = norm(fm.group(1)), fm.group(2)
            if depth == 1:
                rec["fields"][fname] = (o, ty, bit)
            leaf = leaf_of(ty)
            if leaf:
                n, sz, kd = leaf
                for k in range(n):
                    rec["leaves"].append((o + k * sz, sz, kd if not bit else "i"))
        out.setdefault(name, rec)
    return out


def leaf_of(ty):
    """(count, size, kind) for a scalar, pointer or array of either; None for a record."""
    am = re.match(r"^(.*?)\s*((?:\[\d+\])+)$", ty)
    n = 1
    if am:
        ty = am.group(1).strip()
        for d in re.findall(r"\[(\d+)\]", am.group(2)):
            n *= int(d)
    if ty.endswith("*"):
        return n, 4, "p"
    if ty in SCAL:
        return n, SCAL[ty][1], SCAL[ty][2]
    return None


# ---- the translator ------------------------------------------------------------------------------------------------
class Gen:
    def __init__(self, fn, src_bytes, layouts, model, f2i):
        self.fn, self.src, self.L, self.model, self.f2i = fn, src_bytes, layouts, model, f2i
        self.locals = {}                                   # decl id -> (name, type)
        self.params = {}
        self.tmp = 0
        self.uses_ftoi = False

    # types
    def rec(self, ty):
        r = self.L.get(norm(ty))
        if HAND_SELF and norm(ty) == HAND_SELF.get("cls") and not HAND_SELF.get("size") and r and r["size"]:
            # a hand port overriding the kind of some words of a real layout (the decomp's layout disagrees with the
            # exe, as the lifted listing shows): ptrs= / ints= / floats= offsets, 4-byte leaves
            over = {o: k for k, key in (("p", "ptrs"), ("i", "ints"), ("f", "floats")) for o in HAND_SELF.get(key, ())}
            keep = [(o, sz, k) for o, sz, k in r["leaves"] if not any(o < x + 4 and x < o + sz for x in over)]
            return dict(r, leaves=sorted(keep + [(o, 4, k) for o, k in over.items()]))
        if HAND_SELF and norm(ty) == HAND_SELF.get("cls"):
            # a hand port declares the object it touches (size, float fields) when the decomp's class is a shell
            # (an empty struct carrying the method) or has no layout; every other word is an integer leaf
            n, fl, pt = HAND_SELF.get("size") or 16, set(HAND_SELF.get("floats", ())), set(HAND_SELF.get("ptrs", ()))
            return {"size": n, "fields": {}, "bases": {}, "vfptr": False,
                    "leaves": [(o, 4, "f" if o in fl else "p" if o in pt else "i") for o in range(0, n - n % 4, 4)] +
                              [(o, 1, "i") for o in range(n - n % 4, n)]}
        if r is None or r["size"] is None:
            raise Refuse("no i686 layout for " + norm(ty))
        return r

    def sizeof(self, ty):
        ty = norm(ty)
        if ty.endswith("*"):
            return 4
        am = re.match(r"^(.*?)\s*((?:\[\d+\])+)$", ty)
        if am:
            n = 1
            for d in re.findall(r"\[(\d+)\]", am.group(2)):
                n *= int(d)
            return n * self.sizeof(am.group(1))
        if ty in SCAL:
            return SCAL[ty][1]
        if ty in self.L:
            return self.rec(ty)["size"]
        if self.is_enum(ty):
            return 4
        raise Refuse("unknown type " + ty)

    def is_enum(self, ty):
        raw = ty
        ty = norm(ty)
        if re.match(r"^(?:__m\d+[a-z]*|hkQuadReal|hkSimdReal)\b", ty) or "__attribute__" in raw or \
                "vector_size" in raw or ty.startswith(")"):   # clang's desugared vector type normalises to garbage
            # a SIMD vector type is not in the record layouts; it is not an enum (copying it as int32 dropped 12 of
            # its 16 bytes, which unfilled object bytes hid until the harness filled whole pages)
            raise Refuse("a SIMD vector type (" + ty + ")")
        return bool(ty) and ty not in SCAL and not ty.endswith("*") and not ty.endswith("&") and \
            ty not in self.L and "[" not in ty and "(" not in ty and ty != "void"

    def host(self, ty):
        ty = norm(ty)
        if ty.endswith("*"):
            return "uint32_t"
        if ty in SCAL:
            return SCAL[ty][0]
        if self.is_enum(ty):
            return "int32_t"
        raise Refuse("no host type for " + ty)

    def kind(self, ty):
        if HAND_TOLERATE and (re.match(r"^(?:__m\d+[a-z]*|hkQuadReal|hkSimdReal)\b", norm(ty)) or
                              "__attribute__" in ty or "vector_size" in ty):
            return "v"                                     # a SIMD value: a hand port's args= gives its real shape
        ty = norm(ty)
        if ty.endswith("*"):
            return "p"
        if ty in SCAL:
            return SCAL[ty][2]
        if self.is_enum(ty):
            return "i"
        if ty == "void":
            return "v"
        am = re.match(r"^(.*?)\s*\[\d+\]", ty)
        if am:
            return "a"
        return "r"

    def text(self, n):
        r = n.get("range", {})
        b, e = r.get("begin", {}), r.get("end", {})
        for k in ("expansionLoc",):
            if k in b:
                b, e = b[k], e.get(k, e)
        if "offset" in b and "offset" in e and "includedFrom" not in b:
            return self.src[b["offset"]:e["offset"] + e.get("tokLen", 0)].decode("utf-8", "replace")
        return None

    # expressions: lv(n) -> guest address text; rv(n) -> host value text (floats as double)
    def lv(self, n):
        k = n.get("kind")
        if k in ("ParenExpr",):
            return self.lv(n["inner"][0])
        if k == "MemberExpr":
            base = n["inner"][0]
            if n.get("isArrow"):
                b = self.rv(base)
                bty = norm(qtype(base))[:-1]
            else:
                b = self.lv(base)
                bty = norm(qtype(base))
            r = self.rec(bty)
            f = r["fields"].get(n["name"])
            if f is None:
                raise Refuse(f"field {n['name']} not in the layout of {bty} (static member or method)")
            if f[2]:
                raise Refuse("bit-field " + n["name"])
            return f"({b} + 0x{f[0]:x}u)" if f[0] else b
        if k == "CXXThisExpr":
            raise Refuse("this as an lvalue")
        if k == "DeclRefExpr":
            d = n["referencedDecl"]
            if d["id"] in self.params:
                nm, ty = self.params[d["id"]]
                if norm(ty).endswith("&"):
                    return nm
                raise Refuse("address of a by-value parameter")
            if d["id"] in self.locals:
                raise Refuse("address of a local")
            raise Refuse(f"a global or static ({d.get('name')})")
        if k == "UnaryOperator" and n["opcode"] == "*":
            return self.rv(n["inner"][0])
        if k == "ArraySubscriptExpr":
            a, i = n["inner"]
            ety = norm(qtype(n))
            base = self.rv(a)
            return f"({base} + (uint32_t)({self.rv(i)}) * {self.sizeof(ety)}u)"
        if k == "ImplicitCastExpr" and n.get("castKind") in ("NoOp",):
            return self.lv(n["inner"][0])
        if k == "ImplicitCastExpr" and n.get("castKind") in ("UncheckedDerivedToBase", "DerivedToBase"):
            return self.base_cast(n, self.lv(n["inner"][0]), norm(qtype(n["inner"][0])))
        if k in ("ExprWithCleanups", "MaterializeTemporaryExpr") and n.get("inner"):
            inner = n["inner"][0]
            if k == "MaterializeTemporaryExpr" and inner.get("valueCategory") == "prvalue":
                raise Refuse("a temporary object")
            return self.lv(inner)
        raise Refuse("lvalue " + str(k))

    def base_cast(self, n, addr, from_ty):
        cur = from_ty.rstrip("*")
        off = 0
        for step in n.get("path", []):
            r = self.rec(cur)
            b = norm(step.get("name", ""))
            hit = [k for k in r["bases"] if k == b or k.split("::")[-1] == b.split("::")[-1]]
            if not hit:
                raise Refuse(f"base {b} of {cur} not in the layout")
            off += r["bases"][hit[0]]
            cur = hit[0]
        return f"({addr} + 0x{off:x}u)" if off else addr

    def load(self, addr, ty):
        k = self.kind(ty)
        if k == "f":
            return f"(double)m.ld<{self.host(ty)}>({addr})"
        if k in ("i", "b", "p"):
            return f"m.ld<{self.host(ty)}>({addr})"
        raise Refuse("load of a " + norm(ty))

    def store(self, addr, ty, val):
        k = self.kind(ty)
        h = self.host(ty)
        if k == "f":
            v = f"fnvg::rf({val})" if h == "float" else f"(double)({val})"
            return f"m.st<{h}>({addr}, {v})"
        return f"m.st<{h}>({addr}, ({h})({val}))"

    def fround(self, ty, val):
        """A float-typed value as the model keeps it between operations."""
        if norm(ty) == "float" and self.model == "sse":
            return f"(double)fnvg::rf({val})"
        return val

    def rv(self, n):
        k = n.get("kind")
        ty = qtype(n)
        if k == "ParenExpr":
            return "(" + self.rv(n["inner"][0]) + ")"
        if k in ("ExprWithCleanups", "ConstantExpr") and n.get("inner"):
            return self.rv(n["inner"][0])
        if k == "IntegerLiteral":
            h = self.host(ty)
            return f"({h}){n['value']}" + ("ull" if h.endswith("64_t") else "u" if h.startswith("u") else "")
        if k == "CXXBoolLiteralExpr":
            return "1" if n.get("value") else "0"
        if k == "CharacterLiteral":
            return f"({self.host(ty)}){n['value']}"
        if k == "FloatingLiteral":
            t = self.text(n)
            if not t or not re.match(r"^[0-9.eE+\-xXpPfFlL]+$", t):
                raise Refuse("floating literal without source text")
            t = re.sub(r"[lL]$", "", t)
            return f"(double)({t})"
        if k == "CXXNullPtrLiteralExpr" or k == "GNUNullExpr":
            return "0u"
        if k == "CXXThisExpr":
            return "self"
        if k == "DeclRefExpr":
            d = n["referencedDecl"]
            if d["id"] in self.params:
                nm, pty = self.params[d["id"]]
                if norm(pty).endswith("&"):
                    return self.load(nm, norm(pty)[:-1])
                return f"(double){nm}" if self.kind(pty) == "f" else nm
            if d["id"] in self.locals:
                nm, lty = self.locals[d["id"]]
                return f"(double){nm}" if self.kind(lty) == "f" else nm
            if d.get("kind") == "EnumConstantDecl":
                raise Refuse("an enum constant")
            raise Refuse(f"a global or static ({d.get('name')})")
        if k in ("ImplicitCastExpr", "CStyleCastExpr", "CXXStaticCastExpr", "CXXFunctionalCastExpr",
                 "CXXReinterpretCastExpr", "CXXConstCastExpr"):
            return self.cast(n)
        if k in ("MemberExpr", "ArraySubscriptExpr") or (k == "UnaryOperator" and n["opcode"] == "*"):
            if self.kind(ty) in ("r", "a"):
                raise Refuse("a record or array used as a value")
            return self.load(self.lv(n), ty)
        if k == "UnaryOperator":
            op = n["opcode"]
            a = n["inner"][0]
            if op == "&":
                return self.lv(a) if a.get("kind") != "CXXThisExpr" else "self"
            if op in ("++", "--"):
                return self.incdec(n)
            v = self.rv(a)
            if op == "-":
                return self.fround(ty, f"(-{v})") if self.kind(ty) == "f" else f"({self.host(ty)})(-{v})"
            if op == "+":
                return v
            if op == "!":
                return f"(!{v})"
            if op == "~":
                return f"({self.host(ty)})(~{v})"
            raise Refuse("unary " + op)
        if k == "BinaryOperator":
            return self.binop(n)
        if k == "CompoundAssignOperator":
            return self.compound(n)
        if k == "ConditionalOperator":
            c, t, f = n["inner"]
            return f"({self.rv(c)} ? {self.rv(t)} : {self.rv(f)})"
        if k in ("CallExpr", "CXXMemberCallExpr", "CXXOperatorCallExpr"):
            raise Refuse("a call in the decomp body (" + (n.get("inner", [{}])[0].get("referencedDecl", {})
                                                          .get("name") or self.text(n) or "?")[:40] + ")")
        raise Refuse("expression " + str(k))

    def cast(self, n):
        ck = n.get("castKind")
        a = n["inner"][0]
        ty, aty = qtype(n), qtype(a)
        if ck == "LValueToRValue":
            if self.kind(ty) in ("r", "a"):
                raise Refuse("a record or array used as a value")
            return self.rv(a) if a.get("kind") == "DeclRefExpr" and a["referencedDecl"]["id"] in self.locals \
                or a.get("kind") == "DeclRefExpr" and a["referencedDecl"]["id"] in self.params \
                else self.load(self.lv(a), ty)
        if ck in ("NoOp", "BitCast", "ToVoid"):
            if self.kind(ty) == "r" or a.get("valueCategory") == "lvalue" and self.kind(aty) == "r":
                raise Refuse("a record cast")
            return self.rv(a)
        if ck == "ArrayToPointerDecay":
            return self.lv(a)
        if ck in ("UncheckedDerivedToBase", "DerivedToBase"):
            if norm(ty).endswith("*"):
                return self.base_cast(n, self.rv(a), norm(aty)[:-1])
            raise Refuse("a base-class value")
        if ck == "NullToPointer":
            return "0u"
        if ck == "IntegralCast":
            return f"({self.host(ty)})({self.rv(a)})"
        if ck == "IntegralToBoolean" or ck == "PointerToBoolean":
            return f"(uint8_t)(({self.rv(a)}) != 0)"
        if ck == "FloatingToBoolean":
            return f"(uint8_t)(({self.rv(a)}) != 0.0)"
        if ck == "IntegralToFloating":
            v = f"(double)({self.rv(a)})"
            return f"(double)fnvg::rf({v})" if norm(ty) == "float" and SCAL.get(norm(aty), ("", 0))[1] >= 4 \
                and self.model == "sse" else v
        if ck == "FloatingCast":
            v = self.rv(a)
            return f"(double)fnvg::rf({v})" if norm(ty) == "float" else v
        if ck == "FloatingToIntegral":
            self.uses_ftoi = True
            h = self.host(ty)
            if h not in ("int32_t", "uint32_t", "int16_t", "uint16_t", "int8_t", "uint8_t"):
                raise Refuse("float to 64-bit integer")
            return f"({h})fnvg::{self.f2i}({self.rv(a)})"
        if ck == "PointerToIntegral":
            return f"({self.host(ty)})({self.rv(a)})"
        raise Refuse("cast " + str(ck))

    ARITH = {"+", "-", "*", "/", "%", "&", "|", "^", "<<", ">>"}

    def binop(self, n):
        op = n["opcode"]
        a, b = n["inner"]
        ty = qtype(n)
        if op == "=":
            return self.assign(a, self.rv(b))
        if op == ",":
            return f"({self.rv(a)}, {self.rv(b)})"
        if op in ("&&", "||"):
            return f"({self.rv(a)} {op} {self.rv(b)})"
        if op in ("<", ">", "<=", ">=", "==", "!="):
            return f"({self.rv(a)} {op} {self.rv(b)})"
        ka, kb = self.kind(qtype(a)), self.kind(qtype(b))
        if ka == "p" or kb == "p":
            if op == "-" and ka == "p" and kb == "p":
                sz = self.sizeof(norm(qtype(a))[:-1])
                return f"(int32_t)((int32_t)({self.rv(a)} - {self.rv(b)}) / {sz})"
            if op in ("+", "-"):
                p, i = (a, b) if ka == "p" else (b, a)
                sz = self.sizeof(norm(qtype(p))[:-1])
                return f"(uint32_t)({self.rv(p)} {op} (uint32_t)({self.rv(i)}) * {sz}u)"
            raise Refuse("pointer arithmetic " + op)
        if self.kind(ty) == "f":
            if op not in ("+", "-", "*", "/"):
                raise Refuse("float " + op)
            return self.fround(ty, f"({self.rv(a)} {op} {self.rv(b)})")
        h = self.host(ty)
        va, vb = self.rv(a), self.rv(b)
        if op in ("<<", ">>"):
            mask = 63 if h.endswith("64_t") else 31
            return f"({h})({va} {op} (({vb}) & {mask}))"
        if op in ("/", "%"):
            raise Refuse("integer division (x86 traps on 0 and INT_MIN/-1; the host does not)")
        if h.startswith("int"):
            # signed wrap-around: compute unsigned (the recomp builds with -fwrapv; this does not depend on it)
            u = "u" + h
            return f"({h})(({u})({va}) {op} ({u})({vb}))"
        return f"({h})({va} {op} {vb})"

    def assign(self, lhs, val):
        ty = qtype(lhs)
        if lhs.get("kind") == "DeclRefExpr" and lhs["referencedDecl"]["id"] in self.locals:
            nm, lty = self.locals[lhs["referencedDecl"]["id"]]
            return f"({nm} = {self.conv_to(lty, val)})"
        if lhs.get("kind") == "DeclRefExpr" and lhs["referencedDecl"]["id"] in self.params and \
                not norm(self.params[lhs["referencedDecl"]["id"]][1]).endswith("&"):
            nm, pty = self.params[lhs["referencedDecl"]["id"]]
            return f"({nm} = {self.conv_to(pty, val)})"
        if self.kind(ty) in ("r", "a"):
            raise Refuse("a record assignment as an expression")
        return self.store(self.lv(lhs), ty, val)

    def conv_to(self, ty, val):
        h = self.host(ty)
        if self.kind(ty) == "f":
            return f"fnvg::rf({val})" if h == "float" else f"(double)({val})"
        return f"({h})({val})"

    def compound(self, n):
        op = n["opcode"][:-1]
        lhs, rhs = n["inner"]
        ty = qtype(lhs)
        cty = n.get("computeLHSType", {}).get("qualType", norm(ty))
        if self.kind(ty) == "p":
            raise Refuse("pointer compound assignment")
        if op in ("/", "%") and self.kind(cty) != "f":
            raise Refuse("integer division")
        r = self.rv(rhs)
        t = self.tmp
        self.tmp += 1
        if lhs.get("kind") == "DeclRefExpr" and (lhs["referencedDecl"]["id"] in self.locals or
                                                 lhs["referencedDecl"]["id"] in self.params and
                                                 not norm(self.params[lhs["referencedDecl"]["id"]][1]).endswith("&")):
            src = self.locals.get(lhs["referencedDecl"]["id"]) or self.params[lhs["referencedDecl"]["id"]]
            nm = src[0]
            cur = f"(double){nm}" if self.kind(ty) == "f" else nm
            return f"({nm} = {self.conv_to(ty, self.combine(op, cur, r, ty, cty))})"
        addr = self.lv(lhs)
        # C++17: the right side is sequenced before the left; bind the address once
        cur = self.load(f"a_{t}", ty)
        return (f"[&]() {{ const auto r_{t} = {r}; const uint32_t a_{t} = {addr}; "
                f"{self.store(f'a_{t}', ty, self.combine(op, cur, f'r_{t}', ty, cty))}; }}()")

    def combine(self, op, cur, r, ty, cty):
        if self.kind(cty) == "f":
            return self.fround(cty, f"({cur} {op} {r})")
        h = self.host(cty)
        if op in ("<<", ">>"):
            return f"({h})(({h})({cur}) {op} (({r}) & {63 if h.endswith('64_t') else 31}))"
        if h.startswith("int"):
            return f"({h})((u{h})({cur}) {op} (u{h})({r}))"
        return f"({h})(({h})({cur}) {op} ({h})({r}))"

    def incdec(self, n):
        op = n["opcode"]
        a = n["inner"][0]
        ty = qtype(a)
        if self.kind(ty) not in ("i",):
            raise Refuse("increment of a non-integer")
        h = self.host(ty)
        t = self.tmp
        self.tmp += 1
        if a.get("kind") == "DeclRefExpr" and a["referencedDecl"]["id"] in self.locals:
            nm = self.locals[a["referencedDecl"]["id"]][0]
            return f"({op}{nm})" if not n.get("isPostfix") else f"({nm}{op})"
        addr = self.lv(a)
        d = "+ 1" if op == "++" else "- 1"
        post = bool(n.get("isPostfix"))
        return (f"[&]() {{ const uint32_t a_{t} = {addr}; const {h} o_{t} = m.ld<{h}>(a_{t}); "
                f"m.st<{h}>(a_{t}, ({h})(o_{t} {d})); return ({h})({'o_' + str(t) if post else f'o_{t} {d}'}); }}()")

    # statements
    def stmt(self, n, ind):
        k = n.get("kind")
        p = "    " * ind
        if not k:
            return ""
        if k == "CompoundStmt":
            return p + "{\n" + "".join(self.stmt(c, ind + 1) for c in n.get("inner", [])) + p + "}\n"
        if k == "NullStmt":
            return p + ";\n"
        if k == "DeclStmt":
            out = ""
            for d in n.get("inner", []):
                if d.get("kind") != "VarDecl":
                    raise Refuse("declaration " + str(d.get("kind")))
                if d.get("storageClass") == "static":
                    raise Refuse("a static local")
                ty = qtype(d)
                if self.kind(ty) not in ("f", "i", "b", "p"):
                    raise Refuse("a local of type " + norm(ty))
                nm = "l_" + re.sub(r"\W", "_", d["name"]) + "_" + str(len(self.locals))
                self.locals[d["id"]] = (nm, ty)
                init = ""
                if d.get("inner"):
                    init = " = " + self.conv_to(ty, self.rv(d["inner"][0]))
                out += f"{p}{self.host(ty)} {nm}{init};\n"
            return out
        if k == "ReturnStmt":
            if not n.get("inner"):
                return p + "return;\n"
            return p + "return " + self.ret_value(n["inner"][0]) + ";\n"
        if k == "IfStmt":
            inner = n.get("inner", [])
            if n.get("hasInit") or n.get("hasVar"):
                raise Refuse("if with an initializer")
            c = inner[0]
            s = f"{p}if ({self.rv(c)})\n" + self.block(inner[1], ind)
            if n.get("hasElse") and len(inner) > 2:
                s += f"{p}else\n" + self.block(inner[2], ind)
            return s
        if k == "WhileStmt":
            c, body = n["inner"][0], n["inner"][-1]
            return f"{p}while ({self.rv(c)})\n" + self.block(body, ind)
        if k == "DoStmt":
            body, c = n["inner"]
            return f"{p}do\n" + self.block(body, ind) + f"{p}while ({self.rv(c)});\n"
        if k == "ForStmt":
            init, _cv, cond, inc, body = (n["inner"] + [{}] * 5)[:5]
            s = p + "{\n"
            if init.get("kind"):
                s += self.stmt(init, ind + 1) if init.get("kind") == "DeclStmt" else \
                    "    " * (ind + 1) + self.rv(init) + ";\n"
            c = self.rv(cond) if cond.get("kind") else "true"
            i = self.rv(inc) if inc.get("kind") else ""
            s += "    " * (ind + 1) + f"for (; {c}; {i})\n" + self.block(body, ind + 1) + p + "}\n"
            return s
        if k == "BreakStmt":
            return p + "break;\n"
        if k == "ContinueStmt":
            return p + "continue;\n"
        if k == "SwitchStmt":
            c, body = n["inner"][0], n["inner"][-1]
            return f"{p}switch ({self.rv(c)})\n" + self.block(body, ind)
        if k == "CaseStmt":
            v = n["inner"][0]
            val = v.get("value") or (v.get("inner") or [{}])[0].get("value")
            if val is None:
                raise Refuse("a case label that is not a literal")
            return f"{p}case {val}:\n" + "".join(self.stmt(c, ind + 1) for c in n["inner"][1:])
        if k == "DefaultStmt":
            return f"{p}default:\n" + "".join(self.stmt(c, ind + 1) for c in n.get("inner", []))
        if k in ("GCCAsmStmt", "MSAsmStmt"):
            raise Refuse("inline asm")
        # an expression statement
        if k == "CXXOperatorCallExpr" and self.is_trivial_copy(n):
            lhs, rhs = n["inner"][1], n["inner"][2]
            sz = self.sizeof(qtype(lhs))
            return f"{p}memmove(m.host({self.lv(lhs)}), m.host({self.lv(rhs)}), {sz});\n"
        if k == "ExprWithCleanups" and n.get("inner") and n["inner"][0].get("kind") == "CXXOperatorCallExpr":
            return self.stmt(n["inner"][0], ind)
        return p + "(void)" + self.rv(n) + ";\n"

    def is_trivial_copy(self, n):
        c = n["inner"][0]
        while c.get("kind") == "ImplicitCastExpr":
            c = c["inner"][0]
        d = c.get("referencedDecl", {})
        return d.get("name") == "operator=" and "noexcept" in d.get("type", {}).get("qualType", "") and \
            norm(qtype(n["inner"][1])) == norm(qtype(n["inner"][2])).replace("const ", "")

    def block(self, n, ind):
        if n.get("kind") == "CompoundStmt":
            return self.stmt(n, ind)
        return "    " * ind + "{\n" + self.stmt(n, ind + 1) + "    " * ind + "}\n"

    def ret_value(self, e):
        rt = self.ret_ty
        if norm(rt).endswith("&"):
            return self.lv(e)
        if self.kind(rt) == "f":
            return f"(double)({self.rv(e)})" if norm(rt) == "double" or self.model == "x87" and \
                not getattr(self, "ret_round", False) else \
                f"(double)fnvg::rf({self.rv(e)})"
        if self.kind(rt) in ("r", "a"):
            raise Refuse("a record result")
        return self.conv_to(rt, self.rv(e))

    def function(self, addr, ret_ty, params, cls, const, body=True):
        self.ret_ty = ret_ty
        sig = []
        if cls:
            sig.append("fnvg::gaddr self")
        pdecl = [p for p in self.fn.get("inner", []) if p.get("kind") == "ParmVarDecl"]
        for i, p in enumerate(pdecl):
            ty = qtype(p)
            nm = f"p{i}"
            self.params[p["id"]] = (nm, ty)
            t = norm(ty)
            if t.endswith("&"):
                sig.append(f"fnvg::gaddr {nm}")
            elif self.kind(t) in ("f", "i", "b", "p"):
                sig.append(f"{self.host(t)} {nm}")
            elif HAND_TOLERATE:                            # a by-value record: the hand port's args= says what it is
                sig.append(f"uint32_t {nm}")
            else:
                raise Refuse("a parameter of type " + t)
        want = body
        body = next(c for c in self.fn["inner"] if c.get("kind") == "CompoundStmt")
        rt = norm(ret_ty)
        if rt == "void":
            rhost = "void"
        elif rt.endswith("&") or rt.endswith("*"):
            rhost = "fnvg::gaddr"
        elif self.kind(rt) == "f":
            rhost = "double"                               # the value left in ST(0)
        elif self.kind(rt) in ("i", "b"):
            rhost = self.host(rt)
        elif not want and HAND_TOLERATE and self.kind(rt) == "v":
            rhost = "uint32_t"                             # a SIMD result: the hand port's ret=/args= give the shape
        elif not want and HAND_TOLERATE and self.kind(rt) == "r" and self.rec(rt)["size"] not in (1, 2, 4):
            rhost = "uint32_t"                             # a record by value (hidden pointer): the hand port's ret=/args=
        elif not want and self.kind(rt) == "r" and self.rec(rt)["size"] in (1, 2, 4) and \
                all(k != "f" for _, _, k in self.rec(rt)["leaves"]):
            rhost = {1: "uint8_t", 2: "uint16_t", 4: "uint32_t"}[self.rec(rt)["size"]]   # hkBool & co: in al/ax/eax
        else:
            raise Refuse("a result of type " + rt)
        code = self.stmt(body, 0) if want else ""
        return rhost, sig, code


def lifted_model(text):
    """x87 or sse: which unit the exe evaluates this function's float arithmetic on."""
    x87 = bool(re.search(r"\bFPUSH\(|\bST\(|s\.st\[|\bx87_\d", text))
    sse = bool(re.search(r"xmm", text))
    return "sse" if sse and not x87 else "x87"


def f2i_kind(text):
    """fistp's rounding: truncation when the function sets the control word's rounding bits (MSVC's float-to-int:
    fnstcw; or ax, 0xc00; fldcw; fistp), round-to-nearest under the default control word otherwise."""
    if "lrint(" not in text:
        return "f2i_trunc"
    return "f2i_trunc" if ("fldcw" in text and re.search(r"\bor \w+, 0xc00\b", text)) else "f2i_lrint"


LAYOUT_CACHE = {}
HAND_TOLERATE = False                                  # set by guestoracle --hand: tolerate body errors
HAND_SELF = None                                       # set by guestoracle --hand: {cls, size, floats}
AST_CACHE = {}


def unit_ast(addr, units):
    """(fn node, source bytes, layouts, decomp info) or raise Refuse."""
    if addr in AST_CACHE:
        if isinstance(AST_CACHE[addr], Refuse):
            raise AST_CACHE[addr]
        return AST_CACHE[addr]
    try:
        AST_CACHE[addr] = _unit_ast(addr, units)
    except Refuse as e:
        AST_CACHE[addr] = e
        raise
    return AST_CACHE[addr]


def _unit_ast(addr, units):
    if addr not in units.at:
        raise Refuse("not in units.json")
    unit, sym = units.at[addr]
    if not sym:
        raise Refuse("no symbol")
    src = os.path.join(do.DECOMP, unit)
    qname = do.demangled(sym) or ""
    simple = re.split(r"::", qname.split("(")[0])[-1]
    flags = do.MSVC + ["-I" + os.path.dirname(src)]
    objs, err = do.ast_filter(flags, src, simple)
    hit = [o for o in objs if o.get("mangledName") == sym and any(c.get("kind") == "CompoundStmt"
                                                                  for c in o.get("inner", []))]
    if not hit:
        raise Refuse("definition not in the clang AST of its unit")
    fn = hit[0]
    for x in do.walk(fn):
        if (x.get("kind") == "RecoveryExpr" or x.get("containsErrors")) and not HAND_TOLERATE:
            raise Refuse("the body has clang errors")
    if src not in LAYOUT_CACHE:
        r = do.run(flags + ["-fsyntax-only", "-Xclang", "-fdump-record-layouts-complete", src])
        LAYOUT_CACHE[src] = parse_layouts(r.stdout)
    return fn, open(src, "rb").read(), LAYOUT_CACHE[src], {"unit": unit, "symbol": sym, "qname": qname}


def generate(addr, units, lifted_text, model=None, body=True):
    """dict(code, rhost, sig, model, ...) or raise Refuse. body=False: only the interface (regions, parameters,
    result) for verifying a hand port; the body is not translated, so calls and globals in it do not refuse."""
    fn, srcb, L, info = unit_ast(addr, units)
    if fn.get("kind") in ("CXXConstructorDecl", "CXXDestructorDecl", "CXXConversionDecl") and body:
        raise Refuse(fn["kind"])                           # (a hand port needs only the signature: allowed)
    ret, params, const = do.sig_of(fn)
    cls = None
    if fn.get("kind") in ("CXXMethodDecl", "CXXConstructorDecl", "CXXDestructorDecl") and fn.get("storageClass") != "static":
        cls = "::".join(re.sub(r"\(.*", "", info["qname"]).split("::")[:-1])
    model = model or lifted_model(lifted_text)
    g = Gen(fn, srcb, L, "x87" if model == "x87r" else model, f2i_kind(lifted_text))
    g.ret_round = model == "x87r"                          # the exe stored and reloaded the result (fstp, fld)
    rhost, sig, code = g.function(addr, ret or "void", params, cls, const, body)
    if cls:
        rc = g.rec(cls)
        cls_size = rc["size"]
    else:
        cls_size = 0
    regions = []                                           # (what, size, leaves)
    if cls:
        regions.append(("this", cls_size, g.rec(cls)["leaves"]))
    pk = []
    for p in [x for x in fn.get("inner", []) if x.get("kind") == "ParmVarDecl"]:
        t = norm(qtype(p))
        if t.endswith("&") or t.endswith("*"):
            pt = t[:-1]
            if pt == "void" or g.kind(pt) == "v":
                if not HAND_TOLERATE:
                    raise Refuse("a void pointer parameter")
                regions.append(("param", 64, [(o, 4, "p") for o in range(0, 64, 4)]))   # a hand port's args= says what
                pk.append(("ptr", len(regions) - 1, 4))
                continue
            try:
                k = g.kind(pt)
            except Refuse:
                if not HAND_TOLERATE:
                    raise
                k = "v"                                    # a SIMD pointee: the hand port's args= gives the shape
            if k == "v":
                regions.append(("param", 64, [(o, 4, "p") for o in range(0, 64, 4)]))
                pk.append(("ptr", len(regions) - 1, 4))
                continue
            n = 1 if t.endswith("&") else 4
            if k in ("f", "i", "b", "p"):
                sz = g.sizeof(pt)
                regions.append(("param", sz * (16 if t.endswith("*") else 1),
                                [(e * sz, sz, k) for e in range(16 if t.endswith("*") else 1)]))
            elif k == "r":
                r = g.rec(pt)
                regions.append(("param", r["size"] * n,
                                [(e * r["size"] + o, s, kd) for e in range(n) for o, s, kd in r["leaves"]]))
            else:
                raise Refuse("a parameter pointing to " + pt)
            pk.append(("ptr", len(regions) - 1, 4))
        else:
            k = g.kind(t)
            if k not in ("f", "i", "b", "p") and HAND_TOLERATE:
                pk.append(("val", "i", 4, "uint32_t"))       # placeholder; the hand port's args= gives the real shape
                continue
            pk.append(("val", k, g.sizeof(t), g.host(t)))
    sret = None
    rt = norm(ret or "void")
    if rt not in ("void",) and not rt.endswith("*") and not rt.endswith("&") and g.kind(rt) == "r":
        # MSVC i686 returns a class with constructors (hkBool) through a hidden pointer: the first stack slot, the
        # callee stores the value there and returns the pointer in eax. The native function returns the value.
        sret = g.rec(rt)["size"]
        lv = g.rec(rt)["leaves"]                           # the result type's own leaves (floats of a vector result)
        regions.append(("sret", sret, lv if lv else [(0, sret, "i")]))
        pk.insert(0, ("ptr", len(regions) - 1, 4, "sret"))
    d = {"code": code, "rhost": rhost, "sig": sig, "model": model, "cls": cls, "regions": regions, "pk": pk,
            "sret": sret,
            "ret": norm(ret or "void"), "ret_kind": ("sret" if sret else "void" if rhost == "void" else "x87"
                                                    if rhost == "double" else "int"),
            "ret_size": 0 if rhost == "void" else 4 if rhost in ("fnvg::gaddr",) else
            (g.sizeof(norm(ret)) if rhost != "double" else 8), "qname": info["qname"], "symbol": info["symbol"],
            "unit": info["unit"], "f2i": g.f2i}
    if sret:
        d["ret_size"] = 4                                   # eax: the result pointer
    return d


def render(addr, g, name=None):
    name = name or "g_%08x" % addr
    args = ", ".join(["fnvg::Mem m"] + g["sig"])
    return f"{g['rhost']} {name}({args})\n{g['code']}"


def main():
    import argparse
    ap = argparse.ArgumentParser()
    ap.add_argument("addr")
    ap.add_argument("--model", choices=("x87", "x87r", "sse"))
    a = ap.parse_args()
    import liftoracle
    addr = int(a.addr, 16)
    lifted = liftoracle.Lifted()
    t = lifted.body(addr)[1] or ""
    try:
        g = generate(addr, do.Units(), t, a.model)
    except Refuse as e:
        print("refused:", e)
        return
    print(render(addr, g))
    print("// model", g["model"], "regions", [(w, s) for w, s, _ in g["regions"]], "params", g["pk"])


if __name__ == "__main__":
    main()
