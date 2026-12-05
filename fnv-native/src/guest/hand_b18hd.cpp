// Guest-layout hand-port batch 18 (set HD) — two sret-returning vec helpers + a color getter.
// Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch18.md. x87 in host double, rf() at each fstp dword.
// -ffp-contract=off. sret functions: the harness passes the output-struct pointer as the first stack arg and compares
// both the returned pointer and the written sret region.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00eb6090 args=r0xc:f,f  NiSegment_GetPoint(sret NiPoint3*, float fS) -> sret. __thiscall. x87. ret 0x8.
// p = m_kStartPoint@0x0 + fS * m_kLightVector@0xc. Intermediates s.{x,y,z} = fS*lightVec rounded to float (fstp dword),
// then p = start + s rounded again. Exe mul order: s.x=lightVec.x*fS, s.y=lightVec.y*fS, s.z=fS*lightVec.z.
fnvg::gaddr NiSegment_GetPoint_00eb6090(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr sret, float fS) {
    const float sx = rf((double)m.f32(self + 0x0cu) * (double)fS);          // lightVec.x * fS
    const float sy = rf((double)m.f32(self + 0x10u) * (double)fS);          // lightVec.y * fS
    const float sz = rf((double)fS * (double)m.f32(self + 0x14u));          // fS * lightVec.z (exe operand order)
    m.st<float>(sret + 0x0u, rf((double)m.f32(self + 0x0u) + (double)sx));  // start.x + s.x
    m.st<float>(sret + 0x4u, rf((double)m.f32(self + 0x4u) + (double)sy));
    m.st<float>(sret + 0x8u, rf((double)m.f32(self + 0x8u) + (double)sz));
    return sret;
}

// @fnv 0x007f2890 args=r0x8:f,f  Vec2Tmp::DivideBy(sret Vec2Tmp*, float scale) -> sret. __thiscall. x87. ret 0x8.
// result = { x@0x0 / scale, y@0x4 / scale } (fld/fdiv dword, fstp dword -> each rounded to float). returns sret.
fnvg::gaddr Vec2Tmp_DivideBy_007f2890(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr sret, float scale) {
    m.st<float>(sret + 0x0u, rf((double)m.f32(self + 0x0u) / (double)scale));  // x / scale
    m.st<float>(sret + 0x4u, rf((double)m.f32(self + 0x4u) / (double)scale));  // y / scale
    return sret;
}

// @fnv 0x00e759c0 args=r0x10:f  NiDX9Renderer_GetBackgroundColor(float* out) -> void. __thiscall. x87. ret 0x4.
// k = 1/255 (qword 0.003921568859368563 @0x10231e8). out[0xc]=k*unk5e3, out[0]=k*unk5e2, out[4]=k*unk5e1,
// out[8]=k*unk5e0 (bytes movzx 0..255 -> fild signed int). STORE ORDER: 0xc, 0x0, 0x4, 0x8 (per the lifted).
void NiDX9Renderer_GetBackgroundColor_00e759c0(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr out) {
    const double k = m.f64(0x010231e8u);                                           // 1/255
    m.st<float>(out + 0xcu, rf((double)(int32_t)m.u8(self + 0x5e3u) * k));          // alpha (stored first)
    m.st<float>(out + 0x0u, rf((double)(int32_t)m.u8(self + 0x5e2u) * k));
    m.st<float>(out + 0x4u, rf((double)(int32_t)m.u8(self + 0x5e1u) * k));
    m.st<float>(out + 0x8u, rf(k * (double)(int32_t)m.u8(self + 0x5e0u)));          // fimul: k * unk5e0
}

}  // namespace fnvg::hand
