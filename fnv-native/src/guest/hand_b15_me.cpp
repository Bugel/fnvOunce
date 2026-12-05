// Guest-layout hand-port batch 15 (Claude's set) — three x87 compare-against-gModifierZero predicates.
// Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch15.md. x87 double for the compare; the global
// at 0x01012060 is read at runtime as a qword (it holds 0.0). -ffp-contract=off. Each returns bool in al (ret=u8).
// Idiom: fld dword [self+off]; fcomp qword [0x1012060]; fnstsw ax; test ah,MASK; jp/jnp — decoded per function.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

// @fnv 0x0097fa50 ret=u8  FUN_0097fa50_Class::CombatTimer_IsSet() -> uint8_t(al). __thiscall. x87.
// fld [self+0x4]; fcomp qword[0x1012060]; test ah,0x44; jnp: PF=1 (greater/less/NaN) -> al=1, PF=0 (equal) -> al=0.
// == decomp `m_iWordAt04 != _DAT_01012060` i.e. (double)self[0x4] != 0.0. NaN -> not-equal -> 1 (C '!=' matches).
uint8_t CombatTimer_IsSet(fnvg::Mem m, fnvg::gaddr self) {
    return ((double)m.f32(self + 0x4u) != m.f64(0x01012060u)) ? 1u : 0u;
}

// @fnv 0x009871e0 ret=u8 size=0x60 floats=0x5c  FUN_009871e0_shell::IsModifierZero() -> uint8_t(al). __thiscall. x87.
// fld [self+0x5c]; fcomp qword[0x1012060]; test ah,0x44; jp: PF=1 (greater/less/NaN) -> al=0, PF=0 (equal) -> al=1.
// == decomp `*(float*)(this+0x5c) == _gModifierZero` i.e. (double)self[0x5c] == 0.0. NaN -> not-equal -> 0.
uint8_t IsModifierZero(fnvg::Mem m, fnvg::gaddr self) {
    return ((double)m.f32(self + 0x5cu) == m.f64(0x01012060u)) ? 1u : 0u;
}

// @fnv 0x009990c0 ret=u8  FUN_009990c0_s::IsNegative() -> uint8_t(al). __thiscall. x87.
// fld [self+0x4]; fcomp qword[0x1012060]; test ah,0x5 (C0|C2); jp: PF=0 only on strictly-less (C0=1,C2=0) -> al=1;
// greater/equal/NaN -> al=0. == decomp `value < _gModifierZero` i.e. (double)self[0x4] < 0.0. NaN -> false -> 0.
uint8_t IsNegative(fnvg::Mem m, fnvg::gaddr self) {
    return ((double)m.f32(self + 0x4u) < m.f64(0x01012060u)) ? 1u : 0u;
}

}  // namespace fnvg::hand
