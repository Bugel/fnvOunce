// Guest-layout hand-port batch 14 (set DD). Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch14.md.
// x87 float field setters / predicate; fld/fstp = float bit copies. -ffp-contract=off.
#include "fnvg/guest.h"

namespace fnvg::hand {

// @fnv 0x00879860 size=0x318 floats=0x308,0x30c,0x310,0x314  ImageSpaceManager_SetCustomViewPort(float a,b,c,d) -> void. __thiscall. x87.
// this[0x308]=a, [0x30c]=b, [0x310]=c, [0x314]=d (fld/fstp float copies). Shell self (regions None). 4 args fld'd -> float.
void ImageSpaceManager_SetCustomViewPort(fnvg::Mem m, fnvg::gaddr self, float a, float b, float c, float d) {
    m.st<float>(self + 0x308u, a);
    m.st<float>(self + 0x30cu, b);
    m.st<float>(self + 0x310u, c);
    m.st<float>(self + 0x314u, d);
}

// @fnv 0x008798a0 size=0x318 floats=0x308,0x30c,0x310,0x314  ImageSpaceManager_ResetViewport() -> void. __thiscall. x87.
// this[0x308]=0.0 (fldz), [0x30c]=1.0 (fld1), [0x310]=1.0 (fld1), [0x314]=0.0 (fldz). Shell self.
void ImageSpaceManager_ResetViewport(fnvg::Mem m, fnvg::gaddr self) {
    m.st<float>(self + 0x308u, 0.0f);
    m.st<float>(self + 0x30cu, 1.0f);
    m.st<float>(self + 0x310u, 1.0f);
    m.st<float>(self + 0x314u, 0.0f);
}

// @fnv 0x008bc520 size=0xe28 floats=0xe24 ret=u8  PlayerCharacter_HasNoLastHelloTime() -> bool(al). __thiscall. x87.
// return this[0xe24] < _gModifierZero (qword 0.0 @0x1012060). fcomp/test ah,0x5/jp: NaN or >=0 -> 0, strictly less -> 1.
uint8_t PlayerCharacter_HasNoLastHelloTime(fnvg::Mem m, fnvg::gaddr self) {
    const double v = (double)m.f32(self + 0xe24u);
    const double zero = m.f64(0x01012060u);   // _gModifierZero (0.0)
    return (v < zero) ? (uint8_t)1u : (uint8_t)0u;
}

}  // namespace fnvg::hand
