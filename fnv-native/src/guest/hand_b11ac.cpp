// Guest-layout hand-port batch 11 (set AC): hkMatrix3::invert + NiControllerSequence::ComputeScaledTime.
// Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch11.md. SSE single / x87 double, rf() at float stores.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00cd4f10  hkMatrix3::invert(float epsilon) -> int32_t. __thiscall. SSE cross-products + x87 det compare.
// r0=col1×col2, r1=col2×col0, r2=col0×col1 (shuffle form); det=dot3(col0,r0). If |det| > epsilon³ (x87 double):
// cols = (DAT_01012068/det)·r{0,1,2}, then transpose(), return 0; else return 1. NaN det -> 1. Single-precision.
int32_t hkMatrix3_invert(fnvg::Mem m, fnvg::gaddr self, float epsilon) {
    float c0[4], c1[4], c2[4];
    for (uint32_t l = 0; l < 4u; ++l) {
        c0[l] = m.f32(self + 0x00u + l * 4u);
        c1[l] = m.f32(self + 0x10u + l * 4u);
        c2[l] = m.f32(self + 0x20u + l * 4u);
    }
    // cross products, exe operand order: rX[k] = (first-shuf * )  -  (second-shuf * )
    float r0[4], r1[4], r2[4];
    r0[0] = c2[2] * c1[1] - c2[1] * c1[2]; r0[1] = c2[0] * c1[2] - c2[2] * c1[0];
    r0[2] = c2[1] * c1[0] - c2[0] * c1[1]; r0[3] = c2[3] * c1[3] - c2[3] * c1[3];
    r1[0] = c2[1] * c0[2] - c2[2] * c0[1]; r1[1] = c2[2] * c0[0] - c2[0] * c0[2];
    r1[2] = c2[0] * c0[1] - c2[1] * c0[0]; r1[3] = c2[3] * c0[3] - c2[3] * c0[3];
    r2[0] = c0[1] * c1[2] - c0[2] * c1[1]; r2[1] = c0[2] * c1[0] - c0[0] * c1[2];
    r2[2] = c0[0] * c1[1] - c0[1] * c1[0]; r2[3] = c0[3] * c1[3] - c0[3] * c1[3];
    const float p0 = c0[0] * r0[0], p1 = c0[1] * r0[1], p2 = c0[2] * r0[2];
    const float det = p2 + (p1 + p0);                     // dot3 order [2]+([1]+[0])
    const float absdet = fabsf(det);
    const double eps = (double)epsilon;
    const double eps3 = eps * (eps * eps);
    if (!((double)absdet > eps3)) return 1;               // |det| <= eps³ or NaN -> singular
    const float dinv = m.f32(0x01012068u) / det;
    float c0n[4], c1n[4], c2n[4];
    for (uint32_t l = 0; l < 4u; ++l) { c0n[l] = dinv * r0[l]; c1n[l] = r1[l] * dinv; c2n[l] = r2[l] * dinv; }
    // store = transpose([c0n, c1n, c2n]): off-diagonal pairs swapped
    m.st<float>(self + 0x00u, c0n[0]); m.st<float>(self + 0x04u, c1n[0]); m.st<float>(self + 0x08u, c2n[0]); m.st<float>(self + 0x0cu, c0n[3]);
    m.st<float>(self + 0x10u, c0n[1]); m.st<float>(self + 0x14u, c1n[1]); m.st<float>(self + 0x18u, c2n[1]); m.st<float>(self + 0x1cu, c1n[3]);
    m.st<float>(self + 0x20u, c0n[2]); m.st<float>(self + 0x24u, c1n[2]); m.st<float>(self + 0x28u, c2n[2]); m.st<float>(self + 0x2cu, c2n[3]);
    return 0;
}

// @fnv 0x00a30970  NiControllerSequence::ComputeScaledTime(float fTime, bool bStoreLastTime) -> float(ST0). __thiscall. x87.
// delta = (m_fLastTime@0x34 == -FLT_MAX@0x10241b0) ? fTime : rf(fTime - m_fLastTime); base = that case ? 0 : m_fWAL@0x38.
// accumulated = rf(m_fFrequency@0x28·delta + base). If m_eAnimationCycleType@0x24==0: wrap into [firstKey@0x2c,lastKey@0x30].
// Clamp to [firstKey,lastKey]. If bStoreLastTime: m_fWAL=accumulated, m_fLastTime=fTime, m_fScaledLastTime@0x3c=scaled.
float NiControllerSequence_ComputeScaledTime(fnvg::Mem m, fnvg::gaddr self, float fTime, uint32_t bStoreLastTime) {
    const float mLastTime = m.f32(self + 0x34u);
    const float mWAL = m.f32(self + 0x38u);
    const float mFreq = m.f32(self + 0x28u);
    const float firstKey = m.f32(self + 0x2cu);
    const float lastKey = m.f32(self + 0x30u);
    const double DAT = m.f64(0x010241b0u);                // -FLT_MAX sentinel
    float delta, base;
    if ((double)mLastTime == DAT) { base = 0.0f; delta = fTime; }
    else { base = mWAL; delta = rf((double)fTime - (double)mLastTime); }
    const float accumulated = rf((double)mFreq * (double)delta + (double)base);
    float scaled = accumulated;
    if (m.u32(self + 0x24u) == 0u) {
        const float duration = rf((double)lastKey - (double)firstKey);
        if (duration != 0.0f) {
            scaled = rf((double)scaled - (double)firstKey);
            if (scaled == duration) scaled = lastKey;
            else scaled = rf(fmod((double)scaled, (double)duration) + (double)firstKey);
            if (scaled < firstKey) scaled = rf((double)scaled + (double)duration);
        } else {
            scaled = firstKey;
        }
    }
    if (scaled > lastKey) scaled = lastKey;
    else if (scaled < firstKey) scaled = firstKey;
    if (bStoreLastTime != 0u) {
        m.st<float>(self + 0x38u, accumulated);
        m.st<float>(self + 0x34u, fTime);
        m.st<float>(self + 0x3cu, scaled);
    }
    return scaled;
}

}  // namespace fnvg::hand
