// Guest-layout hand-port batch 15 (set EA). Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch15.md.
// x87 double for subtraction/compare; rf() rounds to float at each fstp dword. -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00946280 size=0x19c floats=0x198 ret=u8  NonLinearInterpolator_GetFinished() -> uint8_t(al). __thiscall. x87.
// fld [self+0x198]; fcomp qword[0x1012060]; test ah,0x41 (C0|C3); jp: PF=0 on less(C0=1) or equal(C3=1) -> al=1;
// greater(C0=C3=0) or NaN(C0=C3=1, even parity) -> al=0. == decomp `self[0x198] <= DAT_01012060` i.e. <= 0.0. NaN -> 0.
uint8_t NonLinearInterpolator_GetFinished(fnvg::Mem m, fnvg::gaddr self) {
    return ((double)m.f32(self + 0x198u) <= m.f64(0x01012060u)) ? 1u : 0u;
}

// @fnv 0x00a2a890 args=f,r0x10:f,r0x10:f,r0xc:f  NiLinPosKey_InterpolateD1(fTime, pKey0, pKey1, pResult) -> void.
// __cdecl (fTime unused). x87: pResult[i] = rf( (double)pKey1[0x4+i*4] - (double)pKey0[0x4+i*4] ), i=0,1,2.
// All six source reads complete before any pResult store (matches the [esp] locals); store order 0x0,0x4,0x8.
void NiLinPosKey_InterpolateD1(fnvg::Mem m, float fTime, fnvg::gaddr pKey0, fnvg::gaddr pKey1, fnvg::gaddr pResult) {
    (void)fTime;
    const float c0 = rf((double)m.f32(pKey1 + 0x4u) - (double)m.f32(pKey0 + 0x4u));
    const float c1 = rf((double)m.f32(pKey1 + 0x8u) - (double)m.f32(pKey0 + 0x8u));
    const float c2 = rf((double)m.f32(pKey1 + 0xcu) - (double)m.f32(pKey0 + 0xcu));
    m.st<float>(pResult + 0x0u, c0);
    m.st<float>(pResult + 0x4u, c1);
    m.st<float>(pResult + 0x8u, c2);
}

// @fnv 0x00a2d420 args=f,r0x10:f,r0x10:f,r0xc:f  NiStepPosKey_InterpolateD1(fTime, pKey0, pKey1, pResult) -> void.
// __cdecl (fTime unused). x87: pResult[i] = rf( (double)pKey0[0x4+i*4] - (double)pKey1[0x4+i*4] ), i=0,1,2.
// (Opposite subtraction order from the Lin variant.) All reads before stores; store order 0x0,0x4,0x8.
void NiStepPosKey_InterpolateD1(fnvg::Mem m, float fTime, fnvg::gaddr pKey0, fnvg::gaddr pKey1, fnvg::gaddr pResult) {
    (void)fTime;
    const float c0 = rf((double)m.f32(pKey0 + 0x4u) - (double)m.f32(pKey1 + 0x4u));
    const float c1 = rf((double)m.f32(pKey0 + 0x8u) - (double)m.f32(pKey1 + 0x8u));
    const float c2 = rf((double)m.f32(pKey0 + 0xcu) - (double)m.f32(pKey1 + 0xcu));
    m.st<float>(pResult + 0x0u, c0);
    m.st<float>(pResult + 0x4u, c1);
    m.st<float>(pResult + 0x8u, c2);
}

}  // namespace fnvg::hand
