// Guest-layout hand-port batch 15 (set EC). Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch15.md.
// x87-double intermediates, rf() at float stores; -ffp-contract=off. fld/fstp dword float copies are bit-exact via
// raw u32 (exponent/mantissa preserved; cf. CTreeEngine_GetSize).
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00de8780 args=r0x10:i ret=int  FUN_00de8780_cls::HasNoNaNOrInf(pResult) -> gaddr(=pResult). __thiscall. x87.
// m_fValues@0x0 is 16 floats. For i in 0..15: if (bits(this[i]) & 0x7f800000) == 0x7f800000 (exponent all-ones ->
// NaN or Inf): *pResult = 0, return pResult. If none hit: *pResult = 1, return pResult. (The fld/fstp roundtrip
// leaves the exponent bits untouched, so the mask test reads the stored float bits directly.)
fnvg::gaddr HasNoNaNOrInf(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr pResult) {
    for (int32_t i = 0; i < 16; ++i) {
        if ((m.u32(self + (uint32_t)i * 4u) & 0x7f800000u) == 0x7f800000u) {  // cmp edx, 0x7f800000; je
            m.st<uint8_t>(pResult, 0u);
            return pResult;
        }
    }
    m.st<uint8_t>(pResult, 1u);
    return pResult;
}

// @fnv 0x00e43c30 ret=x87 ptrs=0x1c args=r0x40:i,r0x3c:i  FUN_00e43c30::GetGearRatio(pUnused, pState) -> float(ST0).
// __thiscall. x87. hkpVehicleDefaultTransmission::getCurrentRatio. self fields: m_fPrimaryRatio@0x10,
// m_fReverseRatio@0x18, m_pfGearRatios@0x1c. Branch on pState[0xd] (m_reverse byte):
//   != 0 (reverse): fRatio = -m_fReverseRatio (fchs, exact).
//   == 0 (gear):    fRatio = m_pfGearRatios[(int8_t)pState[0xe]]  -- SIGNED byte index (movsx).
// return rf( m_fPrimaryRatio * fRatio ). Each fRatio is fstp'd to a float then reloaded before the fmul. pUnused unused.
// FLAG: gear index is a signed byte (-128..127) into the m_pfGearRatios@0x1c pool -> harness must bound/size it.
float GetGearRatio(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr pUnused, fnvg::gaddr pState) {
    (void)pUnused;
    float fRatio;
    if (m.u8(pState + 0xdu) != 0u) {                                   // cmp byte [pState+0xd],0; jne (fall-through)
        fRatio = -m.f32(self + 0x18u);                                 // fld [+0x18]; fchs; fstp dword
    } else {
        const int32_t idx = (int32_t)(int8_t)m.u8(pState + 0xeu);      // movsx eax, byte [pState+0xe]
        const fnvg::gaddr ratios = m.u32(self + 0x1cu);                // m_pfGearRatios pointer leaf
        fRatio = m.f32(ratios + (uint32_t)idx * 4u);                   // fld [edx + 4*eax]; fstp dword
    }
    return rf((double)m.f32(self + 0x10u) * (double)fRatio);           // fld [+0x10]; fmul fRatio; fstp->fld->ST0
}

// @fnv 0x00e4dd90 args=r0x10:f ptrs=0xc  FUN_00e4dd90::getHitFractions(output) -> void. __thiscall. x87.
// hkKdTreeCpuBroadphaseBundleCastCollector::getHitFractions. if (this[0xc] != 0) { p = *(this[0xc] + 0xc4);
//   output[0]=*(p+0x10); output[1]=*(p+0x70); output[2]=*(p+0xd0); output[3]=*(p+0x130); }  else no writes.
// The lifted re-resolves this[0xc] and its [+0xc4] pointer before each store (idempotent — mirrored here). fld/fstp
// float copies -> raw u32. NOTE: two-level pointer chain this[0xc] -> [+0xc4] -> floats; ptrs=0xc marks the first leaf,
// the harness must also resolve the nested +0xc4 pointer.
void getHitFractions(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr output) {
    if (m.u32(self + 0xcu) != 0u) {                                    // cmp dword [this+0xc],0; je (skip)
        fnvg::gaddr p = m.u32(m.u32(self + 0xcu) + 0xc4u);
        m.st<uint32_t>(output + 0x0u, m.u32(p + 0x10u));
        p = m.u32(m.u32(self + 0xcu) + 0xc4u);                         // re-resolve (matches lifted)
        m.st<uint32_t>(output + 0x4u, m.u32(p + 0x70u));
        p = m.u32(m.u32(self + 0xcu) + 0xc4u);
        m.st<uint32_t>(output + 0x8u, m.u32(p + 0xd0u));
        p = m.u32(m.u32(self + 0xcu) + 0xc4u);
        m.st<uint32_t>(output + 0xcu, m.u32(p + 0x130u));
    }
}

}  // namespace fnvg::hand
