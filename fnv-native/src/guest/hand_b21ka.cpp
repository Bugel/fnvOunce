// Guest-layout hand-port batch 21 (set KA). Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch21.md.
// SSE single-precision per op; x87 double + rf() at float stores; -ffp-contract=off.
#include "fnvg/guest.h"
#include <string.h>

namespace fnvg::hand {

// 16-byte movaps-footprint block + raw-bits<->float helpers.
struct V16ka { uint32_t w[4]; };
static inline float  fka(uint32_t b){ float f; memcpy(&f,&b,4); return f; }
static inline uint32_t bka(float f){ uint32_t b; memcpy(&b,&f,4); return b; }

// @fnv 0x00d261b0 size=0x10 ptrs=0xc args=i,r0x18:f  S00d261b0_cls::UpdateMinValue(int a0, Elem* a1) -> void. __thiscall. x87. ret 0x8.
// self: f04@0x4, b08@0x8(u8), p0c@0xc(ptr). a1=a: v00@0(16B), f10@0x10, i14@0x14. a0 unused.
// if (a->f10 < this.f04) { f04=a.f10; p0c->v00=a.v00 (movaps); p0c->f10=a.f10; p0c->i14=a.i14; p0c->m_slots[p0c->m_idx40@0x40]
// (@p0c+0x20) = -1; b08=1 }. fcompp this.f04 vs a.f10 + test ah,0x41 jne: run only when this.f04 > a.f10 (NaN -> skip).
// p0c re-read before each store (never-cache). FLAG: nested p0c chain (self+0xc -> struct with v00/f10/i14/slots@0x20/idx@0x40).
void UpdateMinValue_00d261b0(fnvg::Mem m, fnvg::gaddr self, uint32_t a0, fnvg::gaddr a) {
    (void)a0;
    const float f10 = m.f32(a + 0x10u);                     // fld [edx+0x10]
    const float f04 = m.f32(self + 0x4u);                   // fld [ecx+0x4]
    if (f04 > f10) {                                        // this.f04 > a.f10 (a.f10 < f04); NaN -> skip
        m.st<float>(self + 0x4u, m.f32(a + 0x10u));         // f04 = a.f10
        { const fnvg::gaddr p = m.u32(self + 0xcu); m.st<V16ka>(p + 0x0u, m.ld<V16ka>(a + 0x0u)); }   // p0c->v00 = a->v00 (movaps)
        { const fnvg::gaddr p = m.u32(self + 0xcu); m.st<float>(p + 0x10u, m.f32(a + 0x10u)); }       // p0c->f10 = a->f10
        { const fnvg::gaddr p = m.u32(self + 0xcu); m.st<uint32_t>(p + 0x14u, m.u32(a + 0x14u)); }    // p0c->i14 = a->i14
        { const fnvg::gaddr p = m.u32(self + 0xcu); const uint32_t idx = m.u32(p + 0x40u);
          m.st<uint32_t>(p + idx * 4u + 0x20u, 0xffffffffu); }                                        // p0c->m_slots[idx] = -1
        m.st<uint8_t>(self + 0x8u, 1u);                     // b08 = 1
    }
}

// @fnv 0x00d50570 size=0x2c ptrs=0x28 args=i,i,r0x40:f  CopyItems(int start, int count, const LocalM128* src) -> void. __thiscall. SSE. ret 0xc.
// end=start+count; if (start < end [signed]) { off=start*16; for n=count iters: m_items@0x28[off] = *src (movaps 16B);
// off+=16; ++src; } m_items re-read each iteration (never-cache). count<=0 -> do nothing.
void CopyItems_00d50570(fnvg::Mem m, fnvg::gaddr self, int32_t start, int32_t count, fnvg::gaddr src) {
    const int32_t end = start + count;                      // lea edx,[esi+eax]
    if (start < end) {                                      // cmp esi,edx; jge skip (signed)
        uint32_t off = (uint32_t)start * 16u;               // shl eax,4
        int32_t n = end - start;                            // n = count
        fnvg::gaddr s = src;
        do {
            const fnvg::gaddr items = m.u32(self + 0x28u);  // mov edi,[ecx+0x28] — m_items RE-READ each iter
            m.st<V16ka>(items + off, m.ld<V16ka>(s));       // movaps [edi+eax] <- [edx]
            off += 16u;                                     // add eax,0x10
            s += 16u;                                        // add edx,0x10 (++src)
            --n;                                             // sub esi,1
        } while (n != 0);                                   // jne
    }
}

// @fnv 0x00d975d0 ret=int args=r0x40:f  PackFloatsToUInt(const __m128* apFloats) -> uint32_t(eax). __cdecl. SSE.
// converted = apFloats * g_010d4020 + g_010d4010 (mulps then addps, single-precision). Then pack the raw bits:
// return ((bits[3]&0xffffffc0)<<18) | ((bits[2]&0x3fc0)<<10) | ((bits[1]&0x3fc0)<<2) | ((bits[0]>>6)&0xff).
// Pure bit extraction (no NaN sign/mask decision) -> plain arithmetic; a NaN-payload diff would be caveat-class.
uint32_t PackFloatsToUInt_00d975d0(fnvg::Mem m, fnvg::gaddr apFloats) {
    const V16ka v = m.ld<V16ka>(apFloats);                  // movaps [eax]
    const V16ka scale = m.ld<V16ka>(0x010d4020u);           // g_010d4020
    const V16ka bias = m.ld<V16ka>(0x010d4010u);            // g_010d4010
    uint32_t bits[4];
    for (int l = 0; l < 4; ++l)
        bits[l] = bka(fka(v.w[l]) * fka(scale.w[l]) + fka(bias.w[l]));   // mulps then addps, per-op single-precision
    return ((bits[3] & 0xffffffc0u) << 18) | ((bits[2] & 0x3fc0u) << 10)
         | ((bits[1] & 0x3fc0u) << 2) | ((bits[0] >> 6) & 0xffu);
}

}  // namespace fnvg::hand
