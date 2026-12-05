// Guest-layout hand-port batch 5 — the 4 hkMatrix3 arithmetic ops. Ground truth = lifted f_XXXXXXXX +
// symx87 in guest_hand_batch5.md. add/sub/Multiply are SSE (plain single-precision, NO double intermediate);
// transpose is pure element swaps. Verify with tools/guestoracle.py --hand. Build -ffp-contract=off.
#include "fnvg/guest.h"

namespace fnvg::hand {

// @fnv 0x00cd5140  hkMatrix3::add(const hkMatrix3& other) -> void. __thiscall. SSE: self[col] = other[col] + self[col].
// addps xmm0(other), xmm1(self) per column 0/0x10/0x20 — operand order other+self (matters for NaN).
void hkMatrix3_add(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr other) {
    for (uint32_t col = 0; col < 0x30u; col += 0x10u)
        for (uint32_t i = 0; i < 16u; i += 4u)
            m.st<float>(self + col + i, m.f32(other + col + i) + m.f32(self + col + i));
}

// @fnv 0x00cd5180  hkMatrix3::sub(const hkMatrix3& other) -> void. __thiscall. SSE: self[col] = self[col] - other[col].
// subps xmm1(self), xmm0(other) per column — operand order self-other.
void hkMatrix3_sub(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr other) {
    for (uint32_t col = 0; col < 0x30u; col += 0x10u)
        for (uint32_t i = 0; i < 16u; i += 4u)
            m.st<float>(self + col + i, m.f32(self + col + i) - m.f32(other + col + i));
}

// @fnv 0x00cd4b60  hkMatrix3::transpose() -> void. __thiscall. Swaps the 3 off-diagonal pairs via a temp.
// (0x10<->0x4), (0x20<->0x8), (0x24<->0x18). Pure float round-trips = bit-exact u32 copies; read all before writing.
void hkMatrix3_transpose(fnvg::Mem m, fnvg::gaddr self) {
    const uint32_t m10 = m.u32(self + 0x04u), m01 = m.u32(self + 0x10u);
    const uint32_t m20 = m.u32(self + 0x08u), m02 = m.u32(self + 0x20u);
    const uint32_t m21 = m.u32(self + 0x18u), m12 = m.u32(self + 0x24u);
    m.st<uint32_t>(self + 0x04u, m01); m.st<uint32_t>(self + 0x10u, m10);
    m.st<uint32_t>(self + 0x08u, m02); m.st<uint32_t>(self + 0x20u, m20);
    m.st<uint32_t>(self + 0x18u, m12); m.st<uint32_t>(self + 0x24u, m21);
}

// @fnv 0x00cd4c70  hkMatrix3::Multiply(const hkSimdReal& factor) -> void. __thiscall. SSE single-precision.
// Each column *= factor.lane0 (shufps broadcast). mulps xmm1(f0), xmm0(col) — operand order f0 * col_lane.
void hkMatrix3_Multiply(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr factor) {
    const float f0 = m.f32(factor + 0x0u);
    for (uint32_t col = 0; col < 0x30u; col += 0x10u)
        for (uint32_t i = 0; i < 16u; i += 4u)
            m.st<float>(self + col + i, f0 * m.f32(self + col + i));
}

}  // namespace fnvg::hand
