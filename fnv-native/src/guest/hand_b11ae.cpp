// Guest-layout hand-port batch 11 set AE. Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch11.md.
// x87 = double intermediates, rf() at float stores; -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00d59060 size=0x44 ptrs=0x40 args=r0x40:i,i,r0x100:f  hkpConvexVerticesShape::GetVerticesFromIds(ids, numIds, verticesOut) -> void.
// __thiscall. Per id (u16): fv = m_data(@self+0x40)[id>>2] (stride 0x30); lane a = id&3; out.{x,y,z} = fv.{X@0,Y@0x10,Z@0x20}[a];
// out.w = id|0x3f000000. (exe unrolls by 4 + remainder; a plain per-id loop is identical, each out[i] independent.)
// FIXTURE: ids (count*2 u16) + verticesOut (count*0x10) are count-dependent; m_data@0x40 chases to a FourVectors pool.
void hkpConvexVerticesShape_GetVerticesFromIds(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr ids,
                                               int32_t numIds, fnvg::gaddr verticesOut) {
    const fnvg::gaddr mdata = m.u32(self + 0x40u);
    for (int32_t i = 0; i < numIds; ++i) {
        const uint32_t vid = m.u16(ids + (uint32_t)i * 2u);
        const fnvg::gaddr fv = mdata + (vid >> 2) * 0x30u;
        const uint32_t a = vid & 3u;
        const fnvg::gaddr v = verticesOut + (uint32_t)i * 0x10u;
        m.st<uint32_t>(v + 0x0u, m.u32(fv + 0x00u + a * 4u));   // x = m_uiX[a]
        m.st<uint32_t>(v + 0x4u, m.u32(fv + 0x10u + a * 4u));   // y = m_uiY[a]
        m.st<uint32_t>(v + 0x8u, m.u32(fv + 0x20u + a * 4u));   // z = m_uiZ[a]
        m.st<uint32_t>(v + 0xcu, vid | 0x3f000000u);           // w = setInt24W(id)
    }
}

// @fnv 0x00ae9b50  BSGameSound::CanPlayNow(int mask, float afTime) -> uint8_t(al). __thiscall. x87.
// iWeatherFlags@0x30, fBeginTime@0x28, fEndTime@0x2c. _gModifierZero@0x1012060 (dbl, =0), 0.09375@0x1034200 (dbl).
// Weather-mask gate, then (if |fEnd-fBegin| >= 0.09375) a begin/end/afTime window test. C compares match fcom NaN semantics.
uint8_t BSGameSound_CanPlayNow(fnvg::Mem m, fnvg::gaddr self, int32_t mask, float afTime) {
    const int32_t weather = (int32_t)m.u32(self + 0x30u);
    if ((weather & mask) == 0 && weather != 0 && mask != 0)
        return 0u;
    const float fBegin = m.f32(self + 0x28u);
    const float fEnd = m.f32(self + 0x2cu);
    float fSpan = rf((double)fEnd - (double)fBegin);
    if ((double)fSpan < m.f64(0x01012060u)) fSpan = rf((double)fSpan * -1.0);   // abs (fSpan<0 -> negate)
    if ((double)fSpan >= m.f64(0x01034200u)) {
        const double at = (double)afTime, fb = (double)fBegin, fe = (double)fEnd;
        if ((fb < fe && (fb > at || fe < at)) || (fb > fe && fb > at && fe < at))
            return 0u;
    }
    return 1u;
}

// @fnv 0x00a7ec90 args=r0x60:f,f,r0x60:f,i  AddScaledPoints(NiPoint3* dest, float scale, const NiPoint3* src, uint count) -> void. __cdecl. x87.
// For each of count NiPoint3 (stride 0xc): dest.c = rf(dest.c + rf(src.c * scale)) per component. scale fld'd -> float param.
// The exe unrolls by 4 with per-lane add-operand-order variation; this uses uniform (dest + prod) -> value-exact, NaN-only
// diffs on the lanes the exe does (prod + dest) => NaN-commutative caveat class. FIXTURE: dest/src count-dependent (count*0xc).
void AddScaledPoints(fnvg::Mem m, fnvg::gaddr dest, float scale, fnvg::gaddr src, uint32_t count) {
    const double sc = (double)scale;
    for (uint32_t i = 0; i < count; ++i) {
        const fnvg::gaddr d = dest + i * 0xcu;
        const fnvg::gaddr s = src + i * 0xcu;
        for (uint32_t c = 0; c < 0xcu; c += 4u) {
            const float prod = rf((double)m.f32(s + c) * sc);
            m.st<float>(d + c, rf((double)m.f32(d + c) + (double)prod));
        }
    }
}

}  // namespace fnvg::hand
