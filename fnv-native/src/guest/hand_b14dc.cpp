// Guest-layout hand-port batch 14 (set DC) — game-side predicates / cast stubs. Ground truth = lifted f_XXXXXXXX +
// symx87 in guest_hand_batch14.md. x87 double for the one compare; rf() at float stores. -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x007d1360  PlayerCharacter_IsInSlowMo() -> uint8_t (al). __thiscall. x87.
// return (m_fValue@0xe18 > gModifierZero@0x1012060<qword>) ? 1 : 0. fcomp C3|C0 -> jne-taken (<=0 OR NaN) gives 0;
// strictly-greater-ordered gives 1. C '>' matches (NaN -> false -> 0). gModifierZero read at runtime (decomp global).
uint8_t PlayerCharacter_IsInSlowMo(fnvg::Mem m, fnvg::gaddr self) {
    return ((double)m.f32(self + 0xe18u) > m.f64(0x01012060u)) ? 1u : 0u;
}

// @fnv 0x00818cb0 args=i,r0x4:f,r0x4:i,i ret=u8  MagicCaster_CheckCast(apSpell, afEffectStrength, apReason, abUseBaseMagicka)
// -> uint8_t(al=1). __thiscall. if(afEffectStrength) *afEffectStrength=1.0f; if(apReason) *apReason=0; always 1.
// self/apSpell/abUseBaseMagicka unused. (decomp result None, but al=1; the pointer writes are the checked effect.)
uint8_t MagicCaster_CheckCast(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr apSpell, fnvg::gaddr afEffectStrength,
                              fnvg::gaddr apReason, uint32_t abUseBaseMagicka) {
    (void)self; (void)apSpell; (void)abUseBaseMagicka;
    if (afEffectStrength) m.st<float>(afEffectStrength, 1.0f);   // fld1/fstp when non-null
    if (apReason) m.st<uint32_t>(apReason, 0u);
    return 1u;
}

// @fnv 0x008c45e0 args=i,r0x4:f,r0x4:i,i ret=u8  Actor_CheckCast(aUnused, apFloat, apInt, aUnused2) -> uint8_t(al=1). __thiscall.
// if(apInt) *apInt=0 (exe writes apInt@0x10 FIRST); if(apFloat) *(float*)apFloat=1.0f (apFloat@0xc SECOND); always 1.
// self/aUnused/aUnused2 unused.
uint8_t Actor_CheckCast(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr aUnused, fnvg::gaddr apFloat,
                        fnvg::gaddr apInt, uint32_t aUnused2) {
    (void)self; (void)aUnused; (void)aUnused2;
    if (apInt) m.st<uint32_t>(apInt, 0u);          // exe order: apInt first
    if (apFloat) m.st<float>(apFloat, 1.0f);       // then apFloat
    return 1u;
}

}  // namespace fnvg::hand
