#!/usr/bin/env python3
"""Lifted-code differential oracle: the recomp's lifted function f_XXXXXXXX (the exe's instruction stream under the
recomp's FP model: x87 in double, MXCSR not applied) against the LP64 port's definition at the same address, on the
same seeded inputs. The recomp is the deployment target (native code shares guest memory with it and is called by
it), so this is the ground truth; tools/difforacle.py (the decomp rebuilt by clang) is a proxy.

Reference side, one 64-bit host program:
- the lifted bodies of the function and of everything it reaches by direct calls, extracted from the shards
  (fnv-web-recomp/out/recomp, generated on this machine, never committed) through build/lifted_index.txt;
- a guest arena (FnvCpu over fnv_gb): the exe's .rdata mapped read-only at its addresses, a stack, and one guarded
  page per argument object. Nothing else is mapped, so any other access faults;
- calls not extracted are weak stubs that abort, and indirect calls abort (lifted_rt.cpp): an unmodelled path
  excludes the function, it never passes;
- the call follows the MSVC symbol's ABI (units.json): convention (this in ecx for __thiscall; ecx, edx for
  __fastcall), stack arguments, callee- or caller-cleaned stack, a hidden result pointer for record results; the
  result from eax, edx:eax, ST(0) or the result object. Callee-saved registers, the stack pointer and the x87 depth
  must come back as the ABI says, or the run is excluded.
Port side and comparison: as tools/difforacle.py (same vectors, guarded pages, related inputs, in-page results).

A float or double result in ST(0) is compared as stored (rounded to the declared type); if the double the lifted
code leaves in ST(0) is not exactly that value, the vector also differs in a marker word, kind x87_excess_return:
a lifted caller that keeps computing with ST(0) would see the extra precision the port's float drops.

usage: python3 -I tools/liftoracle.py [--targets sample|0xADDR,...] [--port-root DIR] [--json OUT] [--keep]
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
TOP = os.path.dirname(ROOT)
RECOMP = os.path.join(TOP, "fnv-web-recomp")
SHARDS = os.path.join(RECOMP, "out", "recomp")
INDEX = os.path.join(ROOT, "build", "lifted_index.txt")
WORK = os.path.join(ROOT, "build", "liftoracle", "p%d" % os.getpid())   # per process
sys.path.insert(0, HERE)
import difforacle as do  # noqa: E402

LIFTED_FLAGS = ["g++", "-std=c++20", "-O2", "-w", "-fno-strict-aliasing", "-fwrapv", "-ffp-contract=off", "-pthread",
                "-DFNV_GUEST_BASE_RUNTIME", "-DFNV_NO_IC", "-I" + os.path.join(RECOMP, "port", "recomp"),
                "-I" + os.path.join(RECOMP, "port", "runtime"), "-I" + os.path.join(ROOT, "include"),
                "-I" + os.path.join(ROOT, "hook"), "-I" + os.path.join(ROOT, "tests", "lifted")]
DIRECT = re.compile(r"\b(?:RCALL|RCALLK|RJMP)\(\s*(?:f|fl)_([0-9a-f]{8})")
GUEST_STACK_TOP, GUEST_REGIONS = 0x30100000, 0x20000000
HOST_LIBM = {"sin", "cos", "tan", "asin", "acos", "atan", "atan2", "exp", "log", "log10", "pow", "fmod", "sinf",
             "cosf", "tanf", "asinf", "acosf", "atanf", "atan2f", "expf", "logf", "powf", "fmodf", "sincos", "sincosf"}


# ---- lifted bodies ----------------------------------------------------------------------------------------------
class Lifted:
    def __init__(self):
        if not os.path.isfile(INDEX):
            # definitions only: a definition line ends at its ")" (the shards also declare every function)
            r = subprocess.run("grep -b -E '^void (f|fo)_[0-9a-f]{8}\\(FnvCpu& s_?\\)$' recomp_[0-9][0-9].cpp",
                               shell=True, cwd=SHARDS, capture_output=True, text=True)
            open(INDEX, "w").write(r.stdout)
        self.at = {}                                       # addr -> {"f": (shard, off), "fo": (shard, off)}
        for l in open(INDEX):
            m = re.match(r"^(recomp_\d\d\.cpp):(\d+):void (f|fo)_([0-9a-f]{8})", l)
            if m:
                self.at.setdefault(int(m.group(4), 16), {})[m.group(3)] = (m.group(1), int(m.group(2)))

    def body(self, addr):
        """(kind, text) of the lifted function: the lifted original (fo_) when the recomp replaced it natively."""
        e = self.at.get(addr, {})
        kind = "fo" if "fo" in e else "f" if "f" in e else None
        if not kind:
            return None, None
        shard, off = e[kind]
        with open(os.path.join(SHARDS, shard), "rb") as f:
            f.seek(off)
            buf = b""
            while b"\n}\n" not in buf:
                chunk = f.read(1 << 16)
                if not chunk:
                    break
                buf += chunk
        text = buf[:buf.index(b"\n}\n") + 3].decode("utf-8", "replace")
        if kind == "fo":
            text = text.replace("void fo_%08x(" % addr, "void f_%08x(" % addr, 1)
        return kind, text

    def closure(self, addr, limit=400):
        """Bodies of addr and of everything it reaches by direct calls (fl_ leaf copies resolve to f_)."""
        out, todo = {}, [addr]
        while todo and len(out) <= limit:
            a = todo.pop()
            if a in out:
                continue
            kind, text = self.body(a)
            if text is None:
                out[a] = None
                continue
            out[a] = text
            todo += [int(x, 16) for x in DIRECT.findall(text)]
        return out


# ---- the MSVC ABI from the symbol -------------------------------------------------------------------------------
def abi(symbol):
    """Calling convention, `this`, parameter and result kinds from the MSVC symbol, or (None, reason)."""
    t = do.undname(symbol)
    m = re.search(r"(__thiscall|__cdecl|__stdcall|__fastcall)\s+(.*?)\((.*)\)(\s*const)?", t)
    if not m:
        return None, "not a function symbol: " + t
    conv = m.group(1)
    head = t[:m.start(1)]
    ret = re.sub(r"^(?:public|private|protected):\s*", "", head).replace("static ", "").replace("virtual ", "").strip()
    ps = [x.strip() for x in re.split(r",(?![^<]*>)", m.group(3)) if x.strip() and x.strip() != "void"]
    if "..." in ps:
        return None, "varargs"
    is_method = conv == "__thiscall"
    return {"conv": conv, "ret": ret, "params": ps, "method": is_method, "qname": m.group(2).strip()}, None


def msvc_pod(name):
    """False if the exe's class (the decomp's include/<name>.h) declares a constructor, destructor or copy
    assignment (so MSVC returns it through a hidden pointer); True if it declares none; None if not found."""
    p = os.path.join(do.DECOMP, "include", name.split("::")[-1] + ".h")
    if not os.path.isfile(p):
        return None
    t = re.sub(r"//.*", "", open(p, errors="replace").read())
    m = re.search(r"\b(?:class|struct)\s+" + re.escape(name.split("::")[-1]) + r"\b[^;{]*\{", t)
    if not m:
        return None
    n = name.split("::")[-1]
    body = t[m.end():]
    if re.search(r"(?<![\w~])" + re.escape(n) + r"\s*\(|~" + re.escape(n) + r"\s*\(|\boperator\s*=\s*\(", body[:20000]):
        return False
    return True


def slot_bytes(kind):
    if kind[0] == "scalar" and kind[2] == "val":
        return 8 if do.SCALARS[kind[1]][0] == 8 else 4
    return 4                                               # pointers, references


# ---- grading ----------------------------------------------------------------------------------------------------
def grade(addr, units, lifted, port_root, vectors=2048):
    res = {"address": "0x%08x" % addr, "verdict": None, "reasons": [], "reference": "lifted"}
    if addr not in units.at:
        return dict(res, verdict="excluded", reasons=["not in units.json"])
    unit, sym = units.at[addr]
    a, why = abi(sym)
    if not a:
        return dict(res, verdict="excluded", reasons=[why])
    res["decomp"] = a["qname"]
    p, pwhy = do.port_side(addr, port_root)
    if p is None:
        return dict(res, verdict="excluded", reasons=pwhy)
    res["port"] = p["qname"]
    reasons = ["port: " + x for x in pwhy]
    if a["method"] != bool(p["cls"]):
        reasons.append("the exe and the port differ in whether this is a method")
    if len(a["params"]) != len(p["params"]):
        reasons.append("parameter count differs")
    pk = [do.classify(t) for t in p["params"]]
    prk = do.classify(p["ret"] or "")
    ek = [do.classify(t) for t in a["params"]]
    erk = do.classify(a["ret"] or "void")
    for k in pk + [prk]:
        if k[0] is None:
            reasons.append(k[1])
    if prk[0] == "rec" and prk[2] != "val" or prk[0] == "scalar" and prk[2] != "val":
        reasons.append("returns a reference or pointer")
    # the exe's types must agree with the port's in kind and size; a void* parameter may carry a port record
    for i, (e, q) in enumerate(zip(ek, pk)):
        if e[0] is None and "void pointer" in e[1] and q[0] == "rec" and q[2] in ("ref", "ptr"):
            continue
        if e[0] is None:
            reasons.append(f"exe parameter {i}: {e[1]}")
        elif e[0] != q[0] or e[2] != q[2] and not {e[2], q[2]} <= {"ref", "ptr"}:
            reasons.append(f"parameter {i}: exe {a['params'][i]} vs port {p['params'][i]}")
        elif e[0] == "scalar" and do.SCALARS[e[1]] != do.SCALARS[q[1]]:
            reasons.append(f"parameter {i}: scalar types differ")
    if erk[0] != prk[0] and not (erk[0] is None and prk[0] == "void"):
        reasons.append(f"result: exe {a['ret']} vs port {p['ret']}")
    if any(k[0] == "rec" and k[2] == "val" for k in pk):
        reasons.append("a record by value (stack copy ABI not modelled yet)")
    if reasons:
        return dict(res, verdict="excluded", reasons=sorted(set(reasons)))
    # layouts: the port's decided records (their guest layout is the decided layout; floats and ints only)
    wd = os.path.join(WORK, "%08x" % addr)
    shutil.rmtree(wd, ignore_errors=True)
    os.makedirs(wd)
    hdrs = sorted(f for f in os.listdir(os.path.join(port_root, "include", "fnv")) if f.endswith(".h") and f != "jobs.h")
    inc = "".join(f'#include "fnv/{h}"\n' for h in hdrs) + "using namespace fnv;\n"
    recs = ([p["cls"]] if p["cls"] else []) + [k[1] for k in pk + [prk] if k[0] == "rec"]
    probe = os.path.join(wd, "probe64.cpp")
    open(probe, "w").write(inc + "".join(f"int probe{i} = sizeof({r});\n" for i, r in enumerate(recs)))
    r64 = do.run(["clang++", "-std=c++20", "-w", "-fsyntax-only", "-I" + os.path.join(port_root, "include"),
                  "-Xclang", "-fdump-record-layouts-complete", probe])
    if r64.returncode:
        return dict(res, verdict="excluded", reasons=["port types do not resolve"])
    L = {re.sub(r"^fnv::", "", k): v for k, v in do.layouts(r64.stdout).items()}

    def lay(name):
        return L.get(re.sub(r"^fnv::", "", name), (None, "no layout for " + name))
    regions, kinds = [], []
    if p["cls"]:
        la = lay(p["cls"])
        if la[0] is None:
            return dict(res, verdict="excluded", reasons=[f"{p['cls']}: {la[1]}"])
        regions.append(la)
    for k in pk:
        if k[0] == "scalar":
            sz, kd = do.SCALARS[k[1]]
            n = 16 if k[2] in ("ptr", "ref") else 1
            regions.append((sz * n, [(e * sz, sz, kd) for e in range(n)]))
        else:
            la = lay(k[1])
            if la[0] is None:
                return dict(res, verdict="excluded", reasons=[f"{k[1]}: {la[1]}"])
            n = max(1, min(4, 1024 // max(1, la[0]))) if k[2] == "ptr" else 1
            regions.append((la[0] * n, [(e * la[0] + o, sz, kd) for e in range(n) for o, sz, kd in la[1]]))
    ret_size, ret_leaves, ret_kind = 0, [], "void"
    if prk[0] == "scalar":
        sz, kd = do.SCALARS[prk[1]]
        if kd == "f":
            ret_size, ret_leaves, ret_kind = sz + 4, [(0, sz, "f"), (sz, 4, "x")], "x87"
        else:
            ret_size, ret_leaves, ret_kind = sz, [(0, sz, kd)], "int"
    elif prk[0] == "rec":
        la = lay(prk[1])
        if la[0] is None:
            return dict(res, verdict="excluded", reasons=["result: " + la[1]])
        ret_size, ret_leaves, ret_kind = la[0], la[1], "sret"
        if not a["method"] and la[0] in (1, 2, 4, 8):
            # MSVC returns a small record from a free function in eax/edx:eax only if the exe's class is a C++03
            # POD (no user-declared constructor, among others); hkBool declares constructors: hidden pointer
            pod = msvc_pod(re.sub(r"^(?:class|struct)\s+", "", re.sub(r"\bconst\b", "", a["ret"])).strip())
            if pod is not False:
                return dict(res, verdict="excluded", reasons=["a small record result of a free function whose class "
                                                              "is a POD or not found (register return not modelled)"])
    do.INPUT_NANS.clear()
    special = []
    vh = do.build_vectors(os.path.join(wd, "difforacle_vectors.inc"), regions, ret_size, vectors, addr, special)
    res["vectors"] = {"count": vectors, "sha1": vh, "regions": [s for s, _ in regions], "ret": ret_size}
    # ---- the lifted program
    bodies = lifted.closure(addr)
    if bodies.get(addr) is None:
        return dict(res, verdict="excluded", reasons=["no lifted body for this address"])
    missing = sorted("%08x" % k for k, v in bodies.items() if v is None)
    res["lifted_closure"] = len(bodies)
    lb = os.path.join(wd, "lifted_bodies.cpp")
    used = set()
    for t in bodies.values():
        if t:
            used |= set(re.findall(r"\b((?:f|fl)_[0-9a-f]{8})\b", t))
    defined = {"f_%08x" % k for k, v in bodies.items() if v}
    head = ['#include "fnv_recomp.h"', "#include <stdio.h>", "#include <stdlib.h>"]
    head += [f"void {d}(FnvCpu& s);" for d in sorted(used) if d.startswith("f_")]
    for d in sorted(used):
        if d.startswith("fl_"):
            head.append(f"void f_{d[3:]}(FnvCpu& s);\nstatic inline void {d}(FnvCpu& s) {{ f_{d[3:]}(s); }}")
    for d in sorted({u if u.startswith("f_") else "f_" + u[3:] for u in used} - defined):
        head.append(f'__attribute__((weak)) void {d}(FnvCpu&) {{ fprintf(stderr, "{d} not lifted here\\n"); abort(); }}')
    open(lb, "w").write("\n".join(head) + "\n" + "\n".join(t for t in bodies.values() if t))
    nargs_bytes = sum(slot_bytes(k) for k in pk) + (4 if ret_kind == "sret" else 0)
    callee_pops = a["conv"] in ("__stdcall", "__thiscall", "__fastcall")
    open(os.path.join(wd, "lifted_main.cpp"), "w").write(lifted_main(addr, a, pk, regions, ret_kind, ret_size,
                                                                       nargs_bytes, callee_pops))
    exe = os.path.join(wd, "prog_lifted")
    c = do.run(LIFTED_FLAGS + ["-I" + wd, "-I" + os.path.join(ROOT, "tests", "difforacle"),
                               os.path.join(wd, "lifted_main.cpp"), lb,
                               os.path.join(ROOT, "tests", "lifted", "lifted_rt.cpp"), "-o", exe])
    if c.returncode:
        err = next((l for l in c.stderr.split("\n") if "error" in l), c.stderr[:200])
        return dict(res, verdict="error", reasons=["lifted program: " + err[:300]])
    # ---- the port program (as difforacle, but float results carry the exactness marker word)
    t64 = os.path.join(wd, "tramp64.cpp")
    open(t64, "w").write(inc + port_tramp(p, pk, prk, ret_kind, ret_size, len(regions)))
    objs = []
    # the port linked as it ships: the libm backend (NiMathLibm), which is what the recomp's lifted math calls too;
    # NiMathPortable is the decomp-proxy test backend
    srcs = sorted("src/" + f for f in os.listdir(os.path.join(port_root, "src"))
                  if f.endswith(".cpp") and f != "NiMathPortable.cpp")
    for s in srcs:
        o = os.path.join(wd, os.path.basename(s) + ".o")
        cc = do.compile_obj(do.HOST + ["-I" + os.path.join(port_root, "include")], os.path.join(port_root, s), o)
        if cc.returncode:
            return dict(res, verdict="fail", reasons=["port does not compile: " +
                                                      next((l for l in cc.stderr.split("\n") if "error" in l), "")[:240]])
        objs.append(o)
    o64 = os.path.join(wd, "tramp64.o")
    cc = do.compile_obj(do.HOST + ["-I" + os.path.join(port_root, "include")], t64, o64)
    if cc.returncode:
        return dict(res, verdict="fail", reasons=["port trampoline does not compile: " +
                                                  next((l for l in cc.stderr.split("\n") if "error" in l), "")[:240]])
    why64, und64 = do.closure_reasons([o64] + objs, "fnv_tramp", objdump="objdump")
    # libm: the recomp's lifted transcendentals (fsincos, ...) call the host libm, and so does the port, so both
    # sides call the same library: libm-dependent, matching the recomp per platform
    why64 += ["calls out: " + do.run(["c++filt", u]).stdout.strip() for u in und64
              if u not in do.EXACT_LIBM and u not in HOST_LIBM]
    if any(u in HOST_LIBM for u in und64):
        res["libm_dependent"] = sorted(u for u in und64 if u in HOST_LIBM)
    if why64:
        return dict(res, verdict="excluded", reasons=["port: " + x for x in why64])
    m64 = os.path.join(wd, "main64.cpp")
    open(m64, "w").write('#include "rt.h"\n')
    e64 = os.path.join(wd, "prog64")
    cc = do.run(do.HOST + ["-I" + wd, "-I" + os.path.join(ROOT, "tests", "difforacle"), m64, o64] + objs + ["-o", e64])
    if cc.returncode:
        return dict(res, verdict="error", reasons=["port link: " + cc.stderr[:300]])
    # the poison run: other garbage in scratch registers and above the arguments must not change the result
    p1 = subprocess.run([exe], capture_output=True, timeout=120)
    p2 = subprocess.run([exe, "a5c3e1f7"], capture_output=True, timeout=120)
    if p1.returncode == 0 and p2.returncode == 0 and p1.stdout != p2.stdout:
        return dict(res, verdict="excluded", reasons=["the lifted code reads registers or stack its symbol's ABI does "
                                                      "not pass (an optimized custom convention)"])
    r = do.run_mode(exe, e64, vectors, regions, ret_size, ret_leaves)
    if missing:
        res["unlifted_callees"] = missing[:10]
    res.update({k: v for k, v in r.items() if k != "verdict"})
    res["verdict"] = r["verdict"]
    if r["verdict"] in ("fail", "manual_nan") and ret_kind == "x87":
        # only the exactness marker differs: the port's rounded result equals the stored lifted result
        if excess_only(exe, e64, regions, ret_size):
            res["verdict"], res["diff_kind"] = "fail", "x87_excess_return"
            res["reasons"] = ["the lifted result in ST(0) carries more precision than the declared float/double: "
                              "equal as stored, different for a caller that keeps computing with ST(0)"]
    if res["verdict"] == "manual_nan":
        # the result's types: what is returned, the object a non-const method modifies, non-const out-parameters
        rts = []
        if prk[0] in ("rec", "scalar"):
            rts.append(prk[1])
        if p["cls"] and not p["const"]:
            rts.append(p["cls"])
        for qt, k in zip(p["params"], pk):
            if k[0] == "rec" and k[2] in ("ref", "ptr") and "const" not in qt:
                rts.append(k[1])
        res["result_types"] = sorted(set(rts))
        res["callee_name"] = a["qname"].split("::")[-1]
        classify_caveat(addr, res)
    if r["verdict"] == "excluded" and "crashed" in " ".join(r.get("reasons", [])):
        res["reasons"].append("an unmodelled path: a call or memory access outside what the harness maps")
    return res


# pass_nan_caveat, accepted by the user 2026-11-28: a float function whose only difference from the recomp is NaN
# payload bits. ALL guards are required (any failure leaves it manual_nan):
#   (a) the tame half (finite, normal inputs) is bit-identical;
#   (b) every difference is NaN against NaN on a float leaf, with input or default NaN payloads, the bytes around each
#       object identical (difforacle.caveat_conditions);
#   (c) the mutation battery against this oracle admitted no non-equivalent mutant (data/liftoracle_mutants.json,
#       written by tools/difforacle_validate.py --reference lifted --record);
#   (d) no direct caller views a value as integer bits (difforacle.bitview_consumers).
AUTO_CAVEAT = True
MUTANTS = os.path.join(ROOT, "data", "liftoracle_mutants.json")


def mutant_evidence(addr):
    r = (json.load(open(MUTANTS)) if os.path.isfile(MUTANTS) else {}).get("0x%08x" % addr)
    if not r:
        return "no mutant battery recorded against the lifted oracle"
    if r.get("mutants", 0) == 0 or not r.get("killed"):
        return (f"the mutant battery is vacuous ({r.get('compiling', 0)} of {r.get('mutants', 0)} mutants compile, "
                f"{r.get('killed', 0)} killed): it proves nothing")
    return "hold" if r.get("admitted") == 0 else f"{r['admitted']} non-equivalent mutants admitted: {r.get('admitted_list')}"


def classify_caveat(addr, res, mutant_result=None):
    """Apply the guards to a manual_nan result; mutant_result overrides the recorded battery (the grinder's own gate)."""
    prev = res.get("caveat_check") or {}
    a_b = prev.get("a_b") or (prev.get("b") if prev.get("b") is not None else None)   # kept across re-classification
    tame = res.get("diff_tame", 1)
    c = mutant_result if mutant_result is not None else mutant_evidence(addr)
    d = do.census_consumers(res.get("result_types", []), res.get("callee_name", ""), addr)
    checks = {"a": "hold" if tame == 0 else f"{tame} tame vectors differ",
              "b": "hold" if a_b == "hold" else (a_b or "not checked"),
              "c": c, "d": "hold" if not d else f"bit-view consumers: {d[:3]}"}
    res["caveat_check"] = checks
    if AUTO_CAVEAT and all(v == "hold" for v in checks.values()):
        res["verdict"] = "pass_nan_caveat"
        res["reasons"] = ["bit-exact on the tame half; only NaN payload bits differ (compiler-chosen operand order); "
                          "mutation gate admitted no mutant; no bit-view consumer"]


def excess_only(e32, e64, regions, ret_size):
    a = subprocess.run([e32], capture_output=True).stdout.decode().split("\n")
    b = subprocess.run([e64], capture_output=True).stdout.decode().split("\n")
    for x, y in zip(a, b):
        if x == y:
            continue
        fx, fy = x.split(), y.split()
        if fx[0] != fy[0] or fx[2:] != fy[2:]:
            return False
        rx, ry = bytes.fromhex(fx[1]), bytes.fromhex(fy[1])
        if rx[:ret_size - 4] != ry[:ret_size - 4]:
            return False
    return True


def port_tramp(p, pk, prk, ret_kind, ret_size, n):
    body = do.tramp(p, None, pk, prk, ret_size if ret_kind != "x87" else ret_size - 4, n)
    if ret_kind == "x87":
        # the marker word after the result: 0 (a port result is exact as declared)
        body = body.replace("void fnv_tramp(void** a)\n{\n",
                            f"void fnv_tramp(void** a)\n{{\n    __builtin_memset((char*)a[{n}] + {ret_size - 4}, 0, 4);\n", 1)
    return body


def lifted_main(addr, a, pk, regions, ret_kind, ret_size, nargs_bytes, callee_pops):
    """The reference program: rt.h's runner over a guest arena, calling f_addr with the MSVC ABI."""
    pushes = []
    first = 1 if a["method"] else 0
    regs = []
    for i, k in enumerate(pk):
        ga = f"G(a[{i + first}])"
        if k[0] == "scalar" and k[2] == "val":
            if do.SCALARS[k[1]][0] == 8:
                pushes.append((f"M32({ga} + 4)", f"M32({ga})"))
            else:
                sz = do.SCALARS[k[1]][0]
                v = {1: f"(uint32_t)M8({ga})", 2: f"(uint32_t)M16({ga})", 4: f"M32({ga})"}[sz]
                pushes.append((v,))
        else:
            pushes.append((ga,))
    fast = []
    if a["conv"] == "__fastcall":
        # the first two 4-byte integer/pointer arguments go in ecx, edx
        for idx, (k, pu) in enumerate(zip(pk, pushes)):
            if len(fast) < 2 and len(pu) == 1 and not (k[0] == "scalar" and k[2] == "val" and do.SCALARS[k[1]][1] == "f"):
                fast.append(idx)
    lines = []
    for idx in reversed(range(len(pushes))):
        if idx in fast:
            continue
        for v in pushes[idx]:
            lines.append(f"    PUSH({v});")
    if ret_kind == "sret":
        lines.append(f"    PUSH(G(a[{len(regions)}]));")
    if a["method"]:
        lines.append("    s.ecx = G(a[0]);")
    for reg, idx in zip(("ecx", "edx"), fast):
        lines.append(f"    s.{reg} = {pushes[idx][0]};")
    stack_bytes = nargs_bytes - 4 * len(fast)
    after = "kTop" if callee_pops else f"kTop - {stack_bytes}u"
    res = ""
    if ret_kind == "int":
        res = f"    {{ uint32_t lo = s.eax, hi = s.edx; uint64_t v = ((uint64_t)hi << 32) | lo; __builtin_memcpy(a[{len(regions)}], &v, {ret_size}); }}\n"
    elif ret_kind == "x87":
        fs = ret_size - 4
        ty = "float" if fs == 4 else "double"
        res = (f"    if (s.depth != 1) {{ fprintf(stderr, \"x87 depth %d after return\\n\", s.depth); exit(4); }}\n"
               f"    {{ double st = s.st[0]; {ty} v = ({ty})st; __builtin_memcpy(a[{len(regions)}], &v, {fs});\n"
               f"      uint32_t mark = (st == (double)v || st != st) ? 0u : 0xeeeeeeeeu;\n"
               f"      __builtin_memcpy((char*)a[{len(regions)}] + {fs}, &mark, 4); s.depth = 0; }}\n")
    elif ret_kind == "sret":
        res = f"    if (s.eax != G(a[{len(regions)}])) {{ fprintf(stderr, \"hidden result pointer not returned\\n\"); exit(4); }}\n"
    check_depth = "" if ret_kind == "x87" else \
        "    if (s.depth != 0) { fprintf(stderr, \"x87 depth %d after return\\n\", s.depth); exit(4); }\n"
    return f'''// generated by tools/liftoracle.py: the lifted reference for 0x{addr:08x} ({a["qname"]}, {a["conv"]})
#include "fnv_recomp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "lifted_harness.h"

void f_{addr:08x}(FnvCpu& s);
FnvFn harness_lookup(uint32_t) {{ return nullptr; }}

namespace {{
constexpr uint32_t kTop = 0x{GUEST_STACK_TOP:08x}u, kStackSize = 0x100000u, kArena = 0x40000000u;
uint8_t* g_arena;
uint32_t g_poison = 0x5a5a5a5au;
uint32_t g_next = 0x{GUEST_REGIONS:08x}u;
}}
struct SysExt
{{
    static void out(const char* b, unsigned n) {{ fwrite(b, 1, n, stdout); }}
    static void* map(unsigned n)
    {{
        const uint32_t g = g_next;
        g_next += (n + 0xfffu) & ~0xfffu;
        mprotect(g_arena + g, n, PROT_READ | PROT_WRITE);
        return g_arena + g;
    }}
    static void protect(void* p, unsigned n) {{ mprotect(p, n, PROT_NONE); }}
}};
#define DORC_SYS_EXTERN
#include "rt.h"

static inline uint32_t G(void* p) {{ return (uint32_t)((uint8_t*)p - g_arena); }}

extern "C" void fnv_tramp(void** a)
{{
    FnvCpu s;
    memset(&s, 0, sizeof s);
    s.esp = kTop;
    s.ebx = 0x0b0b0b0bu; s.esi = 0x05050505u; s.edi = 0x0d0d0d0du; s.ebp = 0x0e0e0e0eu;
    // state outside the ABI (scratch registers, the stack above the arguments) holds run-dependent garbage: a
    // function that reads it takes inputs the symbol does not declare, and the poison run tells
    s.eax = g_poison ^ 0x13572468u; s.ecx = g_poison ^ 0x2468ace0u; s.edx = g_poison ^ 0x0f1e2d3cu;
    for (uint32_t k = 0; k < 64; k++) M32(kTop + 4 * k - 0x80u) = g_poison * 2654435761u + k * 0x9e3779b9u;
    s.esp = kTop;
{chr(10).join(lines)}
    PUSH(0x00fffff0u);                                         // the return address
    f_{addr:08x}(s);
    if (s.esp != {after}) {{ fprintf(stderr, "esp %08x after return, expected %08x\\n", s.esp, (unsigned)({after})); exit(4); }}
    if (s.ebx != 0x0b0b0b0bu || s.esi != 0x05050505u || s.edi != 0x0d0d0d0du || s.ebp != 0x0e0e0e0eu)
    {{ fprintf(stderr, "a callee-saved register changed\\n"); exit(4); }}
{check_depth}{res}}}

int main(int argc, char** argv)
{{
    if (argc > 1) g_poison = (uint32_t)strtoul(argv[1], nullptr, 16);
    g_arena = (uint8_t*)mmap(nullptr, kArena, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    fnv_gb = (uintptr_t)g_arena;
    mprotect(g_arena + kTop - kStackSize, kStackSize + 0x1000u, PROT_READ | PROT_WRITE);
    FILE* f = fopen("{os.path.join(WORK, 'rdata.bin')}", "rb");
    if (!f) {{ fprintf(stderr, "no rdata image\\n"); return 5; }}
    uint32_t va = 0, n = 0;
    fread(&va, 4, 1, f); fread(&n, 4, 1, f);
    const uint32_t lo = va & ~0xfffu, len = ((va + n + 0xfffu) & ~0xfffu) - lo;
    mprotect(g_arena + lo, len, PROT_READ | PROT_WRITE);
    fread(g_arena + va, 1, n, f);
    fclose(f);
    mprotect(g_arena + lo, len, PROT_READ);                   // the exe's read-only data, read-only
    dorc_run();
    return 0;
}}
'''


def write_rdata():
    """The exe's .rdata as it is in the file (va, size, bytes), for the lifted program to map read-only."""
    p = os.path.join(WORK, "rdata.bin")
    os.makedirs(WORK, exist_ok=True)
    e = do.Exe()
    import struct
    for name, va, vsize, rsize, rptr, ch in e.secs:
        if name == ".rdata":
            open(p, "wb").write(struct.pack("<II", e.base + va, rsize) + e.b[rptr:rptr + rsize])
            return
    raise SystemExit("no .rdata in the exe")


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
        addrs = [int(r["address"], 16) for r in csv.DictReader(open(os.path.join(ROOT, "docs", "effort_input.csv")))]
    else:
        addrs = [int(x, 16) for x in a.targets.split(",")]
    units = do.Units()
    do._UNITS_FOR_BITVIEW[:] = [units]
    lifted = Lifted()
    write_rdata()
    out = {}
    for addr in addrs:
        try:
            r = grade(addr, units, lifted, a.port_root, a.vectors)
        except subprocess.TimeoutExpired:
            r = {"address": "0x%08x" % addr, "verdict": "excluded", "reasons": ["run timed out"]}
        out[r["address"]] = r
        print(f"{r['address']} {r.get('decomp', '')[:40]:40.40} {r['verdict']:9} {'; '.join(r['reasons'])[:150]}", flush=True)
    if a.json:
        json.dump(out, open(a.json, "w"), indent=1, sort_keys=True)
    if not a.keep:
        for d in os.listdir(WORK) if os.path.isdir(WORK) else []:
            if d != "rdata.bin":
                shutil.rmtree(os.path.join(WORK, d), ignore_errors=True)


if __name__ == "__main__":
    main()
