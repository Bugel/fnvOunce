// The least of the recomp's runtime that lifted bodies and hook adapters need, for the lifted-code oracle
// (tests/lifted/lifted_check.cpp). Built with FNV_GUEST_BASE_RUNTIME and FNV_NO_IC: the guest window is a test arena,
// and indirect calls go through fnv_dispatch below.
#include "fnv_recomp.h"
#include "fnv_recomp_host.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <atomic>
#include <thread>

#include "guest_heap.h"
#include "lifted_harness.h"

extern "C" {
uintptr_t fnv_gb;
uint32_t fnv_tls_gen[FNV_TLS_SLOTS];

void fnv_dispatch(FnvCpu& s, uint32_t addr)
{
    if (FnvFn f = harness_lookup(addr)) return f(s);
    if (FnvFn f = harness_host(addr)) return f(s);
    fprintf(stderr, "lifted harness: indirect call to %08x, which the harness does not have\n", addr);
    abort();
}
void fnv_rtrap(FnvCpu& s, uint32_t addr, const char* what)
{
    fprintf(stderr, "lifted harness: trap at %08x: %s\n", addr, what);
    abort();
}
void fnv_rtrap_soft(uint32_t addr, const char* what) { fprintf(stderr, "lifted harness: %08x: %s\n", addr, what); }
void fnv_register_functions(const uint32_t*, const FnvFn*, uint32_t) {}
void fnv_x87_mismatch(FnvCpu& s, uint32_t ret, int want)
{
    fprintf(stderr, "lifted harness: x87 depth %d after the call returning to %08x, expected %d\n", s.depth, ret, want);
    abort();
}
}
FnvFn* fnv_fn_vals;
uint64_t fnv_host_rdtsc(void) { return 0; }
void fnv_host_cpuid(int out[4], int, int) { memset(out, 0, 16); }

// platform-layer functions registered at run time (fnv_host_register): guest addresses 0x00ffe000 + 16 * i
namespace {
HostFn g_hostfns[64];
uint32_t g_nhost;
uint32_t g_gheap = 0x013e0000u;                  // harness guest heap: [0x013e0000, 0x013f0000)
}
uint32_t fnv_host_register(const char*, HostFn fn)
{
    g_hostfns[g_nhost] = fn;
    return 0x00ffe000u + 16u * g_nhost++;
}
FnvFn harness_host(uint32_t addr)
{
    const uint32_t i = (addr - 0x00ffe000u) / 16u;
    return addr >= 0x00ffe000u && (addr & 15) == 0 && i < g_nhost ? g_hostfns[i] : nullptr;
}
uint32_t gheap_alloc(uint32_t size, bool zero)
{
    const uint32_t p = g_gheap;
    g_gheap += (size + 15) & ~15u;
    if (g_gheap > 0x013f0000u) return 0;
    if (zero) memset((void*)FNV_G(p), 0, size);
    return p;
}

std::atomic<int> g_log_mismatches{0};
void fnv_host_log(const char* text)
{
    if (strstr(text, "MISMATCH")) g_log_mismatches.fetch_add(1);
    fputs(text, stderr);
}
bool fnv_host_is_main_thread() { return true; }   // the harness's thread
uintptr_t fnv_host_spawn(void (*fn)(void*), void* arg)
{
    std::thread(fn, arg).detach();
    return 1;
}
