#!/bin/bash
# The Ultra crowd benchmark headless with a hooked build (docs/PORT_PLAN.md §7): Ultra prefs (run/docs_ultra), the
# Goodsprings save, 12 NCR troopers spawned through the console, as fnv-web-recomp's PC measurements do. Uses a copy
# of the docs folder under build/, so nobody's saves change.
# usage: tools/run_crowd.sh <fnv_posix> <tag> [seconds]   -> build/runs/<tag>.log (env passes through: FNV_NATIVE_CHECK...)
# FNV_WINDOWED=1: in a window, with the renderer's [perf] fps lines (headless runs have none); default headless
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
TOP=$(cd "$ROOT/.." && pwd)
EXE=$1; TAG=$2; SECS=${3:-150}
D=$ROOT/build/runs/docs_$TAG
mkdir -p "$ROOT/build/runs"; rm -rf "$D"; cp -r "$TOP/run/docs_ultra" "$D"; rm -rf "$D/My Games/FalloutNV/Saves/"*
cp "$TOP/fnv-web-recomp/run/play_docs/My Games/FalloutNV/Saves/Save 1   Courier  Mojave Wasteland  00 07 31.fos" "$D/My Games/FalloutNV/Saves/"
# DISPLAY_INI="bMTRendering=1": lines added to FALLOUT.INI's [Display] section of this run's copy
if [ -n "${DISPLAY_INI:-}" ]; then
    sed -i "s/^\[Display\]\r\?$/&\n$DISPLAY_INI/" "$D/My Games/FalloutNV/FALLOUT.INI"
fi
CROWD="35000:player.placeatme 0017a2e0 4;1500:player.placeatme 0017a2dd 4;1500:player.placeatme 0017a2d8 4"
HL="FNV_HEADLESS=1"; [ "${FNV_WINDOWED:-0}" = 1 ] && HL="-u FNV_HEADLESS"
env $HL FNV_INPUT_SCRIPT="9000:12,800:12,800:12,800:12,800:12,800:12,800:12,800:12,800:12,800:12,2000:d0,1000:1c,2000:1c" \
    FNV_CONSOLE="$CROWD" FNV_NO_VSYNC=1 FNV_TIMEOUT=$SECS \
    nice -n 5 "$EXE" --exe "$TOP/game/FalloutNV.exe" --docs "$D" --log "$ROOT/build/runs/$TAG.log" > /dev/null 2>&1 || true
grep -o '^\[perf\] [0-9.]* fps' "$ROOT/build/runs/$TAG.log" | tr '\n' ' '; echo
