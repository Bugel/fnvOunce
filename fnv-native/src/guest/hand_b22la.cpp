// Guest-layout hand-port batch 22 (set LA) — three SSE copy/project leaves. Ground truth = lifted f_XXXXXXXX in
// guest_hand_batch22.md. SSE single-precision per op; movaps touches the full 16 bytes. -ffp-contract=off.
#include "fnvg/guest.h"
#include <string.h>

namespace fnvg::hand {

// prelude: 16-byte movaps block + raw-bits<->float helpers.
struct V16la { uint32_t w[4]; };
static inline float  fla(uint32_t b){ float f; memcpy(&f,&b,4); return f; }
static inline uint32_t bla(float f){ uint32_t b; memcpy(&b,&f,4); return b; }

// @fnv 0x00d21f50 args=r0x20:f,i,i,i,r0x10:f  CopyMemory_00d21f50(kCp, pvA, pvB, pvC, kVelOut) -> void. __thiscall. SSE. ret 0x14.
// kVel = self->m_velocity@0x20 (16B). normal = kCp->m_separatingNormal@(kCp+0x10) (16B). product = normal*kVel (mulps).
// dot = product.z + (product.y + product.x) (addss: p.y+p.x then +p.z). newVel = kVel - dot*kVel. *kVelOut += newVel (add4).
// pvA/pvB/pvC unused. kVelOut is a by-value pointer (5th stack arg) to a 16B vec that is read then written.
void CopyMemory_00d21f50(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr kCp, fnvg::gaddr pvA, fnvg::gaddr pvB,
                         fnvg::gaddr pvC, fnvg::gaddr kVelOut) {
    (void)pvA; (void)pvB; (void)pvC;
    const V16la kVel   = m.ld<V16la>(self + 0x20u);           // m_velocity
    const V16la normal = m.ld<V16la>(kCp + 0x10u);            // kCp.m_separatingNormal
    float prod[4];
    for (int l = 0; l < 4; ++l) prod[l] = fla(normal.w[l]) * fla(kVel.w[l]);   // mulps normal,kVel
    const float dot = prod[2] + (prod[1] + prod[0]);          // addss (p.y+p.x) then +p.z
    const V16la outv = m.ld<V16la>(kVelOut);                  // *kVelOut
    V16la res;
    for (int l = 0; l < 4; ++l) {
        const float newVel = fla(kVel.w[l]) - (dot * fla(kVel.w[l]));          // kVel - dot*kVel (subps)
        res.w[l] = bla(newVel + fla(outv.w[l]));                              // + *kVelOut (addps)
    }
    m.st<V16la>(kVelOut, res);                                // movaps [kVelOut]
}

// @fnv 0x00d21fc0 args=r0x20:f,i,i,i,i,r0x10:f  CopyData_00d21fc0(a, b, c, d, e, out) -> void. __thiscall. SSE. ret 0x18.
// nv = self@0x20 (m_uiValueCount region, 16B). p = a[1]@(a+0x10) * nv (mulps). r = p.z + (p.y + p.x). t = nv - r*nv.
// *out = *out - t (subps dest=*out). b/c/d/e unused. out is a by-value pointer (6th stack arg) to a 16B vec.
void CopyData_00d21fc0(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr a, fnvg::gaddr b, fnvg::gaddr c,
                       fnvg::gaddr d, fnvg::gaddr e, fnvg::gaddr out) {
    (void)b; (void)c; (void)d; (void)e;
    const V16la nv = m.ld<V16la>(self + 0x20u);
    const V16la a1 = m.ld<V16la>(a + 0x10u);                  // a[1]
    float p[4];
    for (int l = 0; l < 4; ++l) p[l] = fla(a1.w[l]) * fla(nv.w[l]);
    const float r = p[2] + (p[1] + p[0]);
    const V16la outv = m.ld<V16la>(out);                     // *out
    V16la res;
    for (int l = 0; l < 4; ++l) {
        const float t = fla(nv.w[l]) - (r * fla(nv.w[l]));    // nv - r*nv
        res.w[l] = bla(fla(outv.w[l]) - t);                   // *out - t (subps dest=*out)
    }
    m.st<V16la>(out, res);                                    // movaps [out]
}

// @fnv 0x00d33330 size=0x70 args=r0x70:f  CopyMemory_00d33330(const T& other) -> gaddr(this). __thiscall. SSE. ret 0x4.
// Copy-ctor: first@0x0 (movaps 16B), second@0x10 (movaps 16B), then dwords alpha@0x20, beta@0x24, gamma@0x30,
// delta@0x34, epsilon@0x38, zeta@0x3c (SKIPS 0x28/0x2c), then coefficients@0x40 (48B = 12 dwords, rep movsd). Returns this.
fnvg::gaddr CopyMemory_00d33330(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr other) {
    m.st<V16la>(self + 0x00u, m.ld<V16la>(other + 0x00u));    // first  (movaps)
    m.st<V16la>(self + 0x10u, m.ld<V16la>(other + 0x10u));    // second (movaps)
    m.st<uint32_t>(self + 0x20u, m.u32(other + 0x20u));       // alpha
    m.st<uint32_t>(self + 0x24u, m.u32(other + 0x24u));       // beta
    m.st<uint32_t>(self + 0x30u, m.u32(other + 0x30u));       // gamma
    m.st<uint32_t>(self + 0x34u, m.u32(other + 0x34u));       // delta
    m.st<uint32_t>(self + 0x38u, m.u32(other + 0x38u));       // epsilon
    m.st<uint32_t>(self + 0x3cu, m.u32(other + 0x3cu));       // zeta
    for (uint32_t i = 0; i < 12u; ++i)                         // coefficients: 12 dwords (rep movsd), self+0x40..0x6f
        m.st<uint32_t>(self + 0x40u + i * 4u, m.u32(other + 0x40u + i * 4u));
    return self;
}

}  // namespace fnvg::hand
