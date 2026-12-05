// Guest-layout hand-port batch 19 (set IC). Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch19.md.
// x87 in host double, rf() at each fstp dword; consts read at runtime. -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>
#include <string.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00dbbca0 ret=x87  hkDataArrayNative::asReal(int index) -> float (ST0). __thiscall. x87.
// m_nativeType@0x1c: ==11 -> return *(float*)(m_address@0x10 + m_elementStride@0x18 * index);
// ==32 -> return reinterpret_float( ((int32_t)(int16_t)*(short*)(addr + stride*index)) << 16 ); else -> 0.0f.
// index * stride is a signed 32-bit imul. Value is round-tripped through the [esp+4] float slot -> float-widened-to-ST0.
float asReal_00dbbca0(fnvg::Mem m, fnvg::gaddr self, int32_t index) {
    const int32_t nativeType = (int32_t)m.u32(self + 0x1cu);
    if (nativeType == 11) {
        const int32_t stride = (int32_t)m.u32(self + 0x18u);         // m_elementStride
        const fnvg::gaddr addr = m.u32(self + 0x10u);                // m_address
        return m.f32(addr + (uint32_t)(stride * index));             // fld dword [addr + stride*index]
    }
    if (nativeType == 32) {
        const int32_t stride = (int32_t)m.u32(self + 0x18u);
        const fnvg::gaddr addr = m.u32(self + 0x10u);
        const int32_t sv = (int32_t)(int16_t)m.u16(addr + (uint32_t)(stride * index));  // movsx word
        const uint32_t bits = (uint32_t)(sv << 16);                  // shl 0x10
        float f; memcpy(&f, &bits, 4); return f;                     // reinterpret bits as float
    }
    return 0.0f;                                                     // fldz
}

// @fnv 0x00ddce80 args=r0x1:i,r0xc:f,r0xc:f  AreZDiffering(bool* out, const Point& a, const Point& b) -> gaddr(out). __cdecl. x87.
// SRET: the exe writes the bool through an out pointer at [esp+4] (a@[esp+8], b@[esp+0xc]) and returns it in eax.
// d = rf(a.z@0x8 - b.z@0x8); *out = (|d| < 0.001@0x1017d00(dword)) ? 0 : 1  == !IsNearlyEqual(a.z-b.z).
// fcomp(|d|,0.001)+test ah,0x5+jp: <0.001 -> nearly-equal -> 0; >=0.001 OR NaN -> 1 (C '<' with NaN is false -> 1).
fnvg::gaddr AreZDiffering_00ddce80(fnvg::Mem m, fnvg::gaddr out, fnvg::gaddr a, fnvg::gaddr b) {
    const float d  = rf((double)m.f32(a + 0x8u) - (double)m.f32(b + 0x8u));  // fsub; fstp dword
    const float ad = fabsf(d);                                               // fabs (exact for a finite float; NaN stays NaN)
    const float thresh = m.f32(0x01017d00u);                                 // 0.001 (dword)
    m.st<uint8_t>(out, ((double)ad < (double)thresh) ? 0u : 1u);
    return out;
}

// @fnv 0x005f2b20 size=0x3c ptrs=0x38  SetEntryFloat(uint32_t uiIndex, float fValue) -> void. __thiscall. x87. ret 0x8.
// if (uiIndex >= m34@0x34) return (cmp; jb unsigned); if (m38@0x38 == 0) return; *(float*)(m38 + uiIndex*16 + 8) = fValue.
void SetEntryFloat_005f2b20(fnvg::Mem m, fnvg::gaddr self, uint32_t uiIndex, float fValue) {
    if (uiIndex >= m.u32(self + 0x34u)) return;                      // cmp ecx,[eax+0x34]; jb (unsigned below)
    const fnvg::gaddr m38 = m.u32(self + 0x38u);                     // m_entries (pointer leaf)
    if (m38 == 0u) return;                                           // cmp [edx+0x38],0; jne
    m.st<float>(m38 + uiIndex * 16u + 8u, fnvg::rf((double)fValue)); // fld/fstp dword quiets sNaN passthrough
}

}  // namespace fnvg::hand
