// Guest-layout hand-port batch 8 (motion/inertia). Ground truth = lifted f_XXXXXXXX + per-path symx87 in
// guest_hand_batch8.md. x87 = double intermediates, rf() at float stores; SSE = plain single-precision. -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00d1e290  hkpSphereMotion::setInertiaLocal(const hkMatrix3& inertia) -> void. __thiscall. x87.
// a = max(col0.x@0x0, col1.y@0x14, col2.z@0x28) via x86 fcom-max (new<acc ? acc : new; unordered keeps new);
// result = (a > 0) ? rf(1/a) : 0; written to m_inertiaAndMassInv x/y/z @ 0xc0/0xc4/0xc8 (0xcc untouched).
void hkpSphereMotion_setInertiaLocal(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr inertia) {
    const float d0 = m.f32(inertia + 0x00u);
    const float d1 = m.f32(inertia + 0x14u);
    const float d2 = m.f32(inertia + 0x28u);
    const float m01 = (d1 < d0) ? d0 : d1;              // fcom-max(acc=d0, new=d1)
    const float a   = (d2 < m01) ? m01 : d2;            // fcom-max(acc=m01, new=d2)
    const float result = (a > 0.0f) ? rf(1.0 / (double)a) : 0.0f;
    m.st<float>(self + 0xc0u, result);
    m.st<float>(self + 0xc4u, result);
    m.st<float>(self + 0xc8u, result);
}

// @fnv 0x00d1ed40  hkpCharacterMotion::SetInertiaLocal(const hkMatrix3& inertia) -> void. __thiscall. x87.
// Byte-identical body to hkpSphereMotion::setInertiaLocal (same max-diagonal reciprocal, same stores + paths).
void hkpCharacterMotion_SetInertiaLocal(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr inertia) {
    const float d0 = m.f32(inertia + 0x00u);
    const float d1 = m.f32(inertia + 0x14u);
    const float d2 = m.f32(inertia + 0x28u);
    const float m01 = (d1 < d0) ? d0 : d1;
    const float a   = (d2 < m01) ? m01 : d2;
    const float result = (a > 0.0f) ? rf(1.0 / (double)a) : 0.0f;
    m.st<float>(self + 0xc0u, result);
    m.st<float>(self + 0xc4u, result);
    m.st<float>(self + 0xc8u, result);
}

// @fnv 0x00d1eaf0  hkpBoxMotion::ApplyAngularImpulseToBodies(const hkVector4& impulse) -> void. __thiscall. SSE.
// w = R^T * impulse (R = rotation cols @0x10/0x20/0x30, transposed with exe's leftover lanes); L = w (.) invInertia@0xc0;
// m_angularVelocity@0xe0 += R * L. All single-precision, exe operand order preserved.
void hkpBoxMotion_ApplyAngularImpulseToBodies(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr impulse) {
    const float a0 = m.f32(self + 0x10u), a1 = m.f32(self + 0x14u), a2 = m.f32(self + 0x18u), a3 = m.f32(self + 0x1cu);
    const float b0 = m.f32(self + 0x20u), b1 = m.f32(self + 0x24u), b2 = m.f32(self + 0x28u), b3 = m.f32(self + 0x2cu);
    const float c0 = m.f32(self + 0x30u), c1 = m.f32(self + 0x34u), c2 = m.f32(self + 0x38u), c3 = m.f32(self + 0x3cu);
    const float AT0[4] = { a0, b0, c0, c1 };            // transposed cols (leftover lane3 reproduced exactly)
    const float AT1[4] = { a1, b1, c1, c3 };
    const float AT2[4] = { a2, b2, c2, c3 };
    const float colA[4] = { a0, a1, a2, a3 }, colB[4] = { b0, b1, b2, b3 }, colC[4] = { c0, c1, c2, c3 };
    const float I0 = m.f32(impulse + 0x0u), I1 = m.f32(impulse + 0x4u), I2 = m.f32(impulse + 0x8u);
    float L[4];
    for (uint32_t l = 0; l < 4u; ++l) {
        const float w = ((I1 * AT1[l]) + (I0 * AT0[l])) + (I2 * AT2[l]);   // R^T * impulse
        L[l] = w * m.f32(self + 0xc0u + l * 4u);                           // (.) invInertia
    }
    for (uint32_t l = 0; l < 4u; ++l) {
        const float d = ((L[1] * colB[l]) + (L[0] * colA[l])) + (L[2] * colC[l]);  // R * L
        m.st<float>(self + 0xe0u + l * 4u, d + m.f32(self + 0xe0u + l * 4u));
    }
}

// @fnv 0x00d1e5a0  hkpSphereMotion::ComputeVelocityAndInverseVirtualMass(kPos, kNormal, fVelOut, fInvVirtMassOut) const.
// __thiscall, ret 0x10. SSE for the vector math, x87 (double, one round) for the final inv-mass combine.
// kArm = kPos - com@0x60; kRel = kNormal x kArm; fVelOut = dot3(angVel@0xe0,kRel) + dot3(transVel@0xd0,kNormal);
// fInvVirtMassOut = rf((double)invInertia0@0xc0 * lenSq3(kRel) + invInertia3@0xcc).
void hkpSphereMotion_ComputeVelocityAndInverseVirtualMass(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr kPos,
        fnvg::gaddr kNormal, fnvg::gaddr fVelOut, fnvg::gaddr fInvVirtMassOut) {
    const float ax = m.f32(kPos + 0x0u) - m.f32(self + 0x60u);   // kArm = kPos - com (subps)
    const float ay = m.f32(kPos + 0x4u) - m.f32(self + 0x64u);
    const float az = m.f32(kPos + 0x8u) - m.f32(self + 0x68u);
    const float n0 = m.f32(kNormal + 0x0u), n1 = m.f32(kNormal + 0x4u), n2 = m.f32(kNormal + 0x8u);
    const float rel0 = (n1 * az) - (n2 * ay);                    // kRel = kNormal x kArm (vProduct1 - vProduct2)
    const float rel1 = (n2 * ax) - (n0 * az);
    const float rel2 = (n0 * ay) - (n1 * ax);
    const float pa0 = m.f32(self + 0xe0u) * rel0, pa1 = m.f32(self + 0xe4u) * rel1, pa2 = m.f32(self + 0xe8u) * rel2;
    const float sumA = pa2 + (pa1 + pa0);                        // dot3(angVel, kRel)
    const float qb0 = m.f32(self + 0xd0u) * n0, qb1 = m.f32(self + 0xd4u) * n1, qb2 = m.f32(self + 0xd8u) * n2;
    const float sumB = qb2 + (qb1 + qb0);                        // dot3(transVel, kNormal)
    m.st<float>(fVelOut, sumA + sumB);
    const float rr0 = rel0 * rel0, rr1 = rel1 * rel1, rr2 = rel2 * rel2;
    const float lenSq = rr2 + (rr1 + rr0);                       // lengthSquared3(kRel)
    const double res = (double)m.f32(self + 0xc0u) * (double)lenSq + (double)m.f32(self + 0xccu);
    m.st<float>(fInvVirtMassOut, rf(res));
}

}  // namespace fnvg::hand
