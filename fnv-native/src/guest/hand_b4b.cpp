// Guest-layout hand-port batch 4 — branched set B (fork). Ground truth = lifted f_XXXXXXXX in guest_hand_batch4.md.
// x87 runs in double, rf() at float stores; SSE ops are single-precision per lane. -ffp-contract=off. Verify: guestoracle.py --hand.
#include "fnvg/guest.h"

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00dabed0  hkpGskBaseAgent::WarpTime(hkTime expected, hkTime value, const CollisionAgentContext&) -> void. __thiscall.
// fucompp m_timeOfSeparatingNormal(@0x18) vs expected: if equal -> m_time=value; else -> m_time=DAT_01012054, m_separatingNormal(@0x20)=0.
// (equal path is fall-through; jp taken on not-equal OR unordered — matches C float == returning false for NaN.)
void hkpGskBaseAgent_WarpTime(fnvg::Mem m, fnvg::gaddr self, float expected, float value, fnvg::gaddr context) {
    (void)context;
    const float mtime = m.f32(self + 0x18u);
    if (mtime == expected) {
        m.st<float>(self + 0x18u, rf((double)value));                  // fld [ebp+0xc]; fstp [ecx+0x18]
    } else {
        m.st<float>(self + 0x18u, rf((double)m.f32(0x01012054u)));     // fld [0x1012054]; fstp [ecx+0x18]
        for (uint32_t i = 0; i < 16u; i += 4u) m.st<uint32_t>(self + 0x20u + i, 0u); // xorps; movaps [ecx+0x20]
    }
}

// @fnv 0x0060c410  Runtime_FillFloatRange(float* afDest, unsigned auiCount, float* afValue) -> void. __cdecl (no self).
// while (count > 0) { *dest = *value; count--; dest += 4; }  value pointer fixed; re-read each iter (matches fld [eax]).
void Runtime_FillFloatRange(fnvg::Mem m, fnvg::gaddr afDest, uint32_t auiCount, fnvg::gaddr afValue) {
    while (auiCount > 0u) {                                            // cmp [ebp+0xc],0; jbe exit (unsigned)
        m.st<float>(afDest, rf((double)m.f32(afValue)));              // fld [eax]; fstp [edx]
        auiCount -= 1u;
        afDest += 4u;
    }
}

// @fnv 0x00a57d60  NiBSplineInterpolator::GetInterpolatorTimeRange(float& fBegin, float& fEnd) const -> void. __thiscall.
// if ((double)*fBegin == DAT_010231b0 (qword) && (double)*fEnd == DAT_010241b0 (qword)) *fBegin=*fEnd=0;
// else { *fBegin = m_fStartTime(@0xc); *fEnd = m_fEndTime(@0x10); }  (both fcomp against 8-byte double constants.)
void NiBSplineInterpolator_GetInterpolatorTimeRange(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr fBegin, fnvg::gaddr fEnd) {
    const double b = (double)m.f32(fBegin);
    const double e = (double)m.f32(fEnd);
    if (b == m.f64(0x010231b0u) && e == m.f64(0x010241b0u)) {
        m.st<float>(fBegin, 0.0f);                                     // fst [edx]
        m.st<float>(fEnd, 0.0f);                                       // fstp [esi]
    } else {
        m.st<float>(fBegin, rf((double)m.f32(self + 0x0cu)));          // m_fStartTime
        m.st<float>(fEnd,   rf((double)m.f32(self + 0x10u)));          // m_fEndTime
    }
}

// @fnv 0x00c9dd30 args=r0x80:f  hkpBoxShape::getCollisionSpheresImpl(LocalM128* sphereBuffer) const -> gaddr. __thiscall. SSE (single).
// v = { halfExtents.x@0x20, .y@0x24, .z@0x28, m_radius@0x10 }. For k=0..3: sphereBuffer[k*0x20] = DAT[k*0x20]*v,
// sphereBuffer[k*0x20+0x10] = DAT[k*0x20+0x10]*v (componentwise mulps, DAT @0x010c7030). Returns sphereBuffer.
// NOTE for engine-port: writes 8 vectors = 0x80 bytes; the param region (listed 64B) must be sized >= 0x80.
fnvg::gaddr hkpBoxShape_getCollisionSpheresImpl(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr sphereBuffer) {
    const float v0 = m.f32(self + 0x20u);
    const float v1 = m.f32(self + 0x24u);
    const float v2 = m.f32(self + 0x28u);
    const float v3 = m.f32(self + 0x10u);   // m_radius -> w lane
    const fnvg::gaddr DAT = 0x010c7030u;
    for (uint32_t k = 0; k < 4u; ++k) {
        const fnvg::gaddr src   = DAT + k * 0x20u;
        const fnvg::gaddr a_dst = sphereBuffer + k * 0x20u;           // movaps [esi+ecx]
        const fnvg::gaddr b_dst = sphereBuffer + k * 0x20u + 0x10u;   // movaps [edx]
        m.st<float>(a_dst + 0x0u, m.f32(src + 0x0u) * v0);            // mulps xmm2(=[ecx]), xmm1(=v)
        m.st<float>(a_dst + 0x4u, m.f32(src + 0x4u) * v1);
        m.st<float>(a_dst + 0x8u, m.f32(src + 0x8u) * v2);
        m.st<float>(a_dst + 0xcu, m.f32(src + 0xcu) * v3);
        m.st<float>(b_dst + 0x0u, m.f32(src + 0x10u) * v0);           // mulps xmm0(=[ecx+0x10]), xmm1(=v)
        m.st<float>(b_dst + 0x4u, m.f32(src + 0x14u) * v1);
        m.st<float>(b_dst + 0x8u, m.f32(src + 0x18u) * v2);
        m.st<float>(b_dst + 0xcu, m.f32(src + 0x1cu) * v3);
    }
    return sphereBuffer;
}

}  // namespace fnvg::hand
