# fnv-native

The native ARM64 port of the Fallout: New Vegas engine for the Nintendo Switch 2 (homebrew NRO), built from the
matching decompilation (`../fnv_decomp`). It works subsystem by subsystem inside the static recompilation
(`../fnv-web-recomp`), so the game stays playable throughout. Goal: 120 fps at Ultra, 1080p.

- **[docs/PORT_PLAN.md](docs/PORT_PLAN.md)**: the plan. It covers the architecture (32-bit guest layout, the hook
  point), the threading model, verification, subsystem order and milestones.
- [FEASIBILITY.md](FEASIBILITY.md): the feasibility study this repo started as, with whole-decomp measurements and
  the LP64 sample port.

## Layout

| path | what |
|---|---|
| `include/fnvg`, `src/guest` | engine code in the exe's 32-bit guest layout (`fnvg::Mem`). First slice: the batch renderer's alpha-pass sort (`bsbatch_sort`) |
| `include/fnv/jobs.h`, `src/engine` | engine services in host memory: the job system |
| `hook/` | adapters that replace a recompiled function `f_XXXXXXXX` in fnv-web-recomp (`FNV_HOOK`), plus the hook runtime (`FNV_NATIVE_OFF`, `FNV_NATIVE_CHECK`, `FNV_JOB_WORKERS`) |
| `tests/lifted` | lifted-code oracle: hook vs the recompiled original on the full guest state (bodies extracted from the recomp's shards at build time) |
| `tests/oracle` | decomp oracle: the decomp's own bodies compiled as freestanding i686, compared with the port |
| `tests/test_jobs.cpp` | job system tests |
| `include/fnv`, `src` (rest) | the feasibility study's LP64 sample port (NiPoint3, NiMatrix3, NiTransform, NiTArray, BSSimpleArray) and its tests |
| `tools/` | hook manifest, recomp overlay and hooked build, aarch64 builds, the feasibility scanners |

## Build and test

```
make test               # x86_64: unit, vectors, jobs, bsbatch (decomp oracle), lifted (lifted-code oracle)
make test-a64           # the same, built for aarch64 Linux and run under qemu (tools/a64_linux.sh fetches the
                        # sysroot and qemu-user into build/a64-linux; nothing is installed system-wide)
make aarch64            # devkitA64 GCC in the fnv-ounce container: library, engine and hook objects for the
                        # Switch 2 (NRO=1 tools/build_aarch64.sh also links the sample-port test NRO)
python3 -I tools/hooks.py --check                  # the hook manifest
python3 -I tools/build_hooked.py --opt -O2         # the PC game with the hooks: build/recomp_hooked/posix/fnv_posix
```

`make lifted` needs fnv-web-recomp's shards (`out/recomp/recomp_NN.cpp`, made by its `tools/recomp.py` from your
own `FalloutNV.exe`); without them it is skipped. The decomp oracles need `../fnv_decomp`.

## Rights

No game files and no bytes of the executable are in this repository. Decomp bodies and lifted (recompiled) bodies are
extracted into `build/` at build time and never committed. The decomp's contributors have put their own work in the
public domain (CC0 1.0), but that grants no rights in the game's code, which this port reconstructs. **Keep this
repository private** unless that question is settled.
