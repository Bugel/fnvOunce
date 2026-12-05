// Guest-layout hand-port batch 6 set H. Ground truth = lifted f_XXXXXXXX in guest_hand_batch6.md.
// All SSE (plain single-precision, NO double intermediate). Verify with tools/guestoracle.py --hand; -ffp-contract=off.
#include "fnvg/guest.h"
#include <string.h>

namespace fnvg::hand {

// @fnv 0x00c7f640 floats=0x0,0x4,0x8,0xc  FUN_00c7f640_cls::setTransformedPos(const SpawnedMatrix* apMatrix, const __m128* apVector) -> void.
// (self is a 16-byte shell with no typed leaves — floats= so the oracle sees m_vResult words as floats; NaN-only caveat class.)
// __thiscall. SSE. m_vResult@0x0 = (vy*row1 + vx*row0) + (vz*row2 + row3), per lane; rowN @ apMatrix + N*0x10,
// vx/vy/vz = broadcast apVector lanes 0/1/2. Operand order from the lifted mulps/addps chain.
void FUN_00c7f640_cls_setTransformedPos(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr apMatrix, fnvg::gaddr apVector) {
    const float vx = m.f32(apVector + 0x0u);
    const float vy = m.f32(apVector + 0x4u);
    const float vz = m.f32(apVector + 0x8u);
    for (uint32_t i = 0; i < 16u; i += 4u) {
        const float r0 = m.f32(apMatrix + 0x00u + i);
        const float r1 = m.f32(apMatrix + 0x10u + i);
        const float r2 = m.f32(apMatrix + 0x20u + i);
        const float r3 = m.f32(apMatrix + 0x30u + i);
        m.st<float>(self + i, (vy * r1 + vx * r0) + (vz * r2 + r3));
    }
}

// @fnv 0x00dd2fd0 regs=ecx,stack,stack,eax  hkSimdReal_ComputeValues(self, a1, out, a2) -> void.
//  RCPPS: the recomp lifts rcpps as an EXACT per-lane float divide (1.0f/x), so r0 = 1.0f/d (float) is bit-exact
//  to ground truth (fnv-web-recomp .../fnv_lift_ops.h). The Newton step r = (r0+r0) - ((r0*d)*r0) is kept exactly
//  as the listing (it changes low bits). NB: this matches the recomp, not real x86's 12-bit rcpps approximation.
//  CONVENTION: lifted uses ecx=self, [ebp+8]=a1, [ebp+0xc]=out, eax=a2 (mixed reg/stack) — regs= per that order;
//  the oracle confirms the binding.
// d = a1 - self.m_vValue; r = 2*rcp(d) - rcp(d)*d*rcp(d); out = a1*r; a2 = -(m_vValue * r).
void hkSimdReal_ComputeValues(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr a1, fnvg::gaddr out, fnvg::gaddr a2) {
    for (uint32_t i = 0; i < 16u; i += 4u) {
        const float mv = m.f32(self + i);
        const float a1v = m.f32(a1 + i);
        const float d = a1v - mv;            // subps (a1 - m_vValue)
        const float r0 = 1.0f / d;           // rcpps = exact per-lane 1.0f/x in the recomp (bit-exact)
        const float t = (r0 * d) * r0;       // mulps, mulps
        const float r = (r0 + r0) - t;       // addps, subps
        m.st<float>(out + i, a1v * r);       // store [ebp+0xc] = a1 * r
        m.st<float>(a2 + i, -(mv * r));      // store [eax] = -(m_vValue * r)  (xorps sign mask)
    }
}

// @fnv 0x00d223f0  hkpCapsuleShape::GetVerticesFromIds(const hkpVertexId* indices, int count, Vector4WithInt24W* out) const.
// __thiscall. SSE. For i in 0..count-1: id=indices[i](u16); out[i]=self[0x20+id] (16B); out[i].w@+0xc = id | 0x3f000000.
// FLAG: out region is count-dependent (count*0x10 bytes); listed param region is 64B (count<=4). Bound count or size out.
void hkpCapsuleShape_GetVerticesFromIds(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr indices, int32_t count, fnvg::gaddr out) {
    for (int32_t i = 0; i < count; ++i) {
        const uint32_t id = m.u16(indices + (uint32_t)i * 2u);
        const fnvg::gaddr vsrc = self + 0x20u + id;
        const fnvg::gaddr odst = out + (uint32_t)i * 0x10u;
        for (uint32_t k = 0; k < 16u; k += 4u) m.st<uint32_t>(odst + k, m.u32(vsrc + k));
        m.st<uint32_t>(odst + 0xcu, id | 0x3f000000u);   // w overwritten with id tag
    }
}

// @fnv 0x00c9dc40  hkpBoxShape::getSupportingVertexImpl(const float* src, float* dst) const. __thiscall. SSE.
// e = m_halfExtents@0x20; v[i] = (src[i] & 0x80000000) ^ e[i]  (halfExtent with src's sign); dst[0..2]=v[0..2];
// dst.w@+0xc = (movemask(v<0) & 7) | 0x3f000000. DAT_010c44d0 = sign mask 0x80000000 x4.
void hkpBoxShape_getSupportingVertexImpl(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr src, fnvg::gaddr dst) {
    uint32_t mask = 0u;
    uint32_t v[4];
    for (uint32_t lane = 0; lane < 4u; ++lane) {
        const uint32_t sgn = m.u32(src + lane * 4u) & 0x80000000u;
        const uint32_t ebits = m.u32(self + 0x20u + lane * 4u);
        v[lane] = sgn ^ ebits;
        float vf; memcpy(&vf, &v[lane], 4);
        if (vf < 0.0f) mask |= (1u << lane);        // cmpltps v<0 then movmskps (ordered: -0 and NaN -> 0)
    }
    m.st<uint32_t>(dst + 0x0u, v[0]);
    m.st<uint32_t>(dst + 0x4u, v[1]);
    m.st<uint32_t>(dst + 0x8u, v[2]);
    m.st<uint32_t>(dst + 0xcu, (mask & 7u) | 0x3f000000u);
}

}  // namespace fnvg::hand
