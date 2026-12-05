// Driver for tools/guestoracle.py: one guest arena, the recomp's lifted original and the generated guest-layout
// native function(s) run on the same bytes, per vector, compared byte for byte.
//
// The program that includes this defines (generated):
//   kRegions[]      the objects the function receives (this, pointer/reference parameters): size and typed leaves
//   kArgs[]         the parameters as the MSVC ABI passes them (stack slots)
//   kConv           0 cdecl (caller pops), 1 callee pops (thiscall, stdcall)
//   kMethod         this in ecx
//   kRet            0 void, 1 integer in eax (kRetSize bytes) / edx:eax, 2 x87 ST(0)
//   kNative[]       the native adapters (index 0 the candidate, 1.. its mutants)
//   lifted_entry    the lifted original
// Arena: the exe's .rdata read-only at its address, the stack at 0x30100000, one guarded mapping per region at
// 0x20000000.., and a 64 KB pool at 0x28000000 that every pointer leaf points into (so a leaf that reads through a
// pointer field reads the same mapped bytes on both sides). Everything else faults; a fault ends the run of that
// side for that vector (siglongjmp) and is part of the outcome that must agree.
#include "fnv_recomp.h"

#include <math.h>
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/time.h>

#include "lifted_harness.h"

FnvFn harness_lookup(uint32_t) { return nullptr; }

struct Leaf
{
    uint32_t off;
    uint8_t size;
    char kind;      // f float, i integer, b bool, p pointer
};
struct Region
{
    uint32_t size;
    const Leaf* leaves;
    uint32_t n;
};
struct Arg
{
    char kind;      // f float, d double, i integer, b bool, q 64-bit integer, r region address
    uint8_t size;   // bytes of the value (stack slot 4 or 8)
    uint8_t region; // for r
};

// the values the lifted code compares with (tools/guestoracle.py: its .rdata constants, cmp/test immediates)
extern const uint32_t kDictF[], kNumDictF, kDictI[], kNumDictI;
extern const char kArgReg[];   // per argument: 's' stack, or 'c'/'d'/'a' for ecx/edx/eax

namespace gd {

constexpr uint32_t kTop = 0x30100000u, kStackSize = 0x100000u;
// the whole 4 GB guest window (plus slack for an access straddling its end) is reserved, so any wild 32-bit pointer
// faults identically on both sides instead of reaching host memory past the arena
constexpr uint64_t kArenaSize = 0x100010000ull;
constexpr uint32_t kRegionBase = 0x20000000u, kPool = 0x28000000u, kPoolSize = 0x10000u;
uint8_t* g_arena;
sigjmp_buf g_jmp;
volatile int g_in_run;

struct Rng
{
    uint64_t s;
    uint32_t next() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return (uint32_t)(s >> 11); }
    uint32_t below(uint32_t n) { return next() % n; }
};

const uint32_t kNans[] = {0x7fc12345u, 0xffd34567u, 0x7f812345u /* signalling */, 0x7fc00000u, 0xffc00000u};

float tame_f(Rng& r)
{
    switch (r.below(8))
    {
    case 0: return (float)((int)r.below(17) - 8);                       // small integers, exact products
    case 1: return (float)((int)r.below(2001) - 1000) / 64.0f;
    case 2: return 0.0f;
    case 3: return 1.0f;
    default:
    {
        const float m = (float)(r.next() & 0xffffff) / (float)0x1000000;  // [0, 1)
        const float e = ldexpf(1.0f, (int)r.below(16) - 8);
        return (r.below(2) ? -1.0f : 1.0f) * m * e * 4.0f;
    }
    }
}
// random bits never form an address in the stack mapping: the stack's contents depend on the poisoned registers, so
// a wild pointer into it would make the outcome poison-dependent (a false 'reads what its ABI does not pass')
inline uint32_t off_stack(uint32_t w) { return (w - (kTop - kStackSize)) < kStackSize + 0x1000u ? w ^ 0x40000000u : w; }

uint32_t adv_f(Rng& r)
{
    float f;
    switch (r.below(12))
    {
    case 0: return kNans[r.below(5)];
    case 1: return 0x7f800000u;
    case 2: return 0xff800000u;
    case 3: return 0x00000001u + r.below(0x7fffff);                        // denormal
    case 4: return 0x80000000u;                                            // -0
    case 5: return 0x7f7fffffu - r.below(0x100000);                        // huge
    case 6: return off_stack(r.next() | (r.below(2) << 31));               // any bits
    default: f = tame_f(r); uint32_t w; memcpy(&w, &f, 4); return w;
    }
}
uint32_t gen_int(Rng& r)
{
    switch (r.below(8))
    {
    case 7: return r.below(8) | (r.below(8) << 16);                        // two small u16 fields in one word (count | capacity)
    case 0: return 0;
    case 1: return r.below(4);
    case 6: return r.below(32);                                            // enum / kind / small index values
    case 2: return r.below(256);
    case 3: return 0xffffffffu - r.below(4);
    default: return off_stack(r.next() ^ (r.next() << 21));
    }
}
// a pointer leaf: null, near a received object, one of 8 hot addresses (so two pointers are often equal: identity compares get both
// outcomes), or anywhere in the pool
int g_max_detail = 8;
uint32_t g_regarg[8][2], g_nreg;   // register arguments of this vector: (register letter, value)      // D lines printed for variant 0 (GD_DETAIL overrides)
uint32_t g_obj_addr[16];   // the regions' guest addresses (set by guest_main once placed)
uint32_t g_n_obj;
uint32_t gen_ptr(Rng& r)
{
    const uint32_t k = r.below(16);
    if (k == 0) return 0u;
    // a pointer to (just below) one of the objects the function received, so a field pointer or address computed
    // from pool data can equal a parameter or this (identity compares, aliasing)
    if (k <= 2 && g_n_obj) return g_obj_addr[r.below(g_n_obj)] - 4u * r.below(17);
    if (k < 8) return kPool + 0x400u + r.below(8) * 0x1000u;
    return kPool + 0x400u + (r.below(kPoolSize - 0x1000u) & ~15u);
}

extern uint32_t g_reg_addr[];   // guest_main.h: each region object's guest address
void fill_leaf(uint8_t* p, const Leaf& l, Rng& r, bool tame)
{
    // 'A'+N: the address of region N (an aux object, hint aux=): a pointer chain that must reach typed data
    if (l.kind >= 'A' && l.kind <= 'Z') { const uint32_t v = g_reg_addr[l.kind - 'A']; memcpy(p, &v, l.size < 4 ? l.size : 4); return; }
    // 'y': a word of four byte fields (flags, enums, small counts packed together): four small bytes, the dictionary's
    // compare immediates in a byte now and then
    if (l.kind == 'y')
    {
        for (uint32_t k = 0; k < l.size; ++k)
            p[k] = (uint8_t)(kNumDictI && r.below(4) == 0 ? kDictI[r.below(kNumDictI)] : r.below(r.below(2) ? 8 : 256));
        return;
    }
    if (l.kind == 'f' && l.size == 4 && kNumDictF && r.below(5) == 0) { memcpy(p, &kDictF[r.below(kNumDictF)], 4); return; }
    if (l.kind == 'f' && l.size == 8 && kNumDictF && r.below(5) == 0)
    { float f; memcpy(&f, &kDictF[r.below(kNumDictF)], 4); const double d = f; memcpy(p, &d, 8); return; }
    if ((l.kind == 'i' || l.kind == 'b') && kNumDictI && r.below(5) == 0)
    { const uint32_t v = kDictI[r.below(kNumDictI)]; memcpy(p, &v, l.size > 4 ? 4 : l.size); if (l.size == 8) memset(p + 4, 0, 4); return; }
    if (l.kind == 'f' && l.size == 4)
    {
        uint32_t w;
        if (tame) { float f = tame_f(r); memcpy(&w, &f, 4); } else w = adv_f(r);
        memcpy(p, &w, 4);
    }
    else if (l.kind == 'f' && l.size == 8)
    {
        double d;
        if (tame) d = (double)tame_f(r) + (double)tame_f(r) / 4096.0;
        else
        {
            const uint32_t w = adv_f(r);
            float f;
            memcpy(&f, &w, 4);
            d = (double)f;
            if (w == 0x7f812345u) { uint64_t q = 0x7ff4000000012345ull; memcpy(&d, &q, 8); }
        }
        memcpy(p, &d, 8);
    }
    // a pointer leaf is now and then arbitrary bits: the decomp's types are not always the exe's (a 'pointer' word may
    // hold flags), and pool pointers always have the same high bytes; a dereference of such a value faults on both sides
    else if (l.kind == 'p') { uint32_t v = r.below(8) == 0 ? off_stack(gen_int(r)) : gen_ptr(r); memcpy(p, &v, 4); }
    else if (l.kind == 'b') { uint8_t v = tame ? (uint8_t)r.below(2) : (uint8_t)(r.below(4) ? r.below(2) : r.next()); *p = v; }
    else { uint32_t v = gen_int(r); memcpy(p, &v, l.size > 4 ? 4 : l.size); if (l.size == 8) { v = r.below(3) ? 0 : r.next(); memcpy(p + 4, &v, 4); } }
}

uint32_t g_fault_addr;      // the guest address of the last memory fault (for one-sided-fault detail)
void on_fault(int sig, siginfo_t* si, void*)
{
    if (g_in_run)
    {
        g_fault_addr = (sig == SIGSEGV || sig == SIGBUS) && si ? (uint32_t)((uintptr_t)si->si_addr - (uintptr_t)g_arena) : 0u;
        g_in_run = 0;
        siglongjmp(g_jmp, sig);
    }
    _exit(99);
}

uint8_t* G(uint32_t a) { return g_arena + a; }

}  // namespace gd
