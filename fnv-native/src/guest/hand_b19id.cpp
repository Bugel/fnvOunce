// Guest-layout hand-port batch 19 (set ID). Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch19.md.
// x87 in host double; both return a float in ST0 (round-tripped through a float temp -> ret=x87). -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x008d97a0 ret=x87 size=0x444 floats=0x234,0x440  HighProcess::GetControllerPhase() -> float (ST0). __thiscall. x87.
// (Despite the 338-leaf region, only this[0x234] and this[0x440] are touched.) fld this[0x440]; fld this[0x234]; fcompp
// (cmp this[0x234] vs this[0x440]); test ah,0x5; jp -> return this[0x234], else this[0x440]. = max, NaN/tie -> this[0x234].
float GetControllerPhase_008d97a0(fnvg::Mem m, fnvg::gaddr self) {
    const float a = m.f32(self + 0x234u);
    const float b = m.f32(self + 0x440u);
    return (a < b) ? b : a;   // a<b -> b(this[0x440]); else (a>b, tie, or NaN) -> a(this[0x234])
}

// @fnv 0x00b3f2a0 ret=x87 args=f  Uniform::Density(float afValue) -> float (ST0). __thiscall (self unused). x87.
// return (afValue < 0.0@0x1012060 || afValue > 1.0@0x1012070) ? 0.0f : 1.0f. Two fcomp vs qword consts; NaN makes
// neither condition true (jnp on <0 reads PF; je on >1 reads ZF -> NaN passes both) so NaN -> 1.0, matching the decomp.
float Uniform_Density_00b3f2a0(fnvg::Mem m, fnvg::gaddr self, float afValue) {
    (void)self;
    const double lo = m.f64(0x01012060u);   // 0.0
    const double hi = m.f64(0x01012070u);   // 1.0
    const double v = (double)afValue;
    return (v < lo || v > hi) ? 0.0f : 1.0f;
}

}  // namespace fnvg::hand
