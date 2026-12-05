// Hook: BSBatchRenderer::SortAlphaPasses 0x00b99a10 -> fnvg::bsbatch (src/guest/bsbatch_sort.cpp).
//
// Original: thiscall (ecx = the batch renderer), [esp+4] = camera, byte [esp+8] = "closest point"; ret 8. It stores
// both arguments in globals for the comparator, then sorts the +0xc list of the pass groups at this+0x70 and
// this+0x74 with 0x00b99630, which first returns the list's cached nodes to the shared node pool (0x00b63e90, with
// the pool's lock) and then merge-sorts the list.
//
// Native: both pool calls stay recompiled code, on this thread, before any sorting; then the two lists are sorted at
// the same time (one as a job). Reordering is safe: 0x00b63e90 touches only the list's cached nodes, the pool and
// tail->next (already 0), and a sort touches only its own list's chain. Registers end as the original leaves them:
// eax = 0; ecx/edx = the second sort's last state, or what the second pool call left when that list is empty (the
// pool call is made with the eax/edx the original would have had by then).
#include "fnv_hook.h"

#include <stdio.h>

#include <vector>

#include "fnvg/bsbatch_sort.h"

void fo_00b99a10(FnvCpu& s);   // the lifted original (tools/hook_overlay.py)
void f_00b63e90(FnvCpu& s);    // BSTPersistentList<RenderPass*>::CleanUnusedNodes (recompiled)

FNV_HOOK(00b99a10, "BSBatchRenderer::SortAlphaPasses");

namespace {

using GA = fnvg::gaddr;     // (the recomp's headers have a function named gaddr)
namespace bs = fnvg::bsbatch;

fnvhook::Stat g_stat{"BSBatchRenderer::SortAlphaPasses 00b99a10"};
constexpr uint32_t kParallelMin = 128;     // passes in each list before the two lists are sorted at the same time

// 0x00b99630's register state after sorting n nodes: edx = the run length after the last pass
uint32_t final_run(uint32_t n)
{
    uint32_t run = 1, merges;
    do
    {
        merges = (n + 2 * run - 1) / (2 * run);
        run *= 2;
    } while (merges != 1);
    return run;
}

uint32_t count_list(fnvg::Mem m, GA list)
{
    uint32_t n = 0;
    for (GA p = m.ptr(list + bs::off::kListHead); p && n <= bs::kMaxNodes; p = m.ptr(p + bs::off::kNodeNext)) ++n;
    return n;
}

void pool_release(FnvCpu& s, GA list)
{
    s.ecx = list;
    PUSH(0x00b9963fu);                              // 0x00b99630's return address for this call
    f_00b63e90(s);
}

// check mode: what a list's chain looks like (node order and links), and the list's head/tail
struct ListState
{
    GA head = 0, tail = 0;
    std::vector<uint32_t> words;                    // node, next, prev for each node in order
};
ListState capture(fnvg::Mem m, GA list)
{
    ListState st;
    st.head = m.ptr(list + bs::off::kListHead);
    st.tail = m.ptr(list + bs::off::kListTail);
    for (GA p = st.head; p && st.words.size() < 3 * (bs::kMaxNodes + 1); p = m.ptr(p + bs::off::kNodeNext))
    {
        st.words.push_back(p);
        st.words.push_back(m.ptr(p + bs::off::kNodeNext));
        st.words.push_back(m.ptr(p + bs::off::kNodePrev));
    }
    return st;
}
void restore(fnvg::Mem m, GA list, const ListState& st)
{
    m.st<uint32_t>(list + bs::off::kListHead, st.head);
    m.st<uint32_t>(list + bs::off::kListTail, st.tail);
    for (size_t i = 0; i + 2 < st.words.size(); i += 3)
    {
        m.st<uint32_t>(st.words[i] + bs::off::kNodeNext, st.words[i + 1]);
        m.st<uint32_t>(st.words[i] + bs::off::kNodePrev, st.words[i + 2]);
    }
}

struct Job1
{
    fnvg::Mem m;
    GA list;
    bs::Camera cam;
    bool closest;
    bs::Scratch* sc;
    bs::SortResult res;
    bool ok;
};

// The native body. `after_release` (check mode) sees the lists once the pool calls are done. false: a list was too
// long for the native sort; the state is as after the pool calls and the caller finishes with the original.
template <class AfterRelease>
bool sort_alpha_native(FnvCpu& s, AfterRelease&& after_release)
{
    const fnvg::Mem m = fnvhook::mem();
    const GA self = s.ecx, cam = M32(s.esp + 4);
    const uint8_t closest = M8(s.esp + 8);
    M8(bs::kSortClosest) = closest;
    M32(bs::kSortCamera) = cam;
    const GA l0 = M32(self + bs::off::kRendererAlphaGroup0) + bs::off::kGroupList;
    const GA l1 = M32(self + bs::off::kRendererAlphaGroup1) + bs::off::kGroupList;

    // the pool calls, with the registers the original has at each
    s.eax = cam;
    pool_release(s, l0);
    const uint32_t n0 = count_list(m, l0);
    s.eax = 0;
    if (n0) s.edx = final_run(n0);
    pool_release(s, l1);
    after_release(l0, l1);

    static thread_local bs::Scratch sc0, sc1;
    const bs::Camera c = bs::read_camera(m, cam);
    fnv::jobs::Scheduler& js = fnvhook::jobs();
    Job1 j1{m, l1, c, closest != 0, &sc1, {}, false};
    auto sort1 = [](void* ctx, uint32_t, uint32_t) {
        Job1& j = *(Job1*)ctx;
        j.ok = bs::sort_pass_list(j.m, j.list, j.cam, j.closest, *j.sc, j.res, nullptr);
    };
    // the second list as a job only when both are long enough to pay for the hand-off (about 1-2 us; measured with
    // tests/lifted check_bsbatch_sort --bench: two 16-pass lists got slower in parallel, two 256-pass lists faster)
    const bool par = js.workers() > 0 && n0 >= kParallelMin && count_list(m, l1) >= kParallelMin;
    fnv::jobs::Counter done;
    if (par)
    {
        fnv::jobs::Job job;
        job.fn = sort1;
        job.ctx = &j1;
        job.counter = &done;
        js.submit(job);
    }
    bs::SortResult r0;
    const bool ok0 = bs::sort_pass_list(m, l0, c, closest != 0, sc0, r0, &js);
    if (par) js.wait(done);
    else sort1(&j1, 0, 0);
    if (!ok0 || !j1.ok) return false;
    s.eax = 0;
    if (j1.res.count)
    {
        s.ecx = j1.res.tail;
        s.edx = j1.res.run;
    }
    s.esp += 12;
    return true;
}

void sort_alpha_checked(FnvCpu& s)
{
    const fnvg::Mem m = fnvhook::mem();
    const FnvCpu entry = s;
    const GA self = s.ecx;
    const GA l0 = M32(self + bs::off::kRendererAlphaGroup0) + bs::off::kGroupList;
    const GA l1 = M32(self + bs::off::kRendererAlphaGroup1) + bs::off::kGroupList;
    // the second run's pool calls find no cached nodes; registers they leave can differ only if there were some
    const bool cached = M32(l0 + bs::off::kListCache) || M32(l1 + bs::off::kListCache);
    ListState s0, s1;
    const bool ok = sort_alpha_native(s, [&](GA a, GA b) { s0 = capture(m, a); s1 = capture(m, b); });
    if (!ok)
    {
        s = entry;
        fo_00b99a10(s);
        return;
    }
    const ListState n0 = capture(m, l0), n1 = capture(m, l1);
    const uint32_t eax = s.eax, ecx = s.ecx, edx = s.edx, esp = s.esp;
    restore(m, l0, s0);
    restore(m, l1, s1);
    s.eax = entry.eax; s.ecx = entry.ecx; s.edx = entry.edx; s.esp = entry.esp;
    fo_00b99a10(s);
    const ListState o0 = capture(m, l0), o1 = capture(m, l1);
    const bool regs = eax == s.eax && esp == s.esp && (cached || (ecx == s.ecx && edx == s.edx)) &&
                      s.ebx == entry.ebx && s.esi == entry.esi && s.edi == entry.edi && s.ebp == entry.ebp &&
                      s.depth == entry.depth;
    const bool lists = n0.head == o0.head && n0.tail == o0.tail && n0.words == o0.words && n1.head == o1.head &&
                       n1.tail == o1.tail && n1.words == o1.words;
    char d[320] = "";
    if (!(regs && lists))
    {
        const bool first = !(n0.head == o0.head && n0.tail == o0.tail && n0.words == o0.words);
        const std::vector<uint32_t>& a = first ? n0.words : n1.words;
        const std::vector<uint32_t>& b = first ? o0.words : o1.words;
        size_t k = 0;
        while (k < a.size() && k < b.size() && a[k] == b[k]) ++k;
        char where[64] = "lists equal";
        if (!lists) snprintf(where, sizeof where, "list%d differs at node %zu", first ? 0 : 1, k / 3);
        snprintf(d, sizeof d, "this %08x lists %08x (%zu nodes) %08x (%zu nodes): %s; "
                 "eax %08x/%08x ecx %08x/%08x edx %08x/%08x esp %08x/%08x", self, l0, n0.words.size() / 3, l1,
                 n1.words.size() / 3, where, eax, s.eax, ecx, s.ecx, edx, s.edx, esp, s.esp);
    }
    fnvhook::report(g_stat, regs && lists, d);
    // the lifted run's memory stands (it equals the native one when the check passes); ecx/edx are the native run's,
    // because the lifted run's pool calls found the caches already emptied and may leave other values than the
    // original would have
    if (cached)
    {
        s.ecx = ecx;
        s.edx = edx;
    }
}

}  // namespace

void f_00b99a10(FnvCpu& s_)
{
    FNV_ENTER(0x00b99a10u);
    FnvCpu& s = s_;
    // Off by default (1.10): with the native sort on, a long session ends in a render hang - the alpha-pass merge loop
    // f_00b650c0 drains these two lists head-first and one never empties (a cycle) - or in corrupt-object crashes; with
    // only this hook off the game runs clean. Suspect: the two lists sorted in parallel overlapping. FNV_ALPHA_SORT_NATIVE=1
    // turns it back on for testing a fix.
    static const bool enabled = [] { const char* e = fnvhook::env("FNV_ALPHA_SORT_NATIVE"); return e && *e == '1'; }();
    if (!enabled || !fnvhook::native_on(fnv_hook_00b99a10)) fo_00b99a10(s);
    else if (fnvhook::check_on()) sort_alpha_checked(s);
    else
    {
        const uint32_t eax = s.eax, ecx = s.ecx, edx = s.edx;
        if (!sort_alpha_native(s, [](GA, GA) {}))
        {
            // a list too long for the native sort (a cycle, in practice): the original way, from the entry state
            // (esp is back at entry); the pool calls already made leave nothing for its own to do
            s.eax = eax; s.ecx = ecx; s.edx = edx;
            fo_00b99a10(s);
        }
    }
    FNV_PROF_LEAVE();
}
