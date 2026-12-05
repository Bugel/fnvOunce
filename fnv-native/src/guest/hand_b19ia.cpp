// Guest-layout hand-port batch 19 (set IA) — the four TESGrass range setters (near-identical siblings).
// Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch19.md. x87: the float arg is compared (as x87 double)
// against two qword range bounds; if in range it is stored (fstp dword) at the field and 1 is returned, else 0.
// NaN fails both compares -> returns 0. All consts read at runtime. -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

// prelude: shared range-set. lower bound is strict (>) for WavePeriod, inclusive (>=) for the others; upper is always <=.
// Matches the exe: fcomp arg vs lo (test ah,0x1 jne = >= ; test ah,0x41 jne = >), then fcomp arg vs hi (test ah,0x41 jp = <=).
static inline uint8_t ia_grassSetRange(fnvg::Mem m, fnvg::gaddr self, float v, uint32_t field,
                                       fnvg::gaddr loAddr, fnvg::gaddr hiAddr, bool strictLow) {
    const double dv = (double)v, lo = m.f64(loAddr), hi = m.f64(hiAddr);
    const bool lowOk = strictLow ? (dv > lo) : (dv >= lo);     // NaN -> false -> returns 0
    if (lowOk && dv <= hi) { m.st<float>(self + field, v); return 1u; }
    return 0u;
}

// @fnv 0x00509de0 ret=u8 size=0x58 floats=0x54  TESGrass_SetPositionRange(float afValue) -> uint8_t(al). __thiscall. x87.
// if (afValue >= 0.0@0x1012060 && afValue <= 512.0@0x1028338) { this.m_54@0x54 = afValue; return 1; } return 0. NaN -> 0.
uint8_t TESGrass_SetPositionRange_00509de0(fnvg::Mem m, fnvg::gaddr self, float afValue) {
    return ia_grassSetRange(m, self, afValue, 0x54u, 0x01012060u, 0x01028338u, false);
}

// @fnv 0x00509e20 ret=u8 size=0x5c floats=0x58  TESGrass_SetHeightRange(float value) -> uint8_t(al). __thiscall. x87.
// if (value >= 0.0@0x1012060 && value <= 1.0@0x1012070) { this.m_58@0x58 = value; return 1; } return 0. NaN -> 0.
uint8_t TESGrass_SetHeightRange_00509e20(fnvg::Mem m, fnvg::gaddr self, float value) {
    return ia_grassSetRange(m, self, value, 0x58u, 0x01012060u, 0x01012070u, false);
}

// @fnv 0x00509e60 ret=u8 size=0x60 floats=0x5c  TESGrass_SetColorRange(float afValue) -> uint8_t(al). __thiscall. x87.
// if (afValue >= 0.0@0x1012060 && afValue <= 1.0@0x1012070) { this.m_5c@0x5c = afValue; return 1; } return 0. NaN -> 0.
uint8_t TESGrass_SetColorRange_00509e60(fnvg::Mem m, fnvg::gaddr self, float afValue) {
    return ia_grassSetRange(m, self, afValue, 0x5cu, 0x01012060u, 0x01012070u, false);
}

// @fnv 0x00509ea0 ret=u8 size=0x64 floats=0x60  TESGrass_SetWavePeriod(float value) -> uint8_t(al). __thiscall. x87.
// if (value > 0.0@0x1012060 && value <= 100.0@0x1017a40) { this.m_60@0x60 = value; return 1; } return 0. NaN -> 0.
// NOTE: STRICT lower bound (test ah,0x41 jne = strictly-greater), unlike the >= in the other three setters.
uint8_t TESGrass_SetWavePeriod_00509ea0(fnvg::Mem m, fnvg::gaddr self, float value) {
    return ia_grassSetRange(m, self, value, 0x60u, 0x01012060u, 0x01017a40u, true);
}

}  // namespace fnvg::hand
