// Guest-layout hand-port batch 14 (set DA). Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch14.md.
// x87-double rf() at float stores; SSE single-precision; -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00c6cbc0  FUN_00c6cbc0::UpdateLargestAbsoluteThreshold(float threshold, float value) -> void. __thiscall. x87.
// if (|threshold| > |unk528@0x528|) { unk528 = threshold; unk52c = value; }  (fcompp+test ah,0x5+jp: NaN -> no store).
// Both args fld'd -> float. unk528 stores the ORIGINAL (non-abs) threshold.
void UpdateLargestAbsoluteThreshold(fnvg::Mem m, fnvg::gaddr self, float threshold, float value) {
    if (fabsf(threshold) > fabsf(m.f32(self + 0x528u))) {
        m.st<float>(self + 0x528u, threshold);
        m.st<float>(self + 0x52cu, value);
    }
}

// (approxEquals 0x00d5ad60 is ported in hand_b14_me.cpp — removed the duplicate that was accidentally added here.)

// @fnv 0x00d74e80 ptrs=0x8 args=r0x10:f,r0x2c:i  GridOwner::GetCellPosition_Thunk(out, c) -> void. __thiscall. SSE.
// grid = self->m_grid@0x8. cells = {(float)(int)c[0x20], c[0x24], c[0x28], const@0x1011d78}; out[l] = cells[l]*grid.scale[0x110][l] + grid.origin[0xf0][l].
void GridOwner_GetCellPosition_Thunk(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr out, fnvg::gaddr c) {
    const fnvg::gaddr grid = m.u32(self + 0x8u);          // m_grid pointer leaf
    const float cells[4] = {
        (float)(int32_t)m.u32(c + 0x20u),                // cvtsi2ss (int->float, round-nearest)
        (float)(int32_t)m.u32(c + 0x24u),
        (float)(int32_t)m.u32(c + 0x28u),
        m.f32(0x01011d78u)                               // const lane 3
    };
    for (uint32_t l = 0; l < 4u; ++l) {
        const float scale = m.f32(grid + 0x110u + l * 4u);
        const float origin = m.f32(grid + 0xf0u + l * 4u);
        m.st<float>(out + l * 4u, cells[l] * scale + origin);   // mulps then addps (single-precision)
    }
}

// @fnv 0x00d98300  S_00d98300::ResetEntries() -> void. __thiscall. Resets 4 entries (stride 0x50 from 0x10):
// per entry base B: [B]=1.0f, [B+4]=0xffffffff, [B+0x10]=0xffffffff, [B+0x30]=0. (eax=-1, edx=0, fld1.)
void S_00d98300_ResetEntries(fnvg::Mem m, fnvg::gaddr self) {
    for (uint32_t i = 0; i < 4u; ++i) {
        const fnvg::gaddr B = self + 0x10u + i * 0x50u;
        m.st<float>(B + 0x00u, 1.0f);
        m.st<uint32_t>(B + 0x04u, 0xffffffffu);
        m.st<uint32_t>(B + 0x10u, 0xffffffffu);
        m.st<uint32_t>(B + 0x30u, 0u);
    }
}

}  // namespace fnvg::hand
