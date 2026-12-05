// Guest-layout hand-port batch 32 (Claude's set) — x86-EXACT (option B): SSE dest-first NaN + 0xffc00000 default; x87
// larger-significand NaN (tie->dest) + 0xfff8...; minps/maxps keep the SOURCE operand on any NaN; an x87 fld/fstp
// passthrough quiets an sNaN via rf() (quiets any NaN at the root); dead/masked lanes zero-init + lane loops unrolled;
// never-cache (re-read reloaded loop fields AND loop BOUNDS); regs= ONLY when the lifted TAKES a param in a register.
// rcpps/rsqrt modeled EXACT (deterministic reference). Ground truth = lifted + symx87 in guest_hand_batch32.md. g++ 14.2 x86-64 -O2 -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>
#include <string.h>

namespace fnvg::hand {

using fnvg::rf;

struct V16b32 { uint32_t w[4]; };

// x87 x86-exact binary op (larger significand of two NaNs, tie -> dest/left; one NaN -> it; invalid -> 0xfff8...).
static inline bool   b32_dnan(double d){ uint64_t u; memcpy(&u,&d,8); return (u & 0x7fffffffffffffffull) > 0x7ff0000000000000ull; }
static inline double b32_x87pick(double a, double b){
    uint64_t ba, bv; memcpy(&ba,&a,8); memcpy(&bv,&b,8);
    const bool na = b32_dnan(a), nb = b32_dnan(b);
    uint64_t w = (na && nb) ? (((bv & 0x000fffffffffffffull) > (ba & 0x000fffffffffffffull)) ? bv : ba)
                            : (na ? ba : bv);
    w |= 0x0008000000000000ull;
    double r; memcpy(&r,&w,8); return r;
}
static inline double b32_x87fix(double r){ if (b32_dnan(r)){ uint64_t w=0xfff8000000000000ull; double d; memcpy(&d,&w,8); return d; } return r; }
static inline double b32_x87mul(double a, double b){ return (b32_dnan(a)||b32_dnan(b)) ? b32_x87pick(a,b) : b32_x87fix(a*b); }
static inline double b32_x87add(double a, double b){ return (b32_dnan(a)||b32_dnan(b)) ? b32_x87pick(a,b) : b32_x87fix(a+b); }
static inline double b32_x87sub(double a, double b){ return (b32_dnan(a)||b32_dnan(b)) ? b32_x87pick(a,b) : b32_x87fix(a-b); }
static inline double b32_x87div(double a, double b){ return (b32_dnan(a)||b32_dnan(b)) ? b32_x87pick(a,b) : b32_x87fix(a/b); }
// __ftol2 (float->int, truncate): int64; NaN/out-of-int64-range -> 0x8000000000000000; low 32 = eax.
static inline int32_t b32_ftol(double x){ if (!(x >= -9223372036854775808.0 && x < 9223372036854775808.0)) return 0; return (int32_t)(int64_t)x; }
// dword fistp truncate (CW|0xc00): NaN/out-of-int32-range -> INT32_MIN (0x80000000); else truncate toward zero.
static inline int32_t b32_fistp_trunc(double x){ return (x >= -2147483648.0 && x < 2147483648.0) ? (int32_t)x : (int32_t)0x80000000; }
// dword fistp round-to-nearest-even (bare, default CW): NaN/overflow -> INT32_MIN.
static inline int32_t b32_fistp_round(double x){ return (x >= -2147483648.0 && x < 2147483648.0) ? (int32_t)llrint(x) : (int32_t)0x80000000; }

// SSE lane op, x86-exact (dest(first) NaN quieted, else src NaN quieted, else op; invalid -> 0xffc00000). op 0=add,1=sub,2=mul,3=div.
static inline bool     b32_fnan(float f){ uint32_t u; memcpy(&u,&f,4); return (u & 0x7fffffffu) > 0x7f800000u; }
static inline uint32_t b32_sse(uint32_t da, uint32_t sb, int op){
    float a, b; memcpy(&a,&da,4); memcpy(&b,&sb,4);
    if (b32_fnan(a)) return da | 0x00400000u;
    if (b32_fnan(b)) return sb | 0x00400000u;
    const float r = (op == 0) ? (a + b) : (op == 1) ? (a - b) : (op == 2) ? (a * b) : (a / b);
    if (b32_fnan(r)) return 0xffc00000u;
    uint32_t rb; memcpy(&rb,&r,4); return rb;
}
static inline uint32_t b32_sse_add(uint32_t a, uint32_t b){ return b32_sse(a,b,0); }
static inline uint32_t b32_sse_sub(uint32_t a, uint32_t b){ return b32_sse(a,b,1); }
static inline uint32_t b32_sse_mul(uint32_t a, uint32_t b){ return b32_sse(a,b,2); }
static inline uint32_t b32_sse_div(uint32_t a, uint32_t b){ return b32_sse(a,b,3); }
// MINPS/MAXPS: dst,src -> (dst<src)?dst:src / (dst>src)?dst:src; NaN in either OR a ±0 tie -> src wins.
static inline uint32_t b32_minps(uint32_t dst, uint32_t src){ float a,b; memcpy(&a,&dst,4); memcpy(&b,&src,4); return (a < b) ? dst : src; }
static inline uint32_t b32_maxps(uint32_t dst, uint32_t src){ float a,b; memcpy(&a,&dst,4); memcpy(&b,&src,4); return (a > b) ? dst : src; }
// RSQRTPS/RSQRTSS and RCPPS modeled EXACT (deterministic reference). NaN input -> quieted (sign preserved for rcp).
static inline uint32_t b32_rsqrt(uint32_t xb){ float x; memcpy(&x,&xb,4); const float r = 1.0f / sqrtf(x); uint32_t rb; memcpy(&rb,&r,4); return rb; }
static inline uint32_t b32_rcp(uint32_t sb){ float s; memcpy(&s,&sb,4); if (b32_fnan(s)) return sb | 0x00400000u; const float r = 1.0f / s; uint32_t rb; memcpy(&rb,&r,4); return rb; }

// @fnv 0x00a27d60 args=f,r0x100:f,i,r0x30:f  NiBezPosKey::InterpolateD1(float fTime, TCBKeyS* pKey0, uint pKey1, PointStorage* pResult) -> void. __cdecl. x87.
// Bezier D1 (velocity). All x87 double, per-op rounded to float (every symx87 f32{} = rf at that fstp). scaled = rf(DAT_01021928
// [3.0] * fTime). c2 = DAT_01011590 [2.0]. pKey1 UNUSED. Per component, dest-first verified against the lifted (tie only matters for
// two equal-significand NaNs; larger-sig helper handles the rest):
//   X: bx=rf(pKey0[0x28]*2); cx=rf(pKey0[0x34]*scaled); dx=rf(bx+cx); ex=rf(dx*fTime); out.x=rf(pKey0[0x1c]+ex)
//   Y: by=rf(pKey0[0x2c]*2); cy=rf(pKey0[0x38]*scaled); dy=rf(by+cy); ey=rf(dy*fTime); out.y=rf(pKey0[0x20]+ey)
//   Z (note the flipped dests): fz=rf(2*pKey0[0x30]); gz=rf(scaled*pKey0[0x3c]); hz=rf(fz+gz); iz=rf(fTime*hz); out.z=rf(pKey0[0x24]+iz)
// PURE: reads pKey0 (each field once) + fTime, writes pResult (separate region) -> no aliasing, no re-read. HARNESS: pKey0 is a 256B
// float region by pointer (r0x100:f), pResult a 48B output region (r0x30:f, 3 floats written); DAT_01021928/01011590 are .rdata doubles.
void NiBezPosKey_InterpolateD1_00a27d60(fnvg::Mem m, float fTime, fnvg::gaddr pKey0, uint32_t pKey1, fnvg::gaddr pResult) {
    (void)pKey1;
    const double t  = (double)fTime;
    const double c3 = m.f64(0x01021928u);                                   // DAT_01021928 = 3.0
    const double c2 = m.f64(0x01011590u);                                   // DAT_01011590 = 2.0
    const double sc = (double)rf(b32_x87mul(c3, t));                        // scaled = rf(3.0 * fTime) (dest=3.0)
    // X
    const double bx = (double)rf(b32_x87mul((double)m.f32(pKey0 + 0x28u), c2));
    const double cx = (double)rf(b32_x87mul((double)m.f32(pKey0 + 0x34u), sc));
    const double dx = (double)rf(b32_x87add(bx, cx));
    const double ex = (double)rf(b32_x87mul(dx, t));
    m.st<float>(pResult + 0x0u, rf(b32_x87add((double)m.f32(pKey0 + 0x1cu), ex)));
    // Y
    const double by = (double)rf(b32_x87mul((double)m.f32(pKey0 + 0x2cu), c2));
    const double cy = (double)rf(b32_x87mul((double)m.f32(pKey0 + 0x38u), sc));
    const double dy = (double)rf(b32_x87add(by, cy));
    const double ey = (double)rf(b32_x87mul(dy, t));
    m.st<float>(pResult + 0x4u, rf(b32_x87add((double)m.f32(pKey0 + 0x20u), ey)));
    // Z (dests flipped: 2.0 first, scaled first, fTime first)
    const double fz = (double)rf(b32_x87mul(c2, (double)m.f32(pKey0 + 0x30u)));
    const double gz = (double)rf(b32_x87mul(sc, (double)m.f32(pKey0 + 0x3cu)));
    const double hz = (double)rf(b32_x87add(fz, gz));
    const double iz = (double)rf(b32_x87mul(t, hz));
    m.st<float>(pResult + 0x8u, rf(b32_x87add((double)m.f32(pKey0 + 0x24u), iz)));
}

// @fnv 0x00a2b050 ret=int args=f,r0x130:f,i,r0x30:f  ComputeInterpolatedPosition(float t, S_Obj* pObj, int unused, V3* out) -> out. __cdecl. x87.
// Structural TWIN of a27d60 (same per-op x87 bezier-D1 lifted pattern), with all pObj field offsets shifted +0xc, and it RETURNS out
// (eax = arg3; ret=int). scaled = rf(DAT_01021928[3.0] * t); c2 = DAT_01011590[2.0]. arg2 UNUSED. Dest-first identical to a27d60:
//   X: bx=rf(pObj[0x34]*2); cx=rf(pObj[0x40]*scaled); dx=rf(bx+cx); ex=rf(dx*t); out.x=rf(pObj[0x28]+ex)
//   Y: by=rf(pObj[0x38]*2); cy=rf(pObj[0x44]*scaled); dy=rf(by+cy); ey=rf(dy*t); out.y=rf(pObj[0x2c]+ey)
//   Z (flipped dests): fz=rf(2*pObj[0x3c]); gz=rf(scaled*pObj[0x48]); hz=rf(fz+gz); iz=rf(t*hz); out.z=rf(pObj[0x30]+iz)
// PURE: pObj read once per field, out written (separate region) -> no aliasing. HARNESS: pObj r0x130:f (304B), out r0x30:f (48B,
// returned via ret=int). DAT_01021928=3.0 / DAT_01011590=2.0 .rdata doubles.
fnvg::gaddr ComputeInterpolatedPosition_00a2b050(fnvg::Mem m, float t_, fnvg::gaddr pObj, uint32_t unused, fnvg::gaddr out) {
    (void)unused;
    const double t  = (double)t_;
    const double c3 = m.f64(0x01021928u);                                   // 3.0
    const double c2 = m.f64(0x01011590u);                                   // 2.0
    const double sc = (double)rf(b32_x87mul(c3, t));                        // scaled = rf(3.0 * t)
    const double bx = (double)rf(b32_x87mul((double)m.f32(pObj + 0x34u), c2));
    const double cx = (double)rf(b32_x87mul((double)m.f32(pObj + 0x40u), sc));
    const double dx = (double)rf(b32_x87add(bx, cx));
    const double ex = (double)rf(b32_x87mul(dx, t));
    m.st<float>(out + 0x0u, rf(b32_x87add((double)m.f32(pObj + 0x28u), ex)));
    const double by = (double)rf(b32_x87mul((double)m.f32(pObj + 0x38u), c2));
    const double cy = (double)rf(b32_x87mul((double)m.f32(pObj + 0x44u), sc));
    const double dy = (double)rf(b32_x87add(by, cy));
    const double ey = (double)rf(b32_x87mul(dy, t));
    m.st<float>(out + 0x4u, rf(b32_x87add((double)m.f32(pObj + 0x2cu), ey)));
    const double fz = (double)rf(b32_x87mul(c2, (double)m.f32(pObj + 0x3cu)));
    const double gz = (double)rf(b32_x87mul(sc, (double)m.f32(pObj + 0x48u)));
    const double hz = (double)rf(b32_x87add(fz, gz));
    const double iz = (double)rf(b32_x87mul(t, hz));
    m.st<float>(out + 0x8u, rf(b32_x87add((double)m.f32(pObj + 0x30u), iz)));
    return out;
}

// @fnv 0x00d98630 ret=int args=r0x1:i,r0x40:f,r0x40:f,i  Runtime_ProcessEntries(D986Result& sret, const M128* src, const M128* dst, int mask) -> sret. __cdecl + sret. SSE.
// result=true; for i in 0..2: d = dst[i]-src[i] (subps); hit = (all masked lanes d<0) || (all masked lanes d==0) || (all masked lanes
// 0<d); result = result && hit. sret byte = result. The compares are cmpltps/cmpeqps -> movmskps(mask) == mask: ORDERED (< / ==),
// so a NaN lane is false in all three (C '<','==' match exactly; the compare RESULT, not a NaN, feeds movmskps -> no sign emulation
// needed). A plain x86-64 float subtract == subps per lane. 3 fixed iters (no never-cache). src[i]/dst[i] = base + i*16, lanes +0/4/8/c.
// HARNESS: sret is the 1-byte hidden first arg (ret=int returns it); src/dst are 64B float regions (3 of 4 M128s used); mask trailing int.
fnvg::gaddr Runtime_ProcessEntries_00d98630(fnvg::Mem m, fnvg::gaddr sret, fnvg::gaddr src, fnvg::gaddr dst, uint32_t mask) {
    m.st<uint8_t>(sret, 1u);                                                 // result(true) init (mov [eax],1)
    uint32_t result = 1u;
    for (uint32_t i = 0; i < 3u; ++i) {
        uint32_t mLt = 0u, mEq = 0u, mGt = 0u;
        for (uint32_t j = 0; j < 4u; ++j) {                                 // lane j -> movmskps bit j
            const float sf = m.f32(src + i * 16u + j * 4u);
            const float df = m.f32(dst + i * 16u + j * 4u);
            const float d  = df - sf;                                       // subps dst[i]-src[i]
            if (d <  0.0f) mLt |= (1u << j);                                // cmpltps(d,0)
            if (d == 0.0f) mEq |= (1u << j);                                // cmpeqps(d,0)
            if (0.0f <  d) mGt |= (1u << j);                                // cmpltps(0,d)
        }
        const bool hit = ((mLt & mask) == mask) || ((mEq & mask) == mask) || ((mGt & mask) == mask);
        result = (result && hit) ? 1u : 0u;                                // result = result && hit
    }
    m.st<uint8_t>(sret, (uint8_t)result);                                   // mov [eax], cl
    return sret;
}

// @fnv 0x00e310c0 args=r0xc0:f,i,i,i,i,r0x4:p,r0x4:p,r0x4:p chain  hkVector4_ProcessEntries(const Mat34* src, int stride, int n, int row, int col, hkVector4** outA, outB, outC) -> void. __cdecl. SSE copies.
// For i in [0,n): t = src[(row+i)*stride+col] (each Mat34 = 48B = 3 rows x 4 floats). (*outA)[i] = {t.m00,m01,m02, D}; (*outB)[i] =
// {t.m10,m11,m12,m13}; (*outC)[i] = {t.m20,m21,m22, D}  (D = DAT_01011d78, lane3 fill for A and C; B keeps all 4). All movss/unpcklps
// = RAW bit copy (no NaN quieting) -> store raw u32. n<=0 skips (signed jle); n cached (register-decremented, not re-read). Byte offset
// 48*(stride*row+col), advancing +48*stride, 32-bit wrap (imul signed, low32 = unsigned). NEVER-CACHE: the exe RE-READS *outA and
// *outB (deref) EACH iter (and *outC via a cached outC_pp), and reads src row-by-row INTERLEAVED with the A/B/C stores, so a store
// aliasing an out pointer or src is faithful -> re-read m.u32(out?_pp) per iter, read each src row inside its own block. HARNESS: src
// is a 192B float region (4 Mat34); outA/B/C are DOUBLE pointers (arg -> ptr cell -> 64B array of 4 hkVector4) -> r0x4:p + chain.
void hkVector4_ProcessEntries_00e310c0(fnvg::Mem m, fnvg::gaddr src, int32_t stride, int32_t n, int32_t row, int32_t col,
        fnvg::gaddr outA_pp, fnvg::gaddr outB_pp, fnvg::gaddr outC_pp) {
    if (n <= 0) return;                                                     // test esi; jle 0xe31178
    const uint32_t D = m.u32(0x01011d78u);                                  // movss DAT (lane3 fill, loaded once)
    const uint32_t strideU = (uint32_t)stride;
    uint32_t off  = 48u * (strideU * (uint32_t)row + (uint32_t)col);        // byte offset of src[(row)*stride+col], i=0 (32-bit wrap)
    const uint32_t step = 48u * strideU;                                    // advance per iter (edx)
    for (int32_t i = 0; i < n; ++i) {
        const fnvg::gaddr t = src + off;
        const uint32_t boff = (uint32_t)i * 0x10u;
        // A block: read row0, re-read *outA, store {m00,m01,m02,D}
        { const fnvg::gaddr a = m.u32(outA_pp) + boff;
          m.st<uint32_t>(a + 0x0u, m.u32(t + 0x0u)); m.st<uint32_t>(a + 0x4u, m.u32(t + 0x4u));
          m.st<uint32_t>(a + 0x8u, m.u32(t + 0x8u)); m.st<uint32_t>(a + 0xcu, D); }
        // B block: read row1, re-read *outB, store {m10,m11,m12,m13}
        { const fnvg::gaddr b = m.u32(outB_pp) + boff;
          m.st<uint32_t>(b + 0x0u, m.u32(t + 0x10u)); m.st<uint32_t>(b + 0x4u, m.u32(t + 0x14u));
          m.st<uint32_t>(b + 0x8u, m.u32(t + 0x18u)); m.st<uint32_t>(b + 0xcu, m.u32(t + 0x1cu)); }
        // C block: read row2, re-read *outC, store {m20,m21,m22,D}
        { const fnvg::gaddr c = m.u32(outC_pp) + boff;
          m.st<uint32_t>(c + 0x0u, m.u32(t + 0x20u)); m.st<uint32_t>(c + 0x4u, m.u32(t + 0x24u));
          m.st<uint32_t>(c + 0x8u, m.u32(t + 0x28u)); m.st<uint32_t>(c + 0xcu, D); }
        off += step;
    }
}

// @fnv 0x00e9f1b0  NiCapsuleBV::UpdateSegment() -> void. __thiscall (self=ecx). x87. ret 0x0.
// s = rf(m_fExtent@0x1c - m_fBoundRadius@0x38) (fld/fsub, dest=0x1c; the symx87 double-f32 wrap is an idempotent fld/fst round-trip).
// axis = this+0x10..0x18, center = this+0x4..0xc. p=rf(axis.x*s); q=rf(axis.y*s); r=rf(s*axis.z) [NOTE flipped dest: s first].
//   origin  (this+0x20/24/28) = center - axis*s:  rf(center.x - p); rf(center.y - q); rf(center.z - r).
//   direction(this+0x2c/30/34) = (axis*s) * 2.0:   rf(p*2); rf(q*2); rf(2*r) [NOTE flipped dest: 2.0 first]. c2 = DAT_01011590 [2.0].
// The exe recomputes axis*s in the 2nd half, but `this` is flat (no internal pointers) so those reads can't be aliased by the origin
// stores (distinct offsets in one region) -> p'/q'/r' == p/q/r; reused. PURE within a 60B flat this (no ptrs=/chain, no never-cache).
void NiCapsuleBV_UpdateSegment_00e9f1b0(fnvg::Mem m, fnvg::gaddr self) {
    const double c2 = m.f64(0x01011590u);                                               // DAT_01011590 = 2.0
    const double s  = (double)rf(b32_x87sub((double)m.f32(self + 0x1cu), (double)m.f32(self + 0x38u)));  // extent - boundRadius
    const double p  = (double)rf(b32_x87mul((double)m.f32(self + 0x10u), s));            // axis.x * s
    const double q  = (double)rf(b32_x87mul((double)m.f32(self + 0x14u), s));            // axis.y * s
    const double r  = (double)rf(b32_x87mul(s, (double)m.f32(self + 0x18u)));            // s * axis.z (flipped dest)
    m.st<float>(self + 0x20u, rf(b32_x87sub((double)m.f32(self + 0x4u), p)));            // origin.x = center.x - p
    m.st<float>(self + 0x24u, rf(b32_x87sub((double)m.f32(self + 0x8u), q)));            // origin.y
    m.st<float>(self + 0x28u, rf(b32_x87sub((double)m.f32(self + 0xcu), r)));            // origin.z
    m.st<float>(self + 0x2cu, rf(b32_x87mul(p, c2)));                                    // direction.x = p * 2.0
    m.st<float>(self + 0x30u, rf(b32_x87mul(q, c2)));                                    // direction.y = q * 2.0
    m.st<float>(self + 0x34u, rf(b32_x87mul(c2, r)));                                    // direction.z = 2.0 * r (flipped dest)
}

// @fnv 0x00c90a60 args=i  MotionSettings::SetPreset(int preset) -> void. __thiscall (self=ecx). x87. ret 0x4.
// switch(preset): valid 1..9 (idx=preset-1, unsigned `ja 8` guards). Writes first@0x78 & second@0x7c (float consts via fld/fstp ->
// rf; all finite .rdata, so rf is identity but faithful) and mode@0x80 (int 2/4/8). Groups: 1/2/3->mode 2, 4/5/6->mode 4, 7/8/9->
// mode 8. Within each: {1,4,7} first=DAT_1017870,second=DAT_10177e8; {2,5,8} first=DAT_1018180,second=1.0(fld1); {3,6,9} first=
// DAT_10177e8,second=DAT_1056528. Flat 132B this, no aliasing -> store order free. Out of range -> no writes (ja -> ret).
void MotionSettings_SetPreset_00c90a60(fnvg::Mem m, fnvg::gaddr self, int32_t preset) {
    const uint32_t idx = (uint32_t)(preset - 1);
    if (idx > 8u) return;                                                   // dec eax; cmp 8; ja (unsigned above)
    auto first  = [&](uint32_t dat){ m.st<float>(self + 0x78u, rf((double)m.f32(dat))); };
    auto second = [&](uint32_t dat){ m.st<float>(self + 0x7cu, rf((double)m.f32(dat))); };
    auto mode   = [&](uint32_t v){   m.st<uint32_t>(self + 0x80u, v); };
    switch (idx) {
        case 0: first(0x01017870u); mode(2u); second(0x010177e8u); break;                   // preset 1
        case 1: first(0x01018180u); mode(2u); m.st<float>(self + 0x7cu, 1.0f); break;        // preset 2
        case 2: mode(2u); first(0x010177e8u); second(0x01056528u); break;                   // preset 3
        case 3: first(0x01017870u); mode(4u); second(0x010177e8u); break;                   // preset 4
        case 4: first(0x01018180u); mode(4u); m.st<float>(self + 0x7cu, 1.0f); break;        // preset 5
        case 5: mode(4u); first(0x010177e8u); second(0x01056528u); break;                   // preset 6
        case 6: first(0x01017870u); mode(8u); second(0x010177e8u); break;                   // preset 7
        case 7: first(0x01018180u); mode(8u); m.st<float>(self + 0x7cu, 1.0f); break;        // preset 8
        case 8: mode(8u); first(0x010177e8u); second(0x01056528u); break;                   // preset 9
    }
}

// @fnv 0x00d201a0 regs=ecx,stack,eax,stack,stack args=r0x10:f,r0x10:f,r0x40:f,r0x10:f,r0x10:f  Object_UpdateFields(const LaneVector& first, second, const LaneVector* rows, weight, LaneVector& output) -> void. __cdecl+custom regs. SSE.
// CUSTOM CONVENTION: first in ECX, rows in EAX (register args); second, weight, output on the stack (ebp+8/0xc/0x10). Per output
// lane j (0..3): L_i = bcast(first,i) - rows[i][j]  (dest = the broadcast scalar); R_i = bcast(second,i) - rows[i][j]. Then a weighted
// cross-product-style sum (dest-first ALL verified against the lifted mulps/subps/addps order — note the commuted muls):
//   c0 = (R2*L1) - (L2*R1); sum  = w0*c0 + 0.0 (addps of +0 fixes -0.0 -> +0.0)
//   c1 = (L2*R0) - (R2*L0); sum += w1*c1
//   c2 = (R1*L0) - (L1*R0); sum += w2*c2 ; output[j] = sum
// bcast(v,i) = v lane i (scalar) broadcast; only first/second/weight lanes 0,1,2 used, rows all 4 lanes. PURE: 5 separate param regions
// (no aliasing), inputs read once -> no never-cache; read-all-then-write (single movaps at the end). All movss/shufps = raw (no NaN).
void Object_UpdateFields_00d201a0(fnvg::Mem m, fnvg::gaddr first, fnvg::gaddr second, fnvg::gaddr rows, fnvg::gaddr weight, fnvg::gaddr output) {
    const uint32_t f0=m.u32(first+0x0u),  f1=m.u32(first+0x4u),  f2=m.u32(first+0x8u);    // bcast(first,0/1/2)
    const uint32_t s0=m.u32(second+0x0u), s1=m.u32(second+0x4u), s2=m.u32(second+0x8u);   // bcast(second,0/1/2)
    const uint32_t w0=m.u32(weight+0x0u), w1=m.u32(weight+0x4u), w2=m.u32(weight+0x8u);   // bcast(weight,0/1/2)
    uint32_t out[4];
    for (uint32_t j = 0; j < 4u; ++j) {
        const uint32_t r0=m.u32(rows+0x00u+j*4u), r1=m.u32(rows+0x10u+j*4u), r2=m.u32(rows+0x20u+j*4u);
        const uint32_t L0=b32_sse_sub(f0,r0), L1=b32_sse_sub(f1,r1), L2=b32_sse_sub(f2,r2);
        const uint32_t R0=b32_sse_sub(s0,r0), R1=b32_sse_sub(s1,r1), R2=b32_sse_sub(s2,r2);
        const uint32_t c0=b32_sse_sub(b32_sse_mul(R2,L1), b32_sse_mul(L2,R1));
        uint32_t sum = b32_sse_add(b32_sse_mul(w0,c0), 0u);
        const uint32_t c1=b32_sse_sub(b32_sse_mul(L2,R0), b32_sse_mul(R2,L0));
        sum = b32_sse_add(b32_sse_mul(w1,c1), sum);
        const uint32_t c2=b32_sse_sub(b32_sse_mul(R1,L0), b32_sse_mul(L1,R0));
        sum = b32_sse_add(b32_sse_mul(w2,c2), sum);
        out[j] = sum;
    }
    m.st<uint32_t>(output+0x0u, out[0]); m.st<uint32_t>(output+0x4u, out[1]);
    m.st<uint32_t>(output+0x8u, out[2]); m.st<uint32_t>(output+0xcu, out[3]);
}

// @fnv 0x00d89ed0 args=r0x80:f,r0x200:ifffffffffffffffffffffffffffffffifffffffffffffffffffffffffffffffifffffffffffffffffffffffffffffffifffffffffffffffffffffffffffffff,i chain  Hkpsolver_ProcessEntries(SpawnedOwner* owner, BeginArg begin, SpawnedElem* limit) -> void. __cdecl. SSE.
// scale = owner->m_vec10@0x10 (16B, cached once in [esp]). p = begin = the 512B element REGION (BeginArg is the SpawnedElem* directly;
// 4 elements of 0x80, word 0 = int type byte). end = (uint)limit; if end==0 -> 0xffffffff. if p>=end (unsigned) return. Loop: type =
// p->m_type (byte@0). type==3 -> return. type>3 -> int3 = EXE breakpoint crash -> __builtin_trap() (the recomp drops the int3 and spins
// into its time budget; native traps -> a one-sided budget expiry is INCONCLUSIVE, not a diff). type 1/2 -> clear v40@0x40 & v50@0x50
// (16B each), ++p. type 0 -> do { fl = p->m_fl08@0x8 (load_ss lane0); clear v40,v50; vec10@0x10 += broadcast(fl)*scale (per lane
// add(mul(fl, scale[j]), vec10[j]), dest-first verified); ++p; } while (p->m_type==0 && p<end). Outer tail: if p>=end return else
// re-dispatch. p advances 0x80/elem (unsigned compares). scale cached (owner is a separate region, no aliasing). movss/movaps = raw.
// limit is a raw int arg: 0 -> unbounded (runs to a type 3 / region end); a small int < begin returns at once. (hint per engine-port.)
void Hkpsolver_ProcessEntries_00d89ed0(fnvg::Mem m, fnvg::gaddr owner, fnvg::gaddr begin, fnvg::gaddr limit) {
    const uint32_t sc0=m.u32(owner+0x10u), sc1=m.u32(owner+0x14u), sc2=m.u32(owner+0x18u), sc3=m.u32(owner+0x1cu);  // scale (cached)
    fnvg::gaddr p = begin;
    uint32_t end = (uint32_t)limit;
    if (end == 0u) end = 0xffffffffu;
    if (!((uint32_t)p < end)) return;                                       // jae -> return
    for (;;) {
        const uint32_t type = m.u8(p);
        if (type == 3u) return;                                             // case 3
        if (type > 3u) __builtin_trap();                                    // int3 = EXE breakpoint crash
        if (type == 0u) {                                                   // case 0: inner do-while
            do {
                const uint32_t fl = m.u32(p + 0x8u);                        // load_ss m_fl08 (lane0, broadcast scalar)
                m.st<V16b32>(p + 0x40u, V16b32{{0u,0u,0u,0u}});             // clear v40
                m.st<V16b32>(p + 0x50u, V16b32{{0u,0u,0u,0u}});             // clear v50
                const uint32_t v0=m.u32(p+0x10u),v1=m.u32(p+0x14u),v2=m.u32(p+0x18u),v3=m.u32(p+0x1cu);
                m.st<uint32_t>(p+0x10u, b32_sse_add(b32_sse_mul(fl,sc0), v0));  // vec10 += broadcast(fl)*scale
                m.st<uint32_t>(p+0x14u, b32_sse_add(b32_sse_mul(fl,sc1), v1));
                m.st<uint32_t>(p+0x18u, b32_sse_add(b32_sse_mul(fl,sc2), v2));
                m.st<uint32_t>(p+0x1cu, b32_sse_add(b32_sse_mul(fl,sc3), v3));
                p += 0x80u;
            } while (m.u8(p) == 0u && (uint32_t)p < end);
        } else {                                                           // case 1 or 2
            m.st<V16b32>(p + 0x40u, V16b32{{0u,0u,0u,0u}});
            m.st<V16b32>(p + 0x50u, V16b32{{0u,0u,0u,0u}});
            p += 0x80u;
        }
        if (!((uint32_t)p < end)) return;                                   // outer tail
    }
}

// @fnv 0x00b12b50 ret=int size=0x24 floats=0x0,0x4,0x8,0xc,0x10,0x14,0x18,0x1c,0x20 args=r0xc:f,r0xc:f  CRotTransform::operator*(float* cVec3, const float* src) -> cVec3. __thiscall (self=ecx=3x3 matrix). x87. ret 0x8.
// 3x3 matrix (self, 9 floats @0x0..0x20, rows of 0xc) times src (3 floats). Per output row r (base 0x0/0xc/0x18):
//   t = src2*m[base+8] + (src1*m[base+4] + src0*m[base+0]). CRITICAL: the 3 fmul + 2 faddp chain in x87 with NO intermediate
//   rounding (only the final fstp narrows) -> compute the whole row in DOUBLE (b32_x87mul/add return double), one rf at the end.
//   dest-first (verified): mul(s2,m2),mul(s1,m1),mul(s0,m0); inner add(mul(s1,m1),mul(s0,m0)); outer add(mul(s2,m2),inner).
// cVec3[0/1/2] = t0/t1/t2 (the stack->cVec3 fld/fstp is an idempotent rf round-trip). Returns cVec3 (ret=int). READ-ALL-THEN-WRITE:
// all src/matrix reads precede every cVec3 store, so cVec3 aliasing src/matrix is safe (and src read once, reused). Shell (no layout)
// -> size=0x24 + floats= for the 9 matrix words; src/cVec3 are r0xc:f (3 floats). HARNESS: confirm the shell this + float typing.
fnvg::gaddr TransformVector_00b12b50(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr cVec3, fnvg::gaddr src) {
    const double s0=(double)m.f32(src+0x0u), s1=(double)m.f32(src+0x4u), s2=(double)m.f32(src+0x8u);
    auto row = [&](uint32_t base) -> float {
        const double m0=(double)m.f32(self+base+0x0u), m1=(double)m.f32(self+base+0x4u), m2=(double)m.f32(self+base+0x8u);
        return rf(b32_x87add(b32_x87mul(s2,m2), b32_x87add(b32_x87mul(s1,m1), b32_x87mul(s0,m0))));  // all double, final rf
    };
    const float t0 = row(0x0u), t1 = row(0xcu), t2 = row(0x18u);
    m.st<float>(cVec3+0x0u, t0); m.st<float>(cVec3+0x4u, t1); m.st<float>(cVec3+0x8u, t2);
    return cVec3;
}

// @fnv 0x00b17d10 args=r0x40:pppppppppppppppp,i,i,r0x38:f,i chain  Runtime_ProcessEntries(NodeD10** first, int hole, int top, NodeD10* val, CompareD10 pred) -> void. __cdecl. x87.
// (val = NodeD10* by value -> a REGION r0x38:f holding the node, NOT a bare `p` which falls through to a random int. key@0x34.)
// std::push_heap sift-up. idx = (hole-1)/2 (SIGNED trunc-toward-zero via the exe's cdq+sar idiom = C `/2`; divisor is the constant 2
// -> NO idiv, no trap despite the codegen's note). Loop while top<hole (signed) AND _Val->key < _First[idx]->key: _First[hole] =
// _First[idx]; hole = idx; idx = (hole-1)/2. After: _First[hole] = val. The compare is inlined (pred arg UNUSED): fld both keys@node
// +0x34, fcompp, jp-idiom -> predicate TRUE only when b<a ORDERED (b=_Val->key, a=_First[idx]->key); NaN/equal/greater -> stop. C `<`
// (false for NaN) matches, and the fld/fstp quieting can't change the compare outcome. first holds 16 NodeD10* (re-read per access, the
// array is mutated); _First[idx] re-read for the move. HARNESS: first = 16-ptr array (r0x40, each -> a node w/ float key@0x34, chain);
// val = NodeD10* (chain); hole/top small ints for coverage (large -> OOB array/wild node deref -> fault_both); pred (arg4) is a dummy.
void Runtime_ProcessEntries_00b17d10(fnvg::Mem m, fnvg::gaddr first, int32_t hole, int32_t top, fnvg::gaddr val, uint32_t pred) {
    (void)pred;                                                             // _Pred inlined -> arg unused
    int32_t idx = (int32_t)((uint32_t)hole - 1u) / 2;                       // (hole-1)/2 signed trunc (cdq+sar)
    for (;;) {
        if (top >= hole) break;                                            // cmp top,hole; jge -> done
        const fnvg::gaddr nodeIdx = m.u32(first + (uint32_t)idx * 4u);      // _First[idx]
        const float a = m.f32(nodeIdx + 0x34u);                            // _First[idx]->key
        const float b = m.f32(val + 0x34u);                                // _Val->key
        if (!(b < a)) break;                                               // predicate: ordered b<a only (NaN/>= -> stop)
        m.st<uint32_t>(first + (uint32_t)hole * 4u, m.u32(first + (uint32_t)idx * 4u));  // _First[hole] = _First[idx] (re-read)
        hole = idx;
        idx = (int32_t)((uint32_t)hole - 1u) / 2;
    }
    m.st<uint32_t>(first + (uint32_t)hole * 4u, (uint32_t)val);             // _First[hole] = _Val
}

// @fnv 0x00e33670 args=f,i,r0x40:f,r0x40:f,r0x40:f  Runtime_ComputeValues(float t, int unused, const float* knots, const M128* ctrl, M128* out) -> void. __cdecl. x87/SSE.
// Cubic B-spline basis. 4 x87 knot subtracts -> rf to float scalars: left1=t-k1; right1=k2-t; left2=t-k0; right2=k3-t (the last is
// fsubr: value k3-t, x87 dest/tie = t; I use b32_x87sub(k3,t) -> tie=k3, differs ONLY for two equal-significand NaNs, negligible).
// Then SSE scalar-ss basis (dest-first verified): c1=DAT_01012068, z=DAT_01011d78 (the "zero"). inv=c1/(right1+left1);
// n01=right1*inv; a=(z+n01)/(right1+left2); b0=z+right1*a; b1left=left2*a; b=(left1*inv)/(right2+left1); b2=left1*b;
// b1=b1left+right2*b. Vector combine per lane j: out[j] = (b1*ctrl1[j] + b0*ctrl0[j]) + b2*ctrl2[j] (ctrl0/1/2 = ctrl+0/0x10/0x20,
// dest-first: mul(b1,c1),mul(b0,c0),add; mul(b2,c2); add). PURE: read-all-then-write, 3 separate regions, no aliasing/re-read.
void Runtime_ComputeValues_00e33670(fnvg::Mem m, float t_, uint32_t unused, fnvg::gaddr knots, fnvg::gaddr ctrl, fnvg::gaddr out) {
    (void)unused;
    auto fb = [](float f){ uint32_t b; memcpy(&b,&f,4); return b; };        // float -> bits
    const double t = (double)t_;
    const uint32_t c1 = m.u32(0x01012068u);                                // inv numerator (DAT_01012068)
    const uint32_t z  = m.u32(0x01011d78u);                                // zero (DAT_01011d78)
    const double k0=(double)m.f32(knots+0x0u), k1=(double)m.f32(knots+0x4u), k2=(double)m.f32(knots+0x8u), k3=(double)m.f32(knots+0xcu);
    const uint32_t l1 = fb(rf(b32_x87sub(t, k1)));                          // left1  = t - knots[1]
    const uint32_t r1 = fb(rf(b32_x87sub(k2, t)));                          // right1 = knots[2] - t
    const uint32_t l2 = fb(rf(b32_x87sub(t, k0)));                          // left2  = t - knots[0]
    const uint32_t r2 = fb(rf(b32_x87sub(k3, t)));                          // right2 = knots[3] - t (fsubr; tie note above)
    const uint32_t inv    = b32_sse_div(c1, b32_sse_add(r1, l1));
    const uint32_t n01    = b32_sse_mul(r1, inv);
    const uint32_t a      = b32_sse_div(b32_sse_add(z, n01), b32_sse_add(r1, l2));
    const uint32_t b0     = b32_sse_add(z, b32_sse_mul(r1, a));
    const uint32_t b1left = b32_sse_mul(l2, a);
    const uint32_t b      = b32_sse_div(b32_sse_mul(l1, inv), b32_sse_add(r2, l1));
    const uint32_t b2     = b32_sse_mul(l1, b);
    const uint32_t b1     = b32_sse_add(b1left, b32_sse_mul(r2, b));
    for (uint32_t j = 0; j < 4u; ++j) {
        const uint32_t c0j=m.u32(ctrl+0x00u+j*4u), c1j=m.u32(ctrl+0x10u+j*4u), c2j=m.u32(ctrl+0x20u+j*4u);
        m.st<uint32_t>(out + j*4u,
            b32_sse_add(b32_sse_add(b32_sse_mul(b1, c1j), b32_sse_mul(b0, c0j)), b32_sse_mul(b2, c2j)));
    }
}

// @fnv 0x00e520b0 args=r0x40:f,r0x10:i  PackFourFloatsToNibbles(const float* afValues, unsigned char* aucPacked) -> void. __cdecl. x87.
// channel[i] = (uint8_t)(7 - (uint8_t)fistp_trunc(afValues[i] * -7.0)) for i=0..3. The fistp is preceded by `or 0xc00; fldcw` so it
// TRUNCATES toward zero (NOT lrint); NaN/overflow -> INT32_MIN (low byte 0). -7.0 = DAT_010a5798 (qword). The product only feeds the
// fistp (NaN/range -> INT_MIN regardless of bits), so a plain double multiply is exact. Pack 2 nibbles/byte: aucPacked[0] = ch0 |
// (ch1<<4); aucPacked[1] = ch2 | (ch3<<4). PURE: afValues (4 of 16 floats) read, aucPacked (separate region) written -> no aliasing.
void PackFourFloatsToNibbles_00e520b0(fnvg::Mem m, fnvg::gaddr afValues, fnvg::gaddr aucPacked) {
    const double c = m.f64(0x010a5798u);                                    // -7.0
    auto chan = [&](uint32_t off) -> uint32_t {
        const int32_t iv = b32_fistp_trunc((double)m.f32(afValues + off) * c);  // truncate; NaN/ovf -> INT32_MIN
        return (uint8_t)(7u - (uint8_t)iv);                                 // 7 - (uchar)iv (8-bit sub)
    };
    const uint32_t ch0=chan(0x0u), ch1=chan(0x4u), ch2=chan(0x8u), ch3=chan(0xcu);
    m.st<uint8_t>(aucPacked + 0x0u, (uint8_t)(ch0 | (ch1 << 4)));
    m.st<uint8_t>(aucPacked + 0x1u, (uint8_t)(ch2 | (ch3 << 4)));
}

// @fnv 0x00e54750 ret=int args=f,r0x4:0,i aux=r0x100:f chain  FindInsertIndex(float value, float** table, int count) -> int. __cdecl. x87.
// (table -> aux0 = 64 floats, so data[count]/data[middle] stay mapped for small counts.)
// Binary search. data = *table. high=count; lower=0; middle=count/2. Returns: count+1 if value>data[count] (ORDERED); else 0 if
// data[0]>=value ORDERED ONLY; else (if middle!=0) loop: data[middle]>=value ORDERED ? high=middle : lower=middle; middle=(high+lower)/2;
// while lower!=middle; return high. NaN-EXACT per the lifted FCOM/jp idioms: FCOM(data[k],value) sets C0=1 on EITHER data[k]<value OR
// UNORDERED, and `test ah,1; jne` CONTINUES (lower side) on C0=1 — so a NaN goes to the LOWER/continue side, NOT high. Must use ordered
// `x >= value` (false on NaN) for the high/return-0 branch, NOT `!(x < value)` (true on NaN). [b32 bounce fix: e54750 returned 0 on NaN
// where the exe keeps searching -> nonzero.] All `/2` are cdq+sar (signed trunc toward zero = C
// `/2`; NO idiv -> no trap despite the codegen note). PURE: reads value + data[] only (no writes), data cached (*table read once).
// HARNESS: table is float** -> a pointer cell -> 64B float data array (2-level chase; r0x4:p + chain). COVERAGE: binary-search equality
// branches (data[i]==value) need some exactly-equal neighbors in the fixture, else that arm is never taken (engine-port's note).
int32_t FindInsertIndex_00e54750(fnvg::Mem m, float value, fnvg::gaddr table, int32_t count) {
    const fnvg::gaddr data = m.u32(table);                                  // *table
    const float v = value;
    int32_t high = count, lower = 0;
    int32_t middle = (int32_t)count / 2;                                    // count/2 (cdq+sar)
    if (v > m.f32(data + (uint32_t)count * 4u)) return (int32_t)((uint32_t)count + 1u);  // value > data[count] (ordered; NaN falls through)
    if (m.f32(data + 0x0u) >= v) return 0;                                 // data[0] >= value ORDERED only; NaN (unordered, C0=1) CONTINUES the search
    if (middle != 0) {
        do {
            if (m.f32(data + (uint32_t)middle * 4u) >= v) high = middle;    // data[middle] >= value ORDERED -> high; NaN (C0=1) -> else
            else lower = middle;                                           // data[middle] < value OR unordered -> lower
            middle = (int32_t)((uint32_t)high + (uint32_t)lower) / 2;       // (high+lower)/2 (cdq+sar)
        } while (lower != middle);
    }
    return high;
}

// @fnv 0x00a6dc90 ret=int args=r0x10:f,r0x10:f  NiQuaternion::Log(const NiQuaternion& q) -> sret. __cdecl + sret. x87.
// q = cos(A)+sin(A)*(xi+yj+zk); log(q) = A*(xi+yj+zk). angle = acos(q.w) with the CRT domain clamp: q.w<=-1 OR NaN -> DAT_0109c9c4
// (=pi; FCOM vs -1.0, jne-on-(<=|unordered)); q.w>=1 -> 0.0; else acos(q.w). ACOS/SIN are CRT HOST calls (recomp maps call 0xeca1d0 ->
// acos, 0xeca0a0 -> sin), so call the host acos()/sin() on the double-widened float (same toolchain -> same result). fSin = rf(sin(
// angle)). coeff = (|fSin| < DAT_0109c9c0[=0.001] ORDERED) ? 1.0 : rf(angle/fSin) (fdivr -> X87_DIV(angle,fSin), tie->angle; NaN |sin|
// -> else). Result: sret[0]=0; sret[4]=rf(q.x*coeff) [dest q.x]; sret[8]=rf(q.y*coeff) [dest q.y]; sret[0xc]=rf(coeff*q.z) [dest coeff,
// flipped]. Returns sret (ret=int). PURE: q read, sret (separate region) written -> no aliasing. (x87 subtracts/muls via b32_x87*.)
fnvg::gaddr NiQuaternion_Log_00a6dc90(fnvg::Mem m, fnvg::gaddr sret, fnvg::gaddr q) {
    const double qwd = (double)m.f32(q + 0x0u);
    float angle;
    if (!(qwd > -1.0))        angle = rf((double)m.f32(0x0109c9c4u));        // q.w <= -1 or NaN -> DAT (pi)
    else if (qwd >= 1.0)      angle = 0.0f;                                  // q.w >= 1 -> 0
    else                     angle = rf(acos(qwd));                         // -1 < q.w < 1 -> acos (host CRT)
    const float fSin = rf(sin((double)angle));                             // sin (host CRT)
    float coeff;
    if (fabsf(fSin) < m.f32(0x0109c9c0u)) coeff = 1.0f;                     // |sin| < 0.001 (ordered)
    else coeff = rf(b32_x87div((double)angle, (double)fSin));              // angle / sin (fdivr; tie->angle)
    const double cd = (double)coeff;
    m.st<float>(sret + 0x0u, 0.0f);
    m.st<float>(sret + 0x4u, rf(b32_x87mul((double)m.f32(q + 0x4u), cd)));  // q.x * coeff
    m.st<float>(sret + 0x8u, rf(b32_x87mul((double)m.f32(q + 0x8u), cd)));  // q.y * coeff
    m.st<float>(sret + 0xcu, rf(b32_x87mul(cd, (double)m.f32(q + 0xcu)))); // coeff * q.z (flipped dest)
    return sret;
}

// @fnv 0x00c4d9d0 ret=x87 ptrs=0x0 chain  S_cls::BSPolygon2D_Area() -> float(ST0). __thiscall (self=ecx). x87. ret 0x0.
// Shoelace area. count=m_uiItemCount@0x24 (SIGNED loop `i<count`). ptsBase = self->m_pPoly(@0)->pts(@m_pPoly+4). pts[k]=ptsBase+k*12
// (.x@0, .y@4). for i in [0,count): j=(i+1)%count [REAL idiv — but count>0 inside the loop (the `i<count` guard), so it can NEVER
// trap, which is why no guard is needed despite the codegen's division note]; area8 += pts[i].x*pts[j].y; area8 -= pts[i].y*pts[j].x
// (fsubr -> X87_SUB(area8, mul)). Each step chains fmul/fadd(/fsubr) in x87 DOUBLE with ONE rf at the fstp. return rf(area8 * 0.5
// [DAT_01011588]). DEREF ONLY INSIDE THE LOOP: the exe checks `i<count` FIRST and reads self->m_pPoly (self+0) / pts (m_pPoly+4) only in
// the body, so count<=0 NEVER dereferences m_pPoly -> read ptsBase inside the loop, not before it. count (the loop bound) is re-read each
// condition + each modulo, exactly as the exe reloads [self+0x24]. [b32 bounce fix: c4d9d0 faulted on count<=0 where the exe returns 0.]
// HARNESS: this is 40B real layout; m_pPoly@0 is a pool pointer (ptrs=0x0 chain) -> an object whose +4 points to the pts pool
// (3-level: self -> m_pPoly -> pts[]); count small so pts[i] stays in the pts pool (large -> OOB read, fault_both).
float BSPolygon2D_Area_00c4d9d0(fnvg::Mem m, fnvg::gaddr self) {
    float area8 = 0.0f;
    for (int32_t i = 0; i < (int32_t)m.u32(self + 0x24u); ++i) {            // count re-read in cond; count>0 in body -> idiv can't trap, no m_pPoly deref if count<=0
        const fnvg::gaddr ptsBase = m.u32(m.u32(self + 0x0u) + 0x4u);      // self->m_pPoly->pts (read INSIDE loop, after count check)
        const int32_t j = (i + 1) % (int32_t)m.u32(self + 0x24u);          // (i+1) % count (idiv re-reads count)
        const fnvg::gaddr pi = ptsBase + (uint32_t)i * 0xcu;               // pts[i]
        const fnvg::gaddr pj = ptsBase + (uint32_t)j * 0xcu;               // pts[j]
        area8 = rf(b32_x87add(b32_x87mul((double)m.f32(pi + 0x0u), (double)m.f32(pj + 0x4u)), (double)area8));  // += x_i * y_j
        area8 = rf(b32_x87sub((double)area8, b32_x87mul((double)m.f32(pi + 0x4u), (double)m.f32(pj + 0x0u))));  // -= y_i * x_j (fsubr)
    }
    return rf(b32_x87mul((double)area8, m.f64(0x01011588u)));               // area8 * 0.5
}

}  // namespace fnvg::hand
