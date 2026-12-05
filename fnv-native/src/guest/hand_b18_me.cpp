// Guest-layout hand-port batch 18 (Claude's set) — a dot, a clamped acos, and the fast-inverse-sqrt NiFastSqrt.
// Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch18.md. x87 in host double, rf() at each fstp dword;
// consts read at runtime from their guest addresses. All three return a float in ST0 (ret=x87). -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>
#include <string.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00b2a180 ret=x87  Dot(const NiPoint3& point) -> float (ST0). __thiscall. x87. this={a@0,b@4,c@8}.
// return rf( (a*point.x + b*point.y) + c*point.z ). this-field first in each fmul; all x87 double, round at final fstp. ret 0x4.
float Dot_00b2a180(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr point) {
    const double a = (double)m.f32(self + 0x0u), b = (double)m.f32(self + 0x4u), c = (double)m.f32(self + 0x8u);
    const double x = (double)m.f32(point + 0x0u), y = (double)m.f32(point + 0x4u), z = (double)m.f32(point + 0x8u);
    return rf((a * x + b * y) + c * z);
}

// @fnv 0x00c74a70 ret=x87  ClampedAcos(float fValue) -> float (ST0). __cdecl. x87.
// if (fabs(fValue) >= 1.0@0x1012068(dword)) return (fValue > 0.0) ? 0.0f : PI(3.1415927f); else return rf(acos((double)fValue)).
// fcomp(fabs,1.0)+test ah,0x5: fabs>=1.0 (ordered) -> clamp; fabs<1.0 OR NaN -> acos. The C '>=' routes NaN to acos
// automatically (NaN>=1.0 is false), and acos(NaN)=NaN. acos computed in double, rounded to float.
float ClampedAcos_00c74a70(fnvg::Mem m, float fValue) {
    if (fabsf(fValue) >= m.f32(0x01012068u)) {                 // fabs>=1.0 (NaN -> false -> else/acos)
        return (fValue > 0.0f) ? 0.0f : 3.1415927f;            // fcom 0.0 vs arg: >0 -> 0.0, else PI
    }
    return rf(acos((double)fValue));
}

// @fnv 0x00c1ced0 ret=x87  NiFastSqrt(float number) -> float (ST0). __cdecl. x87. Fast inverse-sqrt (0x5f3759df) * number.
// i = bits(number); i = 0x5f3759df - (i >> 1) (SAR = arithmetic/signed); y = reinterpret_float(i).
// fHalfX = f32{0.5@0x1011588 * number}; refined = f32{(1.5@0x1016ff0 - (fHalfX*y)*y) * y}; return f32{number * refined}.
// Transcribed exactly (NOT sqrtf): the exe's approximation is the ground truth. Each fstp dword rounds to float.
float NiFastSqrt_00c1ced0(fnvg::Mem m, float number) {
    uint32_t ib; memcpy(&ib, &number, 4);                      // fst dword [esp+8]; mov eax -> bits(number)
    const int32_t i = 0x5f3759df - ((int32_t)ib >> 1);        // sar eax (arithmetic); sub ecx,eax
    float y; uint32_t iu = (uint32_t)i; memcpy(&y, &iu, 4);    // reinterpret magic int -> float
    const double half = m.f64(0x01011588u);                   // 0.5 (qword)
    const float fHalfX = rf(half * (double)number);           // fmul; fstp dword [esp]
    const double threehalf = m.f64(0x01016ff0u);              // 1.5 (qword)
    const float refined = rf((threehalf - ((double)fHalfX * (double)y) * (double)y) * (double)y);  // fstp dword [esp+8]
    return rf((double)number * (double)refined);              // fmul dword; fstp dword
}

}  // namespace fnvg::hand
