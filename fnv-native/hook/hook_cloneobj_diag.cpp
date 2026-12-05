// Hook: NiObject::CloneObject 0x00a5d2c0 — crash guard + diagnostic (base-recomp Clone3D null-dispatch crash).
//
// The Switch crash (`[recomp] trap at 00000000`, ~3-4 min in) is TESBoundObject_Clone3D (0x0050ee50) calling
// CloneObject a second time with a NULL `this` (the cloned 3D root, [ebp-0x10], which is 0). That null came from an
// EARLIER CloneObject(valid src) returning null — i.e. some class's CreateClone (its vtable[+0x48]) produced null in
// the recomp. The recomp reads guest page 0 as zeros, so the first null limps along; the second CloneObject(null)
// does `eax=[0]=0 (vtable); edx=[eax+0x48]=0; call 0` -> trap. (On real hardware the first null use would fault at
// 0x00440490; the zero page hides it.) CloneObject itself: push ebx/esi/edi; esi=ecx(this); CreateClone=[[esi]+0x48];
// then [[esi]+0x68]; return the clone; ret 4 (thiscall, one CloningProcess& arg).
//
// This hook does two things when native (default):
//   (a) GUARD: if `this` (ecx) is null, return null WITHOUT dispatching through the null vtable, so the game survives
//       the crash point instead of trapping (the dropped-weapon 3D is simply absent).
//   (b) DIAGNOSE: when CloneObject returns null for a VALID object, log the source's class vtable and its CreateClone
//       slot — that names the class whose CreateClone needs porting/implementing in the base recomp.
// FNV_NATIVE_OFF=00a5d2c0 restores the original (crashing) behaviour.
#include "fnv_hook.h"

#include <atomic>
#include <stdio.h>

void fo_00a5d2c0(FnvCpu& s);   // the lifted original (tools/hook_overlay.py renames it)

FNV_HOOK(00a5d2c0, "NiObject::CloneObject (crash guard+diag)");

namespace {
std::atomic<int> g_nullthis{0}, g_nullret{0};
}  // namespace

void f_00a5d2c0(FnvCpu& s_)
{
    FNV_ENTER(0x00a5d2c0u);
    FnvCpu& s = s_;
    if (!fnvhook::native_on(fnv_hook_00a5d2c0)) { fo_00a5d2c0(s); FNV_PROF_LEAVE(); return; }

    const uint32_t self = s.ecx;
    const uint32_t caller = M32(s.esp);
    if (self == 0u)
    {
        // The crashing null-dispatch (Clone3D's second clone): return null safely instead of `call [0+0x48]`.
        if (g_nullthis.fetch_add(1) < 8)
        {
            char line[160];
            snprintf(line, sizeof line,
                     "[fnv-native] CloneObject: NULL this, caller=%08x -> guarded (no crash, returns null)\n", caller);
            fnv_host_log(line);
        }
        s.eax = 0u;
        s.esp += 8u;                       // thiscall ret 4: pop return address (4) + the CloningProcess& arg (4)
        FNV_PROF_LEAVE();
        return;
    }

    fo_00a5d2c0(s);                        // normal case: run the original CloneObject

    if (s.eax == 0u && g_nullret.fetch_add(1) < 16)
    {
        // CloneObject returned null for a valid object — the ROOT of the later null-this crash. Name the class.
        const fnvg::Mem m{(uintptr_t)FNV_G(0)};
        const uint32_t vtbl = m.u32(self);
        const uint32_t createClone = vtbl ? m.u32(vtbl + 0x48u) : 0u;
        char line[200];
        snprintf(line, sizeof line,
                 "[fnv-native] CloneObject returned NULL: caller=%08x src=%08x vtbl=%08x CreateClone[+0x48]=%08x\n",
                 caller, self, vtbl, createClone);
        fnv_host_log(line);
    }
    FNV_PROF_LEAVE();
}
