// Lifted-code oracle for the first native slice: the hook f_00b99a10 (hook/hook_bsbatch_sort.cpp, which runs
// src/guest/bsbatch_sort.cpp) against the recompiled original fo_00b99a10 + f_00b99630 + f_00b98b20, extracted from
// the recomp's shards at build time. Both run on the same guest memory and registers; afterwards every byte of the
// guest arena (except the dead stack below the entry esp) and every register a caller can see must be identical.
//
// Also: the comparator 0x00b98b20 against fnvg::bsbatch::depth_key + compare_depths on single pairs, so a rounding
// difference shows up as such and not only as a different order.
//
// The pool call 0x00b63e90 (CleanUnusedNodes: returns the list's cached nodes to a shared pool under a lock) is
// supplied here with the decomp's semantics and register effects that depend on its input, because both sides call
// it. Run with FNV_NATIVE_CHECK=1 to exercise the hook's own in-game check mode as well.
#include "fnv_recomp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <chrono>
#include <vector>

#include "fnvg/bsbatch_sort.h"
#include "lifted_harness.h"

void f_00b99a10(FnvCpu& s);
void fo_00b99a10(FnvCpu& s);
void f_00b98b20(FnvCpu& s);

namespace bs = fnvg::bsbatch;

namespace {

constexpr uint32_t kLo = 0x01100000u, kSize = 0x00400000u;     // guest [0x01100000, 0x01500000)
constexpr uint32_t kHeap = 0x01200000u, kHeapEnd = 0x013f0000u;
constexpr uint32_t kStackLo = 0x013f0000u, kStackTop = 0x014ff000u;
constexpr uint32_t kPoolHead = 0x011c5f58u, kPoolCount = 0x011c5f84u;

std::vector<uint8_t> g_arena(kSize + 64);
uint8_t* arena() { return (uint8_t*)(((uintptr_t)g_arena.data() + 63) & ~(uintptr_t)63); }

struct Rng
{
    uint64_t s = 0x243f6a8885a308d3ull;
    uint32_t next() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return (uint32_t)(s >> 16); }
    uint32_t below(uint32_t n) { return next() % n; }
    float uni(float lo, float hi) { return lo + (hi - lo) * (float)(next() >> 8) * (1.0f / 16777216.0f); }
};

uint32_t g_heap;
uint32_t alloc(uint32_t n)
{
    const uint32_t a = g_heap;
    g_heap += (n + 15) & ~15u;
    if (g_heap > kHeapEnd) { fprintf(stderr, "harness heap full\n"); abort(); }
    return a;
}

float special(Rng& r, float normal)
{
    switch (r.below(40))
    {
    case 0: return __builtin_nanf("");
    case 1: return __builtin_inff();
    case 2: return -__builtin_inff();
    case 3: return 0.0f;
    case 4: return -0.0f;
    case 5: return 1e-40f;                                      // denormal
    default: return normal;
    }
}

}  // namespace

// 0x00b63e90 with the decomp's semantics (src/unmapped/bstpersistentlist.cpp); edx is written only when there are
// cached nodes, so a caller that relies on the edx it had (as the hook's register reproduction must) is tested
void f_00b63e90(FnvCpu& s)
{
    const uint32_t list = s.ecx;
    uint32_t cur = M32(list + 0xc);
    while (cur)
    {
        const uint32_t node = cur;
        cur = M32(node);
        M32(node + 4) = 0;
        M32(node) = M32(kPoolHead);
        M32(kPoolHead) = node;
        M32(kPoolCount) += 1;
        s.edx = node ^ 0x1234u;
    }
    const uint32_t p = M32(list + 8);
    M32(list + 0xc) = 0;
    if (p) M32(p) = 0;
    s.eax = p;
    s.ecx = list + 0x40000u;
    s.esp += 4;
}

FnvFn harness_lookup(uint32_t addr) { return addr == 0x00b98b20u ? f_00b98b20 : nullptr; }

namespace {

struct Case
{
    uint32_t renderer, camera, lists[2];
    std::vector<uint32_t> passes;
};

float nudge(Rng& r, float f)
{
    uint32_t u;
    memcpy(&u, &f, 4);
    if ((u & 0x7f800000u) == 0x7f800000u) return f;             // inf/NaN stay
    u += (int32_t)r.below(7) - 3;                              // -3..+3 ulp
    memcpy(&f, &u, 4);
    return f;
}

// a bound whose depth is within a few ulp of another's: an order that depends on the last bit of each rounding
uint32_t near_twin(Rng& r, uint32_t src)
{
    const uint32_t b = alloc(16);
    for (int k = 0; k < 4; ++k) MF(b + 4 * k) = MF(src + 4 * k);
    const int k = (int)r.below(4);
    MF(b + 4 * k) = nudge(r, MF(b + 4 * k));
    if (r.below(2)) { const int k2 = (int)r.below(4); MF(b + 4 * k2) = nudge(r, MF(b + 4 * k2)); }
    return b;
}

uint32_t make_bound(Rng& r, std::vector<uint32_t>& bounds)
{
    if (!bounds.empty() && r.below(8) == 0) return bounds[r.below((uint32_t)bounds.size())];   // shared: equal depths
    if (!bounds.empty() && r.below(3) == 0)
    {
        bounds.push_back(near_twin(r, bounds[r.below((uint32_t)bounds.size())]));
        return bounds.back();
    }
    const uint32_t b = alloc(16);
    const float scale = r.below(4) == 0 ? 1e6f : 1000.0f;
    for (int k = 0; k < 3; ++k) MF(b + 4 * k) = special(r, r.uni(-scale, scale));
    MF(b + 12) = special(r, r.uni(0.0f, 60.0f));
    if (r.below(10) == 0 && !bounds.empty())                  // same center, other radius
        for (int k = 0; k < 3; ++k) MF(b + 4 * k) = MF(bounds.back() + 4 * k);
    bounds.push_back(b);
    return b;
}

Case build(Rng& r, uint32_t n0, uint32_t n1)
{
    memset(arena(), 0, kSize);
    g_heap = kHeap;
    Case c;
    std::vector<uint32_t> bounds;
    for (int k = 0; k < 3; ++k) MF(bs::kDefaultBound + 4 * k) = r.uni(-100.0f, 100.0f);
    MF(bs::kDefaultBound + 12) = r.uni(0.0f, 10.0f);
    M32(kPoolHead) = 0x01234560u;
    M32(kPoolCount) = r.below(50);
    c.renderer = alloc(0x80);
    c.camera = alloc(0x90);
    float d[3] = {r.uni(-1, 1), r.uni(-1, 1), r.uni(-1, 1)};
    if (r.below(30) == 0) d[r.below(3)] = __builtin_nanf("");
    MF(c.camera + bs::off::kCamDirX) = d[0];
    MF(c.camera + bs::off::kCamDirY) = d[1];
    MF(c.camera + bs::off::kCamDirZ) = d[2];
    const uint32_t ns[2] = {n0, n1};
    for (int L = 0; L < 2; ++L)
    {
        const uint32_t group = alloc(0x20);
        M32(c.renderer + (L ? bs::off::kRendererAlphaGroup1 : bs::off::kRendererAlphaGroup0)) = group;
        const uint32_t list = group + bs::off::kGroupList;
        c.lists[L] = list;
        M32(list) = 0x0107a1b0u;                                // a vtable-like word, untouched
        std::vector<uint32_t> nodes(ns[L]);
        for (uint32_t& n : nodes) n = alloc(12);
        for (uint32_t i = ns[L]; i > 1; --i) std::swap(nodes[i - 1], nodes[r.below(i)]);   // memory order != list order
        uint32_t prev = 0;
        for (uint32_t n : nodes)
        {
            const uint32_t pass = alloc(8);
            const uint32_t geom = alloc(0x30);
            M32(pass) = geom;
            M32(pass + 4) = r.next();
            M32(geom + bs::off::kGeomWorldBound) = r.below(10) == 0 ? 0 : make_bound(r, bounds);
            M32(n + bs::off::kNodeElem) = pass;
            M32(n + bs::off::kNodePrev) = prev;
            if (prev) M32(prev + bs::off::kNodeNext) = n;
            else M32(list + bs::off::kListHead) = n;
            prev = n;
            c.passes.push_back(pass);
        }
        M32(list + bs::off::kListTail) = prev;
        if (prev) M32(prev + bs::off::kNodeNext) = r.below(4) == 0 ? 0x0badf00du : 0;   // stale: the pool call clears it
        uint32_t cache = 0;
        for (uint32_t k = r.below(4) == 0 ? 1 + r.below(3) : 0; k; --k)
        {
            const uint32_t n = alloc(12);
            M32(n) = cache;
            M32(n + 4) = r.next();
            cache = n;
        }
        M32(list + bs::off::kListCache) = cache;
    }
    return c;
}

FnvCpu* g_cpu_a = new FnvCpu();
FnvCpu* g_cpu_b = new FnvCpu();

void entry_state(FnvCpu& s, Rng& r, const Case& c, uint32_t closest)
{
    memset(&s, 0, sizeof s);
    s.eax = r.next(); s.ecx = c.renderer; s.edx = r.next(); s.ebx = r.next();
    s.ebp = r.next(); s.esi = r.next(); s.edi = r.next();
    s.esp = kStackTop - 0x200;
    M32(s.esp) = 0x00b6a0c4u;                                   // a return address
    M32(s.esp + 4) = c.camera;
    M32(s.esp + 8) = (r.next() & 0xffffff00u) | closest;        // only the low byte is the argument
}

int g_bad = 0;

bool same_regs(const FnvCpu& a, const FnvCpu& b)
{
    return a.eax == b.eax && a.ecx == b.ecx && a.edx == b.edx && a.ebx == b.ebx && a.esp == b.esp && a.ebp == b.ebp &&
           a.esi == b.esi && a.edi == b.edi && a.depth == b.depth;
}

// one SortAlphaPasses call, native and lifted, on the same state
void run_case(Rng& r, uint32_t n0, uint32_t n1, uint32_t idx)
{
    const Case c = build(r, n0, n1);
    const uint32_t closest = r.below(2);
    entry_state(*g_cpu_a, r, c, closest);
    const uint32_t esp0 = g_cpu_a->esp;
    *g_cpu_b = *g_cpu_a;
    std::vector<uint8_t> before(arena(), arena() + kSize);
    f_00b99a10(*g_cpu_a);
    std::vector<uint8_t> native(arena(), arena() + kSize);
    memcpy(arena(), before.data(), kSize);
    fo_00b99a10(*g_cpu_b);
    // the dead stack below the entry esp holds each side's scratch (return addresses, the original's locals)
    const uint32_t dead_lo = kStackLo - kLo, dead_hi = esp0 - kLo;
    uint32_t first = ~0u;
    for (uint32_t i = 0; i < kSize; ++i)
        if (native[i] != arena()[i] && !(i >= dead_lo && i < dead_hi)) { first = i; break; }
    const bool regs = same_regs(*g_cpu_a, *g_cpu_b);
    if (first != ~0u || !regs)
    {
        if (++g_bad <= 10)
            fprintf(stderr, "MISMATCH case %u (lists %u, %u, closest %u): %s%08x; eax %08x/%08x ecx %08x/%08x "
                    "edx %08x/%08x esp %08x/%08x\n", idx, n0, n1, closest, first == ~0u ? "memory equal " : "memory at ",
                    first == ~0u ? 0 : kLo + first, g_cpu_a->eax, g_cpu_b->eax, g_cpu_a->ecx, g_cpu_b->ecx,
                    g_cpu_a->edx, g_cpu_b->edx, g_cpu_a->esp, g_cpu_b->esp);
    }
}

// the comparator alone: 0x00b98b20 vs depth_key + compare_depths
int g_cmp_bad = 0;
void run_pairs(Rng& r, uint32_t pairs)
{
    const Case c = build(r, 64, 0);
    const fnvg::Mem m{(uintptr_t)FNV_G(0)};
    const bs::Camera cam = bs::read_camera(m, c.camera);
    FnvCpu& s = *g_cpu_a;
    for (uint32_t i = 0; i < pairs; ++i)
    {
        const uint32_t closest = r.below(2);
        M8(bs::kSortClosest) = (uint8_t)closest;
        M32(bs::kSortCamera) = c.camera;
        const uint32_t pa = c.passes[r.below(64)];
        uint32_t pb = i % 7 == 0 ? pa : c.passes[r.below(64)];
        if (i % 2 == 1)                                         // B: a near twin of A (a fresh pass and geometry)
        {
            uint32_t ba = M32(M32(pa) + bs::off::kGeomWorldBound);
            if (!ba) ba = bs::kDefaultBound;
            pb = alloc(8);
            const uint32_t geom = alloc(0x30);
            M32(pb) = geom;
            M32(geom + bs::off::kGeomWorldBound) = near_twin(r, ba);
        }
        // the comparator takes pointers to the node elements: put the two pass pointers in stack slots
        memset(&s, 0, sizeof s);
        s.esp = kStackTop - 0x100;
        const uint32_t slot = kStackTop - 0x40;
        M32(slot) = pa;
        M32(slot + 4) = pb;
        M32(s.esp) = 0x00b996bbu;
        M32(s.esp + 4) = slot;
        M32(s.esp + 8) = slot + 4;
        f_00b98b20(s);
        const int want = (int)s.eax;
        const int got = bs::compare_depths(bs::depth_key(m, pa, cam, closest), bs::depth_key(m, pb, cam, closest));
        if (want != got && ++g_cmp_bad <= 10)
            fprintf(stderr, "MISMATCH comparator pair %u (closest %u): lifted %d native %d\n", i, closest, want, got);
    }
}

// --bench: time one call of each side on fresh lists of a given length (not a test; numbers for docs/PORT_PLAN.md)
double time_call(void (*fn)(FnvCpu&), Rng& r, uint32_t n)
{
    const Case c = build(r, n, n);
    entry_state(*g_cpu_a, r, c, r.below(2));
    const auto t0 = std::chrono::steady_clock::now();
    fn(*g_cpu_a);
    return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
}
void bench()
{
    static const uint32_t ns[] = {16, 64, 256, 1024};
    for (uint32_t n : ns)
    {
        double tl = 0, tn = 0;
        const int reps = 300;
        Rng r1, r2;                                     // the same lists for both sides
        for (int k = 0; k < reps; ++k) tl += time_call(fo_00b99a10, r1, n);
        for (int k = 0; k < reps; ++k) tn += time_call(f_00b99a10, r2, n);
        printf("bench: 2 lists x %4u passes: lifted %8.2f us, native %8.2f us per call (%.1fx)\n", n, tl / reps,
               tn / reps, tl / tn);
    }
}

}  // namespace

int main(int argc, char** argv)
{
    fnv_gb = (uintptr_t)arena() - kLo;
    if (argc > 1 && !strcmp(argv[1], "--bench"))
    {
        bench();
        return 0;
    }
    const bool check = getenv("FNV_NATIVE_CHECK") && *getenv("FNV_NATIVE_CHECK") == '1';
    Rng r;
    run_pairs(r, 20000);
    static const uint32_t sizes[] = {0, 1, 2, 3, 4, 5, 7, 8, 9, 16, 17, 31, 33, 64, 100, 255, 256, 257, 511, 512, 700, 1500};
    const uint32_t ns = sizeof sizes / sizeof sizes[0];
    uint32_t cases = 0, nodes = 0;
    for (uint32_t i = 0; i < ns; ++i)
        for (uint32_t j = 0; j < ns; j += 3)
        {
            run_case(r, sizes[i], sizes[j], cases++);
            nodes += sizes[i] + sizes[j];
        }
    for (uint32_t k = 0; k < 1500; ++k)
    {
        const uint32_t a = r.below(4) == 0 ? r.below(1200) : r.below(40), b = r.below(3) == 0 ? 0 : r.below(60);
        run_case(r, a, b, cases++);
        nodes += a + b;
    }
    printf("bsbatch_sort lifted oracle%s: comparator %u pairs, %d differ; SortAlphaPasses %u calls (%u nodes), %d differ; "
           "hook check-mode mismatches %d\n", check ? " (FNV_NATIVE_CHECK=1)" : "", 20000u, g_cmp_bad, cases, nodes, g_bad,
           g_log_mismatches.load());
    (void)argc; (void)argv;
    return g_bad || g_cmp_bad || g_log_mismatches.load() ? 1 : 0;
}
