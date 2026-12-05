// Hook: hkGeometryProcessing::checkTrianglesIntersection 0x00deab10 -> fnvg::hand (src/guest/hand_b37_me.cpp).
//
// Original: __cdecl, triangleA = [esp+4], triangleB = [esp+8] (each hkVector4[3]); ret int in eax (1 = intersect,
// 0 = separated); the caller cleans the args (ret 0). It is a PURE predicate: it reads the two triangles, writes no
// guest memory, and preserves ebx/esi/edi/ebp. A 20-axis SAT (2 face normals, 9 edge-crosses, 9 vertex-to-vertex).
//
// The native function is the guest-layout port verified bit-exact against the lifted original (guest oracle: all
// vectors, mutation gate 17/24 killed, 7 equivalent, 0 survivors). The __cdecl arg/return marshalling below is exactly
// what tools/guestoracle.py adapter() emits for this signature (pk [ptr,ptr], ret int, __cdecl).
//
// FNV_NATIVE_CHECK=1: native and the lifted original run on the same entry state; since neither writes guest memory,
// eax, esp and the callee-saved registers must end equal.
#include "fnv_hook.h"

#include <stdio.h>

namespace fnvg { namespace hand {
int32_t checkTrianglesIntersection_00deab10(fnvg::Mem m, fnvg::gaddr triangleA, fnvg::gaddr triangleB);
} }  // namespace fnvg::hand

void fo_00deab10(FnvCpu& s);   // the lifted original (tools/hook_overlay.py renames it)

FNV_HOOK(00deab10, "hkGeometryProcessing::checkTrianglesIntersection");

namespace {

fnvhook::Stat g_stat{"checkTrianglesIntersection 00deab10"};

// __cdecl adapter (reads [esp+4],[esp+8], calls native, sets eax, pops only the return address).
void sect_native(FnvCpu& s)
{
    const fnvg::Mem m{(uintptr_t)FNV_G(0)};
    uint32_t sp = s.esp + 4;
    const uint32_t a0 = M32(sp); sp += 4;
    const uint32_t a1 = M32(sp); sp += 4;
    s.eax = (uint32_t)(int32_t)fnvg::hand::checkTrianglesIntersection_00deab10(m, a0, a1);
    s.esp += 4u;
}

void sect_checked(FnvCpu& s)
{
    const FnvCpu entry = s;
    sect_native(s);
    const uint32_t eax = s.eax, esp = s.esp;
    s.eax = entry.eax; s.ecx = entry.ecx; s.edx = entry.edx; s.esp = entry.esp; s.depth = entry.depth;
    fo_00deab10(s);
    const bool ok = eax == s.eax && esp == s.esp && s.ebx == entry.ebx && s.esi == entry.esi &&
                    s.edi == entry.edi && s.ebp == entry.ebp && s.depth == entry.depth;
    char d[160] = "";
    if (!ok)
        snprintf(d, sizeof d, "A %08x B %08x: eax %08x/%08x esp %08x/%08x", M32(entry.esp + 4), M32(entry.esp + 8),
                 eax, s.eax, esp, s.esp);
    fnvhook::report(g_stat, ok, d);
}

}  // namespace

void f_00deab10(FnvCpu& s_)
{
    FNV_ENTER(0x00deab10u);
    FnvCpu& s = s_;
    if (!fnvhook::native_on(fnv_hook_00deab10)) fo_00deab10(s);
    else if (fnvhook::check_on()) sect_checked(s);
    else sect_native(s);
    FNV_PROF_LEAVE();
}
