// Guest-layout hand-port batch 10 (set V) — line-segment closest-point + box mass properties. Ground truth =
// lifted f_XXXXXXXX + symx87 in guest_hand_batch10.md. SSE single-precision; x87 compares/divide in double, rf() at
// float stores. -ffp-contract=off. Verify with tools/guestoracle.py --hand.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00d230e0 args=r0x10:f,r0x10:f,r0x10:f,r0x10:f ret=int  hkLineSegmentUtil_closestPointLineSeg(akPoint, kA, kB, kClosestOut) -> int. __cdecl. SSE.
// kAP=akPoint-kA, kAB=kB-kA; fProj=dot3(kAP,kAB), fLen2=dot3(kAB,kAB) (single-prec, order p2+(p1+p0)).
// fProj<=0 -> out=kA, ret 8. fLen2<=fProj -> out=kB, ret 4. else t=rf(fProj/fLen2); out=kA + t*kAB (4 lanes); ret 0. (NaN continues.)
int32_t hkLineSegmentUtil_closestPointLineSeg(fnvg::Mem m, fnvg::gaddr akPoint, fnvg::gaddr kA, fnvg::gaddr kB, fnvg::gaddr kClosestOut) {
    float ap[4], ab[4];
    for (uint32_t l = 0; l < 4u; ++l) {
        ap[l] = m.f32(akPoint + l * 4u) - m.f32(kA + l * 4u);   // kAP = akPoint - kA (subps, all 4 lanes)
        ab[l] = m.f32(kB + l * 4u) - m.f32(kA + l * 4u);        // kAB = kB - kA
    }
    const float fProj = (ap[2] * ab[2]) + ((ap[1] * ab[1]) + (ap[0] * ab[0]));
    const float fLen2 = (ab[2] * ab[2]) + ((ab[1] * ab[1]) + (ab[0] * ab[0]));
    if (fProj <= 0.0f) {
        for (uint32_t l = 0; l < 4u; ++l) m.st<uint32_t>(kClosestOut + l * 4u, m.u32(kA + l * 4u));
        return 8;
    }
    if (fLen2 <= fProj) {
        for (uint32_t l = 0; l < 4u; ++l) m.st<uint32_t>(kClosestOut + l * 4u, m.u32(kB + l * 4u));
        return 4;
    }
    const float t = rf((double)fProj / (double)fLen2);         // fdivp (x87 double), rounded to float
    for (uint32_t l = 0; l < 4u; ++l)
        m.st<float>(kClosestOut + l * 4u, (t * ab[l]) + m.f32(kA + l * 4u));  // kA + t*kAB
    return 0;
}

// @fnv 0x00d224c0 args=r0x40:f,r0x40:f,r0x40:f,r0x40:f  hkpCapsuleShape_closestPointLineSeg(A, B, B2, pt) -> void. __cdecl. SSE.
// A=point, B=start, B2=end, pt=out. kAB=B2-B; dot=dot3(B-A, B2-B); negDot=-dot (fchs); lenSq=dot3(kAB,kAB).
// negDot<=0 -> pt=B. lenSq<=negDot -> pt=B2. else t=rf(negDot/lenSq); pt=B + t*kAB (4 lanes). (NaN continues.)
void hkpCapsuleShape_closestPointLineSeg(fnvg::Mem m, fnvg::gaddr A, fnvg::gaddr B, fnvg::gaddr B2, fnvg::gaddr pt) {
    float ab[4], d[4];
    for (uint32_t l = 0; l < 4u; ++l) {
        ab[l] = m.f32(B2 + l * 4u) - m.f32(B + l * 4u);        // vEnd - vStart = kAB
        d[l]  = m.f32(B + l * 4u) - m.f32(A + l * 4u);          // vStart - vPoint
    }
    const float dot = (d[2] * ab[2]) + ((d[1] * ab[1]) + (d[0] * ab[0]));
    const float negDot = -dot;                                 // fchs (sign flip)
    const float lenSq = (ab[2] * ab[2]) + ((ab[1] * ab[1]) + (ab[0] * ab[0]));
    if (negDot <= 0.0f) {
        for (uint32_t l = 0; l < 4u; ++l) m.st<uint32_t>(pt + l * 4u, m.u32(B + l * 4u));
        return;
    }
    if (lenSq <= negDot) {
        for (uint32_t l = 0; l < 4u; ++l) m.st<uint32_t>(pt + l * 4u, m.u32(B2 + l * 4u));
        return;
    }
    const float t = rf((double)negDot / (double)lenSq);
    for (uint32_t l = 0; l < 4u; ++l)
        m.st<float>(pt + l * 4u, (t * ab[l]) + m.f32(B + l * 4u));  // vStart + t*kAB
}

// @fnv 0x00cebaf0 args=r0x10:f,f,r0x50:f ret=int  hkpInertiaTensorComputer_computeBoxVolumeMassProperties(halfExtents, mass, result) -> int. __cdecl. x87.
// mass<=0 (ordered) -> return 1 (NaN falls through). Else zero result[0x10..0x4f]; inertia diagonal + 8xyz buffer + mass.
// k = f32{(1/3@0x1099ee0) * mass}; diag @0x20/0x34/0x48; buffer@0x0 = (z*(y*x))*8.0@0x10240b0; mass@0x4.
int32_t hkpInertiaTensorComputer_computeBoxVolumeMassProperties(fnvg::Mem m, fnvg::gaddr halfExtents, float mass, fnvg::gaddr result) {
    if (mass <= 0.0f) return 1;                                // fcom/jp: ordered mass<=0 returns 1
    const double x = (double)m.f32(halfExtents + 0x0u);
    const double y = (double)m.f32(halfExtents + 0x4u);
    const double z = (double)m.f32(halfExtents + 0x8u);
    const double k = (double)rf(m.f64(0x01099ee0u) * (double)mass);   // k = f32{(1/3) * mass}
    for (uint32_t i = 0x10u; i < 0x50u; i += 4u) m.st<uint32_t>(result + i, 0u);  // 4 movaps zero (0x10..0x4f)
    m.st<float>(result + 0x20u, rf((y * y + z * z) * k));      // inertia(0,0) = (y²+z²)*k
    m.st<float>(result + 0x34u, rf((z * z + x * x) * k));      // inertia(1,1) = (z²+x²)*k
    m.st<float>(result + 0x48u, rf(k * (y * y + x * x)));      // inertia(2,2) = k*(y²+x²) (k first)
    m.st<float>(result + 0x00u, rf((z * (y * x)) * m.f64(0x010240b0u)));  // m_iBufferSize = 8xyz
    m.st<float>(result + 0x04u, mass);                         // m_fViscosityFriction = mass
    return 0;
}

}  // namespace fnvg::hand
