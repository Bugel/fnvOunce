// Guest-layout hand-port batch 5 set F — hkpCharacterMotion inertia/scale family. Ground truth = lifted +
// per-path symx87 in guest_hand_batch5.md. x87 double intermediates, rf() at float stores; -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00d1ee80  hkpCharacterMotion::GetLocalInverseInertia(hkMatrix3& inertia) const -> void. __thiscall.
// NO arithmetic: value = m_inertiaAndMassInv(0) @self+0xc0 copied (fld/fstp float round-trip). out zeroed 48B,
// diagonal (0,0x14,0x28) = value. (Distinct from GetInertiaLocal below, which takes the reciprocal.)
void hkpCharacterMotion_GetLocalInverseInertia(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr inertia) {
    const uint32_t value = m.u32(self + 0xc0u);                 // float bits, bit-exact copy
    for (uint32_t i = 0; i < 48u; i += 4u) m.st<uint32_t>(inertia + i, 0u);  // xorps + 3x movaps
    m.st<uint32_t>(inertia + 0x00u, value);
    m.st<uint32_t>(inertia + 0x14u, value);
    m.st<uint32_t>(inertia + 0x28u, value);
}

// @fnv 0x00d1ef80  hkpCharacterMotion::vf5c(float afTimestep, const hkVector4& force) -> void. __thiscall. SSE (single).
// m_kTranslationalVelocity@0xd0 += w * (afTimestep * force), per lane; w = getSimdAt3 = m_inertiaAndMassInv lane3@0xcc.
void hkpCharacterMotion_vf5c(fnvg::Mem m, fnvg::gaddr self, float afTimestep, fnvg::gaddr force) {
    const float w = m.f32(self + 0xccu);                        // shufps [ecx+0xc0], 0xff -> broadcast lane3
    for (uint32_t i = 0; i < 16u; i += 4u) {
        const float impulse  = afTimestep * m.f32(force + i);   // mulps: ts * force
        const float weighted = w * impulse;                     // mulps: w * impulse
        m.st<float>(self + 0xd0u + i, weighted + m.f32(self + 0xd0u + i));  // addps: weighted + vel
    }
}

// @fnv 0x00d1ecc0  hkpCharacterMotion::GetInertiaLocal(hkMatrix3& inertia) const -> void. __thiscall. x87.
// value = rf(1.0 / m_inertiaAndMassInv.x @self+0xc0); out zeroed 48B, diagonal (0,0x14,0x28) = value.
void hkpCharacterMotion_GetInertiaLocal(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr inertia) {
    const float value = rf(1.0 / (double)m.f32(self + 0xc0u));  // fld1 / fld [ecx+0xc0] (fdivrp), rounded at fstp
    for (uint32_t i = 0; i < 48u; i += 4u) m.st<uint32_t>(inertia + i, 0u);
    m.st<float>(inertia + 0x00u, value);
    m.st<float>(inertia + 0x14u, value);
    m.st<float>(inertia + 0x28u, value);
}

// @fnv 0x00d1ed00  hkpCharacterMotion::GetInverseScaleMatrix(hkMatrix3& inertia) const -> void. __thiscall. x87.
// Byte-identical body to GetInertiaLocal: value = rf(1/self+0xc0); out zeroed 48B, diagonal = value.
void hkpCharacterMotion_GetInverseScaleMatrix(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr inertia) {
    const float value = rf(1.0 / (double)m.f32(self + 0xc0u));
    for (uint32_t i = 0; i < 48u; i += 4u) m.st<uint32_t>(inertia + i, 0u);
    m.st<float>(inertia + 0x00u, value);
    m.st<float>(inertia + 0x14u, value);
    m.st<float>(inertia + 0x28u, value);
}

}  // namespace fnvg::hand
