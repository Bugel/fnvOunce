# Native ARM64 engine port: project plan

Date: 2026-11-21. Target: Nintendo Switch 2 homebrew (NRO), Fallout: New Vegas at Ultra (the launcher's VeryHigh
preset) at 1080p, **120 fps**, with no quality cuts. Base: the static recompilation in `../fnv-web-recomp` (the game
running today on Switch 2) and the matching decompilation in `../fnv_decomp`. This repo started as the feasibility
study ([FEASIBILITY.md](../FEASIBILITY.md)); this plan turns it into the port, done one subsystem at a time while the
game stays playable.

## 1. Where we start, and what 120 fps needs

- **Switch 2 today:** 30–45 fps in busy scenes, even at low settings. The main thread is the limit: the Vulkan
  renderer thread waits for it about 87% of the time.
- **Main thread at Ultra (PC, the recomp):** culling about 21%, game-side render submission 21%, D3D9 layer calls 9%,
  maths 9%, scene-graph update 6%, AI 5%, containers 5%, animation 4%, physics 3%. About 130,000 indirect calls a
  frame. The console profile (`fnv-web-recomp/docs/PROFILE_MAIN_THREAD.md`) has the same shape:
  `BSBatchRenderer::RenderPassImmediately` and what it calls take 33% of the main thread, `Main_DrawWorld` 44%.
- **The profile is flat:** 63 functions cover half of the game-code time, 590 cover 90%. Porting the top functions
  one by one cannot reach the target; whole subsystems have to move, and they have to move to more than one core.
- **Budget:** 120 fps is 8.3 ms a frame. Busy scenes take 22–33 ms of main-thread time on the console now, so the
  main thread's critical path has to shrink **3–4×**. Native code alone gave 1.7–3.3× (single-threaded) on the first slice (§6),
  in line with the 2–3× the feasibility study expected. The rest has to come from running the frame on several cores.
- **Honest outlook:** a steady 60 fps is the realistic near-term goal (milestone M3 below). A locked 120 at Ultra
  depends on things not measured yet: the GPU time per frame at Ultra 1080p, the renderer thread's cost at 120 Hz,
  how many cores homebrew gets, and Havok/AI, which are serial in the original. The milestones measure each of these
  before betting on the next.

## 2. Architecture

### 2.1 Memory model: the 32-bit guest layout, kept

**Decision: native engine code works on the exe's own 32-bit object layout in the recomp's 4 GB guest window.** It
does not convert the engine to LP64 now. A pointer stored in an engine object is a 32-bit guest address; native code
adds the window base (`fnvg::Mem`, [include/fnvg/guest.h](../include/fnvg/guest.h)).

Why:

1. **Coexistence.** Recompiled and native code share every object byte for byte, so any function can be swapped in
   alone, and swapped back (`FNV_NATIVE_OFF`) without a rebuild. LP64 objects would need a conversion at every
   boundary between ported and unported code, so a subsystem could only move all at once.
2. **The decomp's raw offsets are correct as they are.** FEASIBILITY.md §1 counts 15,298 `(char*)this + 0xNN`
   accesses, 9,072 stand-in types and 20,880 multiply-defined class names. In the guest layout these stop being
   blockers, because the exe's offsets are the ground truth. Type unification can wait, or never happen.
3. **It costs nothing on aarch64, and it saves cache.** A guest access is one instruction (`ldr w0, [xbase, w1, uxtw]`),
   and 32-bit pointers halve the size of pointer-heavy structures (scene graph, render-pass lists). This is the
   compressed-pointer scheme that JVMs and V8 use on purpose.
4. **Saves, ESM/ESP and NIF data stay compatible** with the PC game without format work.

What goes **outside** the guest window: anything only native code sees, such as job descriptors, per-thread scratch
(`fnvg::bsbatch::Scratch`), caches, render command buffers and Vulkan objects. These use host memory and host
pointers freely.

**LP64 later, per island.** Once every function that touches a structure is native (no lifted code reads it), that
structure can move to a native layout if it pays: for example render-pass lists rebuilt as arrays. That is an
optimisation per subsystem, not a prerequisite.

**Allocation.** Engine objects that lifted code may later see must come from the game's own heaps
(`MemoryManager`, the per-thread `ScrapHeap`), called as recompiled code or, later, as a native port of the
allocator. Native-only data uses host allocators.

### 2.2 Three kinds of code in one binary

| kind | where | sees | example |
|---|---|---|---|
| lifted | fnv-web-recomp shards, `f_XXXXXXXX(FnvCpu&)` | guest memory, x86 registers | everything not ported yet |
| native, guest layout | this repo, `src/guest`, `include/fnvg` | guest memory via `fnvg::Mem`; no FnvCpu | `fnvg::bsbatch::sort_pass_list` |
| native engine services | this repo, `src/engine`, `include/fnv` | host memory | the job system; later the renderer backend |

The **hook adapters** (`hook/`) are the only code that sees both sides: they read x86 arguments from `FnvCpu`, call
guest-layout code, make the calls back into lifted code that must stay where they are, and leave the registers the
original leaves.

- **Native calling lifted:** push a return address and call `f_XXXXXXXX(s)` (see `pool_release` in
  [hook/hook_bsbatch_sort.cpp](../hook/hook_bsbatch_sort.cpp)). Virtual calls on guest objects go through the
  recomp's dispatch (`FNV_DISPATCH`) with the target from the guest vtable. The first native layers can answer
  known trivial targets inline, as `native_math.cpp`'s parallel shadow culling already does.
- **Lifted calling native:** through the hook point (§3). Callers cannot tell the difference.

### 2.3 The ABI contract of a hook adapter

What the callers of an original function can observe, and so what an adapter has to reproduce exactly:

- **Memory:** every byte outside the dead stack below the entry `esp`.
- **`eax`, `ecx`, `edx`** as the original leaves them, unless the lifted code proves a register dead at every call
  site: the caller overwrites it before reading it, following the paths its return values allow. Slice 1
  reproduces `ecx`/`edx`. Slice 2 proves them dead (one caller, which overwrites `ecx` and calls a function whose
  first use of `edx` is a write) and records the proof in the adapter. That proof has to be redone if a call site is
  added; `tools/hook_overlay.py` prints the sites it rewrites.
- **`ebx`, `esi`, `edi`, `ebp`** unchanged. The recomp's `callee_saved` pass depends on this.
- **`esp`** after `ret N`; the **x87 stack depth** and any x87 result; `c0/c2/c3` where the original ends with a
  compare that its callers test.
- **Not observable:** arithmetic flags across a call (the recomp's `tools/flags_scan.py` proves it for the whole exe);
  the original's stack scratch.
- **Order of side effects** that other code can see (calls into lifted code, heap and pool operations, locks) stays
  the original's. Pure work may be reordered or run in parallel.

### 2.4 Floating point

The recomp models the exe's x87 code as double arithmetic, rounded to float wherever the exe stores a float (`fstp
dword`). Native code does the same: it computes in `double` and rounds with `fnvg::rf()` exactly where the exe
stores. It is compiled with `-ffp-contract=off`, which is mandatory on aarch64 (FEASIBILITY.md §2: fused multiply-add
changes 37% of results), and keeps the exe's operand order. The rounding points are read from the lifted code, not
from the decomp: the decomp's float expressions do not say where MSVC stored to memory. Parallel reductions write
per-element results and reduce in a fixed order, so the worker count never changes a result. SIMD (NEON) is allowed
where lanes compute exactly what the scalar code computes (no reassociation, no FMA).

## 3. The hook point: replacing a recompiled function

Implemented in this session.

1. **Declare.** An adapter in `hook/` defines `void f_XXXXXXXX(FnvCpu&)` and declares
   `FNV_HOOK(XXXXXXXX, "name")` and `void fo_XXXXXXXX(FnvCpu&)` (the original).
2. **Manifest.** `tools/hooks.py` collects the `FNV_HOOK` lines and checks them (`--check`). It also maps each adapter
   to the engine sources it needs.
3. **Overlay.** `tools/hook_overlay.py` makes `build/recomp_hooked/`, a copy of the recomp's shard folder in which the
   lifted definition of each hooked function is renamed `fo_XXXXXXXX`. A hooked function copied into calling shards as
   a private leaf (`fl_`) has those call sites pointed at the hook. Unchanged shards are symlinks.
   **Nothing in fnv-web-recomp changes**, and its shared `out/recomp` is not touched.
4. **Build.** `tools/build_hooked.py` runs fnv-web-recomp's own `tools/recomp_build_posix.py` on the overlay, adding
   the adapters, the hook runtime and their engine sources. Flags and link are the recomp's. `--seed-from` reuses a
   recomp build's shard objects. Output: `build/recomp_hooked/posix/fnv_posix`.
5. **At run time.**
   - `FNV_NATIVE_OFF=all|addr,...` runs the original instead, for A/B timing and bisecting.
   - `FNV_NATIVE_CHECK=1` runs native and lifted on the same live state and compares them (§5).
   - `FNV_JOB_WORKERS=n` sets the job system's thread count.

This is the recomp's existing `NATIVE_FUNCS` mechanism (`native_math.cpp`), moved to this repo and generalised. Two
integration steps are left for when the recomp's current uncommitted work lands:

- **(a)** `tools/recomp.py` reads the manifest into `NATIVE_FUNCS`, so the rename happens at translation time and no
  overlay is needed.
- **(b)** The Switch Makefiles (`port/switch2/*/Makefile`) list the hook and engine sources. The hook files already
  compile with devkitA64 GCC and the console's run-time guest base (`make aarch64`).

The native functions now in `native_math.cpp` should move here as slices of the culling subsystem.

## 4. Threading model

### 4.1 The job system

Skeleton in [include/fnv/jobs.h](../include/fnv/jobs.h) and [src/engine/jobs.cpp](../src/engine/jobs.cpp):

- a fixed pool of workers;
- one bounded lock-free queue (Vyukov ring);
- completion counters;
- `parallel_for`;
- **helping waits:** a thread that waits runs queued jobs, so the main thread is never idle while its own work is
  queued, and a job that waits on sub-jobs cannot deadlock.

Threads come from a platform hook (`Config::spawn`). The recomp's `fnv_host_spawn` provides them in the game, so the
Switch build gets libnx threads with the recomp's stack size and core placement.

Later stages:

- per-worker work-stealing deques instead of the single queue;
- job graphs per frame phase (a phase's jobs depend on the previous phase's counters);
- core pinning on the console;
- per-thread `ScrapHeap` use for job-local guest allocations.

Rules every engine job follows:

1. **Disjoint writes.** A job writes only its own output slice.
2. **Ordered effects stay ordered.** Lifted-code calls, heap and pool operations and lock-taking calls run after the
   batch, on the submitting thread, in the original order. `poaf_parallel` in the recomp and the first slice here
   both do this.
3. **Fixed reduction order.** Results are identical for any worker count; the tests run with 0, 1, 3 and 7 workers.
4. **Pay for the hand-off.** A job costs about 1–2 µs to hand off, so small batches stay on the calling thread. The
   first slice measured where that pays: §6.

### 4.2 Which phases can run in parallel or pipelined

The original frame (`Main_OnIdle`) is serial: update player and AI, scripts, animation and scene graph, then
`DrawWorld` (cull, accumulate, render passes). D3D9 calls go to the recomp's platform layer, which records for the
Vulkan renderer thread. Target structure:

| phase | today | parallel within the phase | pipelined across frames |
|---|---|---|---|
| AI / process lists | serial (threaded AI INI switches made it slower: main waits) | per-actor movement and animation updates where the original's `ProcessLists_ParallelUpdateAnimationScenegraph` already splits; the rest stays serial until ported | no (game state) |
| Havok step | Havok's own threads, unused | Havok 7.1 has a multithreaded world step; native port later | no |
| animation and skinning | serial | per actor (independent controller sets) | no |
| scene-graph update | serial recursion (`NiNode::UpdateDownwardPass`) | per subtree below the cell roots, as `poaf_parallel` already does for shadow culling | no |
| culling | serial | per subtree, per shadow light (done for one function in the recomp: +6.6% on PC) | yes: culling of frame N+1 can start once frame N's update has finished |
| accumulation (`BSShaderAccumulator`) | serial | per-thread accumulators merged in the original order | with culling |
| render passes (`BSBatchRenderer`) | serial, through D3D9 emulation | per pass bucket, recording Vulkan secondary command buffers directly (no D3D9 state emulation for ported passes) | yes: frame N's submission runs on its own core while frame N+1 updates |

**The pipelined frame is the big structural gain.** Once render submission reads only a snapshot of what update wrote
(transforms, bounds, pass lists), update of frame N+1 and submission of frame N overlap. Drawing is about 44% of the
console's main thread (`Main_DrawWorld`, inclusive) and the update and platform work is the rest, so overlapping them
can take the critical path to little more than the larger half. It needs the render side ported first, because only native code can be made to read a snapshot.

**Cores.** Switch 2 has 8 Cortex-A78C cores. How many a homebrew NRO can use, and at what clock in docked and
handheld mode, has to be measured on hardware (M1). The plan assumes one main thread, one renderer thread and 3–4
workers, the recomp's culling pool size today.

## 5. Verification: bit-exact, always

Every native function is checked against the original, three ways. **A port is done when all that apply show zero
differences and a planted bug is caught.**

1. **Lifted oracle, offline** (`tests/lifted`, `make lifted`). The recomp's own translation of the original functions
   is extracted from the shards at build time and never committed (it is translated game code). It is compiled with
   the recomp's headers into a harness, along with the hook adapter, and both run on the same guest memory and
   registers. Afterwards **every byte of the guest arena** (except the dead stack) and every caller-visible register
   must be identical. This tests exactly what runs in the game, including the adapter's register reproduction. It
   runs on x86_64 and on aarch64 (qemu), so the console's code generation is tested too. It needs the player's exe on
   the machine, through the recomp's shards.
2. **Decomp oracle, i686** (`tests/oracle`, `make vectors bsbatch`). The decomp's own source for the function is
   extracted at build time and compiled as a freestanding 32-bit program, then compared with the port on shared
   vectors. No exe is needed. For x87 code it is built with `-ffp-eval-method=double` (the exe's rounding model), and
   test inputs must be exact floats (integer × power of two), because the evaluation method also changes the rounding
   of any float arithmetic in the generator.
3. **Live check in the game** (`FNV_NATIVE_CHECK=1`). The adapter runs native, records the result, restores the state,
   runs the lifted original and compares. Mismatches are logged with detail. This covers real scene data that no
   generator thinks of.

**Test vectors must be able to fail.** Random data rarely puts two values within an ulp of each other, so rounding
bugs hide in orderings. The first slice's vectors build near twins (bounds 1–3 ulp apart) and special values (NaN,
±inf, ±0, denormals, shared bounds). **Mutation check:** before a port is accepted, plant small bugs, such as one
rounding moved, `<=` vs `<`, or a NaN branch, and confirm the oracles catch each one. For the first slice all five
planted bugs were caught (§6). Before the near-twin vectors, a rounding mutant passed every test.

**Parallel code is tested with 0, 1, 3 and 7 workers;** results must not change.

## 6. Subsystem order

Ranked by main-thread cost at Ultra and by how much of it can come off the critical path (parallel or pipelined).
Each subsystem is ported as **slices**: a function or a tight group, each a complete hook with all three checks, so
every step is playable and measurable.

| # | subsystem | main thread (PC Ultra) | why this position | first slices |
|---|---|---:|---|---|
| 1 | **render submission / batch renderer**, plus its D3D9 calls | 21% + 9% | Biggest share. Needed before pipelining (§4.2). A native path can skip D3D9 emulation for its passes and record Vulkan directly. | ✅ `SortAlphaPasses` 0x00b99a10; ✅ texture-stage group restore 0x00e89410. Next: `RenderPassImmediately` 0x00b994f0 → `DrawGeometryPass` 0x00b98e80 → `UpdateRenderPass` 0x00b7dab0, `ConfigureShaderConstantMap` 0x00e826d0, `ApplyPassState` 0x00e7ea00, `RenderBatches` 0x00b99e20 |
| 2 | **culling** | 21% | Parallel per subtree (proven in the recomp) and pipelineable | move `native_math.cpp`'s culling here; `BSCullingProcess::Process` 0x00c4ee90, `NiCullingProcess::DoCulling` 0x00a694e0, `NiNode::OnVisible` 0x00a5dbe0, `BSMultiBoundAABB::WithinFrustum` 0x00c387f0 |
| 3 | **animation / skinning** | 4% (+ constant setup counted in 1) | parallel per actor; grows with crowds | `BlendTransformInterpolator`, controller updates, skin-partition constant setup |
| 4 | **scene-graph update** | 6% (+ part of maths) | parallel per subtree once 3 is native | `NiNode::UpdateDownwardPass` 0x00a5dd70, `NiAVObject::UpdateWorldData`, bounds, particles (`NiPSys*`) |
| 5 | maths | 9% | mostly disappears into 1–4 (inlined, NEON); the existing natives move here | NiMatrix3/NiTransform from the sample port, guest-layout wrappers |
| 6 | containers, AI process lists | 5% + 5% | serial game logic; port the hot loops (`LockFreeMap` iteration 0x0044e550 at 2.7%, `ProcessIteration`) | |
| 7 | physics (Havok 7.1) | 3% | 606 k lines; use Havok's own multithreaded step once native | |
| 8 | scripts, forms, UI, audio | rest | only where a profile says so | |

**Why the first slice is `SortAlphaPasses`.** It is in subsystem 1 and small enough to build the whole path
end to end:

- guest layout;
- a call back into lifted code (`0x00b63e90`, the node pool, which takes a lock);
- register reproduction;
- a parallel job (the two lists);
- all three oracles;
- the overlay build.

It also shows the kind of win native code gives beyond translation. The exe recomputes two dot products on every
comparison of its merge sort. The port computes each depth once, in parallel for long lists, and merges an index
array with the same comparison sequence. So the result is identical for every input, including NaN depths, where
the comparator is not even a consistent order.

**Measured** (x86_64 host, one call sorting two lists, `check_bsbatch_sort --bench`; the machine was also running a
build, so take the numbers as approximate):

| passes per list | lifted | native, 0 workers | native, 3 workers |
|---:|---:|---:|---:|
| 16 | 2.4 µs | 1.4 µs (1.7×) | 1.6 µs (1.4×) |
| 64 | 12.6 µs | 4.8 µs (2.6×) | 4.9 µs (2.6×) |
| 256 | 64–66 µs | 21 µs (3.1×) | 17 µs (3.8×) |
| 1024 | 312 µs | 94 µs (3.3×) | 96 µs (3.2×) |

Two lessons for later slices:

- Most of the gain is single-threaded: native code instead of translated code, and less repeated work.
- Handing work to a job costs about 1–2 µs. Before the size threshold (`kParallelMin`), two 16-pass lists took 2.7 µs
  in parallel against 1.4 µs serially.

**In the game:** the hooked PC build ran a new game (`FNV_START=quick`, Goodsprings, 150 s headless, about 35,000
frames) with `FNV_NATIVE_CHECK=1`: 2,048 calls checked against the lifted original, 0 mismatches. The count is
logged at powers of two, so at least 2,048 calls were checked.

Its share of the frame is small (`CompareSortPassesByDepth` 0.4% self time on the console). It is a proof of the
path, not an fps gain.

**Found while porting it:** the comparator's "camera position" is column 0 of the camera's world rotation (its view
direction), not a translation as the decomp's helper name says. So alpha passes sort by depth along the view axis.

**Slice 2: texture-stage group restore** (0x00e89410, with 0x00e89250 and 0x00e892d0; `include/fnvg/texstage.h`,
`hook/hook_texstage.cpp`). On a pass change, `NiD3DPass::ApplyRenderStateChanges` restores up to 8 texture-stage
and 5 sampler states, each through a virtual cache setter of the render state. The port runs the loops natively.
When the vtable slot holds the exe's own setter (vtable 0x010f088c: 0x00e88930 and 0x00e910a0), it does the cache
compare inline, so only changed values become `IDirect3DDevice9` calls. Any other target is called the original way.

- **Selection:** chosen from the fresh Ultra crowd profile (PC, 2026-11-21). The subtree under
  `ApplyRenderStateChanges` is 7.4% of the main thread inclusive; these loops and their setters are about 3% self.
- **Lifted oracle:** 4,000 restore sequences, with caches carried over between steps and a quarter of them using a
  subclass setter. Every device call is recorded, and the sequence and the arena match exactly, on x86_64 and
  aarch64. 6/6 planted bugs were caught.
- **In the game:** over 1,048,576 calls checked, 0 mismatches.
- **Speed:** 1.3–1.6× per call (x86_64, warm caches). That is worth well under 1% of a frame, which is below the
  noise of one fps A/B run, so no fps change is claimed.
- **Decomp error found:** the decomp's `v30` is vtable offset 0xc0, and its body at 0x00e90dd0 belongs to another
  function.


## 7. Milestones

**Slice 3a: the scene culling walk, serial** (2026-11-21; `include/fnvg/cull.h`, `hook/hook_cull.cpp`).
`NiAVObject::Cull` 0x00a59e00 is hooked.

- **Native parts:** Cull, `BSCullingProcess::Process` (except its compound-frustum path), `DoCulling` with
  `WhichSide`/`GetWorldBound` inline, and `NiNode::OnVisible`, which recurses with no guest-stack frames. Every other
  `OnVisible` runs as guest code and comes back through the hook for its children.
- **Census first:** a measuring hook (`hook/census/cull_census.cpp`, built with `tools/build_hooked.py --extra`) over
  67 M culled objects on the Ultra crowd benchmark. One culler type; `OnVisible` targets `BSFadeNode` 53.6%,
  `NiGeometry` 17.1% (`culler->Append`), `NiNode` 15.7%, `BSMultiBoundNode` 6.9%, `BSTreeNode` 5.8%, the rest under 1%.
- **Registers:** `tools/dead_after_call.py` (new: follows every call site and its callers' returns, and checks the
  exe's data for pointer uses) shows `Cull`'s registers can reach unknown callers. So `eax`/`ecx`/`edx` and the x87
  `c0/c2/c3` are reproduced exactly on every path. The oracle caught one misread: `DoCulling` returns the saved plane
  mask in `ecx`, through the slot its entry `push ecx` reserved.
- **Lifted oracle:** 3,000 random scene trees (86 k objects) of mixed node kinds. Planes form a frustum box. Bounds
  include ones exactly at ±radius from a plane, missing bounds, zero and NaN radii, and nodes with 256+ children. Calls
  to Append, to other node kinds and to another culler type are recorded. 0 differences in memory, registers and
  calls. 5/5 planted bugs caught, after the scene generator was strengthened: 3 of the first 5 got through random
  scenes.
- **In the game:** `FNV_NATIVE_CHECK=1`, Ultra crowd, 150 s: 67,108,864 culling decisions checked, 0 mismatches. For
  each object, the lifted `Process` runs on the same state with the object's vtable swapped for a copy whose
  `OnVisible` slot records, so the original's decision logic runs without side effects. The walk takes its decisions
  from the same `cu::process_path` / `planes_visible` the check compares.
- **Speed:** no fps claim yet. The serial walk mainly removes dispatch overhead between the five small functions.
  The fade nodes, more than half the objects, still run lifted.

**Slice 3b: `BSFadeNode::OnVisible` 0x00b4e490 native** (2026-11-21; in `hook/hook_cull.cpp`). It is reached from
the native walk's `OnVisible` call sites; `FNV_FADE_NATIVE=0` turns it off.

- **What it is:** a literal transcription of the lifted code, about 300 instructions. A small x87 stack model keeps
  every compare's c0/c2/c3 and every `fnstsw` status word exact; its TOP field depends on the live depth, and a
  planted bug in it was caught.
- **Registers:** `eax`/`ecx`/`edx` are written in the original's order on every path. They escape when `Process`
  calls `OnVisible` directly (plane mask 0, an object wholly inside the frustum), so all three matter.
- **Helpers:** `RecursiveSetPropertyFadeAlpha`, `GetMaxAlpha`, `IsKindOf`, `RenderBound` and `DispatchBatchRenderer`
  stay guest calls. The float min/max leaves are inline, and the recomp already inlines the CRT sqrt.
- **Lifted oracle:** fade nodes in the random trees. The fade globals, camera, multipliers 0-10, thresholds, frame
  stamps, NaN fades and a custom max-alpha function reaching the special alpha-group path are randomized. 0
  differences, x86_64.
- **Planted bugs:** 4 of 5 caught. The fifth (one extra float rounding in the squared distance) is masked: it moves
  the fade fraction by about one ulp, and fade values only matter against the 0-0.3 thresholds. Random scenes don't
  land on a threshold exactly. A known blind spot of these vectors.
- **In the game:** Ultra crowd, 150 s, 4,194,304 fade-node calls checked, 0 mismatches. After the native call, the
  lifted function runs from the same starting state with the node's children hidden, and the fade state must match.
  The first version skipped every node, because the game always installs a custom max-alpha function. Now it skips
  only calls that took the special path; a native error on that path would still show as a state difference.

**Slice 3c: the parallel walk** (2026-11-21; `hook/hook_cull.cpp`, `FNV_PAR_WALK=0` turns it off). Workers decide,
and the main thread replays every effect in the serial order.

- **Where:** only at the main scene's cull, the `Cull` call in `BSCullingProcess::Process(camera, scene, set)`
  0x00c4f070, return address 0x00c4f176, and only when that frame has a visible set or an accumulator. Then the
  epilogue overwrites `eax`/`ecx`/`edx` on every path. The hook checks this on the caller's frame; otherwise it walks
  serially (3a/3b).
- **The three prerequisites,** settled first:
  - **x87 condition codes:** `tools/x87_status_scan.py` (new) covers all 87,604 functions and 11,876 status-word
    reads. Only 7 reads use condition codes not set since the function's entry or last call, all in the CRT:
    `_statusfp`/`_clearfp`, whose callers use only the exception byte or discard it; exception helpers that mask
    0x20; an `fprem` loop whose `c2` comes from `fprem`; and `_adj_fprem`, the Pentium FDIV workaround, which needs a
    CPU flag no modern CPU sets. So `c0/c2/c3` are dead across calls program-wide.
  - **Max-alpha callback:** census over 4.2 M calls (`hook/census/maxalpha_census.cpp`). `MaxAlphaCallback` reads
    the node's user data (+0xcc), then a virtual +0x100: `0x0047c850` "return false" in 97.6%, `0x008d0360`
    "return true" (actors, 1.6%), no user data 0.8%. Workers answer the first and last (1.0); actor fade nodes are
    deferred to a serial walk at replay.
  - **Writes:** `RecursiveSetPropertyFadeAlpha` writes only `fFadeAlpha` in descendants' shader properties, which the
    walk never reads. `Append` (`BSCullingProcess` vtable 0x0101e2ec +0x4c = 0x00c4f1d0) registers the geometry with
    the accumulator. That it writes nothing the walk reads later is checked in the game (below).
- **Record mode:** the fade transcription is a template over a policy. The serial policy uses memory and guest calls.
  The record policy keeps a private overlay of the fade fields and turns every effect into an event: guest call,
  field write, property alpha, deferred node, task. Workers write no guest memory. The top levels are walked on the
  main thread, and subtrees at the split depth (deepened until there are at least 24) become jobs.
- **Lifted oracle:** half of the 3,000 random trees take the parallel path (1,494). Memory and the full call sequence
  equal the lifted original's, on x86_64. 4/4 planted bugs caught: fade overlay off, a child getting the parent's
  mask, the replay not setting the mask for a deferred node, tasks starting with a full mask.
- **In the game:** `FNV_NATIVE_CHECK=1`, Ultra crowd, 150 s: 131,072 parallel walks, each with its recorded effects
  compared with the effects the serial walk executes from the same state, 0 mismatches. That empirically covers the
  `Append` question: a call that changed something the walk reads later would make the two differ.
- **Measured (PC, Ultra crowd, windowed, mean fps of the last five 10-s intervals per run; `tools/run_crowd.sh` with
  `FNV_WINDOWED=1`; the machine is shared with other sessions, so single runs vary by about ±5%):**

  | build | runs | mean |
  |---|---|---:|
  | all original (`FNV_NATIVE_OFF=all`) | 155.6, 156.4 | 156.0 |
  | slices 1-3b, serial walk (`FNV_PAR_WALK=0`) | 162.6, 162.5, 159.2, 157.7, 161.5 | 160.7 (+3.0%) |
  | slices 1-3c, parallel walk | 172.2, 155.7, 169.6, 170.1, 169.2 | 167.4 (+7.3%) |

  The parallel walk was faster in 4 of 5 alternating pairs (+7.7 to +12.4 fps); one pair was -6.8. That is about
  +4% on the mean, +6% on the median. This is the first fps gain of the port, measured on PC only. The Switch 2
  number is part of M1's hardware baseline.
- **What limits it:** the replay still makes every `Append` (the accumulator's `RegisterObject`) on the main thread.
  Moving those calls off the main thread is the natural next step for this subsystem, but it belongs to the
  accumulator, i.e. render submission (subsystem 1).

**Fresh profile after 3c** (PC, Ultra crowd, -O2 profiling build of the hooked game, 85 s, 164 fps mean).

- The culling hook itself is the top entry at 5.0% self (12.9% inclusive).
- Render submission and its helpers come next, about 25%: `UpdateRenderPass` 1.5%, `ApplyPassState` 1.5%,
  `ConfigureShaderConstantMap` 1.2%, `SetVertexShaderConstantF` 2.9%.
- Then `NiNode::UpdateDownwardPass` (14% inclusive), the multibound box tests (about 3.2% self), AI process lists
  (`ProcessIteration` 1.7%, `LockFreeMap` iteration 1.9%).

**Slice 3d: `BSMultiBoundNode::OnVisible` 0x00c46f60 in the record walk** (2026-11-21; `cu::aabb_within`,
`Walker::multibound`; `FNV_MB_NATIVE=0` turns it off).

- **What it does:** enabled flag, the multibound's shape and its per-frame cached answer (shape+8; written when
  first tested, so a shape shared by several nodes is tested once), cull mode 4 forcing the test, and the children
  culled with the node's cull mode (+0xb0) unless the mode was 3.
- **Cull mode is now walk state,** like the plane mask: carried by the record walk and set before every replayed
  call (effects are 7 words). AABB shapes (`BSMultiBoundAABB::WithinFrustum` 0x00c387f0: 8 corners, a flat box
  testing its odd ones, each corner against every active plane) are tested natively. Any other shape leaves the node
  to the original.
- **The serial walk still calls the original** for multibound nodes: there, registers matter.
- **Lifted oracle:** multibound nodes, shared shapes, cached states 0-3, flat boxes, axis-aligned planes with boxes
  touching them, cull mode 4. 0 differences, 1,501 parallel walks.
- **Planted bugs:** 5 caught (corner sign, cache values, the mode-3 rule, `<` vs `<=` at the face, ignored plane
  mask). Three are equivalent with the game's data, each for a stated reason:
  - flat-box parity: a flat box's even and odd corners are the same points;
  - intermediate corner roundings: with the unit axes, every other addition adds an exact 0;
  - reading the flat flag from the y extent: it only differs for a zero y extent.
- **Check mode:** each native box result is compared with the lifted `WithinFrustum` on the same planes and mask.

**Correction to 3c's coverage, found here.** In the game, the record walk met no multibound nodes at all. The main
scene's root is a `ShadowSceneNode`, whose `OnVisible` 0x00b5f9b0 the record walk does not know. So the whole main
scene is recorded as one guest call and walked serially inside it; its children's `Cull` calls (0x00b5fbce,
0x00b5fce0) come back to the hook as ordinary serial walks. The measured +4% from the parallel walk therefore comes
from the smaller culling passes that use the same root call site, not from the main scene.

**Slice 3e: `ShadowSceneNode::OnVisible` 0x00b5f9b0 without a portal graph** (2026-11-21; `ssn_on_visible`, the
record walk's events 11/12, `FNV_SSN_NATIVE=0` turns it off).

- **The function:** `PreOnVisible` 0x00b5e870, a reference on the accumulator (`InterlockedIncrement` through the
  import table, taken again when the count is then 1), `NiNode::OnVisible` on its children, the reference released
  (`DeleteThis` at 0).
- **The serial walk:** does it natively with exact registers. The `/GS` cookie ends in `ecx` (`[0x011c16bc]` XOR the
  frame's `esp`), and the SEH registration is written and restored.
- **A gap found and closed:** the cookie exposed that the serial walk's guest calls ran at different stack addresses
  than the original's. Native recursion pushed no guest frames, so any callee that leaks a stack address into a
  register differed. The serial walk now moves `esp` exactly as the original frames do (`Process` 0x10, `DoCulling`
  8+8, `OnVisible` calls 8, `NiNode::OnVisible` 16, `BSFadeNode::OnVisible` 0x18/0x20). The harness's `Append` stub
  now leaves a stack address in `edx`, so every frame size is checked.
- **The record walk:** records `PreOnVisible`, acquire, the children, release. At the two root call sites it can run
  `PreOnVisible` and the reference for real first.
- **Second root call site:** `NiCullingProcess::Process` 0x00a69570 (return address 0x00a695ef, the main scene's)
  with a non-null accumulator reference in `edi`. `eax`/`edx` are then overwritten after the call, `ecx` always.
- **Lifted oracle:** `ShadowSceneNode` roots and nodes below the root: 0 differences.
- **Planted bugs:** 5/5 caught: cookie offset, `PreOnVisible` not recorded, the second increment, the SEH
  registration not restored, the children's frame off by 4. Plus 4/5 on the root path; the fifth (`DeleteThis` never
  called) is equivalent, because the double increment keeps the count above 0.

**Finding that changes the plan (2026-11-21, `FNV_CULL_DIAG=1`).** Outdoors in Goodsprings the main scene's
`ShadowSceneNode` has a portal graph: every one of the 26,055 met in a 70-s run took the portal branch. So the
path above is never taken in this scene, and the main exterior scene is still culled serially inside one guest call.

The portal branch is ordered, interior-style logic:

- "always render" objects whose flags are saved, set and put back;
- room groups culled through their own `Cull`;
- lights with `AddShared` (deduplication through the culler's shared map, which `PreOnVisible` clears);
- the remaining children from index 4;
- scrap-heap allocations.

Putting the main scene into the parallel walk means porting that branch: the group and light parts stay ordered
guest calls, and only the children become parallel. That is a larger slice than this plan assumed for culling, and
until it is done culling's main-thread time (about 13% inclusive) stays mostly serial. (Done in slice 3f below.)

Also seen (`FNV_CULL_DIAG=1`): the other targets the record walk leaves to the original are geometry's `Append`
(0x00a7fd90, by design), 0x00a7e610 and 0x00a89af0, each under 6% of those calls.

**Slice 3f: `ShadowSceneNode::OnVisible` 0x00b5f9b0 with a portal graph** (2026-11-22; `ssn_portal`, `portal_walk`,
events 13/14; `FNV_SSN_NATIVE=0` turns it off with 3e). This puts the main scene's culling into the parallel walk.

- **Census first** (`hook/census/ssn_census.cpp`, Ultra crowd): 16,384 calls, all with a portal graph and all in
  branch B: one group, 7 children, about 51 always-render culls per call.
- **The function, natively, with every guest call at the original's arguments, return address and `esp`:**
  - prefix: scrap heap, the saved-bit byte array (allocate, `memset`), the always-render objects and the extra one marked;
  - branch A (rooms: `OnVisible`, lights through `AddShared` and 0x00b5ba80, children from index 4);
  - branch B (`NiNode::OnVisible` on all children, then each group's lights inside the scratch object's lifetime,
    `culler+0xc0` cleared per group);
  - suffix: each always-render object whose saved bit is 0 unmarked and culled, the extra unmarked, the array freed;
  - the accumulator reference and `/GS`/SEH frame as in 3e.
- **What runs in parallel:** the three big walks (branch B's children, branch A's children from 4, the suffix's
  culls). Each is followed only by instructions that overwrite `eax`/`ecx`/`edx`, so each is recorded by the workers
  and replayed in order (`portal_walk`), even inside the serial walk. The record walk meets a portal node as one event
  (14) and runs it natively at replay; a portal node at the root is not recorded (its own walks are the parallel ones).
- **The suffix in record mode:** each object's restore is an and-mask event (13) in its order. The walk sees the
  objects restored so far through an overlay (`Walker::un`). An object restored earlier met again under a later one
  is culled twice by the original, the second time after its first visit's writes. The walk detects that and does
  that suffix serially (counted in the log line below).
- **Exact `esp` for every replayed guest call** (found here). Replayed calls used to run at the replay's `esp`, not
  the original's. The portal node's scratch object (a stack address handed to a guest constructor) showed it.
  - Effects are now 8 words; the eighth is the serial walk's `esp` as an offset from the walk's start.
  - The record walk follows the original frames: `Cull`→`Process` 0x18, `DoCulling` 0x28, `OnVisible` call 8,
    `NiNode::OnVisible` 16, multibound 0x5c, fade frames, `ShadowSceneNode` 0xd4.
  - Check mode compares the offsets, and 3e's root path now runs inside the real frame too (it was `0x10c` shallow).
- **Not reproduced, stated:** after a portal node the x87 condition codes are the replay's. No code reads them across
  a call or return (`tools/x87_status_scan.py`), so the harness does not compare them in cases where a portal node ran.
- **Lifted oracle:** portal graphs on random `ShadowSceneNode`s (always-render lists with children, outside objects,
  nested ones, repeats, already app-culled; the extra; room and group lists with lights, null groups, empty counts,
  duplicates `AddShared` refuses, lights that set `culler+0xc0`). Stubs record the scrap heap, `memset`, `Free`
  (whose result depends on `edx`), `AddShared`, 0x00b5ba80 and the scratch object's address. 3,000 walks, 486
  portal nodes, 177 rooms in branch A: 0 differences, both modes.
- **Planted bugs:** 7/7 caught: overlay off, `culler+0xc0` not cleared, kind-14 `esp` off by 4, saved bit ignored,
  branch A for cull mode 3, `edx` not `pg` before `Free`, revisit not detected.
- **Console logging** (for M1 and later work), every 10 s in fnv.log, main thread: `[fnv-native] culling, last 10 s:`
  - top-level `Cull` calls and their main-thread ms per second;
  - portal calls (branch A count) and ms per call, split into record / replay / serial;
  - serial walks and revisits;
  - tasks and events per recorded walk;
  - workers.
  The hook switches (`FNV_*`) come from `sdmc:/switch/fnv/fnv_native.ini` there (`fnvhook::env`).
- **Switch build:** `tools/build_switch2.sh` → `build/switch2/fnv_native.nro`: fnv_fast's build (-O2, LTO) on the
  overlay shards plus the hooks, fnv-web-recomp mounted read-only.





**Rendering off the main thread: first findings (2026-11-22).** Switch run of slice 3f: culling costs about the same
as before on the console (about 1.5-2 ms per frame), because the replayed render registration (`Append`) stays on the
main thread. The console profile is flat: `RenderPassImmediately` is 33% inclusive, `DrawWorld` 44%.

- **The engine's own threaded path:** `MTRenderingSystem` (`[Display] bMTRendering`, flag `0x011f94b4`, default 0).
  `AddAccumTask` 0x00ba3390 queues each render stage's culling and accumulation to "Rendering Task Thread 2"
  (`0x00ba3190`); the main thread waits per stage (`WaitOnThreadStage`) just before drawing it. Untested before here.
- **It deadlocks** (PC, original code too, `FNV_NATIVE_OFF=all`). Diagnosed with `hook/census/lock_census.cpp`:
  - the task thread loops forever in `BSTPersistentList::CleanUnusedNodes` 0x00b63e90 on a pass list that has become a
    cycle (a node pointing at itself), holding the global pointer-list pool lock `0x011c5f80` (recursive spinlock
    0x0040fbf0, owner = thread id);
  - the main thread waits on that lock in the pool allocator 0x0043a010 forever.
- **Why the list breaks:** with bMTRendering on, the main thread and the task thread use the same `BSBatchRenderer`
  pass groups: 28 pass lists were cleaned by both threads in one run. Pass lists have no lock (only the node pool
  does), so a renderer shared across the two threads gets its lists corrupted. Not a platform-layer bug: thread ids
  are stable, every writer of the pool's free list `0x011c5f58` takes the lock, and the compiled store order of the
  pool release is right on x86. The PC exe ships with the path off; it was not made safe for sharing.
- **What it would take:** give the task thread's stages their own batch renderers (or a per-thread pass-list state),
  an engine change, not a port. Even working, it hides only culling and accumulation (about 5-10% of the main
  thread). Moving the 33% of render submission needs a pipelined frame (M4) with the render data snapshotted.

**Benchmarks:**

- **Ultra crowd:** the recomp's PC test, `run/docs_ultra` plus 12 NCR troopers spawned through `FNV_CONSOLE`.
- **Strip:** a Strip exterior at noon.
- **Interior:** a busy interior, e.g. the Lucky 38 casino floor.

Each benchmark is played on Switch 2 docked at 1080p Ultra, recording the median and the 1% low frame rate, plus the
main-thread and renderer-thread busy shares. PC numbers are a proxy only.

Each milestone ends with `FNV_NATIVE_CHECK=1` clean over a scripted run of all three benchmarks.

| milestone | content | exit criterion (Switch 2, Ultra, 1080p) |
|---|---|---|
| **M0** (this session) | plan, scaffolding (build targets, job system, hook point, three oracles, aarch64 tests), slice 1 | ✅ done: all tests pass on x86_64 and aarch64 (qemu); the hooked PC game checks clean in play; no fps change expected (not measured) |
| **M1** | Baseline measured on hardware with the benchmark set. Cores available to homebrew, GPU time per frame at Ultra 1080p, renderer-thread cost per frame. Slices of subsystem 1: the pass loop (`RenderBatches`, `RenderPassImmediately`, `DrawGeometryPass`) native, still through D3D9 | baseline recorded; ≥ +10% median fps on the crowd benchmark |
| **M2** | Native shader-constant and pass-state setup with direct Vulkan recording for ported passes (D3D9 emulation skipped); culling subsystem native and parallel | ≥ 45 fps median in all three benchmarks |
| **M3** | animation and scene-graph update native and parallel; the remaining hot culling and maths | **steady 60**: 1% low ≥ 55, median ≥ 60 everywhere |
| **M4** | **pipelined frame**: render submission of frame N on its own core while frame N+1 updates (needs 1, 2, 4 native) | ≥ 90 fps median |
| **M5** | AI process lists and Havok step parallel; remaining hot spots from a fresh profile; GPU work if M1 shows the GPU is the limit | **120 fps median**; 1% low ≥ 100 |

The gate between milestones is a measurement, not a date. If M1 shows that the GPU alone needs more than 8.3 ms at
Ultra 1080p, the 120 target needs a GPU plan (shader cost, resolution scaling) before M4, and the user is told
before work goes on.

## 8. How to port a slice (the workflow)

1. **Pick** from a fresh profile (`fnv-web-recomp/tools/prof_report.py`), by subsystem order.
2. **Read** the decomp body, then the lifted body in the shards: the lifted one is the truth for rounding points and
   for the registers left at return.
3. **Write** the guest-layout code in `src/guest/` and `include/fnvg/`. Name every offset (`off::` constants); no
   FnvCpu.
4. **Write the adapter** in `hook/`: `FNV_HOOK`, arguments, calls back into lifted code, registers, check mode. Map
   it to its engine sources in `tools/hooks.py` `ENGINE`.
5. **Lifted oracle:** add the addresses to the `extract_lifted.py` line in the Makefile and a `tests/lifted` check
   program, with near-tie and special-value inputs.
6. **Decomp oracle**, if the decomp bodies compile with a small shim: `tests/oracle/spec_*.txt`, an oracle program,
   shared vectors with exact inputs.
7. **Mutants:** plant 3–5 small bugs and confirm the oracles catch each.
8. **Run** `make test`, `make test-a64` and `make aarch64`, then build with `tools/build_hooked.py`.
9. **In the game:** play with `FNV_NATIVE_CHECK=1` (0 mismatches), then A/B the fps with `FNV_NATIVE_OFF=XXXXXXXX`.

## 9. Risks

- **GPU and renderer at 120 Hz:** unmeasured. M1 measures them first.
- **Cores for homebrew on Switch 2:** unmeasured; it decides how far parallel phases go.
- **Serial game logic** (scripts, AI decisions, Havok's solver) bounds the update phase. Pipelining (M4) hides it only
  if the update phase alone fits in 8.3 ms.
- **Effort.** The feasibility study's 5–10 person-years was for a full LP64 port. This plan avoids its critical path
  (type unification), but the render side alone is hundreds of functions. Expect M1–M3 to be months of work each at
  this pace, and plan by milestone gates.
- **Exactness traps:** x87 precision in the original vs the recomp's double model (the port matches the recomp, which
  is what ships), MSVC folding identical functions under one name, and the decomp's misleading names. Each is checked
  against the lifted code, never assumed.
- **Rights:** see the README. The repo stays private. Lifted and decomp bodies are extracted at build time and never
  committed.
