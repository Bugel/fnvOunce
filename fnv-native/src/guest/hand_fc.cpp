// Hand-ported guest-layout leaf (fork): NiCamera::UpdateWorldToCamera. Verify with tools/guestoracle.py --hand.
// Ground truth = the lifted listing in guest_hand_batch1.md (287 lines). x87 double intermediates, rf() at stores.
//
// CONFIDENCE NOTE for the parent: the SETUP (rotation cols, kLoc, the 3 negated dots, frustum values) and the
// ORTHOGRAPHIC branch are decoded from the (partial) decomp + lifted and I'm confident. The PERSPECTIVE branch
// is a structural reconstruction from the store order + standard Gamebryo perspective — NOT guaranteed bit-exact.
// Recommend running the oracle: if ortho passes and perspective fails, iterate the perspective entries from the
// per-entry diff (like QL). The store->address map and my per-entry formulas are in the comments below.
#include "fnvg/guest.h"

namespace fnvg::hand {

// @fnv 0x00a70ba0  NiCamera::UpdateWorldToCamera() -> void. m_kWorld.m_Rotate@0x68 (row-major 3x3), m_Translate@0x8c,
// m_kViewFrustum: Left@0xdc Right@0xe0 Top@0xe4 Bottom@0xe8 Near@0xec Far@0xf0 orthographic(byte)@0xf4;
// output m_aafWorldToCam@0x9c (4x4, [r][c] at 0x9c + r*0x10 + c*4).
void NiCamera_UpdateWorldToCamera(fnvg::Mem m, fnvg::gaddr self) {
    // Rotation columns (GetCol): col0=kWorldPosition {m[0][0],m[1][0],m[2][0]}, col1=kUp, col2=kRight.
    const float D0 = m.f32(self + 0x68u), D1 = m.f32(self + 0x74u), D2 = m.f32(self + 0x80u); // kWorldPosition
    const float U0 = m.f32(self + 0x6cu), U1 = m.f32(self + 0x78u), U2 = m.f32(self + 0x84u); // kUp
    const float G0 = m.f32(self + 0x70u), G1 = m.f32(self + 0x7cu), G2 = m.f32(self + 0x88u); // kRight
    const float L0 = m.f32(self + 0x8cu), L1 = m.f32(self + 0x90u), L2 = m.f32(self + 0x94u); // kLoc (translate)

    // Negated dot products (double accumulate ((a*b + a*b) + a*b), round to float, then negate).
    const float fRightDot = -(float)(((double)L0 * G0 + (double)L1 * G1) + (double)L2 * G2);
    const float fUpDot    = -(float)(((double)L0 * U0 + (double)L1 * U1) + (double)L2 * U2);
    const float fDirDot   = -(float)(((double)L2 * D2) + (((double)L0 * D0) + ((double)L1 * D1))); // z-term FIRST (lifted prologue order)

    // Frustum bounds.
    const float Left = m.f32(self + 0xdcu), Right = m.f32(self + 0xe0u);
    const float Top = m.f32(self + 0xe4u), Bottom = m.f32(self + 0xe8u);
    const float Near = m.f32(self + 0xecu), Far = m.f32(self + 0xf0u);
    const float fRpL = (float)((double)Right + (double)Left);        // R + L
    const float fBpT = (float)((double)Bottom + (double)Top);        // B + T
    const float fInvRmL = (float)(1.0 / ((double)Right - (double)Left));
    const float fInvTmB = (float)(1.0 / ((double)Top - (double)Bottom));
    const float fInvFmN = (float)(1.0 / ((double)Far - (double)Near));
    const double k2 = m.f64(0x1011590u);  // = 2.0

    const bool ortho = m.u8(self + 0xf4u) != 0;

    auto st = [&](uint32_t off, float v) { m.st<float>(self + off, v); };

    if (ortho) {
        const float f2RmL = (float)(k2 * (double)fInvRmL);
        const float f2TmB = (float)(k2 * (double)fInvTmB);
        const float fA = (float)((double)fRpL * (double)fInvRmL);
        const float fB = (float)((double)fBpT * (double)fInvTmB);
        // row0 = kRight * f2RmL ; [0][3] = fA + fRightDot*f2RmL
        st(0x9cu, (float)((double)G0 * (double)f2RmL));
        st(0xa0u, (float)((double)G1 * (double)f2RmL));
        st(0xa4u, (float)((double)G2 * (double)f2RmL));
        st(0xa8u, (float)((double)fA + (double)fRightDot * (double)f2RmL));
        // row1 = kUp * f2TmB ; [1][3] = fB + fUpDot*f2TmB
        st(0xacu, (float)((double)U0 * (double)f2TmB));
        st(0xb0u, (float)((double)U1 * (double)f2TmB));
        st(0xb4u, (float)((double)U2 * (double)f2TmB));
        st(0xb8u, (float)((double)fB + (double)fUpDot * (double)f2TmB));
        // row2 = kWorldPosition * fInvFmN ; [2][3] = fDirDot*fInvFmN + (-Near)*fInvFmN
        st(0xbcu, (float)((double)D0 * (double)fInvFmN));
        st(0xc0u, (float)((double)D1 * (double)fInvFmN));
        st(0xc4u, (float)((double)D2 * (double)fInvFmN));
        // [2][3]: the exe rounds -Near*fInvFmN to FLOAT (fstp [esp+0x20]) before adding to fInvFmN*fDirDot.
        const float negNearInvFmN = (float)((-(double)Near) * (double)fInvFmN);
        st(0xc8u, (float)((double)fInvFmN * (double)fDirDot + (double)negNearInvFmN));
        // row3 = (0,0,0,1)
        st(0xccu, 0.0f); st(0xd0u, 0.0f); st(0xd4u, 0.0f); st(0xd8u, 1.0f);
    } else {
        // PERSPECTIVE branch — transcribed from guest_fc_perspective.md (symx87.py symbolic store list).
        // Scale factors are pre-rounded floats (each f32{}); the two products per entry accumulate in double and
        // round once at the store. Operand order is the exe's exactly (makes NaN selection match too).
        // fDirDot/fRightDot/fUpDot are already the NEGATED prologue dots (= -(Loc·col0/2/1)).
        const float sRmL2 = (float)((double)fInvRmL * k2);             // f32{invRmL * 2}
        const float aRmL  = (float)((double)fInvRmL * -(double)fRpL);  // f32{invRmL * -(R+L)}
        const float sTmB2 = (float)(k2 * (double)fInvTmB);             // f32{2 * invTmB}
        const float aTmB  = (float)((double)fInvTmB * -(double)fBpT);  // f32{invTmB * -(B+T)}
        const float fFz   = (float)((double)Far * (double)fInvFmN);    // f32{fF * invFmN}
        const float negNearFFz = (float)(-(double)Near * (double)fFz); // f32{-fN * (fF*invFmN)}
        // row 0
        st(0x9cu, (float)((double)G0 * sRmL2 + (double)aRmL * D0));              // [0][0] = G0*sRmL2 + aRmL*D0
        st(0xa0u, (float)((double)aRmL * D1 + (double)sRmL2 * G1));              // [0][1] = aRmL*D1 + sRmL2*G1
        st(0xa4u, (float)((double)aRmL * D2 + (double)sRmL2 * G2));              // [0][2]
        st(0xa8u, (float)((double)sRmL2 * fRightDot + (double)aRmL * fDirDot));  // [0][3]
        // row 1
        st(0xacu, (float)((double)aTmB * D0 + (double)sTmB2 * U0));              // [1][0] = aTmB*D0 + sTmB2*U0
        st(0xb0u, (float)((double)aTmB * D1 + (double)sTmB2 * U1));              // [1][1]
        st(0xb4u, (float)((double)aTmB * D2 + (double)sTmB2 * U2));              // [1][2]
        st(0xb8u, (float)((double)aTmB * fDirDot + (double)sTmB2 * fUpDot));     // [1][3]
        // row 2 = (fF*invFmN) * col0
        st(0xbcu, (float)((double)fFz * D0));                                   // [2][0]
        st(0xc0u, (float)((double)fFz * D1));                                   // [2][1]
        st(0xc4u, (float)((double)fFz * D2));                                   // [2][2]
        st(0xc8u, (float)((double)fFz * fDirDot + (double)negNearFFz));         // [2][3]
        // row 3 = col0 (kWorldPosition); [3][3] = -dirDot
        st(0xccu, D0); st(0xd0u, D1); st(0xd4u, D2); st(0xd8u, fDirDot);         // [3][*]
    }
}

}  // namespace fnvg::hand
