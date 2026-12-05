// Guest-layout hand-port batch 16 set FB — field setters. Ground truth = lifted f_XXXXXXXX + symx87 in
// guest_hand_batch16.md. x87 compares in host double; fld/fstp dword moves are bit-exact via raw u32 copy;
// SSE movaps copies via a 16-byte block. -ffp-contract=off.
#include "fnvg/guest.h"
#include <string.h>

namespace fnvg::hand {

struct V16fb { uint32_t w[4]; };   // 16-byte movaps-footprint block

// @fnv 0x00c2f3f0 ptrs=0x3c  NiPSysAirFieldSpreadCtlr::SetTargetFloatValue(float fValue) -> void. __thiscall. x87.
// target = self->unk3c@0x3c (pointer leaf). clamp fValue to [0,1] against runtime globals (0.0@0x1012060 qword,
// 1.0@0x1012070 qword): if(fValue < 0.0) ->0; if(clamped > 1.0) ->1. fcomp/fcom NaN rules: NaN -> neither clamp
// fires (C '<'/'>' false), value passes through. Store target->unk64@0x64 = clamped (float). fValue is fld'd -> float.
void SetTargetFloatValue_00c2f3f0(fnvg::Mem m, fnvg::gaddr self, float fValue) {
    const fnvg::gaddr target = m.u32(self + 0x3cu);                 // mov ecx,[ecx+0x3c] — pointer leaf
    float clamped = fValue;
    if ((double)clamped < m.f64(0x01012060u)) clamped = 0.0f;       // fcomp vs 0.0; jp skips store when NaN/>=0
    if ((double)clamped > m.f64(0x01012070u)) clamped = 1.0f;       // fcom vs 1.0; clamp only when strictly > 1
    m.st<float>(target + 0x64u, fnvg::rf((double)clamped));        // fstp [ecx+0x64] quiets sNaN passthrough
}

// @fnv 0x00c30650 ptrs=0x3c  NiPSysAirFieldInheritVelocityCtlr::SetModValue(float fValue) -> void. __thiscall. x87.
// Identical clamp to SetTargetFloatValue, but stores to target->@0x5c (target = self->@0x3c pointer leaf).
void SetModValue_00c30650(fnvg::Mem m, fnvg::gaddr self, float fValue) {
    const fnvg::gaddr target = m.u32(self + 0x3cu);                 // mov ecx,[ecx+0x3c] — pointer leaf
    float clamped = fValue;
    if ((double)clamped < m.f64(0x01012060u)) clamped = 0.0f;       // fcomp vs 0.0
    if ((double)clamped > m.f64(0x01012070u)) clamped = 1.0f;       // fcom vs 1.0
    m.st<float>(target + 0x5cu, fnvg::rf((double)clamped));        // fstp [ecx+0x5c] quiets sNaN passthrough
}

// @fnv 0x00da7180 size=0x34 args=r0x34:f  AssignFields(const cls* src) -> gaddr(this). __thiscall. x87/SSE copies.
// Two movaps (m_v00@0x0, m_v10@0x10, 16B each) + fld/fstp float m_f20@0x20 + mov m_i24@0x24 + fld/fstp m_f28@0x28 +
// mov m_i2C@0x2c + mov m_i30@0x30, all from src. movaps/mov = raw bit copy, but fld/fstp dword QUIETS an sNaN, so the two
// float fields (m_f20, m_f28) route through rf((double)v); the rest stay raw. Returns self. src is a pointer arg.
fnvg::gaddr AssignFields_00da7180(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr src) {
    m.st<V16fb>(self + 0x00u, m.ld<V16fb>(src + 0x00u));            // movaps m_v00 (raw)
    m.st<V16fb>(self + 0x10u, m.ld<V16fb>(src + 0x10u));            // movaps m_v10 (raw)
    m.st<float>(self + 0x20u, fnvg::rf((double)m.f32(src + 0x20u)));// m_f20 fld/fstp dword -> quiets sNaN
    m.st<uint32_t>(self + 0x24u, m.u32(src + 0x24u));              // m_i24
    m.st<float>(self + 0x28u, fnvg::rf((double)m.f32(src + 0x28u)));// m_f28 fld/fstp dword -> quiets sNaN
    m.st<uint32_t>(self + 0x2cu, m.u32(src + 0x2cu));              // m_i2C
    m.st<uint32_t>(self + 0x30u, m.u32(src + 0x30u));              // m_i30
    return self;
}

}  // namespace fnvg::hand
