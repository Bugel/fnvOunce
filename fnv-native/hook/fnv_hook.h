// The hook point between fnv-native and the static recompilation (fnv-web-recomp), docs/PORT_PLAN.md §3.
//
// A ported function 0xXXXXXXXX is linked into the recomp build as `void f_XXXXXXXX(FnvCpu&)`, the symbol every direct
// call and the dispatch table already use. tools/hook_overlay.py renames the lifted original in its shard to
// fo_XXXXXXXX (it stays linked: the fallback and the oracle), so the native function takes its place everywhere
// without changing the translator's output for anything else. The files in hook/ are the only ones that see the
// recomp's machine state (FnvCpu): they read the arguments, call into fnv-native's guest-layout code (Mem), set the
// registers the original leaves, and make the calls back into recompiled code that must stay in the original order.
//
// Each adapter is declared with FNV_HOOK(address, name); tools/hooks.py collects them into the manifest the overlay
// and the build read. At run time:
//   FNV_NATIVE_OFF=all | 00b99a10,...   use the lifted original instead (A/B runs, bisecting, without rebuilding)
//   FNV_NATIVE_CHECK=1                   run native and lifted on the same live state and compare (oracle, in game)
//   FNV_JOB_WORKERS=n                    worker threads for fnv-native's job system (default 3)
#pragma once

#include "fnv_recomp.h"
#include "fnv_recomp_host.h"

#include <atomic>

#include "fnv/jobs.h"
#include "fnvg/guest.h"

uintptr_t fnv_host_spawn(void (*fn)(void*), void* arg);   // pal.h

namespace fnvhook {

// the guest window as fnv-native's code sees it
inline fnvg::Mem mem() { return fnvg::Mem{(uintptr_t)FNV_G(0)}; }

struct Hook
{
    uint32_t addr;
    const char* name;
    Hook* next;
    std::atomic<int> state{-1};      // -1 not yet decided, 0 original (FNV_NATIVE_OFF), 1 native
    Hook(uint32_t a, const char* n);
};
// true: run the native code; false: call the lifted original. Logs the decision on first use.
bool native_on(Hook& h);
bool check_on();
// getenv for the hooks' switches (FNV_*). On the console, where a program has no environment, the FNV_*=value lines of
// sdmc:/switch/fnv/fnv_native.ini (read once, on first use) are the environment.
const char* env(const char* name);
// Switches a hook between native and the lifted original at run time (tests: the lifted walk as the reference).
// false if no hook has that address.
bool set_native(uint32_t addr, bool on);

// FNV_NATIVE_CHECK bookkeeping: counts, and the first mismatches with detail (then every power of two)
struct Stat
{
    const char* name;
    std::atomic<uint64_t> n{0}, bad{0};
};
void report(Stat& st, bool ok, const char* detail);

// fnv-native's job scheduler inside the recomp: workers from fnv_host_spawn
fnv::jobs::Scheduler& jobs();

}  // namespace fnvhook

// Declares a hook (one per adapter file and address). The name is for logs; tools/hooks.py reads both.
#define FNV_HOOK(addr, name) static fnvhook::Hook fnv_hook_##addr(0x##addr##u, name)
