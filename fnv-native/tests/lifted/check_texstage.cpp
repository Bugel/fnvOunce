// Lifted-code oracle for slice 2: the hook f_00e89410 (hook/hook_texstage.cpp -> include/fnvg/texstage.h) against
// the recompiled original fo_00e89410 + f_00e89250 + f_00e892d0 + the setters f_00e88930 and f_00e910a0, extracted
// from the recomp's shards at build time.
//
// The device (IDirect3DDevice9::SetTextureStageState / SetSamplerState) is supplied here and records every call, so
// the comparison covers the exact sequence of device calls as well as every byte of the guest arena (except the dead
// stack) and eax/esp/ebx/esi/edi/ebp. ecx/edx are not compared: they are dead after this call (hook_texstage.cpp).
// A quarter of the cases give the render state a vtable whose setter is not the exe's (a subclass), recorded too, to
// test the hook's fallback to the virtual call.
#include "fnv_recomp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <chrono>
#include <vector>

#include "fnvg/texstage.h"
#include "lifted_harness.h"

void f_00e89410(FnvCpu& s);
void fo_00e89410(FnvCpu& s);
void f_00e88930(FnvCpu& s);
void f_00e910a0(FnvCpu& s);

namespace ts = fnvg::texstage;

namespace {

constexpr uint32_t kLo = 0x01100000u, kSize = 0x00400000u;
constexpr uint32_t kStackLo = 0x013f0000u, kStackTop = 0x014ff000u;
constexpr uint32_t kRS = 0x01300000u, kRSVt = 0x01310000u, kDev = 0x01320000u, kDevVt = 0x01321000u;
constexpr uint32_t kGroups = 0x01330000u;
// harness functions at addresses no exe code uses
constexpr uint32_t kFnDevTSS = 0x00fff010u, kFnDevSS = 0x00fff020u, kFnOtherTSS = 0x00fff030u,
                   kFnOtherSS = 0x00fff040u;

std::vector<uint8_t> g_arena(kSize + 64);
uint8_t* arena() { return (uint8_t*)(((uintptr_t)g_arena.data() + 63) & ~(uintptr_t)63); }

struct Rng
{
    uint64_t s = 0x9e3779b97f4a7c15ull;
    uint32_t next() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return (uint32_t)(s >> 16); }
    uint32_t below(uint32_t n) { return next() % n; }
};

std::vector<uint32_t>* g_log;
bool g_check;   // FNV_NATIVE_CHECK=1: the hook runs native and original, so its device calls come twice
void record(uint32_t what, uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    if (g_log) g_log->insert(g_log->end(), {what, a, b, c, d});
}

// IDirect3DDevice9 methods (stdcall: this, stage, type, value; ret 16)
void dev_tss(FnvCpu& s)
{
    record(1, M32(s.esp + 4), M32(s.esp + 8), M32(s.esp + 12), M32(s.esp + 16));
    s.eax = 0;
    s.ecx = 0xdead0001u;
    s.edx = 0xdead0002u;
    s.esp += 20;
}
void dev_ss(FnvCpu& s)
{
    record(2, M32(s.esp + 4), M32(s.esp + 8), M32(s.esp + 12), M32(s.esp + 16));
    s.eax = 0;
    s.esp += 20;
}
// a render-state subclass's own setters (thiscall: stage, type, value, 0; ret 16): record and leave a mark in memory
void other_tss(FnvCpu& s)
{
    record(3, s.ecx, M32(s.esp + 4), M32(s.esp + 8), M32(s.esp + 12) ^ M32(s.esp + 16));
    M32(s.ecx + 0x100) += M32(s.esp + 12) + 1;
    s.esp += 20;
}
void other_ss(FnvCpu& s)
{
    record(4, s.ecx, M32(s.esp + 4), M32(s.esp + 8), M32(s.esp + 12) ^ M32(s.esp + 16));
    M32(s.ecx + 0x104) += M32(s.esp + 12) + 7;
    s.esp += 20;
}

}  // namespace

FnvFn harness_lookup(uint32_t addr)
{
    switch (addr)
    {
    case kFnDevTSS: return dev_tss;
    case kFnDevSS: return dev_ss;
    case kFnOtherTSS: return other_tss;
    case kFnOtherSS: return other_ss;
    case ts::kSetStageStateFn: return f_00e88930;
    case ts::kSetSamplerFn: return f_00e910a0;
    }
    return nullptr;
}

namespace {

uint32_t small(Rng& r) { return r.below(8) == 0 ? r.next() : r.below(4); }   // values that often hit the cache

void build(Rng& r)
{
    memset(arena(), 0, kSize);
    M32(ts::kDeviceStageCount) = r.below(10);
    for (uint32_t i = 0; i < 8; ++i) M16(ts::kStageStateType + 2 * i) = (uint16_t)r.below(34);
    for (uint32_t i = 0; i < 5; ++i) M32(ts::kSamplerType + 4 * i) = r.below(14);
    for (uint32_t t = 0; t < 34; ++t) M16(ts::kStageSlotOf + 2 * t) = (uint16_t)(r.below(5) == 0 ? 8 + r.below(3) : r.below(8));
    for (uint32_t t = 0; t < 14; ++t) M16(ts::kSamplerSlotOf + 2 * t) = (uint16_t)(r.below(5) == 0 ? 5 + r.below(3) : r.below(5));
    M32(ts::kRenderState) = kRS;
    M32(kRS) = kRSVt;
    // a subclass's setters (in check mode only the exe's: a subclass setter run twice would change memory twice)
    M32(kRSVt + ts::off::kVSetStageState) = !g_check && r.below(4) == 0 ? kFnOtherTSS : ts::kSetStageStateFn;
    M32(kRSVt + ts::off::kVSetSampler) = !g_check && r.below(4) == 0 ? kFnOtherSS : ts::kSetSamplerFn;
    M32(kRS + ts::off::kDevice) = kDev;
    M32(kDev) = kDevVt;
    M32(kDevVt + ts::off::kDevSetTextureStageState) = kFnDevTSS;
    M32(kDevVt + ts::off::kDevSetSamplerState) = kFnDevSS;
    for (uint32_t i = 0; i < 8 * 8; ++i) M32(kRS + ts::off::kStageCache + 8 * i) = small(r);
    for (uint32_t i = 0; i < 8 * 5; ++i) M32(kRS + ts::off::kSamplerCache + 8 * i) = small(r);
}

void make_group(Rng& r, uint32_t g)
{
    static const uint8_t on[] = {0, 0, 1, 1, 2, 0xff};
    for (uint32_t i = 0; i < 8; ++i)
    {
        M8(g + ts::off::kStageOn + i) = on[r.below(6)];
        M8(g + ts::off::kStageOverrideOn + i) = r.below(3) == 0 ? on[r.below(6)] : 0;
        M32(g + ts::off::kStageValue + 4 * i) = small(r);
        M32(g + ts::off::kStageOverride + 4 * i) = small(r);
    }
    for (uint32_t i = 0; i < 5; ++i)
    {
        M8(g + ts::off::kSamplerOn + i) = on[r.below(6)];
        M8(g + ts::off::kSamplerOverrideOn + i) = r.below(3) == 0 ? on[r.below(6)] : 0;
        M32(g + ts::off::kSamplerValue + 4 * i) = small(r);
        M32(g + ts::off::kSamplerOverride + 4 * i) = small(r);
    }
}

FnvCpu* g_a = new FnvCpu();
FnvCpu* g_b = new FnvCpu();

void entry(FnvCpu& s, Rng& r, uint32_t g, uint32_t stage)
{
    memset(&s, 0, sizeof s);
    s.eax = r.next(); s.ecx = g; s.edx = r.next(); s.ebx = r.next(); s.ebp = r.next(); s.esi = r.next();
    s.edi = r.next();
    s.esp = kStackTop - 0x200;
    M32(s.esp) = 0x00e7eb32u;
    M32(s.esp + 4) = stage;
}

int g_bad = 0;

// a sequence of restores (one pass after another) on the same render state: the caches carry over
void run_sequence(Rng& r, uint32_t idx)
{
    build(r);
    const uint32_t n = 1 + r.below(12);
    for (uint32_t k = 0; k < n; ++k)
    {
        const uint32_t g = kGroups + 0x100 * r.below(8);
        if (k == 0 || r.below(2)) make_group(r, g);
        const uint32_t stage = r.below(8);
        entry(*g_a, r, g, stage);
        *g_b = *g_a;
        const uint32_t esp0 = g_a->esp;
        std::vector<uint8_t> before(arena(), arena() + kSize);
        std::vector<uint32_t> la, lb;
        g_log = &la;
        f_00e89410(*g_a);
        std::vector<uint8_t> native(arena(), arena() + kSize);
        memcpy(arena(), before.data(), kSize);
        g_log = &lb;
        fo_00e89410(*g_b);
        g_log = nullptr;
        if (g_check) { const std::vector<uint32_t> once = lb; lb.insert(lb.end(), once.begin(), once.end()); }
        const uint32_t dead_lo = kStackLo - kLo, dead_hi = esp0 - kLo;
        uint32_t first = ~0u;
        for (uint32_t i = 0; i < kSize; ++i)
            if (native[i] != arena()[i] && !(i >= dead_lo && i < dead_hi)) { first = i; break; }
        const FnvCpu &a = *g_a, &b = *g_b;
        const bool regs = a.eax == b.eax && a.esp == b.esp && a.ebx == b.ebx && a.esi == b.esi && a.edi == b.edi &&
                          a.ebp == b.ebp && a.depth == b.depth;
        if (first != ~0u || !regs || la != lb)
        {
            if (++g_bad <= 10)
                fprintf(stderr, "MISMATCH sequence %u step %u (stage %u): memory %s%08x, device calls %zu/%zu%s, "
                        "eax %08x/%08x esp %08x/%08x\n", idx, k, stage, first == ~0u ? "equal " : "differs at ",
                        first == ~0u ? 0 : kLo + first, la.size() / 5, lb.size() / 5, la == lb ? " (same)" : " (differ)",
                        a.eax, b.eax, a.esp, b.esp);
        }
        memcpy(arena(), native.data(), kSize);          // the native state carries on (equal when the step passed)
    }
}

// one timer around many calls: the same groups and stages for both sides, caches warm after the first round (in the
// game most restores find most states unchanged)
double time_side(void (*fn)(FnvCpu&))
{
    Rng r;
    build(r);
    for (uint32_t k = 0; k < 8; ++k) make_group(r, kGroups + 0x100 * k);
    std::vector<uint32_t> plan(20000);
    for (uint32_t& p : plan) p = r.below(8) << 8 | r.below(8);
    const auto t0 = std::chrono::steady_clock::now();
    for (uint32_t p : plan)
    {
        FnvCpu& s = *g_a;
        s.ecx = kGroups + 0x100 * (p >> 8);
        s.esp = kStackTop - 0x200;
        M32(s.esp + 4) = p & 0xff;
        fn(s);
    }
    return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / plan.size();
}

}  // namespace

int main(int argc, char** argv)
{
    fnv_gb = (uintptr_t)arena() - kLo;
    if (argc > 1 && !strcmp(argv[1], "--bench"))
    {
        memset(g_a, 0, sizeof *g_a);
        const double tl = time_side(fo_00e89410), tn = time_side(f_00e89410);
        printf("bench: texture-stage group restore: lifted %.3f us, native %.3f us per call (%.1fx)\n", tl, tn, tl / tn);
        return 0;
    }
    const bool check = g_check = getenv("FNV_NATIVE_CHECK") && *getenv("FNV_NATIVE_CHECK") == '1';
    Rng r;
    const uint32_t seqs = 4000;
    for (uint32_t i = 0; i < seqs; ++i) run_sequence(r, i);
    printf("texstage lifted oracle%s: %u restore sequences, %d steps differ; hook check-mode mismatches %d\n",
           check ? " (FNV_NATIVE_CHECK=1)" : "", seqs, g_bad, g_log_mismatches.load());
    return g_bad || g_log_mismatches.load() ? 1 : 0;
}
