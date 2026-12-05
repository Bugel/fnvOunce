// Guest-layout hand-port batch 30 (Claude's set) — x86-EXACT (option B): SSE dest-first NaN + 0xffc00000 default; x87
// larger-significand NaN (tie->dest) + 0xfff8...; minps/maxps keep the SOURCE operand on any NaN; an x87 fld/fstp
// passthrough quiets an sNaN (store rf((double)pick)); dead/masked lanes zero-init + lane loops unrolled (mutation gate);
// never-cache; noself for a __cdecl decomp-method; ret=u8 for plain bool, explicit sret form for hkBool with args=.
// Ground truth = lifted + symx87 in guest_hand_batch30.md. g++ 14.2 x86-64 -O2 -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>
#include <string.h>

namespace fnvg::hand {

using fnvg::rf;

struct V16b30 { uint32_t w[4]; };

// x87 x86-exact binary op (larger significand of two NaNs, tie -> dest/left; one NaN -> it; invalid -> 0xfff8...).
static inline bool   b30_dnan(double d){ uint64_t u; memcpy(&u,&d,8); return (u & 0x7fffffffffffffffull) > 0x7ff0000000000000ull; }
static inline double b30_x87pick(double a, double b){
    uint64_t ba, bv; memcpy(&ba,&a,8); memcpy(&bv,&b,8);
    const bool na = b30_dnan(a), nb = b30_dnan(b);
    uint64_t w = (na && nb) ? (((bv & 0x000fffffffffffffull) > (ba & 0x000fffffffffffffull)) ? bv : ba)
                            : (na ? ba : bv);
    w |= 0x0008000000000000ull;
    double r; memcpy(&r,&w,8); return r;
}
static inline double b30_x87fix(double r){ if (b30_dnan(r)){ uint64_t w=0xfff8000000000000ull; double d; memcpy(&d,&w,8); return d; } return r; }
static inline double b30_x87mul(double a, double b){ return (b30_dnan(a)||b30_dnan(b)) ? b30_x87pick(a,b) : b30_x87fix(a*b); }
static inline double b30_x87add(double a, double b){ return (b30_dnan(a)||b30_dnan(b)) ? b30_x87pick(a,b) : b30_x87fix(a+b); }
static inline double b30_x87sub(double a, double b){ return (b30_dnan(a)||b30_dnan(b)) ? b30_x87pick(a,b) : b30_x87fix(a-b); }
static inline double b30_x87div(double a, double b){ return (b30_dnan(a)||b30_dnan(b)) ? b30_x87pick(a,b) : b30_x87fix(a/b); }
// __ftol2 (float->int cast, round-toward-zero CW): truncate to int64; NaN/out-of-int64-range -> 0x8000000000000000; low 32 = eax.
static inline int32_t b30_ftol(double x){
    if (!(x >= -9223372036854775808.0 && x < 9223372036854775808.0)) return 0;
    return (int32_t)(int64_t)x;
}

// SSE lane op, x86-exact (dest(first) NaN quieted, else src NaN quieted, else op; invalid -> 0xffc00000). op 0=add,1=sub,2=mul,3=div.
static inline bool     b30_fnan(float f){ uint32_t u; memcpy(&u,&f,4); return (u & 0x7fffffffu) > 0x7f800000u; }
static inline uint32_t b30_sse(uint32_t da, uint32_t sb, int op){
    float a, b; memcpy(&a,&da,4); memcpy(&b,&sb,4);
    if (b30_fnan(a)) return da | 0x00400000u;
    if (b30_fnan(b)) return sb | 0x00400000u;
    const float r = (op == 0) ? (a + b) : (op == 1) ? (a - b) : (op == 2) ? (a * b) : (a / b);
    if (b30_fnan(r)) return 0xffc00000u;
    uint32_t rb; memcpy(&rb,&r,4); return rb;
}
static inline uint32_t b30_sse_add(uint32_t a, uint32_t b){ return b30_sse(a,b,0); }
static inline uint32_t b30_sse_sub(uint32_t a, uint32_t b){ return b30_sse(a,b,1); }
static inline uint32_t b30_sse_mul(uint32_t a, uint32_t b){ return b30_sse(a,b,2); }
static inline uint32_t b30_sse_div(uint32_t a, uint32_t b){ return b30_sse(a,b,3); }
// MINPS/MAXPS: dst,src -> (dst<src)?dst:src / (dst>src)?dst:src; a NaN in either OR a ±0 tie -> src wins (hardware).
static inline uint32_t b30_minps(uint32_t dst, uint32_t src){ float a,b; memcpy(&a,&dst,4); memcpy(&b,&src,4); return (a < b) ? dst : src; }
static inline uint32_t b30_maxps(uint32_t dst, uint32_t src){ float a,b; memcpy(&a,&dst,4); memcpy(&b,&src,4); return (a > b) ? dst : src; }
// RSQRTPS/RSQRTSS modeled as EXACT 1.0f/sqrtf(x); NaN -> quieted input; negative -> 0xffc00000; +0 -> +inf.
static inline uint32_t b30_rsqrt(uint32_t xb){ float x; memcpy(&x,&xb,4); const float r = 1.0f / sqrtf(x); uint32_t rb; memcpy(&rb,&r,4); return rb; }
// sign of cmpltps(x,0) lane: true if the float stored in `bits` is < 0.0 (NaN -> false, faithful ordered compare).
static inline bool b30_ltz(uint32_t bits){ float f; memcpy(&f, &bits, 4); return f < 0.0f; }
// RCPPS modeled as EXACT 1.0f/s (like b30_rsqrt): NaN input -> quieted (sign preserved); +0->+inf, -0->-inf, +inf->+0, -inf->-0.
// (Sign-exact: 1.0f/s carries the sign of s in every case, matching rcpps. Magnitude assumes the oracle models rcpps exact.)
static inline uint32_t b30_rcp(uint32_t sb){ float s; memcpy(&s,&sb,4); if (b30_fnan(s)) return sb | 0x00400000u; const float r = 1.0f / s; uint32_t rb; memcpy(&rb,&r,4); return rb; }
// ComputeWheelAabb 4-lane min/max RMW helpers (shared; kept OUT of the @fnv block so the entry is first after its comment).
static inline void b30_e42_min4(fnvg::Mem m, fnvg::gaddr d, uint32_t s0,uint32_t s1,uint32_t s2,uint32_t s3){
    m.st<uint32_t>(d+0x0u,b30_minps(m.u32(d+0x0u),s0)); m.st<uint32_t>(d+0x4u,b30_minps(m.u32(d+0x4u),s1));
    m.st<uint32_t>(d+0x8u,b30_minps(m.u32(d+0x8u),s2)); m.st<uint32_t>(d+0xcu,b30_minps(m.u32(d+0xcu),s3)); }
static inline void b30_e42_max4(fnvg::Mem m, fnvg::gaddr d, uint32_t s0,uint32_t s1,uint32_t s2,uint32_t s3){
    m.st<uint32_t>(d+0x0u,b30_maxps(m.u32(d+0x0u),s0)); m.st<uint32_t>(d+0x4u,b30_maxps(m.u32(d+0x4u),s1));
    m.st<uint32_t>(d+0x8u,b30_maxps(m.u32(d+0x8u),s2)); m.st<uint32_t>(d+0xcu,b30_maxps(m.u32(d+0xcu),s3)); }

// @fnv 0x00a26a50 ret=u16 args=r0x4:i,i  UpdateState(unsigned int* puiValue, unsigned int angle) -> unsigned short(AX). __thiscall (self=ecx, unused). x87. ret 0x8.
// DEAD-CODE NOTE: the exe computes usResult = (u16)(*puiValue * (sin(angle*deg2rad) + C1) / C2) and stores it to [ebp-0x4],
// but that store is UNCONDITIONALLY overwritten by the angle%360 branch below on EVERY path (verified across all 3 lifted
// paths at 0067e727/add/aeb). The sin computation writes no guest memory and its fistp/sin cannot fault, so it has ZERO
// observable effect on the return value or memory. Omitted so the mutation gate has no un-killable survivors. self is stored
// to a dead local and never read. remainder = angle % 360 (UNSIGNED `div ecx`), so it is always in [0,359] and the signed
// `>= 0` test (jl) is always true; the condition reduces to remainder < 180. Returns low 16 of *puiValue, or 0. ret in AX only.
uint16_t UpdateState_00a26a50(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr puiValue, uint32_t angle) {
    (void)self;                                           // stored to [ebp-0xc], never used
    m.touch(puiValue, 4);                                 // mov ecx,[eax] @00a26a5c — UNCONDITIONAL read (faults on bad ptr), fed only dead arithmetic; m.touch so -O2 can't drop the fault
    const uint32_t remainder = angle % 360u;              // xor edx,edx; mov ecx,0x168; div ecx  (unsigned)
    if (remainder < 180u) return m.u16(puiValue);         // mov ax, word ptr [puiValue] @00a26ae2 -> low 16 of *puiValue (re-read)
    return 0u;                                             // xor cx,cx
}

// @fnv 0x00a9a760  NiBSPNode::UpdateWorldPlane() -> void. __thiscall (self=ecx). x87. ret 0x0.
// (NO size= — the decomp has a real 204-byte layout with 61 float leaves; a bare size= would build a synthetic all-INT self.
//  size= is only for shells with no layout. Rule: drop size= whenever the decomp layout is real.)
// normal = m_kWorld.m_Rotate(3x3) * m_pSphere.m_kCenter; store normal -> this+0xbc/0xc0/0xc4; plane constant = translate .
// normal + m_fScale*m_fRadius -> this+0xc8. Inline-float fields (no pointer chase). Reads at 0x68..0xb8, writes at 0xbc..0xc8
// (disjoint -> no aliasing; read all, then store). Center = {0xac,0xb0,0xb4}; matrix rows feed each normal lane; translate =
// {0x8c,0x90,0x94}; scale=0xb8, radius=0x98. PER-OP ROUNDING: each normal lane rf'd (fstp->float temp) before the dot; the dot
// is rf'd before +scale*radius; the final sum rf'd. Products stay x87-double. Operand order + faddp dest = first, from the
// lifted (e.g. normal.x = (M6c*cy + cx*M68) + M70*cz). All x87 ops via b30_x87* (NaN larger-significand).
void UpdateWorldPlane_00a9a760(fnvg::Mem m, fnvg::gaddr self) {
    const fnvg::gaddr t = self;
    const double cx = (double)m.f32(t + 0xacu), cy = (double)m.f32(t + 0xb0u), cz = (double)m.f32(t + 0xb4u);  // m_kCenter
    const float A = rf(b30_x87add(b30_x87add(b30_x87mul((double)m.f32(t + 0x6cu), cy),            // normal.x -> 0xbc
                                             b30_x87mul(cx, (double)m.f32(t + 0x68u))),
                                  b30_x87mul((double)m.f32(t + 0x70u), cz)));
    const float B = rf(b30_x87add(b30_x87add(b30_x87mul((double)m.f32(t + 0x74u), cx),            // normal.y -> 0xc0
                                             b30_x87mul((double)m.f32(t + 0x78u), cy)),
                                  b30_x87mul((double)m.f32(t + 0x7cu), cz)));
    const float C = rf(b30_x87add(b30_x87add(b30_x87mul((double)m.f32(t + 0x80u), cx),            // normal.z -> 0xc4
                                             b30_x87mul((double)m.f32(t + 0x84u), cy)),
                                  b30_x87mul((double)m.f32(t + 0x88u), cz)));
    const float dotT = rf(b30_x87add(b30_x87add(b30_x87mul((double)m.f32(t + 0x90u), (double)B),  // translate . normal
                                                b30_x87mul((double)m.f32(t + 0x8cu), (double)A)),
                                     b30_x87mul((double)m.f32(t + 0x94u), (double)C)));
    const float cst = rf(b30_x87add((double)dotT,                                                 // + m_fScale*m_fRadius
                                    b30_x87mul((double)m.f32(t + 0xb8u), (double)m.f32(t + 0x98u))));
    m.st<float>(t + 0xbcu, A);
    m.st<float>(t + 0xc0u, B);
    m.st<float>(t + 0xc4u, C);
    m.st<float>(t + 0xc8u, cst);
}

// @fnv 0x00de4e20 args=r0x40:f  hkDisplayPlane_createPlanePoints(Vec4* out) -> void. __thiscall (self=ecx). SSE. ret 0x4.
// Builds a plane quad. A=self+0x60 (m_kPointA), p=self+0x70 (m_p), B=self+0x80 (m_kPointB), q=self+0x90 (m_q). out is a 4x16B
// array. cross = shuf(B,0xd2)*shuf(A,0xc9) - shuf(B,0xc9)*shuf(A,0xd2) (per-lane, dest-first: sub dest=1st product, each mul
// dest=1st operand). Then store p -> out[0..3]; t0 = q*cross; t1 = q*B(re-read); out[0]=(p+t0)+t1, out[1]=(p+t0)-t1,
// out[2]=(p-t0)+t1, out[3]=(p-t0)-t1. ORDER/aliasing: the exe stores p to all 4 out slots BEFORE reading q and the 2nd B, and
// re-reads self+0x70 per p-store and self+0x80 for t1 — so an out overlapping self's vectors sees the p-stores. Reproduced
// exactly: A,B1 captured up front (cross), p-stores next (re-read self+0x70 each), then q, then B2, then accumulate (out[k]
// read fresh). movaps copies are raw (no quieting); arithmetic via b30_sse_* (dest-first NaN). shuf(v,0xc9)={v1,v2,v0,v3}, shuf(v,0xd2)={v2,v0,v1,v3}.
void hkDisplayPlane_createPlanePoints_00de4e20(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr out) {
    const uint32_t A0=m.u32(self+0x60u),A1=m.u32(self+0x64u),A2=m.u32(self+0x68u),A3=m.u32(self+0x6cu);  // m_kPointA
    const uint32_t B0=m.u32(self+0x80u),B1=m.u32(self+0x84u),B2=m.u32(self+0x88u),B3=m.u32(self+0x8cu);  // m_kPointB (1st read, cross)
    const uint32_t cr0 = b30_sse_sub(b30_sse_mul(B2,A1), b30_sse_mul(B1,A2));   // cross = shuf(B,d2)*shuf(A,c9) - shuf(B,c9)*shuf(A,d2)
    const uint32_t cr1 = b30_sse_sub(b30_sse_mul(B0,A2), b30_sse_mul(B2,A0));
    const uint32_t cr2 = b30_sse_sub(b30_sse_mul(B1,A0), b30_sse_mul(B0,A1));
    const uint32_t cr3 = b30_sse_sub(b30_sse_mul(B3,A3), b30_sse_mul(B3,A3));
    for (uint32_t k = 0; k < 4u; ++k) {                                        // store m_p -> out[0..3], re-reading self+0x70 each time
        const fnvg::gaddr d = out + k * 0x10u;
        m.st<uint32_t>(d+0x0u, m.u32(self+0x70u)); m.st<uint32_t>(d+0x4u, m.u32(self+0x74u));
        m.st<uint32_t>(d+0x8u, m.u32(self+0x78u)); m.st<uint32_t>(d+0xcu, m.u32(self+0x7cu));
    }
    const uint32_t q0=m.u32(self+0x90u),q1=m.u32(self+0x94u),q2=m.u32(self+0x98u),q3=m.u32(self+0x9cu);  // m_q (after p-stores)
    const uint32_t t00=b30_sse_mul(q0,cr0),t01=b30_sse_mul(q1,cr1),t02=b30_sse_mul(q2,cr2),t03=b30_sse_mul(q3,cr3);  // t0 = q*cross
    const uint32_t C0=m.u32(self+0x80u),C1=m.u32(self+0x84u),C2=m.u32(self+0x88u),C3=m.u32(self+0x8cu);  // m_kPointB (2nd read, for t1)
    const uint32_t t10=b30_sse_mul(q0,C0),t11=b30_sse_mul(q1,C1),t12=b30_sse_mul(q2,C2),t13=b30_sse_mul(q3,C3);      // t1 = q*B
    // out[0] = (p + t0) + t1
    { const fnvg::gaddr d=out+0x00u; const uint32_t p0=m.u32(d+0x0u),p1=m.u32(d+0x4u),p2=m.u32(d+0x8u),p3=m.u32(d+0xcu);
      m.st<uint32_t>(d+0x0u,b30_sse_add(b30_sse_add(p0,t00),t10)); m.st<uint32_t>(d+0x4u,b30_sse_add(b30_sse_add(p1,t01),t11));
      m.st<uint32_t>(d+0x8u,b30_sse_add(b30_sse_add(p2,t02),t12)); m.st<uint32_t>(d+0xcu,b30_sse_add(b30_sse_add(p3,t03),t13)); }
    // out[1] = (p + t0) - t1
    { const fnvg::gaddr d=out+0x10u; const uint32_t p0=m.u32(d+0x0u),p1=m.u32(d+0x4u),p2=m.u32(d+0x8u),p3=m.u32(d+0xcu);
      m.st<uint32_t>(d+0x0u,b30_sse_sub(b30_sse_add(p0,t00),t10)); m.st<uint32_t>(d+0x4u,b30_sse_sub(b30_sse_add(p1,t01),t11));
      m.st<uint32_t>(d+0x8u,b30_sse_sub(b30_sse_add(p2,t02),t12)); m.st<uint32_t>(d+0xcu,b30_sse_sub(b30_sse_add(p3,t03),t13)); }
    // out[2] = (p - t0) + t1
    { const fnvg::gaddr d=out+0x20u; const uint32_t p0=m.u32(d+0x0u),p1=m.u32(d+0x4u),p2=m.u32(d+0x8u),p3=m.u32(d+0xcu);
      m.st<uint32_t>(d+0x0u,b30_sse_add(b30_sse_sub(p0,t00),t10)); m.st<uint32_t>(d+0x4u,b30_sse_add(b30_sse_sub(p1,t01),t11));
      m.st<uint32_t>(d+0x8u,b30_sse_add(b30_sse_sub(p2,t02),t12)); m.st<uint32_t>(d+0xcu,b30_sse_add(b30_sse_sub(p3,t03),t13)); }
    // out[3] = (p - t0) - t1
    { const fnvg::gaddr d=out+0x30u; const uint32_t p0=m.u32(d+0x0u),p1=m.u32(d+0x4u),p2=m.u32(d+0x8u),p3=m.u32(d+0xcu);
      m.st<uint32_t>(d+0x0u,b30_sse_sub(b30_sse_sub(p0,t00),t10)); m.st<uint32_t>(d+0x4u,b30_sse_sub(b30_sse_sub(p1,t01),t11));
      m.st<uint32_t>(d+0x8u,b30_sse_sub(b30_sse_sub(p2,t02),t12)); m.st<uint32_t>(d+0xcu,b30_sse_sub(b30_sse_sub(p3,t03),t13)); }
}

// @fnv 0x00e3b680 regs=stack,eax,edx args=r0x10:f,r0x10:f,r0x10:f  Object_UpdateFields(const Vec4& b, const Vec4& a, Vec4& r) -> void. __cdecl+custom regs. SSE. ret 0x0.
// CUSTOM ABI: a=EAX, r=EDX (both register inputs), b=[ebp+8] (stack). Quaternion-style product with a sign fix, all SSE (dest-
// first NaN). Block1 r = cross: c0=shuf(b,0xc9)*shuf(a,0xd2), c1=shuf(b,0xd2)*shuf(a,0xc9), r=c0-c1. Block2 r += a.w*b
// (dest=a.w*b). Block3 r -= b.w*a (dest=r); then r += r (double). Block4 p=b*a, q=shuf(p,0x4e)+p, w=shuf(q,0xb1)+q; if the
// SIGN BIT of w.x is set (movmskps&1 = raw bit31, not a float compare) r = r ^ DAT_010c44d0 (negate). ORDER/aliasing: `r`(edx)
// is stored at the end of blocks 1,2,3 (and cond. 4) and a/b are RE-READ fresh each block via movaps[eax]/[ecx] AFTER those
// stores — so an r overlapping a or b sees the prior store. Reproduced: the running r stays in registers (r1/r2/r4 locals) and
// is NOT read back from [edx]; only a,b are re-read per block. movaps/shuffles raw; arith via b30_sse_*.
// shuf(v,0xc9)={v1,v2,v0,v3}, 0xd2={v2,v0,v1,v3}, 0x4e={v2,v3,v0,v1}, 0xb1={v1,v0,v3,v2}, 0xff/0x0 -> broadcast a lane.
void Object_UpdateFields_00e3b680(fnvg::Mem m, fnvg::gaddr b, fnvg::gaddr a, fnvg::gaddr r) {
    // Block 1: r1 = c0 - c1 (cross)
    uint32_t a0=m.u32(a+0x0u),a1=m.u32(a+0x4u),a2=m.u32(a+0x8u),a3=m.u32(a+0xcu);
    uint32_t b0=m.u32(b+0x0u),b1=m.u32(b+0x4u),b2=m.u32(b+0x8u),b3=m.u32(b+0xcu);
    const uint32_t r1_0=b30_sse_sub(b30_sse_mul(b1,a2), b30_sse_mul(b2,a1));   // c0=shuf(b,c9)*shuf(a,d2); c1=shuf(b,d2)*shuf(a,c9)
    const uint32_t r1_1=b30_sse_sub(b30_sse_mul(b2,a0), b30_sse_mul(b0,a2));
    const uint32_t r1_2=b30_sse_sub(b30_sse_mul(b0,a1), b30_sse_mul(b1,a0));
    const uint32_t r1_3=b30_sse_sub(b30_sse_mul(b3,a3), b30_sse_mul(b3,a3));
    m.st<uint32_t>(r+0x0u,r1_0); m.st<uint32_t>(r+0x4u,r1_1); m.st<uint32_t>(r+0x8u,r1_2); m.st<uint32_t>(r+0xcu,r1_3);
    // Block 2: r2 = (a.w * b) + r1   (re-read a,b)
    a0=m.u32(a+0x0u);a1=m.u32(a+0x4u);a2=m.u32(a+0x8u);a3=m.u32(a+0xcu);
    b0=m.u32(b+0x0u);b1=m.u32(b+0x4u);b2=m.u32(b+0x8u);b3=m.u32(b+0xcu);
    const uint32_t r2_0=b30_sse_add(b30_sse_mul(a3,b0), r1_0);                 // dest = a.w*b
    const uint32_t r2_1=b30_sse_add(b30_sse_mul(a3,b1), r1_1);
    const uint32_t r2_2=b30_sse_add(b30_sse_mul(a3,b2), r1_2);
    const uint32_t r2_3=b30_sse_add(b30_sse_mul(a3,b3), r1_3);
    m.st<uint32_t>(r+0x0u,r2_0); m.st<uint32_t>(r+0x4u,r2_1); m.st<uint32_t>(r+0x8u,r2_2); m.st<uint32_t>(r+0xcu,r2_3);
    // Block 3: r3 = r2 - (b.w * a); r4 = r3 + r3   (re-read b then a)
    b0=m.u32(b+0x0u);b1=m.u32(b+0x4u);b2=m.u32(b+0x8u);b3=m.u32(b+0xcu);
    a0=m.u32(a+0x0u);a1=m.u32(a+0x4u);a2=m.u32(a+0x8u);a3=m.u32(a+0xcu);
    const uint32_t r3_0=b30_sse_sub(r2_0, b30_sse_mul(b3,a0));                 // dest = r2 ; bw*a dest = b.w
    const uint32_t r3_1=b30_sse_sub(r2_1, b30_sse_mul(b3,a1));
    const uint32_t r3_2=b30_sse_sub(r2_2, b30_sse_mul(b3,a2));
    const uint32_t r3_3=b30_sse_sub(r2_3, b30_sse_mul(b3,a3));
    const uint32_t r4_0=b30_sse_add(r3_0,r3_0), r4_1=b30_sse_add(r3_1,r3_1), r4_2=b30_sse_add(r3_2,r3_2), r4_3=b30_sse_add(r3_3,r3_3);
    m.st<uint32_t>(r+0x0u,r4_0); m.st<uint32_t>(r+0x4u,r4_1); m.st<uint32_t>(r+0x8u,r4_2); m.st<uint32_t>(r+0xcu,r4_3);
    // Block 4: p=b*a; q=shuf(p,0x4e)+p; w=shuf(q,0xb1)+q; if sign(w.x) r = r4 ^ DAT_010c44d0
    a0=m.u32(a+0x0u);a1=m.u32(a+0x4u);a2=m.u32(a+0x8u);a3=m.u32(a+0xcu);
    b0=m.u32(b+0x0u);b1=m.u32(b+0x4u);b2=m.u32(b+0x8u);b3=m.u32(b+0xcu);
    const uint32_t p0=b30_sse_mul(b0,a0), p1=b30_sse_mul(b1,a1), p2=b30_sse_mul(b2,a2), p3=b30_sse_mul(b3,a3);  // p=b*a (dest=b)
    const uint32_t q0=b30_sse_add(p2,p0), q1=b30_sse_add(p3,p1);              // q=shuf(p,0x4e)+p ; only q0,q1 feed w.x
    const uint32_t w0=b30_sse_add(q1,q0);                                     // w.x = shuf(q,0xb1).x(+q.x) = q1 + q0
    if ((w0 >> 31) & 0x1u) {                                                  // movmskps(w)&1 = raw sign bit of w.x
        m.st<uint32_t>(r+0x0u, r4_0 ^ m.u32(0x010c44d0u+0x0u));
        m.st<uint32_t>(r+0x4u, r4_1 ^ m.u32(0x010c44d0u+0x4u));
        m.st<uint32_t>(r+0x8u, r4_2 ^ m.u32(0x010c44d0u+0x8u));
        m.st<uint32_t>(r+0xcu, r4_3 ^ m.u32(0x010c44d0u+0xcu));
    }
}

// @fnv 0x00e42010 chain args=r0x350:fffffffpffffffffffpf,r0x80:f  ComputeWheelAabb(const hkpVehicleInstance* self, hkAabbQ* aabb) -> void. __stdcall. SSE. ret 0x8.
// (self is the 1st explicit param of a free __stdcall; its pointer words are per-word kinds: word 7 = +0x1c (m_data), word 18 =
//  +0x48 (m_wheelsInfo); `chain` is a separate token so wheelsInfo points into the 64KB pool. numWheels is a byte inside a pool word.)
// AABB over wheels. self+0x48 = m_wheelsInfo.m_data -> array of WheelInfo (stride 0xe0; m_hardPointWs@0x50, m_rayEndPointWs@0x60).
// self+0x1c = m_data; m_data+0x20 = m_numWheels (SIGNED int8, movsx). aabb.min = aabb[0..0xf], aabb.max = aabb[0x10..0x1f].
// wheel[0]: min = minps(hardPoint0, rayEnd0), max = maxps(hardPoint0, rayEnd0) (dest=hardPoint, src=rayEnd — src wins on NaN/tie).
// for i in [1, numWheels): min = minps(minps(aabb.min, rayEnd[i]), hardPoint[i]); max = maxps(maxps(aabb.max, rayEnd[i]), hardPoint[i]).
// NEVER-CACHE: the exe reloads wheelsInfo (self+0x48) once per iteration, re-reads m_numWheels each iteration (self+0x1c->+0x20),
// re-reads aabb.min/max from memory (RMW), and re-reads the wheel fields for the max pass (after the min stores) — so an aabb
// overlapping self/wheels is faithful. Loop is do-while from i=1 (entered only if numWheels>1), continuation re-reads numWheels.
// minps/maxps dest-first (b30_minps/maxps, src wins on NaN/tie). HARNESS: self+0x1c and self+0x48 are pool pointers (chain);
// wheel array needs numWheels*0xe0 reachable, numWheels small int8 (neg -> loop skipped, large -> reads pool/faults both sides).
// (b30_e42_min4/max4 are defined with the shared helpers above, so this entry is the FIRST function after the @fnv block.)
void ComputeWheelAabb_00e42010(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr aabb) {
    // wheel[0] min
    { const fnvg::gaddr wi = m.u32(self + 0x48u);
      m.st<uint32_t>(aabb+0x0u, b30_minps(m.u32(wi+0x50u), m.u32(wi+0x60u)));   // minps(hardPoint, rayEnd), src=rayEnd
      m.st<uint32_t>(aabb+0x4u, b30_minps(m.u32(wi+0x54u), m.u32(wi+0x64u)));
      m.st<uint32_t>(aabb+0x8u, b30_minps(m.u32(wi+0x58u), m.u32(wi+0x68u)));
      m.st<uint32_t>(aabb+0xcu, b30_minps(m.u32(wi+0x5cu), m.u32(wi+0x6cu))); }
    // wheel[0] max (reload wheelsInfo + wheel fields)
    { const fnvg::gaddr wi = m.u32(self + 0x48u);
      m.st<uint32_t>(aabb+0x10u, b30_maxps(m.u32(wi+0x50u), m.u32(wi+0x60u)));
      m.st<uint32_t>(aabb+0x14u, b30_maxps(m.u32(wi+0x54u), m.u32(wi+0x64u)));
      m.st<uint32_t>(aabb+0x18u, b30_maxps(m.u32(wi+0x58u), m.u32(wi+0x68u)));
      m.st<uint32_t>(aabb+0x1cu, b30_maxps(m.u32(wi+0x5cu), m.u32(wi+0x6cu))); }
    const fnvg::gaddr md0 = m.u32(self + 0x1cu);
    if ((int32_t)(int8_t)m.u8(md0 + 0x20u) > 1) {                        // cmp byte,1; jle skip (signed int8)
        int32_t i = 1;
        for (;;) {
            const uint32_t off = (uint32_t)i * 0xe0u;                    // edi = i*0xe0
            const fnvg::gaddr w = m.u32(self + 0x48u) + off;             // reload wheelsInfo, &wheel[i]
            b30_e42_min4(m, aabb + 0x0u, m.u32(w+0x60u), m.u32(w+0x64u), m.u32(w+0x68u), m.u32(w+0x6cu));  // min vs rayEnd[i]
            b30_e42_min4(m, aabb + 0x0u, m.u32(w+0x50u), m.u32(w+0x54u), m.u32(w+0x58u), m.u32(w+0x5cu));  // min vs hardPoint[i]
            b30_e42_max4(m, aabb + 0x10u, m.u32(w+0x60u), m.u32(w+0x64u), m.u32(w+0x68u), m.u32(w+0x6cu)); // max vs rayEnd[i] (re-read)
            b30_e42_max4(m, aabb + 0x10u, m.u32(w+0x50u), m.u32(w+0x54u), m.u32(w+0x58u), m.u32(w+0x5cu)); // max vs hardPoint[i] (re-read)
            ++i;                                                        // inc esi
            const fnvg::gaddr mdi = m.u32(self + 0x1cu);                // reload m_data
            if (!(i < (int32_t)(int8_t)m.u8(mdi + 0x20u))) break;       // movsx numWheels; cmp esi; jl
        }
    }
}

// @fnv 0x00e53830 ret=int chain args=i,i,f,r0x4:p  FindFloatInterval(int aiLeft, int aiRight, float value, float** pp) -> int. __cdecl. x87. ret 0x0.
// Binary search for the interval p[mid] <= value < p[mid+1] over the sorted float array p = *pp (pp is a float**, TWO derefs).
// If value == p[aiLeft+1] return aiLeft. Else left=aiLeft+1, right=aiRight, loop: mid=(left+right)/2; if (!(p[mid]>value) &&
// !(p[mid+1]<=value)) return mid; if (p[mid]>value) left=mid else right=mid. Comparisons are ordered (x87 fcomp + parity); a
// NaN value makes BOTH !(>) and !(<=) true -> returns the first mid (no hang on NaN). (left+right)/2 is cdq/sub/sar = truncate
// toward zero (NOT idiv -> no trap); C `/2` matches under -fwrapv. No guest writes -> no aliasing (p[mid] re-reads are free).
// HARNESS: pp -> (pool word) -> 64B float array (16 floats). For TERMINATION the array must be MONOTONIC and aiLeft<aiRight
// within its bounds — an unsorted array or out-of-range indices can infinite-loop (same on both sides). Flagged to engine-port.
int32_t FindFloatInterval_00e53830(fnvg::Mem m, int32_t aiLeft, int32_t aiRight, float value, fnvg::gaddr pp) {
    const fnvg::gaddr p = m.u32(pp);                                           // float* p = *pp
    if (value == m.f32(p + (uint32_t)aiLeft * 4u + 4u)) return aiLeft;         // p[aiLeft+1]  ([ebx+4*ecx+4])
    int32_t right = aiRight;
    int32_t left = aiLeft + 1;
    int32_t mid = (left + right) / 2;                                         // cdq; sub; sar (trunc toward zero)
    for (;;) {
        const float pmid  = m.f32(p + (uint32_t)mid * 4u);                    // p[mid]
        const float pmid1 = m.f32(p + ((uint32_t)mid * 4u + 4u));             // p[mid+1]
        if (!(pmid > value) && !(pmid1 <= value)) return mid;                 // found: p[mid]<=value<p[mid+1] (NaN -> first mid)
        if (pmid > value) left = mid; else right = mid;
        mid = (left + right) / 2;
    }
}

// @fnv 0x00d892f0 regs=stack,stack,eax,esi,edx args=r0x100:f,i,r0x180:f,r0x40:f,r0x40:f  hkVector4_UpdateState(const D892Params* params, bool update, D892State* state, const hkVector4* vel, const hkVector4* damping) -> void. __cdecl+custom regs. SSE. ret 0x0.
// CUSTOM ABI: state=EAX, vel=ESI, damping=EDX (register inputs); params=[ebp+8], update=[ebp+0xc] byte (stack). Havok solver
// state step. dt=broadcast(state.m_dt@0x8); dtVel=dt*(*vel). d0 = m_vContactPos(@0x10) - m_errorA(@0x40); d1 = m_fVelocity(@0x20)
// - m_errorB(@0x50) (originals). newErrorA = gain0*d0 + errorA (store @0x40); newErrorB = gain0*d1 + errorB (store @0x50), gain =
// broadcast(params->m_fGain@0x30). Then if (update==0): m_fVelocity = newErrorB + d1; m_vContactPos = (d0 + newErrorA) + dtVel.
// else: m_errorA = newErrorA * (*damping); m_errorB = (*damping) * newErrorB; m_fVelocity = d1; m_vContactPos = d0.
// NEVER-CACHE: gain re-read for the errorB step, *damping re-read for the errorB mul, errorA/errorB re-read in the branches
// (see the updated values) — so a state aliasing params/vel/damping is faithful. d0/d1/dtVel are register-held (read before any
// store). dest-first: mul dest = broadcast operand; adds dest per lifted. All arith via b30_sse_*. movss/movaps copies raw.
void hkVector4_UpdateState_00d892f0(fnvg::Mem m, fnvg::gaddr params, int32_t update, fnvg::gaddr state, fnvg::gaddr vel, fnvg::gaddr damping) {
    const uint32_t dt = m.u32(state + 0x8u);                                   // movss m_dt (broadcast lane0)
    const uint32_t dv0=b30_sse_mul(dt,m.u32(vel+0x0u)),dv1=b30_sse_mul(dt,m.u32(vel+0x4u)),dv2=b30_sse_mul(dt,m.u32(vel+0x8u)),dv3=b30_sse_mul(dt,m.u32(vel+0xcu)); // dtVel = dt*vel
    const uint32_t d0_0=b30_sse_sub(m.u32(state+0x10u),m.u32(state+0x40u)),d0_1=b30_sse_sub(m.u32(state+0x14u),m.u32(state+0x44u)),  // d0 = contactPos - errorA(orig)
                   d0_2=b30_sse_sub(m.u32(state+0x18u),m.u32(state+0x48u)),d0_3=b30_sse_sub(m.u32(state+0x1cu),m.u32(state+0x4cu));
    const uint32_t d1_0=b30_sse_sub(m.u32(state+0x20u),m.u32(state+0x50u)),d1_1=b30_sse_sub(m.u32(state+0x24u),m.u32(state+0x54u)),  // d1 = fVelocity - errorB(orig)
                   d1_2=b30_sse_sub(m.u32(state+0x28u),m.u32(state+0x58u)),d1_3=b30_sse_sub(m.u32(state+0x2cu),m.u32(state+0x5cu));
    { const uint32_t g=m.u32(params+0x30u);                                    // newErrorA = gain0*d0 + errorA (re-read)
      m.st<uint32_t>(state+0x40u,b30_sse_add(b30_sse_mul(g,d0_0),m.u32(state+0x40u))); m.st<uint32_t>(state+0x44u,b30_sse_add(b30_sse_mul(g,d0_1),m.u32(state+0x44u)));
      m.st<uint32_t>(state+0x48u,b30_sse_add(b30_sse_mul(g,d0_2),m.u32(state+0x48u))); m.st<uint32_t>(state+0x4cu,b30_sse_add(b30_sse_mul(g,d0_3),m.u32(state+0x4cu))); }
    { const uint32_t g=m.u32(params+0x30u);                                    // newErrorB = gain0*d1 + errorB (gain re-read)
      m.st<uint32_t>(state+0x50u,b30_sse_add(b30_sse_mul(g,d1_0),m.u32(state+0x50u))); m.st<uint32_t>(state+0x54u,b30_sse_add(b30_sse_mul(g,d1_1),m.u32(state+0x54u)));
      m.st<uint32_t>(state+0x58u,b30_sse_add(b30_sse_mul(g,d1_2),m.u32(state+0x58u))); m.st<uint32_t>(state+0x5cu,b30_sse_add(b30_sse_mul(g,d1_3),m.u32(state+0x5cu))); }
    if ((uint8_t)update == 0u) {                                               // if (!update)
        const uint32_t fv0=b30_sse_add(m.u32(state+0x50u),d1_0),fv1=b30_sse_add(m.u32(state+0x54u),d1_1),  // m_fVelocity = newErrorB + d1
                       fv2=b30_sse_add(m.u32(state+0x58u),d1_2),fv3=b30_sse_add(m.u32(state+0x5cu),d1_3);
        const uint32_t ps0=b30_sse_add(b30_sse_add(d0_0,m.u32(state+0x40u)),dv0),ps1=b30_sse_add(b30_sse_add(d0_1,m.u32(state+0x44u)),dv1),  // (d0 + newErrorA) + dtVel
                       ps2=b30_sse_add(b30_sse_add(d0_2,m.u32(state+0x48u)),dv2),ps3=b30_sse_add(b30_sse_add(d0_3,m.u32(state+0x4cu)),dv3);
        m.st<uint32_t>(state+0x20u,fv0); m.st<uint32_t>(state+0x24u,fv1); m.st<uint32_t>(state+0x28u,fv2); m.st<uint32_t>(state+0x2cu,fv3);
        m.st<uint32_t>(state+0x10u,ps0); m.st<uint32_t>(state+0x14u,ps1); m.st<uint32_t>(state+0x18u,ps2); m.st<uint32_t>(state+0x1cu,ps3);
    } else {                                                                   // update
        { m.st<uint32_t>(state+0x40u,b30_sse_mul(m.u32(state+0x40u),m.u32(damping+0x0u))); m.st<uint32_t>(state+0x44u,b30_sse_mul(m.u32(state+0x44u),m.u32(damping+0x4u)));  // errorA *= damping (dest=errorA)
          m.st<uint32_t>(state+0x48u,b30_sse_mul(m.u32(state+0x48u),m.u32(damping+0x8u))); m.st<uint32_t>(state+0x4cu,b30_sse_mul(m.u32(state+0x4cu),m.u32(damping+0xcu))); }
        { m.st<uint32_t>(state+0x50u,b30_sse_mul(m.u32(damping+0x0u),m.u32(state+0x50u))); m.st<uint32_t>(state+0x54u,b30_sse_mul(m.u32(damping+0x4u),m.u32(state+0x54u)));  // errorB = damping*errorB (dest=damping, re-read)
          m.st<uint32_t>(state+0x58u,b30_sse_mul(m.u32(damping+0x8u),m.u32(state+0x58u))); m.st<uint32_t>(state+0x5cu,b30_sse_mul(m.u32(damping+0xcu),m.u32(state+0x5cu))); }
        m.st<uint32_t>(state+0x20u,d1_0); m.st<uint32_t>(state+0x24u,d1_1); m.st<uint32_t>(state+0x28u,d1_2); m.st<uint32_t>(state+0x2cu,d1_3);  // m_fVelocity = d1
        m.st<uint32_t>(state+0x10u,d0_0); m.st<uint32_t>(state+0x14u,d0_1); m.st<uint32_t>(state+0x18u,d0_2); m.st<uint32_t>(state+0x1cu,d0_3);  // m_vContactPos = d0
    }
}

static inline void b30_cp16(fnvg::Mem m, fnvg::gaddr d, fnvg::gaddr s){   // raw 16-byte movaps copy (no quieting)
    m.st<uint32_t>(d+0x0u,m.u32(s+0x0u)); m.st<uint32_t>(d+0x4u,m.u32(s+0x4u));
    m.st<uint32_t>(d+0x8u,m.u32(s+0x8u)); m.st<uint32_t>(d+0xcu,m.u32(s+0xcu)); }

// @fnv 0x00e2ab00 ret=int args=r0xb0:f,r0x40:f,r0x40:f  Object_ProcessAndReturnValue(M128* src, M128* out1, M128* out2) -> gaddr(out1). __cdecl. SSE (data only). ret 0x0.
// (src/out1/out2 are all STACK args — [ebp+8/0xc/0x10]; NO regs=. The edx/eax/ecx in the lifted are the registers they load INTO, not the convention.)
// makeBundleFromInputs: scatter src columns into out1/out2, then transpose each 3x4 bundle. PURE shufps/movaps (no arithmetic,
// no quieting). src=edx, out1=eax (returned), out2=ecx. Phase1 scatter: out1[0]=src[0],out2[0]=src[1],out1[1]=src[3],out2[1]=
// src[4],out1[2]=src[6],out2[2]=src[7]. Phase2 (out1): d0=src[9]; a0..2=out1[0..2]; d1=src[10]; t0=shuf(a0,a1,0x44),t1=
// shuf(a0,a1,0xEE),t2=shuf(a2,d0,0x44),t3=shuf(a2,d0,0xEE); out1[1]=shuf(t0,t2,0xDD),out1[2]=shuf(t1,t3,0x88),out1[0]=shuf(t0,t2,
// 0x88). Phase3 (out2): b0..2=out2[0..2]; u0=shuf(b0,b1,0x44),u1=shuf(b0,b1,0xEE),u2=shuf(b2,d1,0x44),u3=shuf(b2,d1,0xEE);
// out2[0]=shuf(u0,u2,0x88),out2[1]=shuf(u0,u2,0xDD),out2[2]=shuf(u1,u3,0x88). shuf(a,b,imm) lane k from a(k<2)/b(k>=2) by imm.
// ORDER/aliasing: phase1 scatter fully precedes the phase2 reads (a0..2, d0, d1 read fresh); phase2 out1 stores fully precede
// the phase3 out2 reads (b0..2) — so src/out1/out2 aliasing is faithful. d1 captured in phase2 (register), reused in phase3.
// HARNESS: src is read up to src[10] (offset 0xa0, +16 = 0xb0) — the probe's 64B is too small; I set r0xb0:f. out1/out2 touch 0..0x2f.
fnvg::gaddr Object_ProcessAndReturnValue_00e2ab00(fnvg::Mem m, fnvg::gaddr src, fnvg::gaddr out1, fnvg::gaddr out2) {
    b30_cp16(m, out1+0x00u, src+0x00u);   // out1[0] = src[0]
    b30_cp16(m, out2+0x00u, src+0x10u);   // out2[0] = src[1]
    b30_cp16(m, out1+0x10u, src+0x30u);   // out1[1] = src[3]
    b30_cp16(m, out2+0x10u, src+0x40u);   // out2[1] = src[4]
    b30_cp16(m, out1+0x20u, src+0x60u);   // out1[2] = src[6]
    b30_cp16(m, out2+0x20u, src+0x70u);   // out2[2] = src[7]
    // Phase 2: transpose out1 (read order: d0, a0, a1, a2, d1 — all before the out1 stores)
    const uint32_t d00=m.u32(src+0x90u),d01=m.u32(src+0x94u),d02=m.u32(src+0x98u),d03=m.u32(src+0x9cu);   // src[9]
    const uint32_t a00=m.u32(out1+0x0u),a01=m.u32(out1+0x4u),a02=m.u32(out1+0x8u),a03=m.u32(out1+0xcu);    // out1[0]
    const uint32_t a10=m.u32(out1+0x10u),a11=m.u32(out1+0x14u),a12=m.u32(out1+0x18u),a13=m.u32(out1+0x1cu);// out1[1]
    const uint32_t a20=m.u32(out1+0x20u),a21=m.u32(out1+0x24u),a22=m.u32(out1+0x28u),a23=m.u32(out1+0x2cu);// out1[2]
    const uint32_t d10=m.u32(src+0xa0u),d11=m.u32(src+0xa4u),d12=m.u32(src+0xa8u),d13=m.u32(src+0xacu);   // src[10]
    // t0={a0.0,a0.1,a1.0,a1.1} t1={a0.2,a0.3,a1.2,a1.3} t2={a2.0,a2.1,d0.0,d0.1} t3={a2.2,a2.3,d0.2,d0.3}
    m.st<uint32_t>(out1+0x10u,a01); m.st<uint32_t>(out1+0x14u,a11); m.st<uint32_t>(out1+0x18u,a21); m.st<uint32_t>(out1+0x1cu,d01); // out1[1]=shuf(t0,t2,0xDD)={t0.1,t0.3,t2.1,t2.3}
    m.st<uint32_t>(out1+0x20u,a02); m.st<uint32_t>(out1+0x24u,a12); m.st<uint32_t>(out1+0x28u,a22); m.st<uint32_t>(out1+0x2cu,d02); // out1[2]=shuf(t1,t3,0x88)={t1.0,t1.2,t3.0,t3.2}
    m.st<uint32_t>(out1+0x0u,a00);  m.st<uint32_t>(out1+0x4u,a10);  m.st<uint32_t>(out1+0x8u,a20);  m.st<uint32_t>(out1+0xcu,d00);  // out1[0]=shuf(t0,t2,0x88)={t0.0,t0.2,t2.0,t2.2}
    // Phase 3: transpose out2 (b0..2 read after the out1 stores)
    const uint32_t b00=m.u32(out2+0x0u),b01=m.u32(out2+0x4u),b02=m.u32(out2+0x8u),b03=m.u32(out2+0xcu);    // out2[0]
    const uint32_t b10=m.u32(out2+0x10u),b11=m.u32(out2+0x14u),b12=m.u32(out2+0x18u),b13=m.u32(out2+0x1cu);// out2[1]
    const uint32_t b20=m.u32(out2+0x20u),b21=m.u32(out2+0x24u),b22=m.u32(out2+0x28u),b23=m.u32(out2+0x2cu);// out2[2]
    // u0={b0.0,b0.1,b1.0,b1.1} u1={b0.2,b0.3,b1.2,b1.3} u2={b2.0,b2.1,d1.0,d1.1} u3={b2.2,b2.3,d1.2,d1.3}
    m.st<uint32_t>(out2+0x0u,b00);  m.st<uint32_t>(out2+0x4u,b10);  m.st<uint32_t>(out2+0x8u,b20);  m.st<uint32_t>(out2+0xcu,d10);  // out2[0]=shuf(u0,u2,0x88)={u0.0,u0.2,u2.0,u2.2}
    m.st<uint32_t>(out2+0x10u,b01); m.st<uint32_t>(out2+0x14u,b11); m.st<uint32_t>(out2+0x18u,b21); m.st<uint32_t>(out2+0x1cu,d11); // out2[1]=shuf(u0,u2,0xDD)={u0.1,u0.3,u2.1,u2.3}
    m.st<uint32_t>(out2+0x20u,b02); m.st<uint32_t>(out2+0x24u,b12); m.st<uint32_t>(out2+0x28u,b22); m.st<uint32_t>(out2+0x2cu,d12); // out2[2]=shuf(u1,u3,0x88)={u1.0,u1.2,u3.0,u3.2}
    return out1;
}

// @fnv 0x00e69b60 ret=int args=r0x40:f,r0xc:f,r0xc:f,i,f,f,f  WriteVertex(float* pVB, const NiPoint3& kPos, const NiPoint3& kNormal, uint uiColor, float fU, float fV, float fW) -> float*. __stdcall. x87. ret 0x1c.
// Writes a vertex at pVB and returns the advanced pointer. If (fW >= 0.0f): 40-byte vertex {kPos.xyz@0,kNormal.xyz@0xc,
// uiColor@0x18,fU@0x1c,fV@0x20,fW@0x24}, return pVB+0x28. Else (fW<0 or NaN): 36-byte vertex (no fW), return pVB+0x24. Float
// fields are fld/fstp passthroughs -> rf((double)f) (quiets sNaN); uiColor is a raw int. fW>=0 compare is ordered (NaN -> else).
// ORDER/aliasing: the exe INTERLEAVES each field read with its store (fld src; fstp dst; fld next; ...), so a pVB overlapping
// kPos/kNormal sees the earlier stores. Reproduced: each kPos/kNormal field is read then immediately stored, in lifted order;
// the scalar args (uiColor/fU/fV/fW) are fixed register/stack values stored after. fU/fV/fW are scalar float params (not re-read).
fnvg::gaddr WriteVertex_00e69b60(fnvg::Mem m, fnvg::gaddr pVB, fnvg::gaddr kPos, fnvg::gaddr kNormal, uint32_t uiColor, float fU, float fV, float fW) {
    if (fW >= 0.0f) {                                                       // fcom fW vs 0.0 ; >= 0 -> 40-byte vertex
        m.st<float>(pVB+0x0u,  rf((double)m.f32(kPos+0x0u)));               // kPos.x
        m.st<float>(pVB+0x4u,  rf((double)m.f32(kPos+0x4u)));               // kPos.y
        m.st<float>(pVB+0x8u,  rf((double)m.f32(kPos+0x8u)));               // kPos.z
        m.st<float>(pVB+0xcu,  rf((double)m.f32(kNormal+0x0u)));            // kNormal.x
        m.st<float>(pVB+0x10u, rf((double)m.f32(kNormal+0x4u)));            // kNormal.y
        m.st<float>(pVB+0x14u, rf((double)m.f32(kNormal+0x8u)));            // kNormal.z
        m.st<uint32_t>(pVB+0x18u, uiColor);                                // m_uiColor (raw int)
        m.st<float>(pVB+0x1cu, rf((double)fU));                            // m_fU
        m.st<float>(pVB+0x20u, rf((double)fV));                            // m_fV
        m.st<float>(pVB+0x24u, rf((double)fW));                            // m_fVectorX = fW
        return pVB + 0x28u;
    } else {                                                               // fW < 0 or NaN -> 36-byte vertex
        m.st<float>(pVB+0x0u,  rf((double)m.f32(kPos+0x0u)));
        m.st<float>(pVB+0x4u,  rf((double)m.f32(kPos+0x4u)));
        m.st<float>(pVB+0x8u,  rf((double)m.f32(kPos+0x8u)));
        m.st<float>(pVB+0xcu,  rf((double)m.f32(kNormal+0x0u)));
        m.st<float>(pVB+0x10u, rf((double)m.f32(kNormal+0x4u)));
        m.st<float>(pVB+0x14u, rf((double)m.f32(kNormal+0x8u)));
        m.st<uint32_t>(pVB+0x18u, uiColor);
        m.st<float>(pVB+0x1cu, rf((double)fU));
        m.st<float>(pVB+0x20u, rf((double)fV));
        return pVB + 0x24u;
    }
}

// @fnv 0x00e9cc60 args=r0x20:f,r0x34:f  NiHalfSpaceBV::TransformPlane(const NiHalfSpaceBV& source, const AffineMatrix& matrix) -> void. __thiscall (self=ecx). x87. ret 0x8.
// Transform a half-space plane into `this`. source normal = {nx@+0x4, ny@+0x8, nz@+0xc}, source const@+0x10. matrix rows r0=
// {0,4,8}, r1={0xc,0x10,0x14}, r2={0x18,0x1c,0x20}; translation t={0x24,0x28,0x2c}; scale@0x30. transformedNormal (per-op
// rounded, operand order from the lifted): tnX = r01*ny + r00*nx + r02*nz; tnY = r11*ny + r10*nx + r12*nz; tnZ = r21*ny +
// r20*nx + r22*nz. translation = rf(t1*tnY + t0*tnX + t2*tnZ) (uses the rf'd tn). result = rf((double)translation + scale*
// source.const). Store this+0x4=tnX, +0x8=tnY, +0xc=tnZ, +0x10=result. Products stay x87-double; each tn/translation/result
// rf'd. All source/matrix reads precede every `this` write, so an in-place self==source is faithful (compute then store). x87 NaN via b30_x87*.
void TransformPlane_00e9cc60(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr source, fnvg::gaddr matrix) {
    const double nx = (double)m.f32(source + 0x4u), ny = (double)m.f32(source + 0x8u), nz = (double)m.f32(source + 0xcu);
    const float tnX = rf(b30_x87add(b30_x87add(b30_x87mul((double)m.f32(matrix+0x4u), ny), b30_x87mul((double)m.f32(matrix+0x0u), nx)), b30_x87mul((double)m.f32(matrix+0x8u), nz)));
    const float tnY = rf(b30_x87add(b30_x87add(b30_x87mul((double)m.f32(matrix+0x10u), ny), b30_x87mul((double)m.f32(matrix+0xcu), nx)), b30_x87mul((double)m.f32(matrix+0x14u), nz)));
    const float tnZ = rf(b30_x87add(b30_x87add(b30_x87mul((double)m.f32(matrix+0x1cu), ny), b30_x87mul((double)m.f32(matrix+0x18u), nx)), b30_x87mul((double)m.f32(matrix+0x20u), nz)));
    const float trans = rf(b30_x87add(b30_x87add(b30_x87mul((double)m.f32(matrix+0x28u), (double)tnY), b30_x87mul((double)m.f32(matrix+0x24u), (double)tnX)), b30_x87mul((double)m.f32(matrix+0x2cu), (double)tnZ)));
    const float result = rf(b30_x87add((double)trans, b30_x87mul((double)m.f32(matrix+0x30u), (double)m.f32(source+0x10u))));  // (double)translation + scale*const
    m.st<float>(self + 0x4u, tnX);
    m.st<float>(self + 0x8u, tnY);
    m.st<float>(self + 0xcu, tnZ);
    m.st<float>(self + 0x10u, result);
}

// @fnv 0x00c7f840 args=r0x40:f,r0x40:f  hkVector4_setTransformedInversePos(const Vec4* t, const Vec4* p) -> void. __thiscall (self=ecx). SSE. ret 0x8.
// Quaternion-rotate + Newton-refined reciprocal scale. t[0]@0x0, q=t[1]@0x10, s=t[2]@0x20; p=p[0]. d = p - t[0] (dest=p).
// qd = q*d; dot = qd.z + (qd.y + qd.x). c1 = shuf(q,0xc9)*shuf(d,0xd2); c2 = shuf(q,0xd2)*shuf(d,0xc9); cr = c2 - c1. w4 =
// broadcast(q.w). r = (w4*w4 + g_rotationOffset@0x010c71e0)*d; r += broadcast(dot)*q; r = cr*w4 + r; v = r + r -> store self.
// Then rc = rcpps(s); e = (rc*s)*rc; self = (2*rc - e) * v  (one Newton step refining 1/s). SIGN-EXACT (feeds sphere-box agents):
// all arith via b30_sse_* (dest-first NaN quiets + preserves sign; invalid -> 0xffc00000), rcpps via b30_rcp (sign-exact).
// ORDER: all t/p reads precede the v store; s is read AFTER the v store (so an self aliasing t[2]@0x20 sees it). dest per lifted.
// HARNESS Q: I modeled rcpps as EXACT 1.0f/s (b30_rcp). If the oracle models the hardware ~12-bit RCPPS approximation instead,
// the Newton-refined magnitude won't match — please confirm RCPPS is exact (as b30_rsqrt is). Signs are correct either way.
void hkVector4_setTransformedInversePos_00c7f840(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr t, fnvg::gaddr p) {
    const uint32_t q0=m.u32(t+0x10u),q1=m.u32(t+0x14u),q2=m.u32(t+0x18u),q3=m.u32(t+0x1cu);  // q = t[1]
    const uint32_t t00=m.u32(t+0x0u),t01=m.u32(t+0x4u),t02=m.u32(t+0x8u),t03=m.u32(t+0xcu);   // t[0]
    const uint32_t p0=m.u32(p+0x0u),p1=m.u32(p+0x4u),p2=m.u32(p+0x8u),p3=m.u32(p+0xcu);        // p[0]
    const uint32_t d0=b30_sse_sub(p0,t00),d1=b30_sse_sub(p1,t01),d2=b30_sse_sub(p2,t02),d3=b30_sse_sub(p3,t03); // d = p - t[0]
    const uint32_t qd0=b30_sse_mul(q0,d0),qd1=b30_sse_mul(q1,d1),qd2=b30_sse_mul(q2,d2);        // qd = q*d (lanes 0-2 feed dot)
    const uint32_t dot=b30_sse_add(qd2,b30_sse_add(qd1,qd0));                                   // dot = qd.z + (qd.y + qd.x)
    const uint32_t c10=b30_sse_mul(q1,d2),c11=b30_sse_mul(q2,d0),c12=b30_sse_mul(q0,d1),c13=b30_sse_mul(q3,d3); // c1=shuf(q,c9)*shuf(d,d2)
    const uint32_t c20=b30_sse_mul(q2,d1),c21=b30_sse_mul(q0,d2),c22=b30_sse_mul(q1,d0),c23=b30_sse_mul(q3,d3); // c2=shuf(q,d2)*shuf(d,c9)
    const uint32_t cr0=b30_sse_sub(c20,c10),cr1=b30_sse_sub(c21,c11),cr2=b30_sse_sub(c22,c12),cr3=b30_sse_sub(c23,c13); // cr=c2-c1
    const uint32_t w4sq=b30_sse_mul(q3,q3);                                                     // w4=broadcast(q.w); w4*w4
    const uint32_t o0=m.u32(0x010c71e0u+0x0u),o1=m.u32(0x010c71e0u+0x4u),o2=m.u32(0x010c71e0u+0x8u),o3=m.u32(0x010c71e0u+0xcu); // g_rotationOffset
    const uint32_t rA0=b30_sse_mul(b30_sse_add(w4sq,o0),d0),rA1=b30_sse_mul(b30_sse_add(w4sq,o1),d1),  // rA=(w4*w4+offset)*d
                   rA2=b30_sse_mul(b30_sse_add(w4sq,o2),d2),rA3=b30_sse_mul(b30_sse_add(w4sq,o3),d3);
    const uint32_t rB0=b30_sse_add(rA0,b30_sse_mul(dot,q0)),rB1=b30_sse_add(rA1,b30_sse_mul(dot,q1)),   // rB=rA + broadcast(dot)*q
                   rB2=b30_sse_add(rA2,b30_sse_mul(dot,q2)),rB3=b30_sse_add(rA3,b30_sse_mul(dot,q3));
    const uint32_t rC0=b30_sse_add(b30_sse_mul(cr0,q3),rB0),rC1=b30_sse_add(b30_sse_mul(cr1,q3),rB1),   // rC=cr*w4 + rB (dest=cr*w4)
                   rC2=b30_sse_add(b30_sse_mul(cr2,q3),rB2),rC3=b30_sse_add(b30_sse_mul(cr3,q3),rB3);
    const uint32_t v0=b30_sse_add(rC0,rC0),v1=b30_sse_add(rC1,rC1),v2=b30_sse_add(rC2,rC2),v3=b30_sse_add(rC3,rC3); // v = r + r
    m.st<uint32_t>(self+0x0u,v0); m.st<uint32_t>(self+0x4u,v1); m.st<uint32_t>(self+0x8u,v2); m.st<uint32_t>(self+0xcu,v3); // m_vComponents = v
    const uint32_t s0=m.u32(t+0x20u),s1=m.u32(t+0x24u),s2=m.u32(t+0x28u),s3=m.u32(t+0x2cu);     // s = t[2] (read AFTER the v store)
    const uint32_t rc0=b30_rcp(s0),rc1=b30_rcp(s1),rc2=b30_rcp(s2),rc3=b30_rcp(s3);             // rcpps(s)
    // result = (2*rc - (rc*s)*rc) * v
    const uint32_t e0=b30_sse_mul(b30_sse_mul(rc0,s0),rc0),e1=b30_sse_mul(b30_sse_mul(rc1,s1),rc1),e2=b30_sse_mul(b30_sse_mul(rc2,s2),rc2),e3=b30_sse_mul(b30_sse_mul(rc3,s3),rc3);
    m.st<uint32_t>(self+0x0u,b30_sse_mul(b30_sse_sub(b30_sse_add(rc0,rc0),e0),v0));
    m.st<uint32_t>(self+0x4u,b30_sse_mul(b30_sse_sub(b30_sse_add(rc1,rc1),e1),v1));
    m.st<uint32_t>(self+0x8u,b30_sse_mul(b30_sse_sub(b30_sse_add(rc2,rc2),e2),v2));
    m.st<uint32_t>(self+0xcu,b30_sse_mul(b30_sse_sub(b30_sse_add(rc3,rc3),e3),v3));
}

// @fnv 0x00d1ff80 regs=ecx,eax,stack,stack args=r0x40:f,r0x40:f,r0x40:f,r0x40:f  Object_ComputeNormalizedCrossProduct(const M128* apVertexA, const M128* apVertexB, const M128* apVertexC, M128* apNormal) -> void. __cdecl+custom regs. SSE. ret 0x0.
// Normalized triangle normal. apVertexA=ECX, apVertexB=EAX (reg); apVertexC=[ebp+8], apNormal=[ebp+0xc] (stack). p = vB - vA;
// edge = vC - vB. cr = cross(p, edge) = shuf(p,0xc9)*shuf(edge,0xd2) - shuf(p,0xd2)*shuf(edge,0xc9). length = cr.x²+cr.y²+cr.z²
// (lane0). r = rsqrtss(length) [exact 1/sqrt]. r2 = (length*r)*r. newtonFactor = (0.5@0x1016248 * r) * (3.0@0x1017718 - r2)
// [Newton-Raphson refine of 1/sqrt]. mask = cmpeqss(length, 0.0@0x1011d78); scale = andnot(mask, newtonFactor) [length==0 -> 0].
// *apNormal = broadcast(scale) * cr. SIGN/NaN via b30_sse_* + b30_rsqrt (exact). All reads precede the single store (apNormal
// aliasing a vertex is safe). cmpeqss ordered (NaN -> not-equal -> mask 0); andnot = (~mask)&newtonFactor.
void Object_ComputeNormalizedCrossProduct_00d1ff80(fnvg::Mem m, fnvg::gaddr apVertexA, fnvg::gaddr apVertexB, fnvg::gaddr apVertexC, fnvg::gaddr apNormal) {
    const uint32_t a0=m.u32(apVertexA+0x0u),a1=m.u32(apVertexA+0x4u),a2=m.u32(apVertexA+0x8u),a3=m.u32(apVertexA+0xcu); // vA (ecx)
    const uint32_t b0=m.u32(apVertexB+0x0u),b1=m.u32(apVertexB+0x4u),b2=m.u32(apVertexB+0x8u),b3=m.u32(apVertexB+0xcu); // vB (eax)
    const uint32_t p0=b30_sse_sub(b0,a0),p1=b30_sse_sub(b1,a1),p2=b30_sse_sub(b2,a2),p3=b30_sse_sub(b3,a3);           // p = vB - vA
    const uint32_t c0=m.u32(apVertexC+0x0u),c1=m.u32(apVertexC+0x4u),c2=m.u32(apVertexC+0x8u),c3=m.u32(apVertexC+0xcu); // vC
    const uint32_t e0=b30_sse_sub(c0,b0),e1=b30_sse_sub(c1,b1),e2=b30_sse_sub(c2,b2),e3=b30_sse_sub(c3,b3);           // edge = vC - vB
    // cr = shuf(p,0xc9)*shuf(edge,0xd2) - shuf(p,0xd2)*shuf(edge,0xc9)  (py={p1,p2,p0,p3}, qz={e2,e0,e1,e3}, pz={p2,p0,p1,p3}, qy={e1,e2,e0,e3})
    const uint32_t cr0=b30_sse_sub(b30_sse_mul(p1,e2),b30_sse_mul(p2,e1));
    const uint32_t cr1=b30_sse_sub(b30_sse_mul(p2,e0),b30_sse_mul(p0,e2));
    const uint32_t cr2=b30_sse_sub(b30_sse_mul(p0,e1),b30_sse_mul(p1,e0));
    const uint32_t cr3=b30_sse_sub(b30_sse_mul(p3,e3),b30_sse_mul(p3,e3));
    const uint32_t sq0=b30_sse_mul(cr0,cr0),sq1=b30_sse_mul(cr1,cr1),sq2=b30_sse_mul(cr2,cr2);
    const uint32_t length=b30_sse_add(sq2,b30_sse_add(sq1,sq0));                 // |cr|² (lane0)
    const uint32_t r=b30_rsqrt(length);                                         // rsqrtss (exact 1/sqrt)
    const uint32_t r2=b30_sse_mul(b30_sse_mul(length,r),r);                     // (length*r)*r
    const uint32_t c16248=m.u32(0x01016248u), c17718=m.u32(0x01017718u), c11d78=m.u32(0x01011d78u);  // 0.5, 3.0, 0.0
    const uint32_t delta=b30_sse_sub(c17718,r2);                               // 3.0 - r2
    const uint32_t nf=b30_sse_mul(b30_sse_mul(c16248,r),delta);                // 0.5*r*(3.0-r2)
    float lf, zf; memcpy(&lf,&length,4); memcpy(&zf,&c11d78,4);
    const uint32_t mask=(lf==zf)?0xffffffffu:0u;                               // cmpeqss(length, 0.0) ; NaN -> 0
    const uint32_t scale=(~mask)&nf;                                           // andnot(mask, newtonFactor)  (length==0 -> 0)
    m.st<uint32_t>(apNormal+0x0u,b30_sse_mul(scale,cr0));                      // broadcast(scale) * cr
    m.st<uint32_t>(apNormal+0x4u,b30_sse_mul(scale,cr1));
    m.st<uint32_t>(apNormal+0x8u,b30_sse_mul(scale,cr2));
    m.st<uint32_t>(apNormal+0xcu,b30_sse_mul(scale,cr3));
}

// @fnv 0x00e29380 args=r0xc0:f,r0xc0:f  Object_SubtractVectorBundles(__m128* destination, const __m128* source) -> void. __cdecl. SSE. ret 0x0.
// 12 consecutive M128 subtractions: destination[i] = destination[i] - source[i], i in [0,11] (offsets 0x0..0xb0). subps dest=
// destination (dest-first NaN). The exe processes blocks in program order (read src[k], read dst[k], store dst[k]) and re-reads
// src/dst fresh per block, so a destination aliasing source is faithful (block k's src read sees block k-1's store). Loop bound
// 12 is killable (every iteration writes an observable dst block). HARNESS: reaches offset 0xc0 (192B); the probe's 64B regions
// are too small -- set both to r0xc0:f, else blocks 4..11 fault native-only.
void Object_SubtractVectorBundles_00e29380(fnvg::Mem m, fnvg::gaddr destination, fnvg::gaddr source) {
    for (uint32_t k = 0; k < 12u; ++k) {
        const fnvg::gaddr off = (fnvg::gaddr)k * 0x10u;
        const uint32_t s0=m.u32(source+off+0x0u),s1=m.u32(source+off+0x4u),s2=m.u32(source+off+0x8u),s3=m.u32(source+off+0xcu);
        const uint32_t d0=m.u32(destination+off+0x0u),d1=m.u32(destination+off+0x4u),d2=m.u32(destination+off+0x8u),d3=m.u32(destination+off+0xcu);
        m.st<uint32_t>(destination+off+0x0u, b30_sse_sub(d0,s0));   // dst - src (dest = dst)
        m.st<uint32_t>(destination+off+0x4u, b30_sse_sub(d1,s1));
        m.st<uint32_t>(destination+off+0x8u, b30_sse_sub(d2,s2));
        m.st<uint32_t>(destination+off+0xcu, b30_sse_sub(d3,s3));
    }
}

// @fnv 0x00e547d0 ret=int chain args=i,i,r0x4:p  GetRunLength(int lo, int hi, float** arr) -> int. __cdecl. x87. ret 0x0.
// Counts a run of equal float values around index lo over base = *arr (arr is float**). up: forward from lo while base[i]==
// base[lo] (do-while, i in [lo,hi]); down: backward (down=1.., while lo-down>=0) while base[lo-down]==base[lo]. return down+up-1.
// Comparisons are fucompp `!=` (break on not-equal OR NaN; NaN base[lo] breaks both immediately -> returns 0). (int)*4 index;
// negative/large lo/hi/down read pool or fault identically on both sides. -fwrapv for lo<=hi, i<=hi, lo-down>=0 wrap semantics.
// The exe re-reads *arr for the down loop only when lo>=1 (after the test;jl) -> guarded so a bad arr doesn't fault native-only.
// No guest writes -> no aliasing; both loops are bounded (no hang). pivot = base[lo] cached (re-read each iter would be identical).
int32_t GetRunLength_00e547d0(fnvg::Mem m, int32_t lo, int32_t hi, fnvg::gaddr arr) {
    int32_t up = 0;
    if (lo <= hi) {
        const fnvg::gaddr base = m.u32(arr);                                   // *arr
        const float pivot = m.f32(base + (uint32_t)lo * 4u);                   // base[lo] (= *pivot)
        int32_t i = lo;
        do {
            if (pivot != m.f32(base + (uint32_t)i * 4u)) break;                // base[lo] != base[i] (NaN -> break)
            ++i; ++up;
        } while (i <= hi);
    }
    int32_t down = 1;
    if (lo - 1 >= 0) {                                                         // test (lo-1); jl skips -> *arr read only here
        const fnvg::gaddr base2 = m.u32(arr);                                 // *arr (re-read for down loop)
        while (lo - down >= 0) {
            if (m.f32(base2 + (uint32_t)lo * 4u) != m.f32(base2 + (uint32_t)(lo - down) * 4u)) break;  // base[lo] != base[lo-down]
            ++down;
        }
    }
    return down + up - 1;
}

// @fnv 0x00e592a0 args=r0x40:f,i  PrefixSum(float* afValues, unsigned int n) -> void. __cdecl. x87. ret 0x0.
// In-place prefix (cumulative) sum: afValues[k] += running sum; afValues[0] unchanged. sum starts = rf(afValues[0]) (fld/fstp
// quiets). Main loop 4x-unrolled (blocks = ((n-5)>>2)+1, entered when (int)(n-1) >= 4; i = blocks*4+1); remainder loop handles
// indices [i, n). Each running-sum step is rf'd to float. DEST QUIRK (NaN-exact): the block's FIRST element and the remainder
// use x87add(element, sum) (dest=element, st0=fld element then fadd sum); the block's other three use x87add(sum, element)
// (dest=sum, running sum in st0 then fadd element). Products are x87-double; (double) promotion = cvtss2sd. Each element is
// read once then written (no index re-read -> no aliasing). HARNESS: array is 64B (16 floats); keep n small (large n reads/
// writes OOB -> faults both sides; the 10ms budget caps a huge loop). b30_x87add for NaN propagation.
void PrefixSum_00e592a0(fnvg::Mem m, fnvg::gaddr afValues, uint32_t n) {
    float sum = rf((double)m.f32(afValues + 0x0u));                           // sum = afValues[0] (fld/fstp -> quieted)
    uint32_t i = 1u;
    if ((int32_t)(n - 1u) >= 4) {                                            // (int)(n-1) >= 4
        uint32_t blocks = ((n - 5u) >> 2) + 1u;
        i = blocks * 4u + 1u;
        uint32_t k = 1u;
        do {
            const float e0 = m.f32(afValues + k * 4u);                       // dest = element (first of block)
            sum = rf(b30_x87add((double)e0, (double)sum));       m.st<float>(afValues + k * 4u, sum);
            const float e1 = m.f32(afValues + (k + 1u) * 4u);                // dest = sum (rest of block)
            sum = rf(b30_x87add((double)sum, (double)e1));       m.st<float>(afValues + (k + 1u) * 4u, sum);
            const float e2 = m.f32(afValues + (k + 2u) * 4u);
            sum = rf(b30_x87add((double)sum, (double)e2));       m.st<float>(afValues + (k + 2u) * 4u, sum);
            const float e3 = m.f32(afValues + (k + 3u) * 4u);
            sum = rf(b30_x87add((double)sum, (double)e3));       m.st<float>(afValues + (k + 3u) * 4u, sum);
            k += 4u;
        } while (--blocks != 0u);
    }
    if (i < n) {
        uint32_t j = i, rem = n - i;
        do {
            const float e = m.f32(afValues + j * 4u);                        // dest = element
            sum = rf(b30_x87add((double)e, (double)sum));        m.st<float>(afValues + j * 4u, sum);
            ++j;
        } while (--rem != 0u);
    }
}

}  // namespace fnvg::hand
