// Guest-layout hand-port batch 12 set BA. Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch12.md.
// x87 (field inits / float bit-copies); -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x0060c5c0 size=0x8 floats=0x4 ret=int  FUN_0060c5c0_class::TESQuest_Data_Init() -> self. __thiscall.
// Zeroes two flag bytes + one float field; returns this (eax). regions were None (shell) -> size/floats.
fnvg::gaddr TESQuest_Data_Init(fnvg::Mem m, fnvg::gaddr self) {
    m.st<uint8_t>(self + 0x0u, 0u);
    m.st<uint8_t>(self + 0x1u, 0u);
    m.st<float>(self + 0x4u, 0.0f);          // fldz / fstp
    return self;
}

// @fnv 0x00712420 size=0x64 floats=0x5c  FUN_00712420_Class::ImageSpaceEffectMenuBG_SetBlendValue(float value) -> void. __thiscall.
// If the enable byte @0x60 is nonzero, store value to @0x5c. value is fld'd -> declared float.
void ImageSpaceEffectMenuBG_SetBlendValue(fnvg::Mem m, fnvg::gaddr self, float value) {
    if (m.u8(self + 0x60u) != 0u)            // movzx/test/je
        m.st<float>(self + 0x5cu, value);    // fld [ebp+8]; fstp [edx+0x5c]
}

// @fnv 0x00888a70 size=0x1a4 floats=0x19c,0x1a0 args=r0x4:f,r0x4:f  bhkRagdollController_GetEyeAngles(float* a, float* b) -> void. __thiscall.
// *a = this[0x19c]; *b = this[0x1a0] (fld/fstp float copies).
void bhkRagdollController_GetEyeAngles(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr a, fnvg::gaddr b) {
    m.st<float>(a, m.f32(self + 0x19cu));
    m.st<float>(b, m.f32(self + 0x1a0u));
}

}  // namespace fnvg::hand
