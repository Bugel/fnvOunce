// Guest-layout hand-port batch 4 (branched set A). Ground truth = lifted f_XXXXXXXX in guest_hand_batch4.md.
// x87 bodies: double intermediates, rf() at float stores. SSE bodies: plain float per op. -ffp-contract=off.
// Verify with tools/guestoracle.py --hand.
#include "fnvg/guest.h"

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00c86430 ret=x87 size=0xd0 floats=0xc0,0xc4,0xc8,0xcc  hkpMotion::GetMassValue() -> float(ST0 as double). __thiscall.
// invMass = m_inertiaAndMassInv.w @ self+0xcc (shufps 0xff broadcasts lane3). fucom vs 0: ==0 -> return 0 else 1/invMass
// (NaN/neg take the reciprocal path, matching the exe). Reciprocal is x87 double then rounded to float.
double hkpMotion_GetMassValue(fnvg::Mem m, fnvg::gaddr self) {
    const float invMass = m.f32(self + 0xccu);
    if (invMass == 0.0f) return 0.0;               // fldz; ==0 path returns +0.0
    return (double)rf(1.0 / (double)invMass);      // fld1 / fdivrp / fstp (round to float)
}

// @fnv 0x00c9db90  hkpBoxShape::SetHalfExtents(const hkVector4& halfExtents) -> void. __thiscall.
// m_halfExtents(self+0x20) = halfExtents (16B); then w = min(min(x,y), z) with the exe's exact tie/NaN break:
//   w1 = (x < y) ? x : y   (fcompp y,x; NaN -> y)
//   w  = (z < w1) ? z : w1 (fcomp z,w1; NaN -> w1)
void hkpBoxShape_SetHalfExtents(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr halfExtents) {
    for (uint32_t i = 0; i < 16u; i += 4u) m.st<uint32_t>(self + 0x20u + i, m.u32(halfExtents + i));
    const float x = m.f32(self + 0x20u), y = m.f32(self + 0x24u), z = m.f32(self + 0x28u);
    const float w1 = (x < y) ? x : y;
    const float w2 = (z < w1) ? z : w1;
    m.st<float>(self + 0x2cu, w2);                 // m_halfExtents.w
}

// @fnv 0x00a926b0  NiBound::IsDifferent(const NiBound& b) -> uint8_t. __thiscall. self=ecx, b=[esp+4].
// Compares the 4 floats (center.xyz + radius @0x0,0x4,0x8,0xc) via fucompp; returns 1 if ANY differ (NaN counts as
// different), else 0. C '!=' matches: NaN != x is true (different); +0.0f == -0.0f (equal), as fucomp does.
uint8_t NiBound_IsDifferent(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr b) {
    for (uint32_t i = 0; i < 16u; i += 4u)
        if (m.f32(self + i) != m.f32(b + i)) return 1u;
    return 0u;
}

// @fnv 0x00d22370 args=r0x10:f,r0x10:f  hkpCapsuleShape::GetSupportVertex(const hkVector4& kDirection, Vector4WithInt24W& out) const -> void.
// __thiscall. FP model = SSE (plain float per op, no double intermediates). ret 0x8.
// kDelta = m_vertexB(self+0x30) - m_vertexA(self+0x20); fDot = dz*Dz + (dy*Dy + dx*Dx) (exe add order).
// fDot < 0  -> out = m_vertexA, out.w(int) = 0x3f000000 (id 0)
// else/NaN  -> out = m_vertexB, out.w(int) = 0x3f000010 (id 0x10)
// NOTE for oracle: out is written 16B (movaps [ecx]) + id @out+0xc; its region [['param',4,1]] looks too small — needs >=16B.
void hkpCapsuleShape_GetSupportVertex(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr kDirection, fnvg::gaddr out) {
    const float dx = m.f32(self + 0x30u) - m.f32(self + 0x20u);
    const float dy = m.f32(self + 0x34u) - m.f32(self + 0x24u);
    const float dz = m.f32(self + 0x38u) - m.f32(self + 0x28u);
    const float p0 = dx * m.f32(kDirection + 0x0u);
    const float p1 = dy * m.f32(kDirection + 0x4u);
    const float p2 = dz * m.f32(kDirection + 0x8u);
    const float fDot = p2 + (p1 + p0);
    if (fDot < 0.0f) {
        for (uint32_t i = 0; i < 16u; i += 4u) m.st<uint32_t>(out + i, m.u32(self + 0x20u + i)); // m_vertexA
        m.st<uint32_t>(out + 0xcu, 0x3f000000u);
    } else {
        for (uint32_t i = 0; i < 16u; i += 4u) m.st<uint32_t>(out + i, m.u32(self + 0x30u + i)); // m_vertexB
        m.st<uint32_t>(out + 0xcu, 0x3f000010u);
    }
}

}  // namespace fnvg::hand
