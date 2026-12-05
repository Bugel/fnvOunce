// Guest-layout hand-port batch 21 (Claude's set) — set-axis-angle (trig), a matrix-scalar multiply, and a point scale.
// Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch21.md. x87 in host double, rf() at each fstp dword;
// CRT sin/cos computed in double; consts read at runtime. -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00cb2450 floats=0x0-0x10 args=r0x40:f,f  hkQuaternion_setAxisAngle(__m128* axis, float angle) -> void. __thiscall. x87+SSE. ret 0x8.
// (floats=0x0-0x10: the output quaternion is 4 floats; the lifted's sin/cos returns the x86 default NaN for a NaN input while host sin propagates it -> NaN-payload diff classifies as caveat.)
// half = f32{angle * 0.5@0x1011588(qword)}; s = f32{sin((double)half)}; c = f32{cos((double)half)} (CRT sin@0xeca0a0 /
// cos@0xec9f70, double). this[0..0xf] = s * axis[l] (movss s; broadcast; mulps, single-precision, all 4 lanes); then
// this[0xc] = c (overwrites lane 3 = w).
void hkQuaternion_setAxisAngle_00cb2450(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr axis, float angle) {
    const float half = rf((double)angle * m.f64(0x01011588u));   // fmul qword 0.5; fstp dword
    const float s = rf(sin((double)half));                        // call sin; fstp dword
    for (uint32_t l = 0; l < 4u; ++l)                             // mulps: s (broadcast) * axis, all 4 lanes
        m.st<float>(self + l * 4u, s * m.f32(axis + l * 4u));
    const float c = rf(cos((double)half));                        // call cos; fstp dword
    m.st<float>(self + 0xcu, c);                                  // this[0xc] = cos (overwrites lane 3)
}

// @fnv 0x00a85520 args=r0x24:f,f  NiMatrix3::operator*(float s) const -> gaddr(sret). __thiscall. x87. ret 0x8.
// sret (result 3x3, 9 floats @ 0..0x20) = this * s: sret[off] = rf(this[off] * s) for off in 0,4,...,0x20. The multiply
// commutes (the exe has s*this on the last entry, bit-identical for IEEE). Returns sret (first positional pointer).
fnvg::gaddr NiMatrix3_operatorMul_00a85520(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr sret, float s) {
    for (uint32_t off = 0; off <= 0x20u; off += 4u)
        m.st<float>(sret + off, rf((double)m.f32(self + off) * (double)s));
    return sret;
}

// @fnv 0x00ac1120 args=r0x30:f,f  NiPoint3::ScaleTo(NiPoint3* pDest, float scale) -> gaddr(pDest). __thiscall. x87. ret 0x8.
// this={x@0,y@4,z@8}. fX=rf(scale*x), fY=rf(scale*y), fZ=rf(scale*z) computed FIRST (all 3), THEN pDest.x/y/z = fX/fY/fZ.
// (compute-all-before-store: the exe reads this.x/y/z before writing any pDest lane, so pDest==this aliasing is correct.)
fnvg::gaddr NiPoint3_ScaleTo_00ac1120(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr pDest, float scale) {
    const float fX = rf((double)scale * (double)m.f32(self + 0x0u));   // fld scale; fmul this.x; fstp dword
    const float fY = rf((double)scale * (double)m.f32(self + 0x4u));
    const float fZ = rf((double)scale * (double)m.f32(self + 0x8u));
    m.st<float>(pDest + 0x0u, fX);
    m.st<float>(pDest + 0x4u, fY);
    m.st<float>(pDest + 0x8u, fZ);
    return pDest;
}

}  // namespace fnvg::hand
