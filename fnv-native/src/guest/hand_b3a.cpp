// Hand-ported guest-layout leaves, batch 3-a (fork) — seven short Havok leaves the codegen refused
// (_mm_setzero_ps() calls, a static field, and no-layout hkpMotion). Verify with tools/guestoracle.py --hand.
// Ground truth = the lifted listings in guest_hand_batch3.md. All raw/bit-exact (movaps = four u32 copies; no FP math).
#include "fnvg/guest.h"

namespace fnvg::hand {

// @fnv 0x00e42940 args=r0x80  hkpVehicleCastBatchingManager::getStandardFilterSize(world) -> int. __cdecl (no self).
// Lifted: v = *(world+0x7c); al = (*(v+0x20) != 2); return (al - 1) & 0x100  ==>  *(v+0x20)==2 ? 256 : 0.
int32_t hkpVehicleCastBatchingManager_getStandardFilterSize(fnvg::Mem m, fnvg::gaddr world) {
    fnvg::gaddr v = m.u32(world + 0x7cu);
    uint32_t al = (m.u32(v + 0x20u) != 2u) ? 1u : 0u;
    return (int32_t)((al - 1u) & 0x100u);
}

// @fnv 0x00c864b0 size=0xe0 floats=0xd0,0xd4,0xd8,0xdc  hkpMotion::SetTranslationalVelocity(const hkVector4&) -> void.
// hkpMotion has no i686 layout -> size= declares the self shell. movaps [velocity] -> [self+0xd0] (m_linearVelocity).
void hkpMotion_SetTranslationalVelocity(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr velocity) {
    for (uint32_t i = 0; i < 16u; i += 4u) m.st<uint32_t>(self + 0xd0u + i, m.u32(velocity + i));
}

// @fnv 0x00c864d0 size=0xf0 floats=0xe0,0xe4,0xe8,0xec  hkpMotion::SetRotationalVelocity(const hkVector4&) -> void.
// movaps [velocity] -> [self+0xe0] (m_angularVelocity).
void hkpMotion_SetRotationalVelocity(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr velocity) {
    for (uint32_t i = 0; i < 16u; i += 4u) m.st<uint32_t>(self + 0xe0u + i, m.u32(velocity + i));
}

// @fnv 0x00c9e3b0  hkpPhantomCallbackShape::getAabbImpl(aUnused, bUnused, __m128* p) -> gaddr (returns p). __stdcall.
// Lifted reads the 3rd stack arg (ebp+0x10) = p; xorps + two movaps zero 32 bytes at p; ret 0xc (3 dword args).
fnvg::gaddr hkpPhantomCallbackShape_getAabbImpl(fnvg::Mem m, fnvg::gaddr aUnused, fnvg::gaddr bUnused, fnvg::gaddr p) {
    (void)aUnused; (void)bUnused;
    for (uint32_t i = 0; i < 32u; i += 4u) m.st<uint32_t>(p + i, 0u);
    return p;
}

// @fnv 0x00d1e010  hkpKeyframedRigidMotion::getInertiaLocal(hkVector4* inertia) -> void. __stdcall.
// xorps + three movaps zero 48 bytes at inertia; ret 0x4.
void hkpKeyframedRigidMotion_getInertiaLocal(fnvg::Mem m, fnvg::gaddr inertia) {
    for (uint32_t i = 0; i < 48u; i += 4u) m.st<uint32_t>(inertia + i, 0u);
}

// @fnv 0x00d1e030  hkpKeyframedRigidMotion::getInertiaWorld(p) -> void. __stdcall. Same shape: zero 48 bytes at p.
void hkpKeyframedRigidMotion_getInertiaWorld(fnvg::Mem m, fnvg::gaddr p) {
    for (uint32_t i = 0; i < 48u; i += 4u) m.st<uint32_t>(p + i, 0u);
}

// @fnv 0x00d224a0  hkpCapsuleShape::GetCollisionSpheres(sphereBuffer) const -> gaddr (returns sphereBuffer). __thiscall.
// movaps [self+0x20](m_vertexA) -> [buf]; movaps [self+0x30](m_vertexB) -> [buf+0x10]; ret 0x4.
fnvg::gaddr hkpCapsuleShape_GetCollisionSpheres(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr sphereBuffer) {
    for (uint32_t i = 0; i < 16u; i += 4u) m.st<uint32_t>(sphereBuffer + i, m.u32(self + 0x20u + i));
    for (uint32_t i = 0; i < 16u; i += 4u) m.st<uint32_t>(sphereBuffer + 0x10u + i, m.u32(self + 0x30u + i));
    return sphereBuffer;
}

}  // namespace fnvg::hand
