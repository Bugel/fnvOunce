// Guest-layout hand-port batch 16 (set FD). Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch16.md.
// x87-double intermediates, rf() at each fstp dword; -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00e0a020 size=0x18 ptrs=0x10  NodePoolE0A::PopNode() -> gaddr(node). __thiscall. x87 (two const fld/fstp).
// node = m_kFreeListEntries@0x10; m_kFreeListEntries = node->m_next@0x0; m_numFree@0x14 += -1. Then init the popped
// node: bytes 0x38..0x3d = 0, [0x40]=[0x5c]=-1(0xffffffff), [0x4]=0, [0x6c]=1000000.0f(@0x0108cb00),
// [0x70]=0, [0x64]=1e10f(@0x010ea628), [0x74]=0. Returns node. (float consts copied bit-exact via u32.)
// ptrs=0x10: node is a pointer leaf, needs a pool of >=0x78 bytes. Store order matches the lifted.
fnvg::gaddr NodePoolE0A_PopNode(fnvg::Mem m, fnvg::gaddr self) {
    const fnvg::gaddr node = m.u32(self + 0x10u);                 // node = m_kFreeListEntries
    m.st<uint32_t>(self + 0x10u, m.u32(node + 0x0u));            // m_kFreeListEntries = node->m_next
    m.st<uint32_t>(self + 0x14u, m.u32(self + 0x14u) + 0xffffffffu);  // m_numFree += -1
    for (uint32_t b = 0x38u; b <= 0x3du; ++b) m.st<uint8_t>(node + b, 0u);  // m_flag38..3D = 0
    m.st<uint32_t>(node + 0x40u, 0xffffffffu);                  // m_index40 = -1
    m.st<uint32_t>(node + 0x5cu, 0xffffffffu);                  // m_index5C = -1
    m.st<uint8_t>(node + 0x4u, 0u);                             // m_bSlotEnabled = 0
    m.st<uint32_t>(node + 0x6cu, m.u32(0x0108cb00u));           // m_minDistance = 1000000.0f (bit copy)
    m.st<uint32_t>(node + 0x70u, 0u);                           // m_count70 = 0
    m.st<uint32_t>(node + 0x64u, m.u32(0x010ea628u));           // m_maxDistance = 1e10f (bit copy)
    m.st<uint32_t>(node + 0x74u, 0u);                           // m_count74 = 0
    return node;
}

// @fnv 0x008c6f00 size=0x268  CachedActorValues_SetActorValue(avIndex, value) -> void. __thiscall. x87.
// if (avIndex < 0 || avIndex >= 0x4d) return;  (two SIGNED branches: jl / jge, ACTOR_VALUE_COUNT=0x4d).
// entry = self + avIndex*8 (Cache stride 8); entry[0x4] = value (fld'd stack float); entry[0x0] = 0 (m_bIsDirty).
void CachedActorValues_SetActorValue(fnvg::Mem m, fnvg::gaddr self, int32_t avIndex, float value) {
    if (avIndex < 0) return;                 // 008c6f0d cmp [ebp+8],0; jl
    if (avIndex >= 0x4d) return;             // 008c6f13 cmp [ebp+8],0x4d; jge
    const fnvg::gaddr entry = self + (uint32_t)avIndex * 8u;     // lea edx,[ecx+8*eax]
    m.st<float>(entry + 0x4u, fnvg::rf((double)value)); // fstp [edx+4] quiets sNaN passthrough
    m.st<uint8_t>(entry + 0x0u, 0u);         // [edx] = 0 (m_bIsDirty)
}

// @fnv 0x00b8b6e0 size=0x31c floats=0x280-0x2a4 args=f,f,f,f,f,r0x8:f  ImageSpaceManager::ApplyRadialBlurParamModifierWeather(
//   (floats=0x280-0x2a4: the 7 accumulate outputs are floats; NaN-payload diffs at 0x290/0x2a0 classify as NaN-caveat.)
//   afStrength, afRampup, afStart, afRampDown, afDownStart, aCenter&) -> void. __thiscall. x87.
// 7 single-rounded accumulate-adds (each fld/fadd/fstp dword): self[0x280]+=afStrength, [0x284]+=afRampup,
// [0x288]+=afStart, [0x28c]+=afRampDown, [0x290]+=afDownStart, [0x29c]+=aCenter.x@0x0, [0x2a0]+=aCenter.y@0x4.
// Operand order within each add matches the lifted (fadd is commutative in bits, kept for fidelity). 5 stack floats
// are fld'd -> declared float; aCenter is an 8-byte float-region pointer (NiPoint2&).
void ImageSpaceManager_ApplyRadialBlurParamModifierWeather(
        fnvg::Mem m, fnvg::gaddr self, float afStrength, float afRampup, float afStart,
        float afRampDown, float afDownStart, fnvg::gaddr aCenter) {
    m.st<float>(self + 0x280u, rf((double)afStrength + (double)m.f32(self + 0x280u)));
    m.st<float>(self + 0x284u, rf((double)m.f32(self + 0x284u) + (double)afRampup));
    m.st<float>(self + 0x288u, rf((double)m.f32(self + 0x288u) + (double)afStart));
    m.st<float>(self + 0x28cu, rf((double)m.f32(self + 0x28cu) + (double)afRampDown));
    m.st<float>(self + 0x290u, rf((double)afDownStart + (double)m.f32(self + 0x290u)));
    m.st<float>(self + 0x29cu, rf((double)m.f32(aCenter + 0x0u) + (double)m.f32(self + 0x29cu)));
    m.st<float>(self + 0x2a0u, rf((double)m.f32(aCenter + 0x4u) + (double)m.f32(self + 0x2a0u)));
}

}  // namespace fnvg::hand
