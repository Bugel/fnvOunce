// Hand-ported guest-layout leaves (fork fb): two codegen/batch functions. Verify with
// tools/guestoracle.py --hand. Ground truth = the lifted listings in guest_hand_batch1/2.md.
#include "fnvg/guest.h"

namespace fnvg::hand {

// @fnv 0x00e8f080  NiGeometryBufferData::IsKindEnabled(int kind) -> bool (in al). m_uiValue1 @ self+0x4.
// The exe uses a jump table (indexed kind-3) at .text 0xe8f0e0; the codegen's LOGIC was correct (0 vectors
// differed) but it failed on 104 "fault on one side" — a compiler-jump-table vs exe-jump-table read mismatch.
// Written as if/else to avoid the compiler emitting a jump table. Valid kinds 3..14; else false.
uint8_t NiGeometryBufferData_IsKindEnabled(fnvg::Mem m, fnvg::gaddr self, int32_t kind) {
    const uint32_t v = m.u32(self + 0x4u);                 // m_uiValue1
    if (kind == 3)                 return (uint8_t)(((v >> 23) & 1u) != 0u);
    if (kind == 4)                 return (uint8_t)(((v >> 22) & 1u) != 0u);
    if (kind == 13 || kind == 14)  return (uint8_t)(((v >> 21) & 1u) != 0u);
    if (kind >= 5 && kind <= 12)   return (uint8_t)((uint32_t)(kind - 5) < (v >> 24));
    return 0;
}

// @fnv 0x00a487e0  NiQuaternionInterpolator::ComputeValue __stdcall -> int32_t. Body is `mov eax, 2; ret 4`
// — returns the constant 2 (NiAnimationKey::ROTKEY) and reads nothing. (ret 4 pops one dword = the `this`
// passed on the stack; regions show a 36-byte 'this'. If the __stdcall adapter wants a different self shape
// for a this-on-stack method, flag it — the body is just `return 2`.)
int32_t NiQuaternionInterpolator_ComputeValue_00a487e0(fnvg::Mem m, fnvg::gaddr self) {
    (void)m; (void)self;
    return 2;
}

}  // namespace fnvg::hand
