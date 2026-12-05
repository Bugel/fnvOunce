#!/usr/bin/env python3
"""Differential oracle, generated per function: the decomp body (i686, freestanding, the oracle's float flags) vs the
LP64 port's definition at the same address, on the same seeded inputs. Compares the return bytes, every
argument/this object's bytes and a hash of the whole guarded page around each object, bit for bit.

FAIL-CLOSED: a function is graded only when the generator can capture its whole effect. Every other function gets
`excluded` with the reasons; it is never passed. Conditions:
- signature:
  - scalar params/return of fixed size (no `long`, it differs between i686 and LP64);
  - flat-POD records by value, reference or pointer, where flat-POD means: no vtable, no pointers, no bitfields, no
    virtual bases, and the same leaf layout on both sides (offset, size, kind);
  - `this` of such a record;
  - no constructors, templates, varargs or reference returns;
- AST: no inline asm, no integer-to-pointer casts, no variable array indexing or pointer arithmetic through
  parameters, no throw;
- machine code (the relocations and instructions of everything reachable from the trampoline, on both sides):
  - no data symbols except literal pools (.rodata.cst*), so no globals at all;
  - no calls out except memcpy/memset/memmove;
  - no indirect calls or jumps, no syscalls;
- runtime: both programs run twice to the same output; the i686 run must not crash. Each object sits mid-page
  between PROT_NONE pages, so any stray access outside its page faults.

usage: python3 -I tools/difforacle.py [--targets 0xADDR,...|sample] [--candidate FILE] [--vectors N] [--json OUT]
  --candidate FILE  splice FILE's text over the port's definition (as tools/autoport.py does) and grade it
"""
import argparse
import hashlib
import json
import os
import random
import re
import shutil
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
TOP = os.path.dirname(ROOT)
DECOMP = os.path.join(TOP, "fnv_decomp")
WORK = os.path.join(ROOT, "build", "difforacle", "p%d" % os.getpid())   # per process
sys.path.insert(0, HERE)

# the standalone oracle's flags (Makefile ORACLE32/ORACLE_FLAGS), plus what the machine-code checks need
I686 = ["clang++", "--target=i686-linux-gnu", "-msse2", "-mfpmath=sse", "-ffreestanding", "-std=c++17", "-O1",
        "-ffp-contract=off", "-fno-math-errno", "-fno-exceptions", "-fno-rtti", "-w", "-fms-extensions",
        "-fno-stack-protector", "-fno-pic", "-fno-jump-tables", "-ffunction-sections", "-fdata-sections"]
# the decomp side is compiled for the MSVC target (its own dialect: calling conventions, layouts, permissive
# parsing), linked by lld-link into a fixed-base PE image that the i686 Linux runtime maps and calls (cdecl both sides)
MSVC = ["clang++", "--target=i686-pc-windows-msvc", "-fms-extensions", "-fms-compatibility", "-std=c++17", "-O1",
        "-msse2", "-mfpmath=sse", "-ffp-contract=off", "-fno-math-errno", "-fno-exceptions", "-fno-rtti", "-w",
        "-fno-jump-tables", "-ffunction-sections", "-fdata-sections", "-fno-stack-protector", "-D_X86_=1",
        "-isystem", os.path.join(ROOT, "tests", "difforacle", "msvc_sys"), "-isystem", "/usr/i686-w64-mingw32/include",
        "-I" + os.path.join(DECOMP, "include")]
PE_BASE = 0x20000000
EXE_DATA = None
SYS32 = os.path.join(ROOT, "build", "rewrite_sys32")            # an empty gnu/stubs-32.h (see rewrite_lp64.py)
SYSINC = ["-isystem", SYS32, "-isystem", "/usr/include/c++/14", "-isystem", "/usr/include/x86_64-linux-gnu/c++/14",
          "-isystem", "/usr/include/x86_64-linux-gnu", "-isystem", "/usr/include"]
HOST = ["g++", "-std=c++20", "-O2", "-ffp-contract=off", "-fno-strict-aliasing", "-fno-stack-protector", "-fno-pic",
        "-no-pie", "-fno-jump-tables", "-ffunction-sections", "-fdata-sections", "-w"]
def port_sources(port_root):
    """The port library as the vector test links it: every src/*.cpp, with the deterministic math backend
    (NiMathPortable) instead of libm's (NiMathLibm)."""
    return sorted("src/" + f for f in os.listdir(os.path.join(port_root, "src"))
                  if f.endswith(".cpp") and f != "NiMathLibm.cpp")
ALLOWED_CALLS = {"memcpy", "memset", "memmove", "_memcpy", "_memset", "_memmove"}
# port side only: libm functions IEEE 754 specifies exactly (correctly rounded / exact), so their results are
# deterministic everywhere. Their one side effect is errno, which no compared output depends on.
EXACT_LIBM = {"sqrt", "sqrtf", "fabs", "fabsf", "floor", "floorf", "ceil", "ceilf", "trunc", "truncf", "copysign",
              "copysignf"}

SCALARS = {  # spelling -> (size, kind); kind f = float, i = integer, b = bool
    "float": (4, "f"), "double": (8, "f"), "bool": (1, "b"), "char": (1, "i"), "signed char": (1, "i"),
    "unsigned char": (1, "i"), "short": (2, "i"), "unsigned short": (2, "i"), "int": (4, "i"),
    "unsigned int": (4, "i"), "long long": (8, "i"), "unsigned long long": (8, "i"), "__int64": (8, "i"),
    "unsigned __int64": (8, "i"), "wchar_t": (None, None),
}


def run(cmd, **kw):
    return subprocess.run(cmd, capture_output=True, text=True, **kw)


# ---- AST ------------------------------------------------------------------------------------------------------------
def json_objects(s):
    dec, i, out = json.JSONDecoder(), 0, []
    while True:
        j = s.find("{", i)
        if j < 0:
            return out
        o, i = dec.raw_decode(s, j)
        out.append(o)


def walk(node):
    yield node
    for c in node.get("inner", []) or []:
        yield from walk(c)


def ast_filter(cmd, src, name):
    r = run(cmd + ["-fsyntax-only", "-Xclang", "-ast-dump=json", "-Xclang", "-ast-dump-filter=" + name, src])
    return json_objects(r.stdout), r.stderr


def body_reasons(fn):
    """AST checks over the definition's body (fail-closed reasons; empty = clean). Array indices and pointer offsets
    are allowed only when they derive from constants and untainted locals (loop counters); a local is tainted when
    it is ever given a value that involves a parameter, a member, a dereference or a call."""
    why = set()
    params = {p.get("id") for p in fn.get("inner", []) if p.get("kind") == "ParmVarDecl"}
    locals_init, assigns = {}, []
    for n in walk(fn):
        if n.get("kind") == "VarDecl" and n.get("inner"):
            locals_init[n["id"]] = n["inner"]
        if n.get("kind") in ("BinaryOperator", "CompoundAssignOperator") and n.get("opcode", "").endswith("=") and \
                n.get("opcode") not in ("==", "!=", "<=", ">="):
            lhs = n["inner"][0]
            if lhs.get("kind") == "DeclRefExpr":
                assigns.append((lhs.get("referencedDecl", {}).get("id"), n["inner"][1:]))
    tainted = set(params)

    def dirty(nodes):
        for x in nodes:
            for y in walk(x):
                k = y.get("kind", "")
                if k == "DeclRefExpr":
                    d = y.get("referencedDecl", {})
                    if d.get("id") in tainted or (d.get("kind") == "VarDecl" and d.get("id") not in locals_init
                                                  and d.get("id") not in {i for i, _ in assigns}):
                        return True                        # a parameter, a tainted local or a global/static
                elif k in ("MemberExpr", "CallExpr", "CXXMemberCallExpr", "CXXOperatorCallExpr", "ArraySubscriptExpr") \
                        or (k == "UnaryOperator" and y.get("opcode") == "*") or k == "CXXThisExpr":
                    return True
        return False
    changed = True
    while changed:
        changed = False
        for vid, init in list(locals_init.items()) + assigns:
            if vid not in tainted and dirty(init):
                tainted.add(vid)
                changed = True
    for n in walk(fn):
        k = n.get("kind", "")
        if k in ("GCCAsmStmt", "MSAsmStmt"):
            why.add("inline asm")
        elif k in ("CXXThrowExpr", "CXXTryStmt"):
            why.add("exceptions")
        elif k.endswith("CastExpr") and n.get("castKind") == "IntegralToPointer":
            why.add("integer-to-pointer cast")
        elif k == "ArraySubscriptExpr":
            if dirty(n["inner"][1:2]):
                why.add("array index from data")
        elif k in ("BinaryOperator", "CompoundAssignOperator") and n.get("opcode") in ("+", "-", "+=", "-="):
            ops = n.get("inner", [])
            ptr = [o for o in ops if "*" in o.get("type", {}).get("qualType", "")]
            if ptr and len(ptr) < len(ops) and dirty([o for o in ops if o not in ptr]):
                why.add("pointer offset from data")
            elif len(ptr) == 2 and n.get("opcode") == "-":
                pass                                       # pointer difference: an integer, no access
        elif k == "UnaryOperator" and n.get("opcode") in ("++", "--") and "*" in n.get("type", {}).get("qualType", ""):
            why.add("pointer increment")
    return sorted(why)


# ---- types ----------------------------------------------------------------------------------------------------------
def classify(qt):
    """('scalar', spelling) / ('rec', name, mode) with mode val|ref|ptr / ('void',) / (None, reason)."""
    t = re.sub(r"__attribute__\(\(\w+\)\)", "", qt).strip()
    if t == "void":
        return ("void",)
    mode = "val"
    if t.endswith("&&"):
        return (None, "rvalue reference")
    if t.endswith("&"):
        mode, t = "ref", t[:-1].strip()
    elif t.endswith("*"):
        mode, t = "ptr", t[:-1].strip()
    if "*" in t or "&" in t or "[" in t or "(" in t:
        return (None, "pointer to pointer/array/function: " + qt)
    t = re.sub(r"\b(const|volatile|class|struct|union)\b", "", t).strip()
    t = re.sub(r"\s+", " ", t)
    if t in SCALARS:
        if SCALARS[t][0] is None:
            return (None, "scalar with ABI-dependent size: " + t)
        return ("scalar", t, mode)
    if t in ("long", "unsigned long", "long double"):
        return (None, f"`{t}` differs between i686 and LP64")
    if t == "void":
        return (None, "void pointer")
    if "<" in t:
        return (None, "template type: " + t)
    if re.fullmatch(r"[A-Za-z_][\w:]*", t):
        return ("rec", t, mode)
    return (None, "unhandled type: " + qt)


def layouts(dump):
    """Record name (as printed) -> (size, [(offset, size, kind)]) or (None, reason). Flat-POD only."""
    out, lines = {}, dump.split("\n")
    i = 0
    while i < len(lines):
        if not lines[i].startswith("*** Dumping AST Record Layout"):
            i += 1
            continue
        block = []
        i += 1
        while i < len(lines) and not lines[i].startswith("*** Dumping"):
            block.append(lines[i])
            i += 1
        rows = [l for l in block if "|" in l]
        if not rows:
            continue
        m = re.match(r"^\s*0 \| (class|struct|union) (.+?)\s*$", rows[0])
        if not m:
            continue
        name = m.group(2)
        size = None
        for l in rows:
            s = re.search(r"\[sizeof=(\d+)", l)
            if s:
                size = int(s.group(1))
        ents = []                                          # (depth, offset, decl)
        bad = None
        for l in rows[1:]:
            mm = re.match(r"^\s*(\S+) \| ( *)(.*?)\s*$", l)
            if not mm:
                continue
            off, ind, decl = mm.group(1), len(mm.group(2)), mm.group(3)
            if not off.isdigit():
                bad = bad or ("bitfield" if ":" in off else None)
                continue
            if "vtable pointer" in decl or "vbtable" in decl or "vftable" in decl:
                bad = "vtable"
            if "(virtual base)" in decl:
                bad = "virtual base"
            ents.append((ind, int(off), decl))
        if bad:
            out.setdefault(name, (None, bad))
            continue
        leaves, bad = flatten(ents, 0, len(ents))
        if bad:
            out.setdefault(name, (None, bad))
            continue
        covered = sum(s for _, s, _ in leaves)
        if size is None or covered != size:
            out.setdefault(name, (None, f"padding or unparsed members ({covered} of {size} bytes)"))
            continue
        out.setdefault(name, (size, sorted(leaves)))
    return out


def same_layout(la, lb):
    """Same size and the same leaves at the same offsets; a raw leaf (a union of scalar views) matches a float or
    integer leaf of its size."""
    if la[0] != lb[0] or len(la[1]) != len(lb[1]):
        return False
    for (oa, sa, ka), (ob, sb, kb) in zip(la[1], lb[1]):
        if oa != ob or sa != sb or (ka != kb and "r" not in (ka, kb)):
            return False
    return True


def flatten(ents, lo, hi):
    """Leaves [(offset, size, kind)] of entries lo..hi (one nesting level and what is below), or ([], reason)."""
    leaves, j = [], lo
    while j < hi:
        ind, off, decl = ents[j]
        k = j + 1
        while k < hi and ents[k][0] > ind:
            k += 1
        if k > j + 1:                                      # a nested record, union or base
            if re.match(r"^union\b", decl):
                members, m = [], j + 1
                while m < k:
                    mi = ents[m][0]
                    n = m + 1
                    while n < k and ents[n][0] > mi:
                        n += 1
                    sub, why = flatten(ents, m, n)
                    if why:
                        return [], why
                    members.append(sub)
                    m = n
                shape = {tuple((o, s) for o, s, _ in mem) for mem in members}
                if len(shape) != 1:
                    return [], "union whose members split it differently"
                kinds = [{mem[i][2] for mem in members} for i in range(len(members[0]))]
                leaves += [(o, s, ks.pop() if len(ks) == 1 else "r") for (o, s, _), ks in zip(members[0], kinds)]
            else:
                sub, why = flatten(ents, j + 1, k)
                if why:
                    return [], why
                leaves += sub
            j = k
            continue
        sc = leaf_of(decl)
        if sc is None:
            return [], "member " + decl
        for e in range(sc[2]):
            leaves.append((off + e * sc[0], sc[0], sc[1]))
        j += 1
    return leaves, None


def leaf_of(decl):
    """'float [3][3] m_pEntry' -> (4, 'f', 9); 'int x' -> (4, 'i', 1); None if not a scalar (array)."""
    m = re.match(r"^(.*?)((?:\s*\[\d+\])*)\s+\w+$", decl)
    if not m:
        return None
    t = re.sub(r"\b(const|volatile)\b", "", m.group(1)).strip()
    t = re.sub(r"\s+", " ", t)
    if t not in SCALARS or SCALARS[t][0] is None:
        return None
    n = 1
    for d in re.findall(r"\[(\d+)\]", m.group(2)):
        n *= int(d)
    return (SCALARS[t][0], SCALARS[t][1], n)


# ---- machine code ---------------------------------------------------------------------------------------------------
def elf_symbols(o):
    """name -> (type, section name or 'UND') for one object."""
    secs = {}
    for l in run(["llvm-readelf", "-SW", o]).stdout.split("\n"):
        m = re.match(r"^\s*\[\s*(\d+)\]\s+(\S+)", l)
        if m:
            secs[m.group(1)] = m.group(2)
    out = {}
    for l in run(["llvm-readelf", "-sW", o]).stdout.split("\n"):
        f = l.split()
        if len(f) >= 8 and f[0].endswith(":"):
            ndx = f[6]
            sec = "UND" if ndx == "UND" else secs.get(ndx, ndx)
            if sec != "UND" or f[7] not in out:
                out[f[7]] = (f[3], sec)
    return out


def coff_symbols(o):
    """name -> (type, section name or 'UND') for one COFF object."""
    secs = {}
    for l in run(["llvm-objdump", "-h", o]).stdout.split("\n"):
        m = re.match(r"^\s*(\d+)\s+(\S+)\s+[0-9a-f]+", l)
        if m:
            secs[int(m.group(1)) + 1] = m.group(2)
    out = {}
    for l in run(["llvm-objdump", "-t", o]).stdout.split("\n"):
        m = re.match(r"^\[\s*\d+\]\(sec\s+(-?\d+)\)\(fl 0x\w+\)\(ty\s+(\w+)\)\(scl\s+(\w+)\) \(nx \d+\) 0x[0-9a-f]+ (\S+)", l)
        if m:
            sec = int(m.group(1))
            name = m.group(4)
            t = "FUNC" if m.group(2) == "20" else "OBJECT"
            if sec <= 0:
                if name not in out:
                    out[name] = ("NOTYPE", "UND" if sec == 0 else "ABS")
            else:
                out[name] = (t if not name.startswith(".") else "SECTION", secs.get(sec, str(sec)))
    return out


def asm_functions(asm_text):
    """Functions (by symbol) whose assembly contains an inline-asm block (#APP), from a -S listing (COFF or ELF)."""
    names, out, cur, pending = set(), set(), None, None
    for l in asm_text.split("\n"):
        m = re.match(r'^\s*\.def\s+"?([^";]+)"?;', l)
        if m:
            pending = m.group(1)                           # COFF: .def name; .scl n; .type 32 (a function); .endef
        if pending and re.search(r"\.type\s+32;", l):
            names.add(pending)
        if ".endef" in l:
            pending = None
        m = re.match(r'^\s*\.type\s+"?([^",]+)"?,\s*@function', l)
        if m:
            names.add(m.group(1))
    for l in asm_text.split("\n"):
        m = re.match(r'^"?([^"\s:]+)"?:', l)
        if m and m.group(1) in names:
            cur = m.group(1)
        elif "#APP" in l and cur:
            out.add(cur)
    return out


def compile_obj(cmd, src, obj):
    """Compile src to obj, and record which of its functions contain inline asm (a second, -S compile)."""
    c = run(cmd + ["-c", src, "-o", obj])
    if c.returncode:
        return c
    a = run(cmd + ["-S", src, "-o", "-"])
    ASM_FUNCS[obj] = asm_functions(a.stdout) if a.returncode == 0 else None
    return c


ASM_FUNCS = {}                                             # object -> functions with inline asm (None: unknown)
LAST_CLOSURE = {}                                          # the last closure walk: its functions' code and the set seen
# SSE instructions whose result can underflow (what MXCSR.FTZ changes); moves, compares, logic and min/max cannot
FTZ_SENSITIVE = re.compile(r"\b(?:v?(?:add|sub|mul|div|sqrt|rcp|rsqrt|dp|hadd|hsub|addsub)(?:ss|sd|ps|pd)|"
                           r"v?cvt(?:sd2ss|pd2ps))\b")


def closure_has_ftz_sensitive():
    funcs, seen = LAST_CLOSURE.get("funcs", {}), LAST_CLOSURE.get("seen", set())
    return any(FTZ_SENSITIVE.search(l) for f in seen for l in funcs.get(f, []))


def closure_reasons(objs, start, objdump="llvm-objdump", aliases=None):
    """Walk everything reachable from `start` in these ELF objects. Returns (reasons, undefined): fail-closed
    reasons (empty = clean so far) and the undefined symbols the code references (functions or data in other
    units; the caller resolves them or excludes)."""
    funcs, syms = {}, {}
    for o in objs:
        txt = run([objdump, "-dr", "--no-show-raw-insn", "-M", "intel", o]).stdout
        cur = None
        for l in txt.split("\n"):
            m = re.match(r"^[0-9a-f]+ <(.+)>:$", l)
            if m:
                cur = m.group(1)
                funcs.setdefault(cur, [])
                continue
            if l.startswith("Disassembly of section"):
                cur = None
            if cur is not None and l.strip():
                funcs[cur].append(l)
        for n, (t, sec) in (coff_symbols(o) if o.endswith(".obj") else elf_symbols(o)).items():
            if sec != "UND" or n not in syms:
                syms[n] = (t, sec)
    why, und, seen, todo = set(), set(), set(), [start]
    LAST_CLOSURE["funcs"], LAST_CLOSURE["seen"] = funcs, seen
    while todo:
        fn = todo.pop()
        if fn in seen:
            continue
        seen.add(fn)
        for o in objs:
            af = ASM_FUNCS.get(o, "missing")
            if af == "missing" or af is None:
                why.add("no inline-asm scan for " + os.path.basename(o))
            elif fn in af:
                why.add("inline asm in " + fn)
        if fn not in funcs:
            if aliases and fn in aliases:
                todo.append(aliases[fn])
            elif fn not in ALLOWED_CALLS:
                und.add(fn)
            continue
        for l in funcs[fn]:
            r = re.search(r"\b(?:R_\w+|IMAGE_REL_\w+)\s+(\S+?)(?:[+-]0x[0-9a-f]+)?$", l)
            if r:
                tgt = r.group(1)
                t, sec = syms.get(tgt, ("SECTION" if tgt.startswith(".") else "NOTYPE", tgt if tgt.startswith(".") else "UND"))
                if sec.startswith((".rodata", ".rdata", ".LCPI")):
                    continue                               # literal pools and read-only data defined here
                if sec.startswith((".data", ".bss", ".tbss", ".tdata")):
                    why.add("writable global: " + tgt)
                    continue
                if sec == "ABS":
                    why.add("absolute symbol: " + tgt)
                    continue
                if sec == "UND":
                    if aliases and tgt in aliases:
                        todo.append(aliases[tgt])
                    elif tgt not in ALLOWED_CALLS:
                        und.add(tgt)
                    continue
                if sec.startswith(".text"):
                    if t == "FUNC" or tgt in funcs:
                        todo.append(tgt)
                    else:                                  # a section-relative call: the function at that section
                        todo.append(sec.split(".text.", 1)[1] if ".text." in sec else tgt)
                    continue
                why.add(f"reference into {sec}: {tgt}")
                continue
            ins = l.split("\t")[-1] if "\t" in l else l
            if re.search(r"\b(call|jmp)\s+(?:[dq]?word ptr |qword ptr )?\[", ins) or \
                    re.search(r"\b(call|jmp)\s+(?:[re]?[a-ds][xip]|r\d+)\b", ins):
                why.add("indirect call/jump")
            if re.search(r"^\s*(int|syscall|sysenter|rdtsc|rdtscp|cpuid|hlt|in|out)\b", ins.strip()) and \
                    not ins.strip().startswith("int3"):
                why.add("system instruction: " + ins.strip())
    return sorted(why), sorted(und)


# ---- inputs ---------------------------------------------------------------------------------------------------------
# input NaNs carry distinctive payloads (never the default NaNs 0x7fc00000 / 0xffc00000): a NaN an operation
# creates can then be told apart from one it propagates
F32_SPECIAL = [0x00000000, 0x80000000, 0x3f800000, 0xbf800000, 0x7f800000, 0xff800000, 0x7fc5a5a5, 0xffd34567,
               0x7fc12345, 0x00000001, 0x80000001, 0x007fffff, 0x00800000, 0x7f7fffff, 0xff7fffff, 0x3f000000,
               0x322bcc77, 0x4b000000, 0x3f7fffff, 0x3f800001]
F64_SPECIAL = [0, 1 << 63, 0x3ff0000000000000, 0xbff0000000000000, 0x7ff0000000000000, 0xfff0000000000000,
               0x7ff8000000000000, 0xfff8000000000000, 1, 0x000fffffffffffff, 0x7fefffffffffffff, 0x3fe0000000000000]


def gen_leaf_tame(rng, size, kind):
    if kind == "b":
        return bytes([rng.getrandbits(1)])
    if kind in ("f", "r") and size == 4:
        return struct.pack("<f", rng.choice([rng.uniform(-4, 4), rng.uniform(-100, 100), rng.uniform(-1, 1)]))
    if kind == "f" and size == 8:
        return struct.pack("<d", rng.uniform(-100, 100))
    v = rng.choice([0, 1, 2, 3, 4, 7, 8, 15, 16, 100]) if rng.random() < 0.5 else rng.getrandbits(8 * size)
    return (v & ((1 << (8 * size)) - 1)).to_bytes(size, "little")


def gen_leaf(rng, size, kind):
    if kind == "b":
        return bytes([rng.getrandbits(1)])
    if kind in ("f", "r") and size == 4:
        c = rng.random()
        if c < 0.25:
            v = rng.choice(F32_SPECIAL)
        elif c < 0.55:
            v = struct.unpack("<I", struct.pack("<f", rng.uniform(-4, 4)))[0]
        elif c < 0.80:
            v = struct.unpack("<I", struct.pack("<f", rng.uniform(-1e4, 1e4)))[0]
        else:
            v = rng.getrandbits(32)
            if (v >> 23) & 0xff == 0xff and v & 0x7fffff and not v & 0x400000:
                v |= 0x400000                              # signalling NaN -> quiet (x87 returns quiet it)
            if v & 0x7fffffff == 0x7fc00000:
                v |= 1                                     # never a default NaN as input
        return struct.pack("<I", v)
    if kind == "f" and size == 8:
        c = rng.random()
        if c < 0.25:
            v = rng.choice(F64_SPECIAL)
        elif c < 0.7:
            v = struct.unpack("<Q", struct.pack("<d", rng.uniform(-1e4, 1e4)))[0]
        else:
            v = rng.getrandbits(64)
            if (v >> 52) & 0x7ff == 0x7ff and v & ((1 << 52) - 1) and not v & (1 << 51):
                v |= 1 << 51
        return struct.pack("<Q", v)
    # integers (and raw words of other sizes): edges and random
    edges = [0, 1, 2, 3, (1 << (8 * size)) - 1, 1 << (8 * size - 1), (1 << (8 * size - 1)) - 1, 0x80, 0xff, 16, 1024]
    v = rng.choice(edges) if rng.random() < 0.4 else rng.getrandbits(8 * size)
    return (v & ((1 << (8 * size)) - 1)).to_bytes(size, "little")


def gen_region(rng, size, leaves, tame=False):
    b = bytearray(size)
    for off, sz, kind in leaves:
        b[off:off + sz] = (gen_leaf_tame if tame else gen_leaf)(rng, sz, kind)
    return bytes(b)


# ---- the decomp side ------------------------------------------------------------------------------------------------
class Units:
    def __init__(self):
        d = json.load(open(os.path.join(DECOMP, "build", "units.json")))
        self.at, self.by_symbol, self.addr_of = {}, {}, {}
        for u in d["units"]:
            for f in u["functions"]:
                self.at.setdefault(int(f["address"], 16), (u["source"], f.get("symbol", "")))
                if f.get("symbol"):
                    self.by_symbol.setdefault(f["symbol"], u["source"])
                    self.addr_of.setdefault(f["symbol"], set()).add(int(f["address"], 16))
        self.ref = {}                                      # symbol -> {exe address} as the units reference it
        for u in d["units"]:
            for k, v in (u.get("symbols") or {}).items():
                self.ref.setdefault(k, set()).add(int(v, 16))
        self.objs = {}                                     # unit -> compiled MSVC-target object (or None)
        # the share of each 64 KB block's functions that come from Havok units (Havok code also sits in staging/
        # units, e.g. InvertMatrix2x2 0x00e59340)
        tot, hv = {}, {}
        for a, (unit, _) in self.at.items():
            tot[a >> 16] = tot.get(a >> 16, 0) + 1
            if "/havok/" in "/" + unit:
                hv[a >> 16] = hv.get(a >> 16, 0) + 1
        self.havok_share = {b: hv.get(b, 0) / n for b, n in tot.items()}

    def is_havok(self, addr, unit, symbol, sig_text):
        """Code that may run on a Havok worker thread (MXCSR.FTZ set): Havok units, Havok-named functions and
        types, and functions in exe blocks that are mostly Havok. Game code Havok calls back (listeners, bhk
        wrappers on workers) is not detectable here: see the FTZ note in docs."""
        if "/havok/" in "/" + unit:
            return "havok unit"
        if re.search(r"\b(?:b?hk[A-Z]\w*)", symbol + " " + sig_text):
            return "Havok name or type"
        if self.havok_share.get(addr >> 16, 0) >= 0.5:
            return "in a mostly-Havok block of the exe"
        if re.search(r"\bbhk\w*|\w*(?:Listener|Callback|Phantom|Collector|ContactPoint)\w*", symbol):
            return "a Havok callback interface or bhk wrapper (may run on a worker thread)"
        if addr in self.havok_reachable():
            return "reachable by direct calls from Havok code (may run on a worker thread)"
        return None

    def havok_reachable(self):
        """Functions reachable through direct calls (the ledger's call graph) from code the rules above call Havok.
        Indirect calls (virtual listeners) are not in the graph: the name rule stands in for them."""
        if getattr(self, "_hk_reach", None) is None:
            led = json.load(open(os.path.join(ROOT, "data", "ledger.json")))["functions"]
            # only Havok's own library code: what it can call directly is what a worker thread can reach that way
            # (Bethesda's bhk wrappers in mixed blocks call into the whole game from the main thread)
            start = [int(a, 16) for a in led if "/havok/" in "/" + self.at.get(int(a, 16), ("", ""))[0]]
            seen, todo = set(), list(start)
            while todo:
                a = todo.pop()
                for c in led.get("0x%08x" % a, {}).get("callees", []):
                    ci = int(c, 16)
                    if ci not in seen:
                        seen.add(ci)
                        todo.append(ci)
            self._hk_reach = seen
        return self._hk_reach

    def obj(self, unit):
        if unit not in self.objs:
            o = os.path.join(WORK, "units", unit.replace("/", "_") + ".obj")
            os.makedirs(os.path.dirname(o), exist_ok=True)
            c = compile_obj(MSVC, os.path.join(DECOMP, unit), o)
            self.objs[unit] = o if c.returncode == 0 else None
        return self.objs[unit]


def undname(sym):
    r = run(["llvm-undname", sym]).stdout.strip().split("\n")
    return r[-1] if r and r[-1] else sym


EXE = os.path.join(TOP, "game", "FalloutNV.exe")
SCALAR_BYTES = {"float": 4, "double": 8, "int": 4, "unsigned int": 4, "short": 2, "unsigned short": 2, "char": 1,
                "signed char": 1, "unsigned char": 1, "__int64": 8, "unsigned __int64": 8, "long": 4, "unsigned long": 4}


class Exe:
    """The player's exe (read only, on this machine): read-only constants by virtual address."""
    def __init__(self, path=EXE):
        self.b = open(path, "rb").read() if os.path.exists(path) else b""
        self.secs, self.relocs, self.base = [], set(), 0
        if not self.b:
            return
        pe = struct.unpack_from("<I", self.b, 0x3c)[0]
        nsec, opt_size = struct.unpack_from("<H", self.b, pe + 6)[0], struct.unpack_from("<H", self.b, pe + 20)[0]
        opt = pe + 24
        self.base = struct.unpack_from("<I", self.b, opt + 28)[0]
        reloc_rva, reloc_size = struct.unpack_from("<II", self.b, opt + 96 + 5 * 8)
        for i in range(nsec):
            sh = opt + opt_size + 40 * i
            name = self.b[sh:sh + 8].rstrip(b"\0").decode()
            vsize, va, rsize, rptr = struct.unpack_from("<IIII", self.b, sh + 8)
            ch = struct.unpack_from("<I", self.b, sh + 36)[0]
            self.secs.append((name, va, vsize, rsize, rptr, ch))
        off = self.file_off(reloc_rva)
        end = off + reloc_size if off is not None else 0
        while off is not None and off < end:
            page, size = struct.unpack_from("<II", self.b, off)
            if size < 8:
                break
            for k in range(8, size, 2):
                e = struct.unpack_from("<H", self.b, off + k)[0]
                if e >> 12:
                    self.relocs.add(page + (e & 0xfff))
            off += size

    def file_off(self, rva):
        for name, va, vsize, rsize, rptr, ch in self.secs:
            if va <= rva < va + max(vsize, rsize):
                return rptr + (rva - va) if rva - va < rsize else None
        return None

    def constant(self, addr, size):
        """The bytes at addr if they lie in a read-only, initialized section and no relocation touches them."""
        rva = addr - self.base
        for name, va, vsize, rsize, rptr, ch in self.secs:
            if va <= rva < va + vsize:
                if ch & 0x80000000 or not ch & 0x40:      # writable, or not initialized data
                    return None, f"{name} is writable or uninitialized"
                if any(rva - 3 <= r < rva + size for r in self.relocs):
                    return None, "a relocation (pointer) touches it"
                o = self.file_off(rva)
                if o is None or rva + size > va + rsize:
                    return None, "past the section's file data"
                return self.b[o:o + size], None
        return None, "not in any section"


def parse_undname(sym):
    """(calling convention, return text, [param texts]) of a function symbol, or None."""
    t = undname(sym)
    m = re.search(r"(__thiscall|__cdecl|__stdcall|__fastcall)\s+(.*?)\((.*)\)", t)
    if not m:
        return None
    ret = t[:m.start(1)].split(":", 1)[-1].replace("static", "").replace("virtual", "").strip()
    ps = [x.strip() for x in re.split(r",(?![^<]*>)", m.group(3)) if x.strip() and x.strip() != "void"]
    return m.group(1), ret, ps


def stack_bytes(t):
    if "*" in t or "&" in t:
        return 4
    base = re.sub(r"\b(const|volatile|class|struct|enum)\b", "", t).strip()
    base = re.sub(r"\s+", " ", base)
    if base in ("double", "__int64", "unsigned __int64"):
        return 8
    if base in SCALAR_BYTES or base == "bool":
        return 4
    return None                                            # a record by value: size unknown here


def ret_class(t):
    if not t or t == "void":
        return "void"
    if "*" in t or "&" in t:
        return "eax"
    base = re.sub(r"\b(const|volatile)\b", "", t).strip()
    if base in ("float", "double"):
        return "st0"
    if base in SCALAR_BYTES or base == "bool":
        return "eax"
    return None


def abi_compatible(caller_sym, callee_sym):
    a, b = parse_undname(caller_sym), parse_undname(callee_sym)
    if not a or not b:
        return "cannot read one of the signatures"
    if a[0] != b[0]:
        return f"calling conventions differ ({a[0]} vs {b[0]})"
    sa, sb = [stack_bytes(x) for x in a[2]], [stack_bytes(x) for x in b[2]]
    if None in sa or None in sb or sum(sa) != sum(sb):
        return "argument bytes differ or include records by value"
    ra, rb = ret_class(a[1]), ret_class(b[1])
    if caller_sym.startswith("??0"):
        ra = "void"                                        # a constructor: the caller does not need eax
    if ra is None or rb is None:
        return "record return"
    if ra != "void" and ra != rb:
        return f"return registers differ ({ra} vs {rb})"
    return None


def exe_data_obj(sym, data, wd):
    """A COFF object defining `sym` as read-only data with these bytes."""
    src = os.path.join(wd, "exedata_%s.cpp" % hashlib.sha1(sym.encode()).hexdigest()[:10])
    esc = sym.replace("\\", "\\\\").replace('"', '\\"')
    open(src, "w").write('asm(".section .rdata,\\"dr\\"\\n.globl \\"%s\\"\\n.p2align 3\\n\\"%s\\":\\n.byte %s\\n");\n'
                         % (esc, esc, ",".join(str(x) for x in data)))
    o = src[:-4] + ".obj"
    c = compile_obj(MSVC, src, o)
    return o if c.returncode == 0 else None


_FNV_INDEX = None


def fnv_index():
    """@fnv address -> [decomp file], over the whole tree (built once)."""
    global _FNV_INDEX
    if _FNV_INDEX is None:
        _FNV_INDEX = {}
        r = run(["grep", "-rnoiE", r"//\s*@fnv\s+0x[0-9a-f]{8}", os.path.join(DECOMP, "src")])
        for l in r.stdout.split("\n"):
            m = re.match(r"^(.*?):\d+://\s*@fnv\s+(0x[0-9a-fA-F]{8})", l)
            if m:
                _FNV_INDEX.setdefault(int(m.group(2), 16), []).append(m.group(1))
    return _FNV_INDEX


def extract_def(path, addr):
    """The definition annotated `// @fnv addr` in path (the oracle's extract.py rule), or None."""
    lines = open(path, encoding="utf-8", errors="replace").read().split("\n")
    pat = re.compile(r"//\s*@fnv\s+0x%08x\b" % addr, re.I)
    for i, l in enumerate(lines):
        if pat.search(l):
            break
    else:
        return None
    j = i + 1
    while j < len(lines) and (lines[j].strip().startswith("//") or lines[j].strip().startswith("#pragma") or not lines[j].strip()):
        j += 1
    out, depth, seen = [], 0, False
    for l in lines[j:]:
        out.append(l)
        code = re.sub(r"//.*", "", l)
        depth += code.count("{") - code.count("}")
        seen = seen or "{" in code
        if seen and depth == 0:
            return "\n".join(out) + "\n"
    return None


def definitions_by_name(qname):
    """Decomp definitions whose head names qname (Class::Method or a free function), as text, for symbols that no
    unit emits (inline or header-declared helpers)."""
    simple = qname.split("::")[-1]
    pat = re.compile(r"^[^;{}()]*\b" + re.escape(qname) + r"\s*\([^;]*$")
    r = run(["grep", "-rlF", qname + "(", os.path.join(DECOMP, "src"), os.path.join(DECOMP, "include")])
    out = []
    for path in sorted(r.stdout.splitlines()):
        lines = open(path, encoding="utf-8", errors="replace").read().split("\n")
        for i, l in enumerate(lines):
            if not pat.match(re.sub(r"//.*", "", l)) or l.startswith((" ", "\t")) and "::" not in l:
                continue
            body, depth, seen = [], 0, False
            for k in range(i, min(i + 400, len(lines))):
                code = re.sub(r"//.*", "", lines[k])
                if not seen and ";" in code and "{" not in code:
                    break                                  # a declaration
                body.append(lines[k])
                depth += code.count("{") - code.count("}")
                seen = seen or "{" in code
                if seen and depth == 0:
                    out.append(f'#line {i + 1} "{path}"\n' + "\n".join(body) + "\n")
                    break
    return out


def callee_text(addr):
    """The decomp definition of the function at addr, by its @fnv annotation, with a #line marker."""
    for path in fnv_index().get(addr, []):
        text = extract_def(path, addr)
        if text:
            return f'#line 1 "{path}"\n' + text
    return None


def resolve_closure(objs, units, exe, wd, rebuild=None, max_units=8):
    """Closure check from _fnv_tramp over MSVC-target objects. Undefined symbols are resolved:
    - a function defined under that symbol in units.json: its unit's object;
    - a function the exe folded with another one (the units' reference map gives its address): the unit defining
      the code at that address, under its own symbol, aliased when the two signatures are ABI-compatible;
    - read-only scalar data at an address in the exe's .rdata that no relocation touches: its bytes from the exe.
    Anything else excludes. Returns (reasons, objects, aliases)."""
    objs, aliases, extra = list(objs), {}, {}
    for _ in range(4 * max_units):
        why, und = closure_reasons(objs, "_fnv_tramp", aliases=aliases)
        if why or not und:
            return why, objs, aliases
        for sym in und:
            unit, target = units.by_symbol.get(sym), sym
            addrs = units.ref.get(sym, set())
            if not unit and rebuild and parse_undname(sym) and ("name", sym) not in extra:
                qn = re.sub(r"^.*?(?:__thiscall|__cdecl|__stdcall|__fastcall)\s+", "", undname(sym)).split("(")[0].strip()
                extra[("name", sym)] = ""                  # tried once
                hit = False
                for text in definitions_by_name(qn)[:6]:
                    extra[("def", text)] = text
                    o0 = rebuild([v for v in extra.values() if v])
                    if o0 and coff_symbols(o0).get(sym, ("", "UND"))[1] not in ("UND", "ABS"):
                        objs[0], hit = o0, True
                        break
                    del extra[("def", text)]
                if hit:
                    continue
                rebuild([v for v in extra.values() if v])
            if not unit and len(addrs) == 1 and next(iter(addrs)) in units.at:
                unit, target = units.at[next(iter(addrs))]
                bad = abi_compatible(sym, target)
                if bad:
                    return [f"{undname(sym)} is folded with {undname(target)}, but {bad}"], objs, aliases
                aliases[sym] = target
            if unit:
                o = units.obj(unit)
                if not o and rebuild:
                    # its unit does not compile: append its definition alone to the trampoline's translation unit
                    caddr = next(iter(sorted(units.addr_of.get(target, ()))), None)
                    text = callee_text(caddr) if caddr is not None else None
                    if text and caddr not in extra:
                        extra[caddr] = text
                        o0 = rebuild([v for v in extra.values() if v])
                        if o0:
                            objs[0] = o0
                            continue
                        del extra[caddr]
                        rebuild([v for v in extra.values() if v])
                if not o:
                    return [f"callee {undname(target)} is in a unit that does not compile ({unit})"], objs, aliases
                if coff_symbols(o).get(target, ("", "UND"))[1] in ("UND", "ABS"):
                    return [f"callee {undname(target)} is not emitted by its unit (inline only)"], objs, aliases
                if o not in objs:
                    objs.append(o)
                continue
            if parse_undname(sym) is None and len(addrs) == 1:
                t = undname(sym)
                m = re.match(r"^(?:\w+:\s*)?(?:static\s+)?(.*?)\s+[\w:]+$", t)
                ty = re.sub(r"\bconst\b", "", m.group(1)).strip() if m else ""
                ty = re.sub(r"\s+", " ", ty)
                if ty not in SCALAR_BYTES or "const" not in t:
                    return [f"reads data {t}: only const scalars from the exe are supported"], objs, aliases
                data, why_not = exe.constant(next(iter(addrs)), SCALAR_BYTES[ty])
                if data is None:
                    return [f"reads {t} at 0x{next(iter(addrs)):08x}: {why_not}"], objs, aliases
                o = exe_data_obj(sym, data, wd)
                if not o:
                    return [f"cannot build the constant {t}"], objs, aliases
                objs.append(o)
                continue
            if rebuild and parse_undname(sym):
                qn = re.sub(r"^.*?(?:__thiscall|__cdecl|__stdcall|__fastcall)\s+", "", undname(sym)).split("(")[0].strip()
                done = False
                for text in definitions_by_name(qn)[:6]:
                    key = ("name", text)
                    if key in extra:
                        continue
                    extra[key] = text
                    o0 = rebuild(list(extra.values()))
                    if o0 and coff_symbols(o0).get(sym, ("", "UND"))[1] not in ("UND", "ABS"):
                        objs[0] = o0
                        done = True
                        break
                    del extra[key]
                if done:
                    continue
                rebuild(list(extra.values()))
            return [f"references {undname(sym)}, which no decomp unit defines and the exe does not provide"], \
                objs, aliases
    return ["callee closure spans too many units"], objs, aliases


def pe_image(path):
    """(image base, entry RVA, image bytes) of a PE32 file, sections laid out at their RVAs."""
    b = open(path, "rb").read()
    pe = struct.unpack_from("<I", b, 0x3c)[0]
    assert b[pe:pe + 4] == b"PE\0\0"
    nsec, opt_size = struct.unpack_from("<H", b, pe + 6)[0], struct.unpack_from("<H", b, pe + 20)[0]
    opt = pe + 24
    entry, base = struct.unpack_from("<I", b, opt + 16)[0], struct.unpack_from("<I", b, opt + 28)[0]
    size, hdrs = struct.unpack_from("<I", b, opt + 56)[0], struct.unpack_from("<I", b, opt + 60)[0]
    img = bytearray(size)
    img[:hdrs] = b[:hdrs]
    for i in range(nsec):
        sh = opt + opt_size + 40 * i
        vsize, va, rsize, rptr = struct.unpack_from("<IIII", b, sh + 8)
        img[va:va + min(vsize or rsize, rsize)] = b[rptr:rptr + min(vsize or rsize, rsize)]
    return base, entry, bytes(img)


def demangled(sym):
    import worklist
    return worklist.demangle(sym)


def sig_of(fn):
    qt = fn.get("type", {}).get("qualType", "")
    qt = re.sub(r"__attribute__\(\(\w+\)\)", "", qt).strip()
    m = re.match(r"^(.*?)\s*\((.*)\)\s*(const)?\s*(noexcept)?\s*$", qt)
    ret = m.group(1).strip() if m else None
    dqt = fn.get("type", {}).get("desugaredQualType", "")
    dm = re.match(r"^(.*?)\s*\(", re.sub(r"__attribute__\(\(\w+\)\)", "", dqt)) if dqt else None
    if dm and ret and classify(ret)[0] is None and classify(dm.group(1).strip())[0] == "scalar":
        ret = dm.group(1).strip()
    # the desugared type when the parameter is spelled through a typedef (hkReal -> float); records keep their name
    params = []
    for p in fn.get("inner", []):
        if p.get("kind") == "ParmVarDecl":
            t = p.get("type", {})
            ds = t.get("desugaredQualType")
            params.append(ds if ds and classify(ds)[0] == "scalar" else t.get("qualType", ""))
    return ret, params, bool(m and m.group(3))


REDUCED = {}


def reduced_host(unit_src, addr):
    """For a unit that does not compile: a translation unit of its #includes that still compile (in order) plus
    the target's own definition. Returns its path or None."""
    key = (unit_src, addr)
    if key in REDUCED:
        return REDUCED[key]
    text = callee_text(addr)
    REDUCED[key] = None
    if not text:
        return None
    src_dir = os.path.dirname(unit_src)
    incs = re.findall(r'^\s*#\s*include\s*([<"][^>"]+[>"])', open(unit_src, encoding="utf-8", errors="replace").read(), re.M)
    incs = ['"%s"' % os.path.normpath(os.path.join(src_dir, i[1:-1])) if i.startswith('"') and
            os.path.exists(os.path.join(src_dir, i[1:-1])) else i for i in incs]
    kept = []
    path = os.path.join(WORK, "reduced", "%08x.cpp" % addr)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    for inc in incs:
        trial = kept + [inc]
        open(path, "w").write("".join(f"#include {i}\n" for i in trial))
        if run(MSVC + ["-I" + src_dir, "-fsyntax-only", path]).returncode == 0:
            kept = trial
    unit_text = open(unit_src, encoding="utf-8", errors="replace").read()
    pulled, extra_inc = [], []
    for _ in range(5):
        open(path, "w").write("".join(f"#include {i}\n" for i in kept + extra_inc) + "".join(pulled) + text)
        c = run(MSVC + ["-I" + src_dir, "-fsyntax-only", path])
        if c.returncode == 0:
            REDUCED[key] = path
            return path
        names = re.findall(r"(?:undeclared identifier|unknown type name|no type named) '(\w+)'", c.stderr)
        added = False
        for n in dict.fromkeys(names):
            decl = unit_declaration(unit_text, n)          # a stand-in type the unit itself declares
            if decl and decl not in pulled:
                pulled.append(decl)
                added = True
                continue
            hdr = run(["grep", "-rlE", r"^\s*(class|struct|enum|typedef|union)\b[^;]*\b" + re.escape(n) + r"\b",
                       os.path.join(DECOMP, "include")]).stdout.splitlines()
            if hdr and '"%s"' % hdr[0] not in extra_inc:
                extra_inc.append('"%s"' % hdr[0])
                added = True
        if not added:
            break
    return REDUCED[key]


def unit_declaration(unit_text, name):
    """The namespace-scope definition of type `name` in a unit's text (struct/class/union with its body, or a
    typedef line), for pulling a unit-local stand-in type into a reduced translation unit."""
    m = re.search(r"^(?:struct|class|union)\s+(?:__declspec\([^)]*\)\s*)?" + re.escape(name) + r"\b[^;{]*\{", unit_text, re.M)
    if m:
        depth, i = 0, m.end() - 1
        while i < len(unit_text):
            depth += {"{": 1, "}": -1}.get(unit_text[i], 0)
            if depth == 0:
                end = unit_text.find(";", i)
                return unit_text[m.start():end + 1] + "\n" if end > 0 else None
            i += 1
        return None
    m = re.search(r"^typedef\b[^;]*\b" + re.escape(name) + r"\s*;", unit_text, re.M)
    return m.group(0) + "\n" if m else None


def decomp_side(addr, units):
    """The decomp definition at addr: dict, or (None, reasons)."""
    if addr not in units.at:
        return None, ["not in units.json"]
    unit, sym = units.at[addr]
    qname = demangled(sym) if sym else ""
    if not sym or not qname:
        return None, ["no symbol"]
    src = os.path.join(DECOMP, unit)
    simple = re.split(r"::", qname.split("(")[0])[-1]
    objs, err = ast_filter(["clang++", "--target=i686-pc-windows-msvc", "-fms-extensions", "-fms-compatibility",
                            "-std=c++17", "-w", "-I" + os.path.join(DECOMP, "include")], src, simple)
    hit = [o for o in objs if o.get("mangledName") == sym and any(c.get("kind") == "CompoundStmt"
                                                                  for c in o.get("inner", []))]
    if not hit:
        e = [l for l in err.split("\n") if "error:" in l][:2]
        return None, ["decomp unit does not compile for clang: " + "; ".join(e)] if e else \
            ["definition not found in its unit (symbol " + sym + ")"]
    fn = hit[0]
    if fn["kind"] in ("CXXConstructorDecl", "CXXDestructorDecl", "CXXConversionDecl"):
        return None, [fn["kind"]]
    if fn.get("variadic"):
        return None, ["varargs"]
    ret, params, const = sig_of(fn)
    cls = None
    if fn["kind"] == "CXXMethodDecl" and fn.get("storageClass") != "static":
        cls = "::".join(re.sub(r"\(.*", "", qname).split("::")[:-1])
    if run(MSVC + ["-fsyntax-only", src]).returncode:
        red = reduced_host(src, addr)
        if not red:
            return None, ["decomp unit does not compile, and the definition alone does not either"]
        src = red
    return {"unit": unit, "src": src, "symbol": sym, "qname": re.sub(r"\(.*", "", qname), "simple": simple,
            "cls": cls, "ret": ret, "params": params, "const": const, "fn": fn}, body_reasons(fn)


# ---- the port side --------------------------------------------------------------------------------------------------
PORT_LINES = {}


def port_side(addr, port_root):
    import autoport
    slot = None
    a = "0x%08x" % addr
    hits = []
    for rel in autoport.PORT_FILES:
        if a in open(os.path.join(port_root, rel)).read().lower():
            hits.append(rel)
    if not hits:
        return None, ["no port definition carries this address"]
    tu = os.path.join(WORK, "port_ast.cpp")
    os.makedirs(WORK, exist_ok=True)
    hdrs = sorted(f for f in os.listdir(os.path.join(port_root, "include", "fnv")) if f.endswith(".h") and f != "jobs.h")
    srcs = [h for h in hits if h.endswith(".cpp")]
    open(tu, "w").write("".join(f'#include "fnv/{h}"\n' for h in hdrs) +
                        "".join(f'#include "{os.path.join(port_root, s)}"\n' for s in srcs))
    # the definition whose line carries the address or follows it within 3 lines
    cands = []
    for rel in hits:
        lines = open(os.path.join(port_root, rel)).read().split("\n")
        for i, l in enumerate(lines):
            code = re.sub(r"//.*", "", l)
            if a in l.lower() and not (";" in code and "{" not in code):   # a declaration's comment: not the slot
                cands.append((rel, i + 1))
    names = set()
    PORT_LINES.clear()
    for rel, ln in cands:
        lines = open(os.path.join(port_root, rel)).read().split("\n")
        k = ln
        while k < len(lines) and (not lines[k].strip() or lines[k].lstrip().startswith("//")):
            k += 1
        for l in lines[ln - 1:max(ln + 3, k + 2)]:
            names.update(re.findall(r"(operator\s*(?:\(\)|[^\s(]+)|~?\w+)\s*\(", re.sub(r"//.*", "", l)))
    found = []
    for nm in sorted(names):
        if nm in ("if", "for", "while", "return", "sizeof", "static_cast", "reinterpret_cast"):
            continue
        objs, _ = ast_filter(["clang++", "-std=c++20", "-w", "-I" + os.path.join(port_root, "include")], tu,
                             nm.replace(" ", ""))
        for o in objs:
            if o.get("kind") not in ("CXXMethodDecl", "FunctionDecl") or \
                    not any(c.get("kind") == "CompoundStmt" for c in o.get("inner", [])):
                continue
            loc = o.get("loc", {})
            f, line = loc.get("file", ""), loc.get("line")
            for rel, ln in cands:
                lines_ = PORT_LINES.setdefault(rel, open(os.path.join(port_root, rel)).read().split("\n"))
                k = ln                                     # the first non-comment line after the mention
                while k < len(lines_) and (not lines_[k].strip() or lines_[k].lstrip().startswith("//")):
                    k += 1
                if line and f.endswith(rel) and ln <= line <= max(ln + 3, k + 2):
                    found.append((rel, ln, line, o))
    # per address mention, the nearest definition after it
    best = {}
    for rel, ln, line, o in found:
        if (rel, ln) not in best or line < best[(rel, ln)][0]:
            best[(rel, ln)] = (line, o)
    uniq = {o.get("mangledName") or id(o): o for _, o in best.values()}
    if len(uniq) != 1:
        return None, ["port definition is ambiguous or not found (%d matches)" % len(uniq)]
    fn = next(iter(uniq.values()))
    if not fn.get("mangledName"):
        return None, ["port definition is a template member"]
    dm = run(["c++filt", fn["mangledName"]]).stdout.strip()
    qname = re.sub(r"\(.*", "", dm)
    ret, params, const = sig_of(fn)
    cls = None
    if fn["kind"] == "CXXMethodDecl" and fn.get("storageClass") != "static":
        cls = "::".join(qname.split("::")[:-1])
    simple = qname.split("::")[-1]
    return {"qname": qname, "simple": simple, "cls": cls, "ret": ret, "params": params, "const": const, "fn": fn,
            "mangled": fn["mangledName"], "file": hits}, body_reasons(fn)


# ---- harnesses ------------------------------------------------------------------------------------------------------
def arg_expr(kind, i):
    c = kind
    if c[2] == "ptr":
        return f"({c[1]}*)a[{i}]"
    return f"*({c[1]}*)a[{i}]"


def tramp(side, regions_this, kinds, ret_kind, ret_size, n_regions):
    first = 1 if side["cls"] else 0
    args = ", ".join(arg_expr(k, i + first) for i, k in enumerate(kinds))
    cq = "const " if side["const"] else ""
    callee = f"(({cq}{side['cls']}*)a[0])->{side['simple']}" if side["cls"] else side["qname"]
    call = f"{callee}({args})"
    pre = ""
    if ret_kind[0] == "void":
        body = f"    {call};\n"
    elif ret_kind[0] == "rec":
        # a record result is built straight into the guarded page: the prvalue initializes the placement-new
        # object (guaranteed elision since C++17), so the callee's return slot IS the page, and a write past the
        # end of the result lands in hashed guard bytes instead of the trampoline's stack
        pre = ("struct dorc_place {};\n"
               "inline void* operator new(decltype(sizeof 0), void* p, dorc_place) noexcept { return p; }\n"
               "inline void operator delete(void*, void*, dorc_place) noexcept {}\n")
        body = f"    ::new (a[{n_regions}], dorc_place{{}}) {ret_kind[1]}({call});\n"
    else:
        rt = ret_kind[1]
        body = f"    {rt} r = {call};\n    __builtin_memcpy(a[{n_regions}], &r, {ret_size});\n"
    return pre + 'extern "C" void fnv_tramp(void** a)\n{\n' + body + "}\n"


INPUT_NANS = []                                            # per vector of the last build: its input NaN words


def special_f32(w):
    e = (w >> 23) & 0xff
    return e == 0xff or (e == 0 and w & 0x7fffff) or abs(struct.unpack("<f", struct.pack("<I", w))[0]) > 1e4


def build_vectors(path, regions, ret_size, vectors, seed, special=None):
    rng = random.Random(seed)
    blob = bytearray()
    for v in range(vectors):
        sp = False
        tame = v < vectors // 2                            # first half: finite, normal-range values only
        made = []
        for size, leaves in regions:
            r = bytearray(gen_region(rng, size, leaves, tame=tame))
            # related inputs: a copy of an earlier region of the same layout (equality, a == a), sometimes with one
            # leaf nudged (one ulp, a sign-flipped zero, a NaN); and leaves repeating earlier leaves
            twins = [m for m in made if m[0] == size and m[1] == leaves]
            if twins and rng.random() < 0.3:
                r = bytearray(rng.choice(twins)[2])
                if rng.random() < 0.5 and leaves:
                    off, sz, kind = rng.choice(leaves)
                    w = int.from_bytes(r[off:off + sz], "little")
                    if kind in ("f", "r") and sz == 4:
                        w = rng.choice([w + 1, w - 1 if w else 1, w ^ 0x80000000, 0x7fc5a5a5 if not tame else w + 1])
                    else:
                        w = w + rng.choice([1, -1])
                    r[off:off + sz] = (w & ((1 << (8 * sz)) - 1)).to_bytes(sz, "little")
            elif rng.random() < 0.15 and len(leaves) > 1:
                for i in range(1, len(leaves)):
                    o1, s1, k1 = leaves[i]
                    o0, s0, k0 = leaves[rng.randrange(i)]
                    if s0 == s1 and rng.random() < 0.3:
                        r[o1:o1 + s1] = r[o0:o0 + s0]
            made.append((size, leaves, bytes(r)))
            r = bytes(r)
            for off, sz, kind in leaves:
                if kind in ("f", "r") and sz == 4 and special_f32(struct.unpack_from("<I", r, off)[0]):
                    sp = True
            blob += r
        if special is not None:
            special.append(sp)
            nans = set()
            for size, leaves, rb in made:
                for off, sz, kind in leaves:
                    if sz == 4:
                        w = struct.unpack_from("<I", rb, off)[0]
                        if (w >> 23) & 0xff == 0xff and w & 0x7fffff:
                            nans.add(w)
            INPUT_NANS.append(nans)
    with open(path, "w") as f:
        f.write(f"constexpr unsigned kRegions = {len(regions)};\n")
        f.write("constexpr unsigned kRegionSize[] = {" + (", ".join(str(s) for s, _ in regions) or "0") + "};\n")
        f.write(f"constexpr unsigned kRetSize = {ret_size};\nconstexpr unsigned kVectors = {vectors};\n")
        f.write("static const unsigned char kIn[] = {")
        for i in range(0, len(blob), 32):
            f.write("\n" + ",".join(str(x) for x in blob[i:i + 32]) + ",")
        f.write("0};\n")
    return hashlib.sha1(bytes(blob)).hexdigest()[:12]


def grade(addr, units, port_root, vectors=2048, ftz=None):
    """ftz: None = automatic (dual mode for Havok units), False = default MXCSR only, True = dual mode."""
    res = {"address": "0x%08x" % addr, "verdict": None, "reasons": []}
    d, why = decomp_side(addr, units)
    if d is None:
        res.update(verdict="excluded", reasons=why)
        return res
    res["decomp"] = d["qname"]
    reasons = list(why)
    hk = units.is_havok(addr, d["unit"], undname(d["symbol"]), " ".join([d["ret"] or ""] + d["params"]))
    dual = bool(hk) if ftz is None else bool(ftz)
    if hk:
        res["havok"] = hk
    res["ftz_modes"] = ["default", "ftz"] if dual else ["default"]
    p, pwhy = port_side(addr, port_root)
    if p is None:
        res.update(verdict="excluded", reasons=reasons + pwhy)
        return res
    res["port"] = p["qname"]
    reasons += ["port: " + x for x in pwhy]
    # shapes
    if bool(d["cls"]) != bool(p["cls"]):
        reasons.append("decomp and port differ in whether this is a method")
    if len(d["params"]) != len(p["params"]):
        reasons.append("parameter count differs")
    dk = [classify(t) for t in d["params"]]
    pk = [classify(t) for t in p["params"]]
    drk, prk = classify(d["ret"] or ""), classify(p["ret"] or "")
    for k in dk + pk + [drk, prk]:
        if k[0] is None:
            reasons.append(k[1])
    if drk[0] == "rec" and drk[2] != "val" or drk[0] == "scalar" and drk[2] != "val":
        reasons.append("returns a reference or pointer")
    if reasons:
        res.update(verdict="excluded", reasons=sorted(set(reasons)))
        return res
    wd = os.path.join(WORK, "%08x" % addr)
    shutil.rmtree(wd, ignore_errors=True)
    os.makedirs(wd)
    # record layouts, both sides
    d_recs = ([d["cls"]] if d["cls"] else []) + [k[1] for k in dk + [drk] if k[0] == "rec"]
    p_recs = ([p["cls"]] if p["cls"] else []) + [k[1] for k in pk + [prk] if k[0] == "rec"]
    probe_d = os.path.join(wd, "probe32.cpp")
    open(probe_d, "w").write(f'#include "{d["src"]}"\n' + "".join(f"int probe{i} = sizeof({r});\n" for i, r in enumerate(d_recs)))
    r32 = run(MSVC + ["-fsyntax-only", "-Xclang", "-fdump-record-layouts-complete", probe_d])
    if r32.returncode:
        res.update(verdict="excluded", reasons=["decomp unit does not compile (MSVC target): " +
                                                 next((l for l in r32.stderr.split("\n") if "error" in l), "")[:200]])
        return res
    probe_p = os.path.join(wd, "probe64.cpp")
    hdrs = sorted(f for f in os.listdir(os.path.join(port_root, "include", "fnv")) if f.endswith(".h") and f != "jobs.h")
    inc = "".join(f'#include "fnv/{h}"\n' for h in hdrs) + "using namespace fnv;\n"
    open(probe_p, "w").write(inc + "".join(f"int probe{i} = sizeof({r});\n" for i, r in enumerate(p_recs)))
    r64 = run(["clang++", "-std=c++20", "-w", "-fsyntax-only", "-I" + os.path.join(port_root, "include"),
               "-Xclang", "-fdump-record-layouts-complete", probe_p])
    if r64.returncode:
        res.update(verdict="excluded", reasons=["port types do not resolve: " +
                                                 next((l for l in r64.stderr.split("\n") if "error" in l), "")[:200]])
        return res
    L32 = layouts(r32.stdout)
    L64 = {re.sub(r"^fnv::", "", k): v for k, v in layouts(r64.stdout).items()}

    def lay(L, name):
        for key in (re.sub(r"^fnv::", "", name),):
            if key in L:
                return L[key]
        return (None, "no layout for " + name)
    regions = []
    pairs = ([(d["cls"], p["cls"])] if d["cls"] else []) + \
        [((a[1] if a[0] == "rec" else a), (b[1] if b[0] == "rec" else b)) for a, b in zip(dk, pk)]
    for (a, b), ka, kb in zip(pairs, ([("rec", d["cls"], "ref")] if d["cls"] else []) + dk,
                              ([("rec", p["cls"], "ref")] if p["cls"] else []) + pk):
        if ka[0] != kb[0]:
            reasons.append(f"parameter kinds differ: {ka} vs {kb}")
            continue
        if ka[0] == "scalar":
            if ka[1] != kb[1] and SCALARS[ka[1]] != SCALARS[kb[1]]:
                reasons.append(f"scalar types differ: {ka[1]} vs {kb[1]}")
            if ka[2] != kb[2] and not {ka[2], kb[2]} <= {"ptr", "ref"}:
                reasons.append("scalar passing differs")
            sz, kind = SCALARS[ka[1]]
            n = 16 if ka[2] in ("ptr", "ref") else 1      # an out-pointer may address an array: print a window
            regions.append((sz * n, [(e * sz, sz, kind) for e in range(n)]))
            continue
        if ka[2] != kb[2] and not ({ka[2], kb[2]} <= {"ref", "val"} or {ka[2], kb[2]} <= {"ref", "ptr"}):
            reasons.append(f"passing differs: {ka[2]} vs {kb[2]}")
        la, lb = lay(L32, ka[1]), lay(L64, kb[1])
        if la[0] is None or lb[0] is None:
            reasons.append(f"{ka[1]}: {la[1] if la[0] is None else lb[1]}")
            continue
        if not same_layout(la, lb):
            reasons.append(f"layout of {ka[1]} differs between i686 decomp and LP64 port")
            continue
        n = 1
        if ka[2] == "ptr" and (a, b) != (d["cls"], p["cls"]):
            n = max(1, min(4, 1024 // max(1, la[0])))    # a record pointer may address an array: a window
        regions.append((la[0] * n, [(e * la[0] + o, sz, k) for e in range(n) for o, sz, k in la[1]]))
    ret_size, ret_leaves = 0, []
    if drk[0] != prk[0]:
        reasons.append("return kinds differ")
    elif drk[0] == "scalar":
        if SCALARS[drk[1]] != SCALARS[prk[1]]:
            reasons.append("return types differ")
        ret_size = SCALARS[drk[1]][0]
        ret_leaves = [(0, ret_size, SCALARS[drk[1]][1])]
    elif drk[0] == "rec":
        la, lb = lay(L32, drk[1]), lay(L64, prk[1])
        if la[0] is None or lb[0] is None or not same_layout(la, lb):
            reasons.append("return record layouts differ or are not flat")
        else:
            ret_size = la[0]
            ret_leaves = la[1]
    # by-value bool parameters must hold 0/1: leaves already generate that
    if reasons:
        res.update(verdict="excluded", reasons=sorted(set(reasons)))
        return res
    seed = addr
    special = []
    INPUT_NANS.clear()
    vh = build_vectors(os.path.join(wd, "difforacle_vectors.inc"), regions, ret_size, vectors, seed, special)
    res["vectors"] = {"count": vectors, "sha1": vh, "regions": [s for s, _ in regions], "ret": ret_size}
    # i686 program: the decomp side as a PE image (MSVC target, lld-link), mapped and called by a Linux runtime
    t32 = os.path.join(wd, "tramp32.cpp")
    tramp_text = tramp(d, None, dk, drk, ret_size, len(regions))
    open(t32, "w").write(f'#include "{d["src"]}"\n' + tramp_text)
    o32 = os.path.join(wd, "tramp32.obj")
    c = compile_obj(MSVC, t32, o32)

    def rebuild(extra):
        # appended callee definitions may call free functions the host unit never declared: declare them from
        # their exact symbols in units.json (a wrong declaration can only fail to link or compile)
        decls = []
        for _ in range(4):
            open(t32, "w").write(f'#include "{d["src"]}"\n' + "".join(decls) + "".join(extra) +
                                 '#line 1 "difforacle_tramp"\n' + tramp_text)
            c = compile_obj(MSVC, t32, o32)
            if c.returncode == 0:
                return o32
            missing = set(re.findall(r"use of undeclared identifier '(\w+)'", c.stderr))
            new = []
            for name in sorted(missing):
                syms = [y for y in units.by_symbol if y.startswith("?" + name + "@@Y")]
                if len(syms) == 1:
                    sig = undname(syms[0])
                    if "::" not in sig.split("(")[0]:
                        new.append(sig + ";\n")
            if not new:
                return None
            decls += new
        return None
    if c.returncode:
        res.update(verdict="excluded", reasons=["decomp trampoline does not compile: " +
                                                 next((l for l in c.stderr.split("\n") if "error" in l), "")[:240]])
        return res
    why32, objs32, aliases = resolve_closure([o32], units, EXE_DATA, wd, rebuild=rebuild)
    if why32:
        res.update(verdict="excluded", reasons=["decomp: " + x for x in why32])
        return res
    if dual and ftz is None and not closure_has_ftz_sensitive():
        dual = False                                       # no instruction whose result FTZ could change
        res["ftz_modes"] = ["default"]
        res["ftz_note"] = "Havok unit, but no FTZ-sensitive SSE instruction in the decomp closure"
    rtd = os.path.join(ROOT, "tests", "difforacle")
    ort = os.path.join(wd, "rt_msvc.obj")
    c = run(MSVC + ["-ffreestanding", "-fno-builtin", "-c", os.path.join(rtd, "rt_msvc.cpp"), "-o", ort])
    if c.returncode:
        res.update(verdict="error", reasons=["MSVC runtime: " + c.stderr[:300]])
        return res
    img = os.path.join(wd, "decomp.exe")
    c = run(["lld-link", "/nologo", "/nodefaultlib", "/entry:fnv_tramp", "/subsystem:console", "/fixed",
             "/base:0x%x" % PE_BASE, "/opt:ref", "/opt:noicf", "/force:unresolved", "/safeseh:no",
             "/out:" + img, ort] + objs32 + ["/alternatename:%s=%s" % kv for kv in sorted(aliases.items())])
    if c.returncode or not os.path.exists(img):
        res.update(verdict="error", reasons=["lld-link: " + (c.stderr or c.stdout)[:300]])
        return res
    base, entry, image = pe_image(img)
    if base != PE_BASE or not entry:
        res.update(verdict="error", reasons=["PE image has base 0x%x entry 0x%x" % (base, entry)])
        return res
    open(os.path.join(wd, "decomp.img"), "wb").write(image)
    open(os.path.join(wd, "difforacle_image.inc"), "w").write(
        f"constexpr unsigned kImageBase = 0x{base:x}u, kImageSize = 0x{len(image):x}u, kImageEntry = 0x{entry:x}u;\n"
        f'asm(".section .rodata\\n.balign 16\\n.globl kImage\\nkImage:\\n.incbin \\"{os.path.join(wd, "decomp.img")}\\"\\n.previous");\n'
        'extern "C" const unsigned char kImage[];\n')
    e32s = {}
    for mode in res["ftz_modes"]:
        m32 = os.path.join(wd, f"main32_{mode}.cpp")
        open(m32, "w").write('#define DORC_I686\n#define DORC_PE\n' + ("#define DORC_FTZ\n" if mode == "ftz" else "") +
                             '#include "rt.h"\n')
        om32 = m32[:-4] + ".o"
        c = run(I686 + ["-I" + wd, "-I" + rtd, "-c", m32, "-o", om32])
        if c.returncode:
            res.update(verdict="error", reasons=["i686 runtime: " + c.stderr[:300]])
            return res
        e32s[mode] = os.path.join(wd, f"prog32_{mode}")
        c = run(["ld.lld", "-m", "elf_i386", "-static", "-e", "_start", "--gc-sections", om32, "-o", e32s[mode]])
        if c.returncode:
            res.update(verdict="error", reasons=["i686 link: " + c.stderr[:300]])
            return res
    # LP64 program: the port objects plus the trampoline
    t64 = os.path.join(wd, "tramp64.cpp")
    open(t64, "w").write(inc + tramp(p, None, pk, prk, ret_size, len(regions)) +
                         ('namespace fnv { void SetThreadFtz(bool on); }\n'
                          'extern "C" void fnv_dorc_set_ftz(bool on) { fnv::SetThreadFtz(on); }\n' if dual else ""))
    rt = rtd
    objs = []
    for s in port_sources(port_root):
        o = os.path.join(wd, os.path.basename(s) + ".o")
        c = compile_obj(HOST + ["-I" + os.path.join(port_root, "include")], os.path.join(port_root, s), o)
        if c.returncode:
            res.update(verdict="fail", reasons=["port does not compile: " +
                                                 next((l for l in c.stderr.split("\n") if "error" in l), "")[:240]])
            return res
        objs.append(o)
    o64 = os.path.join(wd, "tramp64.o")
    c = compile_obj(HOST + ["-I" + os.path.join(port_root, "include")], t64, o64)
    if c.returncode:
        res.update(verdict="fail", reasons=["LP64 trampoline does not compile: " +
                                             next((l for l in c.stderr.split("\n") if "error" in l), "")[:240]])
        return res
    why64, und64 = closure_reasons([o64] + objs, "fnv_tramp", objdump="objdump")
    why64 += ["calls out: " + run(["c++filt", u]).stdout.strip() for u in und64 if u not in EXACT_LIBM]
    if why64:
        res.update(verdict="excluded", reasons=["port: " + x for x in why64])
        return res
    e64s = {}
    for mode in res["ftz_modes"]:
        m64 = os.path.join(wd, f"main64_{mode}.cpp")
        open(m64, "w").write(("#define DORC_FTZ\n" if mode == "ftz" else "") + '#include "rt.h"\n')
        e64s[mode] = os.path.join(wd, f"prog64_{mode}")
        c = run(HOST + ["-I" + wd, "-I" + rt, m64, o64] + objs + ["-o", e64s[mode]])
        if c.returncode:
            why = "the port has no fnv::SetThreadFtz(bool) (Havok FTZ policy)" if "SetThreadFtz" in c.stderr else \
                "LP64 link: " + c.stderr[:300]
            res.update(verdict="fail" if "SetThreadFtz" in c.stderr else "error", reasons=[why])
            return res
    per_mode = {}
    for mode in res["ftz_modes"]:
        r = run_mode(e32s[mode], e64s[mode], vectors, regions, ret_size, ret_leaves)
        per_mode[mode] = r
    res["modes"] = per_mode
    res["lp64_sha1"] = "|".join(per_mode[m].get("lp64_sha1", "") for m in res["ftz_modes"])
    bad = [m for m in res["ftz_modes"] if per_mode[m]["verdict"] != "pass"]
    if not bad:
        res["verdict"] = "pass"
        res["oracle_sha1"] = per_mode["default"].get("oracle_sha1")
        return res
    order = {"error": 0, "excluded": 1, "fail": 2, "manual_nan": 3}
    worst = min((per_mode[m] for m in bad), key=lambda r: order.get(r["verdict"], 0))
    res.update({k: v for k, v in worst.items() if k != "verdict"})
    res["verdict"] = worst["verdict"]
    res["reasons"] = [f"[{m}] " + "; ".join(per_mode[m]["reasons"]) for m in bad]
    if res["verdict"] == "manual_nan":
        ab = [per_mode[m].get("caveat_check", {}).get("a_b") for m in bad]
        d = bitview_consumers(addr)
        mut = mutant_evidence(addr)
        res["caveat_check"] = {"a_b": "hold" if all(x == "hold" for x in ab) else [x for x in ab if x != "hold"],
                               "c": mut or "no mutant-battery result recorded", "d": d or "hold"}
        eligible = all(x == "hold" for x in ab) and not d and mut == "hold"
        res["caveat_eligible"] = eligible
        if eligible and AUTO_CAVEAT:
            res["verdict"] = "pass_nan_caveat"
    return res


def mutant_evidence(addr):
    """(c): the mutant battery's result for this function (data/difforacle_mutants.json, written by
    tools/difforacle_validate.py --record): "hold" only if it ran and admitted no mutant."""
    p = os.path.join(ROOT, "data", "difforacle_mutants.json")
    r = (json.load(open(p)) if os.path.isfile(p) else {}).get("0x%08x" % addr)
    if not r:
        return None
    return "hold" if r.get("admitted") == 0 and r.get("mutants", 0) > 0 else f"{r.get('admitted')} mutants admitted"


def run_mode(e32, e64, vectors, regions, ret_size, ret_leaves):
    """Run both programs (twice each) and compare. A result dict with verdict and details."""
    res = {"verdict": None, "reasons": []}
    outs = {}
    for tag, exe in (("i686", e32), ("lp64", e64)):
        runs = []
        for _ in range(2):
            r = subprocess.run([exe], capture_output=True, timeout=120)
            runs.append((r.returncode, r.stdout))
        if runs[0] != runs[1]:
            res.update(verdict="excluded" if tag == "i686" else "fail",
                       reasons=[f"{tag} run is not deterministic"])
            return res
        outs[tag] = runs[0]
    if outs["i686"][0] != 0:
        res.update(verdict="excluded", reasons=[f"i686 run crashed (exit {outs['i686'][0]})"])
        return res
    if outs["lp64"][0] != 0:
        res.update(verdict="fail", reasons=[f"LP64 run crashed (exit {outs['lp64'][0]})"])
        return res
    a, b = outs["i686"][1].decode().split("\n"), outs["lp64"][1].decode().split("\n")
    if len(a) != vectors + 1:
        res.update(verdict="error", reasons=[f"i686 output has {len(a) - 1} of {vectors} vectors"])
        return res
    diff = [i for i, (x, y) in enumerate(zip(a, b)) if x != y] + ([-1] if len(a) != len(b) else [])
    res["oracle_sha1"] = hashlib.sha1(outs["i686"][1]).hexdigest()[:12]
    res["lp64_sha1"] = hashlib.sha1(outs["lp64"][1]).hexdigest()[:12]
    if diff:
        i = diff[0]
        kind = classify_diff(a, b, diff, regions, (ret_size, ret_leaves))
        res["diff_kind"] = kind
        res["nan_select"] = kind == "nan_payload_only" and nan_select(a, b, diff, regions, (ret_size, ret_leaves))
        n_tame = sum(1 for i in diff if 0 <= i < vectors // 2)
        res["diff_tame"] = n_tame                          # differing vectors among the finite, normal-range half
        # NaN bits only, adversarial half only: which NaN an operation with two NaN operands returns is chosen by the
        # compiler on both sides (operand order in mulss/addss), and created NaNs differ by ISA. Bit-exact stays
        # the law: this is not a pass, it is held for a manual decision (loop/STATE.md FP POLICY).
        held = kind == "nan_payload_only" and n_tame == 0
        if held:
            cond = caveat_conditions(a, b, diff, regions, (ret_size, ret_leaves), vectors, INPUT_NANS)
            res["caveat_check"] = {"a_b": cond or "hold", "c": "run tools/difforacle_validate.py (mutant battery)"}
        res.update(verdict="manual_nan" if held else "fail",
                   reasons=[f"{len(diff)} of {vectors} vectors differ ({kind}; {n_tame} of them in the tame half)"
                            + ("; held for a manual decision: NaN bits only" if held else "")],
                   first_diff={"vector": i, "i686": a[i][:200] if i >= 0 else "", "lp64": b[i][:200] if i >= 0 else ""})
    else:
        res["verdict"] = "pass"
    return res


# Auto-classification of NaN-only divergences as pass_nan_caveat: implemented and tested, OFF until the user decides
# the policy (loop/STATE.md). While off, such results stay manual_nan.
AUTO_CAVEAT = False
DEFAULT_NANS = {0x7fc00000, 0xffc00000}
BITVIEW = re.compile(r"reinterpret_cast\s*<\s*(?:const\s+)?(?:unsigned\s+)?(?:int|long|short|char|__int64)\b|"
                     r"\*\s*\(\s*(?:const\s+)?(?:unsigned\s+)?(?:int|long|short|__int64)\s*\*\s*\)|"
                     r"\bunion\b|__builtin_memcpy|\bmemcpy\s*\(|\bRadiusBits\b|\bm_iRadius\b|\bradiusBits\b|\b\w*Bits\s*\(")


def caveat_conditions(a, b, diff, regions, ret, vectors, input_nans):
    """(a) and (b) of the caveat rule over one comparison. Returns a list of failed conditions (empty = both hold).
    (a): every differing vector is in the adversarial half (the tame half is bit-identical).
    (b): every differing value is a float leaf (not a raw/bit-view union leaf) and NaN on both sides (payload or
         sign residue only: the user's bar, 2026-11-28); the bytes around each object are identical. Invented NaNs
         from wrong code are the mutation gate's job (condition (c))."""
    bad = []
    shapes = [ret] + list(regions)
    for i in diff:
        if i < 0:
            return ["output length differs"]
        if i < vectors // 2:
            bad.append(f"(a) vector {i} in the tame half differs")
            break
        fa, fb = a[i].split(), b[i].split()
        if len(fa) != len(fb) or fa[-(len(regions) + 1):] != fb[-(len(regions) + 1):]:
            bad.append(f"(b) vector {i}: bytes around an object differ")
            break
        for k, (size, leaves) in enumerate(shapes):
            if not size:
                continue
            xa, xb = bytes.fromhex(fa[1 + k]), bytes.fromhex(fb[1 + k])
            for off, sz, kd in leaves:
                u, v = xa[off:off + sz], xb[off:off + sz]
                if u == v:
                    continue
                if sz != 4 or kd != "f":
                    bad.append(f"(b) vector {i}: a non-float or bit-view leaf differs")
                    return bad
                wu, wv = struct.unpack("<I", u)[0], struct.unpack("<I", v)[0]
                isnan = lambda w: (w >> 23) & 0xff == 0xff and w & 0x7fffff
                if not (isnan(wu) and isnan(wv)):
                    bad.append(f"(b) vector {i}: {wu:#010x} vs {wv:#010x} is not NaN against NaN")
                    return bad
    return bad


_CALLERS = None


BITVIEW_READ = re.compile(r"reinterpret_cast\s*<\s*(?:const\s+)?(?:unsigned\s+)?(?:int|long|short|char|__int64)\b|"
                          r"\*\s*\(\s*(?:const\s+)?(?:unsigned\s+)?(?:int|long|short|__int64)\s*\*\s*\)|"
                          r"\bunion\b|\b\w*Bits\s*\(|\bm_iRadius\b|\bradiusBits\b")


def result_bitview(caller_text, callee_name):
    """Whether a caller views the CALL's result as integer bits: a bit-view in the statement that makes the call, or
    on a variable that statement assigns. A plain memcpy copies bits without interpreting them, so it does not count.
    Unclear cases (the call not found by name) count as a consumer."""
    code = re.sub(r"//.*", "", caller_text)
    stmts = re.split(r"[;{}]", code)
    names = callee_name if isinstance(callee_name, (list, tuple)) else [callee_name]
    alt = "|".join(re.escape(n) for n in names if n)
    hits = [st for st in stmts if re.search(r"\b(?:" + alt + r")\s*\(", st)]
    if not hits:
        return True
    assigned = set()
    for st in hits:
        if BITVIEW_READ.search(st):
            return True
        m = re.match(r"\s*(?:[\w:<>*&\s]+\s)?([A-Za-z_]\w*)\s*(?:\[[^\]]*\])?\s*=[^=]", st)
        if m:
            assigned.add(m.group(1))
    for v in assigned:
        for st in stmts:
            if re.search(r"\b" + re.escape(v) + r"\b", st) and BITVIEW_READ.search(st):
                return True
    return False


def bitview_consumers(addr):
    """(d): direct callers whose bodies view a value as integer bits (reinterpret casts, int-pointer casts, unions,
    memcpy, *Bits accessors). Direct callers only; a consumer further up is not seen (documented limit)."""
    global _CALLERS
    if _CALLERS is None:
        _CALLERS = {}
        led = json.load(open(os.path.join(ROOT, "data", "ledger.json")))["functions"]
        for k, r in led.items():
            for c in r.get("callees", []):
                _CALLERS.setdefault(c, []).append(k)
    out = []
    unit_sym = _UNITS_FOR_BITVIEW[0].at.get(addr) if _UNITS_FOR_BITVIEW else None
    name = re.sub(r"\(.*", "", undname(unit_sym[1])).split("::")[-1].strip() if unit_sym else None
    for c in sorted(_CALLERS.get("0x%08x" % addr, [])):
        t = callee_text(int(c, 16))
        if t is None:
            out.append(c + " (no source: assumed a consumer)")
        elif name is None or result_bitview(t, [name, "FUN_%08x" % addr, "fnv_%08x" % addr] +
                                             [n for n in _decomp_names(addr) if n != name]):
            out.append(c)
    return out


def _decomp_names(addr):
    """Names the decomp gives the function at addr in other units (a caller often calls a variant name)."""
    if not _UNITS_FOR_BITVIEW:
        return []
    u = _UNITS_FOR_BITVIEW[0]
    out = set()
    for sym, a in (getattr(u, "addr_of", None) or {}).items():
        if addr in (a if isinstance(a, (set, frozenset, list, tuple)) else {a}):
            out.add(re.sub(r"\(.*", "", undname(sym) or "").split("::")[-1].strip())
    return sorted(x for x in out if x)


_UNITS_FOR_BITVIEW = []
_CENSUS = None
_FILE_TEXT = {}


def float_fields(type_name, port_root=ROOT):
    """Float members of a port type (decided headers): the fields whose bits a consumer could observe."""
    n = re.sub(r"^fnv::", "", type_name).split("::")[-1]
    for h in os.listdir(os.path.join(port_root, "include", "fnv")):
        t = open(os.path.join(port_root, "include", "fnv", h), errors="replace").read()
        m = re.search(r"\b(?:class|struct)\s+(?:alignas\([^)]*\)\s+)?" + re.escape(n) + r"\b[^;{]*\{", t)
        if m:
            # the class body to its closing brace, then only class-scope data members (depth 0, no parentheses)
            depth, i, body = 1, m.end(), []
            while i < len(t) and depth:
                ch = t[i]
                depth += {"{": 1, "}": -1}.get(ch, 0)
                if depth == 1 or ch in "{}":
                    body.append(ch if depth == 1 else " ")
                i += 1
            body = re.sub(r"//.*", "", "".join(body))
            out = set()
            for decl in re.findall(r"(?:^|;|:)\s*(?:mutable\s+)?float\s+([^;()]*);", body):
                out |= set(re.findall(r"([A-Za-z_]\w*)\s*(?:\[[^\]]*\])*\s*(?:,|$)", decl.strip() + ","))
            out = {(f, n) for f in out - {"float", "const"}}
            for sub in re.findall(r"\b(NiPoint3|NiMatrix3|NiPoint2|NiColor|NiQuaternion)\s+\w+\s*;", body):
                if sub != n:
                    out |= float_fields(sub, port_root)
            return out
    return set()


def census_consumers(result_types, callee_name, addr):
    """Guard (d) by the bit-view census (tools/bitview_census.py, data/bitview_census.json): reasons the result could
    be observed as integer bits, or []. Known gap (caveats.md): a bit-view of a local copy of the result at a call
    site that does not name the function is not seen; the mutation gate (c) is the load-bearing guard."""
    global _CENSUS
    if _CENSUS is None:
        p = os.path.join(ROOT, "data", "bitview_census.json")
        if not os.path.isfile(p):
            subprocess.run([sys.executable, "-I", os.path.join(HERE, "bitview_census.py")], capture_output=True)
        _CENSUS = json.load(open(p))
    why = []
    for t in result_types:
        n = re.sub(r"^fnv::", "", t).split("::")[-1]
        if n in _CENSUS["union_classes"]:
            why.append(f"{n} overlays a float with an integer view (a union)")
        reviewed = REVIEWED()
        for f, owner in sorted(float_fields(n)):
            for e in _CENSUS["fields"].get(f, []):
                rel, obj = e["file"], e["object"]
                if any(rel == r_["file"] and r_["type"] in (n, owner) for r_ in reviewed):
                    continue                               # reviewed: not a reader of this type's float bits
                txt = _FILE_TEXT.setdefault(rel, open(os.path.join(DECOMP, rel), errors="replace").read())
                if not (re.search(r"\b" + re.escape(n) + r"\b", txt) or re.search(r"\b" + re.escape(owner) + r"\b", txt)):
                    continue                               # the file names neither the type nor the field's owner
                root = obj.replace("this->", "").strip()
                if re.fullmatch(r"[A-Za-z_]\w*", root):
                    decl = re.findall(r"\b([A-Za-z_][\w:]*)\s*(?:const\s+)?[*&]*\s*(?:const\s+)?\b" + re.escape(root) +
                                      r"\b\s*[;=,)\[]", txt)
                    decl = [re.sub(r"^(?:fnv::|class|struct)", "", d_).split("::")[-1] for d_ in decl
                            if d_ not in ("return", "sizeof", "else", "case", "delete", "new", "if", "while")]
                    if decl and n not in decl and owner not in decl:
                        continue                           # declared as another type
                why.append(f"{n}::{f} is bit-viewed at {rel}: {e['site'][:90]}")
    # the call sites that name the function: a bit-view of its result there
    led_callers = _CALLERS_GET(addr)
    for c in led_callers:
        t = callee_text(int(c, 16))
        if t and re.search(r"\b" + re.escape(callee_name) + r"\s*\(", t) and result_bitview(t, callee_name):
            why.append(f"caller {c} views the result as bits")
    return sorted(set(why))


def REVIEWED():
    """data/bitview_reviewed.json: census sites a reviewer judged not to observe a type's float bits."""
    p = os.path.join(ROOT, "data", "bitview_reviewed.json")
    return json.load(open(p)).get("sites", []) if os.path.isfile(p) else []


def _CALLERS_GET(addr):
    global _CALLERS
    if _CALLERS is None:
        _CALLERS = {}
        led = json.load(open(os.path.join(ROOT, "data", "ledger.json")))["functions"]
        for k, r in led.items():
            for c in r.get("callees", []):
                _CALLERS.setdefault(c, []).append(k)
    return sorted(_CALLERS.get("0x%08x" % addr, []))


def classify_diff(a, b, diff, regions, ret):
    """'nan_payload_only' when every differing value is a float that is NaN on both sides (which NaN comes out of
    an operation with several NaN operands depends on operand order); else 'value'."""
    shapes = [ret] + list(regions)                         # printed order: return bytes, then each object
    for i in diff:
        if i < 0:
            return "value"
        fa, fb = a[i].split(), b[i].split()
        if len(fa) != len(fb) or fa[-(len(regions) + 1):] != fb[-(len(regions) + 1):]:
            return "value"                                 # the bytes around an object differ
        for k, (size, leaves) in enumerate(shapes):
            if not size:
                continue
            xa, xb = bytes.fromhex(fa[1 + k]), bytes.fromhex(fb[1 + k])
            if xa == xb:
                continue
            for off, sz, kd in leaves:
                u, v = xa[off:off + sz], xb[off:off + sz]
                if u == v:
                    continue
                if kd not in ("f", "r") or sz != 4:
                    return "value"
                fu, fv = struct.unpack("<I", u)[0], struct.unpack("<I", v)[0]
                isnan = lambda w: (w >> 23) & 0xff == 0xff and w & 0x7fffff
                if not (isnan(fu) and isnan(fv)):
                    return "value"
    return "nan_payload_only"


def nan_select(a, b, diff, regions, ret):
    """True when every differing float is NaN on both sides AND both results' bits are NaNs this vector had as
    inputs: propagation that chose a different operand, not a created or fabricated NaN."""
    shapes = [ret] + list(regions)
    for i in diff:
        if i < 0 or i >= len(INPUT_NANS):
            return False
        fa, fb = a[i].split(), b[i].split()
        if fa[-(len(regions) + 1):] != fb[-(len(regions) + 1):]:
            return False
        for k, (size, leaves) in enumerate(shapes):
            if not size:
                continue
            xa, xb = bytes.fromhex(fa[1 + k]), bytes.fromhex(fb[1 + k])
            for off, sz, kd in leaves:
                u, v = xa[off:off + sz], xb[off:off + sz]
                if u == v:
                    continue
                if sz != 4 or kd != "f":
                    return False
                wu, wv = struct.unpack("<I", u)[0], struct.unpack("<I", v)[0]
                if wu not in INPUT_NANS[i] or wv not in INPUT_NANS[i]:
                    return False
    return True


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--targets", default="sample")
    ap.add_argument("--port-root", default=ROOT)
    ap.add_argument("--vectors", type=int, default=2048)
    ap.add_argument("--json")
    ap.add_argument("--keep", action="store_true")
    a = ap.parse_args()
    if a.targets == "sample":
        import csv
        rows = list(csv.DictReader(open(os.path.join(ROOT, "docs", "effort_input.csv"))))
        addrs = [int(r["address"], 16) for r in rows]
    else:
        addrs = [int(x, 16) for x in a.targets.split(",")]
    units = Units()
    global EXE_DATA
    EXE_DATA = Exe()
    out = {}
    for addr in addrs:
        try:
            r = grade(addr, units, a.port_root, a.vectors)
        except subprocess.TimeoutExpired:
            r = {"address": "0x%08x" % addr, "verdict": "excluded", "reasons": ["run timed out"]}
        out[r["address"]] = r
        print(f"{r['address']} {r.get('decomp', ''):40.40} {r['verdict']:9} {'; '.join(r['reasons'])[:150]}", flush=True)
    if a.json:
        with open(a.json, "w") as f:
            json.dump(out, f, indent=1, sort_keys=True)
            f.write("\n")
    if not a.keep:
        shutil.rmtree(WORK, ignore_errors=True)


if __name__ == "__main__":
    main()
