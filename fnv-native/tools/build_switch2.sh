#!/bin/sh
# The Switch 2 game with fnv-native's hooks: build/switch2/fnv_native.nro (tools/switch2/Makefile: fnv-web-recomp's
# fnv_fast build, -O2 + LTO, on the overlay shards plus the hook sources). Run tools/build_hooked.py first (it writes
# the overlay shards to build/recomp_hooked). fnv-web-recomp is mounted read-only; nothing there changes.
#
# Objects are seeded from fnv-web-recomp's port/switch2/fnv_fast/build on the first run: the shards the overlay leaves
# byte-identical and the runtime's objects, so only the rewritten shards, changed runtime sources and the hooks
# compile. Needs the fnv-ounce container image (fnv-web-recomp tools/switch2/Containerfile).
#   tools/build_switch2.sh            (JOBS=6 by default; the LTO link takes several GB of memory)
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
# the base project (fnv-web-recomp / fnvOunce): a sibling folder, or the folder this one sits in (fnvOunce/fnv-native)
if [ -z "${RECOMP:-}" ]; then
    if [ -d "$ROOT/../fnv-web-recomp" ]; then RECOMP=$ROOT/../fnv-web-recomp; else RECOMP=$ROOT/..; fi
fi
RECOMP=$(cd "$RECOMP" && pwd)
[ -f "$RECOMP/tools/recomp.py" ] || { echo "no base project at $RECOMP (set RECOMP=...)"; exit 1; }
D=$ROOT/build/switch2
FAST=$RECOMP/port/switch2/fnv_fast
mkdir -p "$D"
cp "$ROOT/tools/switch2/Makefile" "$D/Makefile"
cp "$FAST/icon.jpg" "$D/icon.jpg"
if [ ! -d "$D/build" ]; then
    mkdir -p "$D/build"
    n=0
    for o in "$FAST"/build/*.o; do
        [ -e "$o" ] || continue              # a fresh checkout has no fnv_fast build to seed from: compile everything
        b=$(basename "$o" .o)
        case $b in
        recomp_[0-9][0-9])
            cmp -s "$ROOT/build/recomp_hooked/$b.cpp" "$RECOMP/out/recomp/$b.cpp" || continue
            cp -p "$o" "$D/build/"; cp -p "$FAST/build/$b.d" "$D/build/"
            touch "$D/build/$b.o"            # newer than the overlay's copy of the (identical) shard
            ;;
        *)
            cp -p "$o" "$D/build/"; [ -f "$FAST/build/$b.d" ] && cp -p "$FAST/build/$b.d" "$D/build/"
            ;;
        esac
        n=$((n + 1))
    done
    echo "seeded $n objects from $FAST/build"
fi
exec podman run --rm -v "$RECOMP:/src:ro" -v "$ROOT:/native" -w /native/build/switch2 -e DEVKITPRO=/opt/devkitpro \
    -e TSO="${TSO:-1}" \
    fnv-ounce sh -c '. /opt/devkitpro/switch2vars.sh >/dev/null 2>&1; export PATH=/opt/devkitpro/tools/bin:$PATH;
                     exec nice -n 10 make -j'"${JOBS:-6}"
