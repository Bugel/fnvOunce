// Guest-layout hand-port batch 17 (set GB) — two sibling guarded-field doubles + one field-setter.
// Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch17.md. x87 compares in host double; SSE movaps copies
// are plain 16-byte moves; -ffp-contract=off. gModifierZero = qword@0x1012060 (read at runtime).
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

struct V16g17 { uint32_t w[4]; };   // 16-byte movaps-footprint block

// @fnv 0x00613120 floats=0xa0 ret=x87  TESRace_GetClampFaceGeoValue() -> double(ST0). __thiscall. x87.
// fld[self+0xa0]; fcomp qword[0x1012060]; test ah,0x41; jne-not-taken only when strictly-greater-ordered -> return the
// field; else (<=0 or NaN) -> return default 5.0f@0x101712c. Value round-trips through a float temp (exact for a float).
// == decomp `m_fFaceGenMainClamp > _gModifierZero ? m_fFaceGenMainClamp : 5.0f` (NaN -> default).
double TESRace_GetClampFaceGeoValue(fnvg::Mem m, fnvg::gaddr self) {
    const float v = m.f32(self + 0xa0u);
    if ((double)v > m.f64(0x01012060u)) return (double)v;   // fcomp: strictly > 0.0, ordered
    return (double)m.f32(0x0101712cu);                      // default 5.0f (fld dword [0x101712c])
}

// @fnv 0x00613160 floats=0xa4 ret=x87  GetFieldA4OrDefault() -> double(ST0). __thiscall. x87. SIBLING of 0x613120.
// fld[self+0xa4]; fcomp qword[0x1012060]; test ah,0x41; jne-not-taken only when strictly-greater -> field; else default
// 3.0f@0x1017718. == decomp `m_fFaceGenFaceClamp > _gModifierZero ? m_fFaceGenFaceClamp : 3.0f` (NaN -> default).
double GetFieldA4OrDefault(fnvg::Mem m, fnvg::gaddr self) {
    const float v = m.f32(self + 0xa4u);
    if ((double)v > m.f64(0x01012060u)) return (double)v;
    return (double)m.f32(0x01017718u);                      // default 3.0f (fld dword [0x1017718])
}

// @fnv 0x00de4950 args=f,f,f,i,r0x10:f,r0x10:f,r0x10:f floats=0x60-0x90,0x94,0x98  SetupTarget::UpdateState(f98,f90,f94,
// i9C,v80,v60,v70) -> void. __thiscall. x87/SSE. ret 0x1c. Three Vec4 movaps copies + four scalars; the exe's store
// order is v80->[0x80], v60->[0x60], f90->[0x90], v70->[0x70], f94->[0x94], i9C->[0x9c], f98->[0x98] — preserved.
void SetupTarget_UpdateState(fnvg::Mem m, fnvg::gaddr self, float f98, float f90, float f94, uint32_t i9C,
                             fnvg::gaddr v80, fnvg::gaddr v60, fnvg::gaddr v70) {
    m.st<V16g17>(self + 0x80u, m.ld<V16g17>(v80));   // movaps [ecx+0x80], *v80
    m.st<V16g17>(self + 0x60u, m.ld<V16g17>(v60));   // movaps [ecx+0x60], *v60
    m.st<float>(self + 0x90u, f90);                  // fstp dword [ecx+0x90] = f90
    m.st<V16g17>(self + 0x70u, m.ld<V16g17>(v70));   // movaps [ecx+0x70], *v70
    m.st<float>(self + 0x94u, f94);                  // fstp dword [ecx+0x94] = f94
    m.st<uint32_t>(self + 0x9cu, i9C);               // mov [ecx+0x9c], i9C
    m.st<float>(self + 0x98u, f98);                  // fstp dword [ecx+0x98] = f98
}

}  // namespace fnvg::hand
