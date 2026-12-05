// Guest-layout hand-port batch 35 (Claude's set) — x86-EXACT (option B): SSE dest-first NaN + 0xffc00000 default; x87
// larger-significand NaN (tie->dest) + 0xfff8...; minps/maxps keep the SOURCE on any NaN; fld/fstp passthrough quiets sNaN
// via rf(); dead/masked lanes zero-init; never-cache (re-read reloaded fields AND fields reloaded mid-sequence when a store
// could alias them; full-width movaps via m.touch); regs= only when the lifted TAKES a register; a dereferenced pointer ARG
// is a REGION r0xNN:kind + chain (never bare p); ptrs= shapes self only; `d`=double arg, `y`=packed byte word; CRT
// transcendentals -> host libm; rcpps/rsqrt modeled EXACT (reference does too). Ground truth = guest_hand_batch35.md. g++ 14.2 x86-64 -O2.
#include "fnvg/guest.h"
#include <math.h>
#include <string.h>

namespace fnvg::hand {

using fnvg::rf;

static inline bool   b35_dnan(double d){ uint64_t u; memcpy(&u,&d,8); return (u & 0x7fffffffffffffffull) > 0x7ff0000000000000ull; }
static inline double b35_x87pick(double a, double b){
    uint64_t ba, bv; memcpy(&ba,&a,8); memcpy(&bv,&b,8);
    const bool na = b35_dnan(a), nb = b35_dnan(b);
    uint64_t w = (na && nb) ? (((bv & 0x000fffffffffffffull) > (ba & 0x000fffffffffffffull)) ? bv : ba) : (na ? ba : bv);
    w |= 0x0008000000000000ull; double r; memcpy(&r,&w,8); return r;
}
static inline double b35_x87fix(double r){ if (b35_dnan(r)){ uint64_t w=0xfff8000000000000ull; double d; memcpy(&d,&w,8); return d; } return r; }
static inline double b35_x87mul(double a, double b){ return (b35_dnan(a)||b35_dnan(b)) ? b35_x87pick(a,b) : b35_x87fix(a*b); }
static inline double b35_x87add(double a, double b){ return (b35_dnan(a)||b35_dnan(b)) ? b35_x87pick(a,b) : b35_x87fix(a+b); }
static inline double b35_x87sub(double a, double b){ return (b35_dnan(a)||b35_dnan(b)) ? b35_x87pick(a,b) : b35_x87fix(a-b); }
static inline double b35_x87div(double a, double b){ return (b35_dnan(a)||b35_dnan(b)) ? b35_x87pick(a,b) : b35_x87fix(a/b); }

static inline bool     b35_fnan(float f){ uint32_t u; memcpy(&u,&f,4); return (u & 0x7fffffffu) > 0x7f800000u; }
static inline uint32_t b35_sse(uint32_t da, uint32_t sb, int op){
    float a, b; memcpy(&a,&da,4); memcpy(&b,&sb,4);
    if (b35_fnan(a)) return da | 0x00400000u;
    if (b35_fnan(b)) return sb | 0x00400000u;
    const float r = (op == 0) ? (a + b) : (op == 1) ? (a - b) : (op == 2) ? (a * b) : (a / b);
    if (b35_fnan(r)) return 0xffc00000u;
    uint32_t rb; memcpy(&rb,&r,4); return rb;
}
static inline uint32_t b35_sse_add(uint32_t a, uint32_t b){ return b35_sse(a,b,0); }
static inline uint32_t b35_sse_sub(uint32_t a, uint32_t b){ return b35_sse(a,b,1); }
static inline uint32_t b35_sse_mul(uint32_t a, uint32_t b){ return b35_sse(a,b,2); }
static inline uint32_t b35_sse_div(uint32_t a, uint32_t b){ return b35_sse(a,b,3); }
static inline uint32_t b35_minps(uint32_t dst, uint32_t src){ float a,b; memcpy(&a,&dst,4); memcpy(&b,&src,4); return (a < b) ? dst : src; }
static inline uint32_t b35_maxps(uint32_t dst, uint32_t src){ float a,b; memcpy(&a,&dst,4); memcpy(&b,&src,4); return (a > b) ? dst : src; }
// RSQRTSS/RSQRTPS modeled EXACT (deterministic reference = 1/sqrtf); NaN input -> quieted.
static inline uint32_t b35_rsqrt(uint32_t xb){ float x; memcpy(&x,&xb,4); if (b35_fnan(x)) return xb | 0x00400000u; const float r = 1.0f / sqrtf(x); uint32_t rb; memcpy(&rb,&r,4); return rb; }
static inline uint32_t b35_rcp(uint32_t sb){ float s; memcpy(&s,&sb,4); if (b35_fnan(s)) return sb | 0x00400000u; const float r = 1.0f / s; uint32_t rb; memcpy(&rb,&r,4); return rb; }
static inline uint32_t b35_sqrtss(uint32_t xb){ float x; memcpy(&x,&xb,4); if (b35_fnan(x)) return xb | 0x00400000u; if (x < 0.0f) return 0xffc00000u; const float r = sqrtf(x); uint32_t rb; memcpy(&rb,&r,4); return rb; }
static inline double   b35_pf(uint32_t bits){ float f; memcpy(&f,&bits,4); return (double)f; }
// quad (4-lane packed-single) helpers — per-lane dest-first SSE + shufps lane select (low2 from dst, high2 from src).
static inline void b35_q_mul(uint32_t o[4], const uint32_t a[4], const uint32_t b[4]){ for(int k=0;k<4;++k) o[k]=b35_sse_mul(a[k],b[k]); }
static inline void b35_q_add(uint32_t o[4], const uint32_t a[4], const uint32_t b[4]){ for(int k=0;k<4;++k) o[k]=b35_sse_add(a[k],b[k]); }
static inline void b35_q_sub(uint32_t o[4], const uint32_t a[4], const uint32_t b[4]){ for(int k=0;k<4;++k) o[k]=b35_sse_sub(a[k],b[k]); }
static inline void b35_q_shuf(uint32_t o[4], const uint32_t d[4], const uint32_t s[4], int imm){
    const uint32_t t0=d[imm&3], t1=d[(imm>>2)&3], t2=s[(imm>>4)&3], t3=s[(imm>>6)&3]; o[0]=t0;o[1]=t1;o[2]=t2;o[3]=t3; }
// bundle transform: row = (v.xxxx*a + v.yyyy*b) + v.zzzz*c  (dest-first per lifted: mul dest=v-broadcast, add dest=accumulator).
static inline void b35_xform_row(uint32_t o[4], const uint32_t v[4], const uint32_t a[4], const uint32_t b[4], const uint32_t c[4]){
    for(int k=0;k<4;++k){ const uint32_t tx=b35_sse_mul(v[0],a[k]), ty=b35_sse_mul(v[1],b[k]); const uint32_t s1=b35_sse_add(tx,ty);
        o[k]=b35_sse_add(s1, b35_sse_mul(v[2],c[k])); } }
// 4-lane cross: cross(a,b) = a.yzxw*b.zxyw - a.zxyw*b.yzxw (0xc9=yzxw, 0xd2=zxyw). dest-first: sub dest = a.yzxw*b.zxyw.
static inline void b35_cross(uint32_t o[4], const uint32_t a[4], const uint32_t b[4]){
    uint32_t ay[4], az[4], bz[4], by[4];
    b35_q_shuf(ay, a, a, 0xc9); b35_q_shuf(az, a, a, 0xd2); b35_q_shuf(bz, b, b, 0xd2); b35_q_shuf(by, b, b, 0xc9);
    for(int k=0;k<4;++k) o[k]=b35_sse_sub(b35_sse_mul(ay[k],bz[k]), b35_sse_mul(az[k],by[k])); }

// @fnv 0x00da8700 regs=stack,ecx,edx,esi,stack args=r0x10:f,r0x30:f,r0x10:f,r0x10:f,r0x10:f ret=int  hkVector4_ComputeSignedTrianglePlaneDistance(sret, tri, normal, ref, point). __cdecl+sret LTCG. SSE.
// LTCG+sret: sret=[ebp+8] (hkSimdReal*, explicit 1st arg), tri=ecx, normal=edx, ref=esi, point=[ebp+0xc]. tri: m_v0@0, m_v1@0x10, m_v2@0x20.
//   e0 = v2-v1; e1 = v0-v2; normal = cross(e0,e1) [e1-lane-first muls]; *normal = cross (1st store).
//   len2 = dot3(normal,normal); rsqrt = b35_rsqrt(len2) [EXACT]; inv_refined = c3*rsqrt*(c2 - len2*rsqrt*rsqrt)  (c2=*0x1017718, c3=*0x1016248);
//   inv = (len2 == c1[*0x1011d78]) ? 0 : inv_refined   (cmpeqss + andnps zero-length guard; cmpeq false on NaN).
//   setFlipSign: dotNR = dot3(normal,ref); flipped[k] = normal[k] ^ (dotNR & *0x10c44d0[sign mask]); final = flipped * inv (broadcast); *normal = final (2nd store).
//   d = *point - v0 (v0 RE-READ after the 2nd *normal store); dn[k] = d[k]*final[k]; result = add_ss(dn2, add_ss(dn1,dn0)).
//   *sret = (result, dn2, dn2, dn2)  [the movaps stores the dot's zzz lanes too]. return sret.
// All SSE dest-first. HARNESS Q: complex LTCG+sret — regs=stack(sret),ecx(tri),edx(normal),esi(ref),stack(point); please confirm the mapping.
// Region sizes are my guess (probe gave none): sret/normal/ref/point 16B, tri 48B. reads .rdata @0x1011d78,0x1017718,0x1016248,0x10c44d0.
fnvg::gaddr ComputeSignedTrianglePlaneDistance_00da8700(fnvg::Mem m, fnvg::gaddr sret, fnvg::gaddr tri, fnvg::gaddr normal, fnvg::gaddr ref, fnvg::gaddr point) {
    uint32_t v0[4], v1[4], v2[4];
    for (uint32_t k=0;k<4u;++k){ v0[k]=m.u32(tri+0x0u+k*4u); v1[k]=m.u32(tri+0x10u+k*4u); v2[k]=m.u32(tri+0x20u+k*4u); }
    uint32_t e0[4], e1[4];
    for (uint32_t k=0;k<4u;++k){ e0[k]=b35_sse_sub(v2[k], v1[k]); e1[k]=b35_sse_sub(v0[k], v2[k]); }
    uint32_t nrm[4];                                                           // cross(e0,e1), e1-lane-first muls
    nrm[0]=b35_sse_sub(b35_sse_mul(e1[2],e0[1]), b35_sse_mul(e1[1],e0[2]));
    nrm[1]=b35_sse_sub(b35_sse_mul(e1[0],e0[2]), b35_sse_mul(e1[2],e0[0]));
    nrm[2]=b35_sse_sub(b35_sse_mul(e1[1],e0[0]), b35_sse_mul(e1[0],e0[1]));
    nrm[3]=b35_sse_sub(b35_sse_mul(e1[3],e0[3]), b35_sse_mul(e1[3],e0[3]));
    for (uint32_t k=0;k<4u;++k) m.st<uint32_t>(normal+k*4u, nrm[k]);           // *normal = cross (1st store)
    const uint32_t len2 = b35_sse_add(b35_sse_mul(nrm[2],nrm[2]), b35_sse_add(b35_sse_mul(nrm[1],nrm[1]), b35_sse_mul(nrm[0],nrm[0])));
    const uint32_t rsq  = b35_rsqrt(len2);
    const uint32_t c1 = m.u32(0x1011d78u), c2 = m.u32(0x1017718u), c3 = m.u32(0x1016248u);
    const uint32_t m2 = b35_sse_mul(b35_sse_mul(len2, rsq), rsq);              // len2 * rsqrt^2
    const uint32_t invRef = b35_sse_mul(b35_sse_mul(c3, rsq), b35_sse_sub(c2, m2));  // c3*rsqrt*(c2 - len2*rsqrt^2)
    float len2f, c1f; memcpy(&len2f,&len2,4); memcpy(&c1f,&c1,4);
    const uint32_t inv = (len2f == c1f) ? 0u : invRef;                         // andnps(cmpeq(len2,c1), invRef)
    // setFlipSign(normal, dot3(normal, *ref))
    const uint32_t r0=m.u32(ref+0x0u), r1=m.u32(ref+0x4u), r2=m.u32(ref+0x8u);
    const uint32_t dotNR = b35_sse_add(b35_sse_mul(nrm[2],r2), b35_sse_add(b35_sse_mul(nrm[1],r1), b35_sse_mul(nrm[0],r0)));
    uint32_t finalN[4];
    for (uint32_t k=0;k<4u;++k) finalN[k] = b35_sse_mul(nrm[k] ^ (dotNR & m.u32(0x10c44d0u+k*4u)), inv);  // (normal ^ signbit) * inv
    for (uint32_t k=0;k<4u;++k) m.st<uint32_t>(normal+k*4u, finalN[k]);        // *normal = final (2nd store)
    uint32_t d_[4];
    for (uint32_t k=0;k<4u;++k) d_[k] = b35_sse_sub(m.u32(point+k*4u), m.u32(tri+k*4u));  // *point - v0 (v0 re-read)
    const uint32_t dn0=b35_sse_mul(d_[0],finalN[0]), dn1=b35_sse_mul(d_[1],finalN[1]), dn2=b35_sse_mul(d_[2],finalN[2]);
    const uint32_t result = b35_sse_add(dn2, b35_sse_add(dn1, dn0));
    m.st<uint32_t>(sret+0x0u, result);                                         // *sret = (result, dn2, dn2, dn2)
    m.st<uint32_t>(sret+0x4u, dn2);
    m.st<uint32_t>(sret+0x8u, dn2);
    m.st<uint32_t>(sret+0xcu, dn2);
    return sret;
}

// @fnv 0x00db48a0 regs=esi,edx,eax,stack,stack,stack,stack args=r0x10:f,r0x20:f,r0x60:f,r0x60:f,r0x10:f,r0x10:f,f ret=x87  Object_ProcessAndReturnValue_00db48a0(pv, pe, q, a, b, c, d) -> float(ST0). __cdecl LTCG. x87/SSE. PURE.
// LTCG: pv=esi, pe=edx, q=eax (regs); a.p=[ebp+8], b.p=[ebp+0xc], c.p=[ebp+0x10], d=[ebp+0x14] (stack). SlabObj (a,q): v40@0x40, v50@0x50
// (.f3 = +0xc). VecHolder (pv,pe,b,c): v00@0. DAT = *0x10ec7f0 (16B lerp const), mask = *0x10c44d0 (sign).
//   t0 = rf((d - a.v40.f3)*a.v50.f3); t1 = rf((d - q.v40.f3)*q.v50.f3) [x87]. T0/T1 = t0/t1 broadcast. v = pv->v00.
//   vInterpA = (DAT-T0)*a.v40 + a.v50*T0 (dest-first: sub(DAT,T0); mul((DAT-T0),v40); mul(v50,T0); add); A = v - vInterpA. Same with q/T1 -> C.
//   r1 = cross(A, pe[0].v00); r2 = cross(C, pe[1].v00) (A/C-lane-first). vNegC = c.v00 ^ mask; r = r1 + vNegC; delta = r - r2;
//   dot = delta * b.v00; return add_ss(dot2, add_ss(dot1, dot0)) [ST0].
// All SSE dest-first. HARNESS Q: LTCG regs=esi,edx,eax then 4 stack (a/b/c are W_* wrappers = a single ptr each on the stack; d float). Probe
// gave 3x 64B; my sizes: pv/b/c 16B, pe 32B (2 VecHolders), q/a 0x60 (SlabObj v40@0x40/v50@0x50). ret=x87. reads .rdata @0x10ec7f0, @0x10c44d0. No chain.
float ProcessAndReturnValue_00db48a0(fnvg::Mem m, fnvg::gaddr pv, fnvg::gaddr pe, fnvg::gaddr q, fnvg::gaddr a, fnvg::gaddr b, fnvg::gaddr c, float d) {
    const float t0 = rf(b35_x87mul(b35_x87sub((double)d, (double)m.f32(a+0x4cu)), (double)m.f32(a+0x5cu)));
    const float t1 = rf(b35_x87mul(b35_x87sub((double)d, (double)m.f32(q+0x4cu)), (double)m.f32(q+0x5cu)));
    uint32_t T0, T1; memcpy(&T0,&t0,4); memcpy(&T1,&t1,4);
    uint32_t v[4], DAT[4];
    for (uint32_t k=0;k<4u;++k){ v[k]=m.u32(pv+k*4u); DAT[k]=m.u32(0x10ec7f0u+k*4u); }
    uint32_t A[4], C[4];
    for (uint32_t k=0;k<4u;++k){
        const uint32_t iA=b35_sse_add(b35_sse_mul(b35_sse_sub(DAT[k],T0), m.u32(a+0x40u+k*4u)), b35_sse_mul(m.u32(a+0x50u+k*4u), T0));
        A[k]=b35_sse_sub(v[k], iA);
        const uint32_t iC=b35_sse_add(b35_sse_mul(b35_sse_sub(DAT[k],T1), m.u32(q+0x40u+k*4u)), b35_sse_mul(m.u32(q+0x50u+k*4u), T1));
        C[k]=b35_sse_sub(v[k], iC);
    }
    uint32_t e1[4], e2[4];
    for (uint32_t k=0;k<4u;++k){ e1[k]=m.u32(pe+k*4u); e2[k]=m.u32(pe+0x10u+k*4u); }
    auto crossAB = [&](const uint32_t aa[4], const uint32_t bb[4], uint32_t o[4]){     // cross, a-lane-first
        o[0]=b35_sse_sub(b35_sse_mul(aa[2],bb[1]), b35_sse_mul(aa[1],bb[2]));
        o[1]=b35_sse_sub(b35_sse_mul(aa[0],bb[2]), b35_sse_mul(aa[2],bb[0]));
        o[2]=b35_sse_sub(b35_sse_mul(aa[1],bb[0]), b35_sse_mul(aa[0],bb[1]));
        o[3]=b35_sse_sub(b35_sse_mul(aa[3],bb[3]), b35_sse_mul(aa[3],bb[3]));
    };
    uint32_t r1[4], r2[4]; crossAB(A, e1, r1); crossAB(C, e2, r2);
    uint32_t delta[4];
    for (uint32_t k=0;k<4u;++k){
        const uint32_t vNegC = m.u32(c+k*4u) ^ m.u32(0x10c44d0u+k*4u);
        delta[k] = b35_sse_sub(b35_sse_add(r1[k], vNegC), r2[k]);                      // (r1 + vNegC) - r2
    }
    const uint32_t dot0=b35_sse_mul(delta[0], m.u32(b+0x0u)), dot1=b35_sse_mul(delta[1], m.u32(b+0x4u)), dot2=b35_sse_mul(delta[2], m.u32(b+0x8u));
    const uint32_t res = b35_sse_add(dot2, b35_sse_add(dot1, dot0));
    float f; memcpy(&f,&res,4); return f;
}

// @fnv 0x00e11990 args=r0x10:f,i ptrs=0x14 chain ret=int  MeshQ::ProcessEntries(const hkVector4& plane, int aiComponent) -> int. __thiscall (self=ecx). ret 0x8. x87.
// self->head @self+0x14 -> singly-linked VertexQ: next@0x0, position@0x10 (16B), data@0x30 (float[] indexed by aiComponent). squaredTolerance @self+0x104.
// Walk the list; per vertex: distance = dot3(position, plane) + plane[3] (SSE: m=pos*plane, add_ss(m2, add_ss(m1,m0)), then +plane[3], dest-first).
//   squared = rf((double)distance^2) [x87]. if (squared <= squaredTolerance) distance = 0.0f [ordered fcom, NaN -> no clamp]. vertex->data[aiComp]
//   @vertex+0x30+aiComp*4 = distance. if (distance < 0) negative=true; else if (distance > 0) positive=true [ordered, NaN -> neither].
// return (positive?1:0) + (negative?2:0). plane + squaredTolerance RE-READ each iter (faithful); position via movaps (m.touch for lane-3 fault
// fidelity). write vertex->data then read next (lifted order). HARNESS Q: self=ecx this 264B, head ptr @0x14 (ptrs=0x14 chain -> VertexQ pool:
// next@0, position@0x10, data@0x30), squaredTolerance float @0x104 (wants a small +value). plane r0x10:f, aiComponent int (keep small so data[aiComp] stays in-vertex).
int32_t ProcessEntries_00e11990(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr plane, int32_t aiComponent) {
    bool negative = false, positive = false;
    for (fnvg::gaddr vertex = m.u32(self+0x14u); vertex; vertex = m.u32(vertex+0x0u)) {
        const uint32_t p0=m.u32(plane+0x0u), p1=m.u32(plane+0x4u), p2=m.u32(plane+0x8u), p3=m.u32(plane+0xcu);  // plane re-read
        m.touch(vertex+0x10u, 16);                                                                            // position movaps (lane3 unused)
        const uint32_t pos0=m.u32(vertex+0x10u), pos1=m.u32(vertex+0x14u), pos2=m.u32(vertex+0x18u);
        const uint32_t distb = b35_sse_add(b35_sse_add(b35_sse_mul(pos2,p2), b35_sse_add(b35_sse_mul(pos1,p1), b35_sse_mul(pos0,p0))), p3);
        float dist; memcpy(&dist,&distb,4);
        const float squared = rf(b35_x87mul((double)dist, (double)dist));
        float clamped = dist;
        if (squared <= m.f32(self+0x104u)) clamped = 0.0f;                                                    // ordered <=, NaN -> no clamp
        m.st<float>(vertex + 0x30u + (uint32_t)aiComponent*4u, clamped);                                      // vertex->data[aiComp]
        if (clamped < 0.0f) negative = true;                                                                 // ordered, NaN -> neither
        else if (clamped > 0.0f) positive = true;
    }
    return (positive ? 1 : 0) + (negative ? 2 : 0);
}

// @fnv 0x00e9cd10 args=f,r0x80:f,r0x30:f,r0x50:f,r0x30:f ret=u8  NiHalfSpaceBV::HalfSpaceSphereTestIntersect(fTime, kABV0, kV0, kABV1, kV1) -> bool. __cdecl. x87.
// kABV0 = half-space (plane normal.x@+4, y@+8 [volatile], z@+0xc, m_fConstant@+0x10). kABV1 = sphere (cx@+4, cy@+8, cz@+0xc, r@+0x10). kV0/kV1 = LocalVec3 (x@0,y@4,z@8).
//   dot = cy*ny + cx*nx + cz*nz (x87, program order (cy*ny+cx*nx)+cz*nz); distance = rf(dot) - fConstant; radius = -r.
//   if (distance >= radius) return true   [ordered fcom, NaN -> continue].
//   relative = kV1 - kV0 (read ONLY on this path — not hoisted above the first guard); plane fields RE-READ for speed.
//   speed = ny*ry + rx*nx + nz*rz; if (speed <= 0) return false  [ordered, NaN -> continue].
//   return distance + speed*fTime >= radius  [final sum NOT rounded to float before the fcompp; ordered, NaN -> false].
// All x87: double domain + b35_x87mul/add/sub, rf() at each fstp; scalar fld (no movaps). HARNESS Q: __cdecl, 5 args; fTime scalar f, then 4 pointer
// regions (kABV0 128B, kV0 48B, kABV1 80B, kV1 48B — probe sizes). ret=u8 (bool in AL). No regs=/ptrs= (free fn, all stack).
bool HalfSpaceSphereTestIntersect_00e9cd10(fnvg::Mem m, float fTime, fnvg::gaddr kABV0, fnvg::gaddr kV0, fnvg::gaddr kABV1, fnvg::gaddr kV1) {
    const double nx = (double)m.f32(kABV0+0x4u), ny = (double)m.f32(kABV0+0x8u), nz = (double)m.f32(kABV0+0xcu);
    const double cx = (double)m.f32(kABV1+0x4u), cy = (double)m.f32(kABV1+0x8u), cz = (double)m.f32(kABV1+0xcu);
    const double dot_d = b35_x87add(b35_x87add(b35_x87mul(cy, ny), b35_x87mul(cx, nx)), b35_x87mul(cz, nz));
    const float dot_f = rf(dot_d);
    const float distance = rf(b35_x87sub((double)dot_f, (double)m.f32(kABV0+0x10u)));   // dot - m_fConstant
    const float radius = rf(-(double)m.f32(kABV1+0x10u));                               // fld r; fchs; fstp
    if (distance >= radius) return true;                                               // ordered, NaN -> continue
    const float rx = rf(b35_x87sub((double)m.f32(kV1+0x0u), (double)m.f32(kV0+0x0u)));  // kV1 - kV0 (this path only)
    const float ry = rf(b35_x87sub((double)m.f32(kV1+0x4u), (double)m.f32(kV0+0x4u)));
    const float rz = rf(b35_x87sub((double)m.f32(kV1+0x8u), (double)m.f32(kV0+0x8u)));
    const double ny2 = (double)m.f32(kABV0+0x8u), nx2 = (double)m.f32(kABV0+0x4u), nz2 = (double)m.f32(kABV0+0xcu);  // plane re-read
    const float speed = rf(b35_x87add(b35_x87add(b35_x87mul(ny2, (double)ry), b35_x87mul((double)rx, nx2)), b35_x87mul(nz2, (double)rz)));
    if (speed <= 0.0f) return false;                                                   // ordered, NaN -> continue
    const double res_d = b35_x87add((double)distance, b35_x87mul((double)speed, (double)fTime));
    return res_d >= (double)radius;                                                    // ordered, NaN -> false
}

// @fnv 0x00eae520 args=r0x3c:f ret=u8  OrientedBoxBounds::HasEqualBoxComponents(const OrientedBoxBounds& kOther) const -> bool. __thiscall (self=ecx). ret 0x4. x87.
// Layout (both 60B): m_kCenter@0x0 (3 floats), m_afAxes@0xc (inline float[3][3], 9 floats), m_afExtents@0x30 (3 floats).
//   Compares via FUCOMPP + test ah,0x44 (C3|C2): equal -> PF=0 continue; not-equal OR unordered(NaN) -> PF=1 return false. == C `!=` (NaN -> not equal).
//   center[0..2], then for i in 0..2: axes[i][0..2] then extents[i]; FIRST inequality returns false, else true. Pure compare (no arith/store) so
//   plain float `!=` is exact; self/kOther read fresh each compare (nothing written). No b35 helpers needed. No regs=/ptrs= (self implicit, no pointers).
// COVERAGE NOTE for the oracle: this is an equality test — on random fills the first center compare almost always returns false, so the axes/extents
//   loop is unreached and loop-body mutants survive (gap matches lifted). Needs some vectors where self and kOther are bit-identical (or near) to cover the deep path.
bool HasEqualBoxComponents_00eae520(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr kOther) {
    for (uint32_t k=0;k<3u;++k)                                                         // m_kCenter
        if (m.f32(self+k*4u) != m.f32(kOther+k*4u)) return false;
    for (uint32_t i=0;i<3u;++i) {
        for (uint32_t j=0;j<3u;++j)                                                     // m_afAxes[i]
            if (m.f32(self+0xcu+i*0xcu+j*4u) != m.f32(kOther+0xcu+i*0xcu+j*4u)) return false;
        if (m.f32(self+0x30u+i*4u) != m.f32(kOther+0x30u+i*4u)) return false;           // m_afExtents[i]
    }
    return true;
}

// @fnv 0x00d22160 args=i,r0x54:ffffiiiiiiiiiiiiiiiip,r0x20:f,r0x54:ffffiiiiiiiiiiiiiiiip,r0x20:f chain  ComChangerAtom::UpdateFields(cp, inA, velA, inB, velB) -> void. __thiscall (self=ecx). ret 0x14. SSE.
// self(ComChangerAtom): m_kDisplacementA@0x20, m_kDisplacementB@0x30. InitInput(inA/inB): m_kFirstVector@0x0 (16B, read+written), m_kMotionTransform ptr@0x50 -> AtomRotation
//   (rows r0@+0, r1@+0x10, r2@+0x20, 0x30B). BodyVelocity(velA/velB): m_kTranslationalVelocity@0x0 (16B, read+written), m_kAngularVelocity@0x10 (16B). cp unused.
// SetRotatedDirection(disp, rows) = disp.x*r0 + disp.y*r1 + disp.z*r2 (lifted order: disp.yyyy*r1 + disp.xxxx*r0, then + disp.zzzz*r2). Then:
//   inA.firstVec -= vRotA; inB.firstVec -= vRotB; velA.transVel -= cross(vRotA, velA.angVel); velB.transVel -= cross(vRotB, velB.angVel).
//   cross(a,b) = a.yzxw*b.zxyw - a.zxyw*b.yzxw (shuf 0xc9=yzxw, 0xd2=zxyw). All SSE dest-first; mem ops kept in lifted order (reads, 4 stores).
// HARNESS Q: PROBE WAS LOW-CONFIDENCE and only sized 1 of 5 param regions ([this 64; param 64; four param 4B]). Real shapes above. Need inA/inB +0x50
//   chained to a >=0x30B transform (3 rotation rows). cp = plain i (never dereferenced). ret=void. Please confirm the region+chain fill.
void UpdateFields_00d22160(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr cp, fnvg::gaddr inA, fnvg::gaddr velA, fnvg::gaddr inB, fnvg::gaddr velB) {
    (void)cp;
    uint32_t t0[4], t1[4], t2[4];
    // --- vRotA = SetRotatedDirection(dispA, transformA->r) ---
    uint32_t dispA[4]; for(int k=0;k<4;++k) dispA[k]=m.u32(self+0x20u+(uint32_t)k*4u);        // movaps [ecx+0x20]
    const fnvg::gaddr tA = m.u32(inA+0x50u);                                                  // transformA = inA->m_kMotionTransform
    uint32_t rA1[4]; for(int k=0;k<4;++k) rA1[k]=m.u32(tA+0x10u+(uint32_t)k*4u);              // r1
    uint32_t rA0[4]; for(int k=0;k<4;++k) rA0[k]=m.u32(tA+0x0u +(uint32_t)k*4u);              // r0
    uint32_t vRotA[4];
    b35_q_shuf(t0, dispA, dispA, 0x55); b35_q_mul(vRotA, t0, rA1);                            // dispA.yyyy * r1
    b35_q_shuf(t1, dispA, dispA, 0x00); b35_q_mul(t1, t1, rA0); b35_q_add(vRotA, vRotA, t1);  // + dispA.xxxx * r0
    b35_q_shuf(t2, dispA, dispA, 0xaa);
    uint32_t rA2[4]; for(int k=0;k<4;++k) rA2[k]=m.u32(tA+0x20u+(uint32_t)k*4u);              // r2
    b35_q_mul(t2, t2, rA2); b35_q_add(vRotA, vRotA, t2);                                      // + dispA.zzzz * r2
    // --- vRotB = SetRotatedDirection(dispB, transformB->r) ---  (completed after the inA store, as in the lifted)
    uint32_t dispB[4]; for(int k=0;k<4;++k) dispB[k]=m.u32(self+0x30u+(uint32_t)k*4u);        // movaps [ecx+0x30]
    const fnvg::gaddr tB = m.u32(inB+0x50u);
    uint32_t rB1[4]; for(int k=0;k<4;++k) rB1[k]=m.u32(tB+0x10u+(uint32_t)k*4u);
    uint32_t rB0[4]; for(int k=0;k<4;++k) rB0[k]=m.u32(tB+0x0u +(uint32_t)k*4u);
    uint32_t vRotB[4];
    b35_q_shuf(t0, dispB, dispB, 0x55); b35_q_mul(vRotB, t0, rB1);                            // dispB.yyyy * r1
    b35_q_shuf(t1, dispB, dispB, 0x00); b35_q_mul(t1, t1, rB0); b35_q_add(vRotB, vRotB, t1);  // + dispB.xxxx * r0
    b35_q_shuf(t2, dispB, dispB, 0xaa);
    uint32_t rB2[4]; for(int k=0;k<4;++k) rB2[k]=m.u32(tB+0x20u+(uint32_t)k*4u);
    b35_q_mul(t2, t2, rB2);                                                                   // dispB.zzzz * r2 (added below)
    // --- inA.m_kFirstVector -= vRotA ---
    uint32_t fvA[4]; for(int k=0;k<4;++k) fvA[k]=m.u32(inA+0x0u+(uint32_t)k*4u);
    uint32_t o[4]; b35_q_sub(o, fvA, vRotA); for(int k=0;k<4;++k) m.st<uint32_t>(inA+0x0u+(uint32_t)k*4u, o[k]);
    b35_q_add(vRotB, vRotB, t2);                                                              // vRotB complete (lifted addps at 221eb)
    // --- inB.m_kFirstVector -= vRotB ---
    uint32_t fvB[4]; for(int k=0;k<4;++k) fvB[k]=m.u32(inB+0x0u+(uint32_t)k*4u);
    b35_q_sub(o, fvB, vRotB); for(int k=0;k<4;++k) m.st<uint32_t>(inB+0x0u+(uint32_t)k*4u, o[k]);
    // --- angular velocities ---
    uint32_t avA[4]; for(int k=0;k<4;++k) avA[k]=m.u32(velA+0x10u+(uint32_t)k*4u);            // velA.m_kAngularVelocity
    uint32_t avB[4]; for(int k=0;k<4;++k) avB[k]=m.u32(velB+0x10u+(uint32_t)k*4u);            // velB.m_kAngularVelocity
    // --- velA.m_kTranslationalVelocity -= cross(vRotA, avA) ---
    uint32_t p1[4], p2[4], sh[4];
    b35_q_shuf(p1, vRotA, vRotA, 0xc9); b35_q_shuf(sh, avA, avA, 0xd2); b35_q_mul(p1, p1, sh);   // vRotA.yzxw * avA.zxyw
    b35_q_shuf(p2, vRotA, vRotA, 0xd2);
    uint32_t tvA[4]; for(int k=0;k<4;++k) tvA[k]=m.u32(velA+0x0u+(uint32_t)k*4u);             // velA.transVel
    b35_q_shuf(sh, avA, avA, 0xc9); b35_q_mul(p2, p2, sh);                                    // vRotA.zxyw * avA.yzxw
    b35_q_sub(p1, p1, p2);                                                                    // cross(vRotA, avA)
    b35_q_sub(o, tvA, p1); for(int k=0;k<4;++k) m.st<uint32_t>(velA+0x0u+(uint32_t)k*4u, o[k]);
    // --- velB.m_kTranslationalVelocity -= cross(vRotB, avB) ---
    uint32_t avB_c9[4], avB_d2[4]; b35_q_shuf(avB_c9, avB, avB, 0xc9); b35_q_shuf(avB_d2, avB, avB, 0xd2);
    b35_q_shuf(p1, vRotB, vRotB, 0xd2); b35_q_mul(p1, p1, avB_c9);                            // vRotB.zxyw * avB.yzxw
    b35_q_shuf(p2, vRotB, vRotB, 0xc9); b35_q_mul(p2, p2, avB_d2);                            // vRotB.yzxw * avB.zxyw
    b35_q_sub(p2, p2, p1);                                                                    // cross(vRotB, avB)
    uint32_t tvB[4]; for(int k=0;k<4;++k) tvB[k]=m.u32(velB+0x0u+(uint32_t)k*4u);             // velB.transVel
    b35_q_sub(o, tvB, p2); for(int k=0;k<4;++k) m.st<uint32_t>(velB+0x0u+(uint32_t)k*4u, o[k]);
}

// @fnv 0x00d6b3c0 regs=esi,stack,stack args=r0x10:f,f,f ret=x87  Object_ProcessAndReturnValue(p, a1, a2) -> float(ST0). __cdecl LTCG. x87+SSE.
// LTCG: p=esi (16B vector, read+conditionally written), a1=[ebp+8], a2=[ebp+0xc] (stack floats). Probe sized p at 64B but only 16B is touched.
//   value = *p; minSq = a1*a1 (x87); sq = value*value (SSE); lenSq = (sq.y+sq.x)+sq.z (add_ss, lane 0); ratio = lenSq/minSq (x87) -> RETURN (always).
//   if (minSq < lenSq) {                                   [ordered fcom, NaN -> skip, just return ratio]
//     maxSq = a2*a2 (x87);
//     if (maxSq > lenSq)  scale = sqrt(minSq/lenSq) [host sqrt on double, per CRT rule]   [ordered, NaN -> else]
//     else                scale = (a1*a2)/lenSq;
//     *p = broadcast(scale) * value;  (SSE mulps dest=scale-broadcast) }
// x87 leaves: double + b35_x87mul/div, rf() at each fstp. compares on the float-rounded values. value read once (all 4 lanes), written once. ret=x87.
float ProcessAndReturnValue_00d6b3c0(fnvg::Mem m, fnvg::gaddr p, float a1, float a2) {
    uint32_t value[4]; for(int k=0;k<4;++k) value[k]=m.u32(p+(uint32_t)k*4u);                 // movaps [esi]
    const float minSq_f = rf(b35_x87mul((double)a1, (double)a1));                             // a1*a1 (x87)
    const uint32_t sq0=b35_sse_mul(value[0],value[0]), sq1=b35_sse_mul(value[1],value[1]), sq2=b35_sse_mul(value[2],value[2]);
    const uint32_t lenSqb = b35_sse_add(sq2, b35_sse_add(sq1, sq0));                          // (sq.y+sq.x)+sq.z, add_ss
    float lenSq_f; memcpy(&lenSq_f,&lenSqb,4);
    const float ratio_f = rf(b35_x87div((double)lenSq_f, (double)minSq_f));                   // lenSq/minSq (always returned)
    if (minSq_f < lenSq_f) {                                                                  // ordered, NaN -> skip
        const float maxSq_f = rf(b35_x87mul((double)a2, (double)a2));
        uint32_t scaleb;
        if (maxSq_f > lenSq_f) {                                                              // ordered, NaN -> else
            const float q_f = rf(b35_x87div((double)minSq_f, (double)lenSq_f));
            const float r_f = rf(sqrt((double)q_f));                                          // host sqrt (call 0xec6040), Fwd()=round-trip no-op
            memcpy(&scaleb,&r_f,4);
        } else {
            const float scale_f = rf(b35_x87div(b35_x87mul((double)a1, (double)a2), (double)lenSq_f));  // (a1*a2)/lenSq
            memcpy(&scaleb,&scale_f,4);
        }
        for (int k=0;k<4;++k) m.st<uint32_t>(p+(uint32_t)k*4u, b35_sse_mul(scaleb, value[k])); // broadcast(scale)*value
    }
    return ratio_f;
}

// @fnv 0x00d6c240 regs=ecx,stack,stack,stack args=r0x40:f,r0x90:f,r0x40:iiiiiiiiiiiiiipp,r0x40:f chain  Object_TransformVectorBundles(dest, src, ctx, out) -> void. __cdecl LTCG. SSE.
// LTCG: dest=ecx (TransformPair, m_row[0..3] @0..0x30, written; row[3] read back). src=[ebp+8] (LocalM128[], src[1..8] read). ctx=[ebp+0xc] (m_pM1 ptr@0x38, m_pM2 ptr@0x3c).
//   out=[ebp+0x10] (LocalM128[4], written; out[3] read back). Each matrix = 4 rows (a@0, b@0x10, c@0x20, row3@0x30).
// Half 1 (m_pM1): for n=3..0: v=src[n+1]; dest->m_row[n] = (v.x*a + v.y*b) + v.z*c. Then dest->m_row[3] = pM1[3] + dest->m_row[3]  (dest-first = pM1[3]).
// Half 2 (m_pM2): for n=3..0: v=src[n+5]; out[n] = (same). Then out[3] = pM2[3] + out[3].
// All SSE dest-first; matrices read ONCE before each loop (lifted reuses xmm1/2/3). HARNESS Q: dest in ecx (regs=ecx,...); ctx has 2 chained matrix
//   pointers @0x38/0x3c (words 14,15 = pp). src needs >=0x90 (src[0..8]); dest/out are r/w (row3 read-back). probe: dest 256/0, src 256/64, ctx+out 64/16.
void TransformVectorBundles_00d6c240(fnvg::Mem m, fnvg::gaddr dest, fnvg::gaddr src, fnvg::gaddr ctx, fnvg::gaddr out) {
    uint32_t a[4], b[4], c[4], v[4], row[4], m3[4];
    // --- Half 1: m_pM1, src[1..4] -> dest->m_row[0..3] ---
    const fnvg::gaddr pM1 = m.u32(ctx+0x38u);
    for(int k=0;k<4;++k) a[k]=m.u32(pM1+0x0u +(uint32_t)k*4u);
    for(int k=0;k<4;++k) b[k]=m.u32(pM1+0x10u+(uint32_t)k*4u);
    for(int k=0;k<4;++k) c[k]=m.u32(pM1+0x20u+(uint32_t)k*4u);
    for(int n=3;n>=0;--n){
        for(int k=0;k<4;++k) v[k]=m.u32(src+(uint32_t)(n+1)*0x10u+(uint32_t)k*4u);             // src[n+1]
        b35_xform_row(row, v, a, b, c);
        for(int k=0;k<4;++k) m.st<uint32_t>(dest+(uint32_t)n*0x10u+(uint32_t)k*4u, row[k]);     // dest->m_row[n]
    }
    uint32_t drow3[4]; for(int k=0;k<4;++k) drow3[k]=m.u32(dest+0x30u+(uint32_t)k*4u);          // row[3] read-back
    for(int k=0;k<4;++k) m3[k]=m.u32(pM1+0x30u+(uint32_t)k*4u);                                 // pM1[3]
    for(int k=0;k<4;++k) m.st<uint32_t>(dest+0x30u+(uint32_t)k*4u, b35_sse_add(m3[k], drow3[k]));
    // --- Half 2: m_pM2, src[5..8] -> out[0..3] ---
    const fnvg::gaddr pM2 = m.u32(ctx+0x3cu);
    for(int k=0;k<4;++k) a[k]=m.u32(pM2+0x0u +(uint32_t)k*4u);
    for(int k=0;k<4;++k) b[k]=m.u32(pM2+0x10u+(uint32_t)k*4u);
    for(int k=0;k<4;++k) c[k]=m.u32(pM2+0x20u+(uint32_t)k*4u);
    for(int n=3;n>=0;--n){
        for(int k=0;k<4;++k) v[k]=m.u32(src+(uint32_t)(n+5)*0x10u+(uint32_t)k*4u);             // src[n+5]
        b35_xform_row(row, v, a, b, c);
        for(int k=0;k<4;++k) m.st<uint32_t>(out+(uint32_t)n*0x10u+(uint32_t)k*4u, row[k]);      // out[n]
    }
    uint32_t orow3[4]; for(int k=0;k<4;++k) orow3[k]=m.u32(out+0x30u+(uint32_t)k*4u);           // out[3] read-back
    for(int k=0;k<4;++k) m3[k]=m.u32(pM2+0x30u+(uint32_t)k*4u);                                 // pM2[3]
    for(int k=0;k<4;++k) m.st<uint32_t>(out+0x30u+(uint32_t)k*4u, b35_sse_add(m3[k], orow3[k]));
}

// @fnv 0x00a2a200 args=f,r0x50:f,r0x50:f,r0x40:f ret=void  InterpolateQuaternion(interp, first, second, output) -> void. __cdecl. x87.
// QuaternionKey(first/second): value @+0x4 (4 floats). output: Quaternion @+0 (4 floats). inverse = 1 - interp.
//   out[i] = second.value[i]*interp + first.value[i]*inverse, for i=0,1,2 (x,y,z).
//   out[3] = interp*second.value[3] + inverse*first.value[3]   (w: mul operands SWAPPED vs x/y/z, per symx87 — dest-first differs on 2-NaN).
// All x87: double domain + b35_x87mul/sub/add, rf() at each fstp (each mul rounded to float before the add). adds are b35_x87add(right, left) (right=dest).
// first->value read before second->value (fault order). No branches. No regs= (all stack).
void InterpolateQuaternion_00a2a200(fnvg::Mem m, float interp, fnvg::gaddr first, fnvg::gaddr second, fnvg::gaddr output) {
    const double inv = (double)rf(b35_x87sub(1.0, (double)interp));                       // 1 - interp (fsubrp), float-rounded
    const float f0=m.f32(first+0x4u),  f1=m.f32(first+0x8u),  f2=m.f32(first+0xcu),  f3=m.f32(first+0x10u);
    const float s0=m.f32(second+0x4u), s1=m.f32(second+0x8u), s2=m.f32(second+0xcu), s3=m.f32(second+0x10u);
    m.st<float>(output+0x0u, rf(b35_x87add((double)rf(b35_x87mul((double)s0,(double)interp)), (double)rf(b35_x87mul((double)f0,inv)))));
    m.st<float>(output+0x4u, rf(b35_x87add((double)rf(b35_x87mul((double)s1,(double)interp)), (double)rf(b35_x87mul((double)f1,inv)))));
    m.st<float>(output+0x8u, rf(b35_x87add((double)rf(b35_x87mul((double)s2,(double)interp)), (double)rf(b35_x87mul((double)f2,inv)))));
    m.st<float>(output+0xcu, rf(b35_x87add((double)rf(b35_x87mul((double)interp,(double)s3)), (double)rf(b35_x87mul(inv,(double)f3)))));  // w: swapped
}

// atan2 odd-polynomial: partial = t - (t*c_f8)*t; return partial - t*((t*c_f0)*t). c_f8@0x10c92f8, c_f0@0x10c92f0 (doubles). x87 double domain, lifted op order.
static inline double b35_atan2_poly(fnvg::Mem m, double t) {
    const double c_f8 = m.f64(0x10c92f8u), c_f0 = m.f64(0x10c92f0u);
    const float partial_f = rf(b35_x87sub(t, b35_x87mul(b35_x87mul(t, c_f8), t)));   // t - (t*c_f8)*t
    const double m3 = b35_x87mul(t, b35_x87mul(b35_x87mul(t, c_f0), t));              // t * ((t*c_f0)*t)
    return b35_x87sub((double)partial_f, m3);                                        // partial - m3 (fsubr: partial is minuend)
}

// @fnv 0x00cbff80 args=f,f ret=x87  Atan2(x, y) -> float(ST0). __cdecl. x87. Self-contained polynomial atan2 (NOT host atan2; only fabs).
// ax=|x|, ay=|y| (via (double)->fabs->(float)). if (ax<=ay) [ordered, NaN->else]: t=ax/(ay+eps); result = poly(t).
//   else: t=ay/(ax+eps); result = halfPi - rf(poly(t)) [poly rounded to float first]. then if (y<0) result = pi - result; if (x<0) result = -result.
// Consts (.rdata, read directly like da8700): eps@0x10c9300, c_f8@0x10c92f8, c_f0@0x10c92f0 (all qword/double), halfPi@0x1030f38, pi@0x101ff40 (double).
// Sign checks use ORIGINAL x,y (ordered, false-on-NaN). All x87 double + b35_x87*, rf() at each fstp. ret=x87 (float in ST0).
float Atan2_00cbff80(fnvg::Mem m, float x, float y) {
    const double eps = m.f64(0x10c9300u);
    const float ax = rf(fabs((double)x)), ay = rf(fabs((double)y));
    double result_d;
    if (ax <= ay) {                                                                  // ordered, NaN -> else
        const float denom = rf(b35_x87add((double)ay, eps));                         // ay + eps (dest=ay)
        const float t = rf(b35_x87div((double)ax, (double)denom));                   // ax / denom
        result_d = b35_atan2_poly(m, (double)t);
    } else {
        const float denom = rf(b35_x87add((double)ax, eps));                         // ax + eps
        const float t = rf(b35_x87div((double)ay, (double)denom));                   // ay / denom
        const float poly_f = rf(b35_atan2_poly(m, (double)t));
        result_d = b35_x87sub(m.f64(0x1030f38u), (double)poly_f);                     // halfPi - poly
    }
    float result = rf(result_d);
    if (y < 0.0f) result = rf(b35_x87sub(m.f64(0x101ff40u), (double)result));         // pi - result (ordered)
    if (x < 0.0f) result = rf(-(double)result);                                       // -result (ordered)
    return result;
}

// @fnv 0x00a2c6a0 args=r0x70:f,f,f,f,f ret=void  NiTCBFloatKey::CalculateDVals(result, fValSub1, fValPlus1, fPreLen, fNextLen) -> void. __cdecl. x87.
// result(key): value@0x4, tension@0x8, continuity@0xc, bias@0x10, ds@0x14 (written), dd@0x18 (written). consts: 0.5@0x1011588, 2.0@0x1011590 (qword/double, .rdata).
// TCB spline derivatives. rounded(f32) leaves: dPrev=val-sub1, dNext=plus1-val, opBias=bias+1, omBias=1-bias, omTens=(1-tens)*0.5, opCont=cont+1,
//   omCont=1-cont, a=opCont*omTens, b=omTens*omCont, adj=2/(preLen+nextLen). Then the triple-products stay in DOUBLE (no round) until the poly sum:
//   poly_ds = rf( (a*omBias*dNext) + (b*opBias*dPrev) );  ds = rf( (preLen*adj) * poly_ds ).
//   poly_dd = rf( (a*opBias*dPrev) + (dNext*(omBias*b)) ); dd = rf( poly_dd * (nextLen*adj) ).
// All x87 double + b35_x87*, operand order (dest-first) + rounding points from symx87. result fields 0x4-0x10 read once (stable; writes at 0x14/0x18 don't alias).
void CalculateDVals_00a2c6a0(fnvg::Mem m, fnvg::gaddr result, float fValSub1, float fValPlus1, float fPreLen, float fNextLen) {
    const double c588 = m.f64(0x1011588u), c590 = m.f64(0x1011590u);                           // 0.5, 2.0
    const double value = (double)m.f32(result+0x4u), tens = (double)m.f32(result+0x8u),
                 cont  = (double)m.f32(result+0xcu), bias = (double)m.f32(result+0x10u);
    const float dPrev  = rf(b35_x87sub(value, (double)fValSub1));                               // value - fValSub1
    const float dNext  = rf(b35_x87sub((double)fValPlus1, value));                              // fValPlus1 - value
    const float opBias = rf(b35_x87add(bias, 1.0));                                             // bias + 1
    const float omBias = rf(b35_x87sub(1.0, bias));                                             // 1 - bias
    const float omTens = rf(b35_x87mul(b35_x87sub(1.0, tens), c588));                           // (1 - tension) * 0.5
    const float opCont = rf(b35_x87add(cont, 1.0));                                             // continuity + 1
    const float omCont = rf(b35_x87sub(1.0, cont));                                             // 1 - continuity
    const float a = rf(b35_x87mul((double)opCont, (double)omTens));                             // opCont * omTens
    const float b = rf(b35_x87mul((double)omTens, (double)omCont));                             // omTens * omCont
    const float adj = rf(b35_x87div(c590, b35_x87add((double)fPreLen, (double)fNextLen)));      // 2 / (preLen + nextLen)
    // ds
    const double A_ds = b35_x87mul(b35_x87mul((double)a, (double)omBias), (double)dNext);
    const double B_ds = b35_x87mul(b35_x87mul((double)b, (double)opBias), (double)dPrev);
    const float poly_ds = rf(b35_x87add(A_ds, B_ds));
    m.st<float>(result+0x14u, rf(b35_x87mul(b35_x87mul((double)fPreLen, (double)adj), (double)poly_ds)));
    // dd
    const double T1_dd = b35_x87mul(b35_x87mul((double)a, (double)opBias), (double)dPrev);
    const double T2_dd = b35_x87mul((double)dNext, b35_x87mul((double)omBias, (double)b));
    const float poly_dd = rf(b35_x87add(T1_dd, T2_dd));
    m.st<float>(result+0x18u, rf(b35_x87mul((double)poly_dd, b35_x87mul((double)fNextLen, (double)adj))));
}

// @fnv 0x00e4dc70 args=r0x10:f,r0x40:f,i ret=int  hkVector4::GetTriangleEdgeSignMask(point, apTriangle, void*) -> int. __thiscall (self=ecx = output). ret 0xc. SSE.
// self = output hkVector4 (written [ecx], 16B). apTriangle: v0@0, v1@0x10, v2@0x20 (hkVector4[3]). point = 16B. arg2 (void*) UNUSED (never dereferenced) -> `i`.
//   e0=v2-v1, e1=v0-v2, e2=v1-v0; n=cross(e0,e1); p1=point-v1, p2=point-v2, p0=point-v0; c0=cross(p1,e0), c1=cross(p2,e1), c2=cross(p0,e2).
//   cnX = cX * n (4 lanes); dot3 via transpose-add -> out[k]: d0,d1,d2 = cnX[2]+(cnX[1]+cnX[0]) dest-first; lane3 = cn2[3]+(cn2[3]+cn2[1]) (garbage, but stored).
//   *this = out (4 lanes). return movmskps(out<0) & 0x7 = sum_{k<3} (out[k]<0 ? 1<<k : 0)  [ordered cmpltps, NaN->false]. All SSE dest-first.
int32_t GetTriangleEdgeSignMask_00e4dc70(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr point, fnvg::gaddr apTriangle, int32_t arg2) {
    (void)arg2;
    uint32_t v0[4], v1[4], v2[4], pt[4];
    for(int k=0;k<4;++k) v2[k]=m.u32(apTriangle+0x20u+(uint32_t)k*4u);      // movaps order: v2, v1, v0, point
    for(int k=0;k<4;++k) v1[k]=m.u32(apTriangle+0x10u+(uint32_t)k*4u);
    for(int k=0;k<4;++k) v0[k]=m.u32(apTriangle+0x0u +(uint32_t)k*4u);
    for(int k=0;k<4;++k) pt[k]=m.u32(point+(uint32_t)k*4u);
    uint32_t e0[4], e1[4], e2[4], n[4], p0[4], p1[4], p2[4], c0[4], c1[4], c2[4], cn0[4], cn1[4], cn2[4], out[4];
    for(int k=0;k<4;++k){ e0[k]=b35_sse_sub(v2[k],v1[k]); e1[k]=b35_sse_sub(v0[k],v2[k]); e2[k]=b35_sse_sub(v1[k],v0[k]); }
    b35_cross(n, e0, e1);
    for(int k=0;k<4;++k){ p1[k]=b35_sse_sub(pt[k],v1[k]); p2[k]=b35_sse_sub(pt[k],v2[k]); p0[k]=b35_sse_sub(pt[k],v0[k]); }
    b35_cross(c0, p1, e0); b35_cross(c1, p2, e1); b35_cross(c2, p0, e2);
    for(int k=0;k<4;++k){ cn0[k]=b35_sse_mul(c0[k],n[k]); cn1[k]=b35_sse_mul(c1[k],n[k]); cn2[k]=b35_sse_mul(c2[k],n[k]); }
    out[0]=b35_sse_add(cn0[2], b35_sse_add(cn0[1],cn0[0]));                 // dot3(c0,n)
    out[1]=b35_sse_add(cn1[2], b35_sse_add(cn1[1],cn1[0]));                 // dot3(c1,n)
    out[2]=b35_sse_add(cn2[2], b35_sse_add(cn2[1],cn2[0]));                 // dot3(c2,n)
    out[3]=b35_sse_add(cn2[3], b35_sse_add(cn2[3],cn2[1]));                 // lane3 (transpose artifact, stored)
    for(int k=0;k<4;++k) m.st<uint32_t>(self+(uint32_t)k*4u, out[k]);       // *this = out
    int32_t mask=0;
    for(int k=0;k<3;++k){ float f; memcpy(&f,&out[k],4); if (f < 0.0f) mask |= (1<<k); }  // movmskps(<0)&0x7
    return mask;
}

// @fnv 0x00e9d070 args=f,r0x80:f,r0x30:f,r0x80:f,r0x30:f ret=u8  NiHalfSpaceBV::HalfSpaceHalfSpaceTestIntersect(fTime, kABV0, kV0, kABV1, kV1) -> bool. __cdecl. x87.
// kABV0/kABV1 = half-space (plane normal.x@+4,y@+8,z@+0xc, m_fConstant@+0x10). kV0/kV1 = NiPoint3 (x@0,y@4,z@8). const @0x10cb650 (double .rdata) = (double)-0.999999f.
//   fDot = nb.y*na.y + na.x*nb.x + nb.z*na.z; if (fDot > const) return true  [ordered, NaN->continue].
//   if (na.const <= -nb.const) return true  [ordered, NaN->continue].  vDelta = kV1 - kV0 (read ONLY on this path).
//   fT2 = na.x*vdx + na.y*vdy + na.z*vdz; if (fT2 <= 0) return false  [ordered, NaN->continue].
//   return na.const <= fT2*fTime - nb.const  [final RHS compared in double, NOT rounded; ordered, NaN->false].
// All x87 double + b35_x87*, rf() at each fstp. normals read up front; constants after the fDot check; kV reads not hoisted above the guards. ret=u8.
bool HalfSpaceHalfSpaceTestIntersect_00e9d070(fnvg::Mem m, float fTime, fnvg::gaddr kABV0, fnvg::gaddr kV0, fnvg::gaddr kABV1, fnvg::gaddr kV1) {
    const double nbx=(double)m.f32(kABV1+0x4u), nby=(double)m.f32(kABV1+0x8u), nbz=(double)m.f32(kABV1+0xcu);
    const double nax=(double)m.f32(kABV0+0x4u), nay=(double)m.f32(kABV0+0x8u), naz=(double)m.f32(kABV0+0xcu);
    const float fDot = rf(b35_x87add(b35_x87add(b35_x87mul(nby,nay), b35_x87mul(nax,nbx)), b35_x87mul(nbz,naz)));
    if ((double)fDot > m.f64(0x10cb650u)) return true;                                  // ordered, NaN -> continue
    const double na_c=(double)m.f32(kABV0+0x10u), nb_c=(double)m.f32(kABV1+0x10u);
    if (na_c <= -nb_c) return true;                                                     // ordered, NaN -> continue
    const float vdx=rf(b35_x87sub((double)m.f32(kV1+0x0u), (double)m.f32(kV0+0x0u)));   // kV1 - kV0 (this path only)
    const float vdy=rf(b35_x87sub((double)m.f32(kV1+0x4u), (double)m.f32(kV0+0x4u)));
    const float vdz=rf(b35_x87sub((double)m.f32(kV1+0x8u), (double)m.f32(kV0+0x8u)));
    const float fT2 = rf(b35_x87add(b35_x87add(b35_x87mul(nax,(double)vdx), b35_x87mul(nay,(double)vdy)), b35_x87mul(naz,(double)vdz)));
    if (fT2 <= 0.0f) return false;                                                      // ordered, NaN -> continue
    const double rhs = b35_x87sub(b35_x87mul((double)fT2, (double)fTime), nb_c);        // fT2*fTime - nb.const (double, not rounded)
    return na_c <= rhs;                                                                 // ordered, NaN -> false
}

// Case00 per-axis clamp: kv=kBox.value[idx], ext=box.extent[idx]. if (kv < -ext){d=kv+ext; *i2+=d*d; kBox.value[idx]=-ext;}
//   else if (kv > ext){d=kv-ext; *i2+=d*d; kBox.value[idx]=ext;}. Ordered compares (NaN->no clamp). d*d stays double before +*i2; rf at each store.
static inline void b35_case00_clamp(fnvg::Mem m, fnvg::gaddr kBox, fnvg::gaddr box, fnvg::gaddr i2, uint32_t idx) {
    const double kv = (double)m.f32(kBox + idx*4u);
    const double ext = (double)m.f32(box + 0x30u + idx*4u);
    if (kv < -ext) {                                                                   // kBox.value[idx] < -extent[idx]  (ordered)
        const float d = rf(b35_x87add(kv, ext));                                       // kv + ext
        m.st<float>(i2, rf(b35_x87add(b35_x87mul((double)d,(double)d), (double)m.f32(i2))));  // *i2 += d*d
        m.st<float>(kBox + idx*4u, rf(-ext));                                          // = -extent
    } else if (kv > ext) {                                                             // kBox.value[idx] > extent[idx]  (ordered)
        const float d = rf(b35_x87sub(kv, ext));                                       // kv - ext
        m.st<float>(i2, rf(b35_x87add(b35_x87mul((double)d,(double)d), (double)m.f32(i2))));
        m.st<float>(kBox + idx*4u, rf(ext));                                           // = extent
    }
}

// @fnv 0x00eb5010 regs=ecx,esi,edi,ebx,stack,stack,stack,stack args=r0x30:f,l,l,r0x4:f,r0x40:f,l,r0x30:f,r0x4:f ret=void  Case00(kBox,i0,i1,i2,box,axis0,fLParam,rfSqrDist). __cdecl LTCG. x87.
// i0/i1/axis0 use the `l` (lane-index 0..3) kind so accesses stay in-region (index 3 lands in the 0x30 regions; dup/equal indices fine). NO dummy slot (engine-port, 2026-12-01).
// LTCG regs: kBox=ecx, i0=esi, i1=edi, i2=ebx (float* accumulator). Stack: box=[esp+4] (rkPnt.value, ExtentBox*), axis0=[esp+8] (rkDir.value — 4 bytes, delta is a LOCAL not an arg),
//   then `push ebp` shifts the rest: fLParam=post-push[esp+0x10]=orig[esp+0xc] (AxisValues*), rfSqrDist=post-push[esp+0x14]=orig[esp+0x10] (float*). 4 consecutive stack args, no gap.
//   kBox.value[k] @kBox+4k; box.extent[k] @box+0x30+4k; fLParam.value[k] @fLParam+4k.
// *rfSqrDist = (extent[axis0] - kBox.value[axis0]) / fLParam.value[axis0]  (sub,div double, one rounding); kBox.value[axis0] = extent[axis0];
//   then clamp axis i0, then axis i1 (i1 sees i0's *i2 update). All x87 double + b35_x87*, rf at stores.
void Case00_00eb5010(fnvg::Mem m, fnvg::gaddr kBox, int32_t i0, int32_t i1, fnvg::gaddr i2, fnvg::gaddr box, int32_t axis0, fnvg::gaddr fLParam, fnvg::gaddr rfSqrDist) {
    const uint32_t a = (uint32_t)axis0;
    const double ext_a = (double)m.f32(box + 0x30u + a*4u);
    const double kv_a  = (double)m.f32(kBox + a*4u);
    const double flp_a = (double)m.f32(fLParam + a*4u);
    m.st<float>(rfSqrDist, rf(b35_x87div(b35_x87sub(ext_a, kv_a), flp_a)));             // (extent - value) / fLParam  (axis0)
    m.st<float>(kBox + a*4u, rf((double)m.f32(box + 0x30u + a*4u)));                     // kBox.value[axis0] = extent[axis0] (re-read)
    b35_case00_clamp(m, kBox, box, i2, (uint32_t)i0);                                    // clamp axis i0
    b35_case00_clamp(m, kBox, box, i2, (uint32_t)i1);                                    // clamp axis i1 (sees i0's *i2 update)
}

// @fnv 0x00cacc50 args=r0x30:f,r0x14:iiiip,r0x10:f,r0x10:f chain ret=x87  hkpCharacterProxy::moveToLinearCastHitPosition(output, castCollector, castInput, position) -> float(ST0). __thiscall (self=ecx). ret 0x10. x87+SSE.
// self->m58 @0x58. output(arg0): v @0 (16B), m20 @0x20. castCollector(arg1): m10 ptr @0x10 -> q (m0c @0xc, m10 vector @0x10). castInput/position (arg2/3): 16B vectors (position read+written).
//   len = sqrtss(dot3(v,v)); fDot = dot3(q->m10, v); t1 = fDot/len; u = f58 / -t1; r = qc - u/len; r = clamp01(r) [Mn then Mx, ordered].
//   position = (DAT - splat(r))*position + castInput*splat(r)  [DAT @0x10ec7f0 .rdata, SSE dest-first]. return output->m20 * r. (ret=x87)
// x87 leaves double + b35_x87div/sub/mul, rf at each fstp; SSE dot/lerp via b35_sse + b35_sqrtss. clamp: minR=(r<1)?r:1 (NaN->1); rC=(minR<0)?0:minR.
// HARNESS Q: probe incomplete (this 92B + only 2 of 4 param regions). castCollector needs m10 ptr @0x10 chained to q (r0x14:iiiip + chain). Confirm fill.
float moveToLinearCastHitPosition_00cacc50(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr output, fnvg::gaddr castCollector, fnvg::gaddr castInput, fnvg::gaddr position) {
    uint32_t v[4]; for(int k=0;k<4;++k) v[k]=m.u32(output+(uint32_t)k*4u);               // output->v
    const fnvg::gaddr q = m.u32(castCollector+0x10u);                                    // castCollector->m10
    const double qc  = (double)m.f32(q+0xcu);                                            // q->m0c
    const double f58 = (double)m.f32(self+0x58u);                                        // self->m58
    uint32_t vv[4]; for(int k=0;k<4;++k) vv[k]=b35_sse_mul(v[k], v[k]);
    const uint32_t lenb = b35_sqrtss(b35_sse_add(vv[2], b35_sse_add(vv[1], vv[0])));      // sqrt(dot3(v,v))
    float len_f; memcpy(&len_f,&lenb,4);
    uint32_t qm[4]; for(int k=0;k<4;++k) qm[k]=m.u32(q+0x10u+(uint32_t)k*4u);             // q->m10 vector
    uint32_t qmv[4]; for(int k=0;k<4;++k) qmv[k]=b35_sse_mul(qm[k], v[k]);
    const uint32_t fDotb = b35_sse_add(qmv[2], b35_sse_add(qmv[1], qmv[0]));              // dot3(q->m10, v)
    float fDot_f; memcpy(&fDot_f,&fDotb,4);
    const float t1_f = rf(b35_x87div((double)fDot_f, (double)len_f));                     // fDot / len
    const float u_f  = rf(b35_x87div(f58, -(double)t1_f));                                // f58 / -t1
    const float r_f  = rf(b35_x87sub(qc, b35_x87div((double)u_f, (double)len_f)));        // qc - u/len
    const float minR = (r_f < 1.0f) ? r_f : 1.0f;                                         // Mn(r,1), ordered NaN->1
    const float rC   = (minR < 0.0f) ? 0.0f : minR;                                       // Mx(0,minR), ordered
    uint32_t rCb; memcpy(&rCb,&rC,4);
    uint32_t dat[4], pos[4], ci[4];                                                       // lerp: read all before store
    for(int k=0;k<4;++k){ dat[k]=m.u32(0x10ec7f0u+(uint32_t)k*4u); pos[k]=m.u32(position+(uint32_t)k*4u); ci[k]=m.u32(castInput+(uint32_t)k*4u); }
    for(int k=0;k<4;++k) m.st<uint32_t>(position+(uint32_t)k*4u, b35_sse_add(b35_sse_mul(b35_sse_sub(dat[k],rCb), pos[k]), b35_sse_mul(ci[k], rCb)));
    return rf(b35_x87mul((double)m.f32(output+0x20u), (double)rC));                       // output->m20 * r
}

}  // namespace fnvg::hand
