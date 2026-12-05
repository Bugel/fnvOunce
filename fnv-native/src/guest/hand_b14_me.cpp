// Guest-layout hand-port batch 14 (Claude's set) — a tolerance compare + two sign predicates. Ground truth =
// lifted f_XXXXXXXX + symx87 in guest_hand_batch14.md. x87 double, rf() at float stores. -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00d5ad60 regs=ecx,eax,stack  approxEquals(self, other, threshold) -> uint8_t. x87, custom reg convention
// (self=ecx, other=eax, threshold=stack float). d = rf(*other - self.m_f00@0); return (fabsf(d) < threshold)?1:0.
// fcompp: NaN -> unordered -> jne taken -> 0 (C '<' with NaN gives false, matches).
uint8_t approxEquals_00d5ad60(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr other, float threshold) {
    const float d = rf((double)m.f32(other + 0x0u) - (double)m.f32(self + 0x0u));
    return (fabsf(d) < threshold) ? 1u : 0u;
}

// @fnv 0x006d7f00  FUN_006d7f00::IsModifierPositive() -> uint8_t. __thiscall. x87.
// return (self.m_44@0x44 > gModifierZero@0x1012060 qword 0.0) ? 1 : 0. fcomp NaN -> 0 (C '>' NaN false).
uint8_t FUN_006d7f00_IsModifierPositive(fnvg::Mem m, fnvg::gaddr self) {
    return ((double)m.f32(self + 0x44u) > m.f64(0x01012060u)) ? 1u : 0u;
}

// @fnv 0x00818ba0  MagicFogProjectile::IsAboveZero() -> uint8_t. __thiscall. x87.
// return (self.m_14@0x14 > gModifierZero@0x1012060 qword 0.0) ? 1 : 0. fcomp NaN -> 0.
uint8_t MagicFogProjectile_IsAboveZero(fnvg::Mem m, fnvg::gaddr self) {
    return ((double)m.f32(self + 0x14u) > m.f64(0x01012060u)) ? 1u : 0u;
}

}  // namespace fnvg::hand
