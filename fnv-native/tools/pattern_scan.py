#!/usr/bin/env python3
"""Count source-port blockers across the FNV decomp tree.

Usage: python3 -I tools/pattern_scan.py <fnv_decomp root> [--json out.json] [--per-dir]

Comments and string literals are stripped before matching, so the `// @fnv 0x...` address annotations and comment
prose never count as code. Every function is delimited by its `// @fnv 0x<addr>` annotation (code up to the next
annotation belongs to it); code before the first annotation in a file counts as "declarations".

Output: per category, the number of matches and the number of functions with at least one match, plus the number of
functions that hit no category at all ("clean"). Categories are grouped by how a port would deal with them:
  A = mechanical (a script can rewrite it), M = manual (needs a human/LLM per site), R = replace subsystem.
"""
import json
import os
import re
import sys
from collections import Counter, defaultdict

HEX = r"(?:0x[0-9a-fA-F]+|\d+)"
CATEGORIES = [
    # name, group, regex, description
    ("raw_offset", "M",
     r"(?:\bchar\s*\*\s*\)|\bchar\s*\*\s*>\s*\()[^;{}]{0,100}?\+\s*" + HEX
     + r"|\*\s*\(\s*(?:const\s+)?[\w:]+(?:\s*<[^;>]*>)?\s*\*+\s*\)\s*\(\s*[\w\->.]+\s*\+\s*0x[0-9a-fA-F]+\s*\)",
     "field access through a byte offset: *(T*)((char*)p + 0xNN)"),
    ("vtable_slot_call", "M",
     r"\*\s*\(\s*(?:int|unsigned\s+int|unsigned|DWORD|UINT|uintptr_t|void\s*\*|char\s*\*)\s*\*\s*\)\s*\(?\s*\w+\s*\)?\s*\+\s*0x[0-9a-fA-F]+"
     r"|\bvfptr\s*\[|\b(?:vtbl|vtable|__vftable|vptr)\s*\[|(?:->|\.)\s*(?:vfn|vf|v)_?[0-9a-fA-F]{1,4}\s*\(",
     "virtual call by slot offset/index, or through a placeholder slot name (p->vfn_118())"),
    ("vtable_padding_decl", "M",
     r"\bvirtual\s+[^;(){}]*?\b(?:vfn|vf|v|Unk|unk|pad|Pad)_?[0-9a-fA-F]{1,4}\s*\(",
     "placeholder virtual slot declared only to reach a slot index in a re-declared class"),
    ("manual_vtable_store", "M",
     r"\b(?:vfptr|__vfptr|vftable|__vftable|vtbl|vtable|vptr|pVtbl|m_vtbl|vfTable|pVTable)\s*=\s*[^=]"
     r"|\*\s*\(\s*(?:void|int|unsigned\s+int|DWORD)\s*\*+\s*\)\s*this\s*=",
     "constructor/destructor stores an exe vtable address by hand"),
    ("exe_data_symbol", "M",
     r"\b(?:DAT|PTR|UNK|PTR_DAT|DWORD|BYTE|FLOAT|g|s|fnv_d|off|byte|dword|float|flt|dbl|vtbl|vftable)_[0-9a-fA-F]{8}\w*",
     "global/vtable/table named after its exe address (data bound through units.json)"),
    ("absolute_address", "M",
     r"(?<![\w.])0x0*(?:[4-9a-fA-F][0-9a-fA-F]{5}|1[0-3][0-9a-fA-F]{5})\b",
     "literal in the exe image range 0x00400000-0x013fffff (call/data pointer by number)"),
    ("int_word_deref", "M",
     r"\*\s*\(\s*(?:int|unsigned\s+int|unsigned|DWORD|UINT|uint32_t|long|unsigned\s+long|int32_t)\s*\*+\s*\)",
     "reads/writes a 32-bit word through a cast; a pointer field when the target is a pointer (ambiguous)"),
    ("ptr_int_cast", "M",
     r"\(\s*(?:int|unsigned\s+int|unsigned|DWORD|UINT|uint32_t|long|unsigned\s+long|int32_t)\s*\)\s*(?:this\b|&|p[A-Z]\w*|ap[A-Z]\w*|\w*[Pp]tr\b)"
     r"|reinterpret_cast\s*<\s*(?:int|unsigned\s+int|unsigned|DWORD|UINT|uint32_t|long)\s*>",
     "pointer converted to a 32-bit integer"),
    ("hardcoded_size", "M",
     r"\boperator\s+new\s*\(\s*" + HEX + r"|\b\w*(?:Allocate|Alloc|Malloc|_NiMalloc|NiAlloc|NiNew)\w*\s*\(\s*(?:0x[0-9a-fA-F]+|\d{2,})\b"
     r"|\b(?:memset|memcpy|memmove|memcmp)\s*\([^;]*,\s*(?:0x[0-9a-fA-F]+|\d{2,})\s*\)"
     r"|\*\s*0x(?:c|10|14|18|1c|20|24|28|2c|30|34|38|3c|40)\b|<<\s*2\b",
     "allocation/copy size or element stride written as a 32-bit constant"),
    ("layout_assert", "A",
     r"\btypedef\s+char\s+\w+\s*\[\s*\(|\bstatic_assert\s*\(\s*(?:sizeof|offsetof)",
     "32-bit layout assertion (must be dropped or made conditional)"),
    ("placeholder_type", "M",
     r"\b(?:struct|class)\s+\w*(?:FUN_|Dummy|Fake|Stub|Vtbl|VTable|Helper_|_Class\b|_cls\b|_class\b|Shim|View_)\w*\s*[:{]",
     "a per-site stand-in type (fake class/vtable for one function) to be merged into the real class"),
    ("inline_asm", "R",
     r"\b__asm\b|\b_asm\b|\basm\s*(?:volatile\s*)?\(",
     "x86 inline assembly"),
    ("sse_intrinsics", "A",
     r"\b_mm_\w+|\b__m128\w*|\b__m64\b",
     "x86 SSE intrinsics (sse2neon/simde map them)"),
    ("msvc_callconv", "A",
     r"\b__(?:thiscall|fastcall|stdcall|cdecl|vectorcall)\b",
     "MSVC calling-convention keyword (strip by macro)"),
    ("msvc_other", "A",
     r"\b__declspec\b|\b__forceinline\b|#\s*pragma\s+(?:pack|warning|optimize|intrinsic|function|init_seg|comment|inline_depth|auto_inline)"
     r"|\b__int(?:8|16|32|64)\b|\b__w64\b|\b_alloca\b|\b__assume\b|\b__noop\b|\b__super\b|\b__uuidof\b|\b_?_?try\b|\b__except\b|\b__finally\b",
     "other MSVC-only syntax"),
    ("win32_api", "R",
     r"\b(?:Interlocked\w+|EnterCriticalSection|LeaveCriticalSection|InitializeCriticalSection\w*|DeleteCriticalSection|CreateEvent\w*|SetEvent|ResetEvent|WaitFor\w+Object\w*|Sleep|SleepEx|CreateFile\w*|ReadFile|WriteFile|CloseHandle|GetTickCount|timeGetTime|QueryPerformance\w+|Tls\w+|CreateThread|GetCurrentThread\w*|SetThread\w+|ResumeThread|SuspendThread|VirtualAlloc|VirtualFree|HeapAlloc|HeapFree|GetProcAddress|LoadLibrary\w*|MessageBox\w*|OutputDebugString\w*|GetModuleHandle\w*|FindFirstFile\w*|FindNextFile\w*|GetFileAttributes\w*|RegOpenKey\w*|RegQueryValue\w*|PeekMessage\w*|DispatchMessage\w*)\s*\(",
     "Win32 API call"),
    ("d3d_dx", "R",
     r"\b(?:IDirect3D\w*|LPDIRECT3D\w*|D3DXMATRIX|D3DX\w+|D3DPRESENT\w*|IDirectSound\w*|IDirectInput\w*|LPDIRECTSOUND\w*|LPDIRECTINPUT\w*|XAudio\w*|IXAudio\w*)\b",
     "Direct3D / DirectSound / DirectInput type"),
]
COMPILED = [(n, g, re.compile(r), d) for n, g, r, d in CATEGORIES]
FNV_RE = re.compile(r"//\s*@fnv\s+(0x[0-9a-fA-F]{8})")
EXTS = (".cpp", ".c", ".h", ".inl", ".hpp", ".cxx")


def strip_comments_and_strings(text):
    """Blank out comments and string/char literals, keeping newlines so line numbers stay put."""
    out = []
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if c == "/" and i + 1 < n and text[i + 1] == "/":
            j = text.find("\n", i)
            j = n if j < 0 else j
            out.append(" " * (j - i))
            i = j
        elif c == "/" and i + 1 < n and text[i + 1] == "*":
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append("".join(ch if ch == "\n" else " " for ch in text[i:j]))
            i = j
        elif c in "\"'":
            # skip #include <...>/"..." handled as string - fine
            j = i + 1
            while j < n and text[j] != c and text[j] != "\n":
                j += 2 if text[j] == "\\" else 1
            j = min(j + 1, n)
            out.append(c + " " * max(0, j - i - 2) + (c if j - i >= 2 else ""))
            i = j
        else:
            out.append(c)
            i += 1
    return "".join(out)


def scan(root):
    src = os.path.join(root, "src")
    inc = os.path.join(root, "include")
    totals = Counter()
    fn_hits = defaultdict(set)            # category -> set of function ids
    dir_totals = defaultdict(Counter)
    files = lines = 0
    functions = []                         # (fid, file, lines)
    fn_categories = defaultdict(set)
    for base in (src, inc):
        for dp, _, fns in os.walk(base):
            for fn in fns:
                if not fn.endswith(EXTS):
                    continue
                path = os.path.join(dp, fn)
                rel = os.path.relpath(path, root)
                top = rel.split(os.sep)[1] if rel.startswith("src" + os.sep) and rel.count(os.sep) >= 2 else rel.split(os.sep)[0]
                with open(path, encoding="utf-8", errors="replace") as f:
                    raw = f.read()
                files += 1
                raw_lines = raw.split("\n")
                lines += len(raw_lines)
                code_lines = strip_comments_and_strings(raw).split("\n")
                # function boundaries from the raw text
                cur = f"{rel}:decls"
                cur_len = 0
                for ln, (rl, cl) in enumerate(zip(raw_lines, code_lines)):
                    m = FNV_RE.search(rl)
                    if m:
                        if cur_len:
                            functions.append((cur, rel, cur_len))
                        cur = f"{rel}:{m.group(1)}:{ln}"
                        cur_len = 0
                    if cl.strip():
                        cur_len += 1
                    for name, grp, rx, _ in COMPILED:
                        k = len(rx.findall(cl))
                        if k:
                            totals[name] += k
                            dir_totals[top][name] += k
                            fn_hits[name].add(cur)
                            fn_categories[cur].add(name)
                functions.append((cur, rel, cur_len))
    real_fns = [f for f in functions if not f[0].endswith(":decls")]
    clean = [f for f in real_fns if not fn_categories.get(f[0])]
    # functions whose only hits are mechanical (group A)
    groups = {n: g for n, g, _, _ in CATEGORIES}
    mech_only = [f for f in real_fns if fn_categories.get(f[0]) and all(groups[c] == "A" for c in fn_categories[f[0]])]
    return {
        "files": files,
        "lines": lines,
        "annotated_functions": len(real_fns),
        "function_body_code_lines": sum(f[2] for f in real_fns),
        "clean_functions": len(clean),
        "mechanical_only_functions": len(mech_only),
        "categories": {
            n: {"group": g, "matches": totals[n], "functions": len({x for x in fn_hits[n] if not x.endswith(':decls')}),
                "description": d}
            for n, g, _, d in CATEGORIES
        },
        "per_dir": {k: dict(v) for k, v in sorted(dir_totals.items())},
        "fn_category_count_histogram": dict(Counter(len(fn_categories.get(f[0], ())) for f in real_fns)),
    }


def units_stats(root):
    with open(os.path.join(root, "build", "units.json")) as f:
        d = json.load(f)
    fn_addrs = set()
    for u in d["units"]:
        for fn in u["functions"]:
            fn_addrs.add(int(fn["address"], 16))
            for a in fn.get("fold_aliases", []) or []:
                pass
    data_syms, vtables, strings, imports, code_refs = set(), set(), set(), set(), set()
    eh_units = 0
    for u in d["units"]:
        if u.get("eh_tails"):
            eh_units += 1
        for sym, addr in (u.get("symbols") or {}).items():
            a = int(addr, 16)
            if sym.startswith("__imp_"):
                imports.add(sym)
            elif sym.startswith("??_7") or sym.startswith("??_R") or "vftable" in sym.lower():
                vtables.add(a)
            elif sym.startswith("$SG") or sym.startswith("??_C@"):
                strings.add(a)
            elif a in fn_addrs:
                code_refs.add(a)
            else:
                data_syms.add(a)
        for sym, addr in (u.get("literal_symbols") or {}).items() if isinstance(u.get("literal_symbols"), dict) else []:
            strings.add(int(addr, 16) if isinstance(addr, str) else addr)
    return {
        "units": len(d["units"]),
        "functions_in_units": len(fn_addrs),
        "bound_data_addresses": len(data_syms),
        "bound_vtable_or_rtti_addresses": len(vtables),
        "bound_string_literal_addresses": len(strings),
        "bound_import_symbols": len(imports),
        "bound_function_addresses": len(code_refs),
        "units_with_eh_tails": eh_units,
        "totals": d.get("totals"),
    }


def main():
    root = sys.argv[1]
    res = scan(root)
    res["units_json"] = units_stats(root)
    out = None
    if "--json" in sys.argv:
        out = sys.argv[sys.argv.index("--json") + 1]
        with open(out, "w") as f:
            json.dump(res, f, indent=1)
    print(f"files {res['files']}  lines {res['lines']}  annotated functions {res['annotated_functions']}"
          f"  (body code lines {res['function_body_code_lines']})")
    print(f"clean functions (no category hit) {res['clean_functions']}"
          f"  mechanical-only {res['mechanical_only_functions']}")
    print(f"{'category':22} grp {'matches':>9} {'functions':>9}  %fns")
    for n, c in res["categories"].items():
        pct = 100.0 * c["functions"] / max(1, res["annotated_functions"])
        print(f"{n:22} {c['group']:3} {c['matches']:9} {c['functions']:9}  {pct:5.1f}")
    print("units.json:", json.dumps(res["units_json"], indent=None))
    if "--per-dir" in sys.argv:
        names = [n for n, *_ in CATEGORIES]
        print("dir".ljust(22) + "".join(f"{n[:9]:>10}" for n in names))
        for k, v in res["per_dir"].items():
            print(k[:22].ljust(22) + "".join(f"{v.get(n, 0):10}" for n in names))


if __name__ == "__main__":
    main()
