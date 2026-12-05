// Guest-layout hand-port batch 8 — compare / int-conversion / color-pack leaves. Ground truth = lifted
// f_XXXXXXXX + symx87 in guest_hand_batch8.md. SSE = single-precision; x87 = double intermediates. -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00cd4e00 args=r0x1:p,r0x30:f,f  CMatrixOps::CompareMatrixColumnsWithinTolerance(apResult, other, epsilon) -> uchar*.
// __thiscall (self = lhs CMatrixOps/hkMatrix3 @m_mat), SSE. ok = for each of 3 columns, all of lanes 0..2 satisfy
// |lhs.col[l] - rhs.col[l]| <= epsilon (abs via andps sign-clear mask @0x1017d10; <= via cmpleps, NaN -> fail).
// *apResult = ok (byte); returns apResult. FLAG: self(lhs)+other must be float-typed; confirm the args= shape.
fnvg::gaddr CompareMatrixColumnsWithinTolerance(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr apResult,
                                                fnvg::gaddr other, float epsilon) {
    bool ok = true;
    for (uint32_t col = 0; col < 0x30u && ok; col += 0x10u) {
        uint32_t within = 0;
        for (uint32_t l = 0; l < 12u; l += 4u) {                 // lanes 0,1,2 (movemask & 7)
            const float diff = m.f32(self + col + l) - m.f32(other + col + l);  // subps lhs - rhs
            uint32_t db;
            memcpy(&db, &diff, 4);
            const uint32_t ab = db & m.u32(0x01017d10u + l);      // andps: clear sign -> |diff|
            float absf;
            memcpy(&absf, &ab, 4);
            if (absf <= epsilon) ++within;                        // cmpleps (NaN -> false)
        }
        if (within != 3u) ok = false;
    }
    m.st<uint8_t>(apResult, ok ? 1u : 0u);
    return apResult;
}

// @fnv 0x00cbfef0  hkMath_hkFloatToInt(float value) -> int32_t. __cdecl. Branchless float->int (bit manipulation;
// the fld/fstp is only a bit-move, no FP rounding). Transcribed from the lifted integer ops (== the HAVOK_LIB decomp).
int32_t hkMath_hkFloatToInt(fnvg::Mem m, float value) {
    (void)m;
    uint32_t u;
    memcpy(&u, &value, sizeof(u));
    if ((u & 0x7fffffffu) > 0x7f800000u) u |= 0x00400000u;   // exe fld/fstp quiets sNaN BEFORE the bit-manip reads the bits
    int32_t i = (int32_t)u;
    int32_t fracMask = (int32_t)0xff800000u;
    int32_t exp = (int32_t)((u & 0x7f800000u) >> 23) - 127;
    int32_t lshift = exp - 23;
    int32_t rshift = 23 - exp;
    int32_t sign = (lshift - 1) >> 31;
    lshift &= ~sign;
    rshift &= sign;
    int32_t nexp = ((i & 0x7fffffff) - 1) >> 31;
    i &= ~nexp;
    fracMask >>= (23 & sign) - rshift;
    fracMask |= ~sign;
    int32_t signBit = i >> 31;
    i &= 0x7fffff;
    i |= 0x800000;
    i &= fracMask;
    int32_t y = i;
    i = (i << 1) - 1;
    i |= signBit;
    i -= y;
    i += 1;
    i &= ~(exp >> 31);
    i >>= rshift;
    i <<= lshift;
    return i;
}

// @fnv 0x00e758f0 size=0x5e4 args=r0x10:f  FUN_00e758f0_shell::PackColorToUInt(afComponents) -> void. __thiscall. x87.
// result = (A<<24)|(R<<16)|(G<<8)|B, each = (uint8_t)(int)fistp(comp*255.0). Each fistp is preceded by `or 0xc00; fldcw`,
// so it TRUNCATES toward zero (NOT round-to-nearest); NaN/overflow -> INT32_MIN (0x80000000, low byte 0). The comp*255.0
// multiply is exact in double (23-bit mantissa * 8-bit). Stored to self+0x5e0 (u32). (Was lrint — wrong; the fldcw is honored.)
void PackColorToUInt(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr afComponents) {
    auto to8 = [&](uint32_t off) -> uint32_t {
        const double p = (double)m.f32(afComponents + off) * 255.0;              // fmul 255.0 (round-nearest, exact)
        int32_t i = (p >= -2147483648.0 && p < 2147483648.0) ? (int32_t)p        // fistp truncate toward zero
                                                             : (int32_t)0x80000000;// NaN/overflow -> INT32_MIN
        return (uint32_t)(uint8_t)i;                                             // low byte
    };
    uint32_t result = to8(0xcu);                 // alpha (comp[3])
    result = (result << 8) | to8(0x0u);          // comp[0]
    result = (result << 8) | to8(0x4u);          // comp[1]
    result = (result << 8) | to8(0x8u);          // comp[2]
    m.st<uint32_t>(self + 0x5e0u, result);
}

}  // namespace fnvg::hand
