// Guest-layout hand-port batch 19 set IB — NiMatrix3 row get/set + a bounds-checked index setter. Ground truth =
// lifted f_XXXXXXXX + symx87 in guest_hand_batch19.md. x87; pure fld/fstp float moves are bit-exact u32 copies
// (no arithmetic); the one real store (SetValueAtIndex) is a fld'd float. -ffp-contract=off.
#include "fnvg/guest.h"

namespace fnvg::hand {

// @fnv 0x005df510 size=0x24 args=i,r0xc:f  NiMatrix3::SetRow(uint uiRow, const float* pRow) -> void. __thiscall. ret 0x8.
// NiMatrix3 stores the 3x3 inline (m_pEntry[0][0] = this+0). this[uiRow*12 + c*4] = pRow[c] for c=0,1,2.
// Each is fld dword [pRow+c*4]; fstp dword [this + uiRow*0xc + c*4] — fld/fstp dword QUIETS an sNaN, so route through rf((double)v)
// (NOT a bit-exact u32 copy). uiRow unvalidated (bound by harness).
void NiMatrix3_SetRow_005df510(fnvg::Mem m, fnvg::gaddr self, uint32_t uiRow, fnvg::gaddr pRow) {
    const fnvg::gaddr base = self + uiRow * 0xcu;       // imul eax, uiRow, 0xc; [ecx(this) + eax]
    m.st<float>(base + 0x0u, fnvg::rf((double)m.f32(pRow + 0x0u)));
    m.st<float>(base + 0x4u, fnvg::rf((double)m.f32(pRow + 0x4u)));
    m.st<float>(base + 0x8u, fnvg::rf((double)m.f32(pRow + 0x8u)));
}

// @fnv 0x005df560 size=0x24 args=i,r0x4:f,r0x4:f,r0x4:f  GetRowFloats(uint row, float* o0, float* o1, float* o2) -> void.
// __thiscall. ret 0x10. *o0 = this[row*12+0]; *o1 = this[row*12+4]; *o2 = this[row*12+8]. Reads hit memory in-order
// (read base+0 -> store o0 -> read base+4 -> store o1 -> read base+8 -> store o2), matching the lifted under aliasing.
void GetRowFloats_005df560(fnvg::Mem m, fnvg::gaddr self, uint32_t row, fnvg::gaddr o0, fnvg::gaddr o1, fnvg::gaddr o2) {
    const fnvg::gaddr base = self + row * 0xcu;         // imul eax, row, 0xc (re-done per store in the exe; base is fixed)
    m.st<uint32_t>(o0, m.u32(base + 0x0u));
    m.st<uint32_t>(o1, m.u32(base + 0x4u));
    m.st<uint32_t>(o2, m.u32(base + 0x8u));
}

// @fnv 0x005f29f0 size=0x3c ptrs=0x38 args=i,f  SetValueAtIndex(uint index, float value) -> void. __thiscall. ret 0x8.
// if (index < m34@0x34 [unsigned jb] && m38@0x38 != 0) *(float*)(m38 + index*16) = value. value is fld'd -> float.
// m38 is a pointer leaf (ptrs=0x38); its pool must hold index*16+4 bytes. index unsigned.
void SetValueAtIndex_005f29f0(fnvg::Mem m, fnvg::gaddr self, uint32_t index, float value) {
    if (index >= m.u32(self + 0x34u)) return;          // cmp index,[+0x34]; jb -> continue, else return (unsigned)
    const fnvg::gaddr m38 = m.u32(self + 0x38u);        // [+0x38]
    if (m38 == 0u) return;                             // cmp [+0x38],0; jne -> continue, else return
    m.st<float>(m38 + index * 16u, fnvg::rf((double)value)); // shl index,4; fstp dword quiets sNaN
}

}  // namespace fnvg::hand
