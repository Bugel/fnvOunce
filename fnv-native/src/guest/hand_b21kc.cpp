// Guest-layout hand-port batch 21 (set KC). Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch21.md.
// SSE single-precision per op; x87 in host double, rf() at each fstp dword; consts read at runtime. -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>
#include <string.h>

namespace fnvg::hand {

using fnvg::rf;

// prelude: 16-byte movaps block + raw-bits<->float helpers.
struct V16kc { uint32_t w[4]; };
static inline float  fkc(uint32_t b){ float f; memcpy(&f,&b,4); return f; }
static inline uint32_t bkc(float f){ uint32_t b; memcpy(&b,&f,4); return b; }

// @fnv 0x00da0bd0 regs=stack,eax,ecx ret=x87 args=r0x10:f,r0x10:f,r0x10:f  Runtime_ComputeValues_00da0bd0(pC, pA, pB)
// -> float (ST0). __cdecl via registers (pA=eax, pB=ecx, pC=[ebp+8] stack). SSE. Scalar triple product:
// cr = (b x a) per-lane (cr0=bz*ay-by*az, cr1=bx*az-bz*ax, cr2=by*ax-bx*ay); t = cr*c; return t.z + (t.y + t.x).
// Result movss'd to a float slot then fld'd -> float-widened-to-ST0. FLAG: the stack,eax,ecx convention is a best read.
float Runtime_ComputeValues_00da0bd0(fnvg::Mem m, fnvg::gaddr pC, fnvg::gaddr pA, fnvg::gaddr pB) {
    const V16kc a = m.ld<V16kc>(pA);                 // movaps [eax]
    const V16kc b = m.ld<V16kc>(pB);                 // movaps [ecx]
    const V16kc c = m.ld<V16kc>(pC);                 // movaps [edx]=[ebp+8]
    const float ax = fkc(a.w[0]), ay = fkc(a.w[1]), az = fkc(a.w[2]);
    const float bx = fkc(b.w[0]), by = fkc(b.w[1]), bz = fkc(b.w[2]);
    const float cx = fkc(c.w[0]), cy = fkc(c.w[1]), cz = fkc(c.w[2]);
    const float cr0 = (bz * ay) - (by * az);         // m2.l0(b2*a2=bz*ay) - m1.l0(b1*a1=by*az)
    const float cr1 = (bx * az) - (bz * ax);
    const float cr2 = (by * ax) - (bx * ay);
    const float t0 = cr0 * cx, t1 = cr1 * cy, t2 = cr2 * cz;   // mulps cr,c
    const float h1 = t1 + t0;                         // addss(shuffle 0x55 = t.y, t) -> t.y + t.x
    return t2 + h1;                                   // addss(shuffle 0xaa = t.z, h1) -> t.z + (t.y+t.x)
}

// @fnv 0x00e33610 args=f,i,r0x8:f,r0x20:f,r0x10:f  Runtime_ComputeValues_00e33610(float value, int unused, float* range,
// __m128* ends, __m128* result) -> void. __cdecl. x87+SSE. A lerp:
// d0 = rf(value - range[0]); d1 = rf(range[1] - value); t = d0 / (d1 + d0) (addss/divss single); broadcast t.
// result[l] = (DAT@0x10ec7f0[l] - t) * ends[0][l] + t * ends[1][l]. Single-precision per op; consts read at runtime.
void Runtime_ComputeValues_00e33610(fnvg::Mem m, float value, uint32_t /*unused*/, fnvg::gaddr range,
                                    fnvg::gaddr ends, fnvg::gaddr result) {
    const float d0 = rf((double)value - (double)m.f32(range + 0x0u));   // fsub; fstp dword
    const float d1 = rf((double)m.f32(range + 0x4u) - (double)value);   // fsubr; fstp dword
    const float denom = d1 + d0;                      // addss (single)
    const float t = d0 / denom;                       // divss (single)
    const V16kc dat = m.ld<V16kc>(0x010ec7f0u);
    const V16kc e0 = m.ld<V16kc>(ends + 0x0u);
    const V16kc e1 = m.ld<V16kc>(ends + 0x10u);
    V16kc out;
    for (int l = 0; l < 4; ++l)
        out.w[l] = bkc((fkc(dat.w[l]) - t) * fkc(e0.w[l]) + t * fkc(e1.w[l]));  // (DAT-t)*ends0 + t*ends1
    m.st<V16kc>(result, out);                         // movaps [result]
}

// @fnv 0x00ac7990 ret=int  Runtime_UpdateState_00ac7990(int aiLeft, int aiRight) -> int32_t (eax). __cdecl. x87.
// v = (double)aiLeft + (double)aiRight (fild/fiadd, stored as qword double). if (v < -2147483648.0@0x1094ba8) return
// 0x80000000; else if (v > 2147483647.0@0x10a2f90) return 0x7fffffff; else return (int)v (truncate toward zero). NaN -> (int)v.
int32_t Runtime_UpdateState_00ac7990(fnvg::Mem m, int32_t aiLeft, int32_t aiRight) {
    const double v = (double)aiLeft + (double)aiRight;
    if (v < m.f64(0x01094ba8u)) return (int32_t)0x80000000u;   // fcomp MIN vs v; v<MIN -> MIN
    if (v > m.f64(0x010a2f90u)) return 0x7fffffff;             // fcomp MAX vs v; v>MAX -> MAX
    return (int32_t)(int64_t)v;                                // call 0xec62c0: (int64_t) truncate, low 32 bits
}

}  // namespace fnvg::hand
