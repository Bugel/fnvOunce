// Guest-layout hand-port batch 5 set E (fork): NiSinCos + 3 diagonal-inverse-inertia getters.
// Ground truth = lifted f_XXXXXXXX in guest_hand_batch5.md. x87 double intermediates, rf() at float stores;
// -ffp-contract=off. Verify with tools/guestoracle.py --hand.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x004169a0  NiSinCos_004169a0(float fRadians, float& fSin, float& fCos) -> void. __cdecl.
// x87 fsincos: both computed in double, rounded to float at the store. fSin=rf(sin), fCos=rf(cos).
void NiSinCos_004169a0(fnvg::Mem m, float fRadians, fnvg::gaddr fSin, fnvg::gaddr fCos) {
    const double r = (double)fRadians;
    m.st<float>(fSin, rf(sin(r)));
    m.st<float>(fCos, rf(cos(r)));
}

// The three GetDiagonalInverseInertia variants are byte-identical: val = m_inertiaAndMassInv.x @ self+0xc0 (already an
// inverse); zero the 48-byte out hkMatrix3 (3x movaps 0); then diagonal out[0x0]=out[0x14]=out[0x28]=val. val round-trips
// float->double->float through x87 (exact), so a raw u32 copy is bit-exact (preserves any NaN payload).
static inline void diag_inv_inertia(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr out) {
    const uint32_t val = m.u32(self + 0xc0u);
    for (uint32_t i = 0; i < 48u; i += 4u) m.st<uint32_t>(out + i, 0u);
    m.st<uint32_t>(out + 0x00u, val);
    m.st<uint32_t>(out + 0x14u, val);
    m.st<uint32_t>(out + 0x28u, val);
}

// @fnv 0x00d1e390  hkpSphereMotion::GetDiagonalInverseInertia(hkMatrix3& out) -> void. __thiscall.
void hkpSphereMotion_GetDiagonalInverseInertia(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr out) {
    diag_inv_inertia(m, self, out);
}

// @fnv 0x00d1e3d0  hkpSphereMotion::GetDiagonalInverseInertia_00d1e3d0(hkMatrix3* out) const -> void. __thiscall.
void hkpSphereMotion_GetDiagonalInverseInertia_00d1e3d0(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr out) {
    diag_inv_inertia(m, self, out);
}

// @fnv 0x00d1ee40  hkpCharacterMotion::GetInertiaInvLocal(hkMatrix3& inertia) const -> void. __thiscall.
void hkpCharacterMotion_GetInertiaInvLocal(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr out) {
    diag_inv_inertia(m, self, out);
}

}  // namespace fnvg::hand
