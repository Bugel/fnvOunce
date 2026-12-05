#!/bin/sh
# Cross-build for the Switch 2 inside the fnv-ounce container (devkitA64 GCC + libnx): the sample-port library, the
# engine (job system, guest-layout slices) and the recomp hook adapters, as the console build compiles them
# (GCC, the console's -mcpu, run-time guest base). NRO=1 also links build/a64/fnv_native_tests.nro (the sample port's
# unit and vector tests for the console). Run from the repo root: tools/build_aarch64.sh   (or NRO=1 tools/...)
set -eu
RECOMP=${RECOMP:-../fnv-web-recomp}
exec podman run --rm -v "$(pwd):/src" -v "$(cd "$RECOMP" && pwd)/port:/recomp:ro" -w /src -e DEVKITPRO=/opt/devkitpro \
    -e NRO="${NRO:-0}" fnv-ounce sh -c '
set -eu
export PATH=/opt/devkitpro/devkitA64/bin:/opt/devkitpro/tools/bin:$PATH
CPU=$(sed -n "s/^SWITCH2_CPU[[:space:]]*:=[[:space:]]*//p" /opt/devkitpro/libounce/switch2_cpu.mk)
CXX=aarch64-none-elf-g++
FLAGS="-std=c++20 -O2 -g -Wall -Wextra -Wno-unused-parameter -ffp-contract=off -fno-exceptions -fno-rtti $CPU -mtp=soft -fPIE -D__SWITCH__ -Iinclude -Itests -I/opt/devkitpro/libnx/include"
O=build/a64; mkdir -p $O
echo "CPU flags: $CPU"
for f in NiPoint3 NiMatrix3 NiTransform NiMath Memory NiMathLibm NiMathPortable; do $CXX $FLAGS -c src/$f.cpp -o $O/$f.o; done
aarch64-none-elf-ar rcs $O/libfnvnative.a $O/NiPoint3.o $O/NiMatrix3.o $O/NiTransform.o $O/NiMath.o $O/Memory.o
# the engine: guest-layout code reads guest memory through several types (as the recomp does)
EFLAGS="$FLAGS -fno-strict-aliasing"
$CXX $EFLAGS -c src/engine/jobs.cpp -o $O/jobs.o
$CXX $EFLAGS -c src/guest/bsbatch_sort.cpp -o $O/bsbatch_sort.o
aarch64-none-elf-ar rcs $O/libfnvengine.a $O/jobs.o $O/bsbatch_sort.o
# the hook adapters, with the recomp headers and its Switch guest-window model (run-time base)
HFLAGS="-std=c++20 -O2 -g -w -fno-strict-aliasing -fwrapv -ffp-contract=off -fno-exceptions -fno-rtti $CPU -mtp=soft -fPIE -D__SWITCH__ -DFNV_GUEST_BASE_RUNTIME -I/recomp/recomp -Iinclude -Ihook -I/opt/devkitpro/libnx/include"
$CXX $HFLAGS -c hook/fnv_hook.cpp -o $O/fnv_hook.o
$CXX $HFLAGS -c hook/hook_bsbatch_sort.cpp -o $O/hook_bsbatch_sort.o
$CXX $HFLAGS -c hook/hook_texstage.cpp -o $O/hook_texstage.o
$CXX $HFLAGS -c hook/hook_cull.cpp -o $O/hook_cull.o
aarch64-none-elf-readelf -h $O/bsbatch_sort.o | grep -E "Class|Machine"
aarch64-none-elf-size $O/jobs.o $O/bsbatch_sort.o $O/fnv_hook.o $O/hook_bsbatch_sort.o $O/hook_texstage.o $O/hook_cull.o
if [ "$NRO" = 1 ]; then
    $CXX $FLAGS -Dmain=fnv_unit_main -c tests/test_unit.cpp -o $O/test_unit.o
    # the vector program must use the deterministic math backend
    $CXX $FLAGS -Dmain=port_vectors_main -c tests/port_vectors.cpp -o $O/port_vectors.o
    $CXX $FLAGS -c tests/switch_main.cpp -o $O/switch_main.o
    $CXX -specs=/opt/devkitpro/libnx/switch.specs $CPU -mtp=soft -fPIE $O/switch_main.o $O/test_unit.o $O/port_vectors.o \
        $O/libfnvnative.a $O/NiMathPortable.o -L/opt/devkitpro/libnx/lib -lnx -o $O/fnv_native_tests.elf
    nacptool --create fnv_native_tests fnv-native 0.1 $O/fnv_native_tests.nacp >/dev/null
    elf2nro $O/fnv_native_tests.elf $O/fnv_native_tests.nro --nacp=$O/fnv_native_tests.nacp >/dev/null
    ls -l $O/fnv_native_tests.nro
fi
'
