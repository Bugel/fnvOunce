// Guest-layout hand-port batch 18 (set HA) — record/field writers. Ground truth = lifted f_XXXXXXXX + symx87 in
// guest_hand_batch18.md. x87 in host double, rf() at fstp dword; -ffp-contract=off. Fields re-read where the listing
// reloads them inside/across the body (pool aliasing). No NaN feeds any mask/branch here (pure copies + one fcompp).
#include "fnvg/guest.h"
#include <string.h>

namespace fnvg::hand {

using fnvg::rf;

struct V16ha { uint32_t w[4]; };   // movaps-footprint block

// @fnv 0x00d6f2b0 args=r0x74:i,r0x8:p,i,i  AppendEventRecord(source, EventRecord** dest, inputBits, option) -> void. __cdecl. x87.
// record=*dest; record.accumulator@0 = rf(accumulator + FLT_EPSILON@0x10c9300); then fields, then opcode/option bytes
// OVERWRITE accumulator bytes 0/1 (store order preserved); *dest advances by 0x10. source read at 0x60/0x6c/0x70 (beyond
// the 0x40 region -> r0x74:i). dest is a pointer-to-pointer: *dest -> a 16-byte record buffer (r0x8:p double-indirection).
void AppendEventRecord_00d6f2b0(fnvg::Mem m, fnvg::gaddr source, fnvg::gaddr dest, uint32_t inputBits, uint32_t option) {
    const fnvg::gaddr record = m.u32(dest);                                  // eax = *dest
    const float next = rf((double)m.f32(record + 0x0u) + m.f64(0x010c9300u));// fld [eax]; fadd qword FLT_EPSILON
    const uint32_t n70 = m.u32(source + 0x70u);                              // esi = source->f70
    const uint32_t iField6c = m.u32(source + 0x6cu);                         // edi = source->f6c
    const uint32_t n60 = m.u32(source + 0x60u);                              // ecx = source->f60
    m.st<float>(record + 0x0u, next);                                        // fstp [eax] (accumulator)
    m.st<uint16_t>(record + 0x6u, (uint16_t)n70);                            // [eax+6] = si (context70)
    m.st<uint32_t>(record + 0xcu, n60);                                      // [eax+0xc] = ecx (valueBits)
    m.st<uint16_t>(record + 0x4u, (uint16_t)iField6c);                       // [eax+4] = di (context6c)
    m.st<uint32_t>(record + 0x8u, inputBits);                                // [eax+8] = esi (inputBits)
    m.st<uint8_t>(record + 0x0u, 1u);                                        // [eax] = 1 (opcode; overwrites accum byte 0)
    m.st<uint8_t>(record + 0x1u, (uint8_t)option);                           // [eax+1] = cl (option)
    m.st<uint32_t>(dest, record + 0x10u);                                    // *dest = record + 1 (0x10 bytes)
}

// @fnv 0x00dafc90 size=0x30 args=r0x20:f  Update(Source* src) -> void. __thiscall. x87 (one fcompp) + SSE copies.
// if (flag@0x8 == 0 || this.v1.w@0x2c > src.v1.w@0x1c) { flag=1; this.v0@0x10 = src@0x0 (movaps); this.v1@0x20 =
// src@0x10 (movaps); this.unk04@0x4 = src.v1.w (bit copy). } fcompp this[0x2c] vs src[0x1c]: NaN -> not-greater -> skip.
void Update_00dafc90(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr src) {
    const bool flagZero = (m.u8(self + 0x8u) == 0u);                         // cmp byte [ecx+8],0
    bool doUpdate = flagZero;
    if (!flagZero)
        doUpdate = ((double)m.f32(self + 0x2cu) > (double)m.f32(src + 0x1cu)); // fcompp; test ah,0x41; NaN -> false -> skip
    if (!doUpdate) return;
    m.st<uint8_t>(self + 0x8u, 1u);                                          // flag = 1
    m.st<V16ha>(self + 0x10u, m.ld<V16ha>(src + 0x0u));                      // movaps v0 = src->v0
    m.st<V16ha>(self + 0x20u, m.ld<V16ha>(src + 0x10u));                     // movaps v1 = src->v1
    m.st<float>(self + 0x4u, fnvg::rf((double)m.f32(src + 0x1cu)));          // unk04 = src->v1.w (fld/fstp dword QUIETS sNaN)
}

// @fnv 0x00c25d40 size=0x84 ptrs=0x7c args=i  ResetEntry(unsigned short index) -> void. __thiscall. x87.
// entry = m_entries(*[this+0x7c], RE-READ before every store) + (index&0xffff)*0x20. m_uiFilterValue = u16[this+0x80]
// (RE-READ each use). Stores in lifted order: [+4]=0(u16),[+6]=0(u16),[+0x10]=filt,[+0x1c]=-FLT_MAX@0x1015f5c,
// [+0x14]=0xffffffff,[+0x18]=0,[+0xc]=filt,[+8]=filt. The entries pool is a leaf below `this` -> re-read (aliasing).
void ResetEntry_00c25d40(fnvg::Mem m, fnvg::gaddr self, uint32_t index) {
    const uint32_t off = (index & 0xffffu) * 0x20u;                          // movzx index; shl eax,5 (stride 0x20)
    const float negMax = m.f32(0x01015f5cu);                                 // fld -FLT_MAX (held in x87 across the stores)
    m.st<uint16_t>(m.u32(self + 0x7cu) + off + 0x4u, 0u);                    // entry.unk04 = 0
    m.st<uint16_t>(m.u32(self + 0x7cu) + off + 0x6u, 0u);                    // entry.unk06 = 0
    m.st<uint32_t>(m.u32(self + 0x7cu) + off + 0x10u, (uint32_t)m.u16(self + 0x80u)); // entry.unk10 = m_uiFilterValue
    m.st<float>(m.u32(self + 0x7cu) + off + 0x1cu, negMax);                  // entry.unk1c = -FLT_MAX
    m.st<uint32_t>(m.u32(self + 0x7cu) + off + 0x14u, 0xffffffffu);          // entry.unk14 = -1
    m.st<uint32_t>(m.u32(self + 0x7cu) + off + 0x18u, 0u);                   // entry.unk18 = 0
    m.st<uint32_t>(m.u32(self + 0x7cu) + off + 0xcu, (uint32_t)m.u16(self + 0x80u));  // entry.unk0c = m_uiFilterValue
    m.st<uint32_t>(m.u32(self + 0x7cu) + off + 0x8u, (uint32_t)m.u16(self + 0x80u));  // entry.unk08 = m_uiFilterValue
}

}  // namespace fnvg::hand
