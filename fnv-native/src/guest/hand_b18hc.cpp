// Guest-layout hand-port batch 18 (set HC). Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch18.md.
// SSE single-precision per op; x87 in host double with rf() at float stores; -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>
#include <string.h>

namespace fnvg::hand {

using fnvg::rf;

// prelude: 16-byte movaps-footprint block + raw-bits->float accessor.
struct V18 { uint32_t w[4]; };
static inline float f18(uint32_t b){ float f; memcpy(&f,&b,4); return f; }

// @fnv 0x00e11530 ptrs=0x14 args=r0x20:f  ProcessEntries_00e11530(out) -> gaddr(out). __thiscall. SSE.
// node = self->unk14@0x14 (linked list: next@0x0, bounds@0x10). Reads node->bounds BEFORE the null test (matches the
// exe's deref/fault). out[0]=out[0x10]=node->bounds; if node: do { b=node->bounds; node=node->next; min=minps(min,b);
// max=maxps(max,b); } while(node); out[0]=min, out[0x10]=max. minps(d,s)=(d<s)?d:s, maxps(d,s)=(d>s)?d:s (NaN/tie->s=b).
fnvg::gaddr ProcessEntries_00e11530(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr out) {
    fnvg::gaddr node = m.u32(self + 0x14u);              // mov ecx,[ecx+0x14]
    const V18 v0 = m.ld<V18>(node + 0x10u);             // movaps [ecx+0x10] — read before the null test (faults as exe)
    m.st<V18>(out + 0x00u, v0);                          // out[0]  = bounds
    m.st<V18>(out + 0x10u, v0);                          // out[0x10] = bounds
    if (node != 0u) {                                    // test ecx,ecx; je skip
        V18 mn = v0, mx = v0;
        do {
            const V18 b = m.ld<V18>(node + 0x10u);      // movaps xmm0,[ecx+0x10] — node->bounds (re-read each iter)
            node = m.u32(node + 0x0u);                   // mov ecx,[ecx] — node = node->next
            for (uint32_t l = 0; l < 4u; ++l) {
                if (!(f18(mn.w[l]) < f18(b.w[l]))) mn.w[l] = b.w[l];   // minps xmm1,xmm0 (NaN/tie -> b)
                if (!(f18(mx.w[l]) > f18(b.w[l]))) mx.w[l] = b.w[l];   // maxps xmm2,xmm0 (NaN/tie -> b)
            }
        } while (node != 0u);                            // test ecx,ecx; jne loop
        m.st<V18>(out + 0x00u, mn);
        m.st<V18>(out + 0x10u, mx);
    }
    return out;                                          // eax = out
}

// @fnv 0x00c75580 size=0x184 args=i  bhkRagdollController_SetLookIKActive(uint8_t abActive) -> void. __thiscall. SSE.
// state: if controlFlag@0x43 != 0 -> state = stateFlag@0xb3; else state = (activeFlag@0xb1 != 0 && abActive != 0)?1:0.
// stateFlag@0xb3 = state. If abActive == 0: poseA@0x120 = poseB@0x170 = DAT@0x10c71b0 (movaps); dirtyB@0x180 = dirtyA@0x130 = 1.
void bhkRagdollController_SetLookIKActive(fnvg::Mem m, fnvg::gaddr self, uint32_t abActive) {
    const uint8_t ab = (uint8_t)abActive;               // dl = byte [esp+4]
    uint8_t state;
    if (m.u8(self + 0x43u) != 0) {                       // cmp [ecx+0x43],0; jne
        state = m.u8(self + 0xb3u);                      // state = stateFlag
    } else {
        state = (m.u8(self + 0xb1u) != 0 && ab != 0) ? 1u : 0u;  // activeFlag && abActive
    }
    m.st<uint8_t>(self + 0xb3u, state);                  // stateFlag = state
    if (ab == 0) {                                       // test dl,dl; jne skip
        m.st<V18>(self + 0x120u, m.ld<V18>(0x010c71b0u));   // poseA = DAT (movaps load+store)
        m.st<V18>(self + 0x170u, m.ld<V18>(0x010c71b0u));   // poseB = DAT (2nd movaps, re-read as the exe does)
        m.st<uint8_t>(self + 0x180u, 1u);               // dirtyB (exe store order: 0x180 then 0x130)
        m.st<uint8_t>(self + 0x130u, 1u);               // dirtyA
    }
}

// @fnv 0x00946140 ret=u8 size=0x19c  NonLinearInterpolator_Interpolate(float elapsed) -> uint8_t(al). __thiscall. x87.
// m_198@0x198 = rf(m_198 - elapsed); return (m_198 <= 0.0@0x1012060) ? 1 : 0, compared on the rounded/reloaded value.
// fcomp+test ah,0x41+jp: m_198<0 or ==0 -> al=1; m_198>0 or NaN -> al=0 (C '<=' NaN -> false). elapsed fld'd -> float.
uint8_t NonLinearInterpolator_Interpolate(fnvg::Mem m, fnvg::gaddr self, float elapsed) {
    const float v = rf((double)m.f32(self + 0x198u) - (double)elapsed);   // fld [eax+0x198]; fsub [ebp+8]; fstp dword
    m.st<float>(self + 0x198u, v);                                        // m_198 = rounded result
    return ((double)v <= m.f64(0x01012060u)) ? 1u : 0u;                  // fld (reloaded); fcomp vs 0.0; NaN -> 0
}

}  // namespace fnvg::hand
