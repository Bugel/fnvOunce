// Guest-layout hand-port batch 6 — hkMatrix3 column ops. Ground truth = lifted f_XXXXXXXX in guest_hand_batch6.md.
// SSE single-precision (plain float per op, NO double intermediate). Verify with tools/guestoracle.py --hand. -ffp-contract=off.
#include "fnvg/guest.h"

namespace fnvg::hand {

// @fnv 0x00cd5530  hkMatrix3_MultiplyMatrixColumns(float* out, const float* apMatrix, const float* in) -> void. __cdecl. SSE.
// out[i] = in[i].x*M.col0 + in[i].y*M.col1 + in[i].z*M.col2, per lane, i=0,1,2. Columns of M loaded once up front
// (exe captures r0/r1/r2 before the loop). Operand order ((ix*r0)+(iy*r1))+(iz*r2) per lane.
void hkMatrix3_MultiplyMatrixColumns(fnvg::Mem m, fnvg::gaddr out, fnvg::gaddr apMatrix, fnvg::gaddr in) {
    float r0[4], r1[4], r2[4];
    for (uint32_t l = 0; l < 4u; ++l) {
        r0[l] = m.f32(apMatrix + 0x00u + l * 4u);
        r1[l] = m.f32(apMatrix + 0x10u + l * 4u);
        r2[l] = m.f32(apMatrix + 0x20u + l * 4u);
    }
    for (int i = 2; i >= 0; --i) {                       // exe walks columns 2->0; each column independent
        const fnvg::gaddr col = in + (uint32_t)i * 0x10u;
        const float ix = m.f32(col + 0x0u), iy = m.f32(col + 0x4u), iz = m.f32(col + 0x8u);
        for (uint32_t l = 0; l < 4u; ++l)
            m.st<float>(out + (uint32_t)i * 0x10u + l * 4u, ((ix * r0[l]) + (iy * r1[l])) + (iz * r2[l]));
    }
}

// @fnv 0x00cd4bf0 args=r0x30:f,r0x30:f  hkMatrix3::SetTransposeProduct(a, b) -> void. __thiscall. SSE. result(self)=A^T*B.
// FLAG: a and b are each read as a full 48-byte hkMatrix3 (3 columns), but their listed param regions are 16 bytes —
// they must be sized to 0x30 or the transpose reads fault. A^T columns (built via unpck/shuf) with the exe's leftover
// lane3 values: AT0=[a.c0.0,a.c1.0,a.c2.0,a.c2.1], AT1=[a.c0.1,a.c1.1,a.c2.1,a.c2.3], AT2=[a.c0.2,a.c1.2,a.c2.2,a.c2.3].
// result col i (bx,by,bz = b col i lanes 0,1,2): per lane ((by*AT1)+(bx*AT0))+(bz*AT2).
void hkMatrix3_SetTransposeProduct(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr a, fnvg::gaddr b) {
    const float AT0[4] = { m.f32(a + 0x00u), m.f32(a + 0x10u), m.f32(a + 0x20u), m.f32(a + 0x24u) };
    const float AT1[4] = { m.f32(a + 0x04u), m.f32(a + 0x14u), m.f32(a + 0x24u), m.f32(a + 0x2cu) };
    const float AT2[4] = { m.f32(a + 0x08u), m.f32(a + 0x18u), m.f32(a + 0x28u), m.f32(a + 0x2cu) };
    for (uint32_t i = 0; i < 3u; ++i) {
        const fnvg::gaddr bc = b + i * 0x10u;
        const float bx = m.f32(bc + 0x0u), by = m.f32(bc + 0x4u), bz = m.f32(bc + 0x8u);
        for (uint32_t l = 0; l < 4u; ++l)
            m.st<float>(self + i * 0x10u + l * 4u, ((by * AT1[l]) + (bx * AT0[l])) + (bz * AT2[l]));
    }
}

}  // namespace fnvg::hand
