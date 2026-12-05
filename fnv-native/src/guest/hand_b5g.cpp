// Guest-layout hand-port batch 5 (set G). Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch5.md.
// x87 double intermediates with rf() at float stores; SSE is plain float per op; -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00e37160  hkpVehicleInstance_handleFixedGroundAccum(int, FnvVehicleState* state) -> void. __stdcall, ret 8.
// state.scalar08@0x8 = 0; state.active@0x0 = 1 (byte); zero 16B at state+{0x30,0x10,0x20,0x40,0x50,0x60,0x70}.
void hkpVehicleInstance_handleFixedGroundAccum(fnvg::Mem m, int32_t a0, fnvg::gaddr state) {
    (void)a0;
    m.st<float>(state + 0x8u, 0.0f);          // fstp [eax+0x8] = fldz
    m.st<uint8_t>(state + 0x0u, 1u);          // mov byte [eax], 1
    const uint32_t offs[7] = {0x30u, 0x10u, 0x20u, 0x40u, 0x50u, 0x60u, 0x70u};
    for (uint32_t j = 0; j < 7u; ++j)
        for (uint32_t i = 0; i < 16u; i += 4u) m.st<uint32_t>(state + offs[j] + i, 0u);  // movaps = xorps 0
}

// @fnv 0x00cd8080 args=i,i,r0x100:p  hkpSphereShape_convertVertexIdsToVerticesImpl(int aUnused, __int64 packed) -> void.
// __stdcall, ret 0xc. packed = {count@lo [ebp+0xc], float* dst@hi [ebp+0x10]}. Sphere's vertex is implicit (zero),
// so it zeros `count` LocalM128s at dst: zero dst[0..15] then overlapping rep-movsd (dst -> dst+16) propagates zeros.
// FLAG: regions were [] and the dst region is count-dependent; I assumed r0x100:p (256B) — the harness must bound
// count so count*16 <= the dst region, or size dst to the max probed count.
void hkpSphereShape_convertVertexIdsToVerticesImpl(fnvg::Mem m, int32_t aUnused, int32_t count, fnvg::gaddr dst) {
    (void)aUnused;
    const int32_t c = count - 1;                                   // add ecx,-1
    if (c < 0) return;                                            // js: count < 1 -> no-op
    const uint32_t n = ((uint32_t)c & 0x0fffffffu) * 4u;          // and 0xfffffff; add ecx,ecx; add ecx,ecx -> (count-1)*4
    for (uint32_t i = 0; i < 16u; i += 4u) m.st<uint32_t>(dst + i, 0u);        // movaps [esi], 0
    for (uint32_t k = 0; k < n; ++k)                                           // rep movsd [edi=dst+16] <- [esi=dst]
        m.st<uint32_t>(dst + 0x10u + k * 4u, m.u32(dst + k * 4u));             // overlap propagates zeros forward
}

// @fnv 0x00c7f700 floats=0x0,0x4,0x8,0xc  FUN_00c7f700_cls::hkVector4_setRotatedDir(MatrixRows3x4* quat, __m128* direction) -> void.
// (self is a 16-byte shell with no typed leaves — floats= so the oracle sees m_result words as floats; NaN-only caveat class.)
// __thiscall (self = result, m_result@0x0). SSE single-precision. Per lane:
//   m_result = (vy*row1 + vx*row0) + vz*row2, where vx/vy/vz are broadcast direction.{x,y,z}; rowN = quat+{0,0x10,0x20}.
// Operand/accumulation order matches the exe (mulps dest=broadcast, addps dest=accumulator) for NaN selection.
void FUN_00c7f700_cls_hkVector4_setRotatedDir(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr quat, fnvg::gaddr direction) {
    const float vx = m.f32(direction + 0x0u);   // shufps 0x00 (broadcast lane0)
    const float vy = m.f32(direction + 0x4u);   // shufps 0x55 (broadcast lane1)
    const float vz = m.f32(direction + 0x8u);   // shufps 0xaa (broadcast lane2)
    for (uint32_t lane = 0; lane < 4u; ++lane) {
        const uint32_t o = lane * 4u;
        const float row0 = m.f32(quat + 0x00u + o);
        const float row1 = m.f32(quat + 0x10u + o);
        const float row2 = m.f32(quat + 0x20u + o);
        float r = vy * row1;      // mulps xmm1, row1
        r = r + vx * row0;        // addps (xmm2 = vx*row0)
        r = r + vz * row2;        // addps (xmm2 = vz*row2)
        m.st<float>(self + o, r);
    }
}

}  // namespace fnvg::hand
