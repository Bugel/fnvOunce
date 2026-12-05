// Guest-layout hand-port batch 6 (Fork I): 3AxisSweep getExtents, sphere/character ApplyImpulse(AtPoint),
// extended-mesh UpdateState. Ground truth = lifted f_XXXXXXXX in guest_hand_batch6.md. All SSE (single-precision
// per op, NO double intermediate). Verify with tools/guestoracle.py --hand; build -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00d10e10 args=r0x10:f,r0x10:f  hkp3AxisSweep::getExtents(__m128* worldMinOut, __m128* worldMaxOut) -> void. __thiscall. SSE.
// (out __m128* regions float-typed so the single adversarial NaN diff classifies NaN-only.)
// *worldMinOut = -m_negSrc(self+0x40) (XOR sign mask @0x10c44d0, bit-exact).
// x = (recipSrc0,recipSrc1,recipSrc2, const@0x10c7170[3]); r = rcpps(x); refined = (r+r) - ((r*x)*r);
// scaled = DAT_010cd5b0 * refined; *worldMaxOut = *worldMinOut + scaled.
// rcpps = exact per-lane float 1.0f/x in the recomp (fnv-web-recomp .../fnv_lift_ops.h), so this is bit-exact to
// ground truth. The Newton step (r+r)-((r*x)*r) is kept exactly as the listing. (Differs from real x86's 12-bit rcpps.)
void hkp3AxisSweep_getExtents(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr worldMinOut, fnvg::gaddr worldMaxOut) {
    // *worldMinOut = XOR(m_negSrc, signmask) — negation, bit-exact.
    for (uint32_t i = 0; i < 16u; i += 4u)
        m.st<uint32_t>(worldMinOut + i, m.u32(self + 0x40u + i) ^ m.u32(0x010c44d0u + i));
    const float scaleC = m.f32(0x010cd5b0u);
    auto rcpps = [](float x) -> float { return 1.0f / x; };  // recomp models rcpps as exact per-lane 1.0f/x (bit-exact)
    for (uint32_t i = 0; i < 16u; i += 4u) {
        const float x = (i < 12u) ? m.f32(self + 0x60u + i) : m.f32(0x010c7170u + 0xcu);
        const float r = rcpps(x);
        const float refined = (r + r) - ((r * x) * r);
        const float scaled = scaleC * refined;
        m.st<float>(worldMaxOut + i, m.f32(worldMinOut + i) + scaled);  // reloads the stored worldMin lane
    }
}

// Shared body for the two byte-identical impulse appliers (sphere 0xd1e410 / character 0xd1eec0).
// linear: m_kTranslationalVelocity(@0xd0) += invMass3 * imp   (invMass3 = m_inertiaAndMassInv lane3 @0xcc)
// angular: rel = pos - m_vCenterOfMass1(@0x60); cross = rel x imp; m_kAngularVelocity(@0xe0) += cross * inertia(@0xc0).
static inline void apply_impulse_body(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr imp, fnvg::gaddr pos) {
    const float w = m.f32(self + 0xccu);                                 // shufps 0xff then 0x0 -> broadcast lane3
    for (uint32_t i = 0; i < 16u; i += 4u)
        m.st<float>(self + 0xd0u + i, w * m.f32(imp + i) + m.f32(self + 0xd0u + i)); // (w*imp) + vel
    const float r0 = m.f32(pos + 0x0u) - m.f32(self + 0x60u);            // subps: pos - com
    const float r1 = m.f32(pos + 0x4u) - m.f32(self + 0x64u);
    const float r2 = m.f32(pos + 0x8u) - m.f32(self + 0x68u);
    const float r3 = m.f32(pos + 0xcu) - m.f32(self + 0x6cu);
    const float i0 = m.f32(imp + 0x0u), i1 = m.f32(imp + 0x4u), i2 = m.f32(imp + 0x8u), i3 = m.f32(imp + 0xcu);
    // cross via the exe's shuffle dance (subps xmm3 - xmm2), impulse operand first in each product:
    const float c0 = i2 * r1 - i1 * r2;
    const float c1 = i0 * r2 - i2 * r0;
    const float c2 = i1 * r0 - i0 * r1;
    const float c3 = i3 * r3 - i3 * r3;
    const float e0 = m.f32(self + 0xc0u), e1 = m.f32(self + 0xc4u), e2 = m.f32(self + 0xc8u), e3 = m.f32(self + 0xccu);
    m.st<float>(self + 0xe0u, c0 * e0 + m.f32(self + 0xe0u));            // (cross*inertia) + angVel
    m.st<float>(self + 0xe4u, c1 * e1 + m.f32(self + 0xe4u));
    m.st<float>(self + 0xe8u, c2 * e2 + m.f32(self + 0xe8u));
    m.st<float>(self + 0xecu, c3 * e3 + m.f32(self + 0xecu));
}

// @fnv 0x00d1e410  hkpSphereMotion::ApplyImpulse(const hkVector4& kImpulse, const hkVector4& kPos) -> void. __thiscall. SSE.
void hkpSphereMotion_ApplyImpulse(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr kImpulse, fnvg::gaddr kPos) {
    apply_impulse_body(m, self, kImpulse, kPos);
}

// @fnv 0x00d1eec0  hkpCharacterMotion::ApplyImpulseAtPoint(const hkVector4& imp, const hkVector4& p) -> void. __thiscall. SSE.
// Byte-identical lifted body to 0xd1e410.
void hkpCharacterMotion_ApplyImpulseAtPoint(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr imp, fnvg::gaddr p) {
    apply_impulse_body(m, self, imp, p);
}

// @fnv 0x00d4abf0  hkpExtendedMeshShapeTrianglesSubpartD4AB::UpdateState_00d4abf0(const T& kOther) -> gaddr (returns self).
// __thiscall. Pure struct copy from kOther -> self (no FP). Gaps 0x24-0x2f and 0x4a-0x4b are NOT copied.
fnvg::gaddr hkpExtendedMeshShapeTrianglesSubpartD4AB_UpdateState(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr other) {
    for (uint32_t off = 0x00u; off <= 0x20u; off += 0x04u) m.st<uint32_t>(self + off, m.u32(other + off));  // 9 dwords 0x00..0x20
    for (uint32_t i = 0; i < 16u; i += 4u) m.st<uint32_t>(self + 0x30u + i, m.u32(other + 0x30u + i));       // m_kVertexTransform 16B
    m.st<uint32_t>(self + 0x40u, m.u32(other + 0x40u));
    m.st<uint32_t>(self + 0x44u, m.u32(other + 0x44u));
    m.st<uint8_t>(self + 0x48u, m.u8(other + 0x48u));
    m.st<uint8_t>(self + 0x49u, m.u8(other + 0x49u));
    m.st<uint32_t>(self + 0x4cu, m.u32(other + 0x4cu));
    m.st<uint32_t>(self + 0x50u, m.u32(other + 0x50u));
    return self;
}

}  // namespace fnvg::hand
