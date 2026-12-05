// Guest-layout hand-port batch 10 set W. Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch10.md.
// SSE single-precision vector math; x87 double for the scalar compares/divides (rf() at each fstp). -ffp-contract=off.
// 16-byte movaps loads read all 4 lanes (footprint must match the exe near page edges).
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00de9e10 args=r0x10:f,r0x10:f,r0x10:f,r0x10:f,r0x4:f  squaredDistanceFromPointToLine(a,b,c,result,optionalResult) -> float(ST0). __cdecl. SSE.
// d1=b-a, d2=c-b; t=(DAT_010c7160 - dot3(d2,d1)) / dot3(d2,d2), clamped to [0,1] (NaN->t); v=t*d2+d1;
// *result = DAT_01012054 * v (16B); if optionalResult: *optionalResult=t_clamped; return dot3(v,v). optionalResult may be null.
float squaredDistanceFromPointToLine(fnvg::Mem m, fnvg::gaddr a_, fnvg::gaddr b_, fnvg::gaddr c_,
                                     fnvg::gaddr result, fnvg::gaddr optionalResult) {
    float a[4], b[4], c[4];
    for (uint32_t i = 0; i < 4u; ++i) { a[i] = m.f32(a_ + i * 4u); b[i] = m.f32(b_ + i * 4u); c[i] = m.f32(c_ + i * 4u); }
    float d1[4], d2[4], mm[4], n2[4];
    for (uint32_t i = 0; i < 4u; ++i) { d1[i] = b[i] - a[i]; d2[i] = c[i] - b[i]; }
    for (uint32_t i = 0; i < 4u; ++i) { mm[i] = d2[i] * d1[i]; n2[i] = d2[i] * d2[i]; }
    const float sum = mm[2] + (mm[1] + mm[0]);
    const float num = m.f32(0x010c7160u) - sum;
    const float nsum = n2[2] + (n2[1] + n2[0]);
    const float t = num / nsum;
    float k;
    if (t < 0.0f) k = 0.0f; else if (t > 1.0f) k = 1.0f; else k = t;   // x87 fcom clamp; NaN -> t
    float v[4];
    for (uint32_t i = 0; i < 4u; ++i) v[i] = k * d2[i] + d1[i];        // (k*d2)+d1
    const float neg = m.f32(0x01012054u);
    for (uint32_t i = 0; i < 4u; ++i) m.st<float>(result + i * 4u, neg * v[i]);
    if (optionalResult != 0u) m.st<float>(optionalResult, k);
    float sq[4];
    for (uint32_t i = 0; i < 4u; ++i) sq[i] = v[i] * v[i];
    return sq[2] + (sq[1] + sq[0]);
}

// @fnv 0x00e463d0 args=r0x10:f,r0x10:f,r0x10:f,f,r0x10:f  calcVelocityToTarget(from,to,dir,float t,out) -> void. __cdecl. SSE+x87.
// diff=to-from; dist=sqrt(|diff|²). if !(eps<dist) [dist<=eps or NaN]: out=diff. else: factor=rf(rf(dist/t)*DAT_01011598);
// vec=factor*dir; if(|vec|²sqrt > t) vec *= rf(t/|vec|); ratio=rf(t/dist); out = ratio*diff + vec. eps=DAT_0104da4c.
void calcVelocityToTarget(fnvg::Mem m, fnvg::gaddr from, fnvg::gaddr to, fnvg::gaddr dir, float t, fnvg::gaddr out) {
    const float eps = m.f32(0x0104da4cu);
    float a[4], b[4], c[4];
    for (uint32_t i = 0; i < 4u; ++i) { a[i] = m.f32(from + i * 4u); b[i] = m.f32(to + i * 4u); c[i] = m.f32(dir + i * 4u); }
    float diff[4], sq[4];
    for (uint32_t i = 0; i < 4u; ++i) diff[i] = b[i] - a[i];
    for (uint32_t i = 0; i < 4u; ++i) sq[i] = diff[i] * diff[i];
    const float dist = sqrtf(sq[2] + (sq[1] + sq[0]));
    if (!(eps < dist)) {                                   // dist<=eps or NaN -> out = diff
        for (uint32_t i = 0; i < 4u; ++i) m.st<float>(out + i * 4u, diff[i]);
        return;
    }
    const float invRatio = rf((double)dist / (double)t);
    const float factor = rf((double)invRatio * m.f64(0x01011598u));
    float va[4];
    for (uint32_t i = 0; i < 4u; ++i) va[i] = factor * c[i];
    float sqa[4];
    for (uint32_t i = 0; i < 4u; ++i) sqa[i] = va[i] * va[i];
    const float len_a = sqrtf(sqa[2] + (sqa[1] + sqa[0]));
    if (len_a > t) {
        const float s = rf((double)t / (double)len_a);
        for (uint32_t i = 0; i < 4u; ++i) va[i] = s * va[i];
    }
    const float ratio = rf((double)t / (double)dist);
    for (uint32_t i = 0; i < 4u; ++i) m.st<float>(out + i * 4u, ratio * diff[i] + va[i]);   // (ratio*diff)+va
}

// @fnv 0x00e48cb0 args=i,r0x60:f ptrs=0x24,0x30  hkpFastMeshShape::GetShapeForKey(hkpShapeKey key, hkpShapeBuffer& buffer) -> gaddr. __thiscall. x87/SSE.
// (ptrs= types self's subpart@0x24 and welding@0x30 pointer leaves so the harness resolves them in-pool.)
// Pointer-chase: sp=*(self+0x24); pusTriangle=*(sp+0xc)+matStriding*key; pkA/B/C=*(sp)+idx*triIdxStride; m_scaling@self+0x10.
// Writes an hkpTriangleShape header into buffer (when non-null) + 3 scaled vertices @0x20/0x30/0x40. Returns buffer.
fnvg::gaddr hkpFastMeshShape_GetShapeForKey(fnvg::Mem m, fnvg::gaddr self, uint32_t key, fnvg::gaddr buffer) {
    const fnvg::gaddr sp = m.u32(self + 0x24u);
    const uint32_t matStriding = m.u32(sp + 0x14u);
    const uint32_t flipFlag = m.u32(sp + 0x18u);
    const uint32_t triIdxStride = m.u32(sp + 0x04u);
    const fnvg::gaddr base = m.u32(sp + 0x00u);
    const fnvg::gaddr pusTriangle = m.u32(sp + 0x0cu) + matStriding * key;
    const uint32_t iFlip = flipFlag & key;
    const uint32_t t0 = m.u16(pusTriangle);
    const uint32_t t1 = m.u16(pusTriangle + 2u * iFlip + 2u);
    const uint32_t t2 = m.u16(pusTriangle + 2u * (iFlip ^ 1u) + 2u);
    const fnvg::gaddr pkA = t0 * triIdxStride + base;
    const fnvg::gaddr pkB = t1 * triIdxStride + base;
    const fnvg::gaddr pkC = t2 * triIdxStride + base;
    uint32_t wi = 0u;
    if (m.u32(self + 0x34u) != 0u)
        wi = m.u16(m.u32(self + 0x30u) + 2u * (m.u32(sp + 0x34u) + key));
    if (buffer != 0u) {
        m.st<uint16_t>(buffer + 0x06u, (uint16_t)1u);
        m.st<float>(buffer + 0x10u, m.f32(self + 0x40u));          // m_radius (fld/fstp float copy)
        m.st<uint32_t>(buffer + 0x08u, 0u);
        m.st<uint32_t>(buffer + 0x0cu, 3u);
        m.st<uint32_t>(buffer + 0x00u, 0x010c749cu);               // vtable
        m.st<uint16_t>(buffer + 0x14u, (uint16_t)wi);
        m.st<uint8_t>(buffer + 0x16u, m.u8(self + 0x3cu));         // m_weldingType
        for (uint32_t i = 0; i < 16u; i += 4u) m.st<uint32_t>(buffer + 0x50u + i, 0u);  // xorps zero
        m.st<uint8_t>(buffer + 0x17u, (uint8_t)0u);
    }
    for (uint32_t l = 0; l < 16u; l += 4u) m.st<float>(buffer + 0x20u + l, m.f32(pkA + l) * m.f32(self + 0x10u + l));
    for (uint32_t l = 0; l < 16u; l += 4u) m.st<float>(buffer + 0x30u + l, m.f32(pkB + l) * m.f32(self + 0x10u + l));
    for (uint32_t l = 0; l < 16u; l += 4u) m.st<float>(buffer + 0x40u + l, m.f32(pkC + l) * m.f32(self + 0x10u + l));
    return buffer;
}

}  // namespace fnvg::hand
