# Fallout: New Vegas for Switch 2

Fallout: New Vegas running natively on the Nintendo Switch 2 as homebrew.

The original PC `FalloutNV.exe` is statically recompiled to native ARM64 code: no emulator, no JIT. A platform layer
stands in for Windows, Direct3D 9 (rendered through Vulkan) and DirectSound.

**Status:** version 1.11. Playable, work in progress. Runs at full 1080p; frame rate depends on the scene (60 fps in
open areas, lower in busy ones). Saving works. See [CHANGELOG.md](CHANGELOG.md) for what changed.

You need your own PC copy of the game. This project contains no game files.

## Setup

### What you need

- A Switch 2 that can run homebrew (hbmenu through kaiHEN).
- An SD card with about 10 GB free (FAT32 or exFAT).
- Your own PC copy of Fallout: New Vegas.
- `fnv.nro` and `fnv_native.ini` from a release, or ones you built (see below).

### Install

1. On the SD card, make the folder `switch/fnv/`.
2. Copy these into it:
   - `fnv.nro`
   - `fnv_native.ini` (optional: the defaults are the same)
   - `FalloutNV.exe` from your game folder
   - `Fallout_default.ini` from your game folder
   - the whole `Data` folder from your game folder
3. You should end up with:

   ```
   sdmc:/switch/fnv/fnv.nro
   sdmc:/switch/fnv/fnv_native.ini
   sdmc:/switch/fnv/FalloutNV.exe
   sdmc:/switch/fnv/Fallout_default.ini
   sdmc:/switch/fnv/Data/
   ```

A card reader is much faster than FTP for the 9 GB of game data.

### Run

Start hbmenu through kaiHEN (hold R while starting a game), then pick **Fallout NV (native port)**. The screen stays
dark for a few seconds while it loads. Close it from the HOME menu.

### Settings

`sdmc:/switch/fnv/fnv_settings.ini` is created on first start. Edit it and restart the game:

| Option | Meaning |
| --- | --- |
| `graphics=high` | `low`, `medium`, `high` (default) or `ultra` |
| `show_fps=0` | `1` shows an fps counter in the corner |
| `threads=1` | runs AI, particles and animation on extra cores (`0` turns it off) |
| `profile=1` | writes performance info to `fnv.log` (`0` turns it off) |

`sdmc:/switch/fnv/fnv_native.ini` switches the native-port parts. Every line is optional; the defaults are the tested
ones:

| Option | Meaning |
| --- | --- |
| `FNV_NATIVE_OFF=` | hex addresses of native functions to leave to the original code (comma-separated), `hand` for all hand ports, or `all` |
| `FNV_ALPHA_SORT_NATIVE=0` | `1` turns on the native alpha-pass sort (off: it can hang long sessions) |
| `FNV_PAR_WALK=0` | `1` turns on the parallel culling walk (off until it has had more testing) |
| `FNV_JOB_WORKERS=3` | worker threads for the parallel parts |

Saves are in `sdmc:/switch/fnv/docs/My Games/FalloutNV/`. A new save shows up on the card a few seconds after saving.
To update, replace only `fnv.nro` (and `fnv_native.ini`); your saves and data stay.

If something goes wrong, `sdmc:/switch/fnv/fnv.log` has the log of the last run. If the game freezes, `sdmc:/switch/fnv/fnv_hang.log` says where each game thread was stuck.

## Building from source

Needs Linux with Python 3, git, podman, LLVM (for `llvm-objdump`) and mingw-w64 (for the Windows headers). On
Debian or Ubuntu: `sudo apt install python3 git podman llvm mingw-w64`.

You also need your own `FalloutNV.exe`, version 1.4.0.525, with its code unencrypted: the Steam file as installed is
encrypted and does not work (see fnv_decomp's README). `python3 tools/exe_check.py /path/to/FalloutNV.exe` must print
`probes matched: 16/16`.

The recompiler reads the game's function list from [fnv_decomp](https://github.com/momusdigital/fnv_decomp), cloned
next to this folder:

```bash
git clone https://github.com/Bugel/fnvOunce
git clone https://github.com/momusdigital/fnv_decomp      # must sit next to fnvOunce (or set FNV_DECOMP=/path)
cd fnvOunce
python3 tools/exe_check.py /path/to/FalloutNV.exe                       # must say: probes matched: 16/16
podman build -t fnv-ounce -f tools/switch2/Containerfile tools/switch2   # once: the Switch toolchain
sh tools/switch2/build_vkd3d.sh                                           # once: the shader translator, for Switch
python3 tools/recomp.py --exe /path/to/FalloutNV.exe                      # recompile the game code (out/recomp)
python3 tools/gen_import_table.py --exe /path/to/FalloutNV.exe            # tables the platform layer includes
python3 tools/gen_com_tables.py
python3 tools/gen_d3d9_caps.py
```

The release `fnv.nro` is the native-port build, which adds [fnv-native](fnv-native/README.md) on top: the memory
manager replacement, the crash guards and the native subsystems. After the steps above:

```bash
cd fnv-native
python3 -I tools/hooks.py --check                                              # the hook manifest
python3 -I tools/hook_overlay.py --shards ../out/recomp --out build/recomp_hooked  # the recompiled code with the hooks
sh tools/build_switch2.sh                                 # build/switch2/fnv_native.nro (copy it to the card as fnv.nro)
```

The plain build without fnv-native is `sh tools/switch2/build.sh port/switch2/fnv_fast make -j8` (in `fnvOunce`). It
gives `port/switch2/fnv_fast/fnv.nro`, but that one lacks the crash fixes in fnv-native.

`fnv-native` finds the `fnvOunce` folder by itself (or set `RECOMP=/path/to/fnvOunce`). The first build compiles
everything and takes a while; the compiler needs 1–2 GB of RAM per job (`JOBS=6` by default).
`TSO=0 sh tools/build_switch2.sh` builds without the x86 store order (see the changelog; delete `build/switch2/build`
when switching, since make does not notice the change).
`tools/build_hooked.py` builds the PC (Linux) version with the hooks, for testing.

How the recompiler works is in [docs/RECOMP.md](docs/RECOMP.md). The browser build is described in
[docs/README_browser.md](docs/README_browser.md).

## Credits

Built on [fnv_decomp](https://github.com/momusdigital/fnv_decomp), the community decompilation of the game. Full list
in [CREDITS.md](CREDITS.md).

Fallout: New Vegas belongs to its owners: Obsidian Entertainment developed it and Bethesda Softworks published it. This
project is not affiliated with or endorsed by them.

## License

[GPL-3.0](LICENSE), for this project's own code only. It grants nothing in the game or its files.
