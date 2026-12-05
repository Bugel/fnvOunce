// Guest-layout hand-port batch 13 (set CD). Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch13.md.
// SSE single-precision; x87-double via rf() at float stores; -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>
#include <string.h>

namespace fnvg::hand {

using fnvg::rf;

// prelude: 16-byte movaps block + raw-bits<->float helpers.
struct V16cd { uint32_t w[4]; };
static inline float  fcd(uint32_t b){ float f; memcpy(&f,&b,4); return f; }
static inline uint32_t bcd(float f){ uint32_t b; memcpy(&b,&f,4); return b; }

// @fnv 0x00e11630 args=r0x10:f,r0x50:p ret=int  Runtime_ComputeValues_00e11630(const Params* p) -> Result (sret). __stdcall. SSE.
// sret = 0.5@0x106c2e0 * ((p->p0c@0xc->v10@0x10 + p->p08@0x8->v10) + p->p10@0x10->v10); per lane, single-precision.
// Returns sret (eax). p+0x8/0xc/0x10 are pointer leaves, each to a struct with a 16-byte v10 at +0x10.
// READ-ALL-THEN-STORE: the exe loads all three v10 blocks (movaps xmm1/xmm2) BEFORE the single movaps store to sret.
// The harness aliases the sret pool over an input on some vectors, so storing per-lane mid-loop (as before) corrupted
// the later lanes' reads — lane 3, read last after 3 stores, diverged (0x3f24343c vs 0x41879412). Now: load the three
// v10 blocks up front, compute into a local, then ONE 16-byte store — matching the exe exactly under aliasing.
fnvg::gaddr Runtime_ComputeValues(fnvg::Mem m, fnvg::gaddr sret, fnvg::gaddr p) {
    const fnvg::gaddr p0c = m.u32(p + 0xcu);   // read order per lifted: [eax+0xc], [eax+0x8], [eax+0x10]
    const fnvg::gaddr p08 = m.u32(p + 0x8u);
    const fnvg::gaddr p10 = m.u32(p + 0x10u);
    const V16cd v0c = m.ld<V16cd>(p0c + 0x10u);   // movaps xmm1, [ecx+0x10]  (p0c->v10)
    const V16cd v08 = m.ld<V16cd>(p08 + 0x10u);   // movaps xmm2, [edx+0x10]  (p08->v10)
    const V16cd v10 = m.ld<V16cd>(p10 + 0x10u);   // movaps xmm2, [eax+0x10]  (p10->v10)
    const float half = m.f32(0x0106c2e0u);        // movss xmm0, [0x106c2e0] (then shufps 0 -> broadcast)
    V16cd out;
    for (int l = 0; l < 4; ++l) {
        const float s = (fcd(v0c.w[l]) + fcd(v08.w[l])) + fcd(v10.w[l]);  // addps xmm1,xmm2 ; addps xmm1,xmm2
        out.w[l] = bcd(half * s);                                         // mulps xmm1,xmm0
    }
    m.st<V16cd>(sret, out);                        // movaps [eax], xmm1  (single 16-byte store at the end)
    return sret;
}

// @fnv 0x006e5a40 args=i,i,i,f  PathingRequestLOS::SetSearchCenter(NiPoint3 v, float w) -> void. __thiscall. x87/int. ret 0x10.
// m_c8@0xc8 = v (3 dwords copied by plain mov -> int-typed stack args vx/vy/vz); m_d4@0xd4 = rf(w) (fld/fstp, w float).
void PathingRequestLOS_SetSearchCenter(fnvg::Mem m, fnvg::gaddr self, uint32_t vx, uint32_t vy, uint32_t vz, float w) {
    m.st<uint32_t>(self + 0xc8u, vx);
    m.st<uint32_t>(self + 0xccu, vy);
    m.st<uint32_t>(self + 0xd0u, vz);
    m.st<float>(self + 0xd4u, w);
}

// @fnv 0x009b7840 size=0x60 floats=0x5c  FUN_009b7840_shell::RaiseMaxValue(float afValue) -> void. __thiscall. x87.
// if (afValue > *(self+0x5c)) *(self+0x5c) = afValue. fcompp/test ah,0x5/jp: equal or NaN -> no store (C '>' matches).
void RaiseMaxValue(fnvg::Mem m, fnvg::gaddr self, float afValue) {
    if (afValue > m.f32(self + 0x5cu))
        m.st<float>(self + 0x5cu, afValue);
}

}  // namespace fnvg::hand
