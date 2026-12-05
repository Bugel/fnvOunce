// Guest-layout hand-port batch 15 (set EB). Ground truth = lifted f_XXXXXXXX + symx87/sse in guest_hand_batch15.md.
// x87-double rf() at float stores; SSE = plain single-precision per op; -ffp-contract=off. Each SSE op touches the
// full 16-byte lane set (4x4-byte over the same 16 bytes == one movaps for fault footprints).
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00d5a6b0 regs=stack,stack ptrs=0x0 args=r0x20:p,f  SubtractFromW(S_00d5a6b0_Array* pArray, float val) -> void. __cdecl. x87.
// decomp `for (i=0; i < pArray->m_iElementCount@0x4; ++i)` RE-READS count every iteration; m_data=pArray[0] re-read too.
// &w = m_data + i*0x10 + 0xc; w = rf(w - val). val fld'd -> float. COUNT MUST BE RE-READ (never-cache): under pool
// aliasing a store to m_data[i].w clobbers pArray+0x4 (count); the exe sees the shrunk count and stops, so a CACHED
// count over-runs the m_data pool into the guard page (the SEGV at region1+4). Region is 32 bytes (r0x20:p). count<=0 -> nop.
void SubtractFromW(fnvg::Mem m, fnvg::gaddr pArray, float val) {
    for (int32_t i = 0; i < (int32_t)m.u32(pArray + 0x4u); ++i) {     // m_iElementCount RE-READ each iter (signed jl)
        const fnvg::gaddr data = m.u32(pArray);                       // mov eax,[esi]  (m_data re-read each iteration)
        const fnvg::gaddr e = data + (uint32_t)i * 0x10u + 0xcu;      // &m_data[i].w  (Vec4 stride 0x10, w@0xc)
        const float w = m.f32(e);
        m.st<float>(e, rf((double)w - (double)val));                 // fsub st,st(1) then fstp dword
    }
}

// @fnv 0x00da8350 regs=eax,ecx,stack,stack,stack args=r0x10:f,r0x10:f,r0x10:f,r0x10:f,r0x10:f
// HkpgskGsNogs_ComputeValues(sret, pkPoint[ecx], pkOrigin, pkNormal, pkNormalOut) -> Result(16B via sret). __cdecl+custom.
// SSE. delta = point - origin (subps). *pkNormalOut = normal (movaps copy). prod = normal * delta (mulps).
// sret = { prod.z + (prod.y + prod.x),  prod.z, prod.z, prod.z }  (addss chain: xmm1.0=p1+p0, then xmm2.0=p2+xmm1.0;
// lanes 1-3 come from shufps 0xaa broadcast of prod.z). Single-precision adds in exe order. Returns sret (eax).
fnvg::gaddr HkpgskGsNogs_ComputeValues(fnvg::Mem m, fnvg::gaddr sret, fnvg::gaddr pkPoint, fnvg::gaddr pkOrigin,
                                       fnvg::gaddr pkNormal, fnvg::gaddr pkNormalOut) {
    float point[4], origin[4], normal[4], delta[4], prod[4];
    for (uint32_t l = 0; l < 4u; ++l) {
        point[l]  = m.f32(pkPoint  + l * 4u);
        origin[l] = m.f32(pkOrigin + l * 4u);
        normal[l] = m.f32(pkNormal + l * 4u);
    }
    for (uint32_t l = 0; l < 4u; ++l) delta[l] = point[l] - origin[l];       // subps
    for (uint32_t l = 0; l < 4u; ++l) m.st<float>(pkNormalOut + l * 4u, normal[l]); // movaps [edx], xmm0
    for (uint32_t l = 0; l < 4u; ++l) prod[l] = normal[l] * delta[l];        // mulps
    const float lane0 = prod[2] + (prod[1] + prod[0]);                       // addss xmm1(=p1+p0); addss xmm2(=p2+...)
    m.st<float>(sret + 0x0u, lane0);                                         // movaps [eax], xmm2 (16 bytes)
    m.st<float>(sret + 0x4u, prod[2]);
    m.st<float>(sret + 0x8u, prod[2]);
    m.st<float>(sret + 0xcu, prod[2]);
    return sret;                                                             // exe returns the sret pointer in eax
}

// @fnv 0x00de9b90 regs=stack,stack,stack,stack,stack args=r0x10:f,r0x10:f,r0x10:f,r0x10:f,r0x10:f
// Hkgeometryprocessing_ComputeValues(sret, a&, b&, c&, d&) -> Vec4(16B via sret). __cdecl. SSE.
// scale = DAT_0101622c (movss, broadcast via shufps 0). sum = (c + d) + (a + b) per lane (addps, exe order).
// result[l] = sum[l] * scale. All four refs read full 16 bytes; sret written full 16 bytes. Returns sret (eax).
fnvg::gaddr Hkgeometryprocessing_ComputeValues(fnvg::Mem m, fnvg::gaddr sret, fnvg::gaddr a, fnvg::gaddr b,
                                               fnvg::gaddr c, fnvg::gaddr d) {
    const float scale = m.f32(0x0101622cu);                                 // movss [0x101622c], broadcast
    for (uint32_t l = 0; l < 4u; ++l) {
        const float av = m.f32(a + l * 4u);
        const float bv = m.f32(b + l * 4u);
        const float cv = m.f32(c + l * 4u);
        const float dv = m.f32(d + l * 4u);
        const float cd = cv + dv;                                           // addps xmm1(c), xmm2(d)
        const float ab = av + bv;                                           // addps xmm2(a), xmm3(b)
        const float sum = cd + ab;                                          // addps xmm1, xmm2
        m.st<float>(sret + l * 4u, sum * scale);                            // mulps then movaps [eax]
    }
    return sret;                                                            // exe returns the sret pointer in eax
}

}  // namespace fnvg::hand
