// NiD3DTextureStageGroup restore (0x00e89410 and the two loops it calls, 0x00e89250 and 0x00e892d0) in guest layout:
// slice 2 of the render-submission subsystem (docs/PORT_PLAN.md §6). On every pass whose state changed,
// NiD3DPass::ApplyRenderStateChanges (0x00e7eb00) restores the pass's texture-stage group: up to 8 texture-stage
// states and 5 sampler states for one stage, each through a virtual setter of the render-state object
// (NiDX9RenderState at 0x0126f99c). The setters are caches: they call IDirect3DDevice9 only when a value changed.
//
// The port runs the loops natively and, when the render state's vtable slot holds the known setter (0x00e88930 for
// stage states, 0x00e910a0 for samplers: the exe's own NiDX9RenderState vtable 0x010f088c), does the cache compare
// inline; only a changed value becomes a device call. Any other target is called the original way (a guest virtual
// call), so a subclass that overrides the setter keeps working.
//
// What the exe does, from the lifted code (decomp names partly wrong: its "v30" is vtable offset 0xc0):
//   restore(group, stage):                                                   0x00e89410, thiscall, ret 4, eax = 0
//     if stage < *(u32*)0x011bf558: for i in 0..7  (stage states)            0x00e89250
//         value = override_on[i] ? override[i] : on[i] ? value[i] : skip
//         rs->vfunc[0xc0](stage, stage_state_type[i], value, 0)
//     for i in 0..4 (samplers)                                               0x00e892d0
//         value = override_on[i] ? override[i] : on[i] ? value[i] : skip
//         rs->vfunc[0xcc](stage, sampler_type[i], value, 0)
//   0x00e88930 (stage state):  slot = map[type]; if slot < 8: c = &rs->tss[stage][slot];
//                              if *c != value: dev->SetTextureStageState(stage, type, value); then *c = value (always)
//   0x00e910a0 (sampler):      slot = map[type]; if slot < 5: c = &rs->ss[stage][slot];
//                              if *c != value: *c = value; dev->SetSamplerState(stage, type, value)
// "on" bytes are tested for non-zero, not for 1.
#pragma once

#include <stdint.h>

#include "fnvg/guest.h"

namespace fnvg::texstage {

// exe globals
constexpr gaddr kRenderState = 0x0126f99cu;       // NiDX9RenderState*
constexpr gaddr kDeviceStageCount = 0x011bf558u;  // stage states are restored only for stages below this
constexpr gaddr kStageStateType = 0x0126f948u;    // u16[8]: D3DTEXTURESTAGESTATETYPE of each group slot
constexpr gaddr kSamplerType = 0x0126f918u;       // u32[5]: D3DSAMPLERSTATETYPE of each group slot
constexpr gaddr kStageSlotOf = 0x0126f958u;       // u16[type]: the render state's cache slot of a stage state (<8)
constexpr gaddr kSamplerSlotOf = 0x0126f92cu;     // u16[type]: the cache slot of a sampler state (<5)
constexpr gaddr kSetStageStateFn = 0x00e88930u;   // the setters the port does inline
constexpr gaddr kSetSamplerFn = 0x00e910a0u;

namespace off {
// texture-stage group
constexpr uint32_t kStageValue = 0x0c, kStageOn = 0x2c, kStageOverride = 0x3c, kStageOverrideOn = 0x5c;
constexpr uint32_t kSamplerValue = 0x6c, kSamplerOn = 0x80, kSamplerOverride = 0x90, kSamplerOverrideOn = 0xa4;
// render state
constexpr uint32_t kVSetStageState = 0xc0, kVSetSampler = 0xcc;   // vtable offsets
constexpr uint32_t kStageCache = 0xa20;          // u32 at +8 * (slot + 8 * stage)
constexpr uint32_t kSamplerCache = 0xe20;        // u32 at +8 * (5 * stage + slot)
constexpr uint32_t kDevice = 0x10f8;             // IDirect3DDevice9*
// IDirect3DDevice9 vtable
constexpr uint32_t kDevSetTextureStageState = 0x10c, kDevSetSamplerState = 0x114;
}  // namespace off

// Calls is what the hook provides (it owns the x86 machine state):
//   void setter(gaddr target, gaddr rs, uint32_t stage, uint32_t type, uint32_t value, uint32_t ret)
//        the render state's virtual setter the original way (ret: the exe's return address for that call)
//   void device(uint32_t vt_off, gaddr dev, uint32_t stage, uint32_t type, uint32_t value, uint32_t ret)
//        an IDirect3DDevice9 method (stdcall)
template <class Calls>
inline void set_stage_state(Mem m, gaddr rs, uint32_t stage, uint32_t type, uint32_t value, Calls& c)
{
    const uint32_t slot = m.u16(kStageSlotOf + 2 * type);
    if (slot >= 8) return;
    const gaddr cell = rs + off::kStageCache + 8 * (slot + 8 * stage);
    if (m.u32(cell) != value)
        c.device(off::kDevSetTextureStageState, m.ptr(rs + off::kDevice), stage, type, value, 0x00e88977u);
    m.st<uint32_t>(cell, value);
}

template <class Calls>
inline void set_sampler_state(Mem m, gaddr rs, uint32_t stage, uint32_t type, uint32_t value, Calls& c)
{
    const uint32_t slot = m.u16(kSamplerSlotOf + 2 * type);
    if (slot >= 5) return;
    const gaddr cell = rs + off::kSamplerCache + 8 * (5 * stage + slot);
    if (m.u32(cell) == value) return;
    m.st<uint32_t>(cell, value);
    c.device(off::kDevSetSamplerState, m.ptr(rs + off::kDevice), stage, type, value, 0x00e910e5u);
}

// 0x00e89250: the group's texture-stage states for `stage`
template <class Calls> inline void restore_stage_states(Mem m, gaddr g, uint32_t stage, Calls& c)
{
    for (uint32_t i = 0; i < 8; ++i)
    {
        uint32_t value;
        if (m.u8(g + off::kStageOverrideOn + i)) value = m.u32(g + off::kStageOverride + 4 * i);
        else if (m.u8(g + off::kStageOn + i)) value = m.u32(g + off::kStageValue + 4 * i);
        else continue;
        const uint32_t type = m.u16(kStageStateType + 2 * i);
        const gaddr rs = m.ptr(kRenderState);                  // read per call, as the exe does
        const gaddr target = m.ptr(m.ptr(rs) + off::kVSetStageState);
        if (target == kSetStageStateFn) set_stage_state(m, rs, stage, type, value, c);
        else c.setter(target, rs, stage, type, value, m.u8(g + off::kStageOverrideOn + i) ? 0x00e89287u : 0x00e892afu);
    }
}

// 0x00e892d0: the group's sampler states for `stage`
template <class Calls> inline void restore_sampler_states(Mem m, gaddr g, uint32_t stage, Calls& c)
{
    for (uint32_t i = 0; i < 5; ++i)
    {
        uint32_t value;
        if (m.u8(g + off::kSamplerOverrideOn + i)) value = m.u32(g + off::kSamplerOverride + 4 * i);
        else if (m.u8(g + off::kSamplerOn + i)) value = m.u32(g + off::kSamplerValue + 4 * i);
        else continue;
        const uint32_t type = m.u32(kSamplerType + 4 * i);
        const gaddr rs = m.ptr(kRenderState);
        const gaddr target = m.ptr(m.ptr(rs) + off::kVSetSampler);
        if (target == kSetSamplerFn) set_sampler_state(m, rs, stage, type, value, c);
        else c.setter(target, rs, stage, type, value, m.u8(g + off::kSamplerOverrideOn + i) ? 0x00e89309u : 0x00e89333u);
    }
}

// 0x00e89410: the whole restore; returns what the exe returns in eax (always 0: both loops return 0)
template <class Calls> inline uint32_t restore_group(Mem m, gaddr g, uint32_t stage, Calls& c)
{
    if (stage < m.u32(kDeviceStageCount)) restore_stage_states(m, g, stage, c);
    restore_sampler_states(m, g, stage, c);
    return 0;
}

}  // namespace fnvg::texstage
