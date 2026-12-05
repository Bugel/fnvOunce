// Guest-layout hand-port batch 19 (Claude's set) — two exponent-bit finiteness checks + a quintic polynomial.
// Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch19.md. The isOk/HasFiniteValues checks test the raw
// exponent bits ((bits & 0x7f800000)==0x7f800000 -> NaN/Inf), NOT isfinite() (which can differ for denormals under
// some flags). x87 in host double, rf() at each fstp dword; qword consts read at runtime. -ffp-contract=off.
#include "fnvg/guest.h"

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00c7f4a0 regs=eax,esi,edx args=r0x10:i,r0x40:f,i  hkVector4isOk(uint8_t* out, const float* src, int count)
// -> gaddr(out). __cdecl via registers (out=eax, src=esi, count=edx — the lifted reads them with no stack loads). x87.
// count<=0 (signed test;jle) -> *out=1. Else for i in 0..count-1: if (bits(src[i]) & 0x7f800000)==0x7f800000 (NaN/Inf)
// -> *out=0, return out. Else *out=1. Returns out. FLAG: the eax/esi/edx convention is a best read — flag if it binds wrong.
fnvg::gaddr hkVector4isOk(fnvg::Mem m, fnvg::gaddr out, fnvg::gaddr src, int32_t count) {
    for (int32_t i = 0; i < count; ++i) {                     // test edx; jle skip (signed); loop while i<count (jl)
        const uint32_t bits = m.u32(src + (uint32_t)i * 4u);  // fld [esi+i*4]; fstp/mov -> bits
        if ((bits & 0x7f800000u) == 0x7f800000u) {            // and 0x7f800000; cmp 0x7f800000; je
            m.st<uint8_t>(out, 0u);
            return out;
        }
    }
    m.st<uint8_t>(out, 1u);
    return out;
}

// @fnv 0x00ce50e0 size=0x30 args=r0x10:i  Matrix::HasFiniteValues(bool* pbFinite) -> gaddr(pbFinite). __thiscall. x87. ret 0x4.
// values@self[0..0x2c] (12 floats). For index 0..11 EXCEPT 3 and 11 (homogeneous w lanes): if (bits(values[index]) &
// 0x7f800000)==0x7f800000 (NaN/Inf) -> *pbFinite=0, return pbFinite. Else *pbFinite=1. Raw-u32 exponent bit test.
fnvg::gaddr Matrix_HasFiniteValues(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr pbFinite) {
    for (int32_t index = 0; index < 12; ++index) {            // inc eax; cmp eax,0xc; jl
        if (index == 3 || index == 11) continue;              // cmp eax,3 je / cmp eax,0xb je -> skip
        const uint32_t bits = m.u32(self + (uint32_t)index * 4u);  // fld [ecx+index*4]; fstp/mov -> bits
        if ((bits & 0x7f800000u) == 0x7f800000u) {
            m.st<uint8_t>(pbFinite, 0u);
            return pbFinite;
        }
    }
    m.st<uint8_t>(pbFinite, 1u);
    return pbFinite;
}

// @fnv 0x00c5d2b0 ret=x87  EvaluateQuinticPolynomial(float x) -> float (ST0). __cdecl. x87.
// result = rf( (x^5 * C1@0x1034208 - x^4 * C2@0x1015a38) + x^3 * C3@0x1020758 ). Powers by repeated fmul in x87 double
// (x fld'd to double); C1/C2/C3 are qword (double) consts. fsubp (term1-term2) then faddp (+term3), round at final fstp.
float EvaluateQuinticPolynomial_00c5d2b0(fnvg::Mem m, float x) {
    const double xd = (double)x;
    const double x2 = xd * xd, x3 = x2 * xd, x4 = x3 * xd, x5 = x4 * xd;   // left-to-right fmul chain
    const double C1 = m.f64(0x01034208u), C2 = m.f64(0x01015a38u), C3 = m.f64(0x01020758u);
    return rf((x5 * C1 - x4 * C2) + x3 * C3);
}

}  // namespace fnvg::hand
