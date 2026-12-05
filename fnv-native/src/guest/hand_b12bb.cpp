// Guest-layout hand-port batch 12 set BB. Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch12.md.
// x87-double intermediates, rf() at float stores; -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00b14b10 ret=x87  UpdateState_00b14b10(float value, float factor) -> float (ST0). __thiscall (self unused). x87.
// result = rf( factor*(0.0 - value) + value ). Both args are fld'd -> declared float. (A lerp of value toward 0 by factor.)
float UpdateState_00b14b10(fnvg::Mem m, fnvg::gaddr self, float value, float factor) {
    (void)m;
    (void)self;
    return rf((double)factor * (0.0 - (double)value) + (double)value);
}

// @fnv 0x00b2bcf0 size=0x54 floats=0x4c,0x50 args=r0x4:f,r0x4:f  CTreeEngine_GetSize(float* a, float* b) -> void. __thiscall.
// *a = this[0x4c]; *b = this[0x50]. Pure fld/fstp float copies (bit-exact via u32).
void CTreeEngine_GetSize(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr a, fnvg::gaddr b) {
    m.st<uint32_t>(a, m.u32(self + 0x4cu));
    m.st<uint32_t>(b, m.u32(self + 0x50u));
}

// @fnv 0x00c6c720 size=0x150 floats=0x48-0x150  AccumulateValue(int index, float value) -> void. __thiscall. x87.
// (floats extended to 0x48: self+0x48 is a float whose NaN payload differs — classify as NaN-caveat, not a hard diff.)
// (floats= range covers all 64 words of the p[index] array @self+0x50 so NaN diffs there classify NaN-only.)
// p = self+0x50 (float array). If p[index] == FLT_MIN(@0x102efc4): p[index] = value (sentinel -> first write).
// Else: p[index] = rf( rf(p[index] + value) * 0.5(@0x1011588 dbl) ). fcomp equal-only is not-taken (NaN -> else).
// value is fld'd -> declared float. FLAG: p[index] is index-dependent (self+0x50+index*4); harness must bound index.
void AccumulateValue(fnvg::Mem m, fnvg::gaddr self, int32_t index, float value) {
    const fnvg::gaddr pe = self + 0x50u + (uint32_t)index * 4u;
    const float pval = m.f32(pe);
    const float fltmin = m.f32(0x0102efc4u);              // 1.1754943508222875e-38 (smallest normal)
    if (pval == fltmin) {                                 // fcomp + test ah,0x44 + jp: not-taken only when equal
        m.st<float>(pe, value);
    } else {
        const float tmp = rf((double)pval + (double)value);   // fadd (p first), round
        const double half = m.f64(0x01011588u);               // 0.5 (double const)
        m.st<float>(pe, rf((double)tmp * half));              // fmul, round
    }
}

}  // namespace fnvg::hand
