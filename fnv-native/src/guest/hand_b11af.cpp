// Guest-layout hand-port batch 11 (parent-reassigned intricate pair). Ground truth = lifted f_XXXXXXXX + symx87
// in guest_hand_batch11.md. x87 double intermediates, rf() at float stores; -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00d11650 ptrs=0xac,0xb8,0xc4  hkp3AxisSweep::getAabbFromNode(node, aabb) -> void. __thiscall. x87.
// aabb[0]=mn-offset, aabb[1]=mx-offset (subps single). invScale_c=(double)rf(1/scale@0x60/0x64/0x68); offset@0x40 (16B).
// filter[c][idx]=u16@(axisArray+idx*4); axisArrays @0xac(X)/0xb8(Y)/0xc4(Z); node u16 index fields (low/high per axis).
// mn_c=rf(filterLow·invScale) [filter first]; mx_c=rf(invScale·filterHigh) [invScale first]. lane3 mn=mx=0.
// FIXTURE: the 3 axis arrays (ptrs) are index pools — harness must size each >= max(node idx)*4+2.
void hkp3AxisSweep_getAabbFromNode(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr node, fnvg::gaddr aabb) {
    const double invX = (double)rf(1.0 / (double)m.f32(self + 0x60u));
    const double invY = (double)rf(1.0 / (double)m.f32(self + 0x64u));
    const double invZ = (double)rf(1.0 / (double)m.f32(self + 0x68u));
    const fnvg::gaddr axX = m.u32(self + 0xacu), axY = m.u32(self + 0xb8u), axZ = m.u32(self + 0xc4u);
    auto flt = [&](fnvg::gaddr arr, uint32_t idx) -> double { return (double)(int32_t)(uint32_t)m.u16(arr + idx * 4u); };
    const double low0 = flt(axX, m.u16(node + 0x8u)), low1 = flt(axY, m.u16(node + 0x0u)), low2 = flt(axZ, m.u16(node + 0x2u));
    const double high0 = flt(axX, m.u16(node + 0xau)), high1 = flt(axY, m.u16(node + 0x4u)), high2 = flt(axZ, m.u16(node + 0x6u));
    const float mnx = rf(low0 * invX), mny = rf(low1 * invY), mnz = rf(low2 * invZ);      // filter * invScale
    const float mxx = rf(invX * high0), mxy = rf(invY * high1), mxz = rf(invZ * high2);   // invScale * filter
    const float ox = m.f32(self + 0x40u), oy = m.f32(self + 0x44u), oz = m.f32(self + 0x48u), ow = m.f32(self + 0x4cu);
    m.st<float>(aabb + 0x00u, mnx - ox);
    m.st<float>(aabb + 0x04u, mny - oy);
    m.st<float>(aabb + 0x08u, mnz - oz);
    m.st<float>(aabb + 0x0cu, 0.0f - ow);
    m.st<float>(aabb + 0x10u, mxx - ox);
    m.st<float>(aabb + 0x14u, mxy - oy);
    m.st<float>(aabb + 0x18u, mxz - oz);
    m.st<float>(aabb + 0x1cu, 0.0f - ow);
}

// @fnv 0x00a6fdb0  NiCamera::WorldPtToScreenPt3(kPt, fBx, fBy, fBz, fZeroTolerance) -> uint8_t(al). __thiscall. x87.
// fW_abs=|f32{row3·kPt+row3[3]}|; if !(fW_abs > tol) [<=tol or NaN] return 0, out untouched. Else fInvW=f32{1/fW_abs};
// rows @0x9c(r0)/0xac(r1)/0xbc(r2)/0xcc(r3) stride 4; viewport m_kPort minU@0x100 maxU@0x104 minV@0x108 maxV@0x10c, 0.5 dbl.
uint8_t NiCamera_WorldPtToScreenPt3(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr kPt,
        fnvg::gaddr fBx, fnvg::gaddr fBy, fnvg::gaddr fBz, float fZeroTolerance) {
    const double x = (double)m.f32(kPt + 0x0u), y = (double)m.f32(kPt + 0x4u), z = (double)m.f32(kPt + 0x8u);
    auto rowdot = [&](uint32_t off) -> float {
        return rf((((double)m.f32(self + off) * x + (double)m.f32(self + off + 4u) * y)
                   + (double)m.f32(self + off + 8u) * z) + (double)m.f32(self + off + 0xcu));
    };
    const float fW = rowdot(0xccu);                         // row3 . kPt + row3[3]
    const float fW_abs = rf(fabs((double)fW));
    if (!(fW_abs > fZeroTolerance)) return 0;               // <= tol or NaN -> skip (out params untouched)
    const double fInvW = (double)rf(1.0 / (double)fW_abs);
    const float rd0 = rowdot(0x9cu), rd1 = rowdot(0xacu), rd2 = rowdot(0xbcu);
    const float nx = rf((double)rd0 * fInvW);
    const float ny = rf((double)rd1 * fInvW);
    const double minU = (double)m.f32(self + 0x100u), maxU = (double)m.f32(self + 0x104u);
    const double minV = (double)m.f32(self + 0x108u), maxV = (double)m.f32(self + 0x10cu);
    const float sx = rf(((maxU - minU) * 0.5) * (double)nx);
    m.st<float>(fBx, rf(((maxU + minU) * 0.5) + (double)sx));
    const float sy = rf(((minV - maxV) * 0.5) * (double)ny);
    m.st<float>(fBy, rf((0.5 * (maxV + minV)) + (double)sy));
    m.st<float>(fBz, rf(fInvW * (double)rd2));
    return 1;
}

}  // namespace fnvg::hand
