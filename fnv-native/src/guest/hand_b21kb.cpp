// Guest-layout hand-port batch 21 (set KB) — three distinct UpdateState leaves. Ground truth = lifted f_XXXXXXXX +
// symx87 in guest_hand_batch21.md. x87 in host double, rf() at each fstp dword; SSE single-precision per op. -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>
#include <string.h>

namespace fnvg::hand {

using fnvg::rf;

// prelude: 16-byte movaps block + raw-bits<->float helpers.
struct V16kb { uint32_t w[4]; };
static inline float  fkb(uint32_t b){ float f; memcpy(&f,&b,4); return f; }
static inline uint32_t bkb(float f){ uint32_t b; memcpy(&b,&f,4); return b; }
// x86 NaN selection for a double product whose result lands in a pool byte that can't be float-typed (so it must be
// exact): first-operand NaN wins (quieted, double qNaN bit), else second; a NaN made from non-NaN inputs (inf*0) is the
// x86 default NaN 0xffc00000 (as double 0xFFF8000000000000, so rf() -> 0xffc00000). rf() keeps the top payload + sign.
static inline double kb_qnan(double x){ uint64_t b; memcpy(&b,&x,8); b |= 0x0008000000000000ull; double r; memcpy(&r,&b,8); return r; }
// x87 fmul NaN semantics (mirrors lifted_x86nan.h X87_MUL, which the reference uses): >=1 NaN operand -> the one with the
// LARGER significand quieted (tie -> dest = the fld'd/first operand a); a non-NaN result that is NaN (inf*0) -> default
// -qNaN 0xFFF8000000000000 (rf -> 0xffc00000). NOT first-operand selection: a two-NaN pair where b has the larger payload
// must pick b (bug fix: old code took a, giving e.g. native ffc00000/7fc00000 vs lifted 7fc12345 on d6ce70).
static inline double kb_mul(double a, double b){
    const bool na = (a != a), nb = (b != b);
    if (na || nb) {
        uint64_t ba, bb; memcpy(&ba,&a,8); memcpy(&bb,&b,8);
        uint64_t w = (na && nb) ? (((bb & 0x000fffffffffffffull) > (ba & 0x000fffffffffffffull)) ? bb : ba)  // larger sig (tie -> a)
                                : (na ? ba : bb);                                                            // the lone NaN
        w |= 0x0008000000000000ull;
        double r; memcpy(&r,&w,8); return r;
    }
    double r = a * b;
    if (r != r) { uint64_t nb2 = 0xFFF8000000000000ull; double nr; memcpy(&nr,&nb2,8); return nr; }
    return r;
}

// @fnv 0x00d6ce70 args=r0x60:f,r0x30:f,r0x80:f,r0x10:p  Hkpbuildjacobianfromatoms_UpdateState_00d6ce70(v, s, dest, cursor)
// -> void. __cdecl. x87. dest->f1c@0x1c = rf(s->f08@0x8 * v->f00@0x0). mat = *cursor; mat->m00@0x0 = rf(mat->m00 +
// eps@0x10c9300[qword]); low byte of mat->m00 = 0xf; cursor->matrix = mat+0x40; then into mat: m20@0x20 = rf(v->f08*s->f04),
// m21@0x24 = rf(v->f0c*s->f04) (s->f04 RE-READ), m22@0x28 = v->f04, m23@0x2c = v->f10, m30@0x30 = v->f14 (bit copies).
// FLAG: cursor is a ptr-to-matrix leaf (cursor+0 -> mat, needs >=0x40 bytes). s->f04 re-read per the listing.
void Hkpbuildjacobianfromatoms_UpdateState_00d6ce70(fnvg::Mem m, fnvg::gaddr v, fnvg::gaddr s, fnvg::gaddr dest, fnvg::gaddr cursor) {
    m.st<float>(dest + 0x1cu, rf(kb_mul((double)m.f32(s + 0x8u), (double)m.f32(v + 0x0u))));   // dest->f1c = s->f08 * v->f00 (s->f08 first; x86 NaN)
    const fnvg::gaddr mat = m.u32(cursor + 0x0u);                                       // mat = *cursor
    m.st<float>(mat + 0x0u, rf((double)m.f32(mat + 0x0u) + m.f64(0x010c9300u)));        // mat->m00 += eps
    m.st<uint8_t>(mat + 0x0u, 0xfu);                                                    // low byte of mat->m00 = 0xf
    const double vf08 = (double)m.f32(v + 0x8u);                                        // v->f08 read (before cursor write)
    m.st<uint32_t>(cursor + 0x0u, mat + 0x40u);                                         // cursor->matrix = mat+0x40
    m.st<float>(mat + 0x20u, rf(kb_mul(vf08, (double)m.f32(s + 0x4u))));                // m20 = v->f08 * s->f04 (x86 NaN, v->f08 first)
    m.st<float>(mat + 0x24u, rf(kb_mul((double)m.f32(v + 0xcu), (double)m.f32(s + 0x4u)))); // m21 = v->f0c * s->f04 (re-read s->f04; x86 NaN)
    m.st<float>(mat + 0x28u, rf((double)m.f32(v + 0x4u)));                              // m22 = v->f04 (fld/fstp QUIETS sNaN)
    m.st<float>(mat + 0x2cu, rf((double)m.f32(v + 0x10u)));                             // m23 = v->f10 (fld/fstp QUIETS sNaN)
    m.st<float>(mat + 0x30u, rf((double)m.f32(v + 0x14u)));                             // m30 = v->f14 (fld/fstp QUIETS sNaN)
}

// @fnv 0x00ccd170 size=0x34 floats=0x10-0x34 args=f  UpdateState_00ccd170(float scale) -> void. __thiscall. x87. ret 0x4.
// (floats=0x10-0x34: the 9 scaled this[0x10..0x30] are floats; self+0x30 NaN-payload diff (7fc00000 vs fffffffc) classifies caveat.)
// Scales 9 floats this[0x10..0x30] by scale (loaded once, kept in x87): this[off] = rf(this[off] * scale), field first.
void UpdateState_00ccd170(fnvg::Mem m, fnvg::gaddr self, float scale) {
    const double sc = (double)scale;
    for (uint32_t off = 0x10u; off <= 0x30u; off += 4u)
        m.st<float>(self + off, rf((double)m.f32(self + off) * sc));
}

// @fnv 0x00d5bb10 regs=eax,ecx,stack,stack args=r0x40:f,r0x40:f,r0x40:f,f  Hkgeometryutilityfull_UpdateState_00d5bb10(
// result, first, second, float radius) -> gaddr(result). __cdecl-ish (result=eax, first=ecx, second+radius on stack). SSE.
// delta[l] = (second[l]-first[l]) * 0.5@0x1016248; dist = sqrtss(d2.z + (d2.y + d2.x)) [TRUE single sqrt]; result[l] =
// first[l]+delta[l] (one movaps), then result->w@0xc = rf((double)dist + (double)radius) (overwrites lane 3). Return result.
fnvg::gaddr Hkgeometryutilityfull_UpdateState_00d5bb10(fnvg::Mem m, fnvg::gaddr result, fnvg::gaddr first,
                                                       fnvg::gaddr second, float radius) {
    const V16kb fst = m.ld<V16kb>(first);              // movaps [ecx] (base)
    const V16kb sec = m.ld<V16kb>(second);            // movaps [edx]
    const float half = m.f32(0x01016248u);            // movss 0.5, broadcast
    float delta[4];
    for (int l = 0; l < 4; ++l) delta[l] = (fkb(sec.w[l]) - fkb(fst.w[l])) * half;   // (second-first)*0.5 per lane (single)
    const float d0 = delta[0] * delta[0], d1 = delta[1] * delta[1], d2 = delta[2] * delta[2];  // mulps, lanes 0-2 used
    const float s1 = d1 + d0;                          // addss xmm3(d2.y), xmm0(d2.x)
    const float s2 = d2 + s1;                          // addss xmm4(d2.z), xmm3
    const float dist = sqrtf(s2);                      // sqrtss (true single-precision)
    const float outW = rf((double)dist + (double)radius);  // fld dist; fadd radius; fstp dword (round)
    V16kb out;
    for (int l = 0; l < 4; ++l) out.w[l] = bkb(fkb(fst.w[l]) + delta[l]);  // addps: base + delta (4 lanes)
    m.st<V16kb>(result, out);                          // movaps [eax] (all 4 lanes)
    m.st<float>(result + 0xcu, outW);                  // fstp [eax+0xc] overwrites w
    return result;
}

}  // namespace fnvg::hand
