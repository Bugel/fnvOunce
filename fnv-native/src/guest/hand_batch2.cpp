// Hand-ported guest-layout leaves, batch 2 — the codegen's failures, hand-fixed. Verify with
// tools/guestoracle.py --hand. Ground truth = the lifted listing in guest_hand_batch2.md.
#include "fnvg/guest.h"

namespace fnvg::hand {

// @fnv 0x00d571a0 ret=x87  hkpCylinderShape::getCylinderRadius() const -> float m_cylRadius @0x14 (in ST0).
// The codegen truncated the float to int32 (wrong result kind); the exe is just `fld [ecx+0x14]; ret`.
// Return the float as double (unrounded ST0 per the convention).
double hkpCylinderShape_getCylinderRadius(fnvg::Mem m, fnvg::gaddr self) {
    return (double)m.f32(self + 0x14u);
}

// @fnv 0x00d1a2a0  hkp3AxisSweep::GetValues(__m128* out0, __m128* out1). Two 16-byte movaps copies:
// *out0 = m_offsetLow32bit@0x70, *out1 = m_offsetHigh32bit@0x80. The codegen wrongly copied 4 bytes (one int),
// not the full 16. Raw dword copies (bit-exact).
void hkp3AxisSweep_GetValues(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr out0, fnvg::gaddr out1) {
    for (uint32_t i = 0; i < 16u; i += 4u) m.st<uint32_t>(out0 + i, m.u32(self + 0x70u + i));
    for (uint32_t i = 0; i < 16u; i += 4u) m.st<uint32_t>(out1 + i, m.u32(self + 0x80u + i));
}

}  // namespace fnvg::hand
