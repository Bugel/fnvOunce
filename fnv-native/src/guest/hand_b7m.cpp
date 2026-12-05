// Guest-layout hand-port batch 7 (SSE set M). Ground truth = lifted f_XXXXXXXX in guest_hand_batch7.md.
// SSE single-precision (plain float per op, NO double intermediate). Verify with tools/guestoracle.py --hand. -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00cf2280  FUN_00cf2280_cls::hkSweptTransform_initSweptTransform(const __m128* a, const __m128* b) -> void. __thiscall. SSE.
// m_00 = m_10 = a & MASK(0x010c4c10); m_20 = m_30 = b (raw copy); m_40 = 0. All 16-byte lane ops, bit-exact (andps/copy/xorps).
void hkSweptTransform_initSweptTransform(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr a, fnvg::gaddr b) {
    for (uint32_t i = 0; i < 16u; i += 4u) {
        const uint32_t av = m.u32(a + i) & m.u32(0x010c4c10u + i);   // andps a, MASK
        m.st<uint32_t>(self + 0x00u + i, av);                        // m_00
        m.st<uint32_t>(self + 0x10u + i, av);                        // m_10 (re-AND of same a -> same bits)
        const uint32_t bv = m.u32(b + i);
        m.st<uint32_t>(self + 0x20u + i, bv);                        // m_20
        m.st<uint32_t>(self + 0x30u + i, bv);                        // m_30
        m.st<uint32_t>(self + 0x40u + i, 0u);                        // m_40 = xorps 0
    }
}

// @fnv 0x00ca0c40 floats=0x140-0x150,0x1b0-0x1d0 args=r0x10:f,r0x10:f  hkpRigidBody_getPointVelocity(const __m128* p, __m128* vecOut) -> gaddr(vecOut). __thiscall. SSE.
// d = p - m_140(com@0x140); c = cross(b, d) where b = m_1c0(angVel@0x1c0): c = shuf(b,0xc9)*shuf(d,0xd2) - shuf(b,0xd2)*shuf(d,0xc9);
// vecOut = m_1b0(linVel@0x1b0) + c. shuf(x,0xc9)=(x1,x2,x0,x3); shuf(x,0xd2)=(x2,x0,x1,x3). Operand order preserved.
fnvg::gaddr hkpRigidBody_getPointVelocity(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr p, fnvg::gaddr vecOut) {
    float b[4], d[4];
    for (uint32_t l = 0; l < 4u; ++l) {
        b[l] = m.f32(self + 0x1c0u + l * 4u);
        d[l] = m.f32(p + l * 4u) - m.f32(self + 0x140u + l * 4u);    // subps p - m_140
    }
    const float bC9[4] = { b[1], b[2], b[0], b[3] }, dD2[4] = { d[2], d[0], d[1], d[3] };
    const float bD2[4] = { b[2], b[0], b[1], b[3] }, dC9[4] = { d[1], d[2], d[0], d[3] };
    float c[4];
    for (uint32_t l = 0; l < 4u; ++l) c[l] = (bC9[l] * dD2[l]) - (bD2[l] * dC9[l]);
    for (uint32_t l = 0; l < 4u; ++l) m.st<float>(vecOut + l * 4u, c[l]);                              // first store (c)
    for (uint32_t l = 0; l < 4u; ++l) m.st<float>(vecOut + l * 4u, m.f32(self + 0x1b0u + l * 4u) + c[l]); // final = m_1b0 + c
    return vecOut;
}

// @fnv 0x00cdd600 args=r0x10:p,r0x400:f,i,r0x10:f  MultiplyBoneScales(hkaSkeleton* obj, hkQsTransform* bones, int aiStartIndex, out) -> void. __cdecl. SSE.
// r = DAT_010c7170; for(idx=aiStartIndex; idx!=-1; idx=parentIndices[idx]) r = bones[idx].m_vScale * r; *out = r.
// parentIndices @ *(obj+0xc) (int16 array); bones stride 0x30, m_vScale @ +0x20. mulps scale*r (scale first operand).
// FLAG: nested pointer-chasing over index arrays — the harness must supply a parentIndices chain terminating in -1
// and a bones array covering every index walked, or it faults. regions were None; args shape below is a best guess.
void MultiplyBoneScales(fnvg::Mem m, fnvg::gaddr obj, fnvg::gaddr bones, int32_t aiStartIndex, fnvg::gaddr out) {
    float r[4];
    for (uint32_t l = 0; l < 4u; ++l) r[l] = m.f32(0x010c7170u + l * 4u);   // initial r
    int32_t idx = aiStartIndex;
    if (idx != -1) {
        const fnvg::gaddr parents = m.u32(obj + 0xcu);                      // obj->m_parentIndices.m_data
        for (;;) {
            const fnvg::gaddr scale = bones + (uint32_t)idx * 0x30u + 0x20u;
            for (uint32_t l = 0; l < 4u; ++l) r[l] = m.f32(scale + l * 4u) * r[l];  // scale * r
            idx = (int32_t)(int16_t)m.u16(parents + (uint32_t)idx * 2u);    // movsx word parentIndices[idx]
            if (idx == -1) break;
        }
    }
    for (uint32_t l = 0; l < 4u; ++l) m.st<float>(out + l * 4u, r[l]);
}

}  // namespace fnvg::hand
