// Guest-layout hand-port batch 15 (set ED). Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch15.md.
// x87-double, rf() at float stores (these are pure loads/stores — no arithmetic, so bit-exact). -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

// @fnv 0x0057b0a0 ptrs=0x64 ret=x87  TESObjectREFR_GetRelevantWaterHeight() -> float(ST0). __thiscall. x87.
// p = this->m_waterObj@0x64. return p ? *(float*)(p+8) : *(float*)0x1015f5c. Pure fld/fstp copy (bit-exact).
// cmp [this+0x64],0 / je: null -> load the DAT_01015f5c float global; non-null -> load p[0x8]. p is a deref'd ptr leaf.
float TESObjectREFR_GetRelevantWaterHeight(fnvg::Mem m, fnvg::gaddr self) {
    const fnvg::gaddr p = m.u32(self + 0x64u);           // m_waterObj pointer leaf
    return p ? m.f32(p + 0x8u) : m.f32(0x01015f5cu);     // non-null -> p[0x8]; null -> global default
}

// @fnv 0x00685d40 size=0x10 floats=0x0-0x10  FUN_00685d40_shell::ResetToZero() -> gaddr(this). __thiscall. x87.
// Zeroes four floats: this[0xc], this[0x8], this[0x4], this[0x0] = 0.0f (fldz/fstp each; lifted order high->low).
// Returns this (eax) — the exe returns the self pointer even though the decomp shows None.
fnvg::gaddr ResetToZero(fnvg::Mem m, fnvg::gaddr self) {
    m.st<float>(self + 0xcu, 0.0f);
    m.st<float>(self + 0x8u, 0.0f);
    m.st<float>(self + 0x4u, 0.0f);
    m.st<float>(self + 0x0u, 0.0f);
    return self;
}

// @fnv 0x00800700 size=0x2c0 floats=0x2b8,0x2bc  FOVATSEffectManager_TriggerScan() -> void. __thiscall. x87.
// if (this->m_scanActive@0x2b4(byte) == 0) { m_scanActive = 1; this[0x2b8] = *(float*)0x1012054 (-1.0f); this[0x2bc] = 0.0f; }
// Guarded one-shot: first call arms it. 0x1012054 is read at runtime (holds -1.0f) per the lifted fld.
void FOVATSEffectManager_TriggerScan(fnvg::Mem m, fnvg::gaddr self) {
    if (m.u8(self + 0x2b4u) == 0u) {
        m.st<uint8_t>(self + 0x2b4u, 1u);               // arm the scan flag
        m.st<float>(self + 0x2b8u, m.f32(0x01012054u)); // -1.0f global
        m.st<float>(self + 0x2bcu, 0.0f);
    }
}

}  // namespace fnvg::hand
