// Guest-layout hand-port batch 20 (set JA) — two constraint-info ApplyScale leaves + WriteVector.
// Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch20.md. SSE single-precision per op; the scale==1.0
// guard is an x87 fld1/fcomp. x87 fadd in host double, rf() at the float store. -ffp-contract=off.
#include "fnvg/guest.h"
#include <string.h>

namespace fnvg::hand {

using fnvg::rf;

struct V16ja { uint32_t w[4]; };   // 16-byte movaps-footprint block

// @fnv 0x00cbd9e0 args=f,r0x280:f  hkHingeConstraintCinfo_ApplyScale(float scale, p) -> void. __cdecl. SSE (x87 compare).
// if (p==0 || scale==1.0) return; else p->m_v50@0x50 *= scale (broadcast, 4 lanes); p->m_v90@0x90 *= scale.
// fld1; fcomp scale; test ah,0x44; jnp: scale==1.0 (ordered) -> return; else (incl NaN) -> scale. mulps = scale*field.
void hkHingeConstraintCinfo_ApplyScale_00cbd9e0(fnvg::Mem m, float scale, fnvg::gaddr p) {
    if (p == 0u) return;                                   // test ecx; je
    if (scale == 1.0f) return;                             // fld1; fcomp; equal -> return (NaN != 1.0 -> proceed)
    for (uint32_t l = 0; l < 4u; ++l)                      // mulps xmm2(scale-bcast), xmm0([ecx+0x50]) -> scale*v50
        m.st<float>(p + 0x50u + l * 4u, scale * m.f32(p + 0x50u + l * 4u));
    for (uint32_t l = 0; l < 4u; ++l)                      // mulps xmm1(scale-bcast), xmm0([ecx+0x90]) -> scale*v90
        m.st<float>(p + 0x90u + l * 4u, scale * m.f32(p + 0x90u + l * 4u));
}

// @fnv 0x00cc96b0 args=f,r0x100:f  hkBallAndSocketConstraintCinfo_ApplyScale(float afScale, apInfo) -> void. __cdecl. SSE.
// Identical shape to the hinge version but different offsets: if (apInfo==0 || afScale==1.0) return; else
// apInfo->vector20@0x20 *= afScale (broadcast); vector30@0x30 *= afScale. mulps = afScale*field.
void hkBallAndSocketConstraintCinfo_ApplyScale_00cc96b0(fnvg::Mem m, float afScale, fnvg::gaddr apInfo) {
    if (apInfo == 0u) return;
    if (afScale == 1.0f) return;
    for (uint32_t l = 0; l < 4u; ++l)
        m.st<float>(apInfo + 0x20u + l * 4u, afScale * m.f32(apInfo + 0x20u + l * 4u));
    for (uint32_t l = 0; l < 4u; ++l)
        m.st<float>(apInfo + 0x30u + l * 4u, afScale * m.f32(apInfo + 0x30u + l * 4u));
}

// @fnv 0x00dcee10 args=r0x40:f,r0x40:f,r0x8:p  WriteVector(first, second, output) -> void. __cdecl. SSE + x87 fadd.
// dest = *output (ptr-to-ptr, double indirection). dest[0..2]=first[0..2]; dest[3..5]=second[0..2] (6 movaps, in order).
// Then dest[0].x = rf(dest[0].x + FLT_EPSILON@0x10c9300(qword)); dest[0] low byte = 0x1b (overwrites); *output = dest+0x60.
// FLAG: *output must resolve to a >=0x60-byte pool (nested pointer leaf).
void WriteVector_00dcee10(fnvg::Mem m, fnvg::gaddr first, fnvg::gaddr second, fnvg::gaddr output) {
    const fnvg::gaddr dest = m.u32(output);                // eax = *output
    for (uint32_t i = 0; i < 3u; ++i)                      // dest[0..2] = first[0..2]
        m.st<V16ja>(dest + i * 0x10u, m.ld<V16ja>(first + i * 0x10u));
    for (uint32_t i = 0; i < 3u; ++i)                      // dest[3..5] = second[0..2]
        m.st<V16ja>(dest + 0x30u + i * 0x10u, m.ld<V16ja>(second + i * 0x10u));
    const double eps = m.f64(0x010c9300u);                 // FLT_EPSILON (qword)
    m.st<float>(dest, rf((double)m.f32(dest) + eps));      // fld [eax]; fadd qword; fstp dword [eax] (dest[0].x += eps)
    m.st<uint8_t>(dest, 0x1bu);                            // mov byte [eax], 0x1b (overwrites the float's low byte)
    m.st<uint32_t>(output, dest + 0x60u);                  // mov [edx], eax -> *output = dest + 6
}

}  // namespace fnvg::hand
