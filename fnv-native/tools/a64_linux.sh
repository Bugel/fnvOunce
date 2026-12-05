#!/bin/sh
# An aarch64 Linux sysroot and qemu-aarch64 for `make test-a64`, without installing anything: the Debian packages are
# downloaded (apt-get download, from this machine's configured mirror) and unpacked into build/a64-linux/root.
# Tests are cross-built with the system clang (--target=aarch64-linux-gnu) and run under qemu user mode.
set -eu
cd "$(dirname "$0")/.."
D=build/a64-linux
mkdir -p "$D/debs"
cd "$D/debs"
apt-get download qemu-user libc6-dev-arm64-cross libc6-arm64-cross linux-libc-dev-arm64-cross \
    libstdc++-14-dev-arm64-cross libstdc++6-arm64-cross libgcc-14-dev-arm64-cross libgcc-s1-arm64-cross \
    libatomic1-arm64-cross
cd ..
for f in debs/*.deb; do dpkg-deb -x "$f" root; done
ls -l root/usr/bin/qemu-aarch64
