// Guest-layout hand-port batch 7 — matrix/transform ops. Ground truth = lifted f_XXXXXXXX + symx87 in
// guest_hand_batch7.md. SSE = plain single-precision; x87 = double intermediates, rf() at float stores. -ffp-contract=off.
#include "fnvg/guest.h"

namespace fnvg::hand {

using fnvg::rf;

// x86-exact SSE lane (lifted_x86nan.h, option B): DEST(a, first/exe-dest operand) NaN wins quieted (|0x00400000), else
// src(b) NaN quieted, else the op; invalid op on non-NaN inputs -> default NaN 0xffc00000. For leaves whose NaN sign is
// observed downstream (not float-typed caveat).
static inline uint32_t b7_bits(float f){ uint32_t b; memcpy(&b,&f,4); return b; }
static inline float    b7_frm(uint32_t b){ float f; memcpy(&f,&b,4); return f; }
static inline float b7_sse_mul(float a, float b){ if (a!=a) return b7_frm(b7_bits(a)|0x00400000u); if (b!=b) return b7_frm(b7_bits(b)|0x00400000u); float r=a*b; return (r!=r)?b7_frm(0xffc00000u):r; }
static inline float b7_sse_add(float a, float b){ if (a!=a) return b7_frm(b7_bits(a)|0x00400000u); if (b!=b) return b7_frm(b7_bits(b)|0x00400000u); float r=a+b; return (r!=r)?b7_frm(0xffc00000u):r; }

// @fnv 0x00cb2240 size=0x40 args=r0x40:f,r0x40:f  Transform::hkTransform_setMul(aTb, bTc) -> void. __thiscall. SSE. self = aTb * bTc.
// Output feeds hkpGskCache_initTriangle's sign test downstream, so NaN choice is OBSERVABLE -> dest-first SSE (NOT caveat).
// Cols of aTb (c0/c1/c2) loaded once. For i=3..0: self[i] = (bTc[i].x*c0 + bTc[i].y*c1) + bTc[i].z*c2 per lane, dest-first
// (mul dest = the bTc broadcast; add dest = running sum). Then self.col3 = aTb.col3 + self.col3 (dest = aTb.col3).
void hkTransform_setMul(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr aTb, fnvg::gaddr bTc) {
    float c0[4], c1[4], c2[4];
    for (uint32_t l = 0; l < 4u; ++l) {
        c0[l] = m.f32(aTb + 0x00u + l * 4u);
        c1[l] = m.f32(aTb + 0x10u + l * 4u);
        c2[l] = m.f32(aTb + 0x20u + l * 4u);
    }
    for (int i = 3; i >= 0; --i) {
        const fnvg::gaddr v = bTc + (uint32_t)i * 0x10u;
        const float vx = m.f32(v + 0x0u), vy = m.f32(v + 0x4u), vz = m.f32(v + 0x8u);
        for (uint32_t l = 0; l < 4u; ++l)
            m.st<float>(self + (uint32_t)i * 0x10u + l * 4u,
                        b7_sse_add(b7_sse_add(b7_sse_mul(vx, c0[l]), b7_sse_mul(vy, c1[l])), b7_sse_mul(vz, c2[l])));
    }
    for (uint32_t l = 0; l < 4u; ++l)                     // col3 = aTb.col3 + self.col3 (dest = aTb.col3; re-read, exe order)
        m.st<float>(self + 0x30u + l * 4u, b7_sse_add(m.f32(aTb + 0x30u + l * 4u), m.f32(self + 0x30u + l * 4u)));
}

// @fnv 0x00cd51c0 size=0x30 floats=0x0,0x4,0x8,0x10,0x14,0x18,0x20,0x24,0x28 args=r0x10:f ret=int  hkMatrix3::GetDeterminant() -> hkSimdReal.
// __thiscall, SSE, out param [ebp+8] (ret 4), returns out in eax. 3x3 determinant via SSE cross-product reduction.
// det = d2 + (d1 + d0); out stored as (det, d2, d2, d2) (exe's leftover lanes from add_ss). Operand orders preserved.
fnvg::gaddr hkMatrix3_GetDeterminant(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr out) {
    const float a0 = m.f32(self + 0x04u), a1 = m.f32(self + 0x14u), a2 = m.f32(self + 0x24u); // .y of each column
    const float b0 = m.f32(self + 0x08u), b1 = m.f32(self + 0x18u), b2 = m.f32(self + 0x28u); // .z
    const float v0 = m.f32(self + 0x00u), v1 = m.f32(self + 0x10u), v2 = m.f32(self + 0x20u); // .x
    const float d0 = ((b2 * a1) - (b1 * a2)) * v0;       // (vProduct2 - vProduct1) * v, lane 0
    const float d1 = ((b0 * a2) - (b2 * a0)) * v1;       // lane 1
    const float d2 = ((b1 * a0) - (b0 * a1)) * v2;       // lane 2
    const float det = d2 + (d1 + d0);                    // add_ss reduction order: d2 + (d1 + d0)
    m.st<float>(out + 0x0u, det);
    m.st<float>(out + 0x4u, d2);
    m.st<float>(out + 0x8u, d2);
    m.st<float>(out + 0xcu, d2);
    return out;
}

// @fnv 0x004e8880 size=0x8 floats=0x0,0x4 args=r0x8:f,r0x8:f ret=int  NiPoint2::Subtract(out, aPoint) -> NiPoint2*. __thiscall. x87.
// out.x = rf(this.x - aPoint.x); out.y = rf(this.y - aPoint.y). Returns out (eax). ret 8.
fnvg::gaddr NiPoint2_Subtract(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr out, fnvg::gaddr aPoint) {
    m.st<float>(out + 0x0u, rf((double)m.f32(self + 0x0u) - (double)m.f32(aPoint + 0x0u)));
    m.st<float>(out + 0x4u, rf((double)m.f32(self + 0x4u) - (double)m.f32(aPoint + 0x4u)));
    return out;
}

}  // namespace fnvg::hand
