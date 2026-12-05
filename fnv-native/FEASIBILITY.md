# Native ARM64 source port of FNV from the decomp: feasibility study

Date: 2026-11-20. Decomp: `../fnv_decomp` at `402ce2c` (70,611/70,611 functions matching). This repository holds a
sample port of one subsystem, the tools that measured the whole decomp, and this report.

## Summary

- **The decomp is a reference that matches the exe byte for byte. It is not a source tree you can port.** About a third of
  its functions are already plain portable C++. The rest depends on the 32-bit exe image in ways a
  compiler cannot fix: 15,298 raw `(char*)this + 0xNN` field accesses, 9,072 per-function stand-in types,
  43,695 globals bound to exe addresses, and 20,880 class names defined differently in more than one file
  (`TESForm` has 27 different bodies).
- **The sample port worked and behaves identically.** I ported 53 functions (NiPoint3, NiMatrix3, NiTransform,
  NiTArray, BSSimpleArray), and they give **bit-identical results** to the original decomp code compiled for 32-bit:
  12,003 test-vector lines, 0 differences. The port builds for x86_64 and for aarch64 (devkitA64, Switch 2 NRO).
  The math needed few manual changes. The containers needed their shared growth-policy helpers rewritten
  by hand, because the decomp reads their fields at fixed 32-bit offsets.
- **The 32-bit dependence shows up when you test it.** Compiled LP64, the original math code still matches (it holds
  no pointers), but all 77 BSSimpleArray policy results are wrong: the `+8`/`+0xc` offsets now read pointer bits.
- **Floating point needs care.** aarch64 GCC fuses `a*b+c` by default: 102 fused ops in `NiMatrix3.cpp`, and 4,526 of
  12,003 results change, including a singular-matrix test that flips its result. `-ffp-contract=off` restores
  bit-exactness against an SSE build. Matching the shipped x87 exe exactly is not possible natively.
- **Estimate for the full engine: about 9,000–18,000 person-hours (5–10 person-years)** to a playable native build.
  The critical path is unifying the type system, not rewriting individual functions.
- **Recommendation: don't commit to a full LP64 port now.** Stage 0 (profiling the recomp on Switch 2) is done, and
  the profile is flat: 63 functions cover half of game-code time, 290 cover 80% and 590 cover 90%. So replacing hot
  functions one by one won't pay off. First go after costs that affect all code: main-thread waits (`Sleep` 5.7%,
  `WaitForSingleObject` 2.0% while CPU-bound), the platform layer's D3D9 path (27% of the main thread) and the
  translator's generated code. After that, port one subsystem natively in the **32-bit guest layout** (through
  `FNV_G()`), where the decomp's raw offsets stay valid. The batch renderer (33% of the main thread) is the
  candidate. Keep the full port as a later option, after upstream type unification. **Licence:** the decomp's
  contributors have dedicated their own work to the public domain (CC0 1.0), but that grants no rights in the game's
  code. A port can be used privately by someone who owns the game; distributing one is still unsettled (§4).

## 1. How the decomp is written

Numbers come from `tools/pattern_scan.py` and `tools/odr_scan.py` over the whole `src/` and `include/` tree, with
comments and string literals removed (raw output: `data/pattern_counts.txt`, `data/odr_counts.txt`). The tree has
6,436 files and 4.04 M lines. 64,168 function bodies carry an `// @fnv` annotation, with 2.81 M lines of body code.
`units.json` lists 68,657 functions and 11.46 MB of code in 2,989 units.

### 1.1 Per-function pattern counts (whole decomp)

| category | group | matches | functions | % of fns | what it is |
|---|:-:|---:|---:|---:|---|
| `exe_data_symbol` | M | 112,009 | 22,328 | 34.8 | global named by exe address (`DAT_01017cf8`), bound through units.json |
| `raw_offset` | M | 15,298 | 6,000 | 9.4 | `*(T*)((char*)p + 0xNN)` field access |
| `placeholder_type` | M | 9,072 | 5,347 | 8.3 | per-site stand-in class (`FUN_006cf9d0`, `S_00a59a30_Stream`, `Dummy…`, `Vtbl_…`) |
| `vtable_padding_decl` | M | 308,622 | 4,164 | 6.5 | `virtual void v1a4();` placeholder slots that re-declare a class's vtable locally |
| `int_word_deref` | M | 4,322 | 2,072 | 3.2 | `*(int*)…`: a 32-bit word that is often a pointer |
| `vtable_slot_call` | M | 4,066 | 1,849 | 2.9 | `(*(fn**)(*(int*)this + 0x218))(this)`, `vfptr[3](…)`, `p->vfn_118()` |
| `ptr_int_cast` | M | 2,927 | 1,849 | 2.9 | pointer stored or passed as `int`/`unsigned` (e.g. the NiMatrix3 column ctor takes `int`s) |
| `manual_vtable_store` | M | 1,307 | 1,093 | 1.7 | `vfptr = &DAT_0106b8a0;` in constructors and destructors |
| `hardcoded_size` | M | 1,391 | 876 | 1.4 | `operator new(count * 0x18)`, `pBuffer + i * 0x28`, `<< 2` pointer strides |
| `absolute_address` | M | 281 | 139 | 0.2 | exe address used as a literal |
| `msvc_callconv` | A | 78,512 | 24,320 | 37.9 | `__thiscall/__fastcall/__stdcall/__cdecl` (incl. `__fastcall f(T* this, void* edx, …)` thiscall imitations) |
| `sse_intrinsics` | A | 46,603 | 1,806 | 2.8 | `_mm_*` (32,602 in Havok) |
| `msvc_other` | A | 31,851 | 5,233 | 8.2 | `__declspec`, `__forceinline`, `#pragma optimize`, `__int64`, SEH |
| `layout_assert` | A | 693 | (decls) | | `typedef char X_check[sizeof(X)==N ? 1 : -1]`: 32-bit size asserts |
| `win32_api` | R | 5,740 | 2,004 | 3.1 | Win32 calls |
| `d3d_dx` | R | 728 | 148 | 0.2 | D3D9/DSound/DInput types (plus 140 `IDirect3DDevice9` uses) |
| `inline_asm` | R | 293 | 78 | 0.1 | x87/x86 `__asm` (about 150 blocks: `fsincos`, `fistp`, Havok) |

Groups: **A** = a script can rewrite it, **M** = needs a person (or an LLM) at each site, **R** = replace the
subsystem behind it.

- **22,436 functions (35%) hit no category**, and another 9,643 (15%) hit only mechanical ones, so about half the
  functions could compile as they are once the scaffolding exists. The other 32,089 hit at least one manual category.
  Histogram of categories per function: 0: 22,436 · 1: 20,223 · 2: 11,750 · 3: 5,732 · 4+: 4,027.
- **Template instances are written out once per type.** 3,468 functions with PDB names are instantiations of
  only 732 template methods. For example, 797 BSSimpleArray functions cover 57 methods, and 117 NiTArray functions
  cover 21. A port keeps one template for each, so this code shrinks rather than grows.
- 15,179 functions (22%) still have `FUN_` placeholder names. 1.1 M lines (2.13 MB of code, 19%) sit in `staging/`
  blocks (`blk_00a80000_o2.cpp`) that are not yet assigned to source files.
- Names are hints, not facts. Identical-code folding gave some functions another function's name:
  `NiPosData::ComputePositionAtTime(float, NiPoint3)` is really `float * NiPoint3`;
  `NiPoint3::GetLengthSquared` actually normalizes; `NiPoint3::CrossProduct` is `UnitCross`.

### 1.2 The type system: the biggest blocker

Each unit declares the classes it needs in the shape it needs. Only the fields it touches are declared; the rest is padding.

- 73,335 class/struct bodies in total. **20,880 names are defined in more than one file (50,762 redefinitions).**
  729 of them also have a shared header in `include/` that units redefine anyway.
- Engine classes defined in several files: `TESForm` 27 times, `TESObjectREFR` 13, `Actor` 12,
  `PlayerCharacter` 12, `NiPoint3` 11, `TESObjectCELL` 9, `NiAVObject` 7, `BaseProcess` 7.
- 758 `pdb: class X, size 0xb8 (here 0x1)` notes mark local views smaller than the real class.

For the matching build this doesn't matter, because each unit is compiled alone and matched by bytes. A native
build is a single link, so it needs one layout per class. Every raw offset and stand-in type then has to be mapped to
a field of that canonical class. This is work no regex can do, and it gates most of the M categories.

### 1.3 Binding to the exe image (`build/units.json`)

53,289 distinct non-function addresses are bound by symbol name:

| kind | count | in a native port |
|---|---:|---|
| address-named globals (`DAT_…`, no real name yet) | 19,882 | need a name, a type and an initial value |
| named globals (`ms_*`, `g_*`, `s_*`) | 18,925 | same; by section: 14,704 in `.rdata`, 1,230 initialized `.data`, 23,110 bss (all globals) |
| string literals (`$SG…`) | 7,044 | fine: the text is in the source |
| code addresses used as data (thunks, jump tables, out-of-scope functions) | 4,353 | resolve to real functions |
| vtables / RTTI | 2,375 | generated by the compiler, once the 1,307 hand-written `vfptr = &DAT_…` stores are gone |
| compiler float constants (`__real@…`) | 537 | regenerated from the literals |
| imports | 173 | platform layer |

The constants and tables in `.rdata` and initialized `.data` need values. The source declares
`extern const double DAT_01017cf8;` but the value (`(double)1e-6f`) exists only in the exe. A build-time generator
can read them from the player's own exe, as `fnv-web-recomp/tools/data_image.py` already does. It can use the exe's
`.reloc` table (821 KB) to turn pointers inside data into symbol references. So this part can mostly be automated,
except for typing the pointer-bearing tables.

### 1.4 File formats and 32-bit structs

- **NIF** goes through `NiStream` typed reads (`Read(float*)`, counts), so it is LP64-safe once the stream class is
  real. In the decomp, `NiMatrix3::LoadBinary` reaches the reader by casting `NiStream` to a 0x250-byte fake struct
  and loading the pointer at `+0x24c`. The port replaces that with an interface (`include/fnv/NiBinaryStream.h`).
- **ESM/ESP records:** 1,118 `ReadData/GetChunkData` calls. 384 pass a literal byte count; only 60 use `sizeof`.
  Each struct read raw has to be checked for pointers and padding.
- **Save games:** 869 `SaveData/LoadData` calls with literal byte counts, and 151 that write `(char*)this + N` raw.
  Each one must become a field. PC save compatibility is possible, because the formats use form IDs, not pointers.
- **Havok 7.1:** 606 k lines (21% of the tree, 1.46 MB of code), 32.6 k SSE intrinsics, 107 of the asm uses, and
  1,744 raw offsets. FNV loads physics from NIF `bhk*` blocks (through NiStream), not from Havok packfiles. That needs
  checking before relying on it.
- **Renderer and UI:** bsshader (105 k lines) plus the NiDX9 renderer, with D3D9 interfaces and `D3DXCompileShader`.
  FNV's UI is the Tile/Menu system drawn with NiScreenElements, not Scaleform. Bink video, DirectSound, DirectInput
  and XInput are all used.

## 2. The sample port

**Why this subsystem.** NiPoint3/NiMatrix3/NiTransform is the hottest pure code in a scene-graph engine
(`NiAVObject::UpdateWorldData` composes NiTransforms for every node every frame), and it has clean boundaries.
NiTArray and BSSimpleArray are the two containers used most across the engine. BSSimpleArray also shows the hard
cases in a small space: one stand-in class per instantiation, element strides written as constants, hand-written
vtable stores, and policy helpers that use raw offsets. Together they cover both ends: math as the best case,
containers as the typical case. They need no renderer, no file system and no game data.

**What was built** (`include/fnv/`, `src/`; 1,642 lines including the deterministic-math helper):

- `NiPoint3`, `NiMatrix3`, `NiTransform`, `NiMath` (`NiFastATan2`, clamped `NiACos`/`NiASin`, the sqrt table):
  each body follows its decomp function (address in a comment), in the exe's operand order and float/double
  precision. The header's 150+ alias members (`FUN_00439e90`, `SubtractIntoVector`, `AddVector`…) collapse to the
  Gamebryo API.
- `NiTArray<T, TAlloc>`: the generic template from `nitarray.inl` and its per-type specializations.
- `BSSimpleArray<T, RESIZE_SIZE>`: one template rebuilt from about 20 per-type copies (Add, AddUninitialized,
  Insert, Remove, RemoveRange, RemoveFast, Clear, SetSize, SetReservedSize, Find, SortedInsert, SortedFind,
  CopyTo, Reverse), with virtual `_Allocate/_Deallocate/_Reallocate` in the exe's slot order.
- No layout depends on pointer size. The math types stay 12/36/52 bytes on every target. The containers grow from 16
  to 24 bytes on LP64, which is safe because nothing serializes them raw.

**How it was checked.**

1. **32-bit oracle from the decomp source.** `tests/oracle/extract.py` copies 41 original function bodies, chosen by
   `@fnv` address, out of `../fnv_decomp` at build time; nothing is committed. They compile unchanged against a
   205-line shim (`tests/oracle/shim32.h`) as a freestanding i686 binary that runs on the x86_64 kernel without
   32-bit libc. `tests/vectors.h` drives the oracle and the port with the same deterministic inputs:
   400 random cases for each math function, degenerate branches (singular matrices, 180° and identity
   angle-axis, gimbal lock, zero vectors), the BSSimpleArray growth/shrink policy, and 600 random NiTArray
   operations. **Result: 12,003 lines, 0 differences (bit-exact).**
2. **Unit tests** (`tests/test_unit.cpp`, 60 checks), with expected values worked out from the decomp: rotations,
   inverse, Euler round trip, eigen decomposition, stream round trip with snapping, viewer strings, NiTArray
   counts, BSSimpleArray growth (4 → 8 … 1024 → 2048 → 3072) and shrink. There is also a 20,000-step model test
   against `std::vector` for `int`, a 40-byte POD and `std::string` (a type the exe's memcpy relocation would break).
3. **The original code compiled LP64** (`make lp64-oracle`): math unchanged, **BSSimpleArray policy 77/77 wrong**.
4. **FMA check:** port built with `-mfma -ffp-contract=fast`: **4,526/12,003 lines differ**, up to thousands of ULP
   in eigen and matrix products, and one singular-matrix decision flips.
5. **aarch64:** `tools/build_aarch64.sh` (devkitA64 GCC 15.2, `-mcpu=cortex-a78c+crypto`, in the `fnv-ounce`
   container) builds the library, the tests and `build/a64/fnv_native_tests.nro`. The NRO writes
   `sdmc:/fnv_native/{unit,port}.txt`, and `port.txt` can be compared with `tests/compare.py`. It has not been run on
   hardware yet. No aarch64 emulator is installed on this machine.

**Deviations from the exe, all documented in the code:**

- `BSSimpleArray::Remove/RemoveRange` shrink path: the exe moves `iSize - 1` (or `iSize - count`) items instead of the
  tail length. It copies dead slots and can overrun the smaller buffer. The port moves only the live tail; live
  contents are the same.
- `ShouldShrink`: for `1024 < capacity < 2048`, which only `SetSize`/`SetReservedSize` can produce, the exe's unsigned
  subtraction wraps and it halves the buffer below the size. The port doesn't shrink there.
- `SortedInsert` uses the comparator's sign. The exe switches on exactly −1/0/1 and loops forever on other values.
- `_MoveItems` memcpy's elements (fine for the engine's POD/pointer types). The port move-constructs
  non-trivially-copyable types.
- `NiTArray::Find` returns 0 when the element is absent, as the matched code does. This is ambiguous with index 0;
  kept for fidelity.

### 2.1 Per-function effort

Full table: [docs/EFFORT_table.md](docs/EFFORT_table.md), generated by `tools/effort_table.py` from
`docs/effort_input.csv`.

| | count |
|---|---:|
| functions ported | 53 |
| decomp body lines (non-blank) | 947 |
| port body lines | 713 |
| port lines that differ from the decomp text | 408 (43%) |
| support code removed | stand-in types such as the 151-line `S_00a59a30_Stream`, `S_00a59a90_Bin`, `FUN_00a58550_cls`, `Mat3`, and one stand-in struct per BSSimpleArray instantiation |
| BSSimpleArray: decomp functions → port | 797 functions in 100 files (2,323 lines in `unmapped/bssimplearray.cpp` alone) → one 390-line template |
| automation class | A 26 · P 12 · M 15 |

- **What took time.** Mechanical work (MSVC keywords, `extern "C"` CRT re-declarations, macros) took minutes.
  The time went into: (1) finding the bodies; one class's methods were spread over 15 units (`tesnpc.cpp`
  defines `NiMatrix3::MakeZRotation`, the weapon unit defines `MakeXRotation`, `Inverse` is defined twice);
  (2) working out what misnamed or folded helpers really do; (3) rebuilding one generic BSSimpleArray from
  per-type copies that use different stand-in field names (`pBuffer/iSize`, `m_04/m_08`, `data/count/cap`) and
  constant strides; (4) the float/double precision of each expression, because exact matching depends on it.
- **What can be automated:**
  - `raw_offset` on `this` inside a member function of a known class becomes a field, once a layout database
    exists; 5 of the 8 sample functions with raw offsets were this kind (GetRow, MakeZRotation and three
    BSSimpleArray policy helpers).
  - MSVC keywords, SSE → NEON (sse2neon/SIMDe), layout asserts.
  - Exe constants and tables, through a generator from the player's exe plus `.reloc`.
  - Folding per-instantiation template copies, by grouping on the `pdb:` names.
  - Fusing the many decls of one function into one definition (by `@fnv` address).
  - Equivalence testing of pure functions with the extract-and-oracle method used here (`tests/oracle/`), which
    works for any function whose dependencies can be shimmed.
- **What stays manual:** canonical class layouts, stand-in types that alias several classes, misnamed folds,
  vtable-slot calls without a typed vtable, pointer-sized fields in raw-serialized structs, and original bugs
  (keep or fix).

The OpenBLOPS-NX LP64 tools (`lp64check.sh`/`lp64scan.sh`) are grep checks, like `tools/pattern_scan.py` here. They
find these sites; they don't rewrite them. For the M categories a clang-AST rewriter driven by a layout database is
needed.

## 3. Estimate for the full engine

The sample is the easy end: its average body is 18 lines, against about 41 across the engine, and it has few exe
dependencies. So the estimate below is built from engine-wide site counts, not by scaling up the sample.

| work item | size | automatable | person-hours |
|---|---|---|---:|
| Build scaffolding: clang LP64 build of all 2,989 units, MSVC keyword macros, SSE→NEON, CRT | 110 k keyword sites, 46.6 k intrinsics | mostly A | 300–600 |
| **Type unification**: one canonical header per engine class (about 3–4 k classes), template collapse | 20,880 multiply-defined names, 758 partial layouts, 308 k padding slots | partly (cluster same-name defs, check against `pdb:` sizes) | **3,000–6,000** |
| Raw memory access → fields/virtuals | 29,592 sites (raw_offset, int_word, ptr_int, vtable calls/stores, sizes, addresses) + 9,072 stand-in types | about 60% with a clang rewriter on top of the layout DB | 1,300–2,300 (incl. ~300 tool) |
| Exe-bound data: names, types, initial values | 43,695 globals (16 k initialized), 4,353 code-as-data | generator + `.reloc`: A; typing tables: M | 700–1,400 |
| Platform: Win32, D3D9 → existing Vulkan layer, sound, input, Bink, threads | 5,740 Win32 calls, 140 D3D9 device uses | R | 700–1,400 |
| Havok 7.1 | 606 k lines, 107 asm, pointer packing in hkArray/world | SSE: A; rest M | 500–1,000 |
| File formats: ESM raw structs, save game | 384 + 1,020 sites | M (review) | 200–400 |
| Debugging to playable and behaviour parity | 68,657 functions | differential testing against the recomp helps | 3,000–6,000 |
| **Total** | | | **≈ 9,700–19,100 h (5–10 person-years)** |

**Why the range is wide.** Type unification is the critical path, and it depends on how far the community gets upstream
(15 k `FUN_` names and 19% of code in unassigned `staging/` blocks today). An LLM-agent pipeline with this repo's
oracle loop could plausibly halve the M work. Debugging time is the least certain number.

**Expected payoff.** A 2–3× main-thread speedup is plausible: native code drops the recomp's guest-state and
memory-indirection overhead, and gets real register allocation, inlining and NEON. It has not been measured. Stage 0's profile
(§5) shows where time goes in the recomp, but not how much faster a native build of that code would be.

## 4. Biggest blockers, ranked

1. **Type unification**, described in §1.2. Every M category depends on it.
2. **Exe data and vtables bound by address**: 43.7 k globals, 1,307 hand-written vtable stores, 4,066 slot calls.
   This can be automated, but only after types exist.
3. **Floating-point parity**: the shipped exe uses x87 (80-bit intermediates, `fsincos`). Native code can match an SSE
   build bit for bit (shown here) but not the exe. Physics and AI may drift slightly from PC behaviour; `-ffp-contract=off` is
   mandatory on aarch64.
4. **Havok** size and SIMD, and the **renderer** (D3D9 + shader compilation). The recomp's Vulkan layer is the
   way to reuse it, but it is written against guest (32-bit) structures.
5. **Raw serialization**: save games (151 raw `this+N` writes, 869 literal-size calls) and ESM structs.
6. **Rights in the original code.** The decomp's contributors now dedicate their own work to the public domain under
   CC0 1.0 (upstream `LICENSE`; older checkouts still say "No licence is granted"). That covers the reconstructed
   source as they wrote it, names, comments, docs and tools, so their copyright is no longer an obstacle. CC0 grants
   no rights in FNV's own code, data or assets, or in Gamebryo, Havok, SpeedTree and FaceGen. A function-by-function
   reconstruction is likely still a derivative of that code. Private use with your own copy of the game is fine;
   distributing a port, or decomp-derived code placed in the recomp, needs a separate answer. This is not legal advice.

## 5. Recommendation and staged plan

**Don't start a full native LP64 port now.** Use the decomp where it pays off: as source for native replacements
inside the existing recomp, aimed at a whole subsystem rather than a list of functions. Those keep the original 32-bit
data layout.

The recomp already maps the guest image into a 4 GB window (`FNV_G(addr)` in `port/recomp/fnv_recomp.h`) and
calls functions by address (`f_XXXXXXXX(FnvCpu&)`, `fnv_dispatch`). A replacement written from the decomp against
guest memory keeps every struct exactly as the exe lays it out. **The decomp's raw offsets and 32-bit pointer
fields are then correct, not bugs:** a pointer becomes a `uint32_t` guest address read through `FNV_G`. That removes
blockers 1, 2 and 5 for the replaced code. Each replacement can be checked against the lifted original it replaces
(same inputs, compare outputs), which is the oracle method of this repo.

**Profiling result (stage 0, done).** About 49 s of Switch 2 gameplay was sampled per function. The report is
`fnv-web-recomp/docs/PROFILE_MAIN_THREAD.md`; it is uncommitted there at the time of writing. Game-code time is spread
thin: 63 functions cover 50%, 290 cover 80% and 590 cover 90%. The biggest single area is rendering,
`BSBatchRenderer_RenderPassImmediately` and what it calls, at 33% of the main thread, but even that is spread over
hundreds of small functions. With a profile this flat, 60 hand-ported functions would move little. The original
stage 1 (replace the top leaf functions) is therefore dropped. The plan, cheapest first:

| stage | what | exit criterion | rough size |
|---|---|---|---|
| 0 | Profile the recomp on Switch 2 per `f_XXXXXXXX` | done: flat profile, see above | done |
| 1 | Find why the main thread sleeps during gameplay (`Sleep` 5.7%, `WaitForSingleObject` 2.0% while CPU-bound): frame limiter or pacing wait in the game or the platform layer | cause found; wait removed or justified; fps measured | days |
| 2 | Make the platform layer's D3D9 path cheaper (27% of the main thread; `SetVertexShaderConstantF` alone 2.1%). This is native code already, so no decomp work is needed | measured fps gain | days–weeks |
| 3 | Improve the translator for all generated code: skip x86 flag calculations nothing reads, cheaper guest memory access, lighter calls between functions. First measure how much generated code is flag work | gain across all translated code | weeks |
| 4 | If still short, port one subsystem natively in guest layout: the batch renderer subtree. Check it bit for bit against the lifted originals, using this repo's oracle method; NiTransform/NiMatrix3 from this repo come along with a guest-ABI wrapper | bit-exact; measured fps gain | 1–3 months |
| 5 | Decide on a full LP64 port only if stages 1–4 leave a large gap, and only after upstream type unification has progressed | — | §3 |

If the full port is chosen anyway, do it in this order:

1. Build a layout database from `include/`, the `pdb:` notes and the Xbox PDB.
2. Write a clang-AST rewriter for `this`-relative raw offsets and stand-in types.
3. Generate data from the player's exe using `.reloc`.
4. Port leaf subsystems (math, containers, strings, file I/O, NiStream).
5. Port the scene graph and the renderer onto the recomp's Vulkan layer.
6. Port Havok.
7. Port gameplay (forms, cells, actors, AI).

Test each step differentially against the recomp running the original code.

## Reproduce

```
make test                 # unit tests + 32-bit oracle vs port (needs ../fnv_decomp, clang with lld, g++)
make lp64-oracle          # original decomp code compiled LP64 vs 32-bit
tools/build_aarch64.sh    # aarch64 objects + Switch 2 NRO (podman image fnv-ounce)
python3 -I tools/pattern_scan.py ../fnv_decomp --json data/pattern_counts.json --per-dir
python3 -I tools/odr_scan.py ../fnv_decomp
python3 -I tools/effort_table.py ../fnv_decomp docs/effort_input.csv > docs/EFFORT_table.md
```

The constants read from the exe (`1e-6f` and `1e-8f` epsilons, π, π/2) are numeric facts written in the code as
literals. No bytes of the exe or the game data are in this repository, and decomp bodies are extracted into `build/`
at build time only.
