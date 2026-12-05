#!/usr/bin/env python3
"""The LP64-port worklist and ledger: for every function of the decomp, what it calls, how ready it is to port,
what it costs, what it is worth, and whether it needs Claude (the escalation set). Deterministic: no model anywhere;
the same inputs give byte-identical outputs. This is the layer that feeds the porting pipeline.

usage: python3 -I tools/worklist.py [--decomp ../fnv_decomp] [--shards ../fnv-web-recomp/out/recomp]
                                    [--prof ../fnv_prof.txt] [--md docs/WORKLIST.md] [--json data/ledger.json]

Inputs (read only; nothing of the game's executable is written out, only addresses, names and counts):
  decomp      build/units.json (the function universe: address, mangled symbol, unit, size) and src/ + include/
              (each function's body, from its `// @fnv 0x...` annotation to the next)
  shards      the recompiler's lifted code (out/recomp/recomp_NN.cpp, made from the player's own exe): exact direct
              call edges (RCALL/RCALLK/RJMP to f_/fl_), counts of indirect calls (RCALLI*, TAILCALL) and import calls
  prof        the console profile (FNV_PROFILE_STACK, fnv_prof.txt): per-function self/inclusive samples, and the
              caller->callee pairs actually observed (they add the virtual-call edges the static graph cannot see)
  fnv-native  docs/effort_input.csv (the hand-ported LP64 sample, its A/P/M labels), tests/oracle/spec*.txt (which of
              them the decomp oracle compares; they pass `make test`), the guest-layout hooks (hook/*.cpp FNV_HOOK)

Definitions (all written out again in WORKLIST.md):
  effort      A mechanical / P converter + review / M manual. Rule over tools/pattern_scan.py's categories:
              M if the body defines or uses a placeholder (per-site stand-in) type, has inline asm, a hand-stored
              vtable or placeholder vtable slots; P if it has any other manual-group (M) pattern except raw offsets
              and exe-named data (both mechanical in the sample), or a Win32/D3D call; else A. The hand-labelled sample
              keeps its own label (and the rule's agreement with it is reported).
  type gates  an engine class (one the Xbox PDB notes name) that the function's body names and that its own file
              or a header it includes (quoted includes, transitively) defines (any namespace: units wrap their
              partial views in per-function namespaces), when the files
              that define it disagree on its body; or a type with a `pdb: ... size X (here Y)` partial-layout note.
              Each is a layout-DB decision (the one real layout); the function waits for it. Classes the sample
              port's headers (fnv-native/include/fnv) define are decided and do not gate. Names defined with
              different bodies under the same qualified name that are not engine classes are unit-local stand-ins
              (local_type_conflicts per function): a mechanical rename, no escalation.
  state       oracle (in the sample and compared by the decomp oracle) / ported (in the sample) / unported. A
              guest-layout native (fnv-native's hooks, checked against the lifted code) is a flag, not an LP64 state.
  callees     direct calls into the universe, plus profiled caller->callee pairs. A call to an address inside a
              function is that function. Calls outside the universe (CRT, Havok, D3DX...) are "external": they
              do not block (the port links a native library for them) and are counted per function.
  ready       unported, and every callee is ported/oracle (leaves are ready). Indirect calls do not block.
  level       over the unported call graph without the cycle-closing edges of a depth-first search (address
              order): 0 = nothing unported below; else 1 + the deepest unported callee. A dropped edge's callee is
              listed in stub_callees (the oracle harness stubs it). Cycle groups (strongly connected components)
              are reported as `group` (their lowest address).
  order       level, then profile weight (self samples), then how many unported functions call it, then effort
              (A, P, M), then address.
  escalation  effort M, or any type gate: these go to Claude, separately from the automatic worklist.
"""
import argparse
import csv
import glob
import hashlib
import json
import os
import re
import sys
from collections import defaultdict

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
TOP = os.path.dirname(ROOT)
sys.path.insert(0, HERE)
import pattern_scan as ps  # noqa: E402

FNV_RE = re.compile(r"//\s*@fnv\s+(0x[0-9a-fA-F]{8})")
EXTS = (".cpp", ".c", ".h", ".inl", ".hpp", ".cxx")
M_RULE = {"placeholder_type", "inline_asm", "manual_vtable_store", "vtable_padding_decl"}
P_EXTRA = {"win32_api", "d3d_dx"}
P_NOT = {"raw_offset", "exe_data_symbol"}                 # mechanical in the hand-labelled sample
# a per-site stand-in type used as a type (scope, pointer, reference, template/cast argument) in the body; the
# stand-in is usually declared above the function's annotation, so pattern_scan's in-body placeholder_type misses it
PLACEHOLDER_USE = re.compile(r"\b(?:\w*FUN_[0-9a-fA-F]{8}\w*|\w+_(?:cls|shell|class|Class|mob|act|vs|Stub|Shim))\b"
                             r"(?=\s*(?:::|\*|&|>|<))")
GROUP = {n: g for n, g, _, _ in ps.CATEGORIES}
EFFORT_RANK = {"A": 0, "P": 1, "M": 2}


def sha(path):
    h = hashlib.sha1()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()[:16]


def demangle(sym):
    """Readable name from an MSVC symbol (enough for a worklist: Class::Method, operators by code)."""
    if sym.startswith("??") and len(sym) > 3 and not sym.startswith("??_C") and not sym.startswith("??$"):
        code = sym[1:4] if sym[2] == "_" else sym[1:3]      # ?0 ctor, ?1 dtor, ?_G ...: the class follows directly
        sym = "?" + code + "@" + sym[1 + len(code):]
    m = re.match(r"^\?(\?[0-9A-Z_]{1,2}|[\w$]+)@((?:[\w$]+@)*)@", sym)
    if not m:
        m2 = re.match(r"^\?([\w$]+)@", sym)          # templates and the like: the plain name is enough here
        return m2.group(1) if m2 else sym.lstrip("_?")
    name, scope = m.group(1), [s for s in m.group(2).split("@") if s]
    ops = {"?0": "<ctor>", "?1": "<dtor>", "?4": "operator=", "?8": "operator==", "?9": "operator!=", "?A": "operator[]",
           "?D": "operator*", "?G": "operator-", "?H": "operator+", "?_G": "<scalar deleting dtor>",
           "?_E": "<vector deleting dtor>", "?K": "operator/", "?Y": "operator+=", "?Z": "operator-=", "?X": "operator*="}
    name = ops.get(name, name)
    if name in ("<ctor>", "<dtor>") and scope:
        name = ("~" if name == "<dtor>" else "") + scope[0]
    return "::".join(list(reversed(scope)) + [name])


# ---- the universe ------------------------------------------------------------------------------------------------
def load_units(decomp):
    d = json.load(open(os.path.join(decomp, "build", "units.json")))
    fns = {}
    for u in d["units"]:
        for f in u["functions"]:
            a = int(f["address"], 16)
            if a not in fns:
                fns[a] = {"symbol": f.get("symbol", ""), "unit": u["source"], "size": int(f.get("size", 0))}
    return fns


# ---- bodies, patterns, type definitions --------------------------------------------------------------------------
TOK = re.compile(r"\bnamespace\s+(\w*)\s*\{|"
                 r"\b(?:class|struct|union)\s+(?:__declspec\([^)]*\)\s*)?([A-Za-z_]\w*)\s*(?:final\s*)?(?::[^;{}()]*)?\{|"
                 r"\{|\}")
HERE_NOTE = re.compile(r"pdb: (?:class|struct) (\w+), size (0x[0-9a-f]+) \(here (0x[0-9a-f]+)\)")
IDENT = re.compile(r"[A-Za-z_]\w*")
PDB_NAMED = re.compile(r"pdb: (?:class|struct) (\w+)")
INCLUDE = re.compile(r'^\s*#\s*include\s*"([^"]+)"', re.M)


def scan_file(path, rel):
    """Per file: functions (address -> code text, categories) and namespace-scope type definitions
    (qualified name -> normalized body)."""
    raw = open(path, encoding="utf-8", errors="replace").read()
    code = ps.strip_comments_and_strings(raw)
    raw_lines, code_lines = raw.split("\n"), code.split("\n")
    funcs = {}
    cur, buf, cats = None, [], set()
    for rl, cl in zip(raw_lines, code_lines):
        m = FNV_RE.search(rl)
        if m:
            if cur is not None:
                funcs.setdefault(cur, ("", set()))
                funcs[cur] = (funcs[cur][0] + "\n".join(buf), funcs[cur][1] | cats)
            cur, buf, cats = int(m.group(1), 16), [], set()
        if cur is not None:
            buf.append(cl)
            for name, _, rx, _ in ps.COMPILED:
                if rx.search(cl):
                    cats.add(name)
    if cur is not None:
        funcs.setdefault(cur, ("", set()))
        funcs[cur] = (funcs[cur][0] + "\n".join(buf), funcs[cur][1] | cats)
    # type definitions with scope: namespaces qualify, types nest, anything else (function bodies, enums,
    # initializers) makes what is inside local
    types = {}
    stack = []                                            # ("ns", name) / ("type", name, start) / ("block",)
    for m in TOK.finditer(code):
        if m.group(0) == "}":
            if stack:
                top = stack.pop()
                if top[0] == "type" and not any(s[0] == "block" for s in stack):
                    q = "::".join(s[1] for s in stack if s[0] in ("ns", "type")) + ("::" if any(s[0] in ("ns", "type") for s in stack) else "") + top[1]
                    body = re.sub(r"\s+", " ", code[top[2]:m.start()]).strip()
                    types.setdefault(q, body)
            continue
        if m.group(0).startswith("namespace"):
            stack.append(("ns", m.group(1) or "<anon:" + rel + ">"))
        elif m.group(2):
            stack.append(("type", m.group(2), m.end()))
        else:
            stack.append(("block",))
    partial = {n for n, real, here in HERE_NOTE.findall(raw) if real != here}
    return funcs, types, partial, set(PDB_NAMED.findall(raw)), INCLUDE.findall(raw)


# ---- the lifted call graph ---------------------------------------------------------------------------------------
LFUNC = re.compile(r"^void f_([0-9a-f]{8})\(FnvCpu& s_\)\n\{\n(.*?)^\}\n", re.M | re.S)
DIRECT = re.compile(r"\b(?:RCALL|RCALLK|RJMP)\(\s*(?:f|fl)_([0-9a-f]{8})")
INDIRECT = re.compile(r"\bRCALLI[K]?\(\s*(?!M32\(\(uint32_t\)\(0u \+ 0x[0-9a-f]+u\)\))|\bTAILCALL\(")
IMPORT = re.compile(r"\bRCALLI[K]?\(\s*M32\(\(uint32_t\)\(0u \+ 0x([0-9a-f]+)u\)\)")


def lifted_graph(shards):
    calls, indirect, imports = {}, {}, {}
    for p in sorted(glob.glob(os.path.join(shards, "recomp_[0-9][0-9].cpp"))):
        text = open(p, encoding="utf-8", errors="replace").read()
        for m in LFUNC.finditer(text):
            a = int(m.group(1), 16)
            if a in calls:
                continue
            b = m.group(2)
            calls[a] = sorted({int(x, 16) for x in DIRECT.findall(b)})
            indirect[a] = len(INDIRECT.findall(b))
            imports[a] = len(IMPORT.findall(b))
    return calls, indirect, imports


def load_prof(path):
    self_, incl, edges, total = defaultdict(int), defaultdict(int), defaultdict(int), 0
    if not path or not os.path.exists(path):
        return self_, incl, edges, 0
    for line in open(path):
        p = line.split()
        if not p:
            continue
        if p[0] == "I" and len(p) >= 4:
            total += int(p[3])
        elif p[0] == "F" and len(p) >= 4 and not p[1].startswith("f"):
            self_[int(p[1], 16)] += int(p[2])
            incl[int(p[1], 16)] += int(p[3])
        elif p[0] == "E" and len(p) >= 4:
            edges[(int(p[1], 16), int(p[2], 16))] += int(p[3])
    return self_, incl, edges, total


# ---- strongly connected components (iterative Tarjan) ------------------------------------------------------------
def sccs(nodes, succ):
    index, low, on, st, out = {}, {}, set(), [], []
    counter = 0
    for root in nodes:
        if root in index:
            continue
        work = [(root, iter(succ.get(root, ())))]
        index[root] = low[root] = counter; counter += 1
        st.append(root); on.add(root)
        while work:
            v, it = work[-1]
            advanced = False
            for w in it:
                if w not in index:
                    index[w] = low[w] = counter; counter += 1
                    st.append(w); on.add(w)
                    work.append((w, iter(succ.get(w, ()))))
                    advanced = True
                    break
                elif w in on:
                    low[v] = min(low[v], index[w])
            if advanced:
                continue
            work.pop()
            if work:
                low[work[-1][0]] = min(low[work[-1][0]], low[v])
            if low[v] == index[v]:
                comp = []
                while True:
                    w = st.pop(); on.discard(w); comp.append(w)
                    if w == v:
                        break
                out.append(sorted(comp))
    return out                                            # reverse topological: callees' groups come first


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--decomp", default=os.path.join(TOP, "fnv_decomp"))
    ap.add_argument("--shards", default=os.path.join(TOP, "fnv-web-recomp", "out", "recomp"))
    ap.add_argument("--prof", default=os.path.join(TOP, "fnv_prof.txt"))
    ap.add_argument("--md", default=os.path.join(ROOT, "docs", "WORKLIST.md"))
    ap.add_argument("--json", default=os.path.join(ROOT, "data", "ledger.json"))
    a = ap.parse_args()

    fns = load_units(a.decomp)
    starts = sorted(fns)
    import bisect

    def owner(addr):
        """The universe function an address belongs to (its start, or inside it), else None."""
        if addr in fns:
            return addr
        i = bisect.bisect_right(starts, addr) - 1
        if i >= 0 and addr < starts[i] + max(fns[starts[i]]["size"], 1):
            return starts[i]
        return None

    # bodies, categories, types
    body, cats, file_of = {}, defaultdict(set), {}
    defs = defaultdict(dict)                              # qualified type -> {file: body}
    pdb_classes = set()
    includes = {}
    file_types, file_partial = {}, {}
    for base in ("src", "include"):
        for dp, dns, fs in os.walk(os.path.join(a.decomp, base)):
            dns.sort()
            for fn in sorted(fs):
                if not fn.endswith(EXTS):
                    continue
                path = os.path.join(dp, fn)
                rel = os.path.relpath(path, a.decomp)
                funcs, types, partial, named, incs = scan_file(path, rel)
                pdb_classes |= named
                includes[rel] = incs
                for addr, (text, c) in funcs.items():
                    body[addr] = body.get(addr, "") + "\n" + text
                    cats[addr] |= c
                    file_of.setdefault(addr, rel)
                for q, b in types.items():
                    defs[q][rel] = b
                file_types[rel] = set(types)
                file_partial[rel] = partial
    conflict = {q for q, by in defs.items() if len(by) > 1 and len(set(by.values())) > 1}

    def resolve(frm, inc):
        for base in (os.path.dirname(frm), "src", "include"):
            c = os.path.normpath(os.path.join(base, inc))
            if c in includes:
                return c
        return None
    visible_memo = {}

    def visible(rel):
        """The files whose definitions a unit sees: itself and its quoted includes, transitively."""
        if rel in visible_memo:
            return visible_memo[rel]
        seen, todo = {rel}, [rel]
        while todo:
            x = todo.pop()
            for inc in includes.get(x, ()):
                r = resolve(x, inc)
                if r and r not in seen:
                    seen.add(r)
                    todo.append(r)
        visible_memo[rel] = frozenset(seen)
        return visible_memo[rel]
    simple = lambda q: q.rsplit("::", 1)[-1]
    # engine classes: those the Xbox PDB notes name (`pdb: class X` / `pdb: struct X`). A unit's own copy of one, in
    # any namespace (units often wrap theirs in `namespace fnv_00xxxxxx`), is a partial view the port must unify with
    # the one real layout: when the copies differ, that class is a layout-DB decision. Every other name defined with
    # different bodies under the same qualified name is a unit-local stand-in clash (Owner, Flt, ...), fixed
    # mechanically by giving each unit's copy a private namespace
    engine = set(pdb_classes)
    by_simple = defaultdict(dict)
    for q, by in defs.items():
        if simple(q) in engine:
            for f_, b_ in by.items():
                by_simple[simple(q)].setdefault(f_, b_)
    # classes whose LP64 layout the sample port already settled (fnv-native/include/fnv): decided, no longer gates
    decided = set()
    for p_ in sorted(glob.glob(os.path.join(ROOT, "include", "fnv", "*.h"))):
        decided |= set(re.findall(r"^\s*(?:class|struct)\s+(?:alignas\([^)]*\)\s+)?([A-Za-z_]\w+)\s*(?::[^;{]*)?(?:\{|$)",
                                  open(p_).read(), re.M))
    engine_conflict = {n for n, by in by_simple.items() if len(by) > 1 and len(set(by.values())) > 1
                       and n not in decided}

    # sample port and oracle
    sample = {}
    for r in csv.DictReader(open(os.path.join(ROOT, "docs", "effort_input.csv"))):
        sample[int(r["address"], 16)] = r["automation"].strip()
    oracle = set()
    for p in sorted(glob.glob(os.path.join(ROOT, "tests", "oracle", "spec*.txt"))):
        for line in open(p):
            m = re.search(r"\b0x([0-9a-fA-F]{8})\b", line.split("#")[0])
            if m:
                oracle.add(int(m.group(1), 16))
    guest = set()
    for p in sorted(glob.glob(os.path.join(ROOT, "hook", "*.cpp"))):
        guest |= {int(x, 16) for x in re.findall(r"FNV_HOOK\(([0-9a-fA-F]{8})", open(p).read())}

    calls, indirect, imports = lifted_graph(a.shards)
    pself, pincl, pedges, ptotal = load_prof(a.prof)

    # per function
    led = {}
    agree = total_s = 0
    for addr in starts:
        f = fns[addr]
        cs = set(cats.get(addr, ()))
        if PLACEHOLDER_USE.search(body.get(addr, "")):
            cs.add("placeholder_type_use")
        c = sorted(cs)
        if cs & (M_RULE | {"placeholder_type_use"}):
            rule = "M"
        elif any(GROUP.get(x) == "M" and x not in P_NOT for x in cs) or cs & P_EXTRA:
            rule = "P"
        else:
            rule = "A"
        effort = sample.get(addr, rule)
        if addr in sample:
            total_s += 1
            agree += rule == sample[addr]
        src_file = file_of.get(addr)
        gates = []
        if src_file:
            ids = set(IDENT.findall(body.get(addr, "")))
            local = []
            seen_types = sorted({q for vf in visible(src_file) for q in file_types.get(vf, ())})
            for q in seen_types:
                n = simple(q)
                if n not in ids:
                    continue
                if n in engine_conflict:
                    if n not in gates:
                        gates.append(n)
                elif q in conflict:
                    local.append(q)
            for n in sorted({n for vf in visible(src_file) for n in file_partial.get(vf, ())}):
                if n in ids and n not in gates:
                    gates.append(n + " (partial layout)")
        direct, external = set(), set()
        for t in calls.get(addr, ()):
            o = owner(t)
            if o is None:
                external.add(t)
            elif o != addr:
                direct.add(o)
        state = "oracle" if addr in sample and addr in oracle else "ported" if addr in sample else "unported"
        led[addr] = {"name": demangle(f["symbol"]), "symbol": f["symbol"], "unit": f["unit"], "file": src_file,
                     "size": f["size"], "effort": effort, "effort_rule": rule, "categories": c, "type_gates": gates,
                     "state": state, "guest_native": addr in guest,
                     "local_type_conflicts": local if src_file else [], "callees": sorted(direct), "observed": [],
                     "external": len(external), "indirect": indirect.get(addr, 0), "imports": imports.get(addr, 0),
                     "lifted": addr in calls, "self": pself.get(addr, 0), "incl": pincl.get(addr, 0)}
    for (cr, ce), n in sorted(pedges.items()):
        oc, oe = owner(cr), owner(ce)
        if oc is not None and oe is not None and oc != oe and oe not in led[oc]["callees"]:
            if oe not in led[oc]["observed"]:
                led[oc]["observed"].append(oe)
    for v in led.values():
        v["observed"].sort()

    done = {k for k, v in led.items() if v["state"] != "unported"}
    succ = {k: [x for x in v["callees"] + v["observed"] if x not in done] for k, v in led.items() if k not in done}
    callers = defaultdict(int)
    for k, v in succ.items():
        for x in v:
            callers[x] += 1
    comps = sccs(sorted(succ), succ)
    comp_of = {}
    for i, comp in enumerate(comps):
        for x in comp:
            comp_of[x] = i
    # levels over the graph with the cycle-closing (back) edges of a depth-first search removed: nodes in address
    # order, callees in address order. A back edge's callee must be a stub (or a forward declaration) while its caller
    # is ported and checked; within a cycle group the order is then still callees first
    level, back = {}, defaultdict(list)
    state_ = {}                                           # 1 on the stack, 2 done
    for root in sorted(succ):
        if root in state_:
            continue
        stack = [(root, iter(sorted(set(succ[root]))))]
        state_[root] = 1
        while stack:
            v, it = stack[-1]
            pushed = False
            for w in it:
                s_ = state_.get(w)
                if s_ is None:
                    state_[w] = 1
                    stack.append((w, iter(sorted(set(succ[w])))))
                    pushed = True
                    break
                if s_ == 1:
                    back[v].append(w)
            if pushed:
                continue
            stack.pop()
            state_[v] = 2
            bset = set(back[v])
            level[v] = 1 + max((level[w] for w in set(succ[v]) if w not in bset), default=-1)
    for k, v in led.items():
        if k in done:
            v.update(level=None, ready=False, stub_callees=[], group=None, callers_unported=callers.get(k, 0))
            continue
        i = comp_of[k]
        v.update(level=level[k], ready=not succ[k], stub_callees=["0x%08x" % x for x in sorted(set(back[k]))],
                 group=(comps[i][0] if len(comps[i]) > 1 else None), callers_unported=callers.get(k, 0))
        why = []
        if v["effort"] == "M":
            why.append("effort M")
        if v["type_gates"]:
            why.append("type gate")
        v["escalation"] = why
    order = sorted((k for k in led if k not in done),
                   key=lambda k: (led[k]["level"], -led[k]["self"], -led[k]["callers_unported"],
                                  EFFORT_RANK[led[k]["effort"]], k))
    auto = [k for k in order if not led[k]["escalation"]]
    esc = [k for k in order if led[k]["escalation"]]
    for r, k in enumerate(auto):
        led[k]["rank"] = r + 1
        led[k]["queue"] = "auto"
    for r, k in enumerate(esc):
        led[k]["rank"] = r + 1
        led[k]["queue"] = "claude"

    # gates: which conflicts hold back the most functions (and profile weight)
    gate_fns, gate_w = defaultdict(int), defaultdict(int)
    for k in order:
        for g in led[k]["type_gates"]:
            gate_fns[g] += 1
            gate_w[g] += led[k]["incl"]
    gates_top = sorted(gate_fns, key=lambda g: (-gate_fns[g], g))[:40]

    # ---- outputs ------------------------------------------------------------------------------------------------
    inputs = {"units.json": sha(os.path.join(a.decomp, "build", "units.json")),
              "fnv_prof.txt": sha(a.prof) if os.path.exists(a.prof) else None,
              "shards": len(glob.glob(os.path.join(a.shards, "recomp_[0-9][0-9].cpp"))),
              "lifted_functions": len(calls), "effort_input.csv": sha(os.path.join(ROOT, "docs", "effort_input.csv"))}
    cnt = lambda pred: sum(1 for v in led.values() if pred(v))
    stats = {
        "functions": len(led),
        "with_source": cnt(lambda v: v["file"]),
        "lifted": cnt(lambda v: v["lifted"]),
        "state": {s: cnt(lambda v, s=s: v["state"] == s) for s in ("oracle", "ported", "unported")},
        "guest_native": cnt(lambda v: v["guest_native"]),
        "effort": {e: cnt(lambda v, e=e: v["state"] == "unported" and v["effort"] == e) for e in "APM"},
        "effort_rule_agreement_on_sample": f"{agree}/{total_s}",
        "ready_now": cnt(lambda v: v.get("ready")),
        "ready_now_auto": cnt(lambda v: v.get("ready") and not v.get("escalation")),
        "levels": 1 + max((v["level"] for v in led.values() if v["level"] is not None), default=-1),
        "cycle_groups": sum(1 for c in comps if len(c) > 1),
        "functions_in_cycles": sum(len(c) for c in comps if len(c) > 1),
        "largest_cycle_group": max((len(c) for c in comps), default=0),
        "auto_queue": len(auto), "claude_queue": len(esc),
        "claude_effort_M": cnt(lambda v: "effort M" in v.get("escalation", ())),
        "claude_type_gate": cnt(lambda v: "type gate" in v.get("escalation", ())),
        "conflicting_type_names": len(conflict),
        "conflicting_engine_classes": len(engine_conflict),
        "decided_classes": sorted(decided & set(by_simple)),
        "functions_with_local_conflicts_only": cnt(lambda v: v["local_type_conflicts"] and not v["type_gates"]),
        "level0_with_stubs": cnt(lambda v: v["level"] == 0 and not v.get("ready")),
        "back_edges": sum(len(x) for x in back.values()),
        "edges_direct": sum(len(v["callees"]) for v in led.values()),
        "edges_observed_only": sum(len(v["observed"]) for v in led.values()),
        "profile_samples": ptotal,
    }
    os.makedirs(os.path.dirname(a.json), exist_ok=True)
    out = {"definitions": __doc__.split("Definitions (all written out again in WORKLIST.md):")[1].strip(),
           "inputs": inputs, "stats": stats,
           "gates": [{"type": g, "functions": gate_fns[g], "incl_samples": gate_w[g],
                      "defined_in_files": len(by_simple.get(g.replace(" (partial layout)", ""), {})),
                      "distinct_bodies": len(set(by_simple.get(g.replace(" (partial layout)", ""), {}).values())),
                      "files": sorted(by_simple.get(g.replace(" (partial layout)", ""), {}))[:60]}
                     for g in gates_top],
           "functions": {"0x%08x" % k: {**v, "callees": ["0x%08x" % x for x in v["callees"]],
                                         "observed": ["0x%08x" % x for x in v["observed"]],
                                         "group": ("0x%08x" % v["group"]) if v.get("group") is not None else None}
                         for k, v in sorted(led.items())}}
    with open(a.json, "w") as f:
        json.dump(out, f, indent=0, sort_keys=True)
        f.write("\n")

    pct = lambda n: 100.0 * n / max(ptotal, 1)
    L = []
    L.append("# LP64 port worklist (generated by `tools/worklist.py`; do not edit)\n")
    L.append("Deterministic: no model involved. Full ledger, one entry per function: `data/ledger.json`. Inputs: "
             + ", ".join(f"{k} {v}" for k, v in inputs.items()) + ".\n")
    L.append("## Summary\n")
    s = stats
    L.append(f"- **Functions:** {s['functions']} in `units.json`; {s['with_source']} with a source body; "
             f"{s['lifted']} in the lifted call graph.")
    L.append(f"- **State:** {s['state']['oracle']} oracle-passing, {s['state']['ported']} ported, "
             f"{s['state']['unported']} unported. {s['guest_native']} are also guest-layout natives (hooks).")
    L.append(f"- **Effort of the unported:** A {s['effort']['A']}, P {s['effort']['P']}, M {s['effort']['M']}. "
             f"The rule agrees with the hand labels on {s['effort_rule_agreement_on_sample']} sample functions.")
    L.append(f"- **Ready now:** {s['ready_now']} ({s['ready_now_auto']} of them on the automatic queue).")
    L.append(f"- **Dependency depth:** {s['levels']} levels. {s['cycle_groups']} cycle groups hold "
             f"{s['functions_in_cycles']} functions (largest {s['largest_cycle_group']}); levels drop "
             f"{s['back_edges']} cycle-closing edges, whose callees are stubbed while the caller is checked "
             f"({s['level0_with_stubs']} more functions are at level 0 that way).")
    L.append(f"- **Queues:** automatic {s['auto_queue']}, Claude {s['claude_queue']} "
             f"(effort M {s['claude_effort_M']}, type gate {s['claude_type_gate']}; a function can have both).")
    L.append(f"- **Graph:** {s['edges_direct']} direct edges, {s['edges_observed_only']} more seen only in the "
             f"profile.")
    L.append(f"- **Types:** {s['conflicting_engine_classes']} engine classes (named by the PDB notes) are defined "
             f"with different bodies in more than one file: layout-DB decisions, below (already decided by the "
             f"sample port's headers: {', '.join(s['decided_classes']) or 'none'}). Separately, "
             f"{s['conflicting_type_names']} qualified names clash between files; those that are not engine classes are "
             f"unit-local stand-ins ({s['functions_with_local_conflicts_only']} functions touch only those: a mechanical "
             f"rename, not an escalation).\n")
    L.append("## Definitions\n")
    L.append("```\n" + out["definitions"] + "\n```\n")
    L.append("## Top type gates: layout-DB decisions that unblock the most functions\n")
    L.append("| class | functions gated | profile incl % (sum) | defined in files | distinct bodies |")
    L.append("|---|---:|---:|---:|---:|")
    for g in out["gates"][:25]:
        L.append(f"| `{g['type']}` | {g['functions']} | {pct(g['incl_samples']):.1f} | {g['defined_in_files']} | {g['distinct_bodies']} |")
    L.append("")

    def row(k):
        v = led[k]
        return (f"| {v['rank']} | `0x{k:08x}` | {v['name'][:60]} | {v['effort']} | {v['level']} | "
                f"{pct(v['self']):.2f} | {v['callers_unported']} | {', '.join(v['escalation']) or ''} |")
    hdr = ["| rank | address | name | effort | level | self % | unported callers | escalation |",
           "|---:|---|---|:-:|---:|---:|---:|---|"]
    L.append("## Automatic queue: first 150\n")
    L += hdr + [row(k) for k in auto[:150]] + [""]
    L.append("## Claude escalation queue: first 100\n")
    L += hdr + [row(k) for k in esc[:100]] + [""]
    L.append("## Hottest functions and where they stand (profile self %)\n")
    hot = sorted(led, key=lambda k: (-led[k]["self"], k))[:40]
    L.append("| address | name | self % | incl % | state | effort | level | ready | queue |")
    L.append("|---|---|---:|---:|---|:-:|---:|:-:|---|")
    for k in hot:
        v = led[k]
        L.append(f"| `0x{k:08x}` | {v['name'][:50]} | {pct(v['self']):.2f} | {pct(v['incl']):.1f} | {v['state']} | "
                 f"{v['effort']} | {v['level'] if v['level'] is not None else '-'} | {'yes' if v.get('ready') else ''} | "
                 f"{v.get('queue', '-')} |")
    L.append("")
    with open(a.md, "w") as f:
        f.write("\n".join(L) + "\n")
    print(json.dumps(stats, indent=1))


if __name__ == "__main__":
    main()
