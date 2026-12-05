#!/usr/bin/env python3
"""The mechanical LP64 rewriter: a decomp function body -> a candidate definition for the native port, using only
what is already decided (no human edits, no model):

  1. macros       the decomp file's own #defines and those of its quoted includes, expanded by clang's preprocessor
  2. signature    the port's declared signature for this function (the decided API: fnv-native/include/fnv), found by
                  the function's address; parameters renamed by position
  3. names        decomp-only names bound mechanically: the decided headers' binding tables ("Decomp origin -> here"
                  comment tables), the port's address comments (a definition or constant annotated with an exe
                  address or exe-named symbol binds that name), and decomp method names -> address (units.json) ->
                  the port's name at that address
  4. raw offsets  *(T*)((char*)E + K) -> a typed member of E, from clang's record layouts of the decided headers
                  (constant and linear offsets, arrays included); E = this, a member, or a parameter
  5. FP contract  arithmetic kept verbatim (operand types, order, literals): the port is built with
                  -ffp-contract=off and evaluates float expressions as the oracle does (docs/PORT_PLAN.md §2.4)

rewrite(fn, ctx) -> (candidate text or None, notes). Every applied transform is listed in the notes; anything left
unresolved is named there too, and the candidate is then expected to fail to compile (and escalate).
"""
import json
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
IDENT = re.compile(r"[A-Za-z_]\w*")
KEYWORDS = {"return", "if", "for", "while", "bool", "int", "float", "double", "void", "char", "unsigned", "const",
            "static", "inline", "constexpr", "sizeof", "operator", "template", "typename", "class", "struct"}
EXE_NAME = re.compile(r"\b(?:\w+_[0-9a-fA-F]{8}\w*|DAT_[0-9a-fA-F]{8}|g_\w*[0-9a-fA-F]{6,8}\w*|FUN_[0-9a-fA-F]{8}\w*)\b")


def strip_comments(t):
    t = re.sub(r"/\*.*?\*/", " ", t, flags=re.S)
    return re.sub(r"//[^\n]*", "", t)


def split_def(text):
    """(signature, body) of a definition: the body is its last top-level brace block (initializer lists come first)."""
    depth, last = 0, None
    for i, ch in enumerate(text):
        if ch == "{":
            if depth == 0:
                last = i
            depth += 1
        elif ch == "}":
            depth -= 1
    if last is None:
        return None, None
    return text[:last].rstrip(), text[last:].rstrip()


def params(sig):
    """Parameter names of a signature, in order (None for an unnamed one)."""
    m = re.search(r"\((.*)\)", sig, re.S)
    if not m:
        return []
    inner, out, depth, cur = m.group(1), [], 0, ""
    for ch in inner:
        if ch in "(<[":
            depth += 1
        elif ch in ")>]":
            depth -= 1
        if ch == "," and depth == 0:
            out.append(cur); cur = ""
        else:
            cur += ch
    if cur.strip():
        out.append(cur)
    names = []
    for p in out:
        p = p.split("=")[0].strip()
        if p in ("", "void"):
            continue
        ids = IDENT.findall(p)
        names.append(ids[-1] if ids and ids[-1] not in ("int", "float", "double", "char", "bool", "unsigned", "const",
                                                        "long", "short") and len(ids) > 1 else None)
    return names


def param_decls(sig):
    """(type, name) per parameter, in order (name None if unnamed)."""
    m = re.search(r"\((.*)\)", sig, re.S)
    if not m:
        return []
    inner, out, depth, cur = m.group(1), [], 0, ""
    for ch in inner:
        if ch in "(<[":
            depth += 1
        elif ch in ")>]":
            depth -= 1
        if ch == "," and depth == 0:
            out.append(cur); cur = ""
        else:
            cur += ch
    if cur.strip():
        out.append(cur)
    res = []
    for p in out:
        p = re.sub(r"/\*.*?\*/", "", p.split("=")[0]).strip()
        if p in ("", "void"):
            continue
        mm = re.match(r"^(.*?[\s*&])(\w+)$", p)
        if mm and mm.group(2) not in ("int", "float", "double", "char", "bool", "unsigned", "long", "short") \
                and re.search(r"\w", mm.group(1)):
            res.append((mm.group(1).strip(), mm.group(2)))
        else:
            res.append((p, None))
    return res


# C runtime math -> the port's math API (fnv/NiMath.h routes transcendentals through its wrappers so the test build
# can use the deterministic backend the oracle uses; abs/sqrt are exact anyway)
CRT = {"acos": "NiAcosD", "asin": "NiAsinD", "sinf": "NiSinf", "cosf": "NiCosf", "fabs": "__builtin_fabs",
       "fabsf": "__builtin_fabsf", "sqrt": "__builtin_sqrt", "sqrtf": "__builtin_sqrtf"}


def rename_free(body, old, new):
    """Rename an identifier where it is not a member or qualified name of something else."""
    return re.sub(r"(?<![\w.>:])" + re.escape(old) + r"\b", new, body)


class Context:
    def __init__(self, decomp, root):
        self.decomp, self.root = decomp, root
        self.port_files = sorted([os.path.join(root, "src", f) for f in os.listdir(os.path.join(root, "src"))
                                  if f.endswith((".cpp", ".h"))] +
                                 [os.path.join(root, "include", "fnv", f) for f in
                                  os.listdir(os.path.join(root, "include", "fnv"))])
        self._bindings()
        self._layouts()
        self._units()

    # decomp-only name -> port name, with where the binding came from
    def _bindings(self):
        b = {}
        code_ids = set()
        for p in self.port_files:
            code_ids |= set(IDENT.findall(strip_comments(open(p).read())))
        looks = lambda n: re.search(r"[A-Z_0-9]", n) is not None
        self.code_ids = code_ids
        for p in self.port_files:
            lines = open(p).read().split("\n")
            for k, l in enumerate(lines):
                # binding tables: "//   A / B (note) + C -> X, Y"
                m = re.match(r"^\s*//\s+(.+?)\s+->\s+(.+)$", l)
                if m:
                    parts = re.split(r"\s+->\s+", m.group(1) + " -> " + m.group(2))
                    lhs, rhs = " / ".join(parts[:-1]), parts[-1]   # a chain a -> b -> c: a and b bind to c
                    targets = IDENT.findall(re.sub(r"\(.*?\)", "", rhs))
                    groups = [g for g in re.split(r",\s*", re.sub(r"\(.*?\)", "", lhs)) if g.strip()]
                    if len(groups) == len(targets) and len(groups) > 1:
                        pairs = zip(groups, targets)
                    elif targets:
                        pairs = [(g, targets[0]) for g in groups]
                    else:
                        pairs = []
                    for g, t in pairs:
                        first_of_plus = g.split("+")[0]
                        for alias in first_of_plus.split("/"):
                            for name in IDENT.findall(alias):
                                if name != t and looks(name) and t in code_ids and name not in code_ids:
                                    b.setdefault(name, (t, "table " + os.path.relpath(p, self.root)))
                    continue
                # a declaration with exe-named symbols in its trailing comment binds them to the declared name
                code, _, com = l.partition("//")
                if com:
                    decl = re.search(r"\b(\w+)\s*(?:=|\[|\(|;)", code)
                    if decl and decl.group(1) in code_ids and decl.group(1) not in KEYWORDS:
                        for name in EXE_NAME.findall(com):
                            b.setdefault(name, (decl.group(1), "comment " + os.path.relpath(p, self.root)))
        self.bind = b

    def _layouts(self):
        """Record layouts of the decided headers as the 32-bit exe has them (i686): the decomp's byte offsets are
        32-bit offsets, so a raw offset names the member at that 32-bit offset; the candidate then uses the member
        by name, whatever its LP64 offset. Class templates are instantiated with int to get theirs."""
        hdrs = [p for p in self.port_files if p.endswith(".h") and "/include/fnv/" in p and "jobs" not in p]
        incs = "".join(f'#include "{os.path.relpath(p, os.path.join(self.root, "include"))}"\n' for p in hdrs)
        probes = []
        for p in hdrs:
            for m in re.finditer(r"template\s*<([^>]*(?:<[^>]*>[^>]*)*)>\s*(?:class|struct)\s+(\w+)\b(?!\s*;)",
                                 open(p).read()):
                n_req = sum(1 for prm in m.group(1).split(",") if "=" not in prm and prm.strip())
                probes.append(f"sizeof({m.group(2)}<{', '.join(['int'] * n_req)}>)")
        tu = incs + "using namespace fnv;\nint fnv_layout_probe() { return 0" + "".join(" + " + x for x in probes) + "; }\n"
        sysd = os.path.join(self.root, "build", "rewrite_sys32")
        os.makedirs(os.path.join(sysd, "gnu"), exist_ok=True)
        open(os.path.join(sysd, "gnu", "stubs-32.h"), "w").close()   # syntax-only parse: glibc's 32-bit stubs unused
        with tempfile.NamedTemporaryFile("w", suffix=".cpp", delete=False) as f:
            f.write(tu)
            path = f.name
        r = subprocess.run(["clang++", "--target=i686-linux-gnu", "-std=c++20", "-I" + os.path.join(self.root, "include"),
                            "-isystem", sysd, "-isystem", "/usr/include/c++/14",
                            "-isystem", "/usr/include/x86_64-linux-gnu/c++/14", "-isystem", "/usr/include/x86_64-linux-gnu",
                            "-isystem", "/usr/include", "-fsyntax-only", "-Xclang", "-fdump-record-layouts-complete", path],
                           capture_output=True, text=True)
        os.unlink(path)
        self.layout = {}                                     # class -> [(offset, name, type)] (32-bit)
        cur = None
        for l in r.stdout.split("\n"):
            m = re.match(r"^\s*0 \| (?:class|struct) fnv::(\w+)(?:<.*>)?\s*$", l)
            if m:
                cur = m.group(1)
                self.layout.setdefault(cur, [])
                if self.layout[cur]:
                    cur = None                               # first instantiation wins
                continue
            m = re.match(r"^\s*(\d+) \|   (\S.*?) (\w+)$", l)
            if cur and m:
                ty = re.sub(r"(?:class|struct) fnv::(\w+)(?:<.*>)?", r"\1", m.group(2))
                self.layout[cur].append((int(m.group(1)), m.group(3), ty))
            if l.strip().startswith("[sizeof="):
                sz = re.search(r"sizeof=(\d+)", l)
                if cur and sz:
                    self.layout[cur + "#size"] = [(int(sz.group(1)), "", "")]
                cur = None

    def _units(self):
        sys.path.insert(0, HERE)
        import worklist
        d = json.load(open(os.path.join(self.decomp, "build", "units.json")))
        self.addr_of = {}
        for u in d["units"]:
            for f in u["functions"]:
                n = worklist.demangle(f.get("symbol", ""))
                self.addr_of.setdefault(n, int(f["address"], 16))
        # the port's name at an address: the definition its address comment annotates
        import autoport
        self.port_name_at = {}
        for p in self.port_files:
            for a in set(re.findall(r"0x00[0-9a-fA-F]{6}", open(p).read())):
                slot = autoport.port_slot(a.lower(), "")
                if slot:
                    sig, _ = split_def(autoport.slot_text(slot))
                    if sig:
                        m = re.search(r"(~?\w+|operator\s*\S+?)\s*\([^()]*\)?[^(]*$", strip_comments(sig))
                        mm = re.findall(r"(\w+)\s*\(", strip_comments(sig))
                        mm = [x for x in mm if x not in KEYWORDS]
                        if mm:
                            self.port_name_at.setdefault(int(a, 16), mm[-1])

    def size_of(self, t):
        t = t.strip()
        base = {"float": 4, "int": 4, "unsigned int": 4, "double": 8, "char": 1, "unsigned char": 1, "short": 2,
                "unsigned short": 2, "bool": 1}
        m = re.match(r"^(.*?)((?:\[\d+\])+)$", t)
        if m:
            n = 1
            for d in re.findall(r"\[(\d+)\]", m.group(2)):
                n *= int(d)
            return self.size_of(m.group(1)) * n
        if t.endswith("*"):
            return 4                                         # 32-bit layout
        if t in base:
            return base[t]
        if t + "#size" in self.layout:
            return self.layout[t + "#size"][0][0]
        return None


# ---- raw offsets -----------------------------------------------------------------------------------------------------
def linear(expr):
    """const + sum(coeff * var) of an offset expression like `row * 12 + 4` or `0x1c`; None if not linear."""
    expr = expr.replace(" ", "")
    terms = re.findall(r"[+-]?[^+-]+", expr)
    const, var = 0, {}
    for t in terms:
        sign = -1 if t.startswith("-") else 1
        t = t.lstrip("+-")
        f = t.split("*")
        nums = [x for x in f if re.fullmatch(r"0x[0-9a-fA-F]+|\d+", x)]
        ids = [x for x in f if x not in nums]
        k = sign
        for x in nums:
            k *= int(x, 0)
        if not ids:
            const += k
        elif len(ids) == 1 and IDENT.fullmatch(ids[0]):
            var[ids[0]] = var.get(ids[0], 0) + k
        else:
            return None
    return const, var


def member_path(ctx, cls, off, var, want_size):
    """The member access of class `cls` at byte offset const+vars, of a scalar of `want_size` bytes."""
    for foff, name, ftype in ctx.layout.get(cls, []):
        fsize = ctx.size_of(ftype)
        if fsize is None or not (foff <= off < foff + fsize):
            continue
        rel = off - foff
        m = re.match(r"^(.*?)((?:\[\d+\])+)$", ftype)
        if m:
            dims = [int(x) for x in re.findall(r"\[(\d+)\]", m.group(2))]
            esz = ctx.size_of(m.group(1))
            strides = []
            s = esz
            for d in reversed(dims):
                strides.insert(0, s)
                s *= d
            idx, left = [], dict(var)
            for d, st in zip(dims, strides):
                vs = [v for v, k in left.items() if k == st]
                if vs:
                    idx.append(vs[0]); del left[vs[0]]
                    q = rel // st if rel >= st else 0
                    if q:
                        idx[-1] = f"{vs[0]} + {q}"
                    rel -= q * st
                else:
                    idx.append(str(rel // st)); rel -= (rel // st) * st
            if left or rel or (want_size is not None and esz != want_size):
                return None
            return name + "".join(f"[{i}]" for i in idx)
        if var:
            return None
        if ftype in ctx.layout:
            sub = member_path(ctx, ftype, rel, {}, want_size)
            return name + "." + sub if sub else None
        return name if rel == 0 and (want_size is None or fsize == want_size) else None
    return None


RAW = re.compile(r"\*\s*\(\s*(?:const\s+)?(\w+)\s*\*\s*\)\s*\(\s*\(\s*(?:const\s+)?(?:unsigned\s+)?char\s*\*\s*\)\s*"
                 r"(this|\w+)\s*\+\s*([^()]+?)\s*\)")


def fix_raw_offsets(ctx, body, cls, ptypes, notes):
    def sub(m):
        t, base, offx = m.group(1), m.group(2), m.group(3)
        lin = linear(offx)
        size = ctx.size_of(t)
        if lin is None or size is None:
            return m.group(0)
        const, var = lin
        if base == "this":
            owner, prefix = cls, ""
        elif base in ptypes and ptypes[base] in ctx.layout:
            owner, prefix = ptypes[base], base + "."
        else:
            # a member of this: its offset adds to the access
            fld = next(((o, n, ty) for o, n, ty in ctx.layout.get(cls, []) if n == base), None)
            if not fld:
                return m.group(0)
            owner, prefix, const = cls, "", const + fld[0]
        path = member_path(ctx, owner, const, var, size)
        if not path:
            return m.group(0)
        notes.append(f"raw offset {base}+{offx} -> {prefix}{path}")
        return prefix + path
    return RAW.sub(sub, body)


# ---- the decomp side ---------------------------------------------------------------------------------------------
def decomp_def(decomp, rel, addr):
    path = os.path.join(decomp, "src", rel)
    lines = open(path, encoding="utf-8", errors="replace").read().split("\n")
    pat = re.compile(r"//\s*@fnv\s+" + re.escape(addr) + r"\b", re.I)
    for i, l in enumerate(lines):
        if pat.search(l):
            break
    else:
        return None, path
    j = i + 1
    while j < len(lines) and (lines[j].strip().startswith(("//", "#pragma")) or not lines[j].strip()):
        j += 1
    out, depth, seen = [], 0, False
    for l in lines[j:]:
        out.append(l)
        c = re.sub(r"//.*", "", l)
        depth += c.count("{") - c.count("}")
        seen = seen or "{" in c
        if seen and depth <= 0:
            break
    return "\n".join(out), path


def macros_for(decomp, path):
    """#define lines of the file and its quoted includes (transitively), in include order."""
    seen, order = set(), []

    def visit(p):
        if p in seen or not os.path.exists(p):
            return
        seen.add(p)
        text = open(p, encoding="utf-8", errors="replace").read()
        for inc in re.findall(r'^\s*#\s*include\s*"([^"]+)"', text, re.M):
            for base in (os.path.dirname(p), os.path.join(decomp, "src"), os.path.join(decomp, "include")):
                c = os.path.normpath(os.path.join(base, inc))
                if os.path.exists(c):
                    visit(c)
                    break
        order.append(text)
    visit(path)
    defs = []
    for text in order:
        text = text.replace("\\\n", " ")
        for m in re.finditer(r"^\s*#\s*define\s+(\w+)(\([^)]*\))?\s+(.+)$", text, re.M):
            if not m.group(1).endswith(("_H", "_H_", "_INCLUDED")):
                defs.append(f"#define {m.group(1)}{m.group(2) or ''} {m.group(3)}")
    return defs


def expand(defs, text):
    src = "\n".join(defs) + "\n#line 1 \"body\"\n" + text + "\n"
    r = subprocess.run(["clang++", "-E", "-P", "-x", "c++", "-std=c++20", "-"], input=src, capture_output=True,
                       text=True)
    return r.stdout.strip() if r.returncode == 0 else None


def request(fn, ctx):
    """What a model slot gets: the same inputs the rewriter uses."""
    env = ctx["env"]
    text, path = decomp_def(env.decomp, fn["decomp_file"], fn["address"])
    import autoport
    target = autoport.slot_text(ctx["slot"]) if ctx["slot"] else None
    return {"address": fn["address"], "name": fn["name"], "decomp_definition": text,
            "macros": macros_for(env.decomp, path) if text else [],
            "target_signature": split_def(target)[0] if target else None,
            "decided_headers": {os.path.relpath(p, env.root): open(p).read() for p in env.port_files
                                if "/include/fnv/" in p},
            "bindings": {k: v[0] for k, v in sorted(env.bind.items())},
            "contract": "LP64 C++20, namespace fnv, built with -ffp-contract=off; keep the arithmetic's operand types "
                        "and order; print one complete definition with the target signature"}


def enclosing_class(env, slot):
    """(class name, its template parameter names) around an inline definition in a header."""
    rel, i, _ = slot
    before = open(os.path.join(env.root, rel)).read().split("\n")[:i]
    # only if the slot is inside that class's braces: count braces from the class line to the slot
    def inside(k):
        depth = 0
        for l in before[k:]:
            c = strip_comments(l)
            depth += c.count("{") - c.count("}")
        return depth > 0
    for k in range(len(before) - 1, -1, -1):
        m = re.match(r"^\s*(?:template\s*<(.*)>\s*)?(?:class|struct)\s+(\w+)\b(?!\s*;)", before[k])
        if m and not inside(k):
            return None, []
        if m:
            tl = m.group(1)
            if tl is None and k > 0:
                mt = re.match(r"^\s*template\s*<(.*)>\s*$", before[k - 1])
                tl = mt.group(1) if mt else None
            return m.group(2), template_names(tl)
    return None, []


def template_names(tl):
    if not tl:
        return []
    out, depth, cur = [], 0, ""
    for ch in tl:
        depth += ch in "<(" ; depth -= ch in ">)"
        if ch == "," and depth == 0:
            out.append(cur); cur = ""
        else:
            cur += ch
    out.append(cur)
    names = []
    for p in out:
        ids = IDENT.findall(p.split("=")[0])
        names.append(ids[-1] if ids else None)
    return names


def file_constants(path):
    """Namespace-scope constants of a decomp file: name -> declaration."""
    out = {}
    for m in re.finditer(r"^(?:static\s+)?(?:const|constexpr)\s+((?:unsigned\s+)?(?:float|double|int|char|short|long))\s+"
                         r"(\w+)\s*=\s*([^;]+);", open(path, encoding="utf-8", errors="replace").read(), re.M):
        out.setdefault(m.group(2), f"const {m.group(1)} {m.group(2)} = {m.group(3).strip()};")
    return out


def rewrite(fn, ctx):
    env, notes = ctx["env"], []
    if not ctx["slot"]:
        return None, ["no port slot to fill"]
    text, path = decomp_def(env.decomp, fn["decomp_file"], fn["address"])
    if text is None:
        return None, ["decomp body not found"]
    import autoport
    port_sig, _ = split_def(autoport.slot_text(ctx["slot"]))
    dsig, dbody = split_def(strip_comments(text))
    if dbody is None or port_sig is None:
        return None, ["no body"]
    psig = strip_comments(port_sig)
    # the port class (qualified definition, or the class an inline definition sits in) and its template parameters
    cls_m = re.search(r"\b(\w+)(?:<[^>]*>)?::~?\w+\s*\(|\b(\w+)(?:<[^>]*>)?::operator", psig)
    cls, port_tparams = ((cls_m.group(1) or cls_m.group(2)), []) if cls_m else (None, [])
    enc, enc_t = enclosing_class(env, ctx["slot"])
    if not cls or (enc == cls and enc_t):
        cls, port_tparams = (cls or enc), enc_t
    # 1. macros
    defs = macros_for(env.decomp, path)
    used = [d for d in defs if re.search(r"\b" + re.escape(re.match(r"#define (\w+)", d).group(1)) + r"\b", dbody)]
    if used:
        ex = expand(used, dbody)
        if ex is None:
            return None, ["macro expansion failed"]
        notes.append("macros: " + ", ".join(re.match(r"#define (\w+)", d).group(1) for d in used))
        dbody = ex
    # 2. signature: the port's. A free/__fastcall function whose first parameter is the port class becomes the
    # member (that parameter is `this`; fastcall's unused edx slot goes); the rest are renamed by position
    dd, pd = param_decls(dsig), param_decls(psig)
    if cls and len(dd) > len(pd) and dd and re.search(r"\b" + re.escape(cls) + r"\b", dd[0][0]) and dd[0][1]:
        self_, is_ref = dd[0][1], "&" in dd[0][0] and "*" not in dd[0][0]
        rest = dd[1:]
        if len(rest) == len(pd) + 1 and (rest[0][1] is None or re.fullmatch(r"(?:void\s*\*|int|unsigned int)", rest[0][0])):
            rest = rest[1:]
            notes.append("fastcall edx slot dropped")
        if is_ref:
            dbody = re.sub(r"(?<![\w.>:])" + self_ + r"\s*\.", "this->", dbody)
            dbody = re.sub(r"&\s*" + self_ + r"\b", "this", dbody)
            dbody = rename_free(dbody, self_, "(*this)")
        else:
            dbody = re.sub(r"(?<![\w.>:])" + self_ + r"\s*->", "this->", dbody)
            dbody = re.sub(r"\*\s*" + self_ + r"\b", "(*this)", dbody)
            dbody = rename_free(dbody, self_, "this")
        notes.append(f"explicit object {self_} -> this")
        dd = rest
    if len(dd) != len(pd):
        notes.append(f"parameter count differs ({len(dd)} decomp, {len(pd)} port)")
    else:
        pairs = [(o[1], n[1]) for o, n in zip(dd, pd) if o[1] and n[1] and o[1] != n[1]]
        for k, (o, n) in enumerate(pairs):              # simultaneous: through placeholders (a swap must not collide)
            dbody = rename_free(dbody, o, f"__fnv_param_{k}__")
        for k, (o, n) in enumerate(pairs):
            dbody = dbody.replace(f"__fnv_param_{k}__", n)
            notes.append(f"param {o} -> {n}")
        # an out-pointer the decided API made a reference: *p -> p, p-> -> p.
        for o, n in zip(dd, pd):
            if n[1] and o[0].strip().endswith("*") and n[0].strip().endswith("&") and \
                    re.sub(r"[*&\s]", "", o[0]) == re.sub(r"[*&\s]", "", n[0]):
                nm = re.escape(n[1])
                new = re.sub(r"(?<![\w)\]])\*\s*" + nm + r"\b", n[1], dbody)
                new = re.sub(r"\b" + nm + r"\s*->", n[1] + ".", new)
                if new != dbody:
                    notes.append(f"out-pointer {n[1]} ({o[0].strip()} -> {n[0].strip()})")
                    dbody = new
        # a scalar pointer the decided API made a class: constant subscripts are members at that offset
        for o, n in zip(dd, pd):
            sm = re.fullmatch(r"(?:const\s+)?(float|int|unsigned int)\s*\*", o[0].strip())
            cm = re.fullmatch(r"(?:const\s+)?(\w+)\s*([&*])", n[0].strip())
            if sm and cm and cm.group(1) in env.layout and n[1]:
                esz = env.size_of(sm.group(1))

                def sub(m, C=cm.group(1), acc="." if cm.group(2) == "&" else "->", esz=esz, nm=n[1]):
                    path_ = member_path(env, C, int(m.group(1), 0) * esz, {}, esz)
                    return f"{nm}{acc}{path_}" if path_ else m.group(0)
                new = re.sub(r"(?<![\w.>])" + re.escape(n[1]) + r"\s*\[\s*(0x[0-9a-fA-F]+|\d+)\s*\]", sub, dbody)
                if new != dbody:
                    notes.append(f"subscripts of {n[1]} ({o[0].strip()} -> {n[0].strip()}) -> members")
                    dbody = new
    # template parameters, by position
    mt = re.search(r"template\s*<(.*?)>\s*(?:\n|\s)*[\w:<>,\s*&]*\(", dsig, re.S)
    dt = template_names(mt.group(1)) if mt else []
    for o, n in zip(dt, port_tparams):
        if o and n and o != n:
            dbody = re.sub(r"\b" + re.escape(o) + r"\b", n, dbody)
            notes.append(f"template parameter {o} -> {n}")
    ptypes = {}
    for ty, nm in pd:
        cm = re.fullmatch(r"(?:const\s+)?(\w+)\s*[&*]", ty.strip())
        if cm and nm:
            ptypes[nm] = cm.group(1)
    # 3. names: bindings, C runtime math, exe-suffixed names by address, decomp decorations
    for name in sorted(set(IDENT.findall(dbody))):
        if name in env.bind:
            new, src = env.bind[name]
            dbody = re.sub(r"\b" + re.escape(name) + r"\b", new, dbody)
            notes.append(f"bind {name} -> {new} ({src})")
    for name, new in sorted(CRT.items()):
        if re.search(r"(?<![\w.>:])" + name + r"\s*\(", dbody) and (new.startswith("__builtin") or new in env.code_ids):
            dbody = re.sub(r"(?<![\w.>:])" + name + r"(?=\s*\()", new, dbody)
            notes.append(f"crt {name} -> {new}")
    for q in sorted(set(re.findall(r"\b(\w+)::(\w+)\s*\(", dbody)) | {(cls, x) for x in
                    re.findall(r"(?:\.|->)\s*(\w+)\s*\(", dbody)}):
        a = env.addr_of.get(f"{q[0]}::{q[1]}") if q[0] else None
        if a is not None and a in env.port_name_at and env.port_name_at[a] != q[1]:
            new = env.port_name_at[a]
            dbody = re.sub(r"(?<=[.>:])\s*" + re.escape(q[1]) + r"(?=\s*\()", new, dbody)
            notes.append(f"method {q[0]}::{q[1]} -> {new} (address 0x{a:08x})")
    for m in sorted(set(re.findall(r"\b(\w+?)_([0-9a-fA-F]{8})\b", dbody))):
        full, addr = f"{m[0]}_{m[1]}", int(m[1], 16)
        if addr in env.port_name_at:
            new = env.port_name_at[addr]
        elif m[0].lstrip("_") in env.code_ids:
            new = m[0].lstrip("_")
        else:
            continue
        dbody = re.sub(r"\b" + re.escape(full) + r"\b", new, dbody)
        notes.append(f"exe-named {full} -> {new}")
    for name in sorted(set(re.findall(r"(?<![\w.>:])_(\w+)(?=\s*\()", dbody))):
        if name in env.code_ids and "_" + name not in env.code_ids:
            dbody = re.sub(r"(?<![\w.>:])_" + re.escape(name) + r"(?=\s*\()", name, dbody)
            notes.append(f"decoration _{name} -> {name}")
    # file-scope constants the body uses (kept as local constants, same type and value)
    consts = file_constants(path)
    pulled = [c for c in sorted(consts) if re.search(r"\b" + re.escape(c) + r"\b", dbody) and c not in env.code_ids]
    if pulled:
        dbody = "{\n    " + "\n    ".join(consts[c] for c in pulled) + dbody[1:]
        notes.append("file constants: " + ", ".join(pulled))
    # 4. stand-in fields named by their offset (unk14, m_0c) and raw offsets -> members
    if cls and cls in env.layout:
        real = {n for _, n, _ in env.layout[cls]}

        def offname(m):
            if m.group(2) in real:
                return m.group(0)
            path_ = member_path(env, cls, int(m.group(3), 16), {}, None)
            if not path_:
                return m.group(0)
            notes.append(f"stand-in field {m.group(2)} -> {path_}")
            return (m.group(1) or "") + path_
        dbody = re.sub(r"(?<![\w.])(this->)?((?:unk|m_|field_)([0-9a-fA-F]{2,4}))\b(?!\s*\()", offname, dbody)
        dbody = fix_raw_offsets(env, dbody, cls, ptypes, notes)
    left = sorted(set(EXE_NAME.findall(dbody)))
    if left:
        notes.append("unresolved exe-named: " + ", ".join(left))
    if RAW.search(dbody):
        notes.append("unresolved raw offset")
    return port_sig + "\n" + dbody, notes
