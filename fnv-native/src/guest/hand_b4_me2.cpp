// Guest-layout hand-port batch 4 — my symx87-assisted branched targets. Ground truth = per-path symx87 store
// lists + lifted listings in guest_hand_batch4.md. x87 double intermediates, rf() at float stores; -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00a6faf0  NiCamera::UpdateViewFrustum(const NiFrustum& frustum) -> void. __thiscall. x87 model, 4 paths.
// self NiCamera: m_kViewFrustum L@0xdc R@0xe0 T@0xe4 B@0xe8 Near@0xec Far@0xf0 ortho(byte)@0xf4;
//   m_fMinNearPlaneDist@0xf8, m_fMaxFarNearRatio@0xfc. frustum src (28B): L@0 R@4 T@8 B@c Near@0x10 Far@0x14 ortho@0x18.
// Near plane clamped twice: near = max(f32{Far/maxFNRatio}, Near_src); then near = max(near, minNearPlaneDist).
// Both compares use the exe's fcom/jne: on unordered (NaN) the jump is taken -> value kept (C '>' gives the same).
void NiCamera_UpdateViewFrustum(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr frustum) {
    const float near0 = m.f32(frustum + 0x10u);                                       // f32{arg0[0x10]}
    const float div   = rf((double)m.f32(frustum + 0x14u) / (double)m.f32(self + 0xfcu)); // f32{Far / maxFarNearRatio}
    float nearP = (div > near0) ? div : near0;                                        // jne @line19 (NaN -> near0)
    const float minNear = m.f32(self + 0xf8u);
    if (minNear > nearP) nearP = minNear;                                             // jne @line30 (NaN -> keep)
    m.st<float>(self + 0xecu, nearP);
    m.st<uint32_t>(self + 0xdcu, m.u32(frustum + 0x00u));   // Left   (fld/fstp float round-trip = bit copy)
    m.st<uint32_t>(self + 0xe0u, m.u32(frustum + 0x04u));   // Right
    m.st<uint32_t>(self + 0xe4u, m.u32(frustum + 0x08u));   // Top
    m.st<uint32_t>(self + 0xe8u, m.u32(frustum + 0x0cu));   // Bottom
    m.st<uint32_t>(self + 0xf0u, m.u32(frustum + 0x14u));   // Far
    m.st<uint8_t>(self + 0xf4u, m.u8(frustum + 0x18u));     // orthographic flag byte
}

}  // namespace fnvg::hand
