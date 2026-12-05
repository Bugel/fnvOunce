// Guest-layout hand-port batch 13 (set CB). Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch13.md.
// x87 double intermediates, rf() at float stores. -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

struct V16 { uint32_t w[4]; };   // 16-byte movaps-footprint block

// @fnv 0x00416870 ret=int  FUN_00416870_t::SetComponents(float fX, float fY, float fZ) -> gaddr(this). __thiscall.
// x = fX; y = fY; z = fZ (fld/fstp float bit-copies @0/4/8). Returns this. Args fld'd -> float.
fnvg::gaddr FUN_00416870_SetComponents(fnvg::Mem m, fnvg::gaddr self, float fX, float fY, float fZ) {
    m.st<float>(self + 0x0u, fX);
    m.st<float>(self + 0x4u, fY);
    m.st<float>(self + 0x8u, fZ);
    return self;
}

// @fnv 0x006a5af0  ScaleClampedValue(unsigned int auiValue) -> float (ST0). __cdecl. x87.
// auiValue clamped to 0xF (unsigned: cmp/jbe), widened to i64 (fild qword, high dword 0), * float const @0x106b4b8.
float ScaleClampedValue(fnvg::Mem m, uint32_t auiValue) {
    if (auiValue > 0xFu) auiValue = 0xFu;                       // cmp [ebp+8],0xF; jbe (<=0xF keeps)
    const double v = (double)(int64_t)(uint64_t)auiValue;      // fild qword [ebp-8] (low=value, high=0)
    return rf(v * (double)m.f32(0x0106b4b8u));                 // * runtimeInitializationFloat369
}

// @fnv 0x00c90db0  hkpWorldCinfo_setBroadPhaseWorldSize(float f) -> void. __thiscall. x87 + SSE broadcast.
// unk30@0x30 = broadcast(rf(-0.5 * f)); unk40@0x40 = broadcast(rf(f * 0.5)). consts -0.5@0x1011598, 0.5@0x1011588 (f64).
// Operand order: (-0.5)*f (const first), f*(0.5) (f first). movaps 16-byte broadcast stores. f fld'd -> float.
void hkpWorldCinfo_setBroadPhaseWorldSize(fnvg::Mem m, fnvg::gaddr self, float f) {
    const float neg = rf(m.f64(0x01011598u) * (double)f);     // -0.5 * f
    const float pos = rf((double)f * m.f64(0x01011588u));     // f * 0.5
    uint32_t nb, pb;
    memcpy(&nb, &neg, 4); memcpy(&pb, &pos, 4);
    V16 vn, vp;
    for (int i = 0; i < 4; i++) { vn.w[i] = nb; vp.w[i] = pb; }
    m.st<V16>(self + 0x30u, vn);                              // movaps [ecx+0x30] = broadcast(-0.5f)
    m.st<V16>(self + 0x40u, vp);                              // movaps [ecx+0x40] = broadcast(0.5f)
}

}  // namespace fnvg::hand
