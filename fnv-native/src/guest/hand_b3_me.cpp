// Guest-layout hand-port batch 3 (shape vertex/extent getters). Verify with tools/guestoracle.py --hand.
// All are single 16-byte movaps copies (or an xorps zero). Raw u32 copies = bit-exact.
#include "fnvg/guest.h"

namespace fnvg::hand {

// @fnv 0x00c9dbf0  hkpBoxShape::GetHalfExtents(hkVector4& result) const — movaps [ecx+0x20] -> result (m_halfExtents).
void hkpBoxShape_GetHalfExtents(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr result) {
    for (uint32_t i = 0; i < 16u; i += 4u) m.st<uint32_t>(result + i, m.u32(self + 0x20u + i));
}

// @fnv 0x00cd8060  hkpSphereShape_getSupportingVertexImpl(int direction, float* vertexOut) __stdcall.
// xorps -> movaps: vertexOut = {0,0,0,0}; direction unused.
void hkpSphereShape_getSupportingVertexImpl(fnvg::Mem m, int32_t direction, fnvg::gaddr vertexOut) {
    (void)direction;
    for (uint32_t i = 0; i < 16u; i += 4u) m.st<uint32_t>(vertexOut + i, 0u);
}

// @fnv 0x00cd80e0  hkpSphereShape_getFirstVertex(float* output) __stdcall. output = {0,0,0,0}.
void hkpSphereShape_getFirstVertex(fnvg::Mem m, fnvg::gaddr output) {
    for (uint32_t i = 0; i < 16u; i += 4u) m.st<uint32_t>(output + i, 0u);
}

// @fnv 0x00d1ff20  hkpTriangleShape::GetFirstVertex(hkVector4& dst) const — movaps [ecx+0x20] -> dst (m_kVertexA).
void hkpTriangleShape_GetFirstVertex(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr dst) {
    for (uint32_t i = 0; i < 16u; i += 4u) m.st<uint32_t>(dst + i, m.u32(self + 0x20u + i));
}

// @fnv 0x00d22480  hkpCapsuleShape::GetFirstVertex(hkVector4& out) const — movaps [ecx+0x30] -> out (m_vertexB).
void hkpCapsuleShape_GetFirstVertex(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr out) {
    for (uint32_t i = 0; i < 16u; i += 4u) m.st<uint32_t>(out + i, m.u32(self + 0x30u + i));
}

}  // namespace fnvg::hand
