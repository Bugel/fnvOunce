// Guest-layout hand-port batch 10 set U. Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch10.md.
// SSE = single-precision; x87 = double intermediates, rf() at float stores. -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// --- SSE helpers (prelude): a 4-lane float vector and the exact x86 SSE ops, for 1:1 transcription. ---
namespace {
struct V4 { float v[4]; };
inline V4 vld(fnvg::Mem m, fnvg::gaddr a) { return V4{ m.f32(a), m.f32(a + 4u), m.f32(a + 8u), m.f32(a + 12u) }; }
inline void vst(fnvg::Mem m, fnvg::gaddr a, const V4& x) {
    m.st<float>(a, x.v[0]); m.st<float>(a + 4u, x.v[1]); m.st<float>(a + 8u, x.v[2]); m.st<float>(a + 12u, x.v[3]);
}
inline V4 shuf(const V4& a, const V4& b, unsigned i) {
    return V4{ a.v[i & 3], a.v[(i >> 2) & 3], b.v[(i >> 4) & 3], b.v[(i >> 6) & 3] };
}
inline V4 vmul(const V4& a, const V4& b) { return V4{ a.v[0]*b.v[0], a.v[1]*b.v[1], a.v[2]*b.v[2], a.v[3]*b.v[3] }; }
inline V4 vadd(const V4& a, const V4& b) { return V4{ a.v[0]+b.v[0], a.v[1]+b.v[1], a.v[2]+b.v[2], a.v[3]+b.v[3] }; }
inline V4 vsub(const V4& a, const V4& b) { return V4{ a.v[0]-b.v[0], a.v[1]-b.v[1], a.v[2]-b.v[2], a.v[3]-b.v[3] }; }
inline V4 unpckl(const V4& a, const V4& b) { return V4{ a.v[0], b.v[0], a.v[1], b.v[1] }; }
inline V4 unpckh(const V4& a, const V4& b) { return V4{ a.v[2], b.v[2], a.v[3], b.v[3] }; }
inline V4 movlh(V4 a, const V4& b) { a.v[2] = b.v[0]; a.v[3] = b.v[1]; return a; }   // dst[2,3]=src[0,1]
inline V4 movhl(V4 a, const V4& b) { a.v[0] = b.v[2]; a.v[1] = b.v[3]; return a; }   // dst[0,1]=src[2,3]
}  // namespace

// @fnv 0x00d1e9f0  hkpBoxMotion::ApplyImpulseAtPoint(const hkVector4& imp, const hkVector4& p) -> void. __thiscall. SSE.
// 1:1 transcription of the lifted. transVel += invMass*imp; then angVel += R*(inertia .* (R^T*(relPos x imp))).
void hkpBoxMotion_ApplyImpulseAtPoint(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr imp, fnvg::gaddr p) {
    V4 x0 = vld(m, self + 0xc0u);
    x0 = shuf(x0, x0, 0xff);
    V4 x1 = x0; x1 = shuf(x1, x0, 0x0);
    x0 = vld(m, imp);
    x1 = vmul(x1, x0);
    x0 = vld(m, self + 0xd0u);
    x1 = vadd(x1, x0);
    vst(m, self + 0xd0u, x1);                       // m_kTranslationalVelocity += invMass*imp
    x0 = vld(m, self + 0x60u);
    x1 = vld(m, p);
    V4 x6 = vld(m, self + 0x30u);
    x1 = vsub(x1, x0);                              // relPos = p - com
    x0 = vld(m, imp);
    V4 x2 = x0; x2 = shuf(x2, x0, 0xc9);
    V4 x3 = x1; x3 = shuf(x3, x1, 0xd2);
    x2 = vmul(x2, x3);
    x1 = shuf(x1, x1, 0xc9);
    x0 = shuf(x0, x0, 0xd2);
    x0 = vmul(x0, x1);
    x1 = vld(m, self + 0x10u);
    x0 = vsub(x0, x2);                              // crossWs = relPos x imp (exe order)
    x2 = vld(m, self + 0x20u);
    x3 = x1;
    x1 = unpckh(x1, x2);
    x3 = unpckl(x3, x2);
    V4 x4 = x1;
    x1 = x0; x1 = shuf(x1, x0, 0x55);
    V4 x5 = x3; x5 = movlh(x5, x6);
    x2 = x5; x2 = movhl(x2, x3);
    x3 = vld(m, self + 0x10u);
    x2 = shuf(x2, x6, 0xd4);
    x1 = vmul(x1, x2);
    x2 = x0; x2 = shuf(x2, x0, 0x0);
    x2 = vmul(x2, x5);
    x1 = vadd(x1, x2);
    x2 = vld(m, self + 0x20u);
    x0 = shuf(x0, x0, 0xaa);
    x4 = shuf(x4, x6, 0xe4);
    x4 = vmul(x4, x0);
    x0 = vld(m, self + 0xc0u);
    x1 = vadd(x1, x4);                              // crossLs = R^T * crossWs
    x1 = vmul(x1, x0);                              // deltaVelLs = inertiaAndMassInv .* crossLs
    x0 = x1; x0 = shuf(x0, x1, 0x55);
    x0 = vmul(x0, x2);
    x2 = x1; x2 = shuf(x2, x1, 0x0);
    x2 = vmul(x2, x3);
    x0 = vadd(x0, x2);
    x2 = x1; x2 = shuf(x2, x1, 0xaa);
    x1 = vld(m, self + 0x30u);
    x2 = vmul(x2, x1);
    x1 = vld(m, self + 0xe0u);
    x0 = vadd(x0, x2);                              // deltaVelWs = R * deltaVelLs
    x0 = vadd(x0, x1);
    vst(m, self + 0xe0u, x0);                       // m_kAngularVelocity += deltaVelWs
}

// @fnv 0x00a6e1f0  NiQuaternion::SetRotationFromEulerXYZ(afXAngle, afYAngle, afZAngle) -> void. __thiscall. x87.
// angles declared float (fld'd). ax=rf(-X*0.5), ay=rf(Y*0.5), az=rf(-Z*0.5); c/s = rf(cos/sin). cycz=rf(cz*cy),
// sysz=rf(sz*sy). Stores (products/sums in double, rf once): W,X use cycz/sysz; Y,Z are triple products (operand
// order traced from the lifted exactly). 0.5 = double const @0x1011588.
void NiQuaternion_SetRotationFromEulerXYZ(fnvg::Mem m, fnvg::gaddr self, float afXAngle, float afYAngle, float afZAngle) {
    const float ax = rf(-(double)afXAngle * 0.5);
    const float ay = rf((double)afYAngle * 0.5);
    const float az = rf(-(double)afZAngle * 0.5);
    const float cx = rf(cos((double)ax)), sx = rf(sin((double)ax));
    const float cy = rf(cos((double)ay)), sy = rf(sin((double)ay));
    const float cz = rf(cos((double)az)), sz = rf(sin((double)az));
    const float cycz = rf((double)cz * (double)cy);
    const float sysz = rf((double)sz * (double)sy);
    m.st<float>(self + 0x0u, rf((double)cycz * (double)cx + (double)sysz * (double)sx));
    m.st<float>(self + 0x4u, rf((double)cycz * (double)sx - (double)sysz * (double)cx));
    m.st<float>(self + 0x8u, rf(((double)sx * (double)cy) * (double)sz + ((double)sy * (double)cx) * (double)cz));
    m.st<float>(self + 0xcu, rf((double)sz * ((double)cx * (double)cy) - (double)cz * ((double)sx * (double)sy)));
}

// @fnv 0x00ced230 args=f,r0x1f0:f  hkpInertiaTensorComputer_clipInertia(float afDivisor, S_T* pData) -> void. __cdecl. x87.
// a = max3(d50,d64,d78) via S_MaxGT; a = rf(a/afDivisor); then clamp-select each. S_MaxGT(a,b)=(b<a)?a:b (NaN->b);
// S_MaxLT(a,b)=(b>a)?b:a (NaN->a) — they differ only in tie/NaN. 14 paths = the 5 inlined compare-selects. fdiv order a/afDivisor.
void hkpInertiaTensorComputer_clipInertia(fnvg::Mem m, float afDivisor, fnvg::gaddr pData) {
    const float d50 = m.f32(pData + 0x50u);
    const float d64 = m.f32(pData + 0x64u);
    const float d78 = m.f32(pData + 0x78u);
    auto maxGT = [](float a, float b) { return (b < a) ? a : b; };
    auto maxLT = [](float a, float b) { return (b > a) ? b : a; };
    float a = maxGT(d50, d64);
    a = maxGT(a, d78);
    a = rf((double)a / (double)afDivisor);
    m.st<float>(pData + 0x50u, maxGT(d50, a));    // S_MaxGT(pData->unk50, a)
    m.st<float>(pData + 0x64u, maxLT(a, d64));    // S_MaxLT(a, pData->unk64)
    m.st<float>(pData + 0x78u, maxLT(a, d78));    // S_MaxLT(a, pData->unk78)
}

}  // namespace fnvg::hand
