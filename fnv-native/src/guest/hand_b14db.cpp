// Guest-layout hand-port batch 14 (set DB). Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch14.md.
// x87 double intermediates, rf() at float stores; -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

struct V16 { uint32_t w[4]; };
static inline float asf(uint32_t b) { float r; memcpy(&r, &b, 4); return r; }

// @fnv 0x00dced90 args=r0x10:f,r0x10:f,r0x8:p  WriteVectorPairRecordAndAdvance(const __m128* a, const __m128* b, char** ppCursor) -> void. __cdecl. x87.
// p=*ppCursor; p[0..0xf]=*a (16B movaps); p[0x10..0x1f]=*b (16B); then p[0]=rf((double)a.x + FLT_EPSILON@0x10c9300),
// its low byte overwritten with type tag 0x19; *ppCursor=p+0x20. FIXTURE: ppCursor->cursor into a record pool >=0x20 free.
void Hkpbuildjacobianfromatoms_WriteVectorPairRecordAndAdvance(fnvg::Mem m, fnvg::gaddr a, fnvg::gaddr b, fnvg::gaddr ppCursor) {
    const fnvg::gaddr p = m.u32(ppCursor);               // *ppCursor
    const V16 va = m.ld<V16>(a);
    m.st<V16>(p, va);                                    // *p = *a
    const double first = (double)asf(va.w[0]);           // a.x (== p[0] the exe reloads)
    const V16 vb = m.ld<V16>(b);
    m.st<V16>(p + 0x10u, vb);                            // *(p+0x10) = *b
    const double eps = m.f64(0x010c9300u);               // FLT_EPSILON (qword)
    m.st<float>(p, rf(first + eps));                     // p[0] = rf(a.x + eps)
    m.st<uint8_t>(p, 0x19u);                             // low-byte type tag
    m.st<uint32_t>(ppCursor, p + 0x20u);                 // *ppCursor = p + 0x20
}

// @fnv 0x0060be50 args=r0x40:f,i,r0x4:f  Runtime_ProcessEntries(int start, int end, const float* apfSrc) -> void. __cdecl. x87.
// for (gaddr p = start; p != end; p += 4) *(float*)p = *apfSrc. start/end are guest addresses (int->ptr cast); value
// bit-copied via fld/fstp. UNCERTAIN: start/end are address ints — the harness must make [start,end) a writable region
// (end = start + n*4) and point start at a float region; args guess, confirm the (base,limit) fixture.
void Runtime_ProcessEntries_0060be50(fnvg::Mem m, uint32_t start, uint32_t end, fnvg::gaddr apfSrc) {
    const uint32_t v = m.u32(apfSrc);                    // *apfSrc (float bits)
    for (uint32_t p = start; p != end; p += 4u)
        m.st<uint32_t>(p, v);
}

// @fnv 0x00709b80 size=0x4bc floats=0x4ac,0x4b0  FUN_00709b80::SetParams(char a, float afValue1, float afValue2, int aiValue) -> void. __thiscall. x87.
// self+0x4b4 = a (byte); self+0x4ac = afValue1; self+0x4b0 = afValue2; self+0x4b8 = aiValue (int). afValue1/2 fld'd -> float.
void FUN_00709b80_SetParams(fnvg::Mem m, fnvg::gaddr self, uint32_t a, float afValue1, float afValue2, uint32_t aiValue) {
    m.st<uint8_t>(self + 0x4b4u, (uint8_t)a);
    m.st<float>(self + 0x4acu, afValue1);
    m.st<float>(self + 0x4b0u, afValue2);
    m.st<uint32_t>(self + 0x4b8u, aiValue);
}

}  // namespace fnvg::hand
