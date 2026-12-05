// Hand-ported guest-layout leaf (fork A). Verify with tools/guestoracle.py --hand.
// Ground truth = the lifted listing in guest_hand_batch1.md.
#include "fnvg/guest.h"

namespace fnvg::hand {

// @fnv 0x00e455f0  hkpGroupCollisionFilter::isCollisionEnabled(int mask, int value) const -> hkBool (uint8_t).
// If mask==0 or value==0: return m_noGroupCollisionEnabled (byte @0x30). Else accumulate the OR of
// m_collisionGroups[i] (int array @0x34, stride 4) for every set bit i of mask (exe does it byte-by-byte with
// per-byte skips — same result as per-bit), then return (value & accumulated) != 0. hkBool via hidden pointer.
uint8_t hkpGroupCollisionFilter_isCollisionEnabled(fnvg::Mem m, fnvg::gaddr self, int32_t mask, int32_t value) {
    if (mask == 0 || value == 0) return m.u8(self + 0x30u);
    uint32_t acc = 0u;
    for (uint32_t i = 0u; i < 32u; ++i) {
        if ((uint32_t)mask & (1u << i)) acc |= m.u32(self + 0x34u + i * 4u);
    }
    return ((uint32_t)value & acc) != 0u ? 1 : 0;
}

}  // namespace fnvg::hand
