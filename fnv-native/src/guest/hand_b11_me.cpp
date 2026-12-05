// Guest-layout hand-port batch 11. Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch11.md.
// SSE single-precision; -ffp-contract=off.
#include "fnvg/guest.h"

namespace fnvg::hand {

struct V16 { uint32_t w[4]; };   // 16-byte movaps-footprint block

// @fnv 0x00d58d80 size=0x50 floats=0x10 ptrs=0x40 args=r0x400:f  hkpConvexVerticesShape::GetCollisionSpheres(sphereBuffer) -> gaddr. __thiscall. SSE bit-copy.
// SoA FourVectors (X@0, Y@0x10, Z@0x20; stride 0x30 per 4 verts) at m_data(self+0x40) -> AoS spheres {X,Y,Z,m_radius@0x10}.
// count = m_iStridedVertexCount@0x4c. Pure float bit-copies. Returns sphereBuffer. Count-dependent output.
// Each sphere is written with ONE 16-byte V16 store to match the exe's movaps footprint (4x 4-byte writes faulted
// differently at the region edge). Source lanes read via movss (4-byte), as the exe does.
// COUNT IS SIGNED: the exe does `eax=count-1; cmp eax,3; jl skip` (signed) and bounds the tail at 0xd58e52, writing
// exactly `count` spheres for count>=1 and NONE for count<=0. Reading count as uint32 ran a fuzzed-negative count as
// ~4e9 iterations straight past the 64-sphere (r0x400) buffer into the guard page 0x20003000 — the one-sided faults.
// m_radius@0x10 is re-read per sphere (exe: `movss xmm3,[ecx+0x10]` each iteration) rather than cached.
fnvg::gaddr hkpConvexVerticesShape_GetCollisionSpheres(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr sphereBuffer) {
    const int32_t count = (int32_t)m.u32(self + 0x4cu);  // m_iStridedVertexCount — SIGNED
    const fnvg::gaddr data = m.u32(self + 0x40u);        // m_kRotatedVertices.m_data (pointer leaf)
    for (int32_t j = 0; j < count; ++j) {                // count<=0 -> no spheres (signed jl skip + tail bound)
        const uint32_t g = (uint32_t)j >> 2, l = (uint32_t)j & 3u;  // FourVectors group / lane
        const fnvg::gaddr base = data + g * 0x30u;
        V16 sph;
        sph.w[0] = m.u32(base + 0x00u + l * 4u);         // X[l]
        sph.w[1] = m.u32(base + 0x10u + l * 4u);         // Y[l]
        sph.w[2] = m.u32(base + 0x20u + l * 4u);         // Z[l]
        sph.w[3] = m.u32(self + 0x10u);                  // m_radius — re-read per sphere (movss [ecx+0x10])
        m.st<V16>(sphereBuffer + (uint32_t)j * 0x10u, sph);  // movaps 16-byte write
    }
    return sphereBuffer;
}

}  // namespace fnvg::hand
