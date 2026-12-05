// Guest-layout hand-port batch 9 (set Q). Ground truth = lifted f_XXXXXXXX + per-path symx87 in guest_hand_batch9.md.
// SSE = single-precision; x87 = double intermediates, rf() at float stores. -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00ddd620  hkpMeshWeldingUtility_calcAntiClockwiseTriangleNormal(A, B, C, apNormal) -> void. __cdecl. SSE.
// edge0=B-A, edge1=C-B; n=cross(edge0,edge1); invLen=(lenSq==0)?0:rsqrt_refined(lenSq); *apNormal = n*invLen.
void hkpMeshWeldingUtility_calcAntiClockwiseTriangleNormal(fnvg::Mem m, fnvg::gaddr A, fnvg::gaddr B,
                                                           fnvg::gaddr C, fnvg::gaddr apNormal) {
    float e0[4], e1[4];
    for (uint32_t l = 0; l < 4u; ++l) {
        e0[l] = m.f32(B + l * 4u) - m.f32(A + l * 4u);   // edge0 = B - A
        e1[l] = m.f32(C + l * 4u) - m.f32(B + l * 4u);   // edge1 = C - B
    }
    const float nx = e0[1] * e1[2] - e0[2] * e1[1];      // cross product (xmm1 - xmm3)
    const float ny = e0[2] * e1[0] - e0[0] * e1[2];
    const float nz = e0[0] * e1[1] - e0[1] * e1[0];
    const float nw = e0[3] * e1[3] - e0[3] * e1[3];      // lane3 (=0 for finite inputs)
    const float lenSq = nz * nz + (ny * ny + nx * nx);   // add order: nz² + (ny² + nx²)
    const float rs = 1.0f / sqrtf(lenSq);                // rsqrtss (recomp-exact 1/sqrtf)
    const float refined = (0.5f * rs) * (3.0f - (lenSq * rs) * rs);  // one Newton step
    const float invLen = (lenSq == 0.0f) ? 0.0f : refined;          // cmpeqss + andnps
    m.st<float>(apNormal + 0x0u, nx * invLen);
    m.st<float>(apNormal + 0x4u, ny * invLen);
    m.st<float>(apNormal + 0x8u, nz * invLen);
    m.st<float>(apNormal + 0xcu, nw * invLen);
}

// @fnv 0x00d883c0 args=r0x54:i,r0x1080:i,i,r0x44:i  hkpConstraintSolverSetup_calcBufferOffsetsForSolve(island, buffer, bufferSize, taskHeader) -> int.
// (decomp sized buffer at only 16B but the accumulator init writes to buffer+0x80 and buffer+(numEntities+1)*128 —
//  faulted every vector; buffer now 0x1080 (covers numEntities up to ~31). island 0x54 / taskHeader 0x44 match the decomp.)
// __cdecl. Pure integer offset arithmetic (x86 32-bit wraparound); returns the total buffer size. island@esi,
// taskHeader@ecx. Signed /0x90 via the exe's magic-multiply. If buffer!=0, zeroes the first accumulator block.
int32_t hkpConstraintSolverSetup_calcBufferOffsetsForSolve(fnvg::Mem m, fnvg::gaddr island, fnvg::gaddr buffer,
                                                           int32_t bufferSize, fnvg::gaddr taskHeader) {
    (void)bufferSize;
    m.st<uint32_t>(taskHeader + 0x14u, buffer);                          // m_buffer
    uint32_t numEntities = m.u32(island + 0x4cu);
    m.st<uint32_t>(taskHeader + 0x30u, buffer);                          // m_pAccumulatorA
    uint32_t edi = buffer + (m.u32(island + 0x4cu) << 7) + 0x90u;        // after accumulators
    // numBlocks = 2*(maxConstraintInfoSize / 0x90) + 8  (exe's signed magic-divide toward zero)
    int32_t v = (int32_t)m.u32(island + 0x1cu);
    int64_t prod = (int64_t)(int32_t)0x38e38e39 * (int64_t)v;
    int32_t hi = (int32_t)(prod >> 32);
    hi >>= 5;                                                           // sar edx, 5
    int32_t q = hi + (int32_t)((uint32_t)hi >> 31);                     // toward-zero correction
    uint32_t numBlocks = (uint32_t)(2 * q + 8);
    m.st<uint32_t>(taskHeader + 0x3cu, edi);                            // m_pByteArrayAt3C
    uint32_t eax = 3u * numBlocks + m.u32(island + 0x14u);
    uint32_t edx = (numBlocks << 4) + m.u32(island + 0xcu);
    uint32_t esi = m.u32(taskHeader + 0x14u);                          // = buffer
    eax = 4u * eax + 0x17u;
    eax &= 0xfffffff0u;
    edx = edi + edx + 0x10u;
    eax = eax - esi;
    eax = eax + edx;
    m.st<uint32_t>(taskHeader + 0x40u, edx);                           // m_pIntegerArrayAt40
    m.st<uint32_t>(taskHeader + 0x18u, eax);                           // m_iBufferSize
    if (esi != 0u) {                                                   // buffer != 0
        uint32_t acc = m.u32(taskHeader + 0x30u);                     // = buffer
        m.st<float>(acc + 0x8u, 0.0f);                                // fldz -> fstp
        m.st<uint8_t>(acc, 1u);
        const uint32_t zoff[] = {0x30u, 0x10u, 0x20u, 0x40u, 0x50u, 0x60u, 0x70u};
        for (uint32_t k = 0; k < 7u; ++k)
            for (uint32_t i = 0; i < 16u; i += 4u) m.st<uint32_t>(acc + zoff[k] + i, 0u);
        uint32_t ebx = (numEntities + 1u) << 7;
        m.st<uint8_t>(ebx + acc, 3u);
    }
    return (int32_t)eax;
}

// @fnv 0x00a6e0f0  NiQuaternion::Snap() -> void. __thiscall. x87. Snaps each near-zero component to +0.0.
// Per component c in order X@0x4, Y@0x8, Z@0xc, W@0x0: if (fabsf(c) <= eps && c != 0.0f) c = 0.0f.
// eps = *(float*)0x109afc4 (g_fSnapEpsilon ~1e-8). NaN components are excluded by the fabs<=eps test (unordered->skip).
void NiQuaternion_Snap(fnvg::Mem m, fnvg::gaddr self) {
    const float eps = m.f32(0x0109afc4u);
    const uint32_t comp[] = {0x4u, 0x8u, 0xcu, 0x0u};   // X, Y, Z, W (exe order)
    for (uint32_t k = 0; k < 4u; ++k) {
        const float c = m.f32(self + comp[k]);
        if (fabsf(c) <= eps && c != 0.0f)
            m.st<float>(self + comp[k], 0.0f);
    }
}

}  // namespace fnvg::hand
