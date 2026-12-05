// Hook: 0x00853130 — crash guard for a hashmap lookup on a type-confused/corrupt map (base-recomp).
//
// f_00853130 is a container lookup: this (ecx) is a hashmap, [this] is its hash functor, and [functor+4] is the hash
// function it calls on the key (arg0) to pick a bucket, then it walks the bucket chain. ~4 min into gameplay (right
// after an autosave) a `this` reaches here that is not a hashmap at all — its functor's function-pointer slot holds a
// float (seen: [functor+4] = 0x3c000000, and the key on the stack is a float 0xc52d3ac8). The indirect call then
// dispatches to that float and the recomp traps: "dispatch to an address with no function". Same corrupt-object /
// type-confusion family as the CloneObject, GetShapeCollection and Havok-dispatch guards.
//
// The guard runs the original only when the hash-function pointer is a real lifted-code address; otherwise it returns
// "not found" (al = 0) without dispatching. ret 8 (stdcall, 2 args). FNV_NATIVE_OFF=00853130 restores the original.
#include "fnv_hook.h"

#include <atomic>
#include <stdio.h>

void fo_00853130(FnvCpu& s);   // the lifted original (overlay renames it)

FNV_HOOK(00853130, "hashmap lookup (crash guard)");

namespace { std::atomic<int> g_guarded{0}; }

void f_00853130(FnvCpu& s_)
{
    FNV_ENTER(0x00853130u);
    FnvCpu& s = s_;
    if (!fnvhook::native_on(fnv_hook_00853130)) { fo_00853130(s); FNV_PROF_LEAVE(); return; }

    const fnvg::Mem m{(uintptr_t)FNV_G(0)};
    const uint32_t entry_esp = s.esp;
    const uint32_t self    = s.ecx;                              // this = the hashmap
    const uint32_t functor = self    ? m.u32(self)         : 0u; // [this] = the hash functor
    const uint32_t fn      = functor ? m.u32(functor + 4u) : 0u; // [functor+4] = the hash function

    if (fn < 0x00400000u || fn >= 0x01000000u)                   // not real lifted code -> type-confused / corrupt map
    {
        if (g_guarded.fetch_add(1) < 8)
        {
            char ln[176];
            snprintf(ln, sizeof ln,
                     "[fnv-native] hashmap lookup: corrupt map %08x (functor %08x, hashfn %08x) -> not found (guarded)\n",
                     self, functor, fn);
            fnv_host_log(ln);
        }
        s.eax = 0u;                   // al = 0 (not found)
        s.esp = entry_esp + 0xcu;     // ret 8: pop return address + 2 args (stdcall)
        FNV_PROF_LEAVE();
        return;
    }

    fo_00853130(s);                   // map looks valid -> run the original lookup unchanged
    FNV_PROF_LEAVE();
}
