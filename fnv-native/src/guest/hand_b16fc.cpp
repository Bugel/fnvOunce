// Guest-layout hand-port batch 16 set FC. Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch16.md.
// x87 double intermediates, rf() at the one fstp; SSE = plain 16-byte movaps copies; -ffp-contract=off.
#include "fnvg/guest.h"
#include <string.h>

namespace fnvg::hand {

using fnvg::rf;

struct V16fc { uint32_t w[4]; };   // 16-byte movaps-footprint block

// Shared writer: record=*cursor; *record = rf(*record + FLT_EPSILON@0x10c9300); then a 0x10-byte tagged record is
// written OVER record (the type/flag bytes at +0/+1 overwrite the low 2 bytes of that float store — exact lifted
// order preserved), then *cursor is advanced by 0x10. Custom LTCG convention: apWriter=ecx, cursor=edx, 2 stack args.
// WriterRecord @record: type(u8)@0=1, flag(u8)@1=args.flag, low(u16)@4=apWriter[0x6c], high(u16)@6=apWriter[0x70],
// value(u32)@8=args.value_bits, whole(u32)@0xc=apWriter[0x60]. FLAG: cursor is float** (edx -> cursor cell -> the
// 64-byte record buffer); the nested deref needs the harness to resolve cursor[0] into that buffer (medium-conf ABI).
static inline void write_record_and_advance(fnvg::Mem m, fnvg::gaddr apWriter, fnvg::gaddr cursor,
                                            uint32_t value_bits, uint32_t flag) {
    const fnvg::gaddr record = m.u32(cursor);                         // eax = *cursor
    const double old = (double)m.f32(record) + m.f64(0x010c9300u);    // fld dword; fadd qword (FLT_EPSILON 2^-23)
    const uint32_t high = m.u32(apWriter + 0x70u);                    // esi
    const uint32_t low  = m.u32(apWriter + 0x6cu);                    // edi
    const uint32_t whole = m.u32(apWriter + 0x60u);                   // ecx
    m.st<float>(record + 0x0u, rf(old));                             // fstp dword [record] (4B; +0/+1 overwritten next)
    m.st<uint16_t>(record + 0x6u, (uint16_t)high);                   // out->high
    m.st<uint32_t>(record + 0xcu, whole);                            // out->whole
    m.st<uint16_t>(record + 0x4u, (uint16_t)low);                    // out->low
    m.st<uint32_t>(record + 0x8u, value_bits);                       // out->value
    m.st<uint8_t>(record + 0x0u, 1u);                               // out->type = 1 (over float byte0)
    m.st<uint8_t>(record + 0x1u, (uint8_t)flag);                     // out->flag (over float byte1)
    m.st<uint32_t>(cursor, record + 0x10u);                          // *cursor += 0x10 (advance)
}

// @fnv 0x00d6ea30 regs=ecx,edx,stack,stack args=r0x1d0:i,r0x8:p,i,i  WriteTypeOneRecordAndAdvance(apWriter, cursor, value_bits, flag) -> void. __cdecl(LTCG regs). x87.
void Hkpbuildjacobianfromatoms_WriteTypeOneRecordAndAdvance(fnvg::Mem m, fnvg::gaddr apWriter, fnvg::gaddr cursor,
                                                            uint32_t value_bits, uint32_t flag) {
    write_record_and_advance(m, apWriter, cursor, value_bits, flag);
}

// @fnv 0x00d6f270 regs=ecx,edx,stack,stack args=r0x1d0:i,r0x8:p,i,i  WriteFloatRecord(apWriter, cursor, value_bits, flag) -> void. __cdecl(LTCG regs). x87.
// Byte-identical lifted to 0xd6ea30 (same record shape + FLT_EPSILON bump + 0x10 advance).
void WriteFloatRecord(fnvg::Mem m, fnvg::gaddr apWriter, fnvg::gaddr cursor,
                      uint32_t value_bits, uint32_t flag) {
    write_record_and_advance(m, apWriter, cursor, value_bits, flag);
}

// @fnv 0x00ce9840 args=r0xc0:f,r0xc0:f,i  CopyVectors(pkDst, pkSrc, iCount) -> void. __cdecl. SSE.
// for i in 0..iCount-1 (iCount SIGNED; jle -> copies nothing for <=0): dst[i].m_vector = src[i].m_vector.
// Element stride 0x30, m_vector (16 bytes) at element+0x20. One movaps copy per element.
void CopyVectors(fnvg::Mem m, fnvg::gaddr pkDst, fnvg::gaddr pkSrc, int32_t iCount) {
    for (int32_t i = 0; i < iCount; ++i) {                            // test edx,edx; jle (signed)
        const V16fc v = m.ld<V16fc>(pkSrc + 0x20u + (uint32_t)i * 0x30u);   // movaps [src+0x20+i*0x30]
        m.st<V16fc>(pkDst + 0x20u + (uint32_t)i * 0x30u, v);                // movaps [dst+0x20+i*0x30]
    }
}

}  // namespace fnvg::hand
