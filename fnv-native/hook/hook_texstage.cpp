// Hook: NiD3DTextureStageGroup restore 0x00e89410 -> fnvg::texstage (include/fnvg/texstage.h).
//
// Original: thiscall (ecx = the texture-stage group), [esp+4] = stage; ret 4; eax = 0 (both loops return 0). It calls
// 0x00e89250 and 0x00e892d0, whose only caller it is (one direct call site each in the whole exe, no indirect use), so
// hooking it replaces all three.
//
// Registers: eax = 0, esp += 8, ebx/esi/edi/ebp kept. ecx and edx are left as the native code leaves them, not as the
// original would: they are dead. 0x00e89410's only caller, 0x00e7eb00 (NiD3DPass::ApplyRenderStateChanges), tests
// eax, which is always 0 here, so it takes the branch that loads ecx and calls 0x00e7ea00, whose first use of edx is
// a write (lea edx, [esp + 0xc]). Checked in the lifted code; recheck if a second caller appears
// (tools/hook_overlay.py prints the call sites it rewrites; the lifted oracle documents the contract).
//
// FNV_NATIVE_CHECK=1: the render state's two caches are saved, the native restore runs (device calls included), the
// caches are put back and the lifted original runs; the caches must end equal. Device calls then happen twice with
// the same values (the platform layer drops a repeated state). Which device calls are made, in which order, is checked
// offline by tests/lifted/check_texstage.cpp, which records them.
#include "fnv_hook.h"

#include <stdio.h>
#include <string.h>

#include "fnvg/texstage.h"

void fo_00e89410(FnvCpu& s);   // the lifted original (tools/hook_overlay.py)

FNV_HOOK(00e89410, "NiD3DTextureStageGroup::RestoreTextureStage");

namespace {

using GA = fnvg::gaddr;        // (the recomp's headers have a function named gaddr)
namespace ts = fnvg::texstage;

fnvhook::Stat g_stat{"NiD3DTextureStageGroup restore 00e89410"};

// guest calls, made from the hook with the x86 state the original would have at the call
struct Calls
{
    FnvCpu& s;
    void setter(GA target, GA rs, uint32_t stage, uint32_t type, uint32_t value, uint32_t ret)
    {
        PUSH(0u);
        PUSH(value);
        PUSH(type);
        PUSH(stage);
        s.ecx = rs;
        PUSH(ret);
        FNV_DISPATCH(s, target);
    }
    void device(uint32_t vt_off, GA dev, uint32_t stage, uint32_t type, uint32_t value, uint32_t ret)
    {
        PUSH(value);
        PUSH(type);
        PUSH(stage);
        PUSH(dev);
        s.ecx = M32(dev);
        PUSH(ret);
        FNV_DISPATCH(s, M32(M32(dev) + vt_off));
    }
};

void restore_native(FnvCpu& s)
{
    const GA g = s.ecx;
    const uint32_t stage = M32(s.esp + 4);
    Calls c{s};
    s.eax = ts::restore_group(fnvhook::mem(), g, stage, c);
    s.esp += 8;
}

constexpr uint32_t kStageCacheBytes = 8 * 8 * 8, kSamplerCacheBytes = 8 * 5 * 8;   // 8 stages

void restore_checked(FnvCpu& s)
{
    const FnvCpu entry = s;
    const GA rs = M32(ts::kRenderState);
    uint8_t before[2][kStageCacheBytes], native[2][kStageCacheBytes];
    const GA cache[2] = {rs + ts::off::kStageCache, rs + ts::off::kSamplerCache};
    const uint32_t bytes[2] = {kStageCacheBytes, kSamplerCacheBytes};
    for (int k = 0; k < 2; ++k) memcpy(before[k], (const void*)FNV_G(cache[k]), bytes[k]);
    restore_native(s);
    const uint32_t eax = s.eax, esp = s.esp;
    for (int k = 0; k < 2; ++k)
    {
        memcpy(native[k], (const void*)FNV_G(cache[k]), bytes[k]);
        memcpy((void*)FNV_G(cache[k]), before[k], bytes[k]);
    }
    s.eax = entry.eax; s.ecx = entry.ecx; s.edx = entry.edx; s.esp = entry.esp;
    fo_00e89410(s);
    bool ok = eax == s.eax && esp == s.esp && s.ebx == entry.ebx && s.esi == entry.esi && s.edi == entry.edi &&
              s.ebp == entry.ebp && s.depth == entry.depth;
    int bad = -1;
    for (int k = 0; k < 2 && bad < 0; ++k)
        for (uint32_t i = 0; i < bytes[k]; i += 4)
            if (memcmp(native[k] + i, (const void*)FNV_G(cache[k] + i), 4)) { bad = k * 0x10000 + (int)i; break; }
    char d[256] = "";
    if (!ok || bad >= 0)
        snprintf(d, sizeof d, "group %08x stage %u: %s cache differs at +%#x; eax %08x/%08x esp %08x/%08x",
                 entry.ecx, M32(entry.esp + 4), bad < 0 ? "no" : (bad >> 16) ? "sampler" : "stage-state",
                 bad < 0 ? 0 : bad & 0xffff, eax, s.eax, esp, s.esp);
    fnvhook::report(g_stat, ok && bad < 0, d);
}

}  // namespace

void f_00e89410(FnvCpu& s_)
{
    FNV_ENTER(0x00e89410u);
    FnvCpu& s = s_;
    if (!fnvhook::native_on(fnv_hook_00e89410)) fo_00e89410(s);
    else if (fnvhook::check_on()) restore_checked(s);
    else restore_native(s);
    FNV_PROF_LEAVE();
}
