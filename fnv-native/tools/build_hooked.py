#!/usr/bin/env python3
"""Build the PC (POSIX) game with fnv-native's hooks linked in (docs/PORT_PLAN.md §3): the overlay shards
(tools/hook_overlay.py), fnv-web-recomp's runtime and platform layer, and the hook adapters with the engine code they
call (tools/hooks.py). Uses fnv-web-recomp's own build script (tools/recomp_build_posix.py) unchanged, pointed at the
overlay folder, so the flags and the link are exactly the recomp's; only fnv-native's files get two include paths.

usage: build_hooked.py [--seed-from posix_s15] [--build-dir posix] [recomp_build_posix.py options, e.g. --opt -O2]
output: build/recomp_hooked/<build-dir>/fnv_posix (run it like fnv-web-recomp's own build; FNV_NATIVE_CHECK=1 compares
every hooked call with the lifted original, FNV_NATIVE_OFF=all runs the originals)

--seed-from copies a recomp build folder's shard objects first: shards that are unchanged and built with the same
flags are then not compiled again (the recomp's script keys each object on its source, headers and flags)."""
import argparse
import hashlib
import importlib.util
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tools'))
import hooks as hookmod  # noqa: E402


def main():
    ap = argparse.ArgumentParser(add_help=False)
    # the base project (fnv-web-recomp / fnvOunce): a sibling folder, or the folder this one sits in (fnvOunce/fnv-native)
    sibling = ROOT.parent / 'fnv-web-recomp'
    ap.add_argument('--recomp', default=str(sibling if sibling.is_dir() else ROOT.parent))
    ap.add_argument('--overlay', default=str(ROOT / 'build/recomp_hooked'))
    ap.add_argument('--seed-from', help='a build folder under the recomp\'s out/recomp to take shard objects from')
    ap.add_argument('--build-dir', default='posix')
    ap.add_argument('--extra', action='append', default=[], help='a measuring hook file (hook/census/...)')
    ap.add_argument('-h', '--help', action='store_true')
    a, rest = ap.parse_known_args()
    if a.help:
        print(__doc__)
        return
    recomp, overlay = Path(a.recomp).resolve(), Path(a.overlay).resolve()
    subprocess.run([sys.executable, '-I', str(ROOT / 'tools/hook_overlay.py'), '--shards', str(recomp / 'out/recomp'),
                    '--out', str(overlay)] + sum((['--extra', e] for e in a.extra), []), check=True)
    build = overlay / a.build_dir
    build.mkdir(parents=True, exist_ok=True)
    if a.seed_from:
        src = recomp / 'out/recomp' / a.seed_from
        n = 0
        for o in sorted(src.glob('recomp_[0-9][0-9].o')):
            k = Path(str(o) + '.key')
            if k.exists() and not (build / o.name).exists():
                shutil.copy2(o, build / o.name)
                shutil.copy2(k, build / k.name)
                n += 1
        print('seeded %d shard objects from %s' % (n, src))

    spec = importlib.util.spec_from_file_location('recomp_build_posix', recomp / 'tools/recomp_build_posix.py')
    rb = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(rb)
    hooks = hookmod.scan(a.extra)
    mine = [ROOT / s for s in hookmod.sources(hooks)]
    rb.OUT = overlay                                  # shards (and the build folder, with --build-dir) come from here
    rb.PORT = list(rb.PORT) + [str(p) for p in mine]  # absolute: ROOT/'port/recomp'/abs is abs
    my_headers = b''.join(p.read_bytes() for d in ('include/fnv', 'include/fnvg', 'hook')
                          for p in sorted((ROOT / d).glob('*.h')))
    inc = ['-I' + str(ROOT / 'include'), '-I' + str(ROOT / 'hook')]
    compile_one = rb.compile_one

    def compile_mine(job):
        cxx, flags, src, obj, key = job
        if str(src).startswith(str(ROOT) + os.sep):
            flags = flags + inc
            key = hashlib.sha1(key.encode() + my_headers + ' '.join(inc).encode()).hexdigest()
        return compile_one((cxx, flags, src, obj, key))
    rb.compile_one = compile_mine
    print('hooks: ' + ', '.join('%08x %s' % (h[0], h[1]) for h in hooks))
    sys.argv = ['recomp_build_posix.py', '--build-dir', a.build_dir] + rest
    rb.main()
    print('hooked build: %s' % (build / 'fnv_posix'))


if __name__ == '__main__':
    main()
