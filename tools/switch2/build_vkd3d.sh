#!/bin/sh
# vkd3d-shader 1.19 cross-built for Switch 2, with tools/vkd3d_patches applied: the static library the Vulkan renderer
# links (port/switch2/*/Makefile: VKD3D = local/dl/vkd3d/switch2/vkd3d-1.19). Run once, from the repository root,
# after building the fnv-ounce container image (tools/switch2/Containerfile).
#
#   tools/switch2/build_vkd3d.sh
#
# Downloads the vkd3d release tarball (checked against its sha256) and the SPIR-V headers (Khronos SPIRV-Headers,
# vulkan-sdk-1.4.309.0) into local/dl/vkd3d. Only libvkd3d-shader is built; configure's libvulkan check is answered
# up front, since only libvkd3d (not built) uses it.
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
DL=$ROOT/local/dl/vkd3d
VKD3D_URL=https://dl.winehq.org/vkd3d/source/vkd3d-1.19.tar.xz
VKD3D_SHA=034613605baab8ba84674f8d272cf22b5e86bc6bc03fc5728ef9bce07308baa6
SPIRV_TAG=vulkan-sdk-1.4.309.0
mkdir -p "$DL"
cd "$DL"
[ -f vkd3d-1.19.tar.xz ] || curl -fL -o vkd3d-1.19.tar.xz "$VKD3D_URL"
echo "$VKD3D_SHA  vkd3d-1.19.tar.xz" | sha256sum -c -
if [ ! -d spirvh/spirv ]; then
    rm -rf spirvh SPIRV-Headers-*
    curl -fL "https://github.com/KhronosGroup/SPIRV-Headers/archive/refs/tags/$SPIRV_TAG.tar.gz" | tar xz
    mkdir -p spirvh
    cp -r "SPIRV-Headers-$SPIRV_TAG/include/spirv" spirvh/
    rm -rf "SPIRV-Headers-$SPIRV_TAG"
fi
rm -rf switch2
mkdir -p switch2
tar -C switch2 -xf vkd3d-1.19.tar.xz
for p in "$ROOT"/tools/vkd3d_patches/*.patch; do
    echo "patch $(basename "$p")"
    patch -d switch2/vkd3d-1.19 -p1 -s < "$p"
done
exec podman run --rm -v "$ROOT:/src" -w /src/local/dl/vkd3d/switch2/vkd3d-1.19 -e DEVKITPRO=/opt/devkitpro fnv-ounce sh -c '
    set -e; . /opt/devkitpro/switch2vars.sh >/dev/null 2>&1; export PATH=/opt/devkitpro/devkitA64/bin:/opt/devkitpro/tools/bin:$PATH
    ac_cv_lib_soname_vulkan=libvulkan.a ./configure --host=aarch64-none-elf CC=aarch64-none-elf-gcc \
        CPPFLAGS="-I/src/local/dl/vkd3d/spirvh -I/opt/devkitpro/portlibs/switch2/include" \
        CFLAGS="-mcpu=cortex-a78c+crypto -mtp=soft -fPIC -ftls-model=local-exec -O2 -g -ffunction-sections -fdata-sections -D__SWITCH__ -D__SWITCH2__ -isystem /opt/devkitpro/libounce/include" \
        --disable-tests --disable-doxygen-doc --without-ncurses --without-xcb --disable-shared --enable-static \
        > ../configure.log
    make include/private/vkd3d_version.h libs/vkd3d-shader/hlsl.tab.h libs/vkd3d-shader/preproc.tab.h > ../make.log 2>&1
    make -j"${JOBS:-6}" libvkd3d-shader.la >> ../make.log 2>&1 || { tail -20 ../make.log; exit 1; }
    ls -l .libs/libvkd3d-shader.a'
