// Guest-layout hand-port batch 11 set AA. Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch11.md.
// x87 double intermediates, rf() at float stores; SSE single-precision; -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// prelude: 16-byte block read (matches movaps footprint) + lane extract.
struct V16aa { uint32_t w[4]; };
static inline float la(const V16aa& v, int i) { float r; memcpy(&r, &v.w[i], 4); return r; }
static inline float    aa_fbits(uint32_t b){ float f; memcpy(&f,&b,4); return f; }
static inline uint32_t aa_bbits(float f){ uint32_t b; memcpy(&b,&f,4); return b; }
// x86 SSE dest(first)-operand NaN order + per-op single round: a binary op (mulps/addps dst,src) returns dst's NaN
// quieted (|0x00400000), or 0xffc00000 if the op itself makes a NaN from non-NaN inputs; and `float r = a OP b;` forces
// a 32-bit round each op (matching the hardware; a single C expression can keep 80-bit extended and drift ~% on a
// near-cancellation lane). Used for the a/b quad math and the squared-sum horizontal reduce (all SSE in the lifted).
static inline float aa_mul(float a, float b){
    if (a != a) return aa_fbits(aa_bbits(a) | 0x00400000u);
    if (b != b) return aa_fbits(aa_bbits(b) | 0x00400000u);
    float r = a * b; return (r != r) ? aa_fbits(0xffc00000u) : r;
}
static inline float aa_add(float a, float b){
    if (a != a) return aa_fbits(aa_bbits(a) | 0x00400000u);
    if (b != b) return aa_fbits(aa_bbits(b) | 0x00400000u);
    float r = a + b; return (r != r) ? aa_fbits(0xffc00000u) : r;
}

// x87 x86-exact (mirrors lifted_x86nan.h X87_ADD/X87_DIV): two NaNs -> larger significand quieted (tie -> dest/left);
// one NaN -> it quieted; invalid op on non-NaN inputs -> default -qNaN 0xfff8... (rf -> 0xffc00000). Used for sumEps and
// the 1/(sum+eps) reciprocal, which are x87 in the exe (fadd eps; fdivr 1.0), to match the reference exactly.
static inline bool   aa_dnan(double d){ uint64_t u; memcpy(&u,&d,8); return (u & 0x7fffffffffffffffull) > 0x7ff0000000000000ull; }
static inline double aa_x87pick(double a, double b){
    uint64_t ba, bv; memcpy(&ba,&a,8); memcpy(&bv,&b,8);
    const bool na = aa_dnan(a), nb = aa_dnan(b);
    uint64_t w = (na && nb) ? (((bv & 0x000fffffffffffffull) > (ba & 0x000fffffffffffffull)) ? bv : ba)
                            : (na ? ba : bv);
    w |= 0x0008000000000000ull;
    double r; memcpy(&r,&w,8); return r;
}
static inline double aa_x87fix(double r){ if (aa_dnan(r)){ uint64_t w=0xfff8000000000000ull; double d; memcpy(&d,&w,8); return d; } return r; }
static inline double aa_x87add(double a, double b){ return (aa_dnan(a)||aa_dnan(b)) ? aa_x87pick(a,b) : aa_x87fix(a+b); }
static inline double aa_x87div(double a, double b){ return (aa_dnan(a)||aa_dnan(b)) ? aa_x87pick(a,b) : aa_x87fix(a/b); }
static inline double aa_x87mul(double a, double b){ return (aa_dnan(a)||aa_dnan(b)) ? aa_x87pick(a,b) : aa_x87fix(a*b); }  // x87 fmul: two-NaN larger-significand (tie->first/dest), not a commutable host mul

// @fnv 0x00c2a390 ptrs=0x54,0x70  FUN_00c2a390_shell::ComputeParticleScales(uint unused, ParticleData* data) -> void.
// __thiscall. x87. Particle grow/fade scale loop (NiPSysGrowFadeModifier::Update). this: baseScale@0x28, growTime@0x18,
// growGen@0x1c(u16), fadeTime@0x20, fadeGen@0x24(u16). data: activeCount@0x50(u16), scales ptr@0x54, particles ptr@0x70.
// particle[i] @ particles + 28*i: age@0xc, lifeSpan@0x10, generation@0x18(u16). scales/particles are pointer leaves (ptrs=).
// RE-READ: the exe reloads activeCount (00c2a493 cmp bx,[data+0x50]; jb — 16-bit UNSIGNED) and the scales pointer
// (00c2a488 mov edx,[data+0x54]) every iteration. The harness points the scales pool just below `data` so a scales[i]
// store can alias data+0x50 (count) / data+0x54 (scales ptr); the exe then sees the clobbered values on the next
// iteration, so both MUST be re-read in the loop (never cached) to behave identically. particles@0x70 is read once
// (the lifted does not reload it inside the loop).
void ComputeParticleScales(fnvg::Mem m, fnvg::gaddr self, uint32_t /*unused*/, fnvg::gaddr data) {
    // scaleRange = 1 - baseScale is computed ONCE before the loop (decomp line 1626), so baseScale is read once here.
    const float scaleRange = rf(1.0 - (double)m.f32(self + 0x28u));   // fld1 - baseScale, one round, cached
    const float DAT = m.f32(0x010c09c0u);                            // ~9.999999e-05 clamp floor
    const fnvg::gaddr particles = m.u32(data + 0x70u);               // read once (not reloaded in the loop)
    for (uint32_t i = 0; i < (uint32_t)m.u16(data + 0x50u); ++i) {   // cmp bx,[data+0x50]; jb — activeCount u16 RE-READ
        const fnvg::gaddr scales = m.u32(data + 0x54u);             // mov edx,[data+0x54] — scales ptr RE-READ each iter
        // RE-READ the self fields the exe/decomp reloads every iteration (growGen/growTime/fadeGen/fadeTime, and
        // baseScale for the final add). The scales pool aliases self, so a scales[i] store can clobber these; caching
        // them (the old bug) made the conditions evaluate on stale values -> wrong ratio (1.0 vs 1.1725 on vector 1306).
        const float growTime = m.f32(self + 0x18u);
        const uint16_t growGen = m.u16(self + 0x1cu);
        const float fadeTime = m.f32(self + 0x20u);
        const uint16_t fadeGen = m.u16(self + 0x24u);
        const float baseScale = m.f32(self + 0x28u);                // re-read for scale = ratio*scaleRange + baseScale
        const fnvg::gaddr p = particles + i * 28u;
        const float age = m.f32(p + 0xcu);
        const uint16_t gen = m.u16(p + 0x18u);
        float fade = 1.0f;
        if (gen == growGen && age < growTime && growTime != 0.0f)
            fade = rf((double)age / (double)growTime);
        float grow = 1.0f;
        const float remaining = rf((double)m.f32(p + 0x10u) - (double)age);  // lifeSpan - age
        if (gen == fadeGen && remaining < fadeTime && fadeTime != 0.0f)
            grow = rf((double)remaining / (double)fadeTime);
        const float ratio = (grow > fade) ? fade : grow;           // decomp: grow>fade ? fade : grow (NaN -> grow)
        float scale = rf((double)ratio * (double)scaleRange + (double)baseScale);
        if (scale < DAT) scale = DAT;                              // clamp floor (NaN -> keep scale)
        m.st<float>(scales + i * 4u, scale);
    }
}

// @fnv 0x00dcefb0 ptrs=0x0,0x4  Hkp1dbilateralconstraintbuildjacobian_BuildRotatedVertexJacobianPairs(info, cfg, appOut).
// __cdecl. x87+SSE. For each of info->count@0xc verts: out->a = A*pv, out->b = B*(-pv); a mass-weighted squared sum
// reduces to out[0xc]=1/(sum+eps); out[0x1c]=fl[1+2i]*cfg[8]; out[0x20]=cfg[4]*info[8]; out[0]=a.x+eps + byte-tag 0x0e.
// A=cfg[0x30], B=cfg[0x34] (col0@0x50,col1@0x60,col2@0x70,invI@0x30). eps=(double)DAT_010c9300 (FLT_EPSILON). Advances
// *appOut by count*0x30. UNCERTAIN: the fl[] indexing (fl@info+0x4, pf=fl[1+2i]), cfg[4]/cfg[8]/info[8] field roles,
// and the byte-0x0e tag over out[0] are decoded from the lifted but have medium confidence — flag if the oracle diffs.
void Hkp1dbilateralconstraintbuildjacobian_BuildRotatedVertexJacobianPairs(
        fnvg::Mem m, fnvg::gaddr info, fnvg::gaddr cfg, fnvg::gaddr appOut) {
    const int32_t count = (int32_t)m.u32(info + 0xcu);
    fnvg::gaddr out = m.u32(appOut);
    if (count - 1 < 0) { m.st<uint32_t>(appOut, out); return; }    // early exit: *appOut unchanged
    const double eps = m.f64(0x010c9300u);                         // FLT_EPSILON as double
    const fnvg::gaddr verts0 = m.u32(info + 0x0u);
    const fnvg::gaddr fl = m.u32(info + 0x4u);
    const uint32_t signmask0 = m.u32(0x010c44d0u), signmask1 = m.u32(0x010c44d4u),
                   signmask2 = m.u32(0x010c44d8u), signmask3 = m.u32(0x010c44dcu);
    // ALIASING (vector #28): the exe RE-READS A=cfg[0x30] and B=cfg[0x34] each iteration, and they can point INTO the
    // output pool — here A == out base, so A+0x30 lands on a later entry's out[0], and A+0x30's movaps reads back the a
    // quad just stored there. So every A/B-derived load must happen at the exe's EXACT point relative to the aq/bq stores
    // (never hoisted): A's columns BEFORE the aq store, B's columns AFTER aq, and A/B invI AFTER the bq store. Reading
    // them at the top (the old bug) used pre-store values and diverged on any aliased entry's 1/(sum+eps) at out[0xc].
    for (int32_t i = 0; i < count; ++i) {
        const fnvg::gaddr outE = out + (uint32_t)i * 0x30u;
        const V16aa pv = m.ld<V16aa>(verts0 + (uint32_t)i * 0x10u);                // [edi] pv (data re-read each iter)
        const fnvg::gaddr A = m.u32(cfg + 0x30u);                                  // [esi+0x30] A re-read each iter
        const V16aa Ac1 = m.ld<V16aa>(A + 0x60u);                                  // [A+0x60] (00dceff4) before aq
        const V16aa Ac0 = m.ld<V16aa>(A + 0x50u);                                  // [A+0x50] (00dceff8) before aq
        const fnvg::gaddr B = m.u32(cfg + 0x34u);                                  // [esi+0x34] B re-read each iter
        V16aa neg;                                                                 // neg = pv XOR signmask
        neg.w[0] = pv.w[0] ^ signmask0; neg.w[1] = pv.w[1] ^ signmask1;
        neg.w[2] = pv.w[2] ^ signmask2; neg.w[3] = pv.w[3] ^ signmask3;
        const float pvx = la(pv, 0), pvy = la(pv, 1), pvz = la(pv, 2);
        const float ngx = la(neg, 0), ngy = la(neg, 1), ngz = la(neg, 2);
        const V16aa Ac2 = m.ld<V16aa>(A + 0x70u);                                  // [A+0x70] (00dcf023) still before aq
        // A*pv: x86 dest-first NaN + per-op single round. exe order per lane: (v.y*col1 + v.x*col0) + v.z*col2.
        float a[4], b[4];
        for (int l = 0; l < 4; ++l)
            a[l] = aa_add(aa_add(aa_mul(pvy, la(Ac1, l)), aa_mul(pvx, la(Ac0, l))), aa_mul(pvz, la(Ac2, l)));
        V16aa aq;
        for (int l = 0; l < 4; ++l) memcpy(&aq.w[l], &a[l], 4);
        m.st<V16aa>(outE + 0x00u, aq);                                             // STORE aq -> out[0..0xf]  (00dcf02d)
        // B's columns are read AFTER the aq store; out->a is reloaded (00dcf05d) BEFORE the b store (00dcf063).
        const V16aa Bc1 = m.ld<V16aa>(B + 0x60u);                                  // [B+0x60] (00dcf030) after aq
        const V16aa Bc0 = m.ld<V16aa>(B + 0x50u);                                  // [B+0x50] (00dcf034) after aq
        const V16aa Bc2 = m.ld<V16aa>(B + 0x70u);                                  // [B+0x70] (00dcf056) after aq
        const V16aa ra = m.ld<V16aa>(outE + 0x00u);                                // reload out->a (00dcf05d), after aq, pre-bq
        for (int l = 0; l < 4; ++l)                                                // B*(-pv): (ng.y*col1 + ng.x*col0) + ng.z*col2
            b[l] = aa_add(aa_add(aa_mul(ngy, la(Bc1, l)), aa_mul(ngx, la(Bc0, l))), aa_mul(ngz, la(Bc2, l)));
        V16aa bq;
        for (int l = 0; l < 4; ++l) memcpy(&bq.w[l], &b[l], 4);
        m.st<V16aa>(outE + 0x10u, bq);                                             // STORE bq -> out[0x10..0x1f]  (00dcf063)
        // A/B invI read AFTER the bq store — under aliasing A+0x30 == this (or a neighbor's) out[0], so Ai picks up aq.
        const V16aa Ai = m.ld<V16aa>(A + 0x30u);                                   // [A+0x30] (00dcf067) after bq
        const V16aa Bi = m.ld<V16aa>(B + 0x30u);                                   // [B+0x30] (00dcf077) after bq
        // mass-weighted squared sum over lanes 0..2: (a²·A.invI + b²·B.invI) per lane, horizontal sum s2+(s1+s0).
        float sq[3];
        for (int l = 0; l < 3; ++l) {
            const float ra2  = aa_mul(la(ra, l), la(ra, l));   // mulps xmm0,xmm0 (dest ra)
            const float ra2i = aa_mul(ra2, la(Ai, l));         // mulps xmm0,A.invI (dest ra²)
            const float b2   = aa_mul(b[l], b[l]);             // mulps xmm2,xmm1 (dest b)
            const float b2i  = aa_mul(b2, la(Bi, l));          // mulps xmm2,B.invI (dest b²)
            sq[l] = aa_add(ra2i, b2i);                         // addps xmm0,xmm2 (dest ra²·Ai)
        }
        const float sum = aa_add(sq[2], aa_add(sq[1], sq[0])); // addss sq[1]+sq[0], then addss sq[2]+that
        const float sumEps = rf(aa_x87add((double)sum, eps));                      // fadd eps (x87-exact)
        m.st<float>(outE + 0x0cu, rf(aa_x87div(1.0, (double)sumEps)));              // out->a.w = 1/(sum+eps) (fdivr, x87-exact)
        const float pfv = m.f32(fl + (uint32_t)(1 + 2 * i) * 4u);
        m.st<float>(outE + 0x1cu, rf(aa_x87mul((double)pfv, (double)m.f32(cfg + 0x8u))));        // out->b.w = fl[1+2i]*cfg[8] (x87 fmul: fld pfv, fmul [cfg+8])
        m.st<float>(outE + 0x20u, rf(aa_x87mul((double)m.f32(cfg + 0x4u), (double)m.f32(info + 0x8u))));  // cfg[4]*info[8] (x87 fmul: fld [cfg+4], fmul [info+8])
        m.st<float>(outE + 0x00u, rf((double)m.f32(outE + 0x00u) + eps));           // out[0] = RELOADED a.x + eps (fld [eax-0x30])
        m.st<uint8_t>(outE + 0x00u, 0x0eu);                                         // then low byte tag = 0x0e
    }
    m.st<uint32_t>(appOut, out + (uint32_t)count * 0x30u);           // *appOut advanced past written entries
}

}  // namespace fnvg::hand
