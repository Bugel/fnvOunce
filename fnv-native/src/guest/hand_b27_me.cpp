// Guest-layout hand-port batch 27 (Claude's set) — x86-EXACT (option B): SSE dest-first NaN + 0xffc00000 default; x87
// larger-significand NaN (tie->dest) + 0xfff8...; minps/maxps keep the SOURCE operand on any NaN; an x87 fld/fstp
// passthrough quiets an sNaN (store rf((double)pick)); never-cache; size= on objects without a layout. Ground truth =
// lifted + symx87 in guest_hand_batch27.md. Built with g++ 14.2 x86-64 -O2 -ffp-contract=off (the oracle's flags).
#include "fnvg/guest.h"
#include <math.h>
#include <string.h>

namespace fnvg::hand {

using fnvg::rf;

struct V16b27 { uint32_t w[4]; };

// x87 x86-exact binary op (larger significand of two NaNs, tie -> dest/left; one NaN -> it; invalid -> 0xfff8...).
static inline bool   b27_dnan(double d){ uint64_t u; memcpy(&u,&d,8); return (u & 0x7fffffffffffffffull) > 0x7ff0000000000000ull; }
static inline double b27_x87pick(double a, double b){
    uint64_t ba, bv; memcpy(&ba,&a,8); memcpy(&bv,&b,8);
    const bool na = b27_dnan(a), nb = b27_dnan(b);
    uint64_t w = (na && nb) ? (((bv & 0x000fffffffffffffull) > (ba & 0x000fffffffffffffull)) ? bv : ba)
                            : (na ? ba : bv);
    w |= 0x0008000000000000ull;
    double r; memcpy(&r,&w,8); return r;
}
static inline double b27_x87fix(double r){ if (b27_dnan(r)){ uint64_t w=0xfff8000000000000ull; double d; memcpy(&d,&w,8); return d; } return r; }
static inline double b27_x87mul(double a, double b){ return (b27_dnan(a)||b27_dnan(b)) ? b27_x87pick(a,b) : b27_x87fix(a*b); }
static inline double b27_x87add(double a, double b){ return (b27_dnan(a)||b27_dnan(b)) ? b27_x87pick(a,b) : b27_x87fix(a+b); }
static inline double b27_x87sub(double a, double b){ return (b27_dnan(a)||b27_dnan(b)) ? b27_x87pick(a,b) : b27_x87fix(a-b); }
static inline double b27_x87div(double a, double b){ return (b27_dnan(a)||b27_dnan(b)) ? b27_x87pick(a,b) : b27_x87fix(a/b); }
// __ftol2 (float->int cast with round-toward-zero CW): truncate to int64; NaN/out-of-int64-range -> 0x8000000000000000;
// callers take only eax (low 32).
static inline int32_t b27_ftol(double x){
    if (!(x >= -9223372036854775808.0 && x < 9223372036854775808.0)) return 0;
    return (int32_t)(int64_t)x;
}

// SSE lane op, x86-exact (dest(first) NaN quieted, else src NaN quieted, else op; invalid -> 0xffc00000). op 0=add,1=sub,2=mul.
static inline bool     b27_fnan(float f){ uint32_t u; memcpy(&u,&f,4); return (u & 0x7fffffffu) > 0x7f800000u; }
static inline uint32_t b27_sse(uint32_t da, uint32_t sb, int op){
    float a, b; memcpy(&a,&da,4); memcpy(&b,&sb,4);
    if (b27_fnan(a)) return da | 0x00400000u;
    if (b27_fnan(b)) return sb | 0x00400000u;
    const float r = (op == 0) ? (a + b) : (op == 1) ? (a - b) : (a * b);
    if (b27_fnan(r)) return 0xffc00000u;
    uint32_t rb; memcpy(&rb,&r,4); return rb;
}
static inline uint32_t b27_sse_add(uint32_t a, uint32_t b){ return b27_sse(a,b,0); }
static inline uint32_t b27_sse_sub(uint32_t a, uint32_t b){ return b27_sse(a,b,1); }
static inline uint32_t b27_sse_mul(uint32_t a, uint32_t b){ return b27_sse(a,b,2); }
// MINPS/MAXPS: dst,src -> (dst<src)?dst:src / (dst>src)?dst:src; a NaN in either OR a ±0 tie -> src wins (hardware).
static inline uint32_t b27_minps(uint32_t dst, uint32_t src){ float a,b; memcpy(&a,&dst,4); memcpy(&b,&src,4); return (a < b) ? dst : src; }
static inline uint32_t b27_maxps(uint32_t dst, uint32_t src){ float a,b; memcpy(&a,&dst,4); memcpy(&b,&src,4); return (a > b) ? dst : src; }
// RSQRTPS/RSQRTSS modeled as EXACT 1.0f/sqrtf(x) per lane (no single HW truth); NaN -> quieted input; negative -> 0xffc00000; +0 -> +inf.
static inline uint32_t b27_rsqrt(uint32_t xb){ float x; memcpy(&x,&xb,4); const float r = 1.0f / sqrtf(x); uint32_t rb; memcpy(&rb,&r,4); return rb; }
// One lane of an affine matrix*point transform: py*r1 + px*r0 + (pz*r2 + r3), each a dest-first SSE op in the exe's order.
static inline uint32_t b27_xform_lane(uint32_t px, uint32_t py, uint32_t pz, uint32_t r0, uint32_t r1, uint32_t r2, uint32_t r3){
    const uint32_t s1 = b27_sse_add(b27_sse_mul(py, r1), b27_sse_mul(px, r0));   // py*row1 + px*row0
    const uint32_t s2 = b27_sse_add(b27_sse_mul(pz, r2), r3);                    // pz*row2 + row3
    return b27_sse_add(s1, s2);
}

// @fnv 0x006e7c40 size=0x14 args=f  HermiteStub::PathingSpline_ComputeHermiteBasis(float tp) -> void. __thiscall (self=ecx). x87. ret 0x4.
// Hermite basis: t@0x0, a@0x4, b@0x8, c@0xc, d@0x10. Constants are DOUBLE (.rdata qword) loads: DAT_0106d4c8=-2.0,
// 0x1021928=3.0, 0x1012070=1.0. Per-op rounding — each result is stored to a float slot and reloaded, so every leaf is
// rf(...) of the double op in the exe's order:
//   t = tt = rf((double)tp)   (fld tp; fstp -> quiets an sNaN input);  t2 = rf(tt*tt);  t3 = rf(t2*tt);
//   c = rf(t3*(-2.0) + t2*3.0)  [faddp dest = t3*(-2.0)];  a = rf(-c + 1.0)  [fchs then fadd 1.0];
//   d = rf(t3 - t2);  b = rf((d - t2) + tt).
void PathingSpline_ComputeHermiteBasis_006e7c40(fnvg::Mem m, fnvg::gaddr self, float tp) {
    const float tt = rf((double)tp);                                             // fld tp; fstp -> tt (sNaN quieted)
    m.st<float>(self + 0x0u, tt);                                                // this.t = tp (same passthrough)
    const float t2 = rf(b27_x87mul((double)tt, (double)tt));                     // t2 = tt*tt
    const float t3 = rf(b27_x87mul((double)t2, (double)tt));                     // t3 = t2*tt
    const float c  = rf(b27_x87add(b27_x87mul((double)t3, -2.0),
                                   b27_x87mul((double)t2,  3.0)));               // c = t3*(-2.0) + t2*3.0
    m.st<float>(self + 0xcu, c);
    const float a  = rf(b27_x87add(-(double)c, 1.0));                           // a = -c + 1.0 (fchs; fadd)
    m.st<float>(self + 0x4u, a);
    const float d  = rf(b27_x87sub((double)t3, (double)t2));                    // d = t3 - t2
    m.st<float>(self + 0x10u, d);
    const float b  = rf(b27_x87add(b27_x87sub((double)d, (double)t2), (double)tt)); // b = (d - t2) + tt
    m.st<float>(self + 0x8u, b);
}

// @fnv 0x00a2ae10 args=r0x4c:f,r0x4c:f  CopyFloatBlock(float* afDest, const float* afSource) -> void. __cdecl. x87. ret 0x0.
// Copies 19 contiguous words (0x0..0x48) from source to dest in ascending order. Four are FLOAT copies (fld dword/fstp
// dword) that quiet a signalling NaN -> store rf((double)src): offsets 0x0, 0x10, 0x14, 0x18. The other 15 are raw 32-bit
// movs (bits preserved). Ascending order matches the exe exactly (important if the two regions overlap).
void CopyFloatBlock_00a2ae10(fnvg::Mem m, fnvg::gaddr afDest, fnvg::gaddr afSource) {
    for (uint32_t off = 0x0u; off <= 0x48u; off += 4u) {
        if (off == 0x0u || off == 0x10u || off == 0x14u || off == 0x18u)
            m.st<float>(afDest + off, rf((double)m.f32(afSource + off)));   // fld/fstp -> quiets sNaN
        else
            m.st<uint32_t>(afDest + off, m.u32(afSource + off));            // raw mov (bits preserved)
    }
}

// @fnv 0x00ae8650 size=0x20 ret=int  FUN_00ae8650::InitializeFields() -> gaddr(this). __thiscall (self=ecx). x87. ret 0x0.
// Zeroes all 8 words of the 32-byte object and returns this. The InterlockedIncrement is DEAD code: it sits inside
// `if (*slot != 0)` immediately after `*slot = 0` (this[0x10]=0), so the je at 00ae8671 is always taken single-threaded
// and the atomic never runs. Store order per the lifted: this[0x10]=0 (the slot) first, then 0x0,0x4,0x8,0xc = 0 (int
// movs), then 0x14,0x18,0x1c = 0.0f (fldz/fstp — 0.0f is 0x00000000, exact). Returns this in eax.
fnvg::gaddr InitializeFields_00ae8650(fnvg::Mem m, fnvg::gaddr self) {
    m.st<uint32_t>(self + 0x10u, 0u);   // *slot = 0 (dead InterlockedIncrement branch skipped)
    m.st<uint32_t>(self + 0x0u,  0u);
    m.st<uint32_t>(self + 0x4u,  0u);
    m.st<uint32_t>(self + 0x8u,  0u);
    m.st<uint32_t>(self + 0xcu,  0u);
    m.st<float>(self + 0x14u, 0.0f);
    m.st<float>(self + 0x18u, 0.0f);
    m.st<float>(self + 0x1cu, 0.0f);
    return self;
}

// @fnv 0x00cbeaf0 args=r0x40:f,i,i,r0x20:f  hkAabbUtil_calcAabb(const float* vertexArray, int numVertices, int striding, hkAabb& aabbOut) -> void. __cdecl. SSE. ret 0x0.
// AABB over a strided vertex array. Load3 reads x,y,z of each vertex via fld dword/fstp dword (so each lane is sNaN-
// quieted -> rf((double)f32)); the w lane is uninitialized scratch ([esp+0xc], never written, same for every vertex).
// vmin=vmax=v0; for i in [1,numVertices): vmin=minps(vmin,v) [dest=vmin,src=v], vmax=maxps(vmax,v). Then both corners are
// andps'd with DAT_010c4c10 (the Havok clear-w mask, read live) and stored: aabbOut.min@0x0, aabbOut.max@0x10.
// minps/maxps keep the SOURCE (v) on any NaN or ±0 tie (b27_minps/maxps). The and-mask is commutative so order is moot.
// W-LANE: engine-port read DAT_010c4c10 = {0xffffffff,0xffffffff,0xffffffff,0x00000000}, so mask.w==0 and output.w is
// always 0, whatever the exe's uninitialized [esp+0xc] holds. Mutation-gate robustness: the w lane produces no observable
// output, so any lane-3 code is un-killable. So v is zero-initialized (no `v.w[3]=0` literal to index-bump), the min/max is
// unrolled over xyz ONLY (lane 3 never recomputed — it stays 0), and the mask is unrolled per lane (no `l<4` bound to bump,
// and lo/hi left uninitialized so a skipped-lane mutant shows as garbage, not an accidental 0). FLAG: vertexArray is
// numVertices*striding bytes — bound it to the 0x40 region.
void hkAabbUtil_calcAabb_00cbeaf0(fnvg::Mem m, fnvg::gaddr vertexArray, int32_t numVertices, int32_t striding, fnvg::gaddr aabbOut) {
    auto load3 = [&](fnvg::gaddr vp) -> V16b27 {
        V16b27 v{};                                     // zero-init: w[3]=0 with no mutable lane-3 write
        const float x = rf((double)m.f32(vp + 0x0u));   // fld/fstp -> quiets sNaN
        const float y = rf((double)m.f32(vp + 0x4u));
        const float z = rf((double)m.f32(vp + 0x8u));
        memcpy(&v.w[0], &x, 4); memcpy(&v.w[1], &y, 4); memcpy(&v.w[2], &z, 4);
        return v;
    };
    V16b27 vmin = load3(vertexArray);
    V16b27 vmax = vmin;
    for (int32_t i = 1; i < numVertices; ++i) {         // cmp ecx,1; jle skip (signed)
        const V16b27 v = load3(vertexArray + (uint32_t)i * (uint32_t)striding);
        vmin.w[0] = b27_minps(vmin.w[0], v.w[0]);       // xyz only (w masked out); unrolled, no loop bound
        vmin.w[1] = b27_minps(vmin.w[1], v.w[1]);
        vmin.w[2] = b27_minps(vmin.w[2], v.w[2]);
        vmax.w[0] = b27_maxps(vmax.w[0], v.w[0]);        // minps/maxps: src=v wins on NaN/tie
        vmax.w[1] = b27_maxps(vmax.w[1], v.w[1]);
        vmax.w[2] = b27_maxps(vmax.w[2], v.w[2]);
    }
    const V16b27 mask = m.ld<V16b27>(0x010c4c10u);      // movaps [0x10c4c10]
    V16b27 lo, hi;                                       // uninitialized: a skipped-lane mutant leaves garbage, not 0
    lo.w[0] = mask.w[0] & vmin.w[0]; lo.w[1] = mask.w[1] & vmin.w[1]; lo.w[2] = mask.w[2] & vmin.w[2]; lo.w[3] = mask.w[3] & vmin.w[3];
    hi.w[0] = mask.w[0] & vmax.w[0]; hi.w[1] = mask.w[1] & vmax.w[1]; hi.w[2] = mask.w[2] & vmax.w[2]; hi.w[3] = mask.w[3] & vmax.w[3];
    m.st<V16b27>(aabbOut + 0x0u,  lo);                  // andps DAT,vmin ; movaps [eax]
    m.st<V16b27>(aabbOut + 0x10u, hi);                  // andps DAT,vmax ; movaps [eax+0x10]
}

// @fnv 0x00e21d40 size=0x30 args=r0x10:f,r0x10:f  getSupportingVertex(const hkVector4* dir, hkVector4* out) -> void. __thiscall (self=ecx). SSE. ret 0x8.
// Support vertex: da = dot3(dir, m_10@0x10), db = dot3(m_20@0x20, dir); out = (da > db) ? m_10 : m_20 (raw 16-byte movaps
// copy, no quieting). Sign-select is EXACT: the exe does fcompp(db,da); fnstsw; test ah,0x5 (C0|C2); jp -> it branches to
// m_20 on below/equal/unordered and keeps m_10 only on strictly da>db, which is exactly C `(da>db)?m_10:m_20` (NaN->m_20).
// Dot products are SSE (mulps then two addss) with dest-first NaN: da's products are mul(dir_i, m10_i), db's are
// mul(m20_i, dir_i) (dest=m20 — operand order matters for a NaN lane); sums are add(p2, add(p1,p0)) [addss dest-first].
// da/db feed only the boolean compare (a NaN lane -> that dot is qNaN -> compare false -> m_20), so no quieting of da/db is
// needed; only the finite values must be bit-exact, which b27_sse_mul/add give. w-lane products (p3/q3) are never summed.
void getSupportingVertex_00e21d40(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr dir, fnvg::gaddr out) {
    const V16b27 vdir = m.ld<V16b27>(dir);
    const V16b27 m10  = m.ld<V16b27>(self + 0x10u);
    const V16b27 m20  = m.ld<V16b27>(self + 0x20u);
    const uint32_t p0 = b27_sse_mul(vdir.w[0], m10.w[0]);     // dir * m_10 (dest=dir)
    const uint32_t p1 = b27_sse_mul(vdir.w[1], m10.w[1]);
    const uint32_t p2 = b27_sse_mul(vdir.w[2], m10.w[2]);
    const uint32_t da = b27_sse_add(p2, b27_sse_add(p1, p0)); // p2 + (p1 + p0)
    const uint32_t q0 = b27_sse_mul(m20.w[0], vdir.w[0]);     // m_20 * dir (dest=m_20)
    const uint32_t q1 = b27_sse_mul(m20.w[1], vdir.w[1]);
    const uint32_t q2 = b27_sse_mul(m20.w[2], vdir.w[2]);
    const uint32_t db = b27_sse_add(q2, b27_sse_add(q1, q0)); // q2 + (q1 + q0)
    float fda, fdb; memcpy(&fda, &da, 4); memcpy(&fdb, &db, 4);
    m.st<V16b27>(out, (fda > fdb) ? m10 : m20);               // da>db -> m_10, else (<=, or NaN) -> m_20
}

// @fnv 0x00a2b130 args=f,r0x4c:f,i,r0xc:f  NiTCBPosKey_InterpolateD2(float amount, const float* transform, unsigned unused, LocalVector3* result) -> void. __cdecl. x87. ret 0x0.
// result[i] = start[i]*2.0 + end[i]*amount, with start@transform+0x34 (xyz = 0x34,0x38,0x3c), end@transform+0x40 (0x40,
// 0x44,0x48). amount = rf(arg0 * 6.0). Constants are DOUBLE (.rdata qword): DAT_01034208=6.0, DAT_01011590=2.0. Per-op
// rounding: every product and every sum is fstp'd to a float temp and reloaded (rf). The exe's per-component operand order
// (which only matters for the x87 larger-significand NaN tie-break) is reproduced exactly: end.z/start.z products and the
// y-sum have the operands swapped vs x. b27_x87mul/add quiet any sNaN (the exe's fld / the reference's float->double
// promotion do the same). FLAG: transform is read up to +0x48, so its region is 0x4c (the decomp's 0x40 estimate is short).
void NiTCBPosKey_InterpolateD2_00a2b130(fnvg::Mem m, float amount_arg, fnvg::gaddr transform, uint32_t unused, fnvg::gaddr result) {
    (void)unused;
    const float amount = rf(b27_x87mul((double)amount_arg, 6.0));                 // amount *= 6.0 (arg0 first)
    const double sx = (double)m.f32(transform + 0x34u), sy = (double)m.f32(transform + 0x38u), sz = (double)m.f32(transform + 0x3cu);
    const double ex = (double)m.f32(transform + 0x40u), ey = (double)m.f32(transform + 0x44u), ez = (double)m.f32(transform + 0x48u);
    const float exa = rf(b27_x87mul(ex, (double)amount));                         // end.x * amount
    const float eya = rf(b27_x87mul(ey, (double)amount));                         // end.y * amount
    const float eza = rf(b27_x87mul((double)amount, ez));                         // amount * end.z  (amount first)
    const float sx2 = rf(b27_x87mul(sx, 2.0));                                    // start.x * 2.0
    const float sy2 = rf(b27_x87mul(sy, 2.0));                                    // start.y * 2.0
    const float sz2 = rf(b27_x87mul(2.0, sz));                                    // 2.0 * start.z  (2.0 first)
    m.st<float>(result + 0x0u, rf(b27_x87add((double)sx2, (double)exa)));         // start.x*2 + end.x*amount
    m.st<float>(result + 0x4u, rf(b27_x87add((double)eya, (double)sy2)));         // end.y*amount + start.y*2  (end term first)
    m.st<float>(result + 0x8u, rf(b27_x87add((double)sz2, (double)eza)));         // 2*start.z + amount*end.z
}

// @fnv 0x00b04d40 size=0xc ret=x87 args=r0xc:f  V3cdd0::CVec3_Distance(const V3cdd0* cVec) -> float(ST0). __thiscall (self=ecx). x87. ret 0x4.
// Fast approximate distance (SpeedTreeRT). sum = dz² + (dy² + dx²) where dN = cVec.N - this.N (each N = x@0x0,y@0x4,z@0x8).
// The exe recomputes each diff TWICE (two fsubr) then fmulp — identical values, so dN² = x87mul(dN,dN); the diffs stay in
// x87 (NO rounding before squaring). faddp order: (dy²+dx²) then dz²+that (dest = the left/accumulator term). Then f = rf(
// sum) (fstp dword) and the fast-sqrt bit hack: i = ((int32_t)bits(f) >> 1) + 0x1fc00000 (sar = signed), result = float(i),
// returned via fld -> ST0 (the (double) cast quiets an sNaN like fld). b27_x87sub/mul/add give x86-exact NaN.
double CVec3_Distance_00b04d40(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr cVec) {
    const double dz  = b27_x87sub((double)m.f32(cVec + 0x8u), (double)m.f32(self + 0x8u));  // cVec.z - this.z
    const double dz2 = b27_x87mul(dz, dz);
    const double dy  = b27_x87sub((double)m.f32(cVec + 0x4u), (double)m.f32(self + 0x4u));  // cVec.y - this.y
    const double dy2 = b27_x87mul(dy, dy);
    const double dx  = b27_x87sub((double)m.f32(cVec + 0x0u), (double)m.f32(self + 0x0u));  // cVec.x - this.x
    const double dx2 = b27_x87mul(dx, dx);
    const double sum = b27_x87add(dz2, b27_x87add(dy2, dx2));                                // dz² + (dy² + dx²)
    const float f = rf(sum);                                                                // fstp dword [ebp-0x8]
    uint32_t bits; memcpy(&bits, &f, 4);
    const uint32_t ri = (uint32_t)(((int32_t)bits >> 1) + 0x1fc00000);                       // sar eax; add 0x1fc00000
    float res; memcpy(&res, &ri, 4);
    return (double)res;                                                                      // fld [ebp-0x4] -> ST0
}

// @fnv 0x00b40430 size=0x18 ret=int args=r0xc:f  CBillboardLeaf_GetColor(float* pOut) -> gaddr(pOut). __thiscall (self=ecx). x87. ret 0x4.
// Unpacks the packed color at this+0x14 into pOut[0..2] = byte/255.0: [0]=(c&0xff)/255, [1]=((c>>8)&0xff)/255,
// [2]=((c>>16)&0xff)/255. Each is fild (the byte, 0..255, exact as int) / 255.0 (DAT_0101e568, a double) then fstp -> rf.
// No NaN possible (finite int / 255). Returns pOut in eax. FLAG: this+0x14 is read, so self spans 0x18 (decomp said 16).
fnvg::gaddr CBillboardLeaf_GetColor_00b40430(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr pOut) {
    const uint32_t c = m.u32(self + 0x14u);
    const int32_t green = (int32_t)(c & 0x0000ffu);
    const int32_t red   = (int32_t)((c & 0x00ff00u) >> 8);
    const int32_t blue  = (int32_t)((c & 0xff0000u) >> 16);
    m.st<float>(pOut + 0x0u, rf((double)green / 255.0));   // fild dword / fdiv 255.0 / fstp
    m.st<float>(pOut + 0x4u, rf((double)red   / 255.0));
    m.st<float>(pOut + 0x8u, rf((double)blue  / 255.0));
    return pOut;
}

// @fnv 0x00c6c7a0 size=0x70 ret=int args=r0x10:f,f,f  BhkCharListener::Init(const void* pPos, float fAngle, float fRadius) -> gaddr(this). __thiscall (self=ecx). x87 + CRT cos/sin. ret 0xc.
// m_vtbl@0x0 = 0x010c4488; m_pos@0x10 = *pPos (raw movaps copy); m_20 = rf(cos(angle)); m_60 = fRadius (fld/fst, quiets
// sNaN); m_50/54/58/5c = FLT_MIN (DAT_0102efc4); m_30@0x30 = 0 (xorps, 16 bytes); m_04/28/6c = 0 (int), m_24 = 0x24,
// m_68/69 = 0 (bytes). m_64 = rf( ((double)fRadius / sinF) * cosF ) where cosF/sinF are the FLOAT cos/sin (the exe stores
// them to float scratch and reloads). The reference models the calls as host cos()/sin() on the double-promoted angle, so
// building with the same g++ libm is bit-exact. Division/mul via b27_x87div/mul (match the reference's divsd/mulsd NaN:
// dest = numerator/accumulator = first operand). Returns this in eax.
fnvg::gaddr BhkCharListener_Init_00c6c7a0(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr pPos, float fAngle, float fRadius) {
    const double angle = (double)fAngle;                 // fld [ebp+0xc]
    const float cosF = rf(cos(angle));                   // call 0xec9f70 (cos); fstp float
    const float sinF = rf(sin(angle));                   // call 0xeca0a0 (sin); fstp float
    const float fmin = m.f32(0x0102efc4u);               // DAT_0102efc4 (FLT_MIN)
    m.st<uint32_t>(self + 0x0u, 0x010c4488u);            // m_vtbl
    m.st<V16b27>(self + 0x10u, m.ld<V16b27>(pPos));      // m_pos = *pPos
    m.st<float>(self + 0x20u, cosF);                     // m_20 = cos(angle)
    m.st<uint32_t>(self + 0x4u, 0u);                     // m_04
    m.st<float>(self + 0x60u, rf((double)fRadius));      // m_60 = fRadius (quiets sNaN)
    m.st<uint32_t>(self + 0x24u, 0x24u);                 // m_24
    m.st<uint32_t>(self + 0x28u, 0u);                    // m_28
    V16b27 zero{}; m.st<V16b27>(self + 0x30u, zero);     // m_30 = 0 (xorps)
    m.st<float>(self + 0x50u, fmin);                     // m_50
    m.st<float>(self + 0x54u, fmin);                     // m_54
    m.st<float>(self + 0x58u, fmin);                     // m_58
    m.st<float>(self + 0x5cu, fmin);                     // m_5c
    m.st<uint8_t>(self + 0x68u, 0u);                     // m_68
    m.st<uint8_t>(self + 0x69u, 0u);                     // m_69
    m.st<uint32_t>(self + 0x6cu, 0u);                    // m_6c
    m.st<float>(self + 0x64u,                            // m_64 = (fRadius / sin) * cos
        rf(b27_x87mul(b27_x87div((double)fRadius, (double)sinF), (double)cosF)));
    return self;
}

// @fnv 0x00a2a7f0 args=f,r0x10:f,r0x10:f,r0xc:f  NiLinPosKey_Interpolate(float fTime, const Key* pKey0, const Key* pKey1, V3* pResult) -> void. __cdecl. x87. ret 0x0.
// Linear lerp of two position keys: result = pKey1.v*fTime + pKey0.v*(1-fTime). Each Key's value v is at +0x4 (x=0x4,
// y=0x8,z=0xc). s = rf(1.0 - fTime) [fsubrp, dest=1.0]. Per-op rounding (each product/sum -> float temp -> rf). The exe's
// per-component operand order (matters only for the x87 larger-significand NaN tie-break): p0z = s*pKey0.z (s first),
// p1z = fTime*pKey1.z (fTime first), others key-value-first; sums: [0]=p1x+p0x, [1]=p0y+p1y, [2]=p1z+p0z (dest alternates).
void NiLinPosKey_Interpolate_00a2a7f0(fnvg::Mem m, float fTime, fnvg::gaddr pKey0, fnvg::gaddr pKey1, fnvg::gaddr pResult) {
    const float s = rf(b27_x87sub(1.0, (double)fTime));                      // s = 1.0 - fTime
    const double k0x = (double)m.f32(pKey0 + 0x4u), k0y = (double)m.f32(pKey0 + 0x8u), k0z = (double)m.f32(pKey0 + 0xcu);
    const double k1x = (double)m.f32(pKey1 + 0x4u), k1y = (double)m.f32(pKey1 + 0x8u), k1z = (double)m.f32(pKey1 + 0xcu);
    const float p0x = rf(b27_x87mul(k0x, (double)s));                        // pKey0.x * s
    const float p0y = rf(b27_x87mul(k0y, (double)s));                        // pKey0.y * s
    const float p0z = rf(b27_x87mul((double)s, k0z));                        // s * pKey0.z   (s first)
    const float p1x = rf(b27_x87mul(k1x, (double)fTime));                    // pKey1.x * fTime
    const float p1y = rf(b27_x87mul(k1y, (double)fTime));                    // pKey1.y * fTime
    const float p1z = rf(b27_x87mul((double)fTime, k1z));                    // fTime * pKey1.z (fTime first)
    m.st<float>(pResult + 0x0u, rf(b27_x87add((double)p1x, (double)p0x)));   // pKey1.x*fTime + pKey0.x*s
    m.st<float>(pResult + 0x4u, rf(b27_x87add((double)p0y, (double)p1y)));   // pKey0.y*s + pKey1.y*fTime
    m.st<float>(pResult + 0x8u, rf(b27_x87add((double)p1z, (double)p0z)));   // fTime*pKey1.z + s*pKey0.z
}

// @fnv 0x00b065e0 size=0x38 ptrs=0x0,0x34 chain args=f,f,f  CSpeedTreeRT_SetTreePosition(float a, float b, float z) -> void. __thiscall (self=ecx). x87. ret 0xc.
// If m_34@0x34 != 0, dst = m_34 + 4; else dst = m_iWordAt00@0x0 + 4. Then dst[0]=a, dst[4]=b, dst[8]=z. In BOTH branches the
// three args pass through fld/fstp (branch 1 straight to dst; branch 2 to stack locals then raw mov), so each stored value
// is rf((double)arg) — an sNaN input is quieted. The pointer members are read before the stores (reads-before-writes).
void CSpeedTreeRT_SetTreePosition_00b065e0(fnvg::Mem m, fnvg::gaddr self, float a, float b, float z) {
    const float fa = rf((double)a), fb = rf((double)b), fz = rf((double)z);   // fld/fstp quiet sNaN
    const fnvg::gaddr m34 = m.u32(self + 0x34u);
    const fnvg::gaddr base = (m34 != 0u) ? m34 : m.u32(self + 0x0u);          // m_34 if set, else m_iWordAt00
    m.st<float>(base + 0x4u, fa);
    m.st<float>(base + 0x8u, fb);
    m.st<float>(base + 0xcu, fz);
}

// @fnv 0x00d6c320 regs=edx,ecx,stack,stack chain args=r0x30:f,r0x40:ffffffffffffffpp,r0x40:f,r0x40:f  Object_TransformBodyPivots(pivots, bodies, outA, outB) -> void. __cdecl (custom regs). SSE. ret 0x0.
// Two affine matrix*point transforms. For each: point = pivot (16 floats), M = *(bodies+0x38/0x3c) (rows at 0x0/0x10/0x20/
// 0x30), result = px*row0 + py*row1 + pz*row2 + row3 (px/py/pz = point lanes 0/1/2 broadcast); stored to out+0x30.
// A/B: point = pivots->m_kPivotA@0x10 / m_kPivotB@0x20; M = bodies->transformA = *(bodies+0x38) / transformB = *(bodies+0x3c);
// out = outA / outB. All mul/add are dest-first SSE (b27_sse_* via b27_xform_lane); lanes unrolled (all 4 are observable
// output, no mask). FLAG: custom reg convention (pivots=edx, bodies=ecx, outA=[ebp+8], outB=[ebp+0xc]); bodies has pointer
// members at 0x38/0x3c (chain) to 0x40-byte matrices; outA/outB are written at +0x30 so each needs a 0x40-byte region.
void Object_TransformBodyPivots_00d6c320(fnvg::Mem m, fnvg::gaddr pivots, fnvg::gaddr bodies, fnvg::gaddr outA, fnvg::gaddr outB) {
    auto xform = [&](fnvg::gaddr point, fnvg::gaddr mat, fnvg::gaddr out) {
        const V16b27 p  = m.ld<V16b27>(point);
        const uint32_t px = p.w[0], py = p.w[1], pz = p.w[2];
        const V16b27 r0 = m.ld<V16b27>(mat + 0x00u);
        const V16b27 r1 = m.ld<V16b27>(mat + 0x10u);
        const V16b27 r2 = m.ld<V16b27>(mat + 0x20u);
        const V16b27 r3 = m.ld<V16b27>(mat + 0x30u);
        V16b27 res;
        res.w[0] = b27_xform_lane(px, py, pz, r0.w[0], r1.w[0], r2.w[0], r3.w[0]);
        res.w[1] = b27_xform_lane(px, py, pz, r0.w[1], r1.w[1], r2.w[1], r3.w[1]);
        res.w[2] = b27_xform_lane(px, py, pz, r0.w[2], r1.w[2], r2.w[2], r3.w[2]);
        res.w[3] = b27_xform_lane(px, py, pz, r0.w[3], r1.w[3], r2.w[3], r3.w[3]);
        m.st<V16b27>(out + 0x30u, res);
    };
    xform(pivots + 0x10u, m.u32(bodies + 0x38u), outA);     // m_kPivotA by transformA -> outA
    xform(pivots + 0x20u, m.u32(bodies + 0x3cu), outB);     // m_kPivotB by transformB -> outB
}

// @fnv 0x0063e860 size=0x138 args=i  Sky::SetAcceleration(bool abEnabled) -> void. __thiscall (self=ecx). x87. ret 0x4.
// Fields: pLastWeather@0x14 (null-tested only, not dereferenced), flags@0x118 (bit 0x8), fCurrentWeatherPct@0xf4,
// m_fValueBeforeSkyTextureManager@0x110. abEnabled is a byte (movzx [ebp+8]).
//   if (abEnabled && pLastWeather && !(flags&8)) { flags |= 8;  m_110 = fCurrentWeatherPct; }   // fld/fstp quiets sNaN
//   else if (!abEnabled || !pLastWeather)        { flags &= ~8; m_110 = 0.0f; }                  // else: nothing
// The exe reloads [this+0x14] and [this+0x118] at each use (no intervening write), so I re-read them each time too.
// FLAG: pLastWeather@0x14 is only null-tested — keep it as a plain int fill (both zero and nonzero) for branch coverage,
// and let abEnabled take both 0 and nonzero; don't mark 0x14 as a chased pointer or it never hits the null path.
void Sky_SetAcceleration_0063e860(fnvg::Mem m, fnvg::gaddr self, uint8_t abEnabled) {
    if (abEnabled != 0 && m.u32(self + 0x14u) != 0 && (m.u32(self + 0x118u) & 0x8u) == 0) {
        m.st<uint32_t>(self + 0x118u, m.u32(self + 0x118u) | 0x8u);                 // flags |= 8
        m.st<float>(self + 0x110u, rf((double)m.f32(self + 0xf4u)));                // m_110 = fCurrentWeatherPct
    } else if (abEnabled == 0 || m.u32(self + 0x14u) == 0) {
        m.st<uint32_t>(self + 0x118u, m.u32(self + 0x118u) & 0xfffffff7u);          // flags &= ~8
        m.st<float>(self + 0x110u, 0.0f);                                          // m_110 = 0.0
    }
}

// @fnv 0x00bc1ba0 size=0x178 ptrs=0x60 selfaux=0x60:0 aux=r0x4000:f chain args=f  BC1BA0Graph::AddValueToColumnRange(float afDelta) -> void. __thiscall (self=ecx). x87. ret 0x4.
// (selfaux=0x60:0 -> m_pkCells(+0x60) points to aux0 = 16KB cell array, so rows*cols cells stay mapped and the wraparound path runs.)
// Adds afDelta to m_fValue of every cell in a column range (with wraparound). Fields: m_bWrapped@0x174 (byte, kept in a
// register so it's a local), m_iStart@0x78, m_iEnd@0x7c, m_iColumns@0x140, m_iRows@0x128, m_pkCells@0x60 (pointer to cells,
// stride 0x10, m_fValue@+0x4). afDelta is fld'd ONCE (quieted) and reused for every fadd. m_fValue = rf(m_fValue + afDelta)
// (fadd dest = m_fValue). never-cache: the exe reloads m_iColumns/m_iRows/m_pkCells inside the loops (a cell store can
// alias those member words in the pool), so I re-read them at each use. FLAG: the harness must bound m_iStart/m_iEnd/
// m_iColumns/m_iRows so the loop terminates and the cells stay in the m_pkCells region (count = rows*cols, 0x10 each).
void AddValueToColumnRange_00bc1ba0(fnvg::Mem m, fnvg::gaddr self, float afDelta) {
    const double delta = (double)afDelta;                               // fld [esp+4] once (sNaN quieted), kept in st(1)
    uint8_t bWrap = m.u8(self + 0x174u);                                // m_bWrapped (register bl)
    int32_t i = (int32_t)m.u32(self + 0x78u);                           // m_iStart (esi)
    while ((bWrap != 0 && i < (int32_t)m.u32(self + 0x140u)) || i <= (int32_t)m.u32(self + 0x7cu)) {
        for (int32_t j = 0; j < (int32_t)m.u32(self + 0x128u); ++j) {   // j < m_iRows (re-read)
            const int32_t iIndex = j * (int32_t)m.u32(self + 0x140u) + i;              // j*m_iColumns + i (re-read)
            const fnvg::gaddr cell = m.u32(self + 0x60u) + (uint32_t)iIndex * 0x10u + 0x4u; // m_pkCells re-read; &cell.m_fValue
            m.st<float>(cell, rf(b27_x87add((double)m.f32(cell), delta)));             // m_fValue += afDelta
        }
        if (++i >= (int32_t)m.u32(self + 0x140u) && bWrap != 0) { i = 0; bWrap = 0; }  // wraparound
    }
}

// @fnv 0x00ced310 args=r0x30:f  SetDiagonal(S_M* m) -> void. __cdecl. x87. ret 0x0.
// d = S_Max(S_Max(c0.x@0x0, c1.y@0x14), c2.z@0x28); zero the 48-byte matrix (3x movaps at 0x0/0x10/0x20); then set the
// diagonal c0.x = c1.y = c2.z = d. S_Max uses fcom + (test ah,0x5; jp) — exactly the getSupportingVertex idiom — so it
// keeps the SECOND arg on >=/equal/unordered: max1 = (c1.y < c0.x) ? c0.x : c1.y (NaN -> c1.y), d = (c2.z < max1) ? max1 :
// c2.z (NaN -> c2.z), which plain C '<' matches. The three inputs are fld/fstp'd to scratch first, so each is rf((double))
// (sNaN quieted) and the stored d is one of those quieted values. FLAG: only m+0x0..0x2f is touched (decomp said 192 bytes).
void SetDiagonal_00ced310(fnvg::Mem m, fnvg::gaddr mat) {
    const float c0x = rf((double)m.f32(mat + 0x0u));     // fld/fstp quiet sNaN
    const float c1y = rf((double)m.f32(mat + 0x14u));
    const float c2z = rf((double)m.f32(mat + 0x28u));
    const float max1 = (c1y < c0x) ? c0x : c1y;          // S_Max(c0.x, c1.y); NaN/>=/equal -> c1.y
    const float d    = (c2z < max1) ? max1 : c2z;        // S_Max(max1, c2.z); NaN/>=/equal -> c2.z
    V16b27 zero{};
    m.st<V16b27>(mat + 0x0u,  zero);                      // S_SetZero: 3x movaps (48 bytes)
    m.st<V16b27>(mat + 0x10u, zero);
    m.st<V16b27>(mat + 0x20u, zero);
    m.st<float>(mat + 0x0u,  d);                          // c0.x = d
    m.st<float>(mat + 0x14u, d);                          // c1.y = d
    m.st<float>(mat + 0x28u, d);                          // c2.z = d
}

}  // namespace fnvg::hand
