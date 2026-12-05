// Guest-layout hand-port batch 9 (fork R): removeAtAndCopy, Init, ClipRangeByPlane.
// Ground truth = lifted f_XXXXXXXX + per-path symx87 in guest_hand_batch9.md. x87 = double intermediates, rf() at
// float stores; SSE = single-precision. Verify with tools/guestoracle.py --hand. -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00cfd950  hkpSimpleContactConstraintAtomUtil::removeAtAndCopy(atom, index) -> void. __cdecl. Memory shuffle (no FP).
// Removes contact point [index]: m_numContactPoints-- (@atom+0x4), then shifts cp[i]=cp[i+1] (0x20 bytes each) and the
// striding-byte property blocks down by one, for i in [index, numContactPoints-1). cp @ atom+0x30 stride 0x20;
// properties @ atom+0x30+numReserved*0x20, stride = striding byte @atom+0xa. ⚠ count-dependent extent past the 192B region.
void hkpSimpleContactConstraintAtomUtil_removeAtAndCopy(fnvg::Mem m, fnvg::gaddr atom, int32_t index) {
    const uint32_t numCP = (uint32_t)m.u16(atom + 0x4u) - 1u;          // m_numContactPoints - 1
    const uint32_t striding = m.u8(atom + 0xau);                       // byte
    const int32_t idx16 = (int16_t)(uint16_t)(uint32_t)index;
    const int32_t str16 = (int16_t)(uint16_t)striding;                 // (i16) of the byte value
    const uint32_t numReserved = m.u16(atom + 0x6u);
    m.st<uint16_t>(atom + 0x4u, (uint16_t)numCP);                      // store decremented count
    fnvg::gaddr cp  = atom + 0x30u + (uint32_t)index * 0x20u;
    fnvg::gaddr cpp = atom + 0x30u + numReserved * 0x20u + (uint32_t)(str16 * idx16);
    for (int32_t i = index; i < (int32_t)numCP; i++) {
        for (uint32_t b = 0; b < 0x20u; b += 4u)                       // cp[0] = cp[1] (two movaps)
            m.st<uint32_t>(cp + b, m.u32(cp + 0x20u + b));
        const fnvg::gaddr nextCpp = cpp + striding;                    // memCpy4(cpp, cpp+striding, striding>>2)
        const int32_t nd = (int32_t)striding >> 2;
        for (int32_t k = 0; k < nd; k++)
            m.st<uint32_t>(cpp + (uint32_t)k * 4u, m.u32(nextCpp + (uint32_t)k * 4u));
        cp += 0x20u;
        cpp = nextCpp;
    }
}

// @fnv 0x00c050b0  FUN_00c050b0_cls::Init(int a, uint auiFlags) -> void. __thiscall. x87 (constants only; 13 paths =
// the 4 flag-bit branches). m_05=1; m_60=a; m_64=auiFlags; m_68/6c/70/74 = (auiFlags & 1/2/4/8) ? 1.0f : 0.0f;
// m_78/7c/80/84 = 0 (the volatile-int zeroing that is never overwritten).
void FUN_00c050b0_cls_Init(fnvg::Mem m, fnvg::gaddr self, int32_t a, uint32_t auiFlags) {
    m.st<uint8_t>(self + 0x05u, 1u);
    m.st<uint32_t>(self + 0x78u, 0u);
    m.st<uint32_t>(self + 0x7cu, 0u);
    m.st<uint32_t>(self + 0x80u, 0u);
    m.st<uint32_t>(self + 0x84u, 0u);
    m.st<uint32_t>(self + 0x60u, (uint32_t)a);
    m.st<uint32_t>(self + 0x64u, auiFlags);
    m.st<float>(self + 0x68u, (auiFlags & 1u) ? 1.0f : 0.0f);
    m.st<float>(self + 0x6cu, (auiFlags & 2u) ? 1.0f : 0.0f);
    m.st<float>(self + 0x70u, (auiFlags & 4u) ? 1.0f : 0.0f);
    m.st<float>(self + 0x74u, (auiFlags & 8u) ? 1.0f : 0.0f);
}

// @fnv 0x00e63af0  ClipPlane::ClipRangeByPlane(apPoint, pLo, pHi) -> int. __thiscall. x87/SSE.
// t = (double) single-precision dot3( (*apPoint - *m_pvOrigin) * m_vNormal ), dot order z + (y + x).
// If *pLo < t: clip *pHi down to t when t < *pHi, result=1. Else: t2=t+eps(DAT_0109a3a0 qword); clip *pLo up to t2
// when *pLo < t2, result=2. Finally if *pLo >= *pHi return 4, else result. All compares NaN-aware (C ordered ops).
// ⚠ m_pvOrigin (self+0x10) is a pointer leaf that is dereferenced — the harness must point it into a pool.
int32_t ClipPlane_ClipRangeByPlane(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr apPoint, fnvg::gaddr pLo, fnvg::gaddr pHi) {
    const fnvg::gaddr origin = m.ptr(self + 0x10u);                    // m_pvOrigin
    const float p0 = (m.f32(apPoint + 0x0u) - m.f32(origin + 0x0u)) * m.f32(self + 0x0u);
    const float p1 = (m.f32(apPoint + 0x4u) - m.f32(origin + 0x4u)) * m.f32(self + 0x4u);
    const float p2 = (m.f32(apPoint + 0x8u) - m.f32(origin + 0x8u)) * m.f32(self + 0x8u);
    const double t = (double)(p2 + (p1 + p0));                        // movss->fld: float dot loaded to double
    int32_t result = 1;
    if ((double)m.f32(pLo) < t) {
        if (t < (double)m.f32(pHi)) m.st<float>(pHi, (float)t);        // *pHi = t
    } else {
        const double t2 = t + m.f64(0x0109a3a0u);                     // t + eps
        if ((double)m.f32(pLo) < t2) m.st<float>(pLo, (float)t2);      // *pLo = t2
        result = 2;
    }
    if ((double)m.f32(pLo) >= (double)m.f32(pHi)) return 4;            // *pLo >= *pHi (ordered)
    return result;
}

}  // namespace fnvg::hand
