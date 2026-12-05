// Guest-layout hand-port batch 6 — RotationRows::hkRotation_set (quaternion -> 3x4 rotation matrix).
// Ground truth = lifted f_00cb2d90 in guest_hand_batch6.md. Straight-line SSE single-precision; sign ops (xorps)
// modeled as per-lane u32 bit-XOR with the .rdata constants; arithmetic in the exe's exact operand order.
// Verify with tools/guestoracle.py --hand. Build -ffp-contract=off.
#include "fnvg/guest.h"

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00cb2d90 size=0x30 floats=0x0,0x4,0x8,0xc,0x10,0x14,0x18,0x1c,0x20,0x24,0x28,0x2c  RotationRows::hkRotation_set(void* apQuaternion) -> gaddr.
// __thiscall: self(ecx)=output 3x4 matrix (cols @0/0x10/0x20), apQuaternion(stack)=4 floats q0..q3; returns apQuaternion.
// Lane trace (D=q+q; xmm regs tracked explicitly):
//   P_raw = [q2*D2, q3*D2, q3*D1, q3*D0]; P = P_raw ^ M1(@0x10c8770);  F0 = P0 + C6_0(@0x10c7180)
//   E = [D1*q1, D1*q0, D2*q0, D2*q1];     G = E ^ C7(@0x10c8780)
//   col0 = [F0,P1,P2,P3] - G
//   H = [F0,P1,P2,P3] ^ C7;  q0sq2 = q0*D0;  J = H - [q0sq2,G1,G2,G3]
//   col1 = [J1,J0,J3,J2]
//   c6diag = (C6_0 - q0sq2) - E0;  col2 = [J2, (P3-G3), c6diag, C6_2]
// Operand order (dest op src) preserved throughout for NaN selection. Constants read at runtime (bit-exact).
fnvg::gaddr RotationRows_hkRotation_set(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr apQuaternion) {
    auto fx = [](float v, uint32_t mask) -> float {       // xorps lane: flip bits of v by mask
        uint32_t b; memcpy(&b, &v, 4); b ^= mask; float r; memcpy(&r, &b, 4); return r;
    };
    const float q0 = m.f32(apQuaternion + 0x0u);
    const float q1 = m.f32(apQuaternion + 0x4u);
    const float q2 = m.f32(apQuaternion + 0x8u);
    const float q3 = m.f32(apQuaternion + 0xcu);
    const float D0 = q0 + q0, D1 = q1 + q1, D2 = q2 + q2;  // addps xmm1,xmm0

    const float C6_0 = m.f32(0x010c7180u), C6_2 = m.f32(0x010c7188u);
    const uint32_t M1_0 = m.u32(0x010c8770u), M1_1 = m.u32(0x010c8774u),
                   M1_2 = m.u32(0x010c8778u), M1_3 = m.u32(0x010c877cu);
    const uint32_t C7_0 = m.u32(0x010c8780u), C7_1 = m.u32(0x010c8784u),
                   C7_2 = m.u32(0x010c8788u), C7_3 = m.u32(0x010c878cu);

    // P = (mulps [q2,q3,q3,q3] * [D2,D2,D1,D0]) ^ M1
    const float P0 = fx(q2 * D2, M1_0);
    const float P1 = fx(q3 * D2, M1_1);
    const float P2 = fx(q3 * D1, M1_2);
    const float P3 = fx(q3 * D0, M1_3);
    const float F0 = P0 + C6_0;                            // addss xmm0,xmm6

    // E = mulps [D1,D1,D2,D2] * [q1,q0,q0,q1];  G = E ^ C7
    const float E0 = D1 * q1, E1 = D1 * q0, E2 = D2 * q0, E3 = D2 * q1;
    const float G0 = fx(E0, C7_0), G1 = fx(E1, C7_1), G2 = fx(E2, C7_2), G3 = fx(E3, C7_3);

    const float q0sq2 = q0 * D0;                           // mulss xmm4,xmm1 (xmm1==D here)

    // col0 = [F0,P1,P2,P3] - [G0,G1,G2,G3]  (subps)
    m.st<float>(self + 0x00u, F0 - G0);
    m.st<float>(self + 0x04u, P1 - G1);
    m.st<float>(self + 0x08u, P2 - G2);
    m.st<float>(self + 0x0cu, P3 - G3);

    // H = [F0,P1,P2,P3] ^ C7;  J = H - [q0sq2,G1,G2,G3]
    const float H0 = fx(F0, C7_0), H1 = fx(P1, C7_1), H2 = fx(P2, C7_2), H3 = fx(P3, C7_3);
    const float J0 = H0 - q0sq2, J1 = H1 - G1, J2 = H2 - G2, J3 = H3 - G3;

    // col1 = shufps(J,J,0xb1) = [J1,J0,J3,J2]
    m.st<float>(self + 0x10u, J1);
    m.st<float>(self + 0x14u, J0);
    m.st<float>(self + 0x18u, J3);
    m.st<float>(self + 0x1cu, J2);

    // col2 = [J2, P3-G3, (C6_0 - q0sq2) - E0, C6_2]  (movhlps/shufps leftovers reproduced exactly)
    const float c6diag = (C6_0 - q0sq2) - E0;              // subss xmm3,xmm4 then subss xmm3,xmm5 (xmm5[0]=E0)
    m.st<float>(self + 0x20u, J2);
    m.st<float>(self + 0x24u, P3 - G3);
    m.st<float>(self + 0x28u, c6diag);
    m.st<float>(self + 0x2cu, C6_2);

    return apQuaternion;                                   // eax unchanged = apQuaternion
}

}  // namespace fnvg::hand
