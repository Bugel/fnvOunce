// Guest-layout hand-port batch 13 (Claude's set) — NiPoint2 math leaves. Ground truth = lifted f_XXXXXXXX +
// symx87 in guest_hand_batch13.md. x87 double intermediates, rf() at the float store/return. -ffp-contract=off.
#include "fnvg/guest.h"

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00595c80 ret=x87  FUN_00595c80::GetSquaredXYLength() -> float (ST0). __thiscall. x87.
// return rf(x*x + y*y); x@0, y@4. Products in double, one round at the fstp.
float FUN_00595c80_GetSquaredXYLength(fnvg::Mem m, fnvg::gaddr self) {
    const double x = (double)m.f32(self + 0x0u), y = (double)m.f32(self + 0x4u);
    return rf(x * x + y * y);
}

// @fnv 0x006ad180 ret=int  NiPoint2::Scale(float scale) -> NiPoint2* (eax=this). __thiscall. x87. scale fld'd -> float.
// x = rf(x*scale); y = rf(y*scale); returns this.
fnvg::gaddr NiPoint2_Scale(fnvg::Mem m, fnvg::gaddr self, float scale) {
    m.st<float>(self + 0x0u, rf((double)m.f32(self + 0x0u) * (double)scale));
    m.st<float>(self + 0x4u, rf((double)m.f32(self + 0x4u) * (double)scale));
    return self;
}

// @fnv 0x006b99e0 ret=x87  NiPoint2::Dot(const NiPoint2& afVec) -> float (ST0). __thiscall. x87.
// return rf(x*afVec.x + y*afVec.y). Products in double, one round at the fstp.
float NiPoint2_Dot(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr afVec) {
    const double xx = (double)m.f32(self + 0x0u) * (double)m.f32(afVec + 0x0u);
    const double yy = (double)m.f32(self + 0x4u) * (double)m.f32(afVec + 0x4u);
    return rf(xx + yy);
}

}  // namespace fnvg::hand
