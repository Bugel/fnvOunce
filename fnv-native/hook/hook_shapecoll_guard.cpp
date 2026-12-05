// Hook: bhkBvTreeShape::GetShapeCollection 0x005771f0 — crash guard (base-recomp incomplete collision object).
//
// Loading a reference's 3D (TESObjectREFR_Load3D -> UpdateLightDescriptors -> PreCalcTriStripsShapeAabb) calls
// GetShapeCollection, which does: result = helper 0x4ae750(this); if (!result) return 0; else return
// (result->vtable[0x10](result)) ? that-0x10 : 0. For some object types the recomp hands back an incompletely
// constructed shape (its vtable pointer is null), so the virtual call dispatches through address 0 and traps
// (`trap at 00000000`, ~3-4 min into gameplay when e.g. a disarmed NPC's dropped weapon loads its collision).
//
// This replicates the function (calling the helper once, so no double side effects), but when the shape's vtable — or
// the +0x10 slot — is null, it SKIPS the virtual call and treats it as returning 0, i.e. the function's own
// "no shape collection" path. Callers already handle a 0 result. FNV_NATIVE_OFF=005771f0 restores the original (crash).
#include "fnv_hook.h"

#include <atomic>
#include <stdio.h>

void f_004ae750(FnvCpu& s);    // the helper (lifted, not hooked)
void fo_005771f0(FnvCpu& s);   // the lifted original (overlay renames it)

FNV_HOOK(005771f0, "bhkBvTreeShape::GetShapeCollection (crash guard)");

namespace { std::atomic<int> g_guarded{0}; }

void f_005771f0(FnvCpu& s_)
{
    FNV_ENTER(0x005771f0u);
    FnvCpu& s = s_;
    if (!fnvhook::native_on(fnv_hook_005771f0)) { fo_005771f0(s); FNV_PROF_LEAVE(); return; }

    const fnvg::Mem m{(uintptr_t)FNV_G(0)};
    const uint32_t thisp = s.ecx;
    const uint32_t entry_esp = s.esp;            // points to our return address (thiscall, ret 0)

    // result = thiscall 0x4ae750(this)
    s.ecx = thisp;
    PUSH(0x005771fcu);                           // return address for the sub-call (it pops it via ret 0)
    FNV_DISPATCH(s, 0x004ae750u);
    const uint32_t result = s.eax;

    uint32_t out = 0u;
    if (result != 0u)
    {
        const uint32_t vtbl = m.u32(result);
        const uint32_t slot = vtbl ? m.u32(vtbl + 0x10u) : 0u;
        uint32_t sub = 0u;
        if (slot != 0u)
        {
            // sub = thiscall result->vtable[0x10](result)  (no stack args)
            s.ecx = result;
            PUSH(0x00577217u);
            FNV_DISPATCH(s, slot);
            sub = s.eax;
        }
        else if (g_guarded.fetch_add(1) < 8)
        {
            char ln[176];
            snprintf(ln, sizeof ln,
                     "[fnv-native] GetShapeCollection: incomplete shape %08x (null vtable/slot) -> 0 (guarded)\n", result);
            fnv_host_log(ln);
        }
        out = (sub != 0u) ? (sub - 0x10u) : 0u;
    }

    s.eax = out;
    s.esp = entry_esp + 4u;                       // ret 0: pop our return address
    FNV_PROF_LEAVE();
}
