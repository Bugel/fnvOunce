// Guest-layout hand-port batch 9 (set T) — getScaleInfo + SetInterpsWeightAndTime. Ground truth = lifted
// f_XXXXXXXX + per-path symx87 in guest_hand_batch9.md. x87 double intermediates, rf() at float stores. -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00e07b90 args=r0x90:f,r0x40:f  hkpMoppDefaultAssembler_getScaleInfo(bounds, result) -> void. __stdcall (no self). x87+SSE.
// result.xyz = bounds.min (minX@0xc, minY@0x14, minZ@0x1c); result.w@0xc = rf((254.0/(double)fle) * 65536.0), where
// fle = largest of the 3 extents (each rf(max-min)) via the exe's fcom/jnp idiom: branch1 keeps extent unless
// (extent < gMod@0x1012060); branches 2/3 keep extent unless (fle > extent) — NaN -> keep extent (store). 8 paths.
void hkpMoppDefaultAssembler_getScaleInfo(fnvg::Mem m, fnvg::gaddr bounds, fnvg::gaddr result) {
    const float minX = m.f32(bounds + 0x0cu);
    const float minY = m.f32(bounds + 0x14u);
    const float minZ = m.f32(bounds + 0x1cu);
    m.st<uint32_t>(result + 0x0u, m.u32(bounds + 0x0cu));   // minCorner.x (w@0xc overwritten below)
    m.st<uint32_t>(result + 0x4u, m.u32(bounds + 0x14u));   // minCorner.y
    m.st<uint32_t>(result + 0x8u, m.u32(bounds + 0x1cu));   // minCorner.z
    const double gMod = m.f64(0x01012060u);
    float fle = 0.0f;
    const float ex = rf((double)m.f32(bounds + 0x10u) - (double)minX);   // maxX - minX
    if (!((double)ex < gMod)) fle = ex;                                   // branch 1: !(ex < gMod)  (NaN -> store)
    const float ey = rf((double)m.f32(bounds + 0x18u) - (double)minY);   // maxY - minY
    if (!(fle > ey)) fle = ey;                                           // branch 2: !(fle > ey)   (NaN -> store)
    const float ez = rf((double)m.f32(bounds + 0x20u) - (double)minZ);   // maxZ - minZ
    if (!(fle > ez)) fle = ez;                                           // branch 3
    const double k254 = m.f64(0x010ea5c8u);                              // 254.0
    const double k65536 = m.f64(0x0108e058u);                            // 65536.0
    m.st<float>(result + 0xcu, rf((k254 / (double)fle) * k65536));       // fdivr then fmul (double), round at store
}

// @fnv 0x00a32290  NiControllerSequence::SetInterpsWeightAndTime(fWeight, fEaseSpinner, fTime) -> void. __thiscall. x87.
// Loop i in [0, m_0c@0xc): pElem=(*(self+0x14))+i*0x10; pNode=*(pElem+8); if pNode: slot=*(pElem+0xc)(byte);
//   if (pNode[0xe]==1 && slot==pNode[0xf]) pNode[0x20]=fTime; else { sub=(*(pNode+0x14))+slot*0x18; sub[0x14]=fTime;
//   sub[0x4]=fWeight; sub[0x10]=fEaseSpinner; pNode[0xc]|=4; pNode[0x24]=pNode[0x28]=pNode[0x2c]=DAT(-FLT_MAX@0x1015f5c) }.
// Args fWeight/fEaseSpinner/fTime are fld'd -> MUST be float params. FIXTURE: chases pool pointers (arr/pNode/sub).
void NiControllerSequence_SetInterpsWeightAndTime(fnvg::Mem m, fnvg::gaddr self,
                                                  float fWeight, float fEaseSpinner, float fTime) {
    const uint32_t count = m.u32(self + 0xcu);
    const float DAT = m.f32(0x01015f5cu);                 // -FLT_MAX
    const fnvg::gaddr arr = m.ptr(self + 0x14u);
    for (uint32_t i = 0; i < count; ++i) {
        const fnvg::gaddr pElem = arr + i * 0x10u;
        const fnvg::gaddr pNode = m.ptr(pElem + 0x8u);
        if (pNode == 0u) continue;
        const uint32_t slot = m.u8(pElem + 0xcu);
        if (m.u8(pNode + 0xeu) == 1u && slot == m.u8(pNode + 0xfu)) {
            m.st<float>(pNode + 0x20u, fTime);
        } else {
            const fnvg::gaddr sub = m.ptr(pNode + 0x14u) + slot * 0x18u;
            m.st<float>(sub + 0x14u, fTime);
            m.st<float>(sub + 0x04u, fWeight);
            m.st<float>(sub + 0x10u, fEaseSpinner);
            m.st<uint8_t>(pNode + 0xcu, (uint8_t)(m.u8(pNode + 0xcu) | 0x4u));
            m.st<float>(pNode + 0x24u, DAT);
            m.st<float>(pNode + 0x28u, DAT);
            m.st<float>(pNode + 0x2cu, DAT);
        }
    }
}

}  // namespace fnvg::hand
