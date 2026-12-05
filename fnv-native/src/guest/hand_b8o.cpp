// Guest-layout hand-port batch 8 (Fork O) — Havok shape/quaternion/aabb leaves. Ground truth = lifted f_XXXXXXXX
// + symx87 in guest_hand_batch8.md. SSE = plain single-precision; x87 = double + rf() at float stores. -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>
#include <string.h>

namespace fnvg::hand {

using fnvg::rf;

// x86-SSE NaN propagation for values that DECIDE a mask/branch (movmskps, sign test). A binary SSE op returns the
// FIRST operand's NaN (quieted, |0x00400000), or the default NaN 0xffc00000 (sign SET) when the op itself is invalid
// (inf-inf, 0*inf). Plain host arithmetic (esp. aarch64, default NaN sign CLEAR 0x7fc00000, and commutative-operand
// swaps) would give a different NaN sign and flip the mask. Use these ONLY on the deciding value; plain math elsewhere.
static inline uint32_t o8_bits(float f){ uint32_t b; memcpy(&b,&f,4); return b; }
static inline float    o8_frm(uint32_t b){ float f; memcpy(&f,&b,4); return f; }
static inline float o8_sse_mul(float a, float b){
    if (a != a) return o8_frm(o8_bits(a) | 0x00400000u);
    if (b != b) return o8_frm(o8_bits(b) | 0x00400000u);
    float r = a * b; return (r != r) ? o8_frm(0xffc00000u) : r;
}
static inline float o8_sse_add(float a, float b){
    if (a != a) return o8_frm(o8_bits(a) | 0x00400000u);
    if (b != b) return o8_frm(o8_bits(b) | 0x00400000u);
    float r = a + b; return (r != r) ? o8_frm(0xffc00000u) : r;
}
static inline float o8_sse_sub(float a, float b){
    if (a != a) return o8_frm(o8_bits(a) | 0x00400000u);
    if (b != b) return o8_frm(o8_bits(b) | 0x00400000u);
    float r = a - b; return (r != r) ? o8_frm(0xffc00000u) : r;
}

// @fnv 0x00d20110 args=r0x60:f  hkpTriangleShape::GetCollisionSpheres(hkSphere* sphereBuffer) const -> gaddr. __thiscall.
// 3 spheres (VertexA@0x20 / B@0x30 / C@0x40, each 16B + m_radius@0x10 at w). If m_isExtruded@0x17: +3 extruded spheres
// (extrusion@0x50 added). COUNT-DEPENDENT output: 0x30 bytes normally, 0x60 when extruded (region sized 0x60).
fnvg::gaddr hkpTriangleShape_GetCollisionSpheres(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr sphereBuffer) {
    const uint32_t radius = m.u32(self + 0x10u);
    auto copy16 = [&](fnvg::gaddr dst, fnvg::gaddr src) {
        for (uint32_t i = 0; i < 16u; i += 4u) m.st<uint32_t>(dst + i, m.u32(src + i));
    };
    copy16(sphereBuffer + 0x00u, self + 0x20u); m.st<uint32_t>(sphereBuffer + 0x0cu, radius); // VertexA
    copy16(sphereBuffer + 0x10u, self + 0x30u); m.st<uint32_t>(sphereBuffer + 0x1cu, radius); // VertexB
    copy16(sphereBuffer + 0x20u, self + 0x40u); m.st<uint32_t>(sphereBuffer + 0x2cu, radius); // VertexC
    if (m.u8(self + 0x17u) != 0) {
        for (uint32_t i = 0; i < 16u; i += 4u) m.st<float>(sphereBuffer + 0x30u + i, m.f32(self + 0x50u + i) + m.f32(self + 0x20u + i)); // extr + A
        m.st<uint32_t>(sphereBuffer + 0x3cu, radius);
        for (uint32_t i = 0; i < 16u; i += 4u) m.st<float>(sphereBuffer + 0x40u + i, m.f32(self + 0x50u + i) + m.f32(self + 0x30u + i)); // extr + B
        m.st<uint32_t>(sphereBuffer + 0x4cu, radius);
        for (uint32_t i = 0; i < 16u; i += 4u) m.st<float>(sphereBuffer + 0x50u + i, m.f32(self + 0x40u + i) + m.f32(self + 0x50u + i)); // C + extr (order!)
        m.st<uint32_t>(sphereBuffer + 0x5cu, radius);
    }
    return sphereBuffer;
}

// @fnv 0x00c74c90 floats=0x0,0x4,0x8,0xc ret=int args=r0x10:f  NormVec_cls::hkQuaternion_getAxis(__m128* axisOut) -> gaddr. __thiscall. SSE.
// (axisOut __m128* out region float-typed so the NaN diffs classify NaN-only / caveat.)
// axis = normalize(m_v.xyz via rsqrt refine) * m_v; if m_v.w<0, negate (XOR signmask@0x10c44d0). self is a 16B shell.
// rsqrtss modeled as recomp's exact 1/sqrtf; refine (0.5*inv)*(3-(len*inv)*inv). zero-len -> 0 (cmpeq+andnot).
fnvg::gaddr hkQuaternion_getAxis(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr axisOut) {
    const float vx = m.f32(self + 0x0u), vy = m.f32(self + 0x4u), vz = m.f32(self + 0x8u), vw = m.f32(self + 0xcu);
    const float c_zero = m.f32(0x01011d78u), c_three = m.f32(0x01017718u), c_half = m.f32(0x01016248u);
    const float sx = vx * vx, sy = vy * vy, sz = vz * vz;
    const float vLenSq = sz + (sy + sx);                 // addss(z, addss(y, x))
    const float vInvLen = 1.0f / sqrtf(vLenSq);          // rsqrtss (recomp exact)
    const float vT = (vLenSq * vInvLen) * vInvLen;
    const float vRefined = (c_half * vInvLen) * (c_three - vT);
    const float s0 = (vLenSq == c_zero) ? 0.0f : vRefined; // cmpeqss + andnot
    const float r[4] = { s0 * vx, s0 * vy, s0 * vz, s0 * vw };
    const bool neg = (vw < 0.0f);                        // movemask(cmplt(vVec,0)) & 8
    for (uint32_t l = 0; l < 4u; ++l) {
        uint32_t b; memcpy(&b, &r[l], 4);
        if (neg) b ^= m.u32(0x010c44d0u + l * 4u);
        m.st<uint32_t>(axisOut + l * 4u, b);
    }
    return axisOut;
}

// @fnv 0x00d6bec0 args=r0x10:f,r0x10:f  hkQuaternion::UpdateFields(const hkQuaternion& q, hkVector4& out) const -> void. __thiscall. SSE.
// (q input + out __m128 regions float-typed so the adversarial NaN diff classifies NaN-only / caveat.)
// out = 2*( cross-ish(q,self) - q.w*self + self.w*q ); if horizontal-dot(q,self) sign bit set, XOR signmask@0x10c44d0.
void hkQuaternion_UpdateFields(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr q, fnvg::gaddr out) {
    float qv[4], vv[4];
    for (uint32_t l = 0; l < 4u; ++l) { qv[l] = m.f32(q + l * 4u); vv[l] = m.f32(self + l * 4u); }
    const int d2[4] = { 2, 0, 1, 3 }, c9[4] = { 1, 2, 0, 3 };   // shufps 0xd2 / 0xc9
    // res[] carries input NaNs into the stored output (float-typed region), but the NaN that survives per lane is
    // x86's: each subps/addps/mulps keeps the DEST (first) operand's NaN, in the exe's exact order. Plain host math
    // picked the wrong lane's NaN (21 diffs; payloads swapped between lanes). Reproduce the op order with x86-NaN helpers.
    float res[4];
    for (uint32_t l = 0; l < 4u; ++l) {
        const float cross = o8_sse_sub(o8_sse_mul(qv[d2[l]], vv[c9[l]]), o8_sse_mul(qv[c9[l]], vv[d2[l]]));  // subps: q[d2]*v[c9] - q[c9]*v[d2]
        float o = o8_sse_sub(cross, o8_sse_mul(qv[3], vv[l]));   // subps: cross - q.w*self
        o = o8_sse_add(o8_sse_mul(vv[3], qv[l]), o);             // addps: self.w*q + o
        res[l] = o8_sse_add(o, o);                               // addps: o + o (*2)
    }
    // The dot d=q*self; lane0 = horizontal sum feeds movmskps/test al,0x1 — its SIGN decides the XOR flip, which flips
    // the FINITE res lanes too (hard diffs, not a caveat). Under the x86-exact reference (lifted_x86nan.h, SSEF_x86 =
    // DEST-first NaN), match the EXE's exact asm operand order read from lifted f_00d6bec0:
    //   mulps X(2)=[eax]=q, X(0)=[ecx]=self  -> d = q*self   (NaN winner = q[l], the DEST)    => o8_sse_mul(qv[l], vv[l])
    //   addps X(0)={d2,d3,..},X(2)=d          -> e0=d2+d0 (dest d2), e1=d3+d1 (dest d3)
    //   addps X(2)={e1,e0,..},X(0)=e          -> lane0 = e1+e0 (dest e1)                       => add(add(d3,d1),add(d2,d0))
    // Verified in the g++ -O2 oracle harness (prog_models + lifted_bodies, x86-exact ref): S=0, all 2048 vectors exact.
    const float dot0 = o8_sse_mul(qv[0], vv[0]), dot1 = o8_sse_mul(qv[1], vv[1]);
    const float dot2 = o8_sse_mul(qv[2], vv[2]), dot3 = o8_sse_mul(qv[3], vv[3]);
    const float dsum = o8_sse_add(o8_sse_add(dot3, dot1), o8_sse_add(dot2, dot0));  // dest-first: q*self, e1=(d3+d1) first
    const bool neg = (o8_bits(dsum) >> 31) != 0;          // movmskps & 1 = lane0 sign bit
    for (uint32_t l = 0; l < 4u; ++l) {
        uint32_t rb; memcpy(&rb, &res[l], 4);
        if (neg) rb ^= m.u32(0x010c44d0u + l * 4u);
        m.st<uint32_t>(out + l * 4u, rb);
    }
}

// @fnv 0x00d26230  hkAabbUtil_calcAabb(localToWorld, halfExtents, center, float extraRadius, aabbOut) -> void. __cdecl. SSE.
// maxExt = |he.x*c0| + |he.y*c1| + (|he.z*c2| + extra); vCenter = c.x*c0 + c.y*c1 + (c.z*c2 + translate);
// aabbOut.min@0 = (-maxExt) + vCenter; aabbOut.max@0x10 = vCenter + maxExt. abs mask @0x1017d10, neg mask @0x10c44d0.
void hkAabbUtil_calcAabb(fnvg::Mem m, fnvg::gaddr localToWorld, fnvg::gaddr halfExtents, fnvg::gaddr center,
                         float extraRadius, fnvg::gaddr aabbOut) {
    float c0[4], c1[4], c2[4], tr[4];
    for (uint32_t l = 0; l < 4u; ++l) {
        c0[l] = m.f32(localToWorld + 0x00u + l * 4u);
        c1[l] = m.f32(localToWorld + 0x10u + l * 4u);
        c2[l] = m.f32(localToWorld + 0x20u + l * 4u);
        tr[l] = m.f32(localToWorld + 0x30u + l * 4u);
    }
    const float hex = m.f32(halfExtents + 0x0u), hey = m.f32(halfExtents + 0x4u), hez = m.f32(halfExtents + 0x8u);
    const float cx = m.f32(center + 0x0u), cy = m.f32(center + 0x4u), cz = m.f32(center + 0x8u);
    for (uint32_t l = 0; l < 4u; ++l) {
        const uint32_t absm = m.u32(0x01017d10u + l * 4u), negm = m.u32(0x010c44d0u + l * 4u);
        auto absf = [&](float x) { uint32_t b; memcpy(&b, &x, 4); b &= absm; float r; memcpy(&r, &b, 4); return r; };
        const float tX = absf(hex * c0[l]), tY = absf(hey * c1[l]), tZ = absf(hez * c2[l]);
        const float maxExt = (tX + tY) + (tZ + extraRadius);
        const float t2 = cz * c2[l] + tr[l];
        const float vCenter = (cx * c0[l] + cy * c1[l]) + t2;
        uint32_t meb; memcpy(&meb, &maxExt, 4); meb ^= negm; float negMax; memcpy(&negMax, &meb, 4);
        m.st<float>(aabbOut + 0x10u + l * 4u, vCenter + maxExt);   // max corner
        m.st<float>(aabbOut + 0x00u + l * 4u, negMax + vCenter);   // min corner
    }
}

}  // namespace fnvg::hand
