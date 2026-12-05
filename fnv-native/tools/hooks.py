#!/usr/bin/env python3
"""The hook manifest: every FNV_HOOK(address, "name") in hook/*.cpp (docs/PORT_PLAN.md §3). The recomp overlay
(tools/hook_overlay.py) renames these functions' lifted originals to fo_XXXXXXXX, and the hooked build
(tools/build_hooked.py) compiles the files listed here into the game.

usage: hooks.py            print the manifest
       hooks.py --check    also fail if an address is hooked twice or a hook file lacks its f_/fo_ pair"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
HOOK = re.compile(r'^FNV_HOOK\(([0-9a-fA-F]{8}),\s*"([^"]*)"\)', re.M)

# Files every hooked build compiles besides the hook adapters: the hook runtime and the engine code they call.
COMMON = ['hook/fnv_hook.cpp', 'src/engine/jobs.cpp']
ENGINE = {'hook/hook_bsbatch_sort.cpp': ['src/guest/bsbatch_sort.cpp'],
          'hook/hook_texstage.cpp': [],                      # header-only (include/fnvg/texstage.h)
          'hook/hook_cull.cpp': [],                          # header-only (include/fnvg/cull.h)
          'hook/hook_trianglesect.cpp': ['src/guest/hand_b37_me.cpp'],   # the verified guest-layout port (deab10 + batch-37)
          'hook/hook_guest_ported.cpp': ['src/guest/hand_b11aa.cpp', 'src/guest/hand_b11ab.cpp',   # generated: verified ports
                                         'src/guest/hand_b23_me.cpp', 'src/guest/hand_b36_me.cpp',
                                         'src/guest/hand_b37_me.cpp', 'src/guest/hand_b38_me.cpp',
                                         'src/guest/hand_b4_me.cpp'],
          'hook/hook_cloneobj_diag.cpp': [],                 # CloneObject crash guard+diagnostic (self-contained)
          'hook/hook_shapecoll_guard.cpp': [],               # GetShapeCollection null-vtable crash guard (self-contained)
          'hook/hook_havokevt_guard.cpp': [],                # Havok event-dispatch dead-agent crash guard (self-contained)
          'hook/hook_hashfind_guard.cpp': [],                # hashmap-lookup corrupt-map crash guard (self-contained)
          'hook/hook_memmgr.cpp': []}                        # MemoryManager -> host heap + use-after-free detector


def scan(extra=()):
    """[(address int, name, adapter path relative to the repo)]; extra: more adapter files (measuring hooks in
    hook/census/, which normal builds leave out)"""
    out = []
    for p in sorted((ROOT / 'hook').glob('*.cpp')) + [ROOT / e for e in extra]:
        for m in HOOK.finditer(p.read_text()):
            out.append((int(m.group(1), 16), m.group(2), str(p.relative_to(ROOT))))
    return out


def sources(hooks):
    """Repo-relative sources a hooked build compiles"""
    files = list(COMMON)
    for _, _, f in hooks:
        for s in [f] + ENGINE.get(f, []):   # census hooks need no engine files
            if s not in files:
                files.append(s)
    return files


def check(hooks):
    errs = []
    seen = {}
    for a, n, f in hooks:
        if a in seen:
            errs.append('%08x hooked in %s and %s' % (a, seen[a], f))
        seen[a] = f
        t = (ROOT / f).read_text()
        if 'void f_%08x(FnvCpu& s_)' % a not in t:
            errs.append('%s: no definition of f_%08x' % (f, a))
        if 'void fo_%08x(FnvCpu& s);' % a not in t:
            errs.append('%s: no declaration of fo_%08x (the lifted original)' % (f, a))
    for f in {f for _, _, f in hooks}:
        if f not in ENGINE and not f.startswith('hook/census/'):
            errs.append('%s: not in tools/hooks.py ENGINE (the engine files it needs)' % f)
    return errs


def main():
    hooks = scan()
    for a, n, f in hooks:
        print('%08x  %-40s %s' % (a, n, f))
    print('%d hooks; a hooked build compiles %s' % (len(hooks), ' '.join(sources(hooks))))
    if '--check' in sys.argv:
        errs = check(hooks)
        for e in errs:
            print('ERROR ' + e)
        sys.exit(1 if errs else 0)


if __name__ == '__main__':
    main()
