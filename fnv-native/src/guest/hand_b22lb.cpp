// Guest-layout hand-port batch 22 (set LB). Ground truth = lifted f_XXXXXXXX + symx87/sse in guest_hand_batch22.md.
// x87 in host double, rf() at each fstp dword; SSE single-precision per op; consts read at runtime. -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>
#include <string.h>

namespace fnvg::hand {

using fnvg::rf;

// prelude: 16-byte movaps block + raw-bits<->float helpers.
struct V16lb { uint32_t w[4]; };
static inline float  flb(uint32_t b){ float f; memcpy(&f,&b,4); return f; }

// @fnv 0x00d1e230 size=0x120 floats=0xc0 args=r0x40:f  hkpSphereMotion_getInertiaWorld(float* out) -> void. __thiscall. x87+SSE. ret 0x4.
// t = this->m_inertiaAndMassInv.x@0xc0 (float). s = (DAT@0x10c9300(qword ~1.19e-7) > t) ? DAT@0x104da4c(float) : t  (NaN -> t).
// inv = rf(1.0 / s). out[0..0x2f] zeroed (3 movaps of 0); then out[0]=out[0x14]=out[0x28]=inv (3x4 inverse-inertia diagonal).
void hkpSphereMotion_getInertiaWorld_00d1e230(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr out) {
    const float t = m.f32(self + 0xc0u);                                   // fld/fstp dword -> float (already float)
    const float s = (m.f64(0x010c9300u) > (double)t) ? m.f32(0x0104da4cu) : t;  // fcom: DAT > t ? floor : t (NaN -> t)
    const float inv = rf(1.0 / (double)s);                                 // fld1; fdivrp; fstp dword
    const V16lb zero = { { 0u, 0u, 0u, 0u } };
    m.st<V16lb>(out + 0x00u, zero);                                        // movaps [eax]
    m.st<V16lb>(out + 0x10u, zero);                                        // movaps [eax+0x10]
    m.st<V16lb>(out + 0x20u, zero);                                        // movaps [eax+0x20]
    m.st<float>(out + 0x00u, inv);                                         // out[0]  (diag 0,0)
    m.st<float>(out + 0x14u, inv);                                         // out[5]  (diag 1,1)
    m.st<float>(out + 0x28u, inv);                                         // out[10] (diag 2,2)
}

// @fnv 0x00d284f0 regs=stack,eax ret=x87 args=f,r0x3c0:f  Runtime_ComputeValues_00d284f0(float t, Obj* obj) -> float (ST0).
// __cdecl via regs (t=stack [ebp+8], obj=eax). x87+SSE. sqA = firstVec@0xd0^2 (mulps); a = sqA.z + (sqA.y + sqA.x) (addss,
// single, movss'd to a float temp). sqB = trailingVec@0xe0^2; b = sqB.z + (sqB.y + sqB.x). return rf( (t*t[x87 double]) * b + a ).
// Return is round-tripped through a float temp (movss/fstp dword/fld) -> float-widened-to-ST0, ret=x87 exact.
float Runtime_ComputeValues_00d284f0(fnvg::Mem m, float t, fnvg::gaddr obj) {
    const V16lb fv = m.ld<V16lb>(obj + 0xd0u);                             // m_kFirstVector
    const float sa0 = flb(fv.w[0]) * flb(fv.w[0]), sa1 = flb(fv.w[1]) * flb(fv.w[1]), sa2 = flb(fv.w[2]) * flb(fv.w[2]);
    const float a = sa2 + (sa1 + sa0);                                     // addss (single): (y+x) then z+(.)
    const V16lb tv = m.ld<V16lb>(obj + 0xe0u);                             // m_kTrailingVector
    const float sb0 = flb(tv.w[0]) * flb(tv.w[0]), sb1 = flb(tv.w[1]) * flb(tv.w[1]), sb2 = flb(tv.w[2]) * flb(tv.w[2]);
    const float b = sb2 + (sb1 + sb0);
    const double tt = (double)t * (double)t;                              // fmul st,st (x87 double)
    return rf(tt * (double)b + (double)a);                                // fmul b; fadd a; fstp dword
}

// @fnv 0x00df32d0 args=r0x20:i,r0x40:f,r0x40:f,i,i  Runtime_UpdateState_00df32d0(meta, src, dst, metaIndex, index) -> void. __cdecl. SSE.
// u = src[index] (16B movaps); meta[metaIndex] (stride 8) = { index & 0x7fffffff @0, state=1 @4 }; dst[index] = u (16B movaps).
// NOTE: the exe stages u through esp temps (lanes at [esp+0xc/0x10/0x18/0x1c]) then movaps [esp+0x10] -> dst[index]; modeled
// as the decomp's clean 16-byte copy dst[index]=src[index]. FLAG: if the oracle diffs on a lane, the esp-temp layout has a
// gap at [esp+0x14] that may make the hardware copy non-clean — send the vector and I'll replicate the exact stage.
void Runtime_UpdateState_00df32d0(fnvg::Mem m, fnvg::gaddr meta, fnvg::gaddr src, fnvg::gaddr dst,
                                  uint32_t metaIndex, uint32_t index) {
    const V16lb u = m.ld<V16lb>(src + index * 16u);                       // src[index]
    m.st<uint32_t>(meta + metaIndex * 8u + 0x0u, index & 0x7fffffffu);    // e.index
    m.st<uint32_t>(meta + metaIndex * 8u + 0x4u, 1u);                     // e.state = 1
    m.st<V16lb>(dst + index * 16u, u);                                    // dst[index] = u
}

}  // namespace fnvg::hand
