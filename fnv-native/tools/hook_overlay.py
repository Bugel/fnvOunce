#!/usr/bin/env python3
"""Make a hooked copy of the recomp's shards (docs/PORT_PLAN.md §3): for each FNV_HOOK address, the lifted definition
`void f_XXXXXXXX(FnvCpu& s_)` becomes `fo_XXXXXXXX` (the original stays linked as the fallback and the oracle), so the
native `f_XXXXXXXX` from fnv-native's hook/ takes over every direct call and the dispatch table. A hooked function that
the translator copied into calling shards as a private leaf (`static inline fl_XXXXXXXX`, tools/recomp.py LEAF_MAX)
has those call sites pointed at f_XXXXXXXX too, so nothing keeps running the lifted copy.

Shards without a hooked function are linked, not copied. Nothing in fnv-web-recomp changes: the overlay is a separate
folder that tools/build_hooked.py builds.

usage: hook_overlay.py [--shards ../fnv-web-recomp/out/recomp] [--out build/recomp_hooked]"""
import argparse
import os
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import hooks as hookmod  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
# files tools/recomp_build_posix.py reads from the shard folder besides the shards
SIDE = ['import_table.inc', 'com_tables.inc', 'd3d9_caps.inc']


def link(src, dst):
    if dst.is_symlink() or dst.exists():
        dst.unlink()
    os.symlink(src.resolve(), dst)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--shards', default=str(ROOT.parent / 'fnv-web-recomp/out/recomp'))
    ap.add_argument('--out', default=str(ROOT / 'build/recomp_hooked'))
    ap.add_argument('--extra', action='append', default=[], help='a measuring hook file (hook/census/...)')
    a = ap.parse_args()
    shards, out = Path(a.shards), Path(a.out)
    files = sorted(shards.glob('recomp_[0-9][0-9].cpp'))
    if not files:
        raise SystemExit('no shards in %s: run fnv-web-recomp tools/recomp.py first' % shards)
    hooks = hookmod.scan(a.extra)
    errs = hookmod.check(hooks)
    if errs:
        raise SystemExit('\n'.join(errs))
    addrs = ['%08x' % h[0] for h in hooks]
    out.mkdir(parents=True, exist_ok=True)
    for old in out.glob('recomp_*.cpp'):
        old.unlink()
    renamed, redirected = {}, {}
    for f in files:
        t = f.read_text(errors='replace')
        orig = t
        for x in addrs:
            d = 'void f_%s(FnvCpu& s_)\n' % x
            if d in t:
                t = t.replace(d, 'void fo_%s(FnvCpu& s_)\n' % x, 1)
                renamed[x] = f.name
            if 'fl_' + x in t:
                # the private copy stays defined but unused; its callers go to the hook
                t = t.replace('static inline void fl_%s(FnvCpu& s_)' % x, 'static inline void flo_%s(FnvCpu& s_)' % x)
                n = len(re.findall(r'\bfl_%s\b' % x, t))
                t = re.sub(r'\bfl_%s\b' % x, 'f_' + x, t)
                if 'void f_%s(FnvCpu& s);' % x not in t:
                    t = t.replace('#include "fnv_recomp.h"\n', '#include "fnv_recomp.h"\nvoid f_%s(FnvCpu& s);\n' % x, 1)
                redirected.setdefault(x, []).append('%s (%d)' % (f.name, n))
        dst = out / f.name
        if t != orig:
            dst.write_text(t)
        else:
            link(f, dst)
    for s in SIDE:
        if (shards / s).exists():
            link(shards / s, out / s)
    missing = [x for x in addrs if x not in renamed]
    for h in hooks:
        x = '%08x' % h[0]
        print('%s %-40s original -> fo_%s in %s%s' % (x, h[1], x, renamed.get(x, '?'),
              '; leaf copies redirected in ' + ', '.join(redirected[x]) if x in redirected else ''))
    if missing:
        raise SystemExit('not found in any shard: ' + ', '.join(missing))
    print('overlay: %s (%d shards, %d rewritten)' % (out, len(files), len(set(renamed.values()) | {
        r.split()[0] for v in redirected.values() for r in v})))


if __name__ == '__main__':
    main()
