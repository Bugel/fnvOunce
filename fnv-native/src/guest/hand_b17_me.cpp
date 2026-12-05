// Guest-layout hand-port batch 17 (Claude's set) — three x87 leaves returning a float in ST0 (ret=x87).
// Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch17.md. x87 in host double, rf() at each fstp dword;
// fistp = lrint (round-nearest-even). Consts read at runtime from their guest addresses. -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00646d40 ret=x87  GetArmorConditionFactor(float fArmorHealthPercent) -> float (ST0). __cdecl. x87.
// if (arg > 0.5@0x1011588) return 1.0 (fld1); else return rf(1.0 - (0.5 - arg) * 1.0@0x1012070). (fcomp+test ah,0x41+jne:
// arg>0.5 ordered-greater -> fld1; arg<=0.5 OR NaN -> compute branch; NaN flows through as NaN.) consts read at runtime.
float GetArmorConditionFactor_00646d40(fnvg::Mem m, float fArmorHealthPercent) {
    const double half = m.f64(0x01011588u);                         // 0.5
    if ((double)fArmorHealthPercent > half) return 1.0f;            // fld1 (NaN/<=0.5 fall to else)
    const double k = m.f64(0x01012070u);                            // 1.0 (the fmul const)
    return rf(1.0 - (half - (double)fArmorHealthPercent) * k);     // fsubr 0.5-arg; fmul; fld1-fsubrp; fstp dword
}

// @fnv 0x009a95f0 ret=x87 size=0x4  EvaluateValue() -> float (ST0). __thiscall. x87.
// bytes m_b2@0x2, m_b3@0x3, m_b0@0x0 (movzx -> 0..255, used as signed int via fild/fiadd/fimul, read in that order).
// return rf( ((double)m_b2 / DAT@0x1011590(qword) + (double)m_b3) * (double)m_b0 ). fstp dword rounds the result.
float EvaluateValue_009a95f0(fnvg::Mem m, fnvg::gaddr self) {
    const double b2 = (double)(int32_t)m.u8(self + 0x2u);          // fild [ebp-8]  (m_b2 first)
    const double div = m.f64(0x01011590u);                         // qword divisor
    const double b3 = (double)(int32_t)m.u8(self + 0x3u);          // fiadd (m_b3)
    const double b0 = (double)(int32_t)m.u8(self + 0x0u);          // fimul (m_b0)
    return rf((b2 / div + b3) * b0);                               // fdiv, fiadd, fimul, fstp dword
}

// @fnv 0x00d571d0 ret=x87  minValueRoundedUpTo1() -> float (ST0). __cdecl. x87.
// for (fValue=0.0f; fValue < limit@0x1056528(float); fValue = rf(fValue + inc@0x1016408(qword,~0.01))):
//   if (lrint(fValue) != 0) return fValue;  (fistp round-nearest-even). Exit path returns 1.0 when fValue>=limit or NaN.
float minValueRoundedUpTo1_00d571d0(fnvg::Mem m) {
    float fValue = 0.0f;                                            // fldz; fstp dword [esp]
    const double inc = m.f64(0x01016408u);                         // 0.009999999776482582 (qword)
    const float limit = m.f32(0x01056528u);                        // DAT limit (float, read-only const)
    for (;;) {
        if (lrint((double)fValue) != 0) return fValue;             // fld [esp]; fistp [esp+4]; cmp 0; jne -> return fValue
        fValue = rf((double)fValue + inc);                         // fld [esp]; fadd qword; fstp dword [esp]
        if (!((double)limit > (double)fValue)) return 1.0f;        // fcomp(limit,fValue); je loops while limit>fValue; else fld1 (NaN->1.0)
    }
}

}  // namespace fnvg::hand
