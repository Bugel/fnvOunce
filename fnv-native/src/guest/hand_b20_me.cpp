// Guest-layout hand-port batch 20 (Claude's set) — a vec3 add, a float comparator, and B4230Point3::FastSqrt.
// Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch20.md. x87 in host double, rf() at each fstp dword.
// -ffp-contract=off.
#include "fnvg/guest.h"
#include <string.h>

namespace fnvg::hand {

using fnvg::rf;

// x87 x86-EXACT NaN rule (option B, 2026-11-29) — mirrors tests/lifted/lifted_x86nan.h X87_ADD/X87_MUL, the live oracle
// reference. Two NaN operands: the one with the LARGER significand wins, quieted; equal significand -> the destination
// (left/first) operand. One NaN: that one, quieted. An invalid op on non-NaN inputs -> the x87 default -qNaN
// 0xfff8000000000000 (which rf()/fstp dword turns into 0xffc00000). The rule is SYMMETRIC except on ties, so the only
// place operand order matters is a significand tie -> pass the recomp's C left operand (the destination) first.
static inline bool   fs_dnan(double d){ uint64_t u; memcpy(&u,&d,8); return (u & 0x7fffffffffffffffull) > 0x7ff0000000000000ull; }
static inline double fs_pick(double a, double b){
    uint64_t ba, bv; memcpy(&ba,&a,8); memcpy(&bv,&b,8);
    const bool na = fs_dnan(a), nb = fs_dnan(b);
    uint64_t w;
    if (na && nb) {
        const uint64_t sa = ba & 0x000fffffffffffffull, sb = bv & 0x000fffffffffffffull;
        w = (sb > sa ? bv : ba) | 0x0008000000000000ull;        // larger significand; tie -> a (dest/left)
    } else {
        w = (na ? ba : bv) | 0x0008000000000000ull;
    }
    double r; memcpy(&r,&w,8); return r;
}
static inline double fs_fix(double r){ if (fs_dnan(r)){ uint64_t w=0xfff8000000000000ull; double d; memcpy(&d,&w,8); return d; } return r; }
static inline double fs_mul(double a, double b){ return (fs_dnan(a)||fs_dnan(b)) ? fs_pick(a,b) : fs_fix(a*b); }
static inline double fs_add(double a, double b){ return (fs_dnan(a)||fs_dnan(b)) ? fs_pick(a,b) : fs_fix(a+b); }

// @fnv 0x00b2a1c0  NiPoint3::AddComponents(const NiPoint3& other) -> gaddr(this). __thiscall. x87. this={x@0,y@4,z@8}. ret 0x4.
// Per component (x,y,z in order): this[off] = rf(this[off] + other[off]) — fld this; fadd other; fstp this (round). return this.
fnvg::gaddr NiPoint3_AddComponents_00b2a1c0(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr other) {
    m.st<float>(self + 0x0u, rf((double)m.f32(self + 0x0u) + (double)m.f32(other + 0x0u)));
    m.st<float>(self + 0x4u, rf((double)m.f32(self + 0x4u) + (double)m.f32(other + 0x4u)));
    m.st<float>(self + 0x8u, rf((double)m.f32(self + 0x8u) + (double)m.f32(other + 0x8u)));
    return self;
}

// @fnv 0x00b5aa70 ret=int args=r0x40:i,r0x40:i  CompareFloatAtOffsetC(int* pLeft, int* pRight) -> int. __cdecl. x87.
// x = *(float*)(*pLeft + 0xc); y = *(float*)(*pRight + 0xc). if (x>y) return -1; if (x<y) return 1; return 0.
// (fcom/fcompp decoded: NaN -> 0, matching C '>'/'<' both false.) FLAG: pLeft/pRight are double-indirection — offset 0
// of each param region is a pointer leaf (16-leaf metadata) that must resolve to a struct with a float at +0xc.
int32_t CompareFloatAtOffsetC_00b5aa70(fnvg::Mem m, fnvg::gaddr pLeft, fnvg::gaddr pRight) {
    const float x = m.f32(m.u32(pLeft) + 0xcu);     // *(float*)(pLeft[0] + 0xc)
    const float y = m.f32(m.u32(pRight) + 0xcu);    // *(float*)(pRight[0] + 0xc)
    if (x > y) return -1;
    if (x < y) return 1;
    return 0;
}

// @fnv 0x00b14230 ret=x87  B4230Point3::FastSqrt() const -> float (ST0). __thiscall. x87. this={x@0,y@4,z@8}.
// fSqrLength = rf(z*z + (y*y + x*x)) (x87 double, round at fstp dword). iSqrtBits = (bits(fSqrLength) >> 1 [SAR signed])
// + 0x1fc00000. return reinterpret_float(iSqrtBits). Direct-sqrt bit-trick — transcribed EXACTLY, NOT sqrtf.
float B4230Point3_FastSqrt_00b14230(fnvg::Mem m, fnvg::gaddr self) {
    const double x = (double)m.f32(self + 0x0u), y = (double)m.f32(self + 0x4u), z = (double)m.f32(self + 0x8u);
    // When >=2 of x,y,z are NaN with different payloads, the bit-trick (sar/add on bits(fSqrLength)) makes the propagated
    // NaN payload the EXACT output, so it must match the x87 reference's NaN selection (larger significand). Under option B
    // the x87 rule is symmetric except on ties, so order only matters for a significand tie — use the recomp's source
    // order (dest = the C left operand). fSqrLength = z*z + (y*y + x*x).
    const double zz = fs_mul(z, z);          // x87_0 = z*z
    const double yy = fs_mul(y, y);          // x87_1 = y*y
    const double xx = fs_mul(x, x);          // x87_2 = x*x
    const double s1 = fs_add(yy, xx);        // y*y + x*x  (faddp; recomp dest = yy)
    const double s2 = fs_add(zz, s1);        // z*z + (y*y+x*x)  (faddp; recomp dest = zz)
    const float fSqrLength = rf(s2);         // fstp dword — round (NaN keeps top payload + sign)
    uint32_t bits; memcpy(&bits, &fSqrLength, 4);
    const int32_t iSqrtBits = ((int32_t)bits >> 1) + 0x1fc00000;    // sar eax (arithmetic); add eax,0x1fc00000
    float r; uint32_t ir = (uint32_t)iSqrtBits; memcpy(&r, &ir, 4);
    return r;
}

}  // namespace fnvg::hand
