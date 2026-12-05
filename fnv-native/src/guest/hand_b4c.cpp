// Guest-layout hand-port batch 4 (fork C) — 4 symx87-assisted branched leaves. Ground truth = lifted f_XXXXXXXX
// + per-path symx87 in guest_hand_batch4.md. x87 double intermediates, rf() at float stores; -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x004f0320 size=0x20 floats=0x1c  FUN_004f0320_class::NiQuatTransform_IsScaleValid() -> bool(al). __thiscall.
// Broken decomp (regions None) -> size=/floats= hint. Returns this[0x1c] != -DAT_01023900; unordered (NaN) -> true.
// (fucompp + test ah,0x44 + jnp: equal -> return 0; every other case incl NaN -> return 1.)
uint8_t NiQuatTransform_IsScaleValid(fnvg::Mem m, fnvg::gaddr self) {
    const double v = (double)m.f32(self + 0x1cu);
    const double negDAT = -(double)m.f32(0x01023900u);
    return (uint8_t)((v != negDAT) ? 1u : 0u);
}

// @fnv 0x00d1e1d0 args=r0x30:f  hkpSphereMotion::getInertiaLocal(hkMatrix3& out) -> void. __thiscall.
// (out pointer is [ebp+8], ret 4 — decomp signature omits it.)
// y = ((double)m_inertiaAndMassInv.x < DAT_010c9300[qword] ) ? DAT_0104da4c : x   (NaN -> x; fcom qword, jp mask 0x5).
// out = diagonal hkMatrix3 of rf(1/y): 48 bytes zeroed, diag at out+0x0/0x14/0x28.
void hkpSphereMotion_getInertiaLocal(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr out) {
    const float x = m.f32(self + 0xc0u);
    const double thr = m.f64(0x010c9300u);                        // qword (double) constant
    const float y = ((double)x < thr) ? m.f32(0x0104da4cu) : x;
    const float inv = rf(1.0 / (double)y);
    for (uint32_t i = 0; i < 48u; i += 4u) m.st<uint32_t>(out + i, 0u);
    m.st<float>(out + 0x00u, inv);
    m.st<float>(out + 0x14u, inv);
    m.st<float>(out + 0x28u, inv);
}

// @fnv 0x00d1e320  hkpSphereMotion::SetInertiaAndMassInv(const float* p) -> void. __thiscall.
// result = min3(p[0], p[0x14], p[0x28]) with exe tie/NaN semantics (fcom/jne mask 0x41):
//   minVal = (v0 < v5) ? v0 : v5;  result = (minVal < v10) ? minVal : v10.  -> self+0xc0/0xc4/0xc8.
void hkpSphereMotion_SetInertiaAndMassInv(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr p) {
    const float v0  = m.f32(p + 0x00u);
    const float v5  = m.f32(p + 0x14u);
    const float v10 = m.f32(p + 0x28u);
    const float minVal = (v0 < v5) ? v0 : v5;
    const float result = (minVal < v10) ? minVal : v10;
    m.st<float>(self + 0xc0u, result);
    m.st<float>(self + 0xc4u, result);
    m.st<float>(self + 0xc8u, result);
}

// @fnv 0x00d1edd0  hkpCharacterMotion::SetInertiaInvLocal(const hkMatrix3& inertia) -> void. __thiscall.
// Identical shape to 0x00d1e320: result = min3(inertia.c0.x@0, c1.y@0x14, c2.z@0x28) with the same tie/NaN rule.
void hkpCharacterMotion_SetInertiaInvLocal(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr inertia) {
    const float a = m.f32(inertia + 0x00u);
    const float b = m.f32(inertia + 0x14u);
    const float c = (a < b) ? a : b;
    const float fThird = m.f32(inertia + 0x28u);
    const float fMinAll = (c < fThird) ? c : fThird;
    m.st<float>(self + 0xc0u, fMinAll);
    m.st<float>(self + 0xc4u, fMinAll);
    m.st<float>(self + 0xc8u, fMinAll);
}

}  // namespace fnvg::hand
