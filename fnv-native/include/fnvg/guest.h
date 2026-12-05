// The engine's memory model during the port: guest layout (docs/PORT_PLAN.md §2).
//
// Every engine object keeps the exact 32-bit layout of FalloutNV.exe and lives in the 4 GB guest window that the
// static recompilation (fnv-web-recomp) maps. A pointer inside an object is a 32-bit guest address (gaddr); native code
// turns it into a host address by adding the window's base. So native code and the recompiled code it replaces share
// every object byte for byte, and a native function can take over from its recompiled original one function at a time.
//
// Mem carries the base by value so that it stays in a register (the recomp's FNV_ENTER does the same with fnv_gb):
//   - in the recomp (hook/*.cpp):   Mem{FNV_G(0)}  (constant base on PC, run-time base on the Switch, 0 on 32-bit hosts)
//   - in this repo's tests:         Mem{arena_host_address - arena_guest_address}
// All accesses go through memcpy: guest data is not always aligned for the host, and guest memory is also written by
// lifted code through other types (build with -fno-strict-aliasing, as the recomp does).
#pragma once

#include <stdint.h>
#include <string.h>

namespace fnvg {

using gaddr = uint32_t;

struct Mem
{
    uintptr_t base;

    void* host(gaddr a) const { return (void*)(base + (uintptr_t)a); }

    template <class T> T ld(gaddr a) const
    {
        T v;
        memcpy(&v, host(a), sizeof(T));
        return v;
    }
    template <class T> void st(gaddr a, T v) const { memcpy(host(a), &v, sizeof(T)); }

    uint8_t u8(gaddr a) const { return ld<uint8_t>(a); }
    uint16_t u16(gaddr a) const { return ld<uint16_t>(a); }
    uint32_t u32(gaddr a) const { return ld<uint32_t>(a); }
    gaddr ptr(gaddr a) const { return ld<uint32_t>(a); }     // a pointer field: a guest address
    float f32(gaddr a) const { return ld<float>(a); }
    double f64(gaddr a) const { return ld<double>(a); }
    // a read the exe makes whose value is unused (the w lane of a movaps, a dead load before a branch): it still
    // faults on a bad address, so it must not be optimised away. Touches the first and last byte of [a, a+n).
    void touch(gaddr a, uint32_t n) const
    {
        const volatile uint8_t* p = (const volatile uint8_t*)host(a);
        (void)p[0];
        (void)p[n - 1];
    }
};

// Exact x87 rounding as the recomp models it (fnv-web-recomp tools/x87_static.py): x87 arithmetic runs in double and
// rounds to float only where the exe stores to a float (fstp dword). Native ports compute in double and call rf()
// exactly where the exe stores. Compile with contraction off (-ffp-contract=off): an FMA would skip a rounding.
// A NaN that reaches an fstp dword is always quiet on the exe: fld quiets a signalling NaN on load, and arithmetic only
// makes quiet NaNs. g++ -O2 folds `(float)(double)f` to `f` (even with -fsignaling-nans), which would let a signalling
// NaN loaded from memory reach the store unquieted, so the quiet bit is set here explicitly, on the bits (branchless;
// a no-op on non-NaN values and on quiet NaNs). Raw bit copies (mov/movaps/movss) never go through rf().
inline float rf(double d)
{
    float f = (float)d;
    uint32_t u;
    __builtin_memcpy(&u, &f, 4);
    u |= ((u & 0x7f800000u) == 0x7f800000u && (u & 0x007fffffu)) ? 0x00400000u : 0u;
    __builtin_memcpy(&f, &u, 4);
    return f;
}

}  // namespace fnvg
