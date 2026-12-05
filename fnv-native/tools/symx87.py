#!/usr/bin/env python3
"""Symbolic x87 evaluation of a lifted body along one path: which source value every x87 register, stack local and
output holds, with each float rounding point (f32{..} = stored to a float and reloaded) and the exact operand order.
For hand-porting long x87 code. Integer registers are tracked as symbolic pointers: ecx starts as `this`, the stack
arguments are arg0, arg1, ... (the first stack slot above the return address is arg0), a pointer loaded from memory is
named after where it came from (this[0x24], arg1[0x8]); ebp frames and indexed addresses are followed. Stores through
any pointer are reported; fields of `this` use the NiCamera names below when they apply, else this[0xNN].
Statements outside the modelled forms are reported UNHANDLED on stderr (SSE ops, flags arithmetic).
usage: python3 -I tools/symx87.py <lifted body .txt> <line ranges, e.g. 1-106,185-283> <rdata.bin>
"""
import re
import struct
import sys

lines = open(sys.argv[1]).read().split("\n")
RANGES = [tuple(map(int, r.split("-"))) for r in sys.argv[2].split(",")]
rd = open(sys.argv[3], "rb").read()
va, n = struct.unpack("<II", rd[:8])
CAMERA = {}
for r in range(3):
    for c in range(3):
        CAMERA[0x68 + r * 0xc + c * 4] = f"Rot[{r}][{c}]"
CAMERA.update({0x8c: "Loc.x", 0x90: "Loc.y", 0x94: "Loc.z", 0xdc: "fL", 0xe0: "fR", 0xe4: "fT", 0xe8: "fB",
               0xec: "fN", 0xf0: "fF", 0xf4: "ortho"})
USE_CAMERA = "UpdateWorldToCamera" in open(sys.argv[1]).read() or "0x00a70ba0" in open(sys.argv[1]).read()


def rdata_d(a):
    return struct.unpack("<d", rd[8 + a - va: 16 + a - va])[0] if va <= a < va + n else None


def rdata_f(a):
    return struct.unpack("<f", rd[8 + a - va: 12 + a - va])[0] if va <= a < va + n else None


class P:                                                   # a symbolic pointer: base name + byte offset (+ index text)
    def __init__(self, base, off=0, idx="", loaded=False):
        self.base, self.off, self.idx, self.loaded = base, off, idx, loaded

    def __add__(self, k):
        return P(self.base, self.off + k, self.idx)

    def name(self):
        if self.loaded and self.off == 0 and not self.idx:
            return self.base                               # a value loaded from memory, used as itself
        if self.base == "this" and not self.idx and USE_CAMERA and self.off in CAMERA:
            return CAMERA[self.off]
        if self.base == "abs":
            return f"[{self.off:#x}]"
        return f"{self.base}[{self.idx}{self.off:#x}]"

    def __repr__(self):
        return f"&{self.name()}"


REG = {"ecx": P("this"), "esp": P("esp0", 0), "ebp": "?", "eax": "?", "edx": "?", "ebx": "?", "esi": "?", "edi": "?"}
STACK = {}                                                 # (frame base, offset) -> value (P, str)
for k in range(16):
    STACK[("esp0", 4 + 4 * k)] = P(f"arg{k}")
STACKB = ("esp0", "espA")                                  # the entry frame; the 16-aligned frame after and esp, -16
X = {i: "?" for i in range(8)}
OUT, CMP, MEMF = {}, [], {}                                # stores through pointers; compares; float memory written


def num(t):
    return int(t.rstrip("u"), 16) if t.startswith("0x") else int(t)


def addr(e):
    """(uint32_t)(0u + s.REG [+ s.REG2*K] [+ N] [- N]) or (uint32_t)(0u + N) -> P."""
    m = re.fullmatch(r"\(uint32_t\)\(0u(?: \+ s\.(e[a-z]{2}))?(?: \+ s\.(e[a-z]{2})(?:\*(\d))?)?(?: ([+-]) (0x[0-9a-f]+u?|\d+))?\)", e)
    if not m:
        raise ValueError(e)
    base, idx, scale, sign, k = m.groups()
    off = (num(k) if k else 0) * (-1 if sign == "-" else 1)
    if base is None:
        return P("abs", off)
    b = REG.get(base, "?")
    if not isinstance(b, P):
        b = P(f"<{base}?>")
    p = b + off
    if idx:
        p = P(p.base, p.off, f"{idx}*{scale or 1}+")
    return p


def load_f(kind, p):
    if p.base == "abs":
        v = rdata_d(p.off) if kind == "MD" else rdata_f(p.off)
        return repr(v) if v is not None else f"{kind}[{p.off:#x}]"
    if p.base in STACKB and not p.idx:
        v = STACK.get((p.base, p.off))
        if v is None:
            return f"[{p.base}{p.off:+#x}]?"
        return v.name() if isinstance(v, P) else v
    key = (p.base, p.off, p.idx)
    return MEMF.get(key, p.name())


def load_i(p):
    if p.base in STACKB and not p.idx:
        v = STACK.get((p.base, p.off))
        return v if v is not None else f"[{p.base}{p.off:+#x}]?"
    return P(p.name(), loaded=True)                        # a value/pointer loaded from memory: named after its slot


MEMRE = r"(MF|MD)\((\(uint32_t\)\(0u[^()]*\))\)"


def val(e):
    e = e.strip()
    while e.startswith("(") and e.endswith(")"):
        depth, ok = 0, True
        for ch in e[1:-1]:
            depth += ch == "("
            depth -= ch == ")"
            if depth < 0:
                ok = False
                break
        if not ok:
            break
        e = e[1:-1].strip()
    m = re.fullmatch(MEMRE, e)
    if m:
        return load_f(m.group(1), addr(m.group(2)))
    m = re.fullmatch(r"x87_(\d)", e)
    if m:
        return X[int(m.group(1))]
    m = re.fullmatch(r"-(x87_\d)", e)
    if m:
        return f"-({val(m.group(1))})"
    m = re.fullmatch(r"(x87_\d|" + MEMRE + r") ([-+*/]) (x87_\d|" + MEMRE + r")", e)
    if m:
        parts = re.split(r" ([-+*/]) ", e, maxsplit=1)
        return f"({val(parts[0])} {parts[1]} {val(parts[2])})"
    m = re.fullmatch(r"fabs\((x87_\d)\)", e)
    if m:
        return f"fabs({val(m.group(1))})"
    m = re.fullmatch(r"sqrt\((x87_\d)\)", e)
    if m:
        return f"sqrt({val(m.group(1))})"
    if re.fullmatch(r"[0-9.]+", e):
        return e
    return f"<{e}>"


def store(p, v):
    if p.base in STACKB and not p.idx:
        STACK[(p.base, p.off)] = v
    else:
        OUT[(p.base, p.off, p.idx)] = (p.name(), v)
        if isinstance(v, str):
            MEMF[(p.base, p.off, p.idx)] = v


seq = [(ln, lines[ln - 1]) for a, b in RANGES for ln in range(a, b + 1)]
for ln, raw in seq:
    st = raw.split("  //")[0].strip()
    asm = raw.split("//")[-1].strip() if "//" in raw else ""
    if not st or re.match(r"^L_[0-9a-f]+:", st):
        continue
    try:
        m = re.match(r"\{ uint32_t a_ = s\.esp, b_ = (0x[0-9a-f]+u?|\d+), r_ = a_ ([-+]) b_;", st)
        if m:
            REG["esp"] = REG["esp"] + (-num(m.group(1)) if m.group(2) == "-" else num(m.group(1)))
            continue
        if re.match(r"\{ uint32_t r_ = \(s\.esp\) & \(0xfffffff0u\);", st):      # and esp, -16: a new aligned frame
            REG["esp"] = P("espA", 0)
            continue
        if re.match(r"^\{ uint32_t r_ = [^;]*; LOGICF\(r_, \d+\); \}$", st) or re.match(r"^\{ uint32_t a_ = [^;]*, b_ = [^;]*, r_ = a_ - b_; SUBF\([^;]*\); \}$", st):
            continue                                       # test / cmp without a result: flags for the next branch
        if "FSW_AT(" in st or re.match(r"\{ uint32_t r_ = \(s\.e[a-z]{2}\) & \(", st) and "LOGICF" in st and "s.e" not in st.split(";")[2]:
            continue                                       # fnstsw / test: branch-condition plumbing (compares are recorded)
        m = re.fullmatch(r"PUSH\(s\.(e[a-z]{2})\);", st)
        if m:
            REG["esp"] = REG["esp"] + -4
            store(REG["esp"], REG[m.group(1)])
            continue
        m = re.fullmatch(r"s\.(e[a-z]{2}) = \(uint32_t\)\(POP\(\)\);", st)
        if m:
            REG[m.group(1)] = STACK.get((REG["esp"].base, REG["esp"].off), "?")
            REG["esp"] = REG["esp"] + 4
            continue
        m = re.fullmatch(r"s\.(e[a-z]{2}) = \(uint32_t\)\(s\.(e[a-z]{2})\);", st)
        if m:
            REG[m.group(1)] = REG[m.group(2)]
            continue
        m = re.fullmatch(r"s\.(e[a-z]{2}) = \(uint32_t\)\(M32\((\(uint32_t\)\(0u[^()]*\))\)\);", st)
        if m:
            REG[m.group(1)] = load_i(addr(m.group(2)))
            continue
        m = re.fullmatch(r"s\.(e[a-z]{2}) = \(uint32_t\)\((\(uint32_t\)\(0u[^()]*\))\);", st)    # lea
        if m:
            REG[m.group(1)] = addr(m.group(2))
            continue
        m = re.fullmatch(r"M32\((\(uint32_t\)\(0u[^()]*\))\) = \(uint32_t\)\(s\.(e[a-z]{2})\);", st)
        if m:
            store(addr(m.group(1)), REG[m.group(2)])
            continue
        m = re.fullmatch(r"FNV_SL\(\w+, s\.ebp ([-+]) (0x[0-9a-f]+u?), [^)]*\) = \(uint32_t\)\(s\.(e[a-z]{2})\);", st)
        if m:
            store(REG["ebp"] + (num(m.group(2)) * (-1 if m.group(1) == "-" else 1)), REG[m.group(3)])
            continue
        m = re.fullmatch(r"s\.(e[a-z]{2}) = \(uint32_t\)\(FNV_SL\(\w+, s\.ebp ([-+]) (0x[0-9a-f]+u?), [^)]*\)\);", st)
        if m:
            p = REG["ebp"] + (num(m.group(3)) * (-1 if m.group(2) == "-" else 1))
            REG[m.group(1)] = STACK.get((p.base, p.off), "?")
            continue
        m = re.fullmatch(r"\{ double v_ = x87_(\d); x87_(\d) = \(v_\); \}", st)
        if m:
            X[int(m.group(2))] = X[int(m.group(1))]
            continue
        m = re.fullmatch(r"\{ double v_ = x87_(\d); x87_(\d) = x87_(\d); x87_(\d) = v_; \}", st)
        if m:
            a, b, c, d = map(int, m.groups())
            t = X[a]
            X[b] = X[c]
            X[d] = t
            continue
        m = re.fullmatch(r"x87_(\d) = (.*?);(?: \(void\)0;)*", st)
        if m:
            X[int(m.group(1))] = val(m.group(2))
            continue
        m = re.fullmatch(r"MF\((\(uint32_t\)\(0u[^()]*\))\) = \(float\)x87_(\d);(?: \(void\)0;)*", st)
        if m:
            store(addr(m.group(1)), f"f32{{{X[int(m.group(2))]}}}")
            continue
        m = re.fullmatch(r"MD\((\(uint32_t\)\(0u[^()]*\))\) = \(double\)x87_(\d);(?: \(void\)0;)*", st)
        if m:
            store(addr(m.group(1)), f"f64{{{X[int(m.group(2))]}}}")
            continue
        m = re.match(r"FCOMI?\(x87_(\d), x87_(\d)\)", st)
        if m:
            CMP.append(f"line {ln}: {asm}: compare {X[int(m.group(1))]}  vs  {X[int(m.group(2))]}")
            continue
        m = re.match(r"FCOMI?\(x87_(\d), (.*)\);", st)
        if m:
            CMP.append(f"line {ln}: {asm}: compare {X[int(m.group(1))]}  vs  {val(m.group(2))}")
            continue
        if st.startswith(("void f_", "{ RETURN", "FNV_ENTER", "FnvLocal", "const int x87_base", "if (", "goto ",
                          "uint32_t sl_", "FNV_SLA", "FNV_SLL", "fnv_trap", "}")) or "SUBF" in st or st == "{":
            continue
        print("UNHANDLED", ln, st[:120], file=sys.stderr)
    except ValueError as e:
        print("UNHANDLED", ln, st[:120], f"(address {e})", file=sys.stderr)


def simp(e):
    e = str(e)
    e = re.sub(r"f32\{([A-Za-z_]\w*(?:\[[^\]{}]*\])*(?:\.[xyz])?)\}", r"\1", e)
    return e


print(f"state after lines {sys.argv[2]}; esp = {REG['esp'].base}{REG['esp'].off:+#x}")
for i in range(8):
    if X[i] != "?":
        print(f"  x87_{i} = {simp(X[i])}")
for r in ("eax", "ecx", "edx", "ebx", "esi", "edi"):
    if REG[r] != "?" and not (r == "ecx" and isinstance(REG[r], P) and REG[r].base == "this" and REG[r].off == 0):
        print(f"  {r} = {REG[r]!r}" if isinstance(REG[r], P) else f"  {r} = {REG[r]}")
for (b, o) in sorted(k for k in STACK if not (k[0] == "esp0" and k[1] >= 4)):
    v = STACK[(b, o)]
    rel = f"esp{o - REG['esp'].off:+#x}" if b == REG["esp"].base else f"{b}{o:+#x}"
    print(f"  [{rel}] = {simp(v.name() if isinstance(v, P) else v)}")
if CMP:
    print("float compares, in order (fcom/fucom: the branch after each reads its flags):")
    for c in CMP:
        print("  " + simp(c))
if OUT:
    print("stores through pointers (f32{..} = rounded to float at the store):")
    for (b, o, ix), (nm, v) in sorted(OUT.items(), key=lambda kv: (kv[0][0], kv[0][1])):
        rc = f" = m_aafWorldToCam[{(o - 0x9c) // 16}][{((o - 0x9c) % 16) // 4}]" if USE_CAMERA and b == "this" and 0x9c <= o < 0xdc and not ix else ""
        print(f"  {nm}{rc} = {simp(v.name() if isinstance(v, P) else v)}")
