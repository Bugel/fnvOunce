// Guest-layout hand-port batch 34 (Claude's set) — x86-EXACT (option B): SSE dest-first NaN + 0xffc00000 default; x87
// larger-significand NaN (tie->dest) + 0xfff8...; minps/maxps keep the SOURCE operand on any NaN; an x87 fld/fstp
// passthrough quiets an sNaN via rf(); dead/masked lanes zero-init + lane loops unrolled; never-cache (re-read reloaded
// loop fields AND loop BOUNDS, AND fields the lifted reloads mid-sequence when a store could alias them); regs= ONLY when
// the lifted TAKES a param in a register; a dereferenced pointer ARG is a REGION r0xNN:kind + chain, never a bare `p`;
// CRT transcendentals -> host libm; fsubr/fdivr -> X87_SUB/DIV(mem,st) tie->mem; rcpps/rsqrt modeled EXACT. Ground truth
// = lifted + symx87 in guest_hand_batch34.md. g++ 14.2 x86-64 -O2 -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>
#include <string.h>

namespace fnvg::hand {

using fnvg::rf;

// x87 x86-exact binary op (larger significand of two NaNs, tie -> dest/left; one NaN -> it; invalid -> 0xfff8...).
static inline bool   b34_dnan(double d){ uint64_t u; memcpy(&u,&d,8); return (u & 0x7fffffffffffffffull) > 0x7ff0000000000000ull; }
static inline double b34_x87pick(double a, double b){
    uint64_t ba, bv; memcpy(&ba,&a,8); memcpy(&bv,&b,8);
    const bool na = b34_dnan(a), nb = b34_dnan(b);
    uint64_t w = (na && nb) ? (((bv & 0x000fffffffffffffull) > (ba & 0x000fffffffffffffull)) ? bv : ba)
                            : (na ? ba : bv);
    w |= 0x0008000000000000ull;
    double r; memcpy(&r,&w,8); return r;
}
static inline double b34_x87fix(double r){ if (b34_dnan(r)){ uint64_t w=0xfff8000000000000ull; double d; memcpy(&d,&w,8); return d; } return r; }
static inline double b34_x87mul(double a, double b){ return (b34_dnan(a)||b34_dnan(b)) ? b34_x87pick(a,b) : b34_x87fix(a*b); }
static inline double b34_x87add(double a, double b){ return (b34_dnan(a)||b34_dnan(b)) ? b34_x87pick(a,b) : b34_x87fix(a+b); }
static inline double b34_x87sub(double a, double b){ return (b34_dnan(a)||b34_dnan(b)) ? b34_x87pick(a,b) : b34_x87fix(a-b); }
static inline double b34_x87div(double a, double b){ return (b34_dnan(a)||b34_dnan(b)) ? b34_x87pick(a,b) : b34_x87fix(a/b); }
static inline int32_t b34_ftol(double x){ if (!(x >= -9223372036854775808.0 && x < 9223372036854775808.0)) return 0; return (int32_t)(int64_t)x; }
static inline int32_t b34_fistp_trunc(double x){ return (x >= -2147483648.0 && x < 2147483648.0) ? (int32_t)x : (int32_t)0x80000000; }
static inline int32_t b34_fistp_round(double x){ return (x >= -2147483648.0 && x < 2147483648.0) ? (int32_t)llrint(x) : (int32_t)0x80000000; }

// SSE lane op, x86-exact (dest(first) NaN quieted, else src NaN quieted, else op; invalid -> 0xffc00000). op 0=add,1=sub,2=mul,3=div.
static inline bool     b34_fnan(float f){ uint32_t u; memcpy(&u,&f,4); return (u & 0x7fffffffu) > 0x7f800000u; }
static inline uint32_t b34_sse(uint32_t da, uint32_t sb, int op){
    float a, b; memcpy(&a,&da,4); memcpy(&b,&sb,4);
    if (b34_fnan(a)) return da | 0x00400000u;
    if (b34_fnan(b)) return sb | 0x00400000u;
    const float r = (op == 0) ? (a + b) : (op == 1) ? (a - b) : (op == 2) ? (a * b) : (a / b);
    if (b34_fnan(r)) return 0xffc00000u;
    uint32_t rb; memcpy(&rb,&r,4); return rb;
}
static inline uint32_t b34_sse_add(uint32_t a, uint32_t b){ return b34_sse(a,b,0); }
static inline uint32_t b34_sse_sub(uint32_t a, uint32_t b){ return b34_sse(a,b,1); }
static inline uint32_t b34_sse_mul(uint32_t a, uint32_t b){ return b34_sse(a,b,2); }
static inline uint32_t b34_sse_div(uint32_t a, uint32_t b){ return b34_sse(a,b,3); }
static inline uint32_t b34_minps(uint32_t dst, uint32_t src){ float a,b; memcpy(&a,&dst,4); memcpy(&b,&src,4); return (a < b) ? dst : src; }
static inline uint32_t b34_maxps(uint32_t dst, uint32_t src){ float a,b; memcpy(&a,&dst,4); memcpy(&b,&src,4); return (a > b) ? dst : src; }
static inline uint32_t b34_rsqrt(uint32_t xb){ float x; memcpy(&x,&xb,4); const float r = 1.0f / sqrtf(x); uint32_t rb; memcpy(&rb,&r,4); return rb; }
static inline uint32_t b34_rcp(uint32_t sb){ float s; memcpy(&s,&sb,4); if (b34_fnan(s)) return sb | 0x00400000u; const float r = 1.0f / s; uint32_t rb; memcpy(&rb,&r,4); return rb; }
static inline double   b34_pf(uint32_t bits){ float f; memcpy(&f,&bits,4); return (double)f; }
// SQRTSS: NaN input -> quieted; strictly-negative -> indefinite 0xffc00000; -0.0 -> -0.0; else sqrtf.
static inline uint32_t b34_sqrtss(uint32_t xb){ float x; memcpy(&x,&xb,4); if (b34_fnan(x)) return xb | 0x00400000u; if (x < 0.0f) return 0xffc00000u; const float r = sqrtf(x); uint32_t rb; memcpy(&rb,&r,4); return rb; }

// @fnv 0x00d74c70 args=r0x10:f,f,r0x40:f  Hkgpconvexhull_ComputeValues_00d74c70(const __m128* input, float value, float* apMatrix) -> void. __cdecl. x87.
// Builds a 4x4 matrix. scalar = rf(value - 1.0) [x87 sub]; product[k] = SSE mul(scalar, input[k]); squared[k] = SSE mul(scalar, mul(input[k],
// input[k])). Diagonals [0]/[5]/[10] = rf((double)squared[k] + 1.0). Off-diagonals (x87 double mul, dest=first): [4]=[1]=input[0]*product[1];
// [8]=[2]=input[0]*product[2]; [9]=[6]=input[1]*product[2]; [12]=product[0]*input[3]; [13]=product[1]*input[3]; [14]=product[2]*input[3].
// [3]=[7]=[11]=0; [15]=1. product/squared use the ORIGINAL input (movaps before any store). The x87 part RE-READS input[0]/[1]/[3] fresh
// and reads apMatrix[4]/[8]/[9] back from memory for the [1]/[2]/[6] copies, in the lifted's exact store order -> faithful if apMatrix
// aliases input. HARNESS Q: __cdecl all-stack (input ptr @[ebp+8], value @[ebp+0xc], apMatrix ptr @[ebp+0x10]); input probe=64B (r0x10:f used,
// reads 0..0xf), apMatrix is a 64B/16-float out region (r0x40:f). No regs=. chain for input/apMatrix pointers.
void ComputeValues_00d74c70(fnvg::Mem m, fnvg::gaddr input, float value, fnvg::gaddr apMatrix) {
    const uint32_t in0=m.u32(input+0x0u), in1=m.u32(input+0x4u), in2=m.u32(input+0x8u), in3=m.u32(input+0xcu);  // original input (movaps)
    const float scalarF = rf(b34_x87sub((double)value, 1.0));                   // value - 1.0 (x87), stored float then splat
    uint32_t sb; memcpy(&sb, &scalarF, 4);
    const uint32_t product[4] = { b34_sse_mul(sb,in0), b34_sse_mul(sb,in1), b34_sse_mul(sb,in2), b34_sse_mul(sb,in3) };  // scalar*input
    const uint32_t squared[4] = { b34_sse_mul(sb,b34_sse_mul(in0,in0)), b34_sse_mul(sb,b34_sse_mul(in1,in1)),
                                  b34_sse_mul(sb,b34_sse_mul(in2,in2)), b34_sse_mul(sb,b34_sse_mul(in3,in3)) };          // scalar*input^2
    // x87 output sequence, EXACT lifted order; input fields re-read fresh, apMatrix copies read back from memory (aliasing-faithful).
    m.st<float>(apMatrix+0x00u, rf(b34_x87add(b34_pf(squared[0]), 1.0)));                               // [0]
    m.st<float>(apMatrix+0x10u, rf(b34_x87mul((double)m.f32(input+0x0u), b34_pf(product[1]))));         // [4] = input[0]*product[1]
    m.st<float>(apMatrix+0x20u, rf(b34_x87mul((double)m.f32(input+0x0u), b34_pf(product[2]))));         // [8] = input[0]*product[2]
    m.st<float>(apMatrix+0x30u, rf(b34_x87mul(b34_pf(product[0]), (double)m.f32(input+0xcu))));         // [12] = product[0]*input[3]
    m.st<float>(apMatrix+0x04u, m.f32(apMatrix+0x10u));                                                 // [1] = [4] (read-back)
    m.st<float>(apMatrix+0x14u, rf(b34_x87add(b34_pf(squared[1]), 1.0)));                               // [5]
    m.st<float>(apMatrix+0x24u, rf(b34_x87mul((double)m.f32(input+0x4u), b34_pf(product[2]))));         // [9] = input[1]*product[2]
    m.st<float>(apMatrix+0x34u, rf(b34_x87mul(b34_pf(product[1]), (double)m.f32(input+0xcu))));         // [13] = product[1]*input[3]
    m.st<float>(apMatrix+0x08u, m.f32(apMatrix+0x20u));                                                 // [2] = [8] (read-back)
    m.st<float>(apMatrix+0x18u, m.f32(apMatrix+0x24u));                                                 // [6] = [9] (read-back)
    m.st<float>(apMatrix+0x28u, rf(b34_x87add(b34_pf(squared[2]), 1.0)));                               // [10]
    m.st<float>(apMatrix+0x38u, rf(b34_x87mul(b34_pf(product[2]), (double)m.f32(input+0xcu))));         // [14] = product[2]*input[3]
    m.st<float>(apMatrix+0x0cu, 0.0f);                                                                  // [3]
    m.st<float>(apMatrix+0x1cu, 0.0f);                                                                  // [7]
    m.st<float>(apMatrix+0x2cu, 0.0f);                                                                  // [11]
    m.st<float>(apMatrix+0x3cu, 1.0f);                                                                  // [15]
}

// @fnv 0x00de94b0 args=r0x10:f,r0x10:f,r0x10:f,r0x4:f ret=x87 chain  hkVector4_GetPointSegmentSquaredDistance(a&, b&, c&, float* pfT) -> float(ST0). __cdecl. x87/SSE.
// d1 = b - a; vSeg = c - b. dot_vd1 = dot3(vSeg, d1); num = *0x10c7160[lane0] - dot_vd1; fLenSq = dot3(vSeg,vSeg); t = num / fLenSq (all SSE,
// dest-first). *pfT = t, then CLAMP (x87 fcom, ordered): if (t<0) *pfT=0; else if (t>1) *pfT=1 (NaN leaves t). v = clamped*vSeg + d1 (clamped
// splat read back from *pfT); return dot3(v,v). All dot3 = add_ss(l2, add_ss(l1,l0)). num/sub/div all dest=first. a/b/c read once into reg
// (d1/vSeg), not re-read; clamped taken from the local (== *pfT read-back, pfT is the only writer). HARNESS Q: __cdecl all-stack; a/b/c 16B
// (r0x10:f), pfT float* (probe said 64B, I used r0x4:f — only 1 float written+read). ret=x87. reads .rdata 16B const @0x10c7160 (lane0 used).
float GetPointSegmentSquaredDistance_00de94b0(fnvg::Mem m, fnvg::gaddr a, fnvg::gaddr b, fnvg::gaddr c, fnvg::gaddr pfT) {
    uint32_t d1[4], vSeg[4];
    for (uint32_t k=0;k<4u;++k){ d1[k]=b34_sse_sub(m.u32(b+k*4u), m.u32(a+k*4u)); vSeg[k]=b34_sse_sub(m.u32(c+k*4u), m.u32(b+k*4u)); }
    uint32_t vd1[4], vsq[4];
    for (uint32_t k=0;k<4u;++k){ vd1[k]=b34_sse_mul(vSeg[k], d1[k]); vsq[k]=b34_sse_mul(vSeg[k], vSeg[k]); }
    const uint32_t dot_vd1 = b34_sse_add(vd1[2], b34_sse_add(vd1[1], vd1[0]));
    const uint32_t num     = b34_sse_sub(m.u32(0x10c7160u), dot_vd1);                 // DAT - dot3(vSeg,d1)
    const uint32_t fLenSq  = b34_sse_add(vsq[2], b34_sse_add(vsq[1], vsq[0]));
    const uint32_t tb      = b34_sse_div(num, fLenSq);
    float t; memcpy(&t,&tb,4);
    float clamped = t;                                                               // x87 ordered clamp (NaN -> t)
    if (t < 0.0f) clamped = 0.0f;
    else if (t > 1.0f) clamped = 1.0f;
    m.st<float>(pfT + 0x0u, clamped);                                                // *pfT = clamped
    uint32_t cb; memcpy(&cb,&clamped,4);
    uint32_t v[4];
    for (uint32_t k=0;k<4u;++k) v[k]=b34_sse_add(b34_sse_mul(cb, vSeg[k]), d1[k]);    // clamped*vSeg + d1
    uint32_t vv[4];
    for (uint32_t k=0;k<4u;++k) vv[k]=b34_sse_mul(v[k], v[k]);
    const uint32_t res = b34_sse_add(vv[2], b34_sse_add(vv[1], vv[0]));              // dot3(v,v)
    float r; memcpy(&r,&res,4); return r;
}

// @fnv 0x00e21ed0 args=r0x10:f,r0x10:f ptrs=0x4 chain  SelectDominantVertex(const __m128* direction, __m128* output) -> void. __thiscall (self=ecx), ret 0x8.
// self->vertices@self+0x4 -> VertexTriple { first@0x8, second@0xc, third@0x10 } (ptrs to WeightedVertex, position@+0x10). Picks the vertex whose
// dot3(position, direction) is largest; writes its position to *output[0..2] and output[3] = selected | 0x3f000000.
//   scoreX = add_ss(l2, add_ss(l1, l0)) of mul(pos[k], dir[k]) (dest-first, pos first). selected:
//   if (sA > sB) selected = (sA > sC) ? 0 : 2; else selected = (sB > sC) ? 1 : 2;   -- all x87 fcompp ORDERED idioms -> plain C `>` (NaN -> else/2).
//   chosen = *(set + 0x8 + selected*4); *output = chosen->position (lanes 0-2); output[3] = selected|0x3f000000 (overwrites position.w).
// PURE: all reads precede the single *output write -> no aliasing. FAULT-FAITHFUL: the lifted does a full 16B movaps on EACH of the three
// positions (first@00e21ee5, second@00e21f04, third@00e21f21) BEFORE the first compare, so a bad vertex pointer faults even when that vertex
// is NOT selected -> m.touch each full 16-byte position up front, in order, before scoring (m.touch = volatile first/last-byte read that
// survives -O2; a plain unused lane-3 read gets elided and the fault disappears). [b34 bounce fix: e21ed0 skipped lane 3 / deferred reads ->
// 7 vectors where lifted faulted and native didn't.] HARNESS Q: 3-level chase self+0x4 -> VertexTriple(ptrs @0x8/0xc/0x10) ->
// WeightedVertex(position@0x10); ptrs=0x4 chain. direction/output 16B (r0x10:f; probe said 64B).
void SelectDominantVertex_00e21ed0(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr direction, fnvg::gaddr output) {
    const fnvg::gaddr set = m.u32(self + 0x4u);
    const uint32_t vd0=m.u32(direction+0x0u), vd1=m.u32(direction+0x4u), vd2=m.u32(direction+0x8u);
    const fnvg::gaddr vFirst=m.u32(set+0x8u), vSecond=m.u32(set+0xcu), vThird=m.u32(set+0x10u);
    m.touch(vFirst +0x10u, 16); m.touch(vSecond+0x10u, 16); m.touch(vThird +0x10u, 16);  // full-16B movaps fault fidelity, in order (lane 3 unused)
    auto score = [&](fnvg::gaddr vert) -> float {
        const uint32_t p0=b34_sse_mul(m.u32(vert+0x10u), vd0), p1=b34_sse_mul(m.u32(vert+0x14u), vd1), p2=b34_sse_mul(m.u32(vert+0x18u), vd2);
        const uint32_t s = b34_sse_add(p2, b34_sse_add(p1, p0));
        float f; memcpy(&f,&s,4); return f;
    };
    const float sA = score(vFirst), sB = score(vSecond), sC = score(vThird);
    uint32_t selected;
    if (sA > sB) selected = (sA > sC) ? 0u : 2u;      // x87 ordered: NaN -> else / 2
    else         selected = (sB > sC) ? 1u : 2u;
    const fnvg::gaddr chosen = m.u32(set + 0x8u + selected*4u);
    // Read the full 16B position into locals FIRST (one movaps @00e21fa2), THEN store — the position can OVERLAP output (e.g. pos lanes 2-3
    // alias output lanes 0-1); a lane-by-lane read/store would let output[0]'s write corrupt the later lane-2 read. [b34 aliasing fix.]
    const uint32_t c0=m.u32(chosen+0x10u), c1=m.u32(chosen+0x14u), c2=m.u32(chosen+0x18u), c3=m.u32(chosen+0x1cu);
    m.st<uint32_t>(output + 0x0u, c0);
    m.st<uint32_t>(output + 0x4u, c1);
    m.st<uint32_t>(output + 0x8u, c2);
    m.st<uint32_t>(output + 0xcu, c3);                       // movaps writes all 16B (incl position.w)
    m.st<uint32_t>(output + 0xcu, selected | 0x3f000000u);  // then mov overwrites +0xc with the index
}

// @fnv 0x00d6cd70 args=r0x10:f,r0x38:iiiiiiiiiiiipp,r0x20:f,r0x4:f chain  ComputeJacobianInverseEffectiveMass(const __m128& in, xf&, Jacobian409& out, float& outRecip) -> void. __cdecl. SSE.
// SAME computation as b33 d6cc80 (UpdateFields, PASSED), with __cdecl all-stack instead of LTCG regs. xf->first@+0x30, xf->second@+0x34 ->
// Body { inertia@0x30, basisX@0x50, basisY@0x60, basisZ@0x70 }. v = *in; vNeg = v XOR *0x10c44d0 (sign mask). out.first = v.x*P.basisX +
// v.y*P.basisY + v.z*P.basisZ; out.second = vNeg.x*Q.basisX + vNeg.y*Q.basisY + vNeg.z*Q.basisZ (dest-first add(add(mul(.y,bY),mul(.x,bX)),
// mul(.z,bZ))). invMass = rf(1.0 / (double)rf((double)dot3(contribP+contribQ) + *0x10c9300[f64 eps])); contribP=(out.first^2)*P.inertia,
// contribQ=(out.second^2)*Q.inertia. out+0xc = invMass; *outRecip = invMass. MEMORY ORDER (aliasing-faithful, matching d6cc80): P.basis read
// BEFORE out.first write; Q.basis AFTER; out.first RELOADED for contribP; P/Q.inertia read AFTER both out writes; contribQ uses the rowB register.
void ComputeJacobianInverseEffectiveMass_00d6cd70(fnvg::Mem m, fnvg::gaddr in, fnvg::gaddr xf, fnvg::gaddr out, fnvg::gaddr outRecip) {
    uint32_t v[4]; for (uint32_t k=0;k<4u;++k) v[k]=m.u32(in+k*4u);                   // *in
    const fnvg::gaddr Q = m.u32(xf+0x34u);   // xf.second
    const fnvg::gaddr P = m.u32(xf+0x30u);   // xf.first
    uint32_t neg[4]; for (uint32_t k=0;k<4u;++k) neg[k]=v[k]^m.u32(0x10c44d0u+k*4u);  // vNeg = v XOR mask
    uint32_t bYa[4],bXa[4],bZa[4];
    for (uint32_t k=0;k<4u;++k){ bYa[k]=m.u32(P+0x60u+k*4u); bXa[k]=m.u32(P+0x50u+k*4u); bZa[k]=m.u32(P+0x70u+k*4u); }  // P.basis BEFORE out.first write
    uint32_t rowA[4];
    for (uint32_t k=0;k<4u;++k)
        rowA[k]=b34_sse_add(b34_sse_add(b34_sse_mul(v[1],bYa[k]), b34_sse_mul(v[0],bXa[k])), b34_sse_mul(v[2],bZa[k]));
    for (uint32_t k=0;k<4u;++k) m.st<uint32_t>(out+0x00u+k*4u, rowA[k]);             // out.first
    uint32_t bYb[4],bXb[4],bZb[4];
    for (uint32_t k=0;k<4u;++k){ bYb[k]=m.u32(Q+0x60u+k*4u); bXb[k]=m.u32(Q+0x50u+k*4u); bZb[k]=m.u32(Q+0x70u+k*4u); }  // Q.basis AFTER out.first write
    uint32_t rowB[4];
    for (uint32_t k=0;k<4u;++k)
        rowB[k]=b34_sse_add(b34_sse_add(b34_sse_mul(neg[1],bYb[k]), b34_sse_mul(neg[0],bXb[k])), b34_sse_mul(neg[2],bZb[k]));
    uint32_t rowA_r[4]; for (uint32_t k=0;k<4u;++k) rowA_r[k]=m.u32(out+0x00u+k*4u);  // reload out.first
    for (uint32_t k=0;k<4u;++k) m.st<uint32_t>(out+0x10u+k*4u, rowB[k]);             // out.second
    uint32_t iiP[4]; for (uint32_t k=0;k<4u;++k) iiP[k]=m.u32(P+0x30u+k*4u);         // P.inertia AFTER out writes
    uint32_t contribP[4]; for (uint32_t k=0;k<4u;++k) contribP[k]=b34_sse_mul(b34_sse_mul(rowA_r[k],rowA_r[k]), iiP[k]);
    uint32_t iiQ[4]; for (uint32_t k=0;k<4u;++k) iiQ[k]=m.u32(Q+0x30u+k*4u);
    uint32_t contribQ[4]; for (uint32_t k=0;k<4u;++k) contribQ[k]=b34_sse_mul(b34_sse_mul(rowB[k],rowB[k]), iiQ[k]);  // rowB register
    uint32_t total[4]; for (uint32_t k=0;k<4u;++k) total[k]=b34_sse_add(contribP[k], contribQ[k]);
    const uint32_t sb = b34_sse_add(total[2], b34_sse_add(total[1], total[0]));
    float sum_f; memcpy(&sum_f,&sb,4);
    const float sumEps = rf(b34_x87add((double)sum_f, m.f64(0x10c9300u)));
    const float invMass = rf(1.0 / (double)sumEps);
    m.st<float>(out+0xcu, invMass);
    m.st<float>(outRecip+0x0u, invMass);
}

// @fnv 0x00d925b0 args=r0xc0:fiif,r0xc0:fiif  hkpSimpleContactConstraintAtomUtil_copyContents(dst, src) -> void. __cdecl. Pure BLOCK COPY (the
// hint types word 1 (+0x4 count u16 / +0x6 capacity u16) and word 2 (+0x8, striding u8 @+0xa) as INT so the oracle fills them small
// (in-bounds runs) instead of float-NaN-huge (always-fault); rest float, types otherwise irrelevant for a bit copy. 192B fits count<=4.
// movaps are raw 16B memcpy, NOT math -> bit-exact, no NaN quieting). No sub-pointer chase (all accesses are dst/src + offset). Steps:
//   dst[0x10..0x2f] = src[0x10..0x2f] (32B m_info, rep movsd 8 dwords); dst[0x4]=src[0x4] (u16 m_numContactPoints).
//   striding = src[0xa] (u8). dstCp=dst+0x30, srcCp=src+0x30 (each advance 0x20/iter). dstProps=dst+0x30+dst[0x6](u16)*32,
//   srcProps=src+0x30+src[0x6](u16)*32 (advance `striding` bytes/iter). count = src[0x4] (u16, RE-READ each iter).
//   for i in [0,count): copy 32B srcCp->dstCp; if (striding>>2 > 0) copy (striding>>2) dwords srcProps->dstProps; advance.
// HARNESS Q: __cdecl all-stack, no regs/chain. dst/src are 192B base structs (r0xc0:f), but the footprint is VARIABLE (contact points at
// +0x30+i*0x20, props at +0x30+cap*32) — a large src[0x4]/src[0x6]/src[0xa] runs OOB and faults BOTH sides (fine). Please keep the oracle's
// count/capacity/striding small enough to stay in-pool for the in-bounds cases, or size the region up. Types are irrelevant (bit-exact copy).
void copyContents_00d925b0(fnvg::Mem m, fnvg::gaddr dst, fnvg::gaddr src) {
    for (uint32_t k=0;k<8u;++k) m.st<uint32_t>(dst+0x10u+k*4u, m.u32(src+0x10u+k*4u));   // m_info (32B)
    m.st<uint16_t>(dst+0x4u, m.u16(src+0x4u));                                           // m_numContactPoints
    const uint32_t striding = m.u8(src+0xau);
    const int32_t  sw2 = (int32_t)striding >> 2;                                         // sar ebx,2 (dword count)
    const fnvg::gaddr dstCpBase = dst + 0x30u, srcCpBase = src + 0x30u;
    fnvg::gaddr dstProps = dst + 0x30u + (uint32_t)m.u16(dst+0x6u) * 32u;                // dst[0x6]/src[0x6] read once (not written)
    fnvg::gaddr srcProps = src + 0x30u + (uint32_t)m.u16(src+0x6u) * 32u;
    for (uint32_t i = 0; i < (uint32_t)m.u16(src+0x4u); ++i) {                           // count re-read each iter
        const fnvg::gaddr srcCp = srcCpBase + i*0x20u, dstCp = dstCpBase + i*0x20u;
        for (uint32_t k=0;k<8u;++k) m.st<uint32_t>(dstCp+k*4u, m.u32(srcCp+k*4u));       // contact point (32B)
        if (sw2 > 0) for (int32_t j=0;j<sw2;++j) m.st<uint32_t>(dstProps+(uint32_t)j*4u, m.u32(srcProps+(uint32_t)j*4u));  // props
        dstProps += striding; srcProps += striding;
    }
}

// @fnv 0x00db47a0 regs=ecx,eax,stack,stack,stack,stack,stack args=r0x10:f,r0x20:f,r0xc0:f,r0xc0:f,r0x10:f,r0x4:f,r0x4:f  Object_UpdateFields_00db47a0(self, apPair, apObjA, apObjB, apVec, apOutDot, apOutSum) -> void. __cdecl LTCG. x87/SSE.
// LTCG: self=ecx (self->a @self+0), apPair=eax (apPair->b @+0, apPair->d @+0x10); apObjA/apObjB/apVec/apOutDot/apOutSum on stack [ebp+8..0x18].
// crossA = cross(apPair->b, self->a); crossB = cross(apPair->d, self->a)  (B-lane-first muls; A.yzx/A.zxy shared). lenX = sqrtss(dot3(crossX,crossX)).
// first = apObjA->unkA0@+0xa0 * lenA; second = apObjB->unkA0@+0xa0 * lenB (x87 double mul, dest=unkA0 first). *apOutSum = first + second (x87 add,
// dest=first). *apOutDot = dot3(self->a, *apVec) (SSE). ALIASING: self->a RE-READ for the dot AFTER the *apOutSum write (lifted movaps [ecx] at
// 00db486a); apVec read after too. unkA0_A/B read before the *apOutSum write. cross/length use the EARLY self->a. HARNESS Q: LTCG regs=ecx,eax
// then 5 stack. apObjA/apObjB probe=64B but unkA0 is at +0xa0 (OUTSIDE 64B!) -> I used r0xc0:f (only +0xa0 read). self=16B, apPair=32B (b,d),
// apVec=16B, apOutDot/apOutSum=4B. No chain (all direct, no sub-pointers).
void Object_UpdateFields_00db47a0(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr apPair, fnvg::gaddr apObjA, fnvg::gaddr apObjB, fnvg::gaddr apVec, fnvg::gaddr apOutDot, fnvg::gaddr apOutSum) {
    uint32_t A[4], B[4], D[4];
    for (uint32_t k=0;k<4u;++k){ A[k]=m.u32(self+k*4u); B[k]=m.u32(apPair+k*4u); D[k]=m.u32(apPair+0x10u+k*4u); }  // self->a, apPair->b, apPair->d
    auto lenCrossBA = [&](const uint32_t bb[4], const uint32_t aa[4]) -> float {   // |cross(bb, aa)| (B-lane-first muls)
        const uint32_t c0=b34_sse_sub(b34_sse_mul(bb[1],aa[2]), b34_sse_mul(bb[2],aa[1]));
        const uint32_t c1=b34_sse_sub(b34_sse_mul(bb[2],aa[0]), b34_sse_mul(bb[0],aa[2]));
        const uint32_t c2=b34_sse_sub(b34_sse_mul(bb[0],aa[1]), b34_sse_mul(bb[1],aa[0]));
        const uint32_t dot=b34_sse_add(b34_sse_mul(c2,c2), b34_sse_add(b34_sse_mul(c1,c1), b34_sse_mul(c0,c0)));
        const uint32_t len=b34_sqrtss(dot); float f; memcpy(&f,&len,4); return f;
    };
    const float lenA = lenCrossBA(B, A), lenB = lenCrossBA(D, A);
    const float unkA = m.f32(apObjA+0xa0u), unkB = m.f32(apObjB+0xa0u);
    const float first  = rf(b34_x87mul((double)unkA, (double)lenA));
    const float second = rf(b34_x87mul((double)unkB, (double)lenB));
    m.st<float>(apOutSum, rf(b34_x87add((double)first, (double)second)));          // *apOutSum = first + second
    uint32_t A2[4], V[4];
    for (uint32_t k=0;k<4u;++k){ A2[k]=m.u32(self+k*4u); V[k]=m.u32(apVec+k*4u); }  // self->a RE-READ + *apVec, AFTER the *apOutSum write
    const uint32_t dot = b34_sse_add(b34_sse_mul(A2[2],V[2]), b34_sse_add(b34_sse_mul(A2[1],V[1]), b34_sse_mul(A2[0],V[0])));
    m.st<uint32_t>(apOutDot, dot);                                                 // *apOutDot = dot3(self->a, *apVec)
}

// @fnv 0x00ddcf60 args=r0x4:i,r0x10:f,r0x10:f,r0x180:f ret=int  Object_TestTriangleVertexProximity(out, apPointA, apPointB, apShape) -> out. __cdecl. SSE.
// near(v,q) = for lanes 0,1,2: abs(v[k]-q[k]) <= eps  (sub -> andps mask (abs) -> cmpleps eps -> movemask & 7 == 7). eps=*0x1017d00 (splat),
// mask=*0x1017d10 (16B abs mask). Shape vertices: A@apShape+0x20, B@+0x30, C@+0x40. group1 = near(A,qA)||near(B,qA)||near(C,qA) (qA=*apPointA);
// if (!group1) *out=0; else group2 = near(A,qB)||near(B,qB)||near(C,qB) (qB=*apPointB), *out = group2?1:0. return out.
// FAULT-CRITICAL: *apPointB is read ONLY if group1 passes (lifted reads [apPointB] at L_00ddcfd0 after the group1 branch) -> read qB
// CONDITIONALLY, inside the group1-true branch, else a bad apPointB faults when the exe wouldn't. vertices read once (all in apShape, no
// per-vertex fault; apShape not written). cmple is ORDERED -> C `<=` (NaN -> lane fails). lane 3 masked out (& 7), unused. HARNESS Q: __cdecl
// all-stack; out probe=16B (r0x4:i, 1 byte written+returned); apPointA/B 16B (probe 64B); apShape 384B (r0x180:f). reads .rdata @0x1017d00/0x1017d10.
fnvg::gaddr TestTriangleVertexProximity_00ddcf60(fnvg::Mem m, fnvg::gaddr out, fnvg::gaddr apPointA, fnvg::gaddr apPointB, fnvg::gaddr apShape) {
    const float eps = m.f32(0x01017d00u);
    uint32_t mask[4]; for (uint32_t k=0;k<4u;++k) mask[k]=m.u32(0x01017d10u+k*4u);
    uint32_t vA[4], vB[4], vC[4];
    for (uint32_t k=0;k<4u;++k){ vA[k]=m.u32(apShape+0x20u+k*4u); vB[k]=m.u32(apShape+0x30u+k*4u); vC[k]=m.u32(apShape+0x40u+k*4u); }
    auto near = [&](const uint32_t v[4], const uint32_t q[4]) -> bool {           // lanes 0,1,2: abs(v-q) <= eps
        for (uint32_t k=0;k<3u;++k){
            const uint32_t d = b34_sse_sub(v[k], q[k]) & mask[k];                 // sub (dest=v) then andps (abs)
            float df; memcpy(&df,&d,4);
            if (!(df <= eps)) return false;                                      // cmpleps: ordered, NaN -> fail
        }
        return true;
    };
    uint32_t qA[4]; for (uint32_t k=0;k<4u;++k) qA[k]=m.u32(apPointA+k*4u);       // *apPointA (always)
    bool v;
    if (!(near(vA,qA) || near(vB,qA) || near(vC,qA))) {                          // group1
        v = false;
    } else {
        uint32_t qB[4]; for (uint32_t k=0;k<4u;++k) qB[k]=m.u32(apPointB+k*4u);  // *apPointB — read ONLY after group1 passes
        v = near(vA,qB) || near(vB,qB) || near(vC,qB);                          // group2
    }
    m.st<uint8_t>(out, v ? 1u : 0u);
    return out;
}

// @fnv 0x00e10820 args=r0xe0:iiiiiiiiiiiipi,d,i chain ret=int  findChildNode(SearchContainer* currentNode, double sampleTime, int absoluteTimeIndex) -> SearchItem* (or 0). __cdecl. x87.
// (hint: currentNode is an args= REGION with per-word kinds — word 12 = +0x30 m_items ptr (p), word 13 = +0x34 count (i), rest i; ptrs= only shapes `self`. `d` = double-by-value stack arg.)
// currentNode: m_items@+0x30 (SearchItem*[]), m_uiItemCount@+0x34 (int). SearchItem: m_key@+0x40 (double), m_type@+0x54 (int), float data at
// it+absoluteTimeIndex*4. Binary search (if count>2): mid=(hi+lo)>>1 (arith sar); it=items[mid]; if (it->m_type==2) break; if (sampleTime <
// it->m_key) hi=mid else lo=mid; while (hi-lo>2). Then i=lo; if (i>=hi) return 0. Linear scan [i,hi): it=items[i]; if (it->m_type==2) continue;
// f=it[absoluteTimeIndex]; if ((double)f + it->m_key >= sampleTime){ if (sampleTime >= it->m_key) return it; break; }. return 0.
// ALL compares are x87 fcom ORDERED idioms -> plain C (`<`, `>=` false on NaN). PURE (no guest writes) -> no aliasing; m_items re-read for the
// scan (faithful). HARNESS Q: (1) sampleTime is a DOUBLE stack arg @[esp+0x8] (8 bytes) — I typed it `d`; confirm the token. (2) 3-level chase
// currentNode+0x30 -> SearchItem*[] (len = +0x34) -> SearchItem{key@0x40 f64, type@0x54 i, float@[absTimeIdx]}; ptrs=0x30 chain. (3) absoluteTimeIndex
// is a free int -> a large value reads OOB of SearchItem (fault both) — please keep it small. currentNode 224B (r0xe0).
fnvg::gaddr findChildNode_00e10820(fnvg::Mem m, fnvg::gaddr currentNode, double sampleTime, int32_t absoluteTimeIndex) {
    int32_t lo = 0;
    int32_t hi = (int32_t)m.u32(currentNode + 0x34u);                           // m_uiItemCount
    if (hi > 2) {
        const fnvg::gaddr items = m.u32(currentNode + 0x30u);                   // m_items
        do {
            const int32_t mid = ((int32_t)((uint32_t)hi + (uint32_t)lo)) >> 1;  // (hi+lo)>>1 (lea + sar)
            const fnvg::gaddr it = m.u32(items + (uint32_t)mid * 4u);           // items[mid]
            if ((int32_t)m.u32(it + 0x54u) == 2) break;                         // m_type == 2
            if (sampleTime < m.f64(it + 0x40u)) hi = mid; else lo = mid;        // ordered: NaN -> else/lo=mid
        } while (hi - lo > 2);
    }
    int32_t i = lo;
    if (i >= hi) return 0u;
    const fnvg::gaddr items2 = m.u32(currentNode + 0x30u);                      // m_items re-read for the scan
    fnvg::gaddr p = items2 + (uint32_t)i * 4u;                                  // &items[i]
    for (; i < hi; ++i, p += 4u) {
        const fnvg::gaddr it = m.u32(p);                                        // *p
        if ((int32_t)m.u32(it + 0x54u) == 2) continue;                          // m_type == 2
        const float f = m.f32(it + (uint32_t)absoluteTimeIndex * 4u);           // ((float*)it)[absoluteTimeIndex]
        if ((double)f + m.f64(it + 0x40u) >= sampleTime) {                      // f + m_key >= sampleTime (ordered)
            if (sampleTime >= m.f64(it + 0x40u)) return it;                     // sampleTime >= m_key -> return it
            break;                                                             // else -> return 0
        }
    }
    return 0u;
}

// @fnv 0x00c8d510 args=r0xd4:ffffffffffffffffffffffffffffffffffffffffffffffffffffy ret=int  BhkRigidBody::FromOldCinfo(const OldCinfo& src) -> self. __thiscall (self=ecx). ret 0x4. x87/SSE.
// (hint: word 52 = +0xd0 uses kind `y` = four small-value byte fields (motion/d1/d2/quality, 0..7 + compare immediates like 2); rest float. self write-only. no chain.)
// Big struct copy (operator=) with remapped offsets + 3 flag conversions. self WRITE-ONLY (never read); src = ptr to a 0xd4-byte OldCinfo.
// movaps blocks @0x30..0xa0 are RAW 16B copies (bit-exact). The @0xb0..0xd0 fields are fld/fstp FLOAT copies -> rf (quiets sNaN). Remap: src
// 0xbc..0xcc -> self 0xc0..0xd0 (shifted +4). Flags: motion=(u32)(i32)(i8)src[0xd0]; if(motion>=5u)-=2 else if(>=3u)-=1 (UNSIGNED); self[0xd4]=
// (u8)motion. self[0xd5] = (src[0xd1]==2)?1:0. self[0xd6]=src[0xd2]. quality=(i32)(i8)src[0xd3]; if(quality<3)[SIGNED]-=1; self[0xd7]=(u8)quality.
// PURE copy (self/src separate; no NaN math). HARNESS Q: __thiscall self=ecx (this region 224B from probe, write-only); src probe=4B (pointer
// slot) -> args=r0xd4:f (0xd4-byte OldCinfo region, no chain — m_pCollisionShape@0 is copied as a value, not deref'd). COVERAGE: motion/quality
// flag bytes @src+0xd0/0xd3 want small ints (0..6) to exercise the branches, and src[0xd1] should hit 2 sometimes — type-tune like d925b0 if needed.
fnvg::gaddr FromOldCinfo_00c8d510(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr src) {
    m.st<float>(self+0xbcu, 1.0f);                                   // m_fGravityFactor = 1.0 (fld1/fstp)
    m.st<uint32_t>(self+0x28u, 0u);                                  // unk28 = 0
    const uint32_t shape = m.u32(src+0x0u);                          // src.m_pCollisionShape
    m.st<uint32_t>(self+0x0u,  shape);                               // m_pCollisionShape
    m.st<uint32_t>(self+0x20u, shape);                               // m_shape2
    m.st<uint32_t>(self+0x24u, m.u32(src+0x24u));                    // m_uiCollisionFilterData
    m.st<uint8_t> (self+0x2cu, m.u8 (src+0x28u));                    // m_eCollisionResponse (byte)
    m.st<uint16_t>(self+0x2eu, m.u16(src+0x2au));                    // m_usProcessContactCallbackDelay (u16)
    static const uint32_t vecOff[8] = {0x30u,0x40u,0x50u,0x60u,0x70u,0x80u,0x90u,0xa0u};  // movaps raw 16B copies (same offset)
    for (uint32_t b=0;b<8u;++b) for (uint32_t k=0;k<4u;++k) m.st<uint32_t>(self+vecOff[b]+k*4u, m.u32(src+vecOff[b]+k*4u));
    m.st<float>(self+0xb0u, rf((double)m.f32(src+0xb0u)));           // fld/fstp float copies (quiet sNaN)
    m.st<float>(self+0xb4u, rf((double)m.f32(src+0xb4u)));
    m.st<float>(self+0xb8u, rf((double)m.f32(src+0xb8u)));
    m.st<float>(self+0xc0u, rf((double)m.f32(src+0xbcu)));           // remapped +4
    m.st<float>(self+0xc4u, rf((double)m.f32(src+0xc0u)));
    m.st<float>(self+0xc8u, rf((double)m.f32(src+0xc4u)));
    m.st<float>(self+0xccu, rf((double)m.f32(src+0xc8u)));
    m.st<float>(self+0xd0u, rf((double)m.f32(src+0xccu)));
    uint32_t motion = (uint32_t)(int32_t)(int8_t)m.u8(src+0xd0u);    // movsx; unsigned branches
    if (motion >= 5u) motion -= 2u; else if (motion >= 3u) motion -= 1u;
    m.st<uint8_t>(self+0xd4u, (uint8_t)motion);                      // m_bFlag
    m.st<uint8_t>(self+0xd5u, (m.u8(src+0xd1u) == 2u) ? 1u : 0u);    // m_bRigidBodyFlag = (src==2)
    m.st<uint8_t>(self+0xd6u, m.u8(src+0xd2u));                      // byte copy
    int32_t quality = (int32_t)(int8_t)m.u8(src+0xd3u);             // movsx; signed branch
    if (quality < 3) quality -= 1;                                   // jge skips dec
    m.st<uint8_t>(self+0xd7u, (uint8_t)quality);
    return self;
}

// @fnv 0x00cd5270 regs=edi,edx,ecx,stack args=r0x30:f,i,i,r0x10:ffii  _constructSchurMatrix(const Mat34& M, int q, int p, JacobiRot* S) -> void. __cdecl LTCG. x87.
// LTCG regs: M=edi, q=edx, p=ecx, S=stack. Mat34 row stride 16 (m[i][j] = M[i*16+j*4]); mpp=M[p*20], mqq=M[q*20], mpq=M[p*16+q*4]. JacobiRot:
// c@0, s@4, q@8, p@0xc. S->q=q, S->p=p written FIRST (before the mpq read; aliasing-order faithful). if (mpq != 0.0f) [C !=, NaN!=0 -> compute]:
//   theta = rf((dmpp-dmqq)/(dmpq+dmpq)); t2p1 = rf(theta^2 + *0x1012070[1.0]); rsq = rf(sqrt(t2p1)) [CRT host sqrt];
//   denom = (theta>=0) ? theta+rsq : theta-rsq (double, no intermediate rf); r = rf(1/denom); csq = rf(sqrt(1 + r^2)); c = rf(1/csq);
//   S->c = c; S->s = rf(c*r).  else: S->c=1.0, S->s=0.0. All x87 ops via b34_x87* (one rf per fstp); compares ordered -> plain C.
// HARNESS Q: LTCG regs=edi,edx,ecx,stack (M region 48B, q/p ints, S region 16B ffii). No chain (M/S are direct pointers). reads .rdata f64
// @0x1012070 (=1.0). COVERAGE: q,p must be 0..2 (p*20/q*20 within the 48B Mat34; >=3 reads OOB -> fault both), and ideally distinct.
void constructSchurMatrix_00cd5270(fnvg::Mem m, fnvg::gaddr M, int32_t q, int32_t p, fnvg::gaddr S) {
    m.st<uint32_t>(S + 0x8u, (uint32_t)q);                           // S->q (before mpq read)
    m.st<uint32_t>(S + 0xcu, (uint32_t)p);                           // S->p
    const float mpq = m.f32(M + (uint32_t)p*16u + (uint32_t)q*4u);   // M.m[p][q]
    if (mpq != 0.0f) {                                               // NaN != 0 -> compute
        const double dmpp = (double)m.f32(M + (uint32_t)p*20u);      // M.m[p][p]
        const double dmqq = (double)m.f32(M + (uint32_t)q*20u);      // M.m[q][q]
        const float theta = rf(b34_x87div(b34_x87sub(dmpp, dmqq), b34_x87add((double)mpq, (double)mpq)));
        const float t2p1  = rf(b34_x87add(b34_x87mul((double)theta, (double)theta), m.f64(0x1012070u)));
        const float rsq   = rf(sqrt((double)t2p1));                  // CRT host sqrt
        const double denom = (theta >= 0.0f) ? b34_x87add((double)theta, (double)rsq) : b34_x87sub((double)theta, (double)rsq);
        const float r     = rf(b34_x87div(1.0, denom));
        const float c2p1  = rf(b34_x87add(1.0, b34_x87mul((double)r, (double)r)));
        const float csq   = rf(sqrt((double)c2p1));
        const float c     = rf(b34_x87div(1.0, (double)csq));
        m.st<float>(S + 0x0u, c);                                    // S->c
        m.st<float>(S + 0x4u, rf(b34_x87mul((double)c, (double)r))); // S->s = c*r
    } else {
        m.st<float>(S + 0x0u, 1.0f);                                 // S->c = 1.0
        m.st<float>(S + 0x4u, 0.0f);                                 // S->s = 0.0
    }
}

// @fnv 0x00cd5400 regs=eax,esi,edx args=r0x30:f,r0x4:i,r0x4:i  _findLargestOffDiagEntry(hkMatrix3& M, int& p, int& q) -> void. __cdecl LTCG. x87.
// LTCG regs: M=eax, p=esi, q=edx. Finds the largest |off-diagonal entry| (i<j) and writes *p=i, *q=j. hkMatrix3 is COLUMN-major: M(i,j)=
// M[j*16 + i*4]. Off-diag entries in order: M(0,1)=M+0x10, M(0,2)=M+0x20, M(1,2)=M+0x24. maxVal=0; for each: v=rf(fabs((double)M(i,j)));
// if (v >= maxVal) [x87 fcomp ORDERED, test ah,0x41 -> update iff maxVal<=v ordered; NaN -> skip = plain C `>=`] { *p=i; maxVal=v; *q=j; }
// (store order p, maxVal, q — p==q aliasing -> final q). M read fresh each entry (faithful if *p/*q alias a later M entry). HARNESS Q: LTCG
// regs=eax,esi,edx (M 48B region, p/q = int& -> r0x4:i each). No chain (all direct pointers). No .rdata consts.
void findLargestOffDiagEntry_00cd5400(fnvg::Mem m, fnvg::gaddr M, fnvg::gaddr p, fnvg::gaddr q) {
    float maxVal = 0.0f;
    for (int32_t i = 0; i < 3; ++i) {
        for (int32_t j = 0; j < 3; ++j) {
            if (i < j) {
                const float v = rf(fabs((double)m.f32(M + (uint32_t)j*16u + (uint32_t)i*4u)));   // |M(i,j)|
                if (v >= maxVal) {                                  // x87 ordered: NaN -> skip
                    m.st<uint32_t>(p, (uint32_t)i);                 // *p = i
                    maxVal = v;
                    m.st<uint32_t>(q, (uint32_t)j);                 // *q = j
                }
            }
        }
    }
}

// @fnv 0x00a74cb0 args=i,r0x30:f,r0x30:f,r0x90:f  NiProcessorSpecificCode_TransformVectorsBasic(u16 ausCount, const NiPoint3* pkIn, NiPoint3* pkOut, const Matrix3* pkMatrix) -> void. __cdecl. x87.
// for i in [0, ausCount&0xffff): transform pkIn[i] by pkMatrix into pkOut[i] (NiPoint3 = 12B: x@0,y@4,z@8). Matrix row stride 12 (m[r][c]=
// pkMatrix[r*12+c*4]). Per output component r: out[r] = add(add(mul(m[r][0], in.x), mul(in.y, m[r][1])), mul(in.z, m[r][2])) (x87 double,
// dest-first, one rf at the fstp). pkMatrix FIXED (not advanced). ALIASING: in.x/y/z AND the matrix row are RE-READ for each of out.x/y/z, and
// out[r] is written before out[r+1]'s reads -> if pkOut aliases pkIn/matrix the write is seen. So computed+stored per row, re-reading each row.
// HARNESS Q: __cdecl all-stack; ausCount u16 (token `i`, masked &0xffff). pkIn/pkOut 48B = 4 NiPoint3 (r0x30:f); pkMatrix 144B (r0x90:f, reads
// 0..0x20). No chain. COVERAGE: ausCount must be 0..4 (pkIn[i]/pkOut[i] within the 48B regions; >4 reads/writes OOB -> fault both).
void TransformVectorsBasic_00a74cb0(fnvg::Mem m, uint32_t ausCount, fnvg::gaddr pkIn, fnvg::gaddr pkOut, fnvg::gaddr pkMatrix) {
    const uint32_t count = ausCount & 0xffffu;                       // movzx [ebp+0x8]
    for (uint32_t i = 0; i < count; ++i) {
        const fnvg::gaddr in = pkIn + i*0xcu, out = pkOut + i*0xcu;
        for (uint32_t r = 0; r < 3u; ++r) {                         // out.x, out.y, out.z — in + matrix row re-read each
            const uint32_t inx = m.u32(in+0x0u), iny = m.u32(in+0x4u), inz = m.u32(in+0x8u);
            const uint32_t m0 = m.u32(pkMatrix + r*0xcu + 0x0u), m1 = m.u32(pkMatrix + r*0xcu + 0x4u), m2 = m.u32(pkMatrix + r*0xcu + 0x8u);
            const float res = rf(b34_x87add(b34_x87add(b34_x87mul(b34_pf(m0), b34_pf(inx)), b34_x87mul(b34_pf(iny), b34_pf(m1))),
                                            b34_x87mul(b34_pf(inz), b34_pf(m2))));
            m.st<float>(out + r*4u, res);                          // out[r] (written before next row's reads)
        }
    }
}

// @fnv 0x00e29510 args=r0x20:f,r0xc0:f,r0x20:f  hkVector4_ComputeValues_00e29510(__m128* out, const __m128* aMatrix, const __m128* aVectors) -> void. __cdecl. SSE.
// Four mat-vec products from aVectors[0] (v0/w0 @aVec+0) and aVectors[1] (v2/w2 @aVec+0x10), with 12 matrix rows aMatrix[k]@aMatrix+k*0x10:
//   a = v0.y*M1 + v0.x*M0 + v0.z*M2 ; b = v2.y*M4 + v2.x*M3 + v2.z*M5 ; d = w0.y*M7 + w0.x*M6 + w0.z*M8 ; e = w2.y*M10 + w2.x*M9 + w2.z*M11
//   (dest-first add(add(mul(.y,mY),mul(.x,mX)),mul(.z,mZ)); .y/.x/.z are the shuffle/first operand). *out = b; out[0]=(*out re-read)+a [dest=b];
//   out[0x10]=e; out[0x10]=(re-read)+d [dest=e]. ALIASING-faithful: v0/v2 + M0..M5 read BEFORE the *out=b store; w0/w2 + M6..M11 RE-READ after it;
//   the two final adds re-read *out / out[0x10]. HARNESS Q: __cdecl all-stack; out 32B (r0x20:f), aVectors 32B (r0x20:f), aMatrix needs 0xc0
//   (12 __m128; probe said 64B — grown). No chain.
void ComputeValues_00e29510(fnvg::Mem m, fnvg::gaddr out, fnvg::gaddr aMatrix, fnvg::gaddr aVectors) {
    uint32_t v0[4], v2[4];
    for (uint32_t k=0;k<4u;++k){ v0[k]=m.u32(aVectors+0x0u+k*4u); v2[k]=m.u32(aVectors+0x10u+k*4u); }   // v0, v2 (before *out store)
    uint32_t a[4], b[4];
    for (uint32_t k=0;k<4u;++k){
        a[k]=b34_sse_add(b34_sse_add(b34_sse_mul(v0[1],m.u32(aMatrix+0x10u+k*4u)), b34_sse_mul(v0[0],m.u32(aMatrix+0x00u+k*4u))), b34_sse_mul(v0[2],m.u32(aMatrix+0x20u+k*4u)));
        b[k]=b34_sse_add(b34_sse_add(b34_sse_mul(v2[1],m.u32(aMatrix+0x40u+k*4u)), b34_sse_mul(v2[0],m.u32(aMatrix+0x30u+k*4u))), b34_sse_mul(v2[2],m.u32(aMatrix+0x50u+k*4u)));
    }
    for (uint32_t k=0;k<4u;++k) m.st<uint32_t>(out+0x0u+k*4u, b[k]);                                   // *out = b
    uint32_t w0[4], w2[4];
    for (uint32_t k=0;k<4u;++k){ w0[k]=m.u32(aVectors+0x0u+k*4u); w2[k]=m.u32(aVectors+0x10u+k*4u); }   // w0, w2 RE-READ (after *out=b)
    uint32_t d[4], e[4];
    for (uint32_t k=0;k<4u;++k){
        d[k]=b34_sse_add(b34_sse_add(b34_sse_mul(w0[1],m.u32(aMatrix+0x70u+k*4u)), b34_sse_mul(w0[0],m.u32(aMatrix+0x60u+k*4u))), b34_sse_mul(w0[2],m.u32(aMatrix+0x80u+k*4u)));
        e[k]=b34_sse_add(b34_sse_add(b34_sse_mul(w2[1],m.u32(aMatrix+0xa0u+k*4u)), b34_sse_mul(w2[0],m.u32(aMatrix+0x90u+k*4u))), b34_sse_mul(w2[2],m.u32(aMatrix+0xb0u+k*4u)));
    }
    for (uint32_t k=0;k<4u;++k) m.st<uint32_t>(out+0x0u+k*4u, b34_sse_add(m.u32(out+0x0u+k*4u), a[k]));   // out[0] = *out + a (dest=*out=b)
    for (uint32_t k=0;k<4u;++k) m.st<uint32_t>(out+0x10u+k*4u, e[k]);                                     // out[0x10] = e
    for (uint32_t k=0;k<4u;++k) m.st<uint32_t>(out+0x10u+k*4u, b34_sse_add(m.u32(out+0x10u+k*4u), d[k])); // out[0x10] += d (dest=e)
}

// @fnv 0x00e436b0 size=0x18 floats=0x8-0x10 args=f,i,r0x10:f,i ret=x87  AnalogDriverInput::GetOutput(hkReal dt, void* veh, const AnalogStatus* status, void* out) -> hkReal(ST0). __thiscall (self=ecx). ret 0x10. x87.
// self: m_fSlopeUp@0x8, m_fDeadZone@0xc, m_fSlopeDown@0x10. status->m_fPositionX@+0x8. dt/veh/out UNUSED. PURE (no writes).
//   x = rf((double)status[0x8]); fAbs = rf(fabs(x)); if (fAbs < slopeDown) return 0 [ordered <, NaN->continue].
//   sign = (x > 0.0f) ? 1.0 : *0x1012054[-1.0]  [ordered >, NaN->-1].
//   if (fAbs < slopeUp) [ordered <, NaN->else]: v = rf((fAbs-slopeDown)*deadzone); return rf(v*sign).
//   else: slopeDiff = up-down (dbl, NOT rf); changeY = rf(deadzone*slopeDiff); denom = (1-down)-slopeDiff (dbl);
//         secondSlope = rf((1-changeY)/denom); v = rf((fAbs-up)*secondSlope + changeY); return rf(v*sign).
// All x87 via b34_x87* (dest=first/left operand; per-fstp rf exactly where the lifted stores; the inner slopeDiff/denom/1-x intermediates stay
// double, no rf). Compares ordered -> plain C. HARNESS Q: __thiscall self=ecx (this 24B, floats @0x8/0xc/0x10 -> size=0x18 floats=0x8-0x10);
// args dt=f, veh=i (unused), status=r0x10:f (reads +0x8), out=i (unused). ret=x87. reads .rdata f32 @0x1012054 (=-1.0). No chain.
float GetOutput_00e436b0(fnvg::Mem m, fnvg::gaddr self, float dt, fnvg::gaddr veh, fnvg::gaddr status, fnvg::gaddr out) {
    (void)dt; (void)veh; (void)out;
    const float x = rf((double)m.f32(status + 0x8u));            // status->m_fPositionX (round-tripped)
    const float fAbs = rf(fabs((double)x));
    const float down = m.f32(self + 0x10u);                      // m_fSlopeDown
    if (fAbs < down) return 0.0f;                                // ordered <, NaN -> continue
    const float sign = (x > 0.0f) ? 1.0f : m.f32(0x1012054u);    // (x>0)?1:-1, NaN -> -1
    const float up = m.f32(self + 0x8u);                         // m_fSlopeUp
    const float deadzone = m.f32(self + 0xcu);                   // m_fDeadZone
    if (fAbs < up) {                                             // ordered <, NaN -> else (second slope)
        const float v = rf(b34_x87mul(b34_x87sub((double)fAbs, (double)down), (double)deadzone));
        return rf(b34_x87mul((double)v, (double)sign));
    }
    const double slopeDiff = b34_x87sub((double)up, (double)down);                               // up - down (not rf)
    const float  changeY   = rf(b34_x87mul((double)deadzone, slopeDiff));                        // deadzone * slopeDiff (rf)
    const double denom     = b34_x87sub(b34_x87sub(1.0, (double)down), slopeDiff);               // (1-down) - slopeDiff
    const float  secondSlope = rf(b34_x87div(b34_x87sub(1.0, (double)changeY), denom));          // (1-changeY)/denom (rf)
    const float  v = rf(b34_x87add(b34_x87mul(b34_x87sub((double)fAbs, (double)up), (double)secondSlope), (double)changeY));
    return rf(b34_x87mul((double)v, (double)sign));
}

// @fnv 0x00d431b0 size=0xb0 floats=0x0-0xa8 args=r0xb0:f ret=int  S_00d431b0::hkMotionState_ctor(const S_00d431b0& aOther) -> self. __thiscall (self=ecx). ret 0x4. x87.
// 176-byte copy ctor self<-aOther. rows[0..0x3f] = aOther (16 dwords, RAW movaps via a stack temp -> read-all-then-write, memmove-safe); blk
// [0x40..0x8f] = aOther (20 dwords RAW, rep movsd forward); [0x90..0x9c] = aOther (4 dwords RAW). [0xa0,0xa4,0xa8] = rf((double)aOther) (fld/fstp
// FLOAT -> quiets sNaN). [0xac,0xad,0xae] = aOther (3 bytes RAW). return self. NOTE the ONLY quieting fields are the 3 floats @0xa0-0xa8;
// everything else is a bit-exact raw copy (rows preserve sNaN). PURE except the write to self; read-all-then-write on rows handles self==aOther.
// HARNESS Q: __thiscall self=ecx -> this 176B shell (size=0xb0 floats=0x0-0xa8; self write-only so fill is moot). aOther = r0xb0:f (all float ->
// fld/fstp fields @0xa0-0xa8 get sNaN coverage; raw fields copy float bits fine). No chain, no .rdata consts.
fnvg::gaddr hkMotionState_ctor_00d431b0(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr aOther) {
    uint32_t rows[16];
    for (uint32_t k=0;k<16u;++k) rows[k]=m.u32(aOther+k*4u);                    // read all rows first (temp; memmove-safe)
    for (uint32_t k=0;k<16u;++k) m.st<uint32_t>(self+k*4u, rows[k]);            // rows[0..0x3f] raw
    for (uint32_t k=0;k<20u;++k) m.st<uint32_t>(self+0x40u+k*4u, m.u32(aOther+0x40u+k*4u));  // blk[0x40..0x8f] raw (rep movsd fwd)
    for (uint32_t k=0;k<4u;++k)  m.st<uint32_t>(self+0x90u+k*4u, m.u32(aOther+0x90u+k*4u));  // [0x90..0x9c] raw
    m.st<float>(self+0xa0u, rf((double)m.f32(aOther+0xa0u)));                    // fld/fstp float (quiet)
    m.st<float>(self+0xa4u, rf((double)m.f32(aOther+0xa4u)));
    m.st<float>(self+0xa8u, rf((double)m.f32(aOther+0xa8u)));
    m.st<uint8_t>(self+0xacu, m.u8(aOther+0xacu));                              // 3 bytes raw
    m.st<uint8_t>(self+0xadu, m.u8(aOther+0xadu));
    m.st<uint8_t>(self+0xaeu, m.u8(aOther+0xaeu));
    return self;
}

}  // namespace fnvg::hand
