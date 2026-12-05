// Measuring hook (not shipped; tools/build_hooked.py --extra hook/census/lock_census.cpp): who holds the engine's
// recursive spinlock 0x0040fbf0 (lock word = owner thread id, +4 = recursion count; taken with
// InterlockedCompareExchange, spinning with Sleep) when a thread waits on it for more than 2 s. Logs the lock, its
// owner, the waiting thread and the guest return addresses on the waiter's stack, then the original takes the lock.
// For diagnosing the bMTRendering=1 hang (docs/PORT_PLAN.md, rendering off the main thread).
#include "fnv_hook.h"

#include <stdio.h>
#include <unistd.h>

#include <atomic>
#include <chrono>

void fo_0040fbf0(FnvCpu& s);

FNV_HOOK(0040fbf0, "census: recursive spinlock acquire");

namespace {
// per thread id (& 4095): the lock it is acquiring now (0: none), and its guest esp at its last acquire
std::atomic<uint32_t> g_want[4096], g_esp[4096];
void stack_of(uint32_t esp, char* line, int& o, int cap)
{
    int n = 0;
    for (uint32_t a = esp; a < esp + 0x1000 && n < 28; a += 4)
    {
        const uint32_t v = M32(a);
        if (v >= 0x00401000u && v < 0x00fd0000u && o < cap) { o += snprintf(line + o, 4000 - o, " %08x", v); ++n; }
    }
}
}

void f_0040fbf0(FnvCpu& s_)
{
    FNV_ENTER(0x0040fbf0u);
    FnvCpu& s = s_;
    const uint32_t lock = s.ecx;
    uint32_t tid;
    {
        const FnvCpu keep = s;
        PUSH(0x0040fc08u);
        FNV_DISPATCH(s, M32(0x00fdf1d0u));                  // GetCurrentThreadId
        tid = s.eax;
        s = keep;
    }
    {
        // which guest thread id each host thread reports, and whether it ever changes
        static thread_local uint32_t seen = 0;
        if (seen != tid)
        {
            char l2[200];
            snprintf(l2, sizeof l2, "[lock] host thread %ld reports guest thread id %u (was %u), s.tid %u, at lock %08x\n",
                     (long)gettid(), tid, seen, s.tid, lock);
            fnv_host_log(l2);
            seen = tid;
        }
    }
    g_want[tid & 4095].store(lock);
    g_esp[tid & 4095].store(s.esp);
    uint32_t owner = __atomic_load_n((uint32_t*)FNV_G(lock), __ATOMIC_ACQUIRE);
    if (owner && owner != tid)
    {
        const auto t0 = std::chrono::steady_clock::now();
        bool logged = false;
        while ((owner = __atomic_load_n((uint32_t*)FNV_G(lock), __ATOMIC_ACQUIRE)) && owner != tid)
        {
            if (!logged && std::chrono::steady_clock::now() - t0 > std::chrono::seconds(2))
            {
                logged = true;
                char line[4000];
                int o = snprintf(line, sizeof line, "[lock] thread %u waits >2 s on lock %08x owned by %u (count %u); "
                                 "its stack:", tid, lock, owner, M32(lock + 4));
                stack_of(s.esp, line, o, 3600);
                const uint32_t ow = owner & 4095;
                o += snprintf(line + o, sizeof line - o, "; owner %u is acquiring %08x (owner %u); owner's stack at its "
                              "last acquire:", owner, g_want[ow].load(), g_want[ow].load() ? M32(g_want[ow].load()) : 0);
                stack_of(g_esp[ow].load(), line, o, 3600);
                snprintf(line + o, sizeof line - o, "\n");
                fnv_host_log(line);
            }
            usleep(200);
        }
    }
    fo_0040fbf0(s);
    g_want[tid & 4095].store(0);
    FNV_PROF_LEAVE();
}

void census_note_renderer(uint32_t r, uint32_t tid);
// AddPassToGroup 0x00b99c90 (thiscall: ecx = the batch renderer): two threads inside it on the same renderer at once?
void fo_00b99c90(FnvCpu& s);
FNV_HOOK(00b99c90, "census: BSBatchRenderer::AddPassToGroup");
namespace {
struct InUse { std::atomic<uint32_t> renderer{0}, tid{0}, depth{0}; };
InUse g_inuse[1024];
std::atomic<uint64_t> g_addpass{0}, g_overlap{0};
}
void f_00b99c90(FnvCpu& s_)
{
    FNV_ENTER(0x00b99c90u);
    FnvCpu& s = s_;
    const uint32_t r = s.ecx, tid = s.tid;
    InUse& u = g_inuse[(r >> 4) & 1023];
    uint32_t prev_r = u.renderer.load(), prev_t = u.tid.load();
    if (u.depth.load() && prev_r == r && prev_t != tid)
    {
        const uint64_t n = ++g_overlap;
        if (n <= 8 || (n & (n - 1)) == 0)
        {
            char line[200];
            snprintf(line, sizeof line, "[lock] AddPassToGroup on renderer %08x by thread %u while thread %u is inside it "
                     "(%llu overlaps of %llu calls)\n", r, tid, prev_t, (unsigned long long)n,
                     (unsigned long long)g_addpass.load());
            fnv_host_log(line);
        }
    }
    u.renderer.store(r);
    u.tid.store(tid);
    census_note_renderer(r, tid);
    ++u.depth;
    ++g_addpass;
    fo_00b99c90(s);
    --u.depth;
    FNV_PROF_LEAVE();
}

void census_list_enter(uint32_t list, uint32_t tid, const char* who);
void census_list_leave(uint32_t list);
// BSTPersistentList::CleanUnusedNodes 0x00b63e90 (ecx = the list: +0x0c head, nodes link at +0): a cycle here never ends
void fo_00b63e90(FnvCpu& s);
FNV_HOOK(00b63e90, "census: BSTPersistentList::CleanUnusedNodes");
namespace {
std::atomic<uint32_t> g_user1[1024], g_user2[1024];        // per renderer slot: first two threads that used it
std::atomic<int> g_cycles{0};
}
void census_note_renderer(uint32_t r, uint32_t tid)
{
    std::atomic<uint32_t>& a = g_user1[(r >> 4) & 1023];
    uint32_t z = 0;
    if (!a.compare_exchange_strong(z, tid) && z != tid) g_user2[(r >> 4) & 1023].store(tid);
}
void f_00b63e90(FnvCpu& s_)
{
    FNV_ENTER(0x00b63e90u);
    FnvCpu& s = s_;
    const uint32_t list = s.ecx;
    uint32_t slow = M32(list + 0x0c), fast = slow;
    uint64_t n = 0;
    bool cycle = false;
    while (fast && M32(fast))
    {
        fast = M32(M32(fast));
        slow = M32(slow);
        if (fast == slow) { cycle = true; break; }
        if (++n > 1000000) break;
    }
    if (cycle && g_cycles.fetch_add(1) < 4)
    {
        char line[2000];
        int o = snprintf(line, sizeof line, "[lock] CYCLE in pass list %08x (head %08x) freed by thread %u; renderers used by "
                         "two threads:", list, M32(list + 0x0c), s.tid);
        for (int i = 0; i < 1024 && o < 1900; ++i)
            if (g_user2[i].load()) o += snprintf(line + o, sizeof line - o, " slot %d (threads %u, %u)", i, g_user1[i].load(), g_user2[i].load());
        snprintf(line + o, sizeof line - o, "\n");
        fnv_host_log(line);
    }
    census_list_enter(list, s.tid, "CleanUnusedNodes");
    fo_00b63e90(s);
    census_list_leave(list);
    FNV_PROF_LEAVE();
}

// GeometryGroup lists: DispatchPass 0x00b9abc0 (ecx = group, its list at +0x0c) and CleanUnusedNodes (ecx = the list):
// two threads on the same list at once?
void fo_00b9abc0(FnvCpu& s);
FNV_HOOK(00b9abc0, "census: BSBatchRenderer::GeometryGroup DispatchPass");
namespace {
struct ListUse { std::atomic<uint32_t> list{0}, tid{0}, depth{0}; };
ListUse g_list[4096];
std::atomic<uint32_t> g_list_user1[4096], g_list_user2[4096];
std::atomic<uint64_t> g_list_overlap{0};
}
void census_list_enter(uint32_t list, uint32_t tid, const char* who)
{
    ListUse& u = g_list[(list >> 2) & 4095];
    if (u.depth.load() && u.list.load() == list && u.tid.load() != tid)
    {
        const uint64_t n = ++g_list_overlap;
        if (n <= 8)
        {
            char line[200];
            snprintf(line, sizeof line, "[lock] OVERLAP: %s on list %08x by thread %u while thread %u is in it\n", who, list,
                     tid, u.tid.load());
            fnv_host_log(line);
        }
    }
    u.list.store(list);
    u.tid.store(tid);
    ++u.depth;
    std::atomic<uint32_t>& a = g_list_user1[(list >> 2) & 4095];
    uint32_t z = 0;
    if (!a.compare_exchange_strong(z, tid) && z != tid && !g_list_user2[(list >> 2) & 4095].exchange(tid))
    {
        char line[200];
        snprintf(line, sizeof line, "[lock] list %08x used by threads %u and %u (%s)\n", list, z, tid, who);
        fnv_host_log(line);
    }
}
void census_list_leave(uint32_t list) { --g_list[(list >> 2) & 4095].depth; }
void f_00b9abc0(FnvCpu& s_)
{
    FNV_ENTER(0x00b9abc0u);
    FnvCpu& s = s_;
    const uint32_t list = s.ecx + 0x0c;
    const bool persistent = M8(s.ecx) & 1;
    if (persistent) census_list_enter(list, s.tid, "DispatchPass");
    fo_00b9abc0(s);
    if (persistent) census_list_leave(list);
    FNV_PROF_LEAVE();
}
