// Hooks: MemoryManager::Allocate / Deallocate / Size (0x00aa3e40 / 0x00aa4060 / 0x00aa44c0) -> the host heap, with a
// use-after-free detector.
//
// Why: the game crashes every few minutes on objects whose memory was handed to something else while still in use
// (a list node inside an object, a render pass slot holding an NiAlphaProperty, an object pointer at the string
// "Scene Root", ...) - in six unrelated places, with every native port off (FNV_NATIVE_OFF=allbutguards). That is the
// signature of the game's own allocator (MemoryManager, 0xAA3E40.., singleton 0x11F6238) handing out memory twice,
// or of game code freeing an object that is still referenced. Replacing the allocator tells the two apart:
//   - the crashes stop and no use-after-free is reported      -> the game's allocator misbehaves on this platform;
//   - a freed block is used (written, double-freed, or read)    -> the log names who allocated and who freed it.
// Reallocate (0xaa4150) and the debug-arg variants (0xaa4030, 0xaa4200) are built on these three, so they follow.
// Pointers that are not ours (CRT blocks from realloc(NULL)) go to the original functions, which handle them.
//
// Block layout: [size][tag][alloc site 1][alloc site 2][free site 1][free site 2][0][0] then the user bytes.
// A freed block (<= 16 KB) is filled with the address of a trap page (whose words all point at itself) and held in a
// 32 MB quarantine; on leaving it the fill is checked, so a write after free is caught. A stale object's vtable then
// reads as the trap page, and the call through it lands in the bad-dispatch autopsy (which asks
// fnv_memmgr_explain() about the registers) instead of faulting.
#include "fnv_hook.h"
#include "guest_heap.h"

#include <atomic>
#include <deque>
#include <mutex>
#include <stdio.h>
#include <string.h>

void fo_00aa3e40(FnvCpu& s);   // MemoryManager::Allocate(size)   thiscall, ret 4 (the lifted original)
void fo_00aa4060(FnvCpu& s);   // MemoryManager::Deallocate(ptr)  thiscall, ret 4
void fo_00aa44c0(FnvCpu& s);   // MemoryManager::Size(ptr)        thiscall, ret 4

FNV_HOOK(00aa3e40, "MemoryManager::Allocate (host heap)");
FNV_HOOK(00aa4060, "MemoryManager::Deallocate (host heap + use-after-free quarantine)");
FNV_HOOK(00aa44c0, "MemoryManager::Size (host heap)");

namespace {
constexpr uint32_t kLive = 0x564c4d4du;         // 'MMLV'
constexpr uint32_t kDead = 0x44414544u;         // 'DEAD'
constexpr uint32_t kHdr = 32;
constexpr uint32_t kMinUser = 8;
constexpr uint32_t kQuarMaxBlock = 16384;
constexpr uint64_t kQuarBytes = 32ull << 20;
constexpr uint32_t kTrapBytes = 4096;
constexpr uint32_t kMinPtr = 0x00100000u;       // below this nothing is a heap block (null guard, image start)

std::mutex g_q;
std::deque<uint32_t> g_quar;                    // block (header) addresses, oldest first
uint64_t g_quar_bytes;
std::atomic<int> g_log_write{0}, g_log_double{0}, g_log_size{0}, g_log_oom{0};
std::atomic<uint64_t> g_n_alloc{0}, g_live{0}, g_n_fallback{0};

void log_stats(const char* why)
{
    const GheapStats g = gheap_stats();
    uint64_t q;
    { std::lock_guard<std::mutex> lk(g_q); q = g_quar_bytes; }
    char ln[256];
    snprintf(ln, sizeof ln, "[memmgr] %s: guest heap %llu MB in pages, %llu MB free (largest run %llu MB), %llu blocks; "
             "game blocks live %llu, quarantine %llu MB, fallbacks to the game's allocator %llu\n", why,
             (unsigned long long)(g.pages_used >> 20), (unsigned long long)(g.pages_free >> 20),
             (unsigned long long)(g.largest_free >> 20), (unsigned long long)g.blocks_used,
             (unsigned long long)g_live.load(), (unsigned long long)(q >> 20), (unsigned long long)g_n_fallback.load());
    fnv_host_log(ln);
}

uint32_t trap()                                  // a guest page whose every word is its own address
{
    static const uint32_t t = [] {
        const uint32_t p = fnv_galloc(kTrapBytes, false);
        for (uint32_t i = 0; i < kTrapBytes; i += 4) M32(p + i) = p;
        char ln[160];
        snprintf(ln, sizeof ln, "[memmgr] MemoryManager replaced by the host heap; freed blocks <= 16 KB are filled "
                                "with %08x and quarantined (32 MB)\n", p);
        fnv_host_log(ln);
        return p;
    }();
    return t;
}

// the first two calls on the guest stack above esp (the immediate caller is often a thin new/delete wrapper)
void callers(uint32_t esp, uint32_t& c1, uint32_t& c2)
{
    c1 = c2 = 0;
    for (uint32_t i = 0; i < 32; ++i)
    {
        const uint32_t v = M32(esp + 4 * i);
        if (v >= 0x00401005u && v < 0x00fdf000u && M8(v - 5) == 0xe8u)
        {
            if (!c1) c1 = v;
            else { c2 = v; return; }
        }
    }
}

inline uint32_t user_size(uint32_t size) { return size < kMinUser ? kMinUser : size; }

void release_oldest_locked()                     // g_q held
{
    const uint32_t a = g_quar.front();
    g_quar.pop_front();
    const uint32_t size = M32(a), user = user_size(size), p = a + kHdr, t = trap();
    g_quar_bytes -= user;
    uint32_t bad = 0xffffffffu;
    for (uint32_t i = 0; i + 4 <= user; i += 4)
        if (M32(p + i) != t) { bad = i; break; }
    if (bad != 0xffffffffu && g_log_write.fetch_add(1) < 32)
    {
        char ln[256];
        snprintf(ln, sizeof ln, "[memmgr] USE-AFTER-FREE WRITE: block %08x (%u bytes) changed at +%u (now %08x) after "
                 "it was freed; allocated from %08x/%08x, freed from %08x/%08x\n", p, size, bad, M32(p + bad),
                 M32(a + 8), M32(a + 12), M32(a + 16), M32(a + 20));
        fnv_host_log(ln);
    }
    memset((void*)FNV_G(p), 0, user);
    M32(a + 4) = 0;
    fnv_gfree(a);
}

void drain_quarantine()
{
    std::lock_guard<std::mutex> lk(g_q);
    while (!g_quar.empty()) release_oldest_locked();
}
}  // namespace

// Called by the bad-dispatch autopsy (host_posix.cpp, weak) for each interesting register value.
void fnv_memmgr_explain(const char* reg, uint32_t v)
{
    static std::atomic<bool> stats_said{false};
    if (!stats_said.exchange(true)) log_stats("at the crash");
    if (v < kMinPtr + kHdr || v > 0xffff0000u) return;
    char ln[256];
    const uint32_t t = trap();
    if (v >= t && v < t + kTrapBytes)
    {
        snprintf(ln, sizeof ln, "[memmgr]   %s=%08x is the freed-memory trap page: a FREED block was used\n", reg, v);
        fnv_host_log(ln);
        return;
    }
    const uint32_t a = v - kHdr, tag = M32(a + 4);
    if (tag == kDead)
        snprintf(ln, sizeof ln, "[memmgr]   %s=%08x is a FREED block (%u bytes): allocated from %08x/%08x, freed from "
                 "%08x/%08x\n", reg, v, M32(a), M32(a + 8), M32(a + 12), M32(a + 16), M32(a + 20));
    else if (tag == kLive)
        snprintf(ln, sizeof ln, "[memmgr]   %s=%08x is a live block (%u bytes) allocated from %08x/%08x\n", reg, v, M32(a),
                 M32(a + 8), M32(a + 12));
    else return;
    fnv_host_log(ln);
}

void f_00aa3e40(FnvCpu& s_)
{
    FNV_ENTER(0x00aa3e40u);
    FnvCpu& s = s_;
    const uint32_t esp = s.esp, size = M32(esp + 4);
    trap();
    uint32_t p = 0;
    const uint64_t n = g_n_alloc.fetch_add(1, std::memory_order_relaxed) + 1;
    if ((n & ((1u << 21) - 1)) == 0) log_stats("periodic");          // every ~2M allocations
    uint32_t a = size <= 0xfffff000u - kHdr ? fnv_galloc(user_size(size) + kHdr, false) : 0;
    if (!a && size <= 0xfffff000u - kHdr)
    {
        drain_quarantine();                                          // out of memory: give the quarantine back, retry
        a = fnv_galloc(user_size(size) + kHdr, false);
        if (!a)
        {
            // still none: let the game's own allocator have it (its pools, and its out-of-memory handler that purges
            // caches). Its blocks are foreign to Deallocate/Size here and go back to it.
            if (g_log_oom.fetch_add(1) < 16)
            {
                char ln[128];
                snprintf(ln, sizeof ln, "[memmgr] OUT OF MEMORY allocating %u bytes: falling back to the game's allocator\n",
                         size);
                fnv_host_log(ln);
                log_stats("out of memory");
            }
            g_n_fallback.fetch_add(1, std::memory_order_relaxed);
            fo_00aa3e40(s);
            FNV_PROF_LEAVE();
            return;
        }
    }
    if (a)
    {
        uint32_t c1, c2;
        callers(esp, c1, c2);
        M32(a) = size; M32(a + 4) = kLive; M32(a + 8) = c1; M32(a + 12) = c2;
        M32(a + 16) = 0; M32(a + 20) = 0; M32(a + 24) = 0; M32(a + 28) = 0;
        p = a + kHdr;
        g_live.fetch_add(1, std::memory_order_relaxed);
    }
    s.eax = p;
    s.esp = esp + 8;                             // ret 4
    FNV_PROF_LEAVE();
}

void f_00aa4060(FnvCpu& s_)
{
    FNV_ENTER(0x00aa4060u);
    FnvCpu& s = s_;
    const uint32_t esp = s.esp, p = M32(esp + 4);
    const uint32_t a = p - kHdr, tag = p >= kMinPtr + kHdr ? M32(a + 4) : 0;
    if (tag != kLive && tag != kDead) { fo_00aa4060(s); FNV_PROF_LEAVE(); return; }   // not ours (or null)
    uint32_t f1, f2;
    callers(esp, f1, f2);
    if (tag == kDead)
    {
        if (g_log_double.fetch_add(1) < 32)
        {
            char ln[256];
            snprintf(ln, sizeof ln, "[memmgr] DOUBLE FREE of %08x (%u bytes): allocated from %08x/%08x, first freed from "
                     "%08x/%08x, freed again from %08x/%08x\n", p, M32(a), M32(a + 8), M32(a + 12), M32(a + 16),
                     M32(a + 20), f1, f2);
            fnv_host_log(ln);
        }
        s.esp = esp + 8;
        FNV_PROF_LEAVE();
        return;
    }
    const uint32_t size = M32(a), user = user_size(size);
    M32(a + 4) = kDead; M32(a + 16) = f1; M32(a + 20) = f2;
    g_live.fetch_sub(1, std::memory_order_relaxed);
    if (user <= kQuarMaxBlock)
    {
        const uint32_t t = trap();
        for (uint32_t i = 0; i + 4 <= user; i += 4) M32(p + i) = t;
        std::lock_guard<std::mutex> lk(g_q);
        g_quar.push_back(a);
        g_quar_bytes += user;
        while (g_quar_bytes > kQuarBytes && !g_quar.empty()) release_oldest_locked();
    }
    else
    {
        M32(a + 4) = 0;                          // large blocks are not quarantined
        fnv_gfree(a);
    }
    s.esp = esp + 8;                             // ret 4
    FNV_PROF_LEAVE();
}

void f_00aa44c0(FnvCpu& s_)
{
    FNV_ENTER(0x00aa44c0u);
    FnvCpu& s = s_;
    const uint32_t esp = s.esp, p = M32(esp + 4);
    const uint32_t a = p - kHdr, tag = p >= kMinPtr + kHdr ? M32(a + 4) : 0;
    if (tag != kLive && tag != kDead) { fo_00aa44c0(s); FNV_PROF_LEAVE(); return; }
    if (tag == kDead && g_log_size.fetch_add(1) < 16)
    {
        char ln[200];
        snprintf(ln, sizeof ln, "[memmgr] Size() of FREED block %08x: allocated from %08x/%08x, freed from %08x/%08x\n",
                 p, M32(a + 8), M32(a + 12), M32(a + 16), M32(a + 20));
        fnv_host_log(ln);
    }
    s.eax = M32(a);
    s.esp = esp + 8;                             // ret 4
    FNV_PROF_LEAVE();
}
