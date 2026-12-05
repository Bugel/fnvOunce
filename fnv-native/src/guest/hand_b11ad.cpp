// Guest-layout hand-port batch 11 set AD. Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch11.md.
// x87 = double intermediates, rf() at float stores; SSE single-precision; -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00cb2550 regs=stack,esi args=r0x40:f,r0x30:f  quaternionFromRotatation(quatOut, const Rot& r) -> void. __cdecl-ish.
// FLAG: the lifted passes r in ESI (not on the stack) — regs=stack,esi is a best guess; if esi isn't a supported regs
// token the convention needs another form. r(row,col) = r + row*4 + col*0x10 (diagonal r(i,i) = r + i*0x14). x87.
// trace>0: standard; else: argmax diagonal (iMax), next[]={1,2,0}, j=next[iMax],k=next[j]. Store order/NaN per lifted.
void quaternionFromRotatation(fnvg::Mem m, fnvg::gaddr quatOut, fnvg::gaddr r) {
    auto R = [&](uint32_t row, uint32_t col) -> double { return (double)m.f32(r + row * 4u + col * 0x10u); };
    const float trace = rf((R(0, 0) + R(1, 1)) + R(2, 2));
    if (trace > 0.0f) {                                   // fcom trace,0; NaN -> else
        // lifted rounds (trace+1.0) to float (fstp/fld @00cb257e/82) BEFORE the sqrt call @00cb2586 — the inner rf() is
        // what the else branch already had; its absence here was the 1-ulp diff. qword 1.0@0x1012070, call 0xec6040=double sqrt.
        const float s = rf(sqrt((double)rf((double)trace + 1.0)));
        const float t = rf(0.5 / (double)s);
        m.st<float>(quatOut + 0x0u, rf((R(2, 1) - R(1, 2)) * (double)t));
        m.st<float>(quatOut + 0x4u, rf((R(0, 2) - R(2, 0)) * (double)t));
        m.st<float>(quatOut + 0x8u, rf((R(1, 0) - R(0, 1)) * (double)t));
        m.st<float>(quatOut + 0xcu, rf((double)s * 0.5));
    } else {
        static const uint32_t next[3] = { 1u, 2u, 0u };
        uint32_t iMax = 0u;
        if (R(1, 1) > R(0, 0)) iMax = 1u;                 // fcompp; NaN -> no update
        if (R(2, 2) > R(iMax, iMax)) iMax = 2u;
        const uint32_t j = next[iMax], k = next[j];
        const float s = rf((R(iMax, iMax) - (R(k, k) + R(j, j))) + 1.0);  // lifted: r_kk + r_jj
        const float sq = rf(sqrt((double)s));             // s above is the pre-sqrt arg; compute sqrt
        const float t = rf(0.5 / (double)sq);
        m.st<float>(quatOut + iMax * 4u, rf((double)sq * 0.5));
        m.st<float>(quatOut + j * 4u, rf((R(j, iMax) + R(iMax, j)) * (double)t));
        m.st<float>(quatOut + k * 4u, rf((R(k, iMax) + R(iMax, k)) * (double)t));
        m.st<float>(quatOut + 0xcu, rf((R(k, j) - R(j, k)) * (double)t));
    }
}

// @fnv 0x00d57b70  hkpCylinderShape::CalculateAabb(localToWorld, float tolerance, hkAabb& out) const -> void. __thiscall. x87+SSE.
// transform vertexA@0x20, vertexB@0x30 by ltw cols c0@0/c1@0x10/c2@0x20/tr@0x30 (res=(vy*c1+vx*c0)+(vz*c2+tr));
// dir=tvB-tvA; n=dir/sqrtf(|dir|²); perp[xyz]=sqrt(1-n²), perp[w]=n.w(=invLen*dir.w); extent=(m_radius@0x10+tol)+m_cylRadius@0x14*perp;
// out.min=min(tvA,tvB)-extent; out.max=max(tvA,tvB)+extent (x86 min/max: NaN/tie->2nd operand = tvB).
void hkpCylinderShape_CalculateAabb(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr ltw, float tolerance, fnvg::gaddr out) {
    float tv[2][4];
    for (int i = 0; i < 2; ++i) {
        const fnvg::gaddr vb = self + (i == 0 ? 0x20u : 0x30u);
        const float vx = m.f32(vb + 0x0u), vy = m.f32(vb + 0x4u), vz = m.f32(vb + 0x8u);
        for (uint32_t l = 0; l < 4u; ++l) {
            const float c0 = m.f32(ltw + 0x00u + l * 4u), c1 = m.f32(ltw + 0x10u + l * 4u);
            const float c2 = m.f32(ltw + 0x20u + l * 4u), tr = m.f32(ltw + 0x30u + l * 4u);
            tv[i][l] = ((vy * c1) + (vx * c0)) + ((vz * c2) + tr);
        }
    }
    float dir[4];
    for (uint32_t l = 0; l < 4u; ++l) dir[l] = tv[1][l] - tv[0][l];
    const float lenSq = dir[2] * dir[2] + (dir[1] * dir[1] + dir[0] * dir[0]);
    const float invLen = 1.0f / sqrtf(lenSq);             // rsqrtss = recomp-exact 1/sqrtf
    const double C = m.f64(0x010d0f68u);                  // the qword the exe subtracts n² from (fsubr) — NOT a literal 1.0
    float perp[4];
    for (uint32_t i = 0; i < 3u; ++i) {
        const float n = invLen * dir[i];
        perp[i] = rf(sqrt((double)rf(C - (double)n * (double)n)));  // t=f32{C - n·n}; perp=f32{sqrt((double)t)} (CRT double sqrt)
    }
    perp[3] = invLen * dir[3];                             // lane3 leftover: un-sqrt'd dirNorm.w
    const float radiusSum = rf((double)m.f32(self + 0x10u) + (double)tolerance);
    const float cylR = m.f32(self + 0x14u);
    float extent[4];
    for (uint32_t l = 0; l < 4u; ++l) extent[l] = radiusSum + cylR * perp[l];
    for (uint32_t l = 0; l < 4u; ++l) {
        const float a = tv[0][l], b = tv[1][l];
        const float mn = (a < b) ? a : b;                 // minps(tvA,tvB): NaN/tie -> tvB
        const float mx = (a > b) ? a : b;                 // maxps(tvA,tvB): NaN/tie -> tvB
        m.st<float>(out + 0x00u + l * 4u, mn - extent[l]);
        m.st<float>(out + 0x10u + l * 4u, mx + extent[l]);
    }
}

// @fnv 0x00a48ac0 args=r0x4:f,r0x4:f ptrs=0x1c  NiQuaternionInterpolator::GetInterpolatorTimeRange(float& begin, float& end) const -> void. __thiscall. x87.
// p=self[0x1c]; null or count(p[0x8])==0 -> begin=end=0. type(p[0x10])==4: lo=+FLTMAX,hi=-FLTMAX over 3 tracks
// (key=*(base[0x30+t*4]), iKeyCount=*(base[0x14+t*4]), ucStride=*(base[0x2c+t]); lo=min(key[0]), hi=max(key[last])).
// else begin=base[0], end=*(base+(count-1)*stride). base=p[0xc], stride=p[0x14](byte).
// FIXTURE: nested pointer chain (self+0x1c -> p -> p[0xc]=base -> base[0x30/0x34/0x38]=key arrays) must resolve in-pool.
void NiQuaternionInterpolator_GetInterpolatorTimeRange(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr begin, fnvg::gaddr end) {
    const fnvg::gaddr p = m.ptr(self + 0x1cu);
    if (p == 0u) { m.st<float>(begin, 0.0f); m.st<float>(end, 0.0f); return; }
    const uint32_t count = m.u32(p + 0x08u);
    const int32_t type = (int32_t)m.u32(p + 0x10u);
    const uint32_t stride = m.u8(p + 0x14u);
    const fnvg::gaddr base = m.ptr(p + 0x0cu);
    if (count == 0u) { m.st<float>(begin, 0.0f); m.st<float>(end, 0.0f); return; }
    if (type == 4) {
        float lo = m.f32(0x010986e8u);                    // +FLT_MAX
        float hi = m.f32(0x01015f5cu);                    // -FLT_MAX
        for (uint32_t t = 0; t < 3u; ++t) {
            const fnvg::gaddr key = m.ptr(base + 0x30u + t * 4u);
            const int32_t iKeyCount = (int32_t)m.u32(base + 0x14u + t * 4u);
            const uint32_t ucStride = m.u8(base + 0x2cu + t);
            const float fKey0 = m.f32(key + 0x0u);
            if (fKey0 < lo) lo = fKey0;                   // fcomp; NaN -> keep lo
            const float fKey1 = m.f32(key + (uint32_t)((iKeyCount - 1) * (int32_t)ucStride));
            if (fKey1 > hi) hi = fKey1;                   // fcomp; NaN -> keep hi
        }
        m.st<float>(begin, lo);
        m.st<float>(end, hi);
        return;
    }
    m.st<float>(begin, m.f32(base + 0x0u));
    m.st<float>(end, m.f32(base + (count - 1u) * stride));
}

}  // namespace fnvg::hand
