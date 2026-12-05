// Guest-layout hand-port batch 12 set BD. Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch12.md.
// x87 float stores are fld/fstp bit-copies; movaps are 16-byte copies. -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// 16-byte block (matches the exe's movaps read/write footprint).
struct V16 { uint32_t w[4]; };

// @fnv 0x0040e130 ret=int  SettingBase_01012120::InitializeFloatSetting(const char* a, float afValue) -> gaddr(this). __thiscall.
// Ctor: vftable@0x0 = 0x01012120; _08@0x8 = a (char* value, stored not deref'd); _04@0x4 = afValue (fld/fstp bit-copy).
fnvg::gaddr SettingBase_InitializeFloatSetting(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr a, float afValue) {
    m.st<uint32_t>(self + 0x0u, 0x01012120u);           // *(void**)this = &vftable
    m.st<uint32_t>(self + 0x8u, a);                     // _08 = a
    m.st<float>(self + 0x4u, afValue);                  // _04 = afValue
    return self;
}

// @fnv 0x006155c0 ret=x87  TESReputation::GetUnsignedIntegerPointer(ReputationType type) -> float (ST0). __thiscall.
// type==1 (REPUTATION_POSITIVE) -> fPositiveValue@0x44, else fNegativeValue@0x48. (cmp [ebp+8],1; jne)
float TESReputation_GetUnsignedIntegerPointer(fnvg::Mem m, fnvg::gaddr self, int32_t type) {
    return (type == 1) ? m.f32(self + 0x44u) : m.f32(self + 0x48u);
}

// @fnv 0x00de5370 size=0x90 floats=0x60,0x64,0x68,0x6c,0x70,0x74,0x78,0x7c,0x84,0x88 args=f,f,i,r0x10:f,r0x10:f  FUN_00de5370_cls::InitializeFields(f1, f2, i1, const __m128* p1, const __m128* p2) -> void. __thiscall.
// m_f84@0x84=f1; m_v60@0x60=*p2 (16B); m_f88@0x88=f2; m_v70@0x70=*p1 (16B); m_i80@0x80=i1. Stores in the exe's order.
void FUN_00de5370_InitializeFields(fnvg::Mem m, fnvg::gaddr self, float f1, float f2, int32_t i1, fnvg::gaddr p1, fnvg::gaddr p2) {
    m.st<float>(self + 0x84u, f1);                      // fstp [ecx+0x84]
    m.st<V16>(self + 0x60u, m.ld<V16>(p2));             // movaps m_v60 = *p2
    m.st<float>(self + 0x88u, f2);                      // fstp [ecx+0x88]
    m.st<V16>(self + 0x70u, m.ld<V16>(p1));             // movaps m_v70 = *p1
    m.st<uint32_t>(self + 0x80u, (uint32_t)i1);         // m_i80 = i1
}

}  // namespace fnvg::hand
