// Hand-ported guest-layout leaves, batch 3 (fork subset b). Verify with tools/guestoracle.py --hand.
// Ground truth = the lifted listings in guest_hand_batch3.md.
#include "fnvg/guest.h"

namespace fnvg::hand {

// @fnv 0x00c9c020  hkpEntity::getConstraintMastersImpl() const -> gaddr. lea eax,[ecx+0xac]: address of m_constraintsMaster.
fnvg::gaddr hkpEntity_getConstraintMastersImpl(fnvg::Mem m, fnvg::gaddr self) {
    (void)m; return self + 0xacu;
}

// @fnv 0x00d53c90  hkpBallSocketChainData_GetTarget...Address() __cdecl -> gaddr. mov eax,0x65 (returns the constant 0x65).
fnvg::gaddr hkpBallSocketChainData_GetTarget00d53c90Address(fnvg::Mem m) {
    (void)m; return 0x65u;
}

// @fnv 0x00dabeb0  hkpGskBaseAgent::RemovePoint(const CollisionAgentContext&) -> void. SSE.
// m_timeOfSeparatingNormal@0x18 = float const @0x1012054; m_separatingNormal@0x20 (16 bytes) = 0 (xorps+movaps).
void hkpGskBaseAgent_RemovePoint(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr context) {
    (void)context;
    m.st<float>(self + 0x18u, m.f32(0x1012054u));
    for (uint32_t i = 0; i < 16u; i += 4u) m.st<uint32_t>(self + 0x20u + i, 0u);
}

// @fnv 0x00e3c240  hkpSimpleMeshShape::setTriangleWeldingInfo(int index, unsigned short value) -> void.
// m_triangles@0x24 (ptr); write value (u16) at triangles + index*16 + 0xc (m_weldingInfo).
void hkpSimpleMeshShape_setTriangleWeldingInfo(fnvg::Mem m, fnvg::gaddr self, int32_t index, uint16_t value) {
    const fnvg::gaddr tris = m.u32(self + 0x24u);
    m.st<uint16_t>(tris + (uint32_t)index * 16u + 0xcu, value);
}

// @fnv 0x00d36bb0  hkpListAgent_initAgentFuncInverse(void** p) __cdecl -> void. Writes 4 fn-ptr constants + 2 bytes.
void hkpListAgent_initAgentFuncInverse(fnvg::Mem m, fnvg::gaddr p) {
    m.st<uint32_t>(p + 0x0u, 0xd36b70u);
    m.st<uint32_t>(p + 0x4u, 0xd34790u);
    m.st<uint32_t>(p + 0x8u, 0xd347d0u);
    m.st<uint32_t>(p + 0xcu, 0xd34810u);
    m.st<uint8_t>(p + 0x10u, 0u);
    m.st<uint8_t>(p + 0x11u, 1u);
}

// @fnv 0x00dacc70  hkpGskfAgent::InitAgentFunc(CollisionAgentFunctionTable& f) -> void. (regions show a 'this' -> thiscall,
// self unused; decomp mislabels it __cdecl.) Writes 4 fn-ptr constants + 2 zero bytes to f.
void hkpGskfAgent_InitAgentFunc(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr f) {
    (void)self;
    m.st<uint32_t>(f + 0x0u, 0xdacc00u);
    m.st<uint32_t>(f + 0x4u, 0xdac2b0u);
    m.st<uint32_t>(f + 0x8u, 0xdac450u);
    m.st<uint32_t>(f + 0xcu, 0xdaf8e0u);
    m.st<uint8_t>(f + 0x10u, 0u);
    m.st<uint8_t>(f + 0x11u, 0u);
}

// @fnv 0x00624210  hkpIslandActivationListener::InitPtr() -> void. *this = &DAT_0104de10 (store 0x104de10 at self+0).
void hkpIslandActivationListener_InitPtr(fnvg::Mem m, fnvg::gaddr self) {
    m.st<uint32_t>(self + 0x0u, 0x104de10u);
}

}  // namespace fnvg::hand
