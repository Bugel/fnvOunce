// Guest-layout hand-port batch 7 — x87 trig/quaternion leaves. Ground truth = lifted f_XXXXXXXX + per-path symx87
// in guest_hand_batch7.md. x87 runs in DOUBLE, rf() at each fstp-float; -ffp-contract=off. Float result returned as
// double via ST0 (ret=x87). Verify with tools/guestoracle.py --hand.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00ce0c40 ret=x87  ClampAsin(float angle) -> float(ST0). __cdecl. x87.
// |angle|<1 (or NaN) -> asin(angle); else clamp to +/-pi/2 by the sign of angle. Branch uses fcomp flags exactly
// (C0 set for less-than OR unordered), so the asin test is !(|angle| >= 1.0). Clamp consts read from .rdata.
double ClampAsin(fnvg::Mem m, float angle) {
    const float fa = fabsf(angle);                       // f32{fabs(angle)}
    if (!(fa >= 1.0f)) return (double)rf(asin((double)angle));   // fcomp<1 or unordered -> asin(original)
    if (angle > 0.0f) return (double)m.f32(0x0101ff38u);         // +1.5707963705062866 (+pi/2)
    return (double)m.f32(0x01016b78u);                           // -1.5707963705062866 (-pi/2)  (also unreachable NaN case)
}

// @fnv 0x00a6dc30 ret=x87  NiQuaternion_CounterWarp(float t, float fCos) -> float(ST0). __cdecl. x87.
// fK = f32{ f32{ f32{1 - fCos*c1}^2 } * c2 };  result = f32{ t * (fK + (1 + (fK*t)*((t+t)-3))) }.
// c1=qword@0x109c9d8, c2=qword@0x109c9d0, 3.0=qword@0x1021928. Operand order per the lifted preserved.
double NiQuaternion_CounterWarp(fnvg::Mem m, float t, float fCos) {
    const double c1 = m.f64(0x0109c9d8u);                // 0.8227968811988831
    const double c2 = m.f64(0x0109c9d0u);                // 0.5854921936988831
    const float f1 = rf(1.0 - (double)fCos * c1);        // f32{1 - fCos*c1}
    const float f2 = rf((double)f1 * (double)f1);        // f32{f1^2}
    const float K  = rf((double)f2 * c2);                // fK = f32{f2 * c2}
    const double td = (double)t, Kd = (double)K;
    const double inner  = (Kd * td) * ((td + td) - 3.0); // (fK*t)*((t+t)-3)
    const double result = td * (Kd + (1.0 + inner));     // t * (fK + (1 + inner))
    return (double)rf(result);
}

// @fnv 0x00c74c20 ret=x87  C74C20Quat::hkQuaternion_getAngle() const -> float(ST0). __thiscall. x87. m_vec[3]@0xc.
// base = acos(|w|) when |w|<1 (fcomp flags: !(|w|>=1) covers NaN too); when |w|>=1 the fcompp/jnp branch gives 0
// (|w|>0) or pi@0x102b3c8 (unreachable here); return base+base (fadd st0,st0, one round).
double hkQuaternion_getAngle(fnvg::Mem m, fnvg::gaddr self) {
    const float fa = fabsf(m.f32(self + 0xcu));          // f32{|m_vec[3]|}
    float base;
    if (!(fa >= 1.0f)) base = rf(acos((double)fa));      // |w| < 1 or NaN -> acos
    else base = (0.0f < fa) ? 0.0f : rf((double)m.f32(0x0102b3c8u));  // |w| >= 1 -> 0.0 (pi branch unreachable)
    return (double)rf((double)base + (double)base);      // *2
}

// @fnv 0x00a0c020 ret=x87  Target_00a0c020::Tile_RefValueAction_QFloat() -> float(ST0). __thiscall. x87.
// unk0c@0xc is a pointer; returns unk0c ? *(float*)(unk0c+0x8) : 0.0f. (The dead fld [0x1094c4c] store is
// overwritten before return.) NOTE: dereferences the self+0xc pointer leaf — harness must point it into a pool.
double Tile_RefValueAction_QFloat(fnvg::Mem m, fnvg::gaddr self) {
    const fnvg::gaddr unk0c = m.u32(self + 0xcu);
    if (unk0c == 0u) return 0.0;
    return (double)m.f32(unk0c + 0x8u);
}

}  // namespace fnvg::hand
