// Guest-layout hand-port batch 37 (Claude's set) — x86-EXACT (option B): SSE dest-first NaN + 0xffc00000 default; x87
// larger-significand NaN (tie->dest) + 0xfff8...; minps/maxps keep the SOURCE on any NaN; fld/fstp passthrough quiets sNaN
// via rf(); dead/masked lanes zero-init; never-cache (re-read reloaded fields AND fields reloaded mid-sequence when a store
// could alias them; full-width movaps via m.touch); regs= only when the lifted TAKES a register; a dereferenced pointer ARG
// is a REGION r0xNN:kind + chain (never bare p); ptrs= shapes self only; `d`=double arg, `l`=lane-index(0..3), `y`=packed byte word;
// CRT transcendentals -> host libm; rcpps/rsqrt modeled EXACT (reference does too). Ground truth = guest_hand_batch37.md. g++ 14.2 x86-64 -O2.
#include "fnvg/guest.h"
#include <math.h>
#include <string.h>

namespace fnvg::hand {

using fnvg::rf;

static inline bool   b37_dnan(double d){ uint64_t u; memcpy(&u,&d,8); return (u & 0x7fffffffffffffffull) > 0x7ff0000000000000ull; }
static inline double b37_x87pick(double a, double b){
    uint64_t ba, bv; memcpy(&ba,&a,8); memcpy(&bv,&b,8);
    const bool na = b37_dnan(a), nb = b37_dnan(b);
    uint64_t w = (na && nb) ? (((bv & 0x000fffffffffffffull) > (ba & 0x000fffffffffffffull)) ? bv : ba) : (na ? ba : bv);
    w |= 0x0008000000000000ull; double r; memcpy(&r,&w,8); return r;
}
static inline double b37_x87fix(double r){ if (b37_dnan(r)){ uint64_t w=0xfff8000000000000ull; double d; memcpy(&d,&w,8); return d; } return r; }
static inline double b37_x87mul(double a, double b){ return (b37_dnan(a)||b37_dnan(b)) ? b37_x87pick(a,b) : b37_x87fix(a*b); }
static inline double b37_x87add(double a, double b){ return (b37_dnan(a)||b37_dnan(b)) ? b37_x87pick(a,b) : b37_x87fix(a+b); }
static inline double b37_x87sub(double a, double b){ return (b37_dnan(a)||b37_dnan(b)) ? b37_x87pick(a,b) : b37_x87fix(a-b); }
static inline double b37_x87div(double a, double b){ return (b37_dnan(a)||b37_dnan(b)) ? b37_x87pick(a,b) : b37_x87fix(a/b); }

static inline bool     b37_fnan(float f){ uint32_t u; memcpy(&u,&f,4); return (u & 0x7fffffffu) > 0x7f800000u; }
static inline uint32_t b37_sse(uint32_t da, uint32_t sb, int op){
    float a, b; memcpy(&a,&da,4); memcpy(&b,&sb,4);
    if (b37_fnan(a)) return da | 0x00400000u;
    if (b37_fnan(b)) return sb | 0x00400000u;
    const float r = (op == 0) ? (a + b) : (op == 1) ? (a - b) : (op == 2) ? (a * b) : (a / b);
    if (b37_fnan(r)) return 0xffc00000u;
    uint32_t rb; memcpy(&rb,&r,4); return rb;
}
static inline uint32_t b37_sse_add(uint32_t a, uint32_t b){ return b37_sse(a,b,0); }
static inline uint32_t b37_sse_sub(uint32_t a, uint32_t b){ return b37_sse(a,b,1); }
static inline uint32_t b37_sse_mul(uint32_t a, uint32_t b){ return b37_sse(a,b,2); }
static inline uint32_t b37_sse_div(uint32_t a, uint32_t b){ return b37_sse(a,b,3); }
static inline uint32_t b37_minps(uint32_t dst, uint32_t src){ float a,b; memcpy(&a,&dst,4); memcpy(&b,&src,4); return (a < b) ? dst : src; }
static inline uint32_t b37_maxps(uint32_t dst, uint32_t src){ float a,b; memcpy(&a,&dst,4); memcpy(&b,&src,4); return (a > b) ? dst : src; }
static inline uint32_t b37_rsqrt(uint32_t xb){ float x; memcpy(&x,&xb,4); if (b37_fnan(x)) return xb | 0x00400000u; const float r = 1.0f / sqrtf(x); uint32_t rb; memcpy(&rb,&r,4); return rb; }
static inline uint32_t b37_rcp(uint32_t sb){ float s; memcpy(&s,&sb,4); if (b37_fnan(s)) return sb | 0x00400000u; const float r = 1.0f / s; uint32_t rb; memcpy(&rb,&r,4); return rb; }
static inline uint32_t b37_sqrtss(uint32_t xb){ float x; memcpy(&x,&xb,4); if (b37_fnan(x)) return xb | 0x00400000u; if (x < 0.0f) return 0xffc00000u; const float r = sqrtf(x); uint32_t rb; memcpy(&rb,&r,4); return rb; }
static inline double   b37_pf(uint32_t bits){ float f; memcpy(&f,&bits,4); return (double)f; }
// bitwise lane select: (mask & value) | (~mask & old)  — andps/andnps/orps, no NaN quieting (pure bits).
static inline uint32_t b37_bsel(uint32_t mask, uint32_t value, uint32_t old){ return (mask & value) | (~mask & old); }

// @fnv 0x00cb2700 args=r0x40:f ret=void  PerpendicularVector::hkQuaternionf_setFlippedRotation(v). __thiscall. x87 + SSE.
// Builds a unit vector perpendicular to v by zeroing the largest-|component| axis. i0/i1/i2 = index permutation chosen by:
//   a=|v0|,b=|v1|,c=|v2| (x87 fabs, fld/fstp); if(b<a){a=b;i1=0;i0=1;} if(c<a){i2=i0;}  (ordered compares, NaN→skip).
//   w (local VecStorage) zeroed, w[i1]=v[i2], w[i2]=-v[i1] (fld/fstp quiets, fchs negates). t=|w|²(lanes0-2, addss z+(y+x)).
//   s = inverse_length(t): rest=rsqrtss(t); refine = C2*rest*(C1 - t*rest²), C1=3.0@0x1017718, C2=0.5@0x1016248; s=(t==0)?0:refine (cmpeqss/andnps).
//   m_result(self+0) = {s*w0, s*w1, s*w2, 0.0}.
// HARNESS Q: self = this (0x10, m_result@0 output, no inner ptrs). v = r0x40:f (reads v[0..2]).
void setFlippedRotation_00cb2700(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr v) {
    float vf[3]; { uint32_t b0=m.u32(v+0u),b1=m.u32(v+4u),b2=m.u32(v+8u); memcpy(&vf[0],&b0,4); memcpy(&vf[1],&b1,4); memcpy(&vf[2],&b2,4); }
    float a=(float)fabs((double)vf[0]), b=(float)fabs((double)vf[1]), c=(float)fabs((double)vf[2]);  // x87 fabs
    int i0=0, i1=1, i2=2;
    if (b < a) { a = b; i1 = 0; i0 = 1; }                                                 // b<a ordered (NaN→skip)
    if (c < a) { i2 = i0; }                                                               // c<a ordered
    uint32_t w[4] = {0u,0u,0u,0u};                                                        // VecStorage, zeroed
    { float f = fnvg::rf((double)vf[i2]);   memcpy(&w[i1], &f, 4); }                       // w[i1] = v[i2]
    { float f = fnvg::rf(-(double)vf[i1]);  memcpy(&w[i2], &f, 4); }                       // w[i2] = -v[i1] (fchs)
    const uint32_t t = b37_sse_add(b37_sse_mul(w[2],w[2]), b37_sse_add(b37_sse_mul(w[1],w[1]), b37_sse_mul(w[0],w[0])));  // |w|²
    const uint32_t rest = b37_rsqrt(t);                                                   // rsqrtss
    const uint32_t C1 = m.u32(0x1017718u), C2 = m.u32(0x1016248u);                         // 3.0, 0.5 (.rdata)
    const uint32_t tr2 = b37_sse_mul(b37_sse_mul(t,rest),rest);                            // t*rest²
    const uint32_t refine = b37_sse_mul(b37_sse_mul(C2,rest), b37_sse_sub(C1,tr2));        // C2*rest*(C1 - t*rest²)
    float tf; memcpy(&tf,&t,4);
    const uint32_t mask = (tf == 0.0f) ? 0xffffffffu : 0u;                                 // cmpeqss t,0 (NaN→0)
    const uint32_t s = (~mask) & refine;                                                  // andnps: t==0 → 0 else refine
    m.st<uint32_t>(self+0x0u, b37_sse_mul(s,w[0]));                                        // m_result = {s*w, 0}
    m.st<uint32_t>(self+0x4u, b37_sse_mul(s,w[1]));
    m.st<uint32_t>(self+0x8u, b37_sse_mul(s,w[2]));
    m.st<uint32_t>(self+0xcu, 0u);                                                        // r.w = 0.0
}

// @fnv 0x00dea980 args=r0x40:f,r0x40:f,r0x40:f ret=x87  hkGeometryProcessing_nearestDistanceBetweenLines(apFirst, apSecond, apThird) -> float(ST0). __cdecl. SSE + x87.
// v0/v1/v2 = *apFirst/*apSecond/*apThird. e10=v1-v0, e20=v2-v0, cross=cross(e10,e20), |cross|=sqrtss(dot3(cross²)).
// num = (float)( sqrt(3.0) * (|cross|+|cross|) ) [x87: host libm sqrt of double @0x1021928=3.0, then X87_MUL/X87_ADD].
// vDenom = |e20|² + |v1-v2|² + |v0-v1|² (hadd of {FS,ST,TF,0}, addss TF+(ST+FS)). If vDenom > FLT_EPSILON(@0x104da4c) return num/vDenom (divss) else 0.
//   Compare is x87 FCOM(EPS, vDenom)+test ah,0x5+jp → return 0 iff vDenom<=EPS OR unordered; ordered vDenom>EPS → divide.
// HARNESS Q: three 0x40 float regions (vectors). Lane3 of each is dead (dot3 uses 0-2) but m.touch'd for the movaps full-width.
float ProcessAndReturnValue_00dea980(fnvg::Mem m, fnvg::gaddr apFirst, fnvg::gaddr apSecond, fnvg::gaddr apThird) {
    m.touch(apFirst,16); m.touch(apSecond,16); m.touch(apThird,16);                      // 3 movaps (lane3 dead, full-width)
    const uint32_t a0=m.u32(apFirst+0u),a1=m.u32(apFirst+4u),a2=m.u32(apFirst+8u);        // v0
    const uint32_t b0=m.u32(apSecond+0u),b1=m.u32(apSecond+4u),b2=m.u32(apSecond+8u);     // v1
    const uint32_t c0=m.u32(apThird+0u),c1=m.u32(apThird+4u),c2=m.u32(apThird+8u);        // v2
    const uint32_t e10x=b37_sse_sub(b0,a0),e10y=b37_sse_sub(b1,a1),e10z=b37_sse_sub(b2,a2);  // e10=v1-v0
    const uint32_t e20x=b37_sse_sub(c0,a0),e20y=b37_sse_sub(c1,a1),e20z=b37_sse_sub(c2,a2);  // e20=v2-v0
    const uint32_t crx=b37_sse_sub(b37_sse_mul(e20z,e10y),b37_sse_mul(e20y,e10z));        // cross(e10,e20) lanes 0-2
    const uint32_t cry=b37_sse_sub(b37_sse_mul(e20x,e10z),b37_sse_mul(e20z,e10x));
    const uint32_t crz=b37_sse_sub(b37_sse_mul(e20y,e10x),b37_sse_mul(e20x,e10y));
    const uint32_t crLenSq=b37_sse_add(b37_sse_mul(crz,crz),b37_sse_add(b37_sse_mul(cry,cry),b37_sse_mul(crx,crx)));
    const uint32_t fCross=b37_sqrtss(crLenSq);                                            // |cross|
    auto stf=[](double d){ float f=fnvg::rf(d); uint32_t b; memcpy(&b,&f,4); return b; }; // x87 fstp→float
    const double dSqrt3=sqrt(m.f64(0x1021928u));                                          // host libm sqrt(3.0)
    const uint32_t fSqrt3=stf(dSqrt3);
    const uint32_t num=stf(b37_x87mul(b37_pf(fSqrt3), b37_x87add(b37_pf(fCross),b37_pf(fCross))));  // sqrt3 * (2|cross|)
    const uint32_t lenTF=b37_sse_add(b37_sse_mul(e20z,e20z),b37_sse_add(b37_sse_mul(e20y,e20y),b37_sse_mul(e20x,e20x)));  // |e20|²
    const uint32_t s0=b37_sse_sub(b0,c0),s1=b37_sse_sub(b1,c1),s2=b37_sse_sub(b2,c2);     // v1-v2
    const uint32_t lenST=b37_sse_add(b37_sse_mul(s2,s2),b37_sse_add(b37_sse_mul(s1,s1),b37_sse_mul(s0,s0)));  // |v1-v2|²
    const uint32_t u0=b37_sse_sub(a0,b0),u1=b37_sse_sub(a1,b1),u2=b37_sse_sub(a2,b2);     // v0-v1
    const uint32_t lenFS=b37_sse_add(b37_sse_mul(u2,u2),b37_sse_add(b37_sse_mul(u1,u1),b37_sse_mul(u0,u0)));  // |v0-v1|²
    const uint32_t vDenom=b37_sse_add(lenTF,b37_sse_add(lenST,lenFS));                    // hadd TF+(ST+FS)
    float vDenomF,epsF; const uint32_t epsB=m.u32(0x104da4cu); memcpy(&vDenomF,&vDenom,4); memcpy(&epsF,&epsB,4);
    if (vDenomF > epsF) {                                                                 // ordered > (NaN→false→return 0)
        const uint32_t res=b37_sse_div(num,vDenom); float r_; memcpy(&r_,&res,4); return r_;
    }
    return 0.0f;
}

// @fnv 0x00dea6b0 args=r0x10:f,r0x10:f,r0x10:f,r0x10:f,f ret=u8  hkGeometryProcessing_checkPointInsideTriangle(p, a, b, c, tol) -> bool. __cdecl. SSE + x87.
// n = cross(b-a, c-a). Three blocks: cr = cross(e0,e1); if (dot3(cr,n) < tol) return false. Blocks use (e0,e1) = (a-p,b-p),(b-p,c-p),(c-p,a-p). Else return true.
//   Each guard is `dot3 < tol` ORDERED (NaN→not <→continue); block 1 uses FCOM(tol,dot3)+test ah,0x41+jne, blocks 2/3 FCOM(dot3,tol)+test ah,0x5+jnp — both decode identically.
// HARNESS Q: four 0x10 hkVector4 regions (p,a,b,c) + float tol. Lane3 dead (cross/dot3 use 0-2) but m.touch'd for movaps.
uint8_t checkPointInsideTriangle_00dea6b0(fnvg::Mem m, fnvg::gaddr p, fnvg::gaddr a, fnvg::gaddr b, fnvg::gaddr c, float tol) {
    m.touch(a,16); m.touch(b,16); m.touch(c,16); m.touch(p,16);
    const uint32_t a0=m.u32(a+0u),a1=m.u32(a+4u),a2=m.u32(a+8u);
    const uint32_t b0=m.u32(b+0u),b1=m.u32(b+4u),b2=m.u32(b+8u);
    const uint32_t c0=m.u32(c+0u),c1=m.u32(c+4u),c2=m.u32(c+8u);
    const uint32_t p0=m.u32(p+0u),p1=m.u32(p+4u),p2=m.u32(p+8u);
    const uint32_t abx=b37_sse_sub(b0,a0),aby=b37_sse_sub(b1,a1),abz=b37_sse_sub(b2,a2);   // ab=b-a
    const uint32_t acx=b37_sse_sub(c0,a0),acy=b37_sse_sub(c1,a1),acz=b37_sse_sub(c2,a2);   // ac=c-a
    const uint32_t nx=b37_sse_sub(b37_sse_mul(acz,aby),b37_sse_mul(acy,abz));              // n=cross(ab,ac)
    const uint32_t ny=b37_sse_sub(b37_sse_mul(acx,abz),b37_sse_mul(acz,abx));
    const uint32_t nz=b37_sse_sub(b37_sse_mul(acy,abx),b37_sse_mul(acx,aby));
    const uint32_t apx=b37_sse_sub(a0,p0),apy=b37_sse_sub(a1,p1),apz=b37_sse_sub(a2,p2);   // a-p
    const uint32_t bpx=b37_sse_sub(b0,p0),bpy=b37_sse_sub(b1,p1),bpz=b37_sse_sub(b2,p2);   // b-p
    const uint32_t cpx=b37_sse_sub(c0,p0),cpy=b37_sse_sub(c1,p1),cpz=b37_sse_sub(c2,p2);   // c-p
    auto blk=[&](uint32_t e0x,uint32_t e0y,uint32_t e0z,uint32_t e1x,uint32_t e1y,uint32_t e1z){
        const uint32_t crx=b37_sse_sub(b37_sse_mul(e1z,e0y),b37_sse_mul(e1y,e0z));         // cr=cross(e0,e1)
        const uint32_t cry=b37_sse_sub(b37_sse_mul(e1x,e0z),b37_sse_mul(e1z,e0x));
        const uint32_t crz=b37_sse_sub(b37_sse_mul(e1y,e0x),b37_sse_mul(e1x,e0y));
        const uint32_t d=b37_sse_add(b37_sse_mul(crz,nz),b37_sse_add(b37_sse_mul(cry,ny),b37_sse_mul(crx,nx)));  // dot3(cr,n)
        float df; memcpy(&df,&d,4); return df;
    };
    if (blk(apx,apy,apz, bpx,bpy,bpz) < tol) return (uint8_t)0;                            // e0=a-p, e1=b-p
    if (blk(bpx,bpy,bpz, cpx,cpy,cpz) < tol) return (uint8_t)0;                            // e0=b-p, e1=c-p
    if (blk(cpx,cpy,cpz, apx,apy,apz) < tol) return (uint8_t)0;                            // e0=c-p, e1=a-p
    return (uint8_t)1;
}

// @fnv 0x00dea810 args=r0x8:pi,r0x10:f,r0x10:f chain ret=void  hkVector4_FindSupportingVertex(rotatedVertices, direction, out). __cdecl. SSE + x87.
// rotatedVertices = {m_data@0 (ptr → count sets of 3 transposed-point vectors, 0x30 each), m_iElementCount@4}. direction broadcast to dirX/Y/Z.
// Per set: dot[0..3] = dirX*X + dirY*Y + dirZ*Z (4 points). mask = cmpltps(bestDot, dot) (ordered <, NaN→0). bestDot/bestIdx = bsel(mask,...); curIdx += {4,4,4,4}@0x10d0fa0.
//   Init: bestDot={DAT@0x104e148}×4, curIdx=[0x10d9fe0], bestIdx=0. Reduce 4 lanes via 3 x87 FCOM(test ah,5) argmax; winIdx=(int)bestIdx[argmax] (__ftol trunc).
//   out = {vertex.xyz @ m_data[winIdx/4].m_kVertices[0/1/2][winIdx%4], bits(winIdx | 0x3f000000)}.
// HARNESS Q: arg0 = r0x8 {m_data(p@0, chained to the sets), count(i@4)}; direction/out = r0x10:f. bestDot/bestIdx select is pure-bitwise (b37_bsel, no NaN quieting); cmpltps ordered.
void FindSupportingVertex_00dea810(fnvg::Mem m, fnvg::gaddr rv, fnvg::gaddr direction, fnvg::gaddr out) {
    const fnvg::gaddr mdata = m.u32(rv + 0u);                                          // rotatedVertices.m_data
    const int32_t count = (int32_t)m.u32(rv + 4u);                                     // m_iElementCount
    m.touch(direction, 16);
    const uint32_t dirX=m.u32(direction+0u), dirY=m.u32(direction+4u), dirZ=m.u32(direction+8u);  // broadcasts
    const uint32_t DAT=m.u32(0x104e148u);
    uint32_t bd0=DAT,bd1=DAT,bd2=DAT,bd3=DAT;                                          // vBestDot
    uint32_t bi0=0u,bi1=0u,bi2=0u,bi3=0u;                                              // vBestIndices
    uint32_t ci0=m.u32(0x10d9fe0u),ci1=m.u32(0x10d9fe4u),ci2=m.u32(0x10d9fe8u),ci3=m.u32(0x10d9fecu);  // vCurIndices
    const uint32_t inc0=m.u32(0x10d0fa0u),inc1=m.u32(0x10d0fa4u),inc2=m.u32(0x10d0fa8u),inc3=m.u32(0x10d0facu);
    auto upd=[&](uint32_t X,uint32_t Y,uint32_t Z,uint32_t inc,uint32_t& bd,uint32_t& bi,uint32_t& ci){
        const uint32_t dot=b37_sse_add(b37_sse_add(b37_sse_mul(Y,dirY),b37_sse_mul(dirX,X)),b37_sse_mul(Z,dirZ));
        float bdf,dotf; memcpy(&bdf,&bd,4); memcpy(&dotf,&dot,4);
        const uint32_t mask=(bdf<dotf)?0xffffffffu:0u;                                 // cmpltps(bestDot, dot)
        bd=b37_bsel(mask,dot,bd); bi=b37_bsel(mask,ci,bi); ci=b37_sse_add(ci,inc);     // select (bi uses pre-increment ci)
    };
    uint32_t ec=(uint32_t)count; ec+=ec; ec+=ec;                                       // n4 = count*4 (32-bit wrap: add ecx,ecx twice)
    if ((int32_t)ec > 0) {                                                             // test ecx,ecx; jle skip (SIGNED on wrapped n4)
        const uint32_t iters=((ec - 1u) >> 2) + 1u;                                    // dec; shr 2; inc
        for (uint32_t it=0; it<iters; ++it) {
            const fnvg::gaddr set=mdata + it*0x30u;
            m.touch(set+0x00u,16); m.touch(set+0x10u,16); m.touch(set+0x20u,16);       // m_kVertices[0/1/2] movaps
            upd(m.u32(set+0x00u),m.u32(set+0x10u),m.u32(set+0x20u),inc0, bd0,bi0,ci0);
            upd(m.u32(set+0x04u),m.u32(set+0x14u),m.u32(set+0x24u),inc1, bd1,bi1,ci1);
            upd(m.u32(set+0x08u),m.u32(set+0x18u),m.u32(set+0x28u),inc2, bd2,bi2,ci2);
            upd(m.u32(set+0x0cu),m.u32(set+0x1cu),m.u32(set+0x2cu),inc3, bd3,bi3,ci3);
        }
    }
    float bdf[4]; memcpy(&bdf[0],&bd0,4); memcpy(&bdf[1],&bd1,4); memcpy(&bdf[2],&bd2,4); memcpy(&bdf[3],&bd3,4);
    const uint32_t biB[4]={bi0,bi1,bi2,bi3};
    const int idxA = (bdf[1] < bdf[0]) ? 0 : 1;                                        // argmax(0,1): FCOM(y,x) (NaN/tie→1)
    const int idxB = (bdf[3] < bdf[2]) ? 2 : 3;                                        // argmax(2,3): FCOM(w,z)
    const int argmax = (bdf[idxB] < bdf[idxA]) ? idxA : idxB;                          // FCOM(bestDot[B], bestDot[A])
    float winF; memcpy(&winF,&biB[argmax],4);
    const int32_t winIdx=(int32_t)winF;                                               // __ftol truncate
    const fnvg::gaddr vset = mdata + ((uint32_t)winIdx >> 2)*0x30u;                    // set = m_data[winIdx/4]
    const uint32_t lane = (uint32_t)winIdx & 3u;                                       // winIdx % 4
    const uint32_t vx=m.u32(vset+lane*4u+0x00u), vy=m.u32(vset+lane*4u+0x10u), vz=m.u32(vset+lane*4u+0x20u);
    m.st<uint32_t>(out+0x0u,vx); m.st<uint32_t>(out+0x4u,vy); m.st<uint32_t>(out+0x8u,vz);
    m.st<uint32_t>(out+0xcu,(uint32_t)winIdx | 0x3f000000u);                           // w = index bits | 0.5f
}

// @fnv 0x00dea450 args=r0x10:f,r0x10:f,r0x10:f,r0x10:f,r0x40:f,r0x40:f ret=x87  hkVector4_GetClosestSegmentParameters(firstStart, firstEnd, secondStart, secondEnd, firstParam*, secondParam*) -> float(ST0). __cdecl. SSE + x87.
// fd=fE-fS, sep=sS-fS, sd=sE-sS. SSE dot3s (z+(y+x)): crossDot=sd·fd, firstOff=sep·fd, secondOff=sd·sep, firstSq=|fd|², secondSq=|sd|².
// x87: det = X87_SUB(X87_MUL(fSq,sSq), X87_MUL(cD,cD)); mag=(float)fabs((double)det_f). If !(mag>EPS@0x104da4c) [NaN→degenerate]: *first=*second=0, return (float)@0x104da48.
// Else: num=X87_SUB(X87_MUL(fSq,secondOff), X87_MUL(cD,firstOff)); param=X87_DIV(-num_f, det_f); *second = clamp(param,0,1).
//   point = secondStart + *second·sd. firstParamRaw = CONST@0x10c7160 - dot3((fS-point)·fd)/firstSq. *first = clamp(firstParamRaw,0,1).
//   return sqrtss(|(fS + *first·fd) - point|²). clamp(x)=(x<0)?0:((x>1)?1:x) ordered (NaN→x), decoded from the x87 fcom/fcomp guards.
// HARNESS Q: four 0x10 hkVector4 regions + two 0x40 float* output regions. ret=x87 (float). Lane3 dead; m.touch for movaps.
float GetClosestSegmentParameters_00dea450(fnvg::Mem m, fnvg::gaddr aS, fnvg::gaddr aE, fnvg::gaddr bS, fnvg::gaddr bE, fnvg::gaddr outFirst, fnvg::gaddr outSecond) {
    m.touch(aS,16); m.touch(aE,16); m.touch(bS,16); m.touch(bE,16);
    const uint32_t asx=m.u32(aS+0u),asy=m.u32(aS+4u),asz=m.u32(aS+8u);                  // firstStart
    const uint32_t aex=m.u32(aE+0u),aey=m.u32(aE+4u),aez=m.u32(aE+8u);                  // firstEnd
    const uint32_t bsx=m.u32(bS+0u),bsy=m.u32(bS+4u),bsz=m.u32(bS+8u);                  // secondStart
    const uint32_t bex=m.u32(bE+0u),bey=m.u32(bE+4u),bez=m.u32(bE+8u);                  // secondEnd
    const uint32_t fdx=b37_sse_sub(aex,asx),fdy=b37_sse_sub(aey,asy),fdz=b37_sse_sub(aez,asz);   // fd = fE-fS
    const uint32_t spx=b37_sse_sub(bsx,asx),spy=b37_sse_sub(bsy,asy),spz=b37_sse_sub(bsz,asz);   // sep = sS-fS
    const uint32_t sdx=b37_sse_sub(bex,bsx),sdy=b37_sse_sub(bey,bsy),sdz=b37_sse_sub(bez,bsz);   // sd = sE-sS
    auto dot3=[](uint32_t x,uint32_t y,uint32_t z){ return b37_sse_add(z,b37_sse_add(y,x)); };    // z+(y+x)
    const uint32_t cD =dot3(b37_sse_mul(sdx,fdx),b37_sse_mul(sdy,fdy),b37_sse_mul(sdz,fdz));      // sd·fd
    const uint32_t fOff=dot3(b37_sse_mul(spx,fdx),b37_sse_mul(spy,fdy),b37_sse_mul(spz,fdz));     // sep·fd
    const uint32_t sOff=dot3(b37_sse_mul(sdx,spx),b37_sse_mul(sdy,spy),b37_sse_mul(sdz,spz));     // sd·sep
    const uint32_t fSq =dot3(b37_sse_mul(fdx,fdx),b37_sse_mul(fdy,fdy),b37_sse_mul(fdz,fdz));     // |fd|²
    const uint32_t sSq =dot3(b37_sse_mul(sdx,sdx),b37_sse_mul(sdy,sdy),b37_sse_mul(sdz,sdz));     // |sd|²
    auto stf=[](double d){ float f=fnvg::rf(d); uint32_t b; memcpy(&b,&f,4); return b; };
    const uint32_t det=stf(b37_x87sub(b37_x87mul(b37_pf(fSq),b37_pf(sSq)), b37_x87mul(b37_pf(cD),b37_pf(cD))));  // determinant
    const uint32_t mag=stf(fabs(b37_pf(det)));
    float magf,epsf; const uint32_t epsB=m.u32(0x104da4cu); memcpy(&magf,&mag,4); memcpy(&epsf,&epsB,4);
    if (!(magf > epsf)) {                                                              // degenerate (incl NaN)
        m.st<uint32_t>(outFirst,0u); m.st<uint32_t>(outSecond,0u);
        float r; uint32_t rb=m.u32(0x104da48u); memcpy(&r,&rb,4); return r;
    }
    const uint32_t num=stf(b37_x87sub(b37_x87mul(b37_pf(fSq),b37_pf(sOff)), b37_x87mul(b37_pf(cD),b37_pf(fOff))));
    const uint32_t paramB=stf(b37_x87div(-b37_pf(num), b37_pf(det)));                  // -num / det
    auto clamp=[](uint32_t xb)->uint32_t{ float x; memcpy(&x,&xb,4);
        if (x < 0.0f){ float z=0.0f; uint32_t b; memcpy(&b,&z,4); return b; }
        if (x > 1.0f){ float o=1.0f; uint32_t b; memcpy(&b,&o,4); return b; } return xb; };
    const uint32_t secondV=clamp(paramB);
    m.st<uint32_t>(outSecond, secondV);
    const uint32_t px=b37_sse_add(b37_sse_mul(secondV,sdx),bsx), py=b37_sse_add(b37_sse_mul(secondV,sdy),bsy), pz=b37_sse_add(b37_sse_mul(secondV,sdz),bsz);  // point = sS + secondV·sd
    const uint32_t dsub=dot3(b37_sse_mul(b37_sse_sub(asx,px),fdx),b37_sse_mul(b37_sse_sub(asy,py),fdy),b37_sse_mul(b37_sse_sub(asz,pz),fdz));  // (fS-point)·fd
    const uint32_t CONST=m.u32(0x10c7160u);
    const uint32_t firstRaw=b37_sse_sub(CONST, b37_sse_div(dsub, fSq));                // CONST - (fS-point)·fd / |fd|²
    const uint32_t firstV=clamp(firstRaw);
    m.st<uint32_t>(outFirst, firstV);
    const uint32_t qx=b37_sse_add(b37_sse_mul(firstV,fdx),asx), qy=b37_sse_add(b37_sse_mul(firstV,fdy),asy), qz=b37_sse_add(b37_sse_mul(firstV,fdz),asz);  // pointOnFirst = fS + firstV·fd
    const uint32_t ddx=b37_sse_sub(qx,px),ddy=b37_sse_sub(qy,py),ddz=b37_sse_sub(qz,pz);
    const uint32_t distSq=dot3(b37_sse_mul(ddx,ddx),b37_sse_mul(ddy,ddy),b37_sse_mul(ddz,ddz));
    float r; const uint32_t d=b37_sqrtss(distSq); memcpy(&r,&d,4); return r;            // distance
}

// @fnv 0x00de9bd0 args=r0x40:f,r0x20:f,f ret=int  Runtime_FindTriangleEdgeSignChanges(d, apEdges, orientation) -> int(mask). __cdecl. x87.
// For each edge (prev→i) in {(2,0),(0,1),(1,2)}: if (d[prev] != d[i] && d[prev]*d[i] <= 0) { mask |= 1<<prev; t[prev] = clamp(d[prev]/(d[prev]-d[i]), 0,1); }
//   != via fucompp (NaN→true, -0==+0→false); product<=0 ordered (NaN→false); product order per lifted: e2=d2*d0, e0=d0*d1, e1=d2*d1 (reversed). All x87 → b37_x87mul/sub/div.
// switch(mask): 6→edges(1,2) side=d2; 5→edges(2,0) side=d0; 3→edges(0,1) side=d1; apEdges[0]=(iFirst,tFirst) apEdges[1]=(iSecond,tSecond); if (side*orientation < 0 ordered) swap. return mask. else (0/1/2/4/7) → return 0, apEdges untouched.
// HARNESS Q: d = r0x40:f (reads d[0..2]), apEdges = r0x20:f output (two 8-byte {int index, float t} edges), orientation = f. ret=int.
int32_t FindTriangleEdgeSignChanges_00de9bd0(fnvg::Mem m, fnvg::gaddr d, fnvg::gaddr apEdges, float orientation) {
    const uint32_t d0=m.u32(d+0u), d1=m.u32(d+4u), d2=m.u32(d+8u);
    float df0,df1,df2; memcpy(&df0,&d0,4); memcpy(&df1,&d1,4); memcpy(&df2,&d2,4);
    auto clampf=[](double rd)->uint32_t{                                               // (float)clamp(ratio,0,1)
        float rf=fnvg::rf(rd);                                                         // fstp ratio→float
        float res = (rf < 0.0f) ? 0.0f : ((rf > 1.0f) ? 1.0f : rf);                    // ordered clamp (NaN→rf)
        uint32_t b; memcpy(&b,&res,4); return b;
    };
    auto chk=[&](float dp, float di, float pfa, float pfb)->bool{                       // d[prev]!=d[i] && pfa*pfb <= 0
        if (dp == di) return false;                                                    // != (NaN→dp==di false→continue; -0==+0→skip)
        return (b37_x87mul((double)pfa,(double)pfb) <= 0.0);                            // product<=0 ordered (NaN→false)
    };
    int32_t mask=0; uint32_t t0=0u,t1=0u,t2=0u;
    if (chk(df2,df0, df2,df0)) { mask|=4; t2=clampf(b37_x87div((double)df2, b37_x87sub((double)df2,(double)df0))); }  // edge 2: prev=2,i=0
    if (chk(df0,df1, df0,df1)) { mask|=1; t0=clampf(b37_x87div((double)df0, b37_x87sub((double)df0,(double)df1))); }  // edge 0: prev=0,i=1
    if (chk(df1,df2, df2,df1)) { mask|=2; t1=clampf(b37_x87div((double)df1, b37_x87sub((double)df1,(double)df2))); }  // edge 1: prev=1,i=2 (product d2*d1)
    if (mask==6 || mask==5 || mask==3) {
        int32_t i0,i1; uint32_t te0,te1; float side;
        if (mask==6)      { i0=1; te0=t1; i1=2; te1=t2; side=df2; }                     // edges 1,2; side=d[2]
        else if (mask==5) { i0=2; te0=t2; i1=0; te1=t0; side=df0; }                     // edges 2,0; side=d[0]
        else              { i0=0; te0=t0; i1=1; te1=t1; side=df1; }                     // edges 0,1; side=d[1]
        const double sp = b37_x87mul((double)side,(double)orientation);                // side*orientation
        if (sp < 0.0) { int32_t ti=i0; uint32_t tt=te0; i0=i1; te0=te1; i1=ti; te1=tt; }  // swap if < 0 ordered (NaN→no swap)
        m.st<uint32_t>(apEdges+0x0u,(uint32_t)i0); m.st<uint32_t>(apEdges+0x4u,te0);    // apEdges[0]
        m.st<uint32_t>(apEdges+0x8u,(uint32_t)i1); m.st<uint32_t>(apEdges+0xcu,te1);    // apEdges[1]
        return mask;
    }
    return 0;
}

// ---- small getters/setters (trivial leaves) ----

// @fnv 0x00cb15b0 args=r0x1:i ret=int  hkStreamReader_markSupported() const -> hkBool(false). __thiscall + sret. Writes *sret=0, returns sret.
int32_t markSupported_00cb15b0(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr sret) {
    (void)self;
    m.st<uint8_t>(sret, 0u);                                                           // false
    return (int32_t)sret;
}

// @fnv 0x00cb7460 args=i size=0xc ints=0,0x8 ret=int  hkpAgentNnTrack_getSectorSize(value). __thiscall. if (value+1 == *(this+8)) return *this; else 0x200.
int32_t getSectorSize_00cb7460(fnvg::Mem m, fnvg::gaddr self, int32_t value) {
    if ((uint32_t)value + 1u == m.u32(self + 0x8u)) return (int32_t)m.u32(self + 0x0u);
    return 0x200;
}

// @fnv 0x00dee7f0 args=r0x20:i ret=void  hkpPointToPathConstraintData_getConstraintInfo(a). __thiscall. Writes 6 fields into a (a+0x10 = this+0xc).
void getConstraintInfo_00dee7f0(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr a) {
    m.st<uint32_t>(a + 0x10u, self + 0xcu);                                            // = (int)(this + 0xc)
    m.st<uint32_t>(a + 0x14u, 0xcu);
    m.st<uint32_t>(a + 0x00u, 0x0u);
    m.st<uint32_t>(a + 0x04u, 0x180u);
    m.st<uint32_t>(a + 0x08u, 0x7u);
    m.st<uint32_t>(a + 0x0cu, 0x8u);
}

// @fnv 0x004f1540 size=0x8 ret=u8  TESRegionData_GetOverride() -> bool = *(this+4). __thiscall.
uint8_t GetOverride_004f1540(fnvg::Mem m, fnvg::gaddr self) {
    return m.u8(self + 0x4u);
}

// @fnv 0x00528820 size=0xc ret=void  ClearField(). __thiscall. *(int*)(this+8) = 0.
void ClearField_00528820(fnvg::Mem m, fnvg::gaddr self) {
    m.st<uint32_t>(self + 0x8u, 0u);
}

// @fnv 0x006288a0 ret=int  GetOffset110() -> (int*)(this+0x110). __thiscall. Returns the address, no deref.
int32_t GetOffset110_006288a0(fnvg::Mem m, fnvg::gaddr self) {
    (void)m;
    return (int32_t)(self + 0x110u);
}

// @fnv 0x0068a810 size=0x50 ret=int  GetField4C() -> *(int*)(this+0x4c). __thiscall.
int32_t GetField4C_0068a810(fnvg::Mem m, fnvg::gaddr self) {
    return (int32_t)m.u32(self + 0x4cu);
}

// @fnv 0x0068a830 size=0x54 ret=int  GetGrass() -> *(TESGrass**)(this+0x50). __thiscall.
int32_t GetGrass_0068a830(fnvg::Mem m, fnvg::gaddr self) {
    return (int32_t)m.u32(self + 0x50u);
}

// --- deab10 checkTrianglesIntersection (SAT) helpers ---
// cross(U,V) via the exe's 0xc9/0xd2 shuffle chain: out[l] = sub(mul(U.a,V.b), mul(U.c,V.d)); SSE dest-first NaN, all 4 lanes
// (lane3 is dead for the dot but computed for faithfulness). U = the 0xc9-first operand, V the 0xd2 operand.
static inline void b37_cross(const uint32_t U[4], const uint32_t V[4], uint32_t out[4]) {
    out[0] = b37_sse_sub(b37_sse_mul(U[2], V[1]), b37_sse_mul(U[1], V[2]));
    out[1] = b37_sse_sub(b37_sse_mul(U[0], V[2]), b37_sse_mul(U[2], V[0]));
    out[2] = b37_sse_sub(b37_sse_mul(U[1], V[0]), b37_sse_mul(U[0], V[1]));
    out[3] = b37_sse_sub(b37_sse_mul(U[3], V[3]), b37_sse_mul(U[3], V[3]));
}
// dot3(v,axis) lane0 = add(p.z, add(p.y, p.x)); SSE float order, NO double promotion (per exe addss chain).
static inline uint32_t b37_dot3(const uint32_t v[4], const uint32_t axis[4]) {
    const uint32_t p0 = b37_sse_mul(v[0], axis[0]);
    const uint32_t p1 = b37_sse_mul(v[1], axis[1]);
    const uint32_t p2 = b37_sse_mul(v[2], axis[2]);
    return b37_sse_add(p2, b37_sse_add(p1, p0));
}
static inline void b37_sub4(const uint32_t a[4], const uint32_t b[4], uint32_t out[4]) {
    for (int l = 0; l < 4; ++l) out[l] = b37_sse_sub(a[l], b[l]);   // a - b (dest-first NaN)
}
// Returns true if this axis SEPARATES the triangles. The x87 fcom min/max/overlap branch sides reduce to C++
// ordered float compares (false on NaN): min updates when spanMin>dot; max when spanMax<dot; separated when
// spanB.max<spanA.min OR spanB.min>spanA.max (all ordered-strict, so any NaN projection is NON-separating).
static bool b37_sepAxis(const uint32_t A[3][4], const uint32_t B[3][4], const uint32_t axis[4]) {
    uint32_t aMin = b37_dot3(A[0], axis), aMax = aMin;
    for (int i = 1; i < 3; ++i) {
        const uint32_t d = b37_dot3(A[i], axis);
        float df, mn, mx; memcpy(&df,&d,4); memcpy(&mn,&aMin,4); memcpy(&mx,&aMax,4);
        if (mn > df) aMin = d;           // test ah,0x41 jne -> update min when spanMin>dot (ordered)
        if (mx < df) aMax = d;           // test ah,5   jp  -> update max when spanMax<dot (ordered)
    }
    uint32_t bMin = b37_dot3(B[0], axis), bMax = bMin;
    for (int i = 1; i < 3; ++i) {
        const uint32_t d = b37_dot3(B[i], axis);
        float df, mn, mx; memcpy(&df,&d,4); memcpy(&mn,&bMin,4); memcpy(&mx,&bMax,4);
        if (mn > df) bMin = d;
        if (mx < df) bMax = d;
    }
    float aMinF, aMaxF, bMinF, bMaxF;
    memcpy(&aMinF,&aMin,4); memcpy(&aMaxF,&aMax,4); memcpy(&bMinF,&bMin,4); memcpy(&bMaxF,&bMax,4);
    return (bMaxF < aMinF) || (bMinF > aMaxF);   // separated (ordered-strict; NaN -> not separated)
}

// @fnv 0x00deab10 ret=int args=r0x40:f,r0x40:f  checkTrianglesIntersection(triangleA, triangleB) -> int(1=intersect, 0=separated). __cdecl. SSE + x87(compares).
// SAT over 20 axes: faceNormalA=cross(A2-A0,A1-A0), faceNormalB=cross(B2-B0,B1-B0), 9 edge-crosses cross(edgeB_j,edgeA_i),
// then 9 vertex-to-vertex axes A[i]-B[j] (i outer, j inner). If any axis separates -> return 0; if none -> return 1. Per axis: project A[0..2]/B[0..2] via dot3
// (SSE float order), track [min,max] with ordered compares, overlap unless spanB.max<spanA.min or spanB.min>spanA.max.
// All 6 vertices (16B each) are read unconditionally by the exe before any return (B is read during axis #1's spanB), so
// front-loading the reads matches the fault footprint; edges are pure SSE arith (no faults), order-independent. No guest writes.
int32_t checkTrianglesIntersection_00deab10(fnvg::Mem m, fnvg::gaddr triangleA, fnvg::gaddr triangleB) {
    uint32_t A[3][4], B[3][4];
    for (int l = 0; l < 4; ++l) A[0][l] = m.u32(triangleA + 0x00u + (uint32_t)l*4u);   // movaps [A]
    for (int l = 0; l < 4; ++l) A[2][l] = m.u32(triangleA + 0x20u + (uint32_t)l*4u);   // movaps [A+0x20]
    for (int l = 0; l < 4; ++l) A[1][l] = m.u32(triangleA + 0x10u + (uint32_t)l*4u);   // movaps [A+0x10]
    for (int l = 0; l < 4; ++l) B[0][l] = m.u32(triangleB + 0x00u + (uint32_t)l*4u);   // movaps [B]
    for (int l = 0; l < 4; ++l) B[1][l] = m.u32(triangleB + 0x10u + (uint32_t)l*4u);   // movaps [B+0x10]
    for (int l = 0; l < 4; ++l) B[2][l] = m.u32(triangleB + 0x20u + (uint32_t)l*4u);   // movaps [B+0x20]
    uint32_t eA0[4], eA1[4], eA2[4], eB0[4], eB1[4], eB2[4], fa1[4], fb1[4];
    b37_sub4(A[1], A[0], eA0);   // A1-A0
    b37_sub4(A[2], A[1], eA1);   // A2-A1
    b37_sub4(A[0], A[2], eA2);   // A0-A2
    b37_sub4(B[1], B[0], eB0);   // B1-B0
    b37_sub4(B[2], B[1], eB1);   // B2-B1
    b37_sub4(B[0], B[2], eB2);   // B0-B2
    b37_sub4(A[2], A[0], fa1);   // A2-A0 (faceNormalA second edge)
    b37_sub4(B[2], B[0], fb1);   // B2-B0 (faceNormalB second edge)
    auto sep = [&](const uint32_t U[4], const uint32_t V[4]) -> bool {
        uint32_t ax[4]; b37_cross(U, V, ax); return b37_sepAxis(A, B, ax);
    };
    if (sep(fa1, eA0)) return 0;   // #1  faceNormalA
    if (sep(fb1, eB0)) return 0;   // #2  faceNormalB
    if (sep(eB0, eA0)) return 0;   // #3  A01 x B01
    if (sep(eB1, eA0)) return 0;   // #4  A01 x B12
    if (sep(eB2, eA0)) return 0;   // #5  A01 x B20
    if (sep(eB0, eA1)) return 0;   // #6  A12 x B01
    if (sep(eB1, eA1)) return 0;   // #7  A12 x B12
    if (sep(eB2, eA1)) return 0;   // #8  A12 x B20
    if (sep(eB0, eA2)) return 0;   // #9  A20 x B01
    if (sep(eB1, eA2)) return 0;   // #10 A20 x B12
    if (sep(eB2, eA2)) return 0;   // #11 A20 x B20
    // Axes 12-20: vertex-to-vertex directions A[i]-B[j] (i outer, j inner; subps dest=A[i]). Same isSeparatingAxis template.
    auto sepV = [&](int i, int j) -> bool {
        uint32_t ax[4]; b37_sub4(A[i], B[j], ax); return b37_sepAxis(A, B, ax);
    };
    if (sepV(0, 0)) return 0;      // #12 A0-B0
    if (sepV(0, 1)) return 0;      // #13 A0-B1
    if (sepV(0, 2)) return 0;      // #14 A0-B2
    if (sepV(1, 0)) return 0;      // #15 A1-B0
    if (sepV(1, 1)) return 0;      // #16 A1-B1
    if (sepV(1, 2)) return 0;      // #17 A1-B2
    if (sepV(2, 0)) return 0;      // #18 A2-B0
    if (sepV(2, 1)) return 0;      // #19 A2-B1
    if (sepV(2, 2)) return 0;      // #20 A2-B2
    return 1;                      // no axis separates -> intersect
}

}  // namespace fnvg::hand
