// Hook: 0x00b99390 — crash guard for the Havok entity/event dispatcher (base-recomp corrupt-agent dead-dispatch).
//
// f_00b99390 is "dispatch event edi to agent esi": it loads the agent from its 2nd stack arg (esi), reads the agent's
// vtable (edx = [esi]) and makes an unconditional virtual call eax = [edx+0xf0](edi), then a jump-table of further
// virtual calls. ~3-4 min into gameplay an agent reaches here whose vtable pointer is a .text address (e.g. 0x00c2c810,
// a function) instead of a real vtable (this game's vtables are >= 0x01000000, e.g. 0x010b7dc0). Then [vtable+0xf0] is
// garbage (seen: 0x89011f42) and the recomp traps: "dispatch to an address with no function". The agent is dead /
// type-confused (use-after-free or a wrong list slot upstream in the base recomp).
//
// The guard runs the original only when the first (unconditional) dispatch target is a real lifted-code address;
// otherwise it skips the whole dispatch for that dead agent and returns 0. A real vtable has valid code in every slot,
// so validating the first slot is sufficient. Dropping one event to a dead agent is the safe outcome (the alternative
// is the trap). FNV_NATIVE_OFF=00b99390 restores the original (crash).
#include "fnv_hook.h"

#include <atomic>
#include <stdio.h>

void fo_00b99390(FnvCpu& s);   // the lifted original (overlay renames it)

FNV_HOOK(00b99390, "Havok event dispatch (crash guard)");

namespace { std::atomic<int> g_guarded{0}; }

void f_00b99390(FnvCpu& s_)
{
    FNV_ENTER(0x00b99390u);
    FnvCpu& s = s_;
    if (!fnvhook::native_on(fnv_hook_00b99390)) { fo_00b99390(s); FNV_PROF_LEAVE(); return; }

    const fnvg::Mem m{(uintptr_t)FNV_G(0)};
    const uint32_t entry_esp = s.esp;                       // -> return address; args at +4 (edi/event), +8 (esi/agent)
    const uint32_t obj = m.u32(entry_esp + 8u);             // esi = the agent
    const uint32_t vt  = obj ? m.u32(obj) : 0u;             // edx = [esi]  (the agent's vtable pointer)
    const uint32_t tgt = vt  ? m.u32(vt + 0xf0u) : 0u;      // eax = [edx+0xf0]  (first, unconditional dispatch target)

    // Every lifted function is below 0x01000000; a real vtable slot holds one. A value outside that (null, a wild
    // high address like 0x89011f42, or anything else) means the agent's vtable is not a real vtable -> dead/corrupt.
    if (tgt < 0x00400000u || tgt >= 0x01000000u)
    {
        if (g_guarded.fetch_add(1) < 8)
        {
            char ln[192];
            snprintf(ln, sizeof ln,
                     "[fnv-native] havok dispatch: dead agent %08x (vtable %08x, [+0xf0]=%08x) -> event dropped (guarded)\n",
                     obj, vt, tgt);
            fnv_host_log(ln);
        }
        s.eax = 0u;
        s.esp = entry_esp + 4u;   // ret 0 (cdecl: the caller cleans the 2 args)
        FNV_PROF_LEAVE();
        return;
    }

    fo_00b99390(s);               // agent looks live -> run the original dispatcher unchanged
    FNV_PROF_LEAVE();
}
