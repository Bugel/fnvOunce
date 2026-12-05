// Guest-layout hand-port batch 12 (set BC). Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch12.md.
// x87-double round at fstp via rf(); SSE single; -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// 16-byte block (matches the exe's movaps read/write footprint).
struct V16 { uint32_t w[4]; };

// @fnv 0x00e43bb0  ComputeScaledRatio(param_1, afDivisor, afValue, afScale) -> float (ST0). __cdecl. x87, all 4 args fld'd.
// d1=rf(param_1·C1/C2); d2=rf(d1/afDivisor); d3=rf(d2·60/2PI); return rf(afValue/d3/afScale).
// C1=f64@0x10ebf20(1.605), C2=f64@0x10ebf18(3.6), 60=f64@0x1012638, 2PI=f64@0x101ff48. Each / and · in double, rf per fstp.
float ComputeScaledRatio(fnvg::Mem m, float param_1, float afDivisor, float afValue, float afScale) {
    const double C1 = m.f64(0x010ebf20u);
    const double C2 = m.f64(0x010ebf18u);
    const double C60 = m.f64(0x01012638u);
    const double C2PI = m.f64(0x0101ff48u);
    const float d1 = rf(((double)param_1 * C1) / C2);
    const float d2 = rf((double)d1 / (double)afDivisor);
    const float d3 = rf(((double)d2 * C60) / C2PI);
    return rf(((double)afValue / (double)d3) / (double)afScale);
}

// @fnv 0x00c9abc0 args=r0x20:f  bhkBlendController_RestoreOriginalGains(apCol) -> void. __thiscall. x87.
// if (unk09@0x9 & 1) and unk50@0x50 >= 0.0 (fcomp/jp parity idiom: unk50<0 OR NaN -> return): apCol[0x18]=unk50,
// apCol[0x1c]=unk54@0x54; then unk50=unk54=-1.0 (DAT@0x1012054). All float stores are bit-exact copies.
void bhkBlendController_RestoreOriginalGains(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr apCol) {
    if ((m.u8(self + 0x9u) & 1u) == 0u) return;
    const float unk50 = m.f32(self + 0x50u);
    if (!(unk50 >= 0.0f)) return;                              // unk50 < 0 or NaN -> no store
    m.st<uint32_t>(apCol + 0x18u, m.u32(self + 0x50u));        // apCol[0x18] = unk50
    m.st<uint32_t>(apCol + 0x1cu, m.u32(self + 0x54u));        // apCol[0x1c] = unk54
    const uint32_t neg1 = m.u32(0x01012054u);                 // -1.0
    m.st<uint32_t>(self + 0x54u, neg1);
    m.st<uint32_t>(self + 0x50u, neg1);
}

// @fnv 0x00de2010 size=0x70 floats=0x10,0x20,0x30,0x40,0x60 args=r0x10:f,r0x40:f  S_00de2010_Class::InitializeFields(arg0, arg1) -> void. __thiscall. SSE.
// self+0x60 = arg0[0]; self+0x10/0x20/0x30/0x40 = arg1[0..3]. Five movaps 16-byte bit-copies.
void S_00de2010_InitializeFields(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr arg0, fnvg::gaddr arg1) {
    m.st<V16>(self + 0x60u, m.ld<V16>(arg0 + 0x00u));
    m.st<V16>(self + 0x10u, m.ld<V16>(arg1 + 0x00u));
    m.st<V16>(self + 0x20u, m.ld<V16>(arg1 + 0x10u));
    m.st<V16>(self + 0x30u, m.ld<V16>(arg1 + 0x20u));
    m.st<V16>(self + 0x40u, m.ld<V16>(arg1 + 0x30u));
}

}  // namespace fnvg::hand
