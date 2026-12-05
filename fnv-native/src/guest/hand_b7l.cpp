// Guest-layout hand-port batch 7 (set L) — 5 x87 leaves. Ground truth = lifted f_XXXXXXXX + per-path symx87 in
// guest_hand_batch7.md. x87 runs in double, rf() at float stores; -ffp-contract=off. Verify with tools/guestoracle.py --hand.
// Each @fnv section is its one entry function (no shared preludes needed here).
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00cd8100  Shape_00cd8100_cls::GetAabb(const Vec* t, float afTolerance, Aabb* apAabb) -> void. __thiscall.
// r = rf(self.m_fSphereRadius@0x10 + afTolerance) [x87 double add]; then SSE single: apAabb[0]=t->m_pos@0x30 - r,
// apAabb[0x10]= r + t->m_pos (per lane; exe reloads m_pos before the add).
void Shape_00cd8100_GetAabb(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr t, float afTolerance, fnvg::gaddr apAabb) {
    const float r = rf((double)m.f32(self + 0x10u) + (double)afTolerance);
    float p[4];
    for (uint32_t l = 0; l < 4u; ++l) p[l] = m.f32(t + 0x30u + l * 4u);
    for (uint32_t l = 0; l < 4u; ++l) m.st<float>(apAabb + 0x00u + l * 4u, p[l] - r);   // subps: m_pos - r
    for (uint32_t l = 0; l < 4u; ++l) p[l] = m.f32(t + 0x30u + l * 4u);                  // exe reloads [eax+0x30]
    for (uint32_t l = 0; l < 4u; ++l) m.st<float>(apAabb + 0x10u + l * 4u, r + p[l]);    // addps: r + m_pos
}

// @fnv 0x005ac150 size=0x18 args=r0x18:p  SL_standin::SCRIPT_LOCAL_SCRIPT_LOCAL(SL_standin* apCopy) -> gaddr(self). __thiscall.
// Copy ctor (decomp "zeroes" comment is WRONG — lifted copies): self[0x10]=apCopy[0x10] (byte), self[0]=apCopy[0]
// (u32), self[8]=apCopy[8] (qword/double). Returns self. (regions were None → size=/args= from the listing.)
fnvg::gaddr SL_standin_SCRIPT_LOCAL(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr apCopy) {
    m.st<uint8_t>(self + 0x10u, m.u8(apCopy + 0x10u));
    m.st<uint32_t>(self + 0x00u, m.u32(apCopy + 0x00u));
    uint64_t dq = m.ld<uint64_t>(apCopy + 0x08u);                  // fld/fstp QWORD quiets an sNaN double (bit 51)
    if ((dq & 0x7fffffffffffffffull) > 0x7ff0000000000000ull) dq |= 0x0008000000000000ull;  // NaN -> set quiet bit
    m.st<uint64_t>(self + 0x08u, dq);
    return self;
}

// @fnv 0x00cfcba0  Cls_cfcba0::hkpManifoldPointAddedEvent ctor -> gaddr(self). __thiscall, 10 stack args (ret 0x28).
// Field stores (projectedVelocity copied as float bits); self.unk32 = (contactMgr->unk08==0) ? contactMgr->unk12 : 0.
fnvg::gaddr Cls_cfcba0_hkpManifoldPointAddedEvent(
        fnvg::Mem m, fnvg::gaddr self,
        uint32_t contactPointId, fnvg::gaddr contactMgr, uint32_t collisionInput, uint32_t collisionOutput,
        uint32_t a4, uint32_t b, uint32_t cp, uint32_t gskCache, uint32_t a8, float projectedVelocity) {
    m.st<uint32_t>(self + 0x04u, b);                    // unk04 = b
    m.st<uint32_t>(self + 0x00u, a4);                   // unk00 = a4
    m.st<uint32_t>(self + 0x08u, 1u);                   // unk08 = 1
    m.st<float>(self + 0x1cu, projectedVelocity);       // unk1c = projectedVelocity (fld/fstp float copy; param MUST be float)
    m.st<uint32_t>(self + 0x14u, gskCache);             // unk14 = gskCache
    m.st<uint32_t>(self + 0x10u, cp);                   // unk10 = cp
    m.st<uint32_t>(self + 0x28u, collisionInput);       // unk28 = collisionInput
    m.st<uint32_t>(self + 0x18u, a8);                   // unk18 = a8
    m.st<uint32_t>(self + 0x2cu, collisionOutput);      // unk2c = collisionOutput
    m.st<uint32_t>(self + 0x24u, contactMgr);           // unk24 = contactMgr
    m.st<uint32_t>(self + 0x20u, 0u);                   // unk20 = 0
    m.st<uint16_t>(self + 0x30u, (uint16_t)contactPointId);
    if (m.u32(contactMgr + 0x8u) == 0u)
        m.st<uint16_t>(self + 0x32u, m.u16(contactMgr + 0x12u));
    else
        m.st<uint16_t>(self + 0x32u, 0u);
    return self;
}

// @fnv 0x00653d70  SplitSignedDifference(float A, float B, float* p3, float* p4) -> void. __cdecl. x87, 2 paths.
// diff = rf(A*(-1.0) + B); if NOT (diff >= 0): p3=rf(diff*(-1.0)), p4=0; else p3=0, p4=diff. (-1.0@0x101a6b0, cmp 0.0@0x1012060)
// NaN: fcomp C0 set -> negate branch, so `!(diff >= 0)` (true for diff<0 OR NaN) matches the exe exactly.
void SplitSignedDifference(fnvg::Mem m, float A, float B, fnvg::gaddr p3, fnvg::gaddr p4) {
    const double neg1 = m.f64(0x0101a6b0u);             // = -1.0
    const double cmp0 = m.f64(0x01012060u);             // = 0.0
    const float diff = rf((double)A * neg1 + (double)B);
    if (!((double)diff >= cmp0)) {
        m.st<float>(p3, rf((double)diff * neg1));       // diff * -1.0
        m.st<float>(p4, 0.0f);
    } else {
        m.st<float>(p3, 0.0f);
        m.st<float>(p4, diff);
    }
}

// @fnv 0x00da9880  hkpGsk_convertFeatureToClosestDistance(sepNormal, out) -> void. __thiscall. scalar copy + SSE. 3 paths.
// out->m_f20@0x20 = sepNormal[0xc]; out->m_v00@0x0 = sepNormal->m_v (16B). Then out->m_v10@0x10 =
//   m_i00@0x0==1 ? self.m_v20@0x20 : m_i04@0x4==1 ? (w*out_v00 + self.m_va0@0xa0) : self.m_v130@0x130.  (w = m_v lane3)
void hkpGsk_convertFeatureToClosestDistance(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr sepNormal, fnvg::gaddr out) {
    m.st<uint32_t>(out + 0x20u, m.u32(sepNormal + 0xcu));            // out->m_f20 (fld/fstp float = bit copy)
    for (uint32_t i = 0; i < 16u; i += 4u)                          // out->m_v00 = sepNormal->m_v
        m.st<uint32_t>(out + i, m.u32(sepNormal + i));
    if (m.u32(self + 0x0u) == 1u) {                                 // m_i00 == 1
        for (uint32_t i = 0; i < 16u; i += 4u)
            m.st<uint32_t>(out + 0x10u + i, m.u32(self + 0x20u + i)); // out->m_v10 = self.m_v20
    } else if (m.u32(self + 0x4u) == 1u) {                          // m_i04 == 1
        const float w = m.f32(sepNormal + 0xcu);                     // shufps 0xff then 0x0 => broadcast lane3
        for (uint32_t i = 0; i < 16u; i += 4u)
            m.st<float>(out + 0x10u + i, (w * m.f32(out + i)) + m.f32(self + 0xa0u + i)); // vB*m_v00 + m_va0
    } else {                                                        // else
        for (uint32_t i = 0; i < 16u; i += 4u)
            m.st<uint32_t>(out + 0x10u + i, m.u32(self + 0x130u + i)); // out->m_v10 = self.m_v130
    }
}

}  // namespace fnvg::hand
