// Guest-layout hand-port batch 22 (Claude's set) — a swizzled scale, a vec4 equality, and a length-threshold predicate.
// Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch22.md. x87 in host double, rf() at each fstp dword;
// SSE single-precision per op; consts read at runtime. -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>
#include <string.h>

namespace fnvg::hand {

using fnvg::rf;

struct V16m22 { uint32_t w[4]; };
static inline float fm22(uint32_t b){ float f; memcpy(&f,&b,4); return f; }

// @fnv 0x00b0cff0 args=r0x30:f,f  ScaleSwizzled(NiPoint3* output, float factor) -> gaddr(output). __thiscall. x87. this={x@0,y@4,z@8}. ret 0x8.
// Despite the swizzled local names the result is output = factor*this component-wise: fX=rf(factor*this.x), fY=rf(factor*this.y),
// fZ=rf(factor*this.z) computed FIRST (all 3), THEN output.x/y/z = fX/fY/fZ (compute-all-then-store; factor first in each fmul).
fnvg::gaddr ScaleSwizzled_00b0cff0(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr output, float factor) {
    const float fX = rf((double)factor * (double)m.f32(self + 0x0u));   // fld factor; fmul this.x; fstp dword
    const float fY = rf((double)factor * (double)m.f32(self + 0x4u));
    const float fZ = rf((double)factor * (double)m.f32(self + 0x8u));
    m.st<float>(output + 0x0u, fX);
    m.st<float>(output + 0x4u, fY);
    m.st<float>(output + 0x8u, fZ);
    return output;
}

// @fnv 0x00a92020 ret=u8 size=0x1c args=r0x20:f  NiVectorExtraData::IsEqual(NiObject* pObject) -> uint8_t(al). __thiscall. x87.
// if (!pObject) return 0. For the 4 m_afVector floats (self+0xc,+0x10,+0x14,+0x18): if (self[off] != pObject[off]) return 0;
// else return 1. fucompp per component, test ah,0x44, jp: equal -> continue, less/greater/NaN -> return 0 (C '!=' NaN->true->0).
uint8_t IsEqual_00a92020(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr pObject) {
    if (pObject == 0u) return 0u;                                       // test edx,edx; je -> 0
    for (uint32_t off = 0xcu; off <= 0x18u; off += 4u)
        if (m.f32(self + off) != m.f32(pObject + off)) return 0u;       // fucompp; jp -> return 0 (unequal or NaN)
    return 1u;
}

// @fnv 0x00ce1500 size=0x10 args=r0x1:i  ProcessAndReturnValue_00ce1500(bool* out) -> gaddr(out). __thiscall. SSE+x87. ret 0x4.
// SRET. v = m_data@0 (movaps 16B). len = sqrtf(vz² + (vy² + vx²)) (mulps a=v*v; addss a.1+a.0; addss a.2+that; sqrtss).
// *out = (len > scale@0x104da4c (=FLT_EPSILON 1.192e-07)) ? 1 : 0. fcomp(scale,len)+test ah,0x5+jp: len>scale ->1; <=/NaN ->0. Return out.
fnvg::gaddr ProcessAndReturnValue_00ce1500(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr out) {
    const V16m22 v = m.ld<V16m22>(self);                               // movaps xmm0, [ecx]  (full 16-byte footprint)
    const float vx = fm22(v.w[0]), vy = fm22(v.w[1]), vz = fm22(v.w[2]);
    const float a0 = vx * vx, a1 = vy * vy, a2 = vz * vz;              // mulps (single, per lane)
    const float b0 = a1 + a0;                                          // addss: a.1 + a.0
    const float c0 = a2 + b0;                                          // addss: a.2 + (a.1 + a.0)
    const float len = sqrtf(c0);                                       // sqrtss (single-precision)
    const float scale = m.f32(0x0104da4cu);                            // FLT_EPSILON
    m.st<uint8_t>(out, ((double)len > (double)scale) ? 1u : 0u);       // fcomp(scale,len): len>scale -> 1; <=/NaN -> 0
    return out;
}

}  // namespace fnvg::hand
