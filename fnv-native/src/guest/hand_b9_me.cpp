// Guest-layout hand-port batch 9 — vector/matrix/floor leaves. Ground truth = lifted f_XXXXXXXX + symx87 in
// guest_hand_batch9.md. x87 = double intermediates, rf() at float stores; -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00b12890 ret=int  CVec3::operator*(const Matrix3& mat) -> CVec3 (sret). __thiscall. x87.
// sret[i] = rf( mat[i].col2*this.z + (mat[i].col1*this.y + mat[i].col0*this.x) ); columns at mat+{0,0xc,0x18},
// element i at +{0,4,8}. All products/adds in double, one rf() per component. Returns sret.
fnvg::gaddr CVec3_operator_mul(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr sret, fnvg::gaddr mat) {
    const double t0 = (double)m.f32(self + 0x0u);
    const double t1 = (double)m.f32(self + 0x4u);
    const double t2 = (double)m.f32(self + 0x8u);
    for (uint32_t i = 0; i < 3u; ++i) {
        const double p0 = (double)m.f32(mat + i * 4u + 0x00u) * t0;
        const double p1 = (double)m.f32(mat + i * 4u + 0x0cu) * t1;
        const double p2 = (double)m.f32(mat + i * 4u + 0x18u) * t2;
        m.st<float>(sret + i * 4u, rf(p2 + (p1 + p0)));    // exe faddp order: term2 + (term1 + term0)
    }
    return sret;
}

// @fnv 0x00cbfd80  hkMath_hkFloor(float value) -> float (ST0). __cdecl. Branchless bit-manip floor (== HAVOK_LIB decomp,
// matches lifted integer ops). fld/fstp is a bit-move, no FP rounding. Variable shift counts masked &31 (x86 sar/shr).
float hkMath_hkFloor(fnvg::Mem m, float value) {
    (void)m;
    int32_t x;
    memcpy(&x, &value, sizeof(x));
    int32_t e = (int32_t)(((uint32_t)x >> 23) & 0xffu) - 127;
    int32_t t = 23 - e;
    int32_t ns = ~(t >> 31);
    x &= ~(((x & 0x7fffffff) - 1) >> 31);
    const int32_t msh = ((ns & 23) - (ns & t)) & 31;
    int32_t mask = ((int32_t)0xff800000 >> msh) | ~ns;
    int32_t sign = x >> 31;
    int32_t frac = ~((~mask & x) - 1) & (0x800000 >> (e & 31)) & sign;
    int32_t neg = e >> 31;
    int32_t r = ((frac + x) & ~neg & mask) | (neg & sign & (int32_t)0xbf800000);
    float out;
    memcpy(&out, &r, sizeof(out));
    return out;
}

// @fnv 0x00a7fea0  S_00a7fea0_Class::TransformPoint(const Transform& aXf) -> void. __thiscall. x87.
// p' = aXf.position + aXf.scale*(aXf.rotation*p); scale' = aXf.scale*scale. rotation rows @aXf+{0,0xc,0x18},
// position @0x24/0x28/0x2c, scale @0x30; self p@0/4/8, scale@0xc. Three rounding levels (dot, scale-mul, add).
void S_00a7fea0_TransformPoint(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr aXf) {
    const double px = (double)m.f32(self + 0x0u), py = (double)m.f32(self + 0x4u), pz = (double)m.f32(self + 0x8u);
    const double scale = (double)m.f32(aXf + 0x30u);
    const float dot0 = rf(((double)m.f32(aXf + 0x04u) * py + (double)m.f32(aXf + 0x00u) * px) + (double)m.f32(aXf + 0x08u) * pz);
    const float dot1 = rf(((double)m.f32(aXf + 0x0cu) * px + (double)m.f32(aXf + 0x10u) * py) + (double)m.f32(aXf + 0x14u) * pz);
    const float dot2 = rf(((double)m.f32(aXf + 0x18u) * px + (double)m.f32(aXf + 0x1cu) * py) + (double)m.f32(aXf + 0x20u) * pz);
    const float s0 = rf((double)dot0 * scale);
    const float s1 = rf((double)dot1 * scale);
    const float s2 = rf(scale * (double)dot2);             // exe: scale * dot2 (scale first)
    m.st<float>(self + 0x0u, rf((double)m.f32(aXf + 0x24u) + (double)s0));
    m.st<float>(self + 0x4u, rf((double)m.f32(aXf + 0x28u) + (double)s1));
    m.st<float>(self + 0x8u, rf((double)m.f32(aXf + 0x2cu) + (double)s2));
    m.st<float>(self + 0xcu, rf(scale * (double)m.f32(self + 0xcu)));
}

}  // namespace fnvg::hand
