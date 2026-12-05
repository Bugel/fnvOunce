// Guest-layout hand-port batch 13 (SSE set). Ground truth = lifted f_XXXXXXXX in guest_hand_batch13.md.
// SSE single-precision. 16-byte movaps reads/writes matched via V16. -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;
struct V16 { uint32_t w[4]; };
static inline uint32_t fb(float f) { uint32_t b; memcpy(&b, &f, 4); return b; }

// @fnv 0x00de9b10 ret=int args=r0x10:f,r0x10:f,r0x10:f  hkVector4_InterpolateVectorsWithGlobalFraction(sret, first, second). __cdecl. SSE.
// result[l] = (CONST@0x10ec7f0[l] - f)*first[l] + second[l]*f ; f = broadcast(float@0x1016248). A lerp (1-f)*a + f*b.
fnvg::gaddr hkVector4_InterpolateVectorsWithGlobalFraction(fnvg::Mem m, fnvg::gaddr sret,
                                                           fnvg::gaddr first, fnvg::gaddr second) {
    const float f = m.f32(0x01016248u);
    V16 out;
    for (uint32_t l = 0; l < 4u; ++l) {
        const float cst = m.f32(0x010ec7f0u + l * 4u);
        const float r = ((cst - f) * m.f32(first + l * 4u)) + (m.f32(second + l * 4u) * f);
        out.w[l] = fb(r);
    }
    m.st<V16>(sret, out);
    return sret;
}

// @fnv 0x00de9b50 ret=int args=r0x10:f,r0x40:f,r0x40:f,r0x40:f  Hkgeometryprocessing_ComputeValues(sret, A, B, C). __cdecl. SSE.
// sret = ((A.value + B.value) + C.value) * broadcast(float@0x106c2e0). value @ offset 0 of each 64-byte CentroidVector.
fnvg::gaddr Hkgeometryprocessing_ComputeValues(fnvg::Mem m, fnvg::gaddr sret,
                                               fnvg::gaddr A, fnvg::gaddr B, fnvg::gaddr C) {
    const float scale = m.f32(0x0106c2e0u);
    V16 out;
    for (uint32_t l = 0; l < 4u; ++l) {
        const float s = ((m.f32(A + l * 4u) + m.f32(B + l * 4u)) + m.f32(C + l * 4u)) * scale;
        out.w[l] = fb(s);
    }
    m.st<V16>(sret, out);
    return sret;
}

// @fnv 0x00cd7d20 size=0x40 floats=0x20,0x24,0x28,0x2c,0x30,0x34,0x38,0x3c args=r0x40:f,f,r0x20:f  hkCharControllerShape_getAabb(arLocalToWorld, float afTolerance, arOut). __thiscall. SSE.
// sum1 = arLTW[0x30] + this[0x30]; sum2 = bcast(afTolerance) + this[0x20]; arOut[0] = sum1-sum2; arOut[0x10] = sum2+sum1.
void hkCharControllerShape_getAabb(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr arLocalToWorld,
                                   float afTolerance, fnvg::gaddr arOut) {
    V16 diff, fsum;
    for (uint32_t l = 0; l < 4u; ++l) {
        const float s1 = m.f32(arLocalToWorld + 0x30u + l * 4u) + m.f32(self + 0x30u + l * 4u);  // param1_30 + this30
        const float s2 = afTolerance + m.f32(self + 0x20u + l * 4u);                              // tol + this20
        diff.w[l] = fb(s1 - s2);                                                                  // sum1 - sum2
        fsum.w[l] = fb(s2 + s1);                                                                  // sum2 + sum1
    }
    m.st<V16>(arOut + 0x00u, diff);
    m.st<V16>(arOut + 0x10u, fsum);
}

}  // namespace fnvg::hand
