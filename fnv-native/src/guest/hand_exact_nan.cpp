// Hand ports of codegen CONSUMERS that need EXACT x86 NaN handling (option B) — their NaN sign/payload is observed by a
// caller (bit-inspect, sign-mask, ray cast), so a floats= caveat is not enough. Ground truth = lifted f_XXXXXXXX +
// symx87 in the per-target notes. x87 in host double, rf() at each fstp dword; -ffp-contract=off. NaN rules match
// tests/lifted/lifted_x86nan.h: x87 = larger-significand of two NaNs (tie -> dest/left), one NaN -> it quieted, invalid
// op -> default -qNaN 0xfff8... (rf -> 0xffc00000); SSE = dest(first)-operand NaN quieted, invalid -> 0xffc00000.
#include "fnvg/guest.h"
#include <math.h>
#include <string.h>

namespace fnvg::hand {

using fnvg::rf;

// x87 x86-exact binary op (larger significand of two NaNs, tie -> dest/left; one NaN -> it; invalid -> 0xfff8...).
static inline bool   xn_dnan(double d){ uint64_t u; memcpy(&u,&d,8); return (u & 0x7fffffffffffffffull) > 0x7ff0000000000000ull; }
static inline double xn_x87pick(double a, double b){
    uint64_t ba, bv; memcpy(&ba,&a,8); memcpy(&bv,&b,8);
    const bool na = xn_dnan(a), nb = xn_dnan(b);
    uint64_t w = (na && nb) ? (((bv & 0x000fffffffffffffull) > (ba & 0x000fffffffffffffull)) ? bv : ba)
                            : (na ? ba : bv);
    w |= 0x0008000000000000ull;
    double r; memcpy(&r,&w,8); return r;
}
static inline double xn_x87fix(double r){ if (xn_dnan(r)){ uint64_t w=0xfff8000000000000ull; double d; memcpy(&d,&w,8); return d; } return r; }
static inline double xn_x87mul(double a, double b){ return (xn_dnan(a)||xn_dnan(b)) ? xn_x87pick(a,b) : xn_x87fix(a*b); }

// @fnv 0x00439180 args=f  MyPoint439180::ScaleComponents(float fScalar) -> gaddr(this). __thiscall (self=ecx). x87. ret 0x4.
// this={x@0,y@4,z@8}. Per component, in order: this[off] = rf(this[off] * fScalar) (fld this[off]; fmul fScalar; fstp —
// this[off] is the dest/first operand). CONSUMER: caller 0x009b4740 bit-inspects via NiPoint3_UnitizeVector, so the NaN
// must match the x87 larger-significand rule (xn_x87mul), not plain C. Returns this.
fnvg::gaddr MyPoint439180_ScaleComponents_00439180(fnvg::Mem m, fnvg::gaddr self, float fScalar) {
    m.st<float>(self + 0x0u, rf(xn_x87mul((double)m.f32(self + 0x0u), (double)fScalar)));
    m.st<float>(self + 0x4u, rf(xn_x87mul((double)m.f32(self + 0x4u), (double)fScalar)));
    m.st<float>(self + 0x8u, rf(xn_x87mul((double)m.f32(self + 0x8u), (double)fScalar)));
    return self;
}

}  // namespace fnvg::hand
