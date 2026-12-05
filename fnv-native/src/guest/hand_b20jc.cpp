// Guest-layout hand-port batch 20 (set JC). Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch20.md.
// x87 in host double, rf() at each fstp dword; consts read at runtime. -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x004dfe30 size=0x8 args=r0x8:f,r0x8:f  AddPointComponents(sret, const Pt& kPt) -> gaddr(sret). __thiscall. x87.
// this={x@0,y@4}. SRET: [ebp+8]=sret (first positional pointer), [ebp+0xc]=kPt. res.x=rf(this.x+kPt.x); res.y=rf(this.y+kPt.y);
// *sret = res; return sret (eax). Each fadd in x87 double, rounded to float at the fstp. ret 0x8.
fnvg::gaddr AddPointComponents_004dfe30(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr sret, fnvg::gaddr kPt) {
    const float rx = rf((double)m.f32(self + 0x0u) + (double)m.f32(kPt + 0x0u));   // fld this.x; fadd kPt.x; fstp
    const float ry = rf((double)m.f32(self + 0x4u) + (double)m.f32(kPt + 0x4u));   // fld this.y; fadd kPt.y; fstp
    m.st<float>(sret + 0x0u, rx);                                                  // mov [edx], eax
    m.st<float>(sret + 0x4u, ry);                                                  // mov [edx+4], ecx
    return sret;
}

// @fnv 0x009d8440 size=0x40 ret=x87  CombatProcedureMove::GetHidingTime() -> float (ST0). __thiscall. x87.
// iLocation@0x3c (SIGNED int): ==6 or ==7 -> DAT@0x10162c0(dword float); ==8 -> 0.5@0x1016248(dword float);
// else (<6 incl negatives, or >8) -> 1.0 (fld1). Const loaded as dword into ST0, returned directly. ret=x87.
float GetHidingTime_009d8440(fnvg::Mem m, fnvg::gaddr self) {
    const int32_t iLocation = (int32_t)m.u32(self + 0x3cu);
    if (iLocation == 6 || iLocation == 7) return m.f32(0x010162c0u);   // fld dword [0x10162c0]
    if (iLocation == 8) return m.f32(0x01016248u);                     // fld dword [0x1016248] (0.5)
    return 1.0f;                                                       // fld1
}

// @fnv 0x00b30060 ret=int size=0x4 args=r0xc:f  GetIndexedValue(float* p) -> int(eax). __thiscall (self unused). x87.
// return (int)(p[0]*255.0@0x101e568) + ((int)(p[1]*255.0)<<8) + ((int)(p[2]*255.0)<<16) - 0x1000000.
// 255.0 is a qword (double) const; each (int) is a cvttsd2si-toward-zero (call 0xec62c0 = (int64_t)x87, low 32 used).
// Packs 3 floats into an RGB int. 32-bit wraparound arithmetic on the three low-32 conversions.
int32_t GetIndexedValue_00b30060(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr p) {
    (void)self;
    const double k = m.f64(0x0101e568u);                                       // 255.0 (qword)
    const uint32_t c0 = (uint32_t)(int64_t)((double)m.f32(p + 0x0u) * k);      // (int)(p[0]*255.0)
    const uint32_t c1 = (uint32_t)(int64_t)((double)m.f32(p + 0x4u) * k);      // (int)(p[1]*255.0)
    const uint32_t c2 = (uint32_t)(int64_t)((double)m.f32(p + 0x8u) * k);      // (int)(p[2]*255.0)
    return (int32_t)(c0 + (c1 << 8) + (c2 << 16) - 0x1000000u);                // lea [esi + eax - 0x1000000]
}

}  // namespace fnvg::hand
