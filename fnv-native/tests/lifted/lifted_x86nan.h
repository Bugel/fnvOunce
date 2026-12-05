// x86-exact NaN semantics for the lifted reference (user decision of 2026-11-29, "option B").
//
// The recomp's fnv_lift_ops.h computes SSE lanes and x87 arithmetic as plain C (`a[i] = a[i] * b[i]`, host double for
// x87). C leaves the choice between two NaN operands (and the sign of a NaN an invalid operation creates) to the
// compiler and the host, so the lifted reference's NaN results were a g++ artifact, not the exe's behaviour. This header
// is included by tools/guestoracle.py into every lifted_bodies.cpp right after fnv_recomp.h; it replaces SSEF by an
// x86-exact version (a macro, so the recomp's header stays untouched) and gives the x87 binary operations, which
// guestoracle rewrites into X87_ADD/SUB/MUL/DIV calls, the x87 FPU's rule.
//
// Rules (Intel SDM vol. 1, 4.8.3.5 and table 4-7; SSE: 11.5.2.2 / table 11-1):
//   SSE  addps/subps/mulps/divps (and ss): a NaN in the destination (first) operand wins, quieted; else a NaN in the
//        source wins, quieted; an invalid operation on non-NaN inputs (inf-inf, 0*inf, 0/0, inf/inf) gives the default
//        NaN 0xffc00000. minps/maxps keep the recomp's model (the source operand on any NaN, as the hardware does).
//   x87  fadd/fsub/fmul/fdiv (every form): two NaN operands give the one with the larger significand, quieted (equal
//        significands: the destination operand, an assumption, flagged in PORT notes); one NaN operand gives it,
//        quieted; an invalid operation gives the default NaN (negative quiet, 0xfff8000000000000 in double, which rounds
//        to 0xffc00000 at fstp dword). The recomp holds x87 values as doubles, not 80-bit; a float NaN loaded by fld is
//        already quiet (the conversion quiets it), as on the hardware with the invalid exception masked.
#pragma once
#include <stdint.h>
#include <string.h>
#include <limits.h>

namespace lx86 {

inline uint32_t fbits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
inline float fof(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
inline uint64_t dbits(double d) { uint64_t u; memcpy(&u, &d, 8); return u; }
inline double dof(uint64_t u) { double d; memcpy(&d, &u, 8); return d; }
inline bool fnan(float f) { return (fbits(f) & 0x7fffffffu) > 0x7f800000u; }
inline bool dnan(double d) { return (dbits(d) & 0x7fffffffffffffffull) > 0x7ff0000000000000ull; }

// one SSE lane, d = d op s
inline float sse_lane(float a, float b, int op)
{
    if (fnan(a)) return fof(fbits(a) | 0x00400000u);
    if (fnan(b)) return fof(fbits(b) | 0x00400000u);
    float r;
    switch (op)
    {
    case 0: r = a + b; break;
    case 1: r = a - b; break;
    case 2: r = a * b; break;
    default: r = a / b; break;
    }
    return fnan(r) ? fof(0xffc00000u) : r;
}

// the x87 rule for one binary operation whose C operands are (a, b): a is the destination when the listing's form
// writes into the first operand (fadd st, st(i); faddp st(i), st writes st(i) = the C left operand); the selection is
// symmetric except for equal significands, where the left operand (the destination in the recomp's text) is taken
inline double x87_pick(double a, double b)
{
    const bool na = dnan(a), nb = dnan(b);
    if (na && nb)
    {
        const uint64_t sa = dbits(a) & 0x000fffffffffffffull, sb = dbits(b) & 0x000fffffffffffffull;
        return dof((sb > sa ? dbits(b) : dbits(a)) | 0x0008000000000000ull);
    }
    return dof((na ? dbits(a) : dbits(b)) | 0x0008000000000000ull);
}
inline double x87_fix(double r) { return dnan(r) ? dof(0xfff8000000000000ull) : r; }
inline double X87_ADD(double a, double b) { return dnan(a) || dnan(b) ? x87_pick(a, b) : x87_fix(a + b); }
inline double X87_SUB(double a, double b) { return dnan(a) || dnan(b) ? x87_pick(a, b) : x87_fix(a - b); }
inline double X87_MUL(double a, double b) { return dnan(a) || dnan(b) ? x87_pick(a, b) : x87_fix(a * b); }
inline double X87_DIV(double a, double b) { return dnan(a) || dnan(b) ? x87_pick(a, b) : x87_fix(a / b); }

}  // namespace lx86

// packed/scalar float op on n lanes, d = d op src, x86-exact NaN choice (replaces fnv_lift_ops.h's SSEF)
inline void SSEF_x86(uint8_t* d, const uint8_t* src, int n, int op)
{
    float a[4], b[4];
    memcpy(a, d, 16);
    memcpy(b, src, n * 4);
    for (int i = 0; i < n; ++i)
    {
        switch (op)
        {
        case FOP_ADD: a[i] = lx86::sse_lane(a[i], b[i], 0); break;
        case FOP_SUB: a[i] = lx86::sse_lane(a[i], b[i], 1); break;
        case FOP_MUL: a[i] = lx86::sse_lane(a[i], b[i], 2); break;
        case FOP_DIV: a[i] = lx86::sse_lane(a[i], b[i], 3); break;
        case FOP_MIN: a[i] = a[i] < b[i] ? a[i] : b[i]; break;
        default: a[i] = a[i] > b[i] ? a[i] : b[i]; break;
        }
    }
    memcpy(d, a, 16);
}
// x87 control word (the recomp's text stores the constant 0x027f for fnstcw and drops fldcw): modelled here so fistp
// honours the rounding control the exe sets (MSVC's float-to-int truncation does `or ax, 0xc00; fldcw; fistp`).
// guestoracle resets it to the MSVC default 0x027f at the entry of the function under test.
namespace lx86 {
inline uint16_t& cw() { static uint16_t v = 0x027fu; return v; }
inline double rc_round(double x)
{
    switch ((cw() >> 10) & 3)
    {
    case 0: return __builtin_rint(x);      // to nearest even (the host's default mode)
    case 1: return __builtin_floor(x);
    case 2: return __builtin_ceil(x);
    default: return __builtin_trunc(x);
    }
}
// fistp: NaN, infinity or out of range gives the integer indefinite (the most negative value), as the hardware does
inline int32_t fist32(double x)
{
    if (dnan(x)) return INT32_MIN;
    const double r = rc_round(x);
    return (r >= 2147483648.0 || r < -2147483648.0) ? INT32_MIN : (int32_t)r;
}
inline int64_t fist64(double x)
{
    if (dnan(x)) return INT64_MIN;
    const double r = rc_round(x);
    return (r >= 9223372036854775808.0 || r < -9223372036854775808.0) ? INT64_MIN : (int64_t)r;
}
}  // namespace lx86

// fld dword/qword of a signalling NaN quiets it (invalid exception masked), as every x87 load does; the recomp's
// `x87_N = (MF(...))` is a plain C conversion that g++ may fold away, so guestoracle wraps those loads in fldq()
namespace lx86 {
inline double fldq(double d) { return dnan(d) ? dof(dbits(d) | 0x0008000000000000ull) : d; }
}  // namespace lx86

#define SSEF SSEF_x86
using lx86::X87_ADD;
using lx86::X87_SUB;
using lx86::X87_MUL;
using lx86::X87_DIV;
