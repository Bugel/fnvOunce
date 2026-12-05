// Guest-layout hand-port batch 33 (Claude's set) — x86-EXACT (option B): SSE dest-first NaN + 0xffc00000 default; x87
// larger-significand NaN (tie->dest) + 0xfff8...; minps/maxps keep the SOURCE operand on any NaN; an x87 fld/fstp
// passthrough quiets an sNaN via rf(); dead/masked lanes zero-init + lane loops unrolled; never-cache (re-read reloaded
// loop fields AND loop BOUNDS); regs= ONLY when the lifted TAKES a param in a register; a dereferenced pointer ARG is a
// REGION r0xNN:kind + chain, never a bare `p`; CRT transcendentals -> host libm; fsubr/fdivr -> X87_SUB/DIV(mem,st) tie->mem.
// rcpps/rsqrt modeled EXACT. Ground truth = lifted + symx87 in guest_hand_batch33.md. g++ 14.2 x86-64 -O2 -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>
#include <string.h>

namespace fnvg::hand {

using fnvg::rf;

struct V16b33 { uint32_t w[4]; };

// x87 x86-exact binary op (larger significand of two NaNs, tie -> dest/left; one NaN -> it; invalid -> 0xfff8...).
static inline bool   b33_dnan(double d){ uint64_t u; memcpy(&u,&d,8); return (u & 0x7fffffffffffffffull) > 0x7ff0000000000000ull; }
static inline double b33_x87pick(double a, double b){
    uint64_t ba, bv; memcpy(&ba,&a,8); memcpy(&bv,&b,8);
    const bool na = b33_dnan(a), nb = b33_dnan(b);
    uint64_t w = (na && nb) ? (((bv & 0x000fffffffffffffull) > (ba & 0x000fffffffffffffull)) ? bv : ba)
                            : (na ? ba : bv);
    w |= 0x0008000000000000ull;
    double r; memcpy(&r,&w,8); return r;
}
static inline double b33_x87fix(double r){ if (b33_dnan(r)){ uint64_t w=0xfff8000000000000ull; double d; memcpy(&d,&w,8); return d; } return r; }
static inline double b33_x87mul(double a, double b){ return (b33_dnan(a)||b33_dnan(b)) ? b33_x87pick(a,b) : b33_x87fix(a*b); }
static inline double b33_x87add(double a, double b){ return (b33_dnan(a)||b33_dnan(b)) ? b33_x87pick(a,b) : b33_x87fix(a+b); }
static inline double b33_x87sub(double a, double b){ return (b33_dnan(a)||b33_dnan(b)) ? b33_x87pick(a,b) : b33_x87fix(a-b); }
static inline double b33_x87div(double a, double b){ return (b33_dnan(a)||b33_dnan(b)) ? b33_x87pick(a,b) : b33_x87fix(a/b); }
// __ftol2 (float->int, truncate): int64; NaN/out-of-int64-range -> 0x8000000000000000; low 32 = eax.
static inline int32_t b33_ftol(double x){ if (!(x >= -9223372036854775808.0 && x < 9223372036854775808.0)) return 0; return (int32_t)(int64_t)x; }
// dword fistp truncate (CW|0xc00): NaN/out-of-int32-range -> INT32_MIN; else truncate toward zero.
static inline int32_t b33_fistp_trunc(double x){ return (x >= -2147483648.0 && x < 2147483648.0) ? (int32_t)x : (int32_t)0x80000000; }
// dword fistp round-to-nearest-even (bare, default CW): NaN/overflow -> INT32_MIN.
static inline int32_t b33_fistp_round(double x){ return (x >= -2147483648.0 && x < 2147483648.0) ? (int32_t)llrint(x) : (int32_t)0x80000000; }

// SSE lane op, x86-exact (dest(first) NaN quieted, else src NaN quieted, else op; invalid -> 0xffc00000). op 0=add,1=sub,2=mul,3=div.
static inline bool     b33_fnan(float f){ uint32_t u; memcpy(&u,&f,4); return (u & 0x7fffffffu) > 0x7f800000u; }
static inline uint32_t b33_sse(uint32_t da, uint32_t sb, int op){
    float a, b; memcpy(&a,&da,4); memcpy(&b,&sb,4);
    if (b33_fnan(a)) return da | 0x00400000u;
    if (b33_fnan(b)) return sb | 0x00400000u;
    const float r = (op == 0) ? (a + b) : (op == 1) ? (a - b) : (op == 2) ? (a * b) : (a / b);
    if (b33_fnan(r)) return 0xffc00000u;
    uint32_t rb; memcpy(&rb,&r,4); return rb;
}
static inline uint32_t b33_sse_add(uint32_t a, uint32_t b){ return b33_sse(a,b,0); }
static inline uint32_t b33_sse_sub(uint32_t a, uint32_t b){ return b33_sse(a,b,1); }
static inline uint32_t b33_sse_mul(uint32_t a, uint32_t b){ return b33_sse(a,b,2); }
static inline uint32_t b33_sse_div(uint32_t a, uint32_t b){ return b33_sse(a,b,3); }
// MINPS/MAXPS: dst,src -> (dst<src)?dst:src / (dst>src)?dst:src; NaN in either OR a +-0 tie -> src wins.
static inline uint32_t b33_minps(uint32_t dst, uint32_t src){ float a,b; memcpy(&a,&dst,4); memcpy(&b,&src,4); return (a < b) ? dst : src; }
static inline uint32_t b33_maxps(uint32_t dst, uint32_t src){ float a,b; memcpy(&a,&dst,4); memcpy(&b,&src,4); return (a > b) ? dst : src; }
// RSQRTPS/RSQRTSS and RCPPS modeled EXACT (deterministic reference). NaN input -> quieted (sign preserved for rcp).
static inline uint32_t b33_rsqrt(uint32_t xb){ float x; memcpy(&x,&xb,4); const float r = 1.0f / sqrtf(x); uint32_t rb; memcpy(&rb,&r,4); return rb; }
static inline uint32_t b33_rcp(uint32_t sb){ float s; memcpy(&s,&sb,4); if (b33_fnan(s)) return sb | 0x00400000u; const float r = 1.0f / s; uint32_t rb; memcpy(&rb,&r,4); return rb; }

// @fnv 0x00c9ab10 ptrs=0x3c floats=0x14,0x18 chain  bhkBlendController::FixStartAndEndTimes() -> void. __thiscall (self=ecx). x87. ret 0x0.
// Clamp start/end key times. count = this->unk48@0x48 (int). count==0 -> unk14=unk18=0.0. else: values=this->unk3c@0x3c (float*);
// first=rf(values[0]); value=rf(unk14@0x14); result=rf(unk18@0x18); if (value > first || (double)value == +FLT_MAX[0x10231b0 qword])
// value=first; last=rf(values[count*3-3]); if (result > last || (double)result == -FLT_MAX[0x10241b0]) result=last. Stores unk14=rf(
// value), unk18=rf(result). The compares are jnp idioms decoded to ORDERED `>` / `==` (NaN -> no clamp). All fld/fstp = rf. READ-ALL-
// THEN-WRITE (unk14/unk18 written last), so values[] aliasing them is safe. HARNESS: unk3c@0x3c is a pool pointer (ptrs=0x3c chain)
// to a float array >= count*3-3+1 floats; count often small. unk14/18 float (floats=). FLT_MAX consts are .rdata doubles (qword).
void FixStartAndEndTimes_00c9ab10(fnvg::Mem m, fnvg::gaddr self) {
    const int32_t count = (int32_t)m.u32(self + 0x48u);
    float value, result;
    if (count == 0) {
        value = 0.0f; result = 0.0f;
    } else {
        const fnvg::gaddr values = m.u32(self + 0x3cu);                    // this->unk3c
        const float first = rf((double)m.f32(values + 0x0u));             // values[0]
        value  = rf((double)m.f32(self + 0x14u));                         // this->unk14
        result = rf((double)m.f32(self + 0x18u));                         // this->unk18
        if (value > first || (double)value == m.f64(0x010231b0u)) value = first;        // clamp to first (ordered; +FLT_MAX)
        const float last = rf((double)m.f32(values + (uint32_t)count * 12u - 12u));      // values[count*3-3]
        if (result > last || (double)result == m.f64(0x010241b0u)) result = last;       // clamp to last (ordered; -FLT_MAX)
    }
    m.st<float>(self + 0x14u, rf((double)value));                         // this->unk14 = value
    m.st<float>(self + 0x18u, rf((double)result));                       // this->unk18 = result
}

// @fnv 0x00d11020 size=0xa0 floats=0x20-0x3c args=r0x10:f,r0x10:f,r0x10:f  hkp3AxisSweep::set32BitOffsetAndScale(offsetLow, offsetHigh, scale) -> void. __thiscall (self=ecx). x87/SSE. ret 0xc.
// Raw movaps copies: at70@0x70=offsetLow, at80@0x80=offsetHigh, at90@0x90=scale (all 4 lanes, no NaN). span = aabbMax@0x30 - aabbMin
// @0x20 (subps). spanInv.i = rf(1.0 / span.i) [x87 div, i=x/y/z]. Outputs, each with lane3 ZEROED (zeroElement3): at40@0x40 =
// {offsetLow.xyz, 0}; at50@0x50 = {offsetLow.i + DAT_010cd5b4*span.i, 0} (mul dest=DAT_5b4 broadcast, add dest=mul); vScale@0x60 =
// {spanInv.i * DAT_010cd5b0, 0} (mul dest=spanInv). PURE read-all-then-write: self, offsetLow/High/scale are 4 SEPARATE regions (no
// aliasing), so compute finals directly with lane3=0 (the exe's write-then-reread zeroElement3 is folded in). HARNESS: this 0xa0 shell,
// aabbMin/Max read as float (floats=0x20-0x3c); the 3 args are 16B float regions; DAT_5b4/5b0 .rdata floats (movss).
void set32BitOffsetAndScale_00d11020(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr offsetLow, fnvg::gaddr offsetHigh, fnvg::gaddr scale) {
    auto fb = [](uint32_t b){ float f; memcpy(&f,&b,4); return f; };
    auto bits = [](float f){ uint32_t b; memcpy(&b,&f,4); return b; };
    m.st<V16b33>(self + 0x70u, m.ld<V16b33>(offsetLow));                   // at70 = offsetLow (raw)
    m.st<V16b33>(self + 0x80u, m.ld<V16b33>(offsetHigh));                  // at80 = offsetHigh (raw)
    m.st<V16b33>(self + 0x90u, m.ld<V16b33>(scale));                       // at90 = scale (raw)
    const uint32_t ox=m.u32(offsetLow+0x0u), oy=m.u32(offsetLow+0x4u), oz=m.u32(offsetLow+0x8u);  // offsetLow xyz
    const uint32_t spx=b33_sse_sub(m.u32(self+0x30u), m.u32(self+0x20u));  // span = aabbMax - aabbMin
    const uint32_t spy=b33_sse_sub(m.u32(self+0x34u), m.u32(self+0x24u));
    const uint32_t spz=b33_sse_sub(m.u32(self+0x38u), m.u32(self+0x28u));
    const uint32_t d5b4=m.u32(0x010cd5b4u), d5b0=m.u32(0x010cd5b0u);
    // at40 = {offsetLow.xyz, 0}
    m.st<uint32_t>(self+0x40u, ox); m.st<uint32_t>(self+0x44u, oy); m.st<uint32_t>(self+0x48u, oz); m.st<uint32_t>(self+0x4cu, 0u);
    // at50 = {offsetLow.i + DAT_5b4*span.i, 0}
    m.st<uint32_t>(self+0x50u, b33_sse_add(b33_sse_mul(d5b4, spx), ox));
    m.st<uint32_t>(self+0x54u, b33_sse_add(b33_sse_mul(d5b4, spy), oy));
    m.st<uint32_t>(self+0x58u, b33_sse_add(b33_sse_mul(d5b4, spz), oz));
    m.st<uint32_t>(self+0x5cu, 0u);
    // vScale = {(1/span.i) * DAT_5b0, 0}
    const uint32_t six=bits(rf(b33_x87div(1.0, (double)fb(spx))));          // spanInv.x = 1/span.x (x87)
    const uint32_t siy=bits(rf(b33_x87div(1.0, (double)fb(spy))));
    const uint32_t siz=bits(rf(b33_x87div(1.0, (double)fb(spz))));
    m.st<uint32_t>(self+0x60u, b33_sse_mul(six, d5b0));                     // vScale dest = spanInv
    m.st<uint32_t>(self+0x64u, b33_sse_mul(siy, d5b0));
    m.st<uint32_t>(self+0x68u, b33_sse_mul(siz, d5b0));
    m.st<uint32_t>(self+0x6cu, 0u);
}

// @fnv 0x00a27c80 args=f,r0x40:f,i,r0xc:f  EvaluateCubicKey(float fTime, const CubicKey& kKey, uint unused, Point3& kResult) -> void. __cdecl. x87.
// Per-component cubic Horner (per-op rounded, every symx87 f32{} = rf): result[k] = value[k] + t*(B[k] + t*(C[k] + t*D[k])). Fields
// per component (x/y/z, +4 each): value @0x4/0x8/0xc; B @0x1c/0x20/0x24; C @0x28/0x2c/0x30; D @0x34/0x38/0x3c. t kept in ST0, reused.
// Steps (dest-first verified = symx87 left operand): a=rf(D*t); b=rf(C+a); c=rf(b*t); d=rf(B+c); e=rf(d*t) for X/Y but rf(t*d) for Z
// (FLIPPED dest, like a27d60's z); result=rf(value+e). unused arg ignored. PURE: kKey read, kResult (separate region) written last.
void EvaluateCubicKey_00a27c80(fnvg::Mem m, float fTime, fnvg::gaddr kKey, uint32_t unused, fnvg::gaddr kResult) {
    (void)unused;
    const double t = (double)fTime;
    auto horner = [&](uint32_t voff, uint32_t boff, uint32_t coff, uint32_t doff, bool flipE) -> float {
        const double D=(double)m.f32(kKey+doff), C=(double)m.f32(kKey+coff), B=(double)m.f32(kKey+boff), V=(double)m.f32(kKey+voff);
        const double a=(double)rf(b33_x87mul(D, t));
        const double b=(double)rf(b33_x87add(C, a));
        const double c=(double)rf(b33_x87mul(b, t));
        const double d=(double)rf(b33_x87add(B, c));
        const double e=flipE ? (double)rf(b33_x87mul(t, d)) : (double)rf(b33_x87mul(d, t));
        return rf(b33_x87add(V, e));
    };
    m.st<float>(kResult + 0x0u, horner(0x4u, 0x1cu, 0x28u, 0x34u, false));   // x
    m.st<float>(kResult + 0x4u, horner(0x8u, 0x20u, 0x2cu, 0x38u, false));   // y
    m.st<float>(kResult + 0x8u, horner(0xcu, 0x24u, 0x30u, 0x3cu, true));    // z (t*d flipped)
}

// @fnv 0x00a2af70 args=f,r0x130:f,i,r0x30:f  NiTCBPosKey::Interpolate(float fTime, Key* pKey0, int pKey1, V* pResult) -> void. __cdecl. x87.
// SAME per-component cubic Horner as a27c80, offsets shifted +0xc for B/C/D (value same). result[k] = value[k] + t*(B[k] + t*(C[k] +
// t*D[k])), per-op rf. Fields (x/y/z, +4 each): value @0x4/0x8/0xc; B @0x28/0x2c/0x30; C @0x34/0x38/0x3c; D @0x40/0x44/0x48. Steps
// a=rf(D*t); b=rf(C+a); c=rf(b*t); d=rf(B+c); e=rf(d*t) X/Y but rf(t*d) Z (flipped); result=rf(value+e). dest-first verified. PURE.
void NiTCBPosKey_Interpolate_00a2af70(fnvg::Mem m, float fTime, fnvg::gaddr pKey0, uint32_t pKey1, fnvg::gaddr pResult) {
    (void)pKey1;
    const double t = (double)fTime;
    auto horner = [&](uint32_t voff, uint32_t boff, uint32_t coff, uint32_t doff, bool flipE) -> float {
        const double D=(double)m.f32(pKey0+doff), C=(double)m.f32(pKey0+coff), B=(double)m.f32(pKey0+boff), V=(double)m.f32(pKey0+voff);
        const double a=(double)rf(b33_x87mul(D, t));
        const double b=(double)rf(b33_x87add(C, a));
        const double c=(double)rf(b33_x87mul(b, t));
        const double d=(double)rf(b33_x87add(B, c));
        const double e=flipE ? (double)rf(b33_x87mul(t, d)) : (double)rf(b33_x87mul(d, t));
        return rf(b33_x87add(V, e));
    };
    m.st<float>(pResult + 0x0u, horner(0x4u, 0x28u, 0x34u, 0x40u, false));   // x
    m.st<float>(pResult + 0x4u, horner(0x8u, 0x2cu, 0x38u, 0x44u, false));   // y
    m.st<float>(pResult + 0x8u, horner(0xcu, 0x30u, 0x3cu, 0x48u, true));    // z (t*d flipped)
}

// @fnv 0x00e2cfe0 ptrs=0x10,0x20,0x30 chain  TrianglePlane::ComputePlane() -> void. __thiscall (self=ecx). x87/SSE. ret 0x0.
// vA=*m_10@0x10, vB=*m_20@0x20, vC=*m_30@0x30 (pool pointers). ab = vA-vB, bc = vB-vC. normal = cross: n0=(bc2*ab1-bc1*ab2),
// n1=(bc0*ab2-bc2*ab0), n2=(bc1*ab0-bc0*ab1), n3=(bc3*ab3-bc3*ab3) (all dest-first verified). sumSq = n0^2+n1^2+n2^2 (hAdd3).
// invLen = sumSq==0 ? 0 : 0.5*y0*(3.0 - sumSq*y0^2) with y0=rsqrt(sumSq) [RSQRTSS EXACT = 1/sqrtf; Newton computed step-by-step; the
// cmpeqss/andnps masks sumSq==0 -> 0]. 3.0=DAT_1017718, 0.5=DAT_1016248, 0=DAT_1011d78. scaledNormal = invLen*normal -> m_00@0x0
// (overwrites a transient raw-cross store). m_40@0x40 = rf(dot(scaledNormal, vA)) over lanes 0..2. NEVER-CACHE: vA is RE-READ for the
// dot AFTER m_00 is written (so vA aliasing m_00 -> dot uses scaledNormal, faithful). HARNESS: m_10/20/30 pool ptrs (ptrs= + chain) to
// 16B vertex vectors; m_00/m_40 are outputs (bit-exact).
void ComputePlane_00e2cfe0(fnvg::Mem m, fnvg::gaddr self) {
    auto fb = [](uint32_t b){ float f; memcpy(&f,&b,4); return f; };
    const fnvg::gaddr pA=m.u32(self+0x10u), pB=m.u32(self+0x20u), pC=m.u32(self+0x30u);
    const uint32_t ab0=b33_sse_sub(m.u32(pA+0x0u),m.u32(pB+0x0u)), ab1=b33_sse_sub(m.u32(pA+0x4u),m.u32(pB+0x4u)),
                   ab2=b33_sse_sub(m.u32(pA+0x8u),m.u32(pB+0x8u)), ab3=b33_sse_sub(m.u32(pA+0xcu),m.u32(pB+0xcu));
    const uint32_t bc0=b33_sse_sub(m.u32(pB+0x0u),m.u32(pC+0x0u)), bc1=b33_sse_sub(m.u32(pB+0x4u),m.u32(pC+0x4u)),
                   bc2=b33_sse_sub(m.u32(pB+0x8u),m.u32(pC+0x8u)), bc3=b33_sse_sub(m.u32(pB+0xcu),m.u32(pC+0xcu));
    const uint32_t n0=b33_sse_sub(b33_sse_mul(bc2,ab1), b33_sse_mul(bc1,ab2));
    const uint32_t n1=b33_sse_sub(b33_sse_mul(bc0,ab2), b33_sse_mul(bc2,ab0));
    const uint32_t n2=b33_sse_sub(b33_sse_mul(bc1,ab0), b33_sse_mul(bc0,ab1));
    const uint32_t n3=b33_sse_sub(b33_sse_mul(bc3,ab3), b33_sse_mul(bc3,ab3));
    const uint32_t sumSq=b33_sse_add(b33_sse_mul(n2,n2), b33_sse_add(b33_sse_mul(n1,n1), b33_sse_mul(n0,n0)));
    const uint32_t y0=b33_rsqrt(sumSq);
    const uint32_t t2=b33_sse_mul(b33_sse_mul(sumSq,y0), y0);               // sumSq*y0^2
    const uint32_t t3=b33_sse_sub(m.u32(0x01017718u), t2);                  // 3.0 - sumSq*y0^2
    const uint32_t t4=b33_sse_mul(m.u32(0x01016248u), y0);                  // 0.5 * y0
    const uint32_t invLen=(fb(sumSq)==m.f32(0x01011d78u)) ? 0u : b33_sse_mul(t4,t3);  // sumSq==0 -> 0
    const uint32_t s0=b33_sse_mul(invLen,n0), s1=b33_sse_mul(invLen,n1), s2=b33_sse_mul(invLen,n2), s3=b33_sse_mul(invLen,n3);
    m.st<uint32_t>(self+0x0u,s0); m.st<uint32_t>(self+0x4u,s1); m.st<uint32_t>(self+0x8u,s2); m.st<uint32_t>(self+0xcu,s3);  // m_00 = scaledNormal
    // dot(scaledNormal, vA) -- RE-READ vA after m_00 store (aliasing)
    const uint32_t p0=b33_sse_mul(s0,m.u32(pA+0x0u)), p1=b33_sse_mul(s1,m.u32(pA+0x4u)), p2=b33_sse_mul(s2,m.u32(pA+0x8u));
    m.st<float>(self+0x40u, rf((double)fb(b33_sse_add(p2, b33_sse_add(p1, p0)))));
}

// @fnv 0x00e60800 ptrs=0x18 floats=0x10 chain args=r0x40:f,f,r0x20:f  Shape::GetExpandedWorldVertexBounds(localToWorld, tolerance, out) -> void. __thiscall (self=ecx). x87/SSE. ret 0xc.
// out.min@0x0 = +FLT_MAX[DAT_0104da48] (broadcast); out.max@0x10 = -FLT_MAX[DAT_0104e148]. For i in [0,count=m_iStridedVertexCount@
// 0x1c SIGNED): world = transform(localToWorld, m_kVertices@0x18[i]): per lane j, add(add(vx*r0[j], vy*r1[j]), add(vz*r2[j], r3[j]))
// (rows @ localToWorld+0/0x10/0x20/0x30; vx/vy/vz broadcast; dest-first verified). out.min = minps(out.min, world); out.max = maxps(
// out.max, world) [NaN/+-0 tie -> world (src)]. Then fRadius = rf(m_fSphereRadius@0x10 + tolerance) [x87]; out.min -= fRadius; out.max
// += fRadius (broadcast). NEVER-CACHE: re-read the bound @0x1c in the condition and m_kVertices @0x18 each iter (out is a SEPARATE
// region from self so they can't actually alias, but faithful). out.min/max re-read each iter (accumulated). HARNESS: m_kVertices is a
// pool ptr (ptrs=0x18 chain) to count*0x10 vertices; m_fSphereRadius float (floats=0x10); localToWorld 64B / out 32B float regions.
void GetExpandedWorldVertexBounds_00e60800(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr localToWorld, float tolerance, fnvg::gaddr out) {
    const uint32_t pMax=m.u32(0x0104da48u), nMax=m.u32(0x0104e148u);        // +FLT_MAX / -FLT_MAX
    for (uint32_t j=0;j<4u;++j){ m.st<uint32_t>(out+0x0u+j*4u, pMax); m.st<uint32_t>(out+0x10u+j*4u, nMax); }
    for (int32_t i=0; i < (int32_t)m.u32(self+0x1cu); ++i) {                // re-read bound
        const fnvg::gaddr v = m.u32(self+0x18u) + (uint32_t)i*0x10u;        // re-read m_kVertices
        const uint32_t vx=m.u32(v+0x0u), vy=m.u32(v+0x4u), vz=m.u32(v+0x8u);
        for (uint32_t j=0;j<4u;++j) {
            const uint32_t r0=m.u32(localToWorld+0x0u+j*4u), r1=m.u32(localToWorld+0x10u+j*4u),
                           r2=m.u32(localToWorld+0x20u+j*4u), r3=m.u32(localToWorld+0x30u+j*4u);
            const uint32_t world=b33_sse_add(b33_sse_add(b33_sse_mul(vx,r0), b33_sse_mul(vy,r1)),
                                             b33_sse_add(b33_sse_mul(vz,r2), r3));
            m.st<uint32_t>(out+0x0u+j*4u,  b33_minps(m.u32(out+0x0u+j*4u),  world));
            m.st<uint32_t>(out+0x10u+j*4u, b33_maxps(m.u32(out+0x10u+j*4u), world));
        }
    }
    const float fRadius=rf(b33_x87add((double)m.f32(self+0x10u), (double)tolerance));  // m_fSphereRadius + tolerance
    uint32_t rbits; memcpy(&rbits,&fRadius,4);
    for (uint32_t j=0;j<4u;++j) {
        m.st<uint32_t>(out+0x0u+j*4u,  b33_sse_sub(m.u32(out+0x0u+j*4u),  rbits));      // out.min - r
        m.st<uint32_t>(out+0x10u+j*4u, b33_sse_add(m.u32(out+0x10u+j*4u), rbits));      // out.max + r
    }
}

// @fnv 0x00e67570 ptrs=0x10,0x20,0x30 chain  TrianglePlane::ComputePlaneNormalAndDistance() -> void. __thiscall (self=ecx). x87/SSE. ret 0x0.
// IDENTICAL to 0x00e2cfe0 (ComputePlane) — same lifted instruction-for-instruction (same offsets, DAT consts, cross/rsqrt+Newton/
// normalize/dot). See ComputePlane_00e2cfe0 for the full derivation. vA=*m_10, vB=*m_20, vC=*m_30; ab=vA-vB, bc=vB-vC; normal=cross;
// m_00 = normal/|normal| (rsqrt+Newton, sumSq==0->0); m_40 = rf(dot(scaledNormal, vA)) with vA RE-READ after the m_00 store.
void ComputePlaneNormalAndDistance_00e67570(fnvg::Mem m, fnvg::gaddr self) {
    auto fb = [](uint32_t b){ float f; memcpy(&f,&b,4); return f; };
    const fnvg::gaddr pA=m.u32(self+0x10u), pB=m.u32(self+0x20u), pC=m.u32(self+0x30u);
    const uint32_t ab0=b33_sse_sub(m.u32(pA+0x0u),m.u32(pB+0x0u)), ab1=b33_sse_sub(m.u32(pA+0x4u),m.u32(pB+0x4u)),
                   ab2=b33_sse_sub(m.u32(pA+0x8u),m.u32(pB+0x8u)), ab3=b33_sse_sub(m.u32(pA+0xcu),m.u32(pB+0xcu));
    const uint32_t bc0=b33_sse_sub(m.u32(pB+0x0u),m.u32(pC+0x0u)), bc1=b33_sse_sub(m.u32(pB+0x4u),m.u32(pC+0x4u)),
                   bc2=b33_sse_sub(m.u32(pB+0x8u),m.u32(pC+0x8u)), bc3=b33_sse_sub(m.u32(pB+0xcu),m.u32(pC+0xcu));
    const uint32_t n0=b33_sse_sub(b33_sse_mul(bc2,ab1), b33_sse_mul(bc1,ab2));
    const uint32_t n1=b33_sse_sub(b33_sse_mul(bc0,ab2), b33_sse_mul(bc2,ab0));
    const uint32_t n2=b33_sse_sub(b33_sse_mul(bc1,ab0), b33_sse_mul(bc0,ab1));
    const uint32_t n3=b33_sse_sub(b33_sse_mul(bc3,ab3), b33_sse_mul(bc3,ab3));
    const uint32_t sumSq=b33_sse_add(b33_sse_mul(n2,n2), b33_sse_add(b33_sse_mul(n1,n1), b33_sse_mul(n0,n0)));
    const uint32_t y0=b33_rsqrt(sumSq);
    const uint32_t t2=b33_sse_mul(b33_sse_mul(sumSq,y0), y0);
    const uint32_t t3=b33_sse_sub(m.u32(0x01017718u), t2);
    const uint32_t t4=b33_sse_mul(m.u32(0x01016248u), y0);
    const uint32_t invLen=(fb(sumSq)==m.f32(0x01011d78u)) ? 0u : b33_sse_mul(t4,t3);
    const uint32_t s0=b33_sse_mul(invLen,n0), s1=b33_sse_mul(invLen,n1), s2=b33_sse_mul(invLen,n2), s3=b33_sse_mul(invLen,n3);
    m.st<uint32_t>(self+0x0u,s0); m.st<uint32_t>(self+0x4u,s1); m.st<uint32_t>(self+0x8u,s2); m.st<uint32_t>(self+0xcu,s3);
    const uint32_t p0=b33_sse_mul(s0,m.u32(pA+0x0u)), p1=b33_sse_mul(s1,m.u32(pA+0x4u)), p2=b33_sse_mul(s2,m.u32(pA+0x8u));
    m.st<float>(self+0x40u, rf((double)fb(b33_sse_add(p2, b33_sse_add(p1, p0)))));
}

// @fnv 0x00d22260 args=i,i,r0x54:iiiiiiiiiiiiiiiiiiiip,r0x40:f,r0x54:iiiiiiiiiiiiiiiiiiiip,r0x40:f chain  D22260::ProcessState(int, int, Matrix* m1, Vector* v1, Matrix* m2, Vector* v2) -> void. __thiscall (self=ecx). SSE. ret 0x18.
// rotated1 = (matrix1->m_data) * m_quaternion1@self+0x20; rotated2 = (matrix2->m_data) * m_quaternion2@self+0x30. m_data = *(matrix+0x50)
// (2-level), rows @ m_data+0/0x10/0x20. rotate per lane j: add(add(mul(qy,r1[j]), mul(qx,r0[j])), mul(qz,r2[j])) (qx/qy/qz broadcast).
// cross(rot, sec) per lane: c0=mul(r1,s2)-mul(r2,s1); c1=mul(r2,s0)-mul(r0,s2); c2=mul(r0,s1)-mul(r1,s0); c3=mul(r3,s3)-mul(r3,s3)
// (sec = v?->m_secondary @ v+0x10). Then v1->filterValue@v1+0 += cross1; v2->filterValue@v2+0 += cross2 (add dest=cross). All dest-
// first verified. ALIASING: filterValue2 (v2+0) is read AFTER the v1+0 store (so v2==v1 -> uses result1), faithful to the lifted order;
// all other reads (m_data, quats, m_secondary) precede both stores. args[0,1] unused. HARNESS Q: matrix m_data ptr is at +0x50 (word 20,
// OUTSIDE the probe's 64B!) -> I used r0x54 with a p at 0x50 + chain; please confirm the matrix region size/ptr + m_data (48B rows) pool.
void ProcessState_00d22260(fnvg::Mem m, fnvg::gaddr self, uint32_t a0, uint32_t a1, fnvg::gaddr matrix1, fnvg::gaddr vector1, fnvg::gaddr matrix2, fnvg::gaddr vector2) {
    (void)a0; (void)a1;
    auto rotate = [&](fnvg::gaddr quat, fnvg::gaddr md, uint32_t out[4]){        // md*quat (matrix-vector)
        const uint32_t qx=m.u32(quat+0x0u), qy=m.u32(quat+0x4u), qz=m.u32(quat+0x8u);
        for (uint32_t j=0;j<4u;++j){
            const uint32_t r0=m.u32(md+0x0u+j*4u), r1=m.u32(md+0x10u+j*4u), r2=m.u32(md+0x20u+j*4u);
            out[j]=b33_sse_add(b33_sse_add(b33_sse_mul(qy,r1), b33_sse_mul(qx,r0)), b33_sse_mul(qz,r2));
        }
    };
    auto cross = [&](const uint32_t r[4], fnvg::gaddr sec, uint32_t out[4]){
        const uint32_t s0=m.u32(sec+0x0u), s1=m.u32(sec+0x4u), s2=m.u32(sec+0x8u), s3=m.u32(sec+0xcu);
        out[0]=b33_sse_sub(b33_sse_mul(r[1],s2), b33_sse_mul(r[2],s1));
        out[1]=b33_sse_sub(b33_sse_mul(r[2],s0), b33_sse_mul(r[0],s2));
        out[2]=b33_sse_sub(b33_sse_mul(r[0],s1), b33_sse_mul(r[1],s0));
        out[3]=b33_sse_sub(b33_sse_mul(r[3],s3), b33_sse_mul(r[3],s3));
    };
    uint32_t rot1[4], rot2[4], cr1[4], cr2[4];
    rotate(self+0x20u, m.u32(matrix1+0x50u), rot1);
    rotate(self+0x30u, m.u32(matrix2+0x50u), rot2);
    cross(rot1, vector1+0x10u, cr1);
    cross(rot2, vector2+0x10u, cr2);
    for (uint32_t j=0;j<4u;++j) m.st<uint32_t>(vector1+j*4u, b33_sse_add(cr1[j], m.u32(vector1+j*4u)));  // v1->filter += cross1
    for (uint32_t j=0;j<4u;++j) m.st<uint32_t>(vector2+j*4u, b33_sse_add(cr2[j], m.u32(vector2+j*4u)));  // v2->filter += cross2 (read AFTER v1 store)
}

// @fnv 0x00e11570 args=r0x10:f,r0x10:f ptrs=0x14 chain ret=int  VecList113::ProcessEntries(LocalM128* out, const LocalM128* direction) -> out.
// __thiscall (self=ecx). ret 0x8. Dot = SSE (mulps + addss chain); the dot>best test is x87 fcomp (ordered, NaN->no update = plain C `>`).
// self->head @self+0x14 -> singly-linked VecNode113 list: node.next@0x0 (ptr, null-terminated), node.vector@0x10 (16B float). Picks the
// node maximizing dot(node.vector, direction); writes winner to *out, and out[3]=index|0x3f000000. Seeds *out = head->vector first (head is
// also loop iter 0, so its dot==best -> never updates on its own). dir is read ONCE after the seed store and cached across the loop (faithful:
// lifted holds it in xmm2, never reloads) -> if out aliases direction the seed store is visible, matching the lifted read order. node.vector &
// node.next ARE re-read each iteration (reloaded). best lives in a register (stack spill, NOT guest mem) so no out-aliasing. dot lanes: only
// 0/1/2 (lane3 unused, its read is within the 16B movaps -> can't fault, dropped). HARNESS Q: head@0x14 is a list head; please set up the
// VecNode113 pool (next@0 chain, null terminator) + vector@0x10 floats. out/direction are 16B LocalM128 (probe said 64B for the one param; I used 0x10).
fnvg::gaddr ProcessEntries_00e11570(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr out, fnvg::gaddr direction) {
    const fnvg::gaddr head = m.u32(self+0x14u);
    m.st<uint32_t>(out+0x0u, m.u32(head+0x10u));   // *out = head->vector (head+0x10)
    m.st<uint32_t>(out+0x4u, m.u32(head+0x14u));
    m.st<uint32_t>(out+0x8u, m.u32(head+0x18u));
    m.st<uint32_t>(out+0xcu, m.u32(head+0x1cu));
    const uint32_t d0=m.u32(direction+0x0u), d1=m.u32(direction+0x4u), d2=m.u32(direction+0x8u);  // dir read after seed store, cached
    const uint32_t o0=m.u32(out+0x0u), o1=m.u32(out+0x4u), o2=m.u32(out+0x8u);                     // *out re-read for the product
    uint32_t best = b33_sse_add(b33_sse_mul(o2,d2), b33_sse_add(b33_sse_mul(o1,d1), b33_sse_mul(o0,d0)));
    fnvg::gaddr node = head;
    uint32_t index = 0;
    while (node) {
        const uint32_t v0=m.u32(node+0x10u), v1=m.u32(node+0x14u), v2=m.u32(node+0x18u);
        const uint32_t dot = b33_sse_add(b33_sse_mul(v2,d2), b33_sse_add(b33_sse_mul(v1,d1), b33_sse_mul(v0,d0)));
        float fdot, fbest; memcpy(&fdot,&dot,4); memcpy(&fbest,&best,4);
        if (fdot > fbest) {                        // x87 fcomp: strict, ordered (NaN -> skip)
            best = dot;
            m.st<uint32_t>(out+0x0u, v0);
            m.st<uint32_t>(out+0x4u, v1);
            m.st<uint32_t>(out+0x8u, v2);
            m.st<uint32_t>(out+0xcu, index | 0x3f000000u);
        }
        node = m.u32(node+0x0u);                   // node->next @node+0
        ++index;
    }
    return out;
}

// @fnv 0x00cd5050 size=0x30 floats=0x0-0x2c  S_00cd55a0::ComputeInverseWithDeterminantThreshold() -> void. __thiscall (self=ecx), ret 0.
// self = hkMatrix3: col0@0, col1@0x10, col2@0x20 (3x 16B, all-__m128 class the probe can't type -> size=0x30 all floats).
// Adjugate: r0=cross(col1,col2), r1=cross(col2,col0), r2=cross(col0,col1). det=dot3(col0,r0). if ((double)det < *0x10cb418 [f64])
// det=*0x10cb414 [f32]. invDet = rf(1.0 / (double)det)  [x87 fld1/fdivrp -> plain C double div, then float store]. Then col0=invDet*r0,
// col1=invDet*r1, col2=invDet*r2 (scale, dest=invDet broadcast). All cross/det/scale are SSE (dest-first); the clamp compare + reciprocal
// are x87. NOTE: r2 multiplies col1-lane-FIRST (m_e=shuf(col1,0xd2)*shuf(col0,0xc9)) so its mul dests differ from a generic cross(col0,col1)
// -> written explicitly. All column reads precede all column writes (no aliasing). HARNESS Q: reads two .rdata constants at 0x10cb418 (f64
// threshold ~1.694e-21) and 0x10cb414 (f32 replacement) — the lifted reads the same addrs (MD/MF), so they must be mapped; confirm they are.
void ComputeInverse_00cd5050(fnvg::Mem m, fnvg::gaddr self) {
    uint32_t c0[4], c1[4], c2[4], r0[4], r1[4], r2[4];
    for (uint32_t j=0;j<4u;++j){ c0[j]=m.u32(self+0x00u+j*4u); c1[j]=m.u32(self+0x10u+j*4u); c2[j]=m.u32(self+0x20u+j*4u); }
    auto crossAB = [&](const uint32_t a[4], const uint32_t b[4], uint32_t o[4]){   // a-lane-first muls (r0, r1)
        o[0]=b33_sse_sub(b33_sse_mul(a[1],b[2]), b33_sse_mul(a[2],b[1]));
        o[1]=b33_sse_sub(b33_sse_mul(a[2],b[0]), b33_sse_mul(a[0],b[2]));
        o[2]=b33_sse_sub(b33_sse_mul(a[0],b[1]), b33_sse_mul(a[1],b[0]));
        o[3]=b33_sse_sub(b33_sse_mul(a[3],b[3]), b33_sse_mul(a[3],b[3]));
    };
    crossAB(c1, c2, r0);
    crossAB(c2, c0, r1);
    r2[0]=b33_sse_sub(b33_sse_mul(c1[2],c0[1]), b33_sse_mul(c1[1],c0[2]));   // r2 = cross(col0,col1), but col1-lane-first (lifted order)
    r2[1]=b33_sse_sub(b33_sse_mul(c1[0],c0[2]), b33_sse_mul(c1[2],c0[0]));
    r2[2]=b33_sse_sub(b33_sse_mul(c1[1],c0[0]), b33_sse_mul(c1[0],c0[1]));
    r2[3]=b33_sse_sub(b33_sse_mul(c1[3],c0[3]), b33_sse_mul(c1[3],c0[3]));
    const uint32_t detb = b33_sse_add(b33_sse_mul(c0[2],r0[2]), b33_sse_add(b33_sse_mul(c0[1],r0[1]), b33_sse_mul(c0[0],r0[0])));
    float fdet; memcpy(&fdet,&detb,4);
    if ((double)fdet < m.f64(0x10cb418u)) fdet = m.f32(0x10cb414u);   // x87 fcomp: strict ordered, NaN keeps det unchanged
    const float fInvDet = rf(1.0 / (double)fdet);
    uint32_t invb; memcpy(&invb,&fInvDet,4);
    for (uint32_t j=0;j<4u;++j){
        m.st<uint32_t>(self+0x00u+j*4u, b33_sse_mul(invb, r0[j]));    // col0 = invDet * r0  (invDet broadcast = dest)
        m.st<uint32_t>(self+0x10u+j*4u, b33_sse_mul(invb, r1[j]));    // col1 = invDet * r1
        m.st<uint32_t>(self+0x20u+j*4u, b33_sse_mul(invb, r2[j]));    // col2 = invDet * r2
    }
}

// @fnv 0x00d6cc80 regs=ecx,edx,esi,stack args=r0x38:iiiiiiiiiiiipp,r0x20:f,r0x10:f,r0x4:f chain noself  Object_UpdateFields_00d6cc80 -> void.
// CUSTOM reg convention: pair=ecx, output=edx, direction=esi, effectiveMass=STACK [ebp+8]. pair->first@+0x30 (ptr), pair->second@+0x34 (ptr)
// -> Body337 { inverseInertia@0x30, basisX@0x50, basisY@0x60, basisZ@0x70, all 16B float }. output = Jacobian337 { first@0, second@0x10,
// +0xc scalar } 0x20B. direction/effMass are 16B/4B float.
//   rowA = value.x*A.basisX + value.y*A.basisY + value.z*A.basisZ   (value = *direction; dest-first add(add(mul(vy,bY),mul(vx,bX)),mul(vz,bZ)))
//   rowB = neg.x*B.basisX + neg.y*B.basisY + neg.z*B.basisZ          (neg = value XOR *0x10c44d0 sign mask)
//   output->first=rowA; output->second=rowB. contribA=(rowA^2)*A.invInertia; contribB=(rowB^2)*B.invInertia; total=contribA+contribB.
//   sum = add_ss(total2, add_ss(total1,total0)). invMass = rf(1.0 / (double)rf((double)sum + *0x10c9300[f64 eps 2^-23]))  [fadd qword + fdivrp].
//   output+0xc = invMass (overwrites rowA lane3); *effMass = invMass.
// MEMORY ORDER (pool aliasing-faithful): A.basis* read BEFORE output->first write; B.basis* read AFTER it (before output->second write);
//   output->first RELOADED for contribA; A/B.invInertia read AFTER both output writes; contribB uses the rowB register (not reloaded).
// HARNESS Q: (1) register convention above — regs=ecx,edx,esi,stack + noself (pair is a real arg, not a this); please confirm/fix. (2) Body337
// pool: two ptrs @pair+0x30/0x34 -> structs with floats @0x30,0x50,0x60,0x70 (size ~0x80); please set up the chain. (3) reads .rdata consts
// @0x10c44d0 (16B sign mask) and @0x10c9300 (f64 eps) — same as the lifted, must be mapped. Hint in this @fnv comment.
void UpdateFields_00d6cc80(fnvg::Mem m, fnvg::gaddr pair, fnvg::gaddr output, fnvg::gaddr direction, fnvg::gaddr effectiveMass) {
    uint32_t v[4]; for (uint32_t j=0;j<4u;++j) v[j]=m.u32(direction+j*4u);        // value = *direction
    const fnvg::gaddr second = m.u32(pair+0x34u);
    const fnvg::gaddr first  = m.u32(pair+0x30u);
    uint32_t neg[4]; for (uint32_t j=0;j<4u;++j) neg[j]=v[j]^m.u32(0x10c44d0u+j*4u);  // XOR sign mask (bitwise)
    // A.basis read BEFORE output->first write
    uint32_t bYa[4],bXa[4],bZa[4];
    for (uint32_t j=0;j<4u;++j){ bYa[j]=m.u32(first+0x60u+j*4u); bXa[j]=m.u32(first+0x50u+j*4u); bZa[j]=m.u32(first+0x70u+j*4u); }
    uint32_t rowA[4];
    for (uint32_t j=0;j<4u;++j)
        rowA[j]=b33_sse_add(b33_sse_add(b33_sse_mul(v[1],bYa[j]), b33_sse_mul(v[0],bXa[j])), b33_sse_mul(v[2],bZa[j]));
    for (uint32_t j=0;j<4u;++j) m.st<uint32_t>(output+0x00u+j*4u, rowA[j]);       // output->first = rowA
    // B.basis read AFTER output->first write
    uint32_t bYb[4],bXb[4],bZb[4];
    for (uint32_t j=0;j<4u;++j){ bYb[j]=m.u32(second+0x60u+j*4u); bXb[j]=m.u32(second+0x50u+j*4u); bZb[j]=m.u32(second+0x70u+j*4u); }
    uint32_t rowB[4];
    for (uint32_t j=0;j<4u;++j)
        rowB[j]=b33_sse_add(b33_sse_add(b33_sse_mul(neg[1],bYb[j]), b33_sse_mul(neg[0],bXb[j])), b33_sse_mul(neg[2],bZb[j]));
    uint32_t rowA_r[4]; for (uint32_t j=0;j<4u;++j) rowA_r[j]=m.u32(output+0x00u+j*4u);  // reload output->first (00d6ccff)
    for (uint32_t j=0;j<4u;++j) m.st<uint32_t>(output+0x10u+j*4u, rowB[j]);       // output->second = rowB
    uint32_t iiA[4]; for (uint32_t j=0;j<4u;++j) iiA[j]=m.u32(first+0x30u+j*4u);  // A.invInertia AFTER output writes
    uint32_t contribA[4]; for (uint32_t j=0;j<4u;++j) contribA[j]=b33_sse_mul(b33_sse_mul(rowA_r[j],rowA_r[j]), iiA[j]);
    uint32_t iiB[4]; for (uint32_t j=0;j<4u;++j) iiB[j]=m.u32(second+0x30u+j*4u);
    uint32_t contribB[4]; for (uint32_t j=0;j<4u;++j) contribB[j]=b33_sse_mul(b33_sse_mul(rowB[j],rowB[j]), iiB[j]);  // rowB register, not reloaded
    uint32_t total[4]; for (uint32_t j=0;j<4u;++j) total[j]=b33_sse_add(contribA[j], contribB[j]);
    const uint32_t sumb = b33_sse_add(total[2], b33_sse_add(total[1], total[0]));
    float sum_f; memcpy(&sum_f,&sumb,4);
    const float sumEps = rf(b33_x87add((double)sum_f, m.f64(0x10c9300u)));        // fadd qword, fstp float
    const float invMass = rf(1.0 / (double)sumEps);                              // fld1 + fdivrp (plain), fstp float
    m.st<float>(output+0xcu, invMass);                                           // overwrites rowA lane3
    m.st<float>(effectiveMass+0x0u, invMass);
}

// @fnv 0x00d7a0b0 args=r0x40:f,r0x10:f,r0x10:f ptrs=0x24 chain  ProcessEntries_00d7a0b0 (getSupportingVertex) -> void. __thiscall (self=ecx).
// ret 0xc. self->m_kVertices@self+0x24 -> singly-linked list: node.m_next@0x0, node.m_pos@0x10 (16B). mat = row0@0, row1@0x10, row2@0x20,
// row3@0x30. Walks the list, picks the node maximizing dot(scale, mat*m_pos+row3), writes that transformed point p to *out. Per node:
//   p[j] = add(add(add(mul(mpos.y,row1[j]), mul(mpos.x,row0[j])), mul(mpos.z,row2[j])), row3[j])   (dest-first)
//   q[j] = mul(scale[j], p[j]); d = add_ss(q2, add_ss(q1,q0)).
//   if (bestNode==0 || best < d) { best=d; *out=p; bestNode=node; }   -- best<d is x87 fcomp STRICT ordered (NaN -> no update = plain C `<`).
// best lives in a stack spill (not guest mem) -> no out-aliasing. mat rows + *scale + node fields ALL re-read each iteration (lifted reloads
// [edx+..]/[edi]/[ecx+..]); *out written on update, so a later-iter read sees it if out aliases mat/scale/node (faithful). Same list shape as
// e11570 (PASS). HARNESS Q: mat region probe = 256B/0-leaf __m128 shell; I used r0x40:f (only rows 0..0x3f are read) — bump if the pool needs 0x100.
void ProcessEntries_00d7a0b0(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr mat, fnvg::gaddr scale, fnvg::gaddr out) {
    fnvg::gaddr node = m.u32(self + 0x24u);                 // m_kVertices (list head)
    float best = 0.0f;
    bool haveBest = false;
    while (node) {
        const uint32_t px=m.u32(node+0x10u), py=m.u32(node+0x14u), pz=m.u32(node+0x18u);  // m_pos lanes 0/1/2 (lane3 read by movaps but unused, droppable)
        uint32_t p[4];
        for (uint32_t j=0;j<4u;++j){
            const uint32_t r0=m.u32(mat+0x00u+j*4u), r1=m.u32(mat+0x10u+j*4u), r2=m.u32(mat+0x20u+j*4u), r3=m.u32(mat+0x30u+j*4u);
            const uint32_t t3=b33_sse_add(b33_sse_mul(py,r1), b33_sse_mul(px,r0));
            const uint32_t t5=b33_sse_add(t3, b33_sse_mul(pz,r2));
            p[j]=b33_sse_add(t5, r3);
        }
        const uint32_t s0=m.u32(scale+0x0u), s1=m.u32(scale+0x4u), s2=m.u32(scale+0x8u);
        const uint32_t q0=b33_sse_mul(s0,p[0]), q1=b33_sse_mul(s1,p[1]), q2=b33_sse_mul(s2,p[2]);
        const uint32_t dotb=b33_sse_add(q2, b33_sse_add(q1, q0));
        float d; memcpy(&d,&dotb,4);
        if (!haveBest || best < d) {                        // x87 fcomp: strict ordered, NaN -> no update
            best = d;
            m.st<uint32_t>(out+0x0u, p[0]);
            m.st<uint32_t>(out+0x4u, p[1]);
            m.st<uint32_t>(out+0x8u, p[2]);
            m.st<uint32_t>(out+0xcu, p[3]);
            haveBest = true;
        }
        node = m.u32(node+0x0u);                            // node->m_next
    }
}

// @fnv 0x00df5e80 args=r0x130:f,r0x20:f,r0x20:f,r0x10:f chain  hkVector4_UpdateFields_00df5e80(Jac* j, hkVector4* a, hkVector4* b, OutRef out) -> void. __cdecl. SSE.
// out = (m0*a1 - m1*b1) + rotInv*(a0-b0). a0=a+0, a1=a+0x10; b0=b+0, b1=b+0x10 (each 16B). j->m0 rows @j+0/0x10/0x20; j->m1 rows @j+0x80/0x90/0xa0.
// rotInv columns are built by unpack/movlhps/movhlps/shufps from the packed rows j+0x100/0x110/0x120 (j100/j110/j120) — the TRANSPOSE for the
// inverse rotation, lane3 = specific j120 picks. Resolved columns (verified lane-by-lane from the shuffles):
//   colx=(j100_0,j110_0,j120_0,j120_1)  coly=(j100_1,j110_1,j120_1,j120_3)  colz=(j100_2,j110_2,j120_2,j120_3)
//   la[k]  = add(add(mul(a1.y,r01[k]), mul(a1.x,r00[k])), mul(a1.z,r02[k]))        (j->m0 * a1)
//   lb[k]  = add(add(mul(b1.y,r11[k]), mul(b1.x,r10[k])), mul(b1.z,r12[k]))        (j->m1 * b1)
//   lin[k] = sub(la[k], lb[k]); d[k] = sub(a0[k], b0[k])
//   ang[k] = add(add(mul(d.y,coly[k]), mul(d.x,colx[k])), mul(colz[k],d.z))        (NOTE last mul: colz FIRST = dest, not d.z)
//   out[k] = add(lin[k], ang[k])
// All dest-first verified. PURE: all reads precede the single *out write -> no aliasing, read once. HARNESS Q: probe regions were j=1216B,
// a=64B, b=64B (out not probed, 4th arg); I used r0x130:f (reads up to j+0x12f) + r0x20:f a/b + r0x10:f out. Bump if the pool needs more.
void hkVector4_UpdateFields_00df5e80(fnvg::Mem m, fnvg::gaddr j, fnvg::gaddr a, fnvg::gaddr b, fnvg::gaddr out) {
    uint32_t d[4], a1[4], b1[4];
    for (uint32_t k=0;k<4u;++k){ d[k]=b33_sse_sub(m.u32(a+k*4u), m.u32(b+k*4u)); a1[k]=m.u32(a+0x10u+k*4u); b1[k]=m.u32(b+0x10u+k*4u); }
    uint32_t j100[4], j110[4], j120[4];
    for (uint32_t k=0;k<4u;++k){ j100[k]=m.u32(j+0x100u+k*4u); j110[k]=m.u32(j+0x110u+k*4u); j120[k]=m.u32(j+0x120u+k*4u); }
    const uint32_t colx[4]={ j100[0], j110[0], j120[0], j120[1] };
    const uint32_t coly[4]={ j100[1], j110[1], j120[1], j120[3] };
    const uint32_t colz[4]={ j100[2], j110[2], j120[2], j120[3] };
    uint32_t res[4];
    for (uint32_t k=0;k<4u;++k){                                             // compute all 4 lanes BEFORE storing (lifted reads all of j before the one *out write)
        const uint32_t r00=m.u32(j+0x00u+k*4u), r01=m.u32(j+0x10u+k*4u), r02=m.u32(j+0x20u+k*4u);
        const uint32_t r10=m.u32(j+0x80u+k*4u), r11=m.u32(j+0x90u+k*4u), r12=m.u32(j+0xa0u+k*4u);
        const uint32_t la=b33_sse_add(b33_sse_add(b33_sse_mul(a1[1],r01), b33_sse_mul(a1[0],r00)), b33_sse_mul(a1[2],r02));
        const uint32_t lb=b33_sse_add(b33_sse_add(b33_sse_mul(b1[1],r11), b33_sse_mul(b1[0],r10)), b33_sse_mul(b1[2],r12));
        const uint32_t lin=b33_sse_sub(la, lb);
        const uint32_t ang=b33_sse_add(b33_sse_add(b33_sse_mul(d[1],coly[k]), b33_sse_mul(d[0],colx[k])), b33_sse_mul(colz[k],d[2]));
        res[k]=b33_sse_add(lin, ang);
    }
    for (uint32_t k=0;k<4u;++k) m.st<uint32_t>(out+k*4u, res[k]);
}

// @fnv 0x00e98b40 ptrs=0x4 chain  NiPick::Results::SortResults() -> void. __thiscall (self=ecx), ret 0. Selection sort of Record* by distance.
// self: array base @self+0x4 (Record*[]), u16 bookkeeping @self+0xa & @self+0xc, u32 m_uiValidCount @self+0x10. Record.m_fDistance @ +0x14.
//   for (i=0; i<count; ++i){ record=arr[i]; for (j=i+1; j<count; ++j){ other=arr[j];
//       if (other.dist < record.dist) { SetAt(j,record,old=other); SetAt(i,other,old=arr[i]); record=other; } } }
// swap compare is x87 fcompp + `test ah,0x41; jne (no-swap)` = swap iff record>other ORDERED iff other.dist<record.dist ordered (NaN -> NO
// swap) = plain C `<`. SetAt(idx,val,old): a=u16[self+0xa]; if (idx>=a){ u16[self+0xa]=(u16)(idx+1); u16[self+0xc]++; } else if (old==0)
// u16[self+0xc]++; arr[idx]=val. NaN-exact + bookkeeping-exact. NEVER-CACHE: count (self+0x10) re-read each loop cond; arr base (self+0x4)
// re-read each access; fieldA/fieldC read+written in guest mem each SetAt (SetAt(j) may update fieldA that SetAt(i) then reads). record held
// in a local (edi), updated to other on swap, NOT re-read (lifted keeps it in edi); record.dist re-read each inner iter. HARNESS Q: 3-level
// chase self+0x4 -> Record*[] (count = self+0x10) -> Record{dist@0x14}; please set up the pointer-array pool. ptrs=0x4 chain; count must stay small.
void SortResults_00e98b40(fnvg::Mem m, fnvg::gaddr self) {
    auto bumpC = [&](){ m.st<uint16_t>(self+0xcu, (uint16_t)(m.u16(self+0xcu) + 1u)); };
    auto setAt = [&](uint32_t idx, uint32_t val, uint32_t oldVal){
        const uint32_t a = m.u16(self+0xau);
        if (idx >= a) { m.st<uint16_t>(self+0xau, (uint16_t)(idx + 1u)); bumpC(); }
        else if (oldVal == 0u) { bumpC(); }
        m.st<uint32_t>(m.u32(self+0x4u) + idx*4u, val);                 // arr[idx] = val (base re-read)
    };
    for (uint32_t i = 0; i < m.u32(self+0x10u); ++i) {                   // count re-read
        uint32_t record = m.u32(m.u32(self+0x4u) + i*4u);               // GetAt(i)
        for (uint32_t j = i + 1u; j < m.u32(self+0x10u); ++j) {          // count re-read
            const uint32_t other = m.u32(m.u32(self+0x4u) + j*4u);      // GetAt(j)
            const float od = m.f32(other + 0x14u), rd = m.f32(record + 0x14u);
            if (od < rd) {                                              // ordered <, NaN -> no swap
                setAt(j, record, other);                               // arr[j] = record (old = other)
                const uint32_t oldAtI = m.u32(m.u32(self+0x4u) + i*4u);// old arr[i], read fresh (lifted re-reads [arr+i*4])
                setAt(i, other, oldAtI);                               // arr[i] = other
                record = other;
            }
        }
    }
}

// @fnv 0x00d5ad90 regs=eax,stack args=r0x10:f,f ret=int  Hkgeometryutility_IsMaximumAbsoluteComponentNearOne(const float* pVec, float fTol) -> int.
// __cdecl but LTCG: pVec in EAX (reads before any stack load), fTol on stack [ebp+0x8]. x87. a2=fabs(pVec[2]); a1=fabs(pVec[1]); a0=fabs(pVec[0])
// (fld/fabs/fstp -> rf(fabs((double)v))). fMaxAbs = (a0>a1)?a0:a1; if (a2>fMaxAbs) fMaxAbs=a2; fDeviation = rf(fabs((double)rf((double)fMaxAbs
// - *0x1012070[f64=1.0]))); return (fDeviation < fTol) ? 1 : 0. ALL THREE compares are x87 fcom/fcompp ORDERED idioms (test ah,5 jp / test
// ah,0x41 jne): `a0>a1` (false->a1 on NaN), `a2>fMaxAbs` (false->no update on NaN), `fDeviation<fTol` (false->return 0 on NaN) -> plain C.
// v[3] DAT @0x1011d78 is loaded into the setr vector but unused by the max -> dropped (dead, non-faulting .rdata read). PURE. HARNESS Q:
// LTCG convention pVec=eax (like d6cc80); regs=eax,stack. pVec probe=64B, I used r0x10:f (reads 0..0xb). reads .rdata f64 @0x1012070 (=1.0).
int32_t IsMaxAbsComponentNearOne_00d5ad90(fnvg::Mem m, fnvg::gaddr pVec, float fTol) {
    const float a2 = rf(fabs((double)m.f32(pVec + 0x8u)));
    const float a1 = rf(fabs((double)m.f32(pVec + 0x4u)));
    const float a0 = rf(fabs((double)m.f32(pVec + 0x0u)));
    float fMaxAbs = (a0 > a1) ? a0 : a1;                               // x87: NaN -> a1
    if (a2 > fMaxAbs) fMaxAbs = a2;                                    // x87: NaN -> no update
    const float dev1 = rf((double)fMaxAbs - m.f64(0x1012070u));       // fMaxAbs - 1.0 (x87 double sub)
    const float fDeviation = rf(fabs((double)dev1));
    return (fDeviation < fTol) ? 1 : 0;                               // x87: NaN -> 0
}

}  // namespace fnvg::hand
