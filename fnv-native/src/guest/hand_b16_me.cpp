// Guest-layout hand-port batch 16 (Claude's set) — one SSE matrix-apply + two predicate/one-shot x87 leaves.
// Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch16.md. SSE = plain single-precision per op; x87
// compares in host double. -ffp-contract=off.
#include "fnvg/guest.h"
#include <string.h>

namespace fnvg::hand {

// prelude: 16-byte movaps-footprint block + raw-bits<->float helpers.
struct V16b16 { uint32_t w[4]; };
static inline float  fb(uint32_t b){ float f; memcpy(&f,&b,4); return f; }
static inline uint32_t bb(float f){ uint32_t b; memcpy(&b,&f,4); return b; }
// x86-SSE NaN propagation: a binary op (mulps/addps dst,src) returns the DEST(first)-operand's NaN quieted (|0x00400000),
// or the default NaN 0xffc00000 when the op itself is invalid (inf-inf, 0*inf). Use in the exe's exact operand order.
static inline float b16_mul(float a, float b){
    if (a != a) return fb(bb(a) | 0x00400000u);
    if (b != b) return fb(bb(b) | 0x00400000u);
    float r = a * b; return (r != r) ? fb(0xffc00000u) : r;
}
static inline float b16_add(float a, float b){
    if (a != a) return fb(bb(a) | 0x00400000u);
    if (b != b) return fb(bb(b) | 0x00400000u);
    float r = a + b; return (r != r) ? fb(0xffc00000u) : r;
}

// @fnv 0x00c7f750 size=0x10 floats=0x0-0x10 args=r0x30:f,r0x10:f  hkVector4_setMul3(matrix, vector) -> void. __thiscall (self=out). SSE.
// (floats=0x0-0x10: the output hkVector4 is 4 floats; NaN-payload diffs there — x86 mulps/addps dest-NaN vs host — classify NaN-caveat.)
// v = vector[0..3]; this = v.yyyy*matrix[0x10] + v.xxxx*matrix[0x00] + v.zzzz*matrix[0x20]. Exe order per lane:
// (v.y*m1 + v.x*m0) + v.z*m2 — three mulps, two addps, single-precision throughout. this written as one movaps.
void hkVector4_setMul3(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr matrix, fnvg::gaddr vector) {
    const V16b16 v  = m.ld<V16b16>(vector);          // movaps [vector]
    const V16b16 m0 = m.ld<V16b16>(matrix + 0x00u);  // movaps [matrix]
    const V16b16 m1 = m.ld<V16b16>(matrix + 0x10u);  // movaps [matrix+0x10]
    const V16b16 m2 = m.ld<V16b16>(matrix + 0x20u);  // movaps [matrix+0x20]
    const float vx = fb(v.w[0]), vy = fb(v.w[1]), vz = fb(v.w[2]);
    V16b16 out;
    for (int l = 0; l < 4; ++l) {
        // exe order, x86 dest-NaN: t1=v.yyyy*m1 (dest v.y), t2=v.xxxx*m0 (dest v.x), s1=t1+t2 (dest t1),
        // t3=v.zzzz*m2 (dest v.z), r=s1+t3 (dest s1). Keeps the dest operand's NaN per op so the payload matches x86.
        const float t1 = b16_mul(vy, fb(m1.w[l]));
        const float t2 = b16_mul(vx, fb(m0.w[l]));
        const float s1 = b16_add(t1, t2);
        const float t3 = b16_mul(vz, fb(m2.w[l]));
        out.w[l] = bb(b16_add(s1, t3));
    }
    m.st<V16b16>(self, out);                          // movaps [this]
}

// @fnv 0x00990480 size=0x60 ret=u8  CombatState_ShouldUseMelee() -> uint8_t(al). __thiscall. x87.
// fld[self+0x58]; fld[self+0x5c]; fcompp (cmp this[0x5c] vs this[0x58]); test ah,0x5 (C0|C2); jp: PF=0 only on
// this[0x5c] < this[0x58] -> al=1; greater/equal/NaN -> al=0. == decomp `this[0x58] > this[0x5c]` (NaN -> 0).
uint8_t CombatState_ShouldUseMelee(fnvg::Mem m, fnvg::gaddr self) {
    return ((double)m.f32(self + 0x58u) > (double)m.f32(self + 0x5cu)) ? 1u : 0u;
}

// @fnv 0x00557aa0 size=0xd0  TESObjectCELL_FadeToHighDetail() -> void. __thiscall. x87 (one fldz store).
// Guarded one-shot: if (self[0xce] != 0) return; else self[0xce]=1, self[0xcf]=0, self[0xc8]=0.0f (fldz/fstp).
void TESObjectCELL_FadeToHighDetail(fnvg::Mem m, fnvg::gaddr self) {
    if (m.u8(self + 0xceu)) return;                  // movzx ecx,[eax+0xce]; test; jne -> skip stores
    m.st<uint8_t>(self + 0xceu, 1u);
    m.st<uint8_t>(self + 0xcfu, 0u);
    m.st<float>(self + 0xc8u, 0.0f);
}

}  // namespace fnvg::hand
