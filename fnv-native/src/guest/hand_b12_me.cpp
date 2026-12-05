// Guest-layout hand-port batch 12 (Claude's set). Ground truth = lifted f_XXXXXXXX in guest_hand_batch12.md.
// SSE single-precision; 16-byte block reads/writes match the exe's movaps footprint. -ffp-contract=off.
#include "fnvg/guest.h"

namespace fnvg::hand {

struct V16 { uint32_t w[4]; };
static inline float asf(uint32_t b) { float r; memcpy(&r, &b, 4); return r; }

// @fnv 0x00ce5430  CE5430Pose::SetIdentity() -> void. __thiscall. SSE. Zeroes 4 index shorts @0/2/4/6, fills two
// transforms: col0/col3 = 0, col1/col4 = const@0x10c71b0, col2/col5 = broadcast(float@0x1012068). (identity cols)
void CE5430Pose_SetIdentity(fnvg::Mem m, fnvg::gaddr self) {
    m.st<uint16_t>(self + 0x0u, 0); m.st<uint16_t>(self + 0x2u, 0);
    m.st<uint16_t>(self + 0x4u, 0); m.st<uint16_t>(self + 0x6u, 0);
    V16 z; for (int i = 0; i < 4; i++) z.w[i] = 0u;
    const V16 c = m.ld<V16>(0x010c71b0u);          // identity column constant (16B)
    const uint32_t fb = m.u32(0x01012068u);        // scalar float broadcast
    V16 bc; for (int i = 0; i < 4; i++) bc.w[i] = fb;
    m.st<V16>(self + 0x10u, z);                     // m_kTransform0 col0
    m.st<V16>(self + 0x20u, c);                     // col1
    m.st<V16>(self + 0x30u, bc);                    // col2
    m.st<V16>(self + 0x40u, z);                     // m_kTransform1 col0
    m.st<V16>(self + 0x50u, c);                     // col1
    m.st<V16>(self + 0x60u, bc);                    // col2
}

// @fnv 0x00d1e920  hkpBoxMotion::applyForce(float amount, const hkVector4* direction) -> void. __thiscall. SSE.
// m_kTranslationalVelocity@0xd0 += m_inertiaAndMassInv.w@0xcc * (amount * direction). amount fld'd -> float.
void hkpBoxMotion_applyForce(fnvg::Mem m, fnvg::gaddr self, float amount, fnvg::gaddr direction) {
    const float w = m.f32(self + 0xccu);           // massInv.w (shufps 0xff broadcast of inertiaAndMassInv@0xc0)
    const V16 d = m.ld<V16>(direction);            // movaps 16-byte read
    for (uint32_t l = 0; l < 4u; ++l) {
        const float p = amount * asf(d.w[l]);      // amount * direction
        const float r = w * p;                     // massInv.w * p
        m.st<float>(self + 0xd0u + l * 4u, r + m.f32(self + 0xd0u + l * 4u));  // + velocity
    }
}

// @fnv 0x00d1ff40  TriangleCentre::GetCentre(hkVector4* out) -> void. __thiscall. SSE.
// out = 0.5@0x106c2e0 * ((vertexC@0x40 + (vertexB@0x30 + vertexA@0x20))). Exe operand order B+A, C+sum, half*total.
void TriangleCentre_GetCentre(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr out) {
    const float half = m.f32(0x0106c2e0u);
    for (uint32_t l = 0; l < 16u; l += 4u) {
        const float A = m.f32(self + 0x20u + l), B = m.f32(self + 0x30u + l), C = m.f32(self + 0x40u + l);
        const float sum = B + A;
        const float total = C + sum;
        m.st<float>(out + l, half * total);
    }
}

}  // namespace fnvg::hand
