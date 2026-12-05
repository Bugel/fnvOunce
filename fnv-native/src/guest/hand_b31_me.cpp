// Guest-layout hand-port batch 31 (Claude's set) — x86-EXACT (option B): SSE dest-first NaN + 0xffc00000 default; x87
// larger-significand NaN (tie->dest) + 0xfff8...; minps/maxps keep the SOURCE operand on any NaN; an x87 fld/fstp
// passthrough quiets an sNaN via rf() (now quiets any NaN at the root); dead/masked lanes zero-init + lane loops unrolled;
// never-cache (re-read reloaded loop fields); regs= ONLY when the lifted TAKES a param in a register (not loads one into it).
// rcpps/rsqrt modeled EXACT (deterministic reference). Ground truth = lifted + symx87 in guest_hand_batch31.md. g++ 14.2 x86-64 -O2 -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>
#include <string.h>

namespace fnvg::hand {

using fnvg::rf;

struct V16b31 { uint32_t w[4]; };

// x87 x86-exact binary op (larger significand of two NaNs, tie -> dest/left; one NaN -> it; invalid -> 0xfff8...).
static inline bool   b31_dnan(double d){ uint64_t u; memcpy(&u,&d,8); return (u & 0x7fffffffffffffffull) > 0x7ff0000000000000ull; }
static inline double b31_x87pick(double a, double b){
    uint64_t ba, bv; memcpy(&ba,&a,8); memcpy(&bv,&b,8);
    const bool na = b31_dnan(a), nb = b31_dnan(b);
    uint64_t w = (na && nb) ? (((bv & 0x000fffffffffffffull) > (ba & 0x000fffffffffffffull)) ? bv : ba)
                            : (na ? ba : bv);
    w |= 0x0008000000000000ull;
    double r; memcpy(&r,&w,8); return r;
}
static inline double b31_x87fix(double r){ if (b31_dnan(r)){ uint64_t w=0xfff8000000000000ull; double d; memcpy(&d,&w,8); return d; } return r; }
static inline double b31_x87mul(double a, double b){ return (b31_dnan(a)||b31_dnan(b)) ? b31_x87pick(a,b) : b31_x87fix(a*b); }
static inline double b31_x87add(double a, double b){ return (b31_dnan(a)||b31_dnan(b)) ? b31_x87pick(a,b) : b31_x87fix(a+b); }
static inline double b31_x87sub(double a, double b){ return (b31_dnan(a)||b31_dnan(b)) ? b31_x87pick(a,b) : b31_x87fix(a-b); }
static inline double b31_x87div(double a, double b){ return (b31_dnan(a)||b31_dnan(b)) ? b31_x87pick(a,b) : b31_x87fix(a/b); }
// __ftol2 (float->int, truncate): int64; NaN/out-of-int64-range -> 0x8000000000000000; low 32 = eax.
static inline int32_t b31_ftol(double x){ if (!(x >= -9223372036854775808.0 && x < 9223372036854775808.0)) return 0; return (int32_t)(int64_t)x; }

// SSE lane op, x86-exact (dest(first) NaN quieted, else src NaN quieted, else op; invalid -> 0xffc00000). op 0=add,1=sub,2=mul,3=div.
static inline bool     b31_fnan(float f){ uint32_t u; memcpy(&u,&f,4); return (u & 0x7fffffffu) > 0x7f800000u; }
static inline uint32_t b31_sse(uint32_t da, uint32_t sb, int op){
    float a, b; memcpy(&a,&da,4); memcpy(&b,&sb,4);
    if (b31_fnan(a)) return da | 0x00400000u;
    if (b31_fnan(b)) return sb | 0x00400000u;
    const float r = (op == 0) ? (a + b) : (op == 1) ? (a - b) : (op == 2) ? (a * b) : (a / b);
    if (b31_fnan(r)) return 0xffc00000u;
    uint32_t rb; memcpy(&rb,&r,4); return rb;
}
static inline uint32_t b31_sse_add(uint32_t a, uint32_t b){ return b31_sse(a,b,0); }
static inline uint32_t b31_sse_sub(uint32_t a, uint32_t b){ return b31_sse(a,b,1); }
static inline uint32_t b31_sse_mul(uint32_t a, uint32_t b){ return b31_sse(a,b,2); }
static inline uint32_t b31_sse_div(uint32_t a, uint32_t b){ return b31_sse(a,b,3); }
// MINPS/MAXPS: dst,src -> (dst<src)?dst:src / (dst>src)?dst:src; NaN in either OR a ±0 tie -> src wins.
static inline uint32_t b31_minps(uint32_t dst, uint32_t src){ float a,b; memcpy(&a,&dst,4); memcpy(&b,&src,4); return (a < b) ? dst : src; }
static inline uint32_t b31_maxps(uint32_t dst, uint32_t src){ float a,b; memcpy(&a,&dst,4); memcpy(&b,&src,4); return (a > b) ? dst : src; }
// RSQRTPS/RSQRTSS and RCPPS modeled EXACT (deterministic reference). NaN input -> quieted (sign preserved for rcp).
static inline uint32_t b31_rsqrt(uint32_t xb){ float x; memcpy(&x,&xb,4); const float r = 1.0f / sqrtf(x); uint32_t rb; memcpy(&rb,&r,4); return rb; }
static inline uint32_t b31_rcp(uint32_t sb){ float s; memcpy(&s,&sb,4); if (b31_fnan(s)) return sb | 0x00400000u; const float r = 1.0f / s; uint32_t rb; memcpy(&rb,&r,4); return rb; }
// RotateBodyVectorBundles: rotate 4 columns [localStart - i*0x10] by the 3x3 matrix at `mat` -> [outStart - i*0x10]. Per column
// out[lane] = col.x*row0[lane] + col.y*row1[lane] + col.z*row2[lane] (dest-first: mul dest = the broadcast col scalar; adds dest
// = first). Rows read ONCE (register-held); each local column re-read per iteration (so an output aliasing local is faithful).
static inline void b31_d6c_rot4(fnvg::Mem m, fnvg::gaddr mat, fnvg::gaddr localStart, fnvg::gaddr outStart){
    const uint32_t a0=m.u32(mat+0x0u),a1=m.u32(mat+0x4u),a2=m.u32(mat+0x8u),a3=m.u32(mat+0xcu);      // row0
    const uint32_t b0=m.u32(mat+0x10u),b1=m.u32(mat+0x14u),b2=m.u32(mat+0x18u),b3=m.u32(mat+0x1cu);  // row1
    const uint32_t c0=m.u32(mat+0x20u),c1=m.u32(mat+0x24u),c2=m.u32(mat+0x28u),c3=m.u32(mat+0x2cu);  // row2
    for (uint32_t i = 0; i < 4u; ++i) {                                                               // 4 columns, descending
        const fnvg::gaddr src = localStart - i*0x10u, dst = outStart - i*0x10u;
        const uint32_t cx=m.u32(src+0x0u), cy=m.u32(src+0x4u), cz=m.u32(src+0x8u);                    // broadcast col.x/y/z
        m.st<uint32_t>(dst+0x0u, b31_sse_add(b31_sse_add(b31_sse_mul(cx,a0),b31_sse_mul(cy,b0)),b31_sse_mul(cz,c0)));
        m.st<uint32_t>(dst+0x4u, b31_sse_add(b31_sse_add(b31_sse_mul(cx,a1),b31_sse_mul(cy,b1)),b31_sse_mul(cz,c1)));
        m.st<uint32_t>(dst+0x8u, b31_sse_add(b31_sse_add(b31_sse_mul(cx,a2),b31_sse_mul(cy,b2)),b31_sse_mul(cz,c2)));
        m.st<uint32_t>(dst+0xcu, b31_sse_add(b31_sse_add(b31_sse_mul(cx,a3),b31_sse_mul(cy,b3)),b31_sse_mul(cz,c3)));
    }
}

// @fnv 0x00ce54c0 chain args=r0xb0:ffffffpifpifffffffffffffffffffffffffffffffff,f  Object_ProcessEntries(ScaleObj* obj, float scale) -> void. __cdecl. SSE. ret 0x0.
// Two loops scaling vectors by a broadcast scalar. obj: m_pA@0x18 (ptr), m_nCallbackId@0x1c (int), m_pB@0x24 (ptr), m_nB@0x28
// (int). Loop1 i in [0, m_nCallbackId): obj->m_pA[i].m_v (@ m_pA + i*0x40 + 0x10) *= broadcast(scale). Loop2 i in [0, m_nB):
// m_pB[i].m_v0 (@ m_pB + i*0x70 + 0x10) *= scale; m_pB[i].m_v1 (@ +0x40) *= scale. mulps dest = broadcast(scale) (scale is the
// first operand). NEVER-CACHE: the exe RE-READS m_pA/m_nCallbackId (and m_pB/m_nB, m_pB twice per iter) every iteration, so an
// array aliasing obj's fields is faithful. scale held in a register (loaded once) -> raw bits reused; mul quiets a NaN scale.
// HARNESS: obj+0x18/0x24 are pool pointers (chain); word kinds mark them p and the counts @0x1c/0x28 as small int.
void Object_ProcessEntries_00ce54c0(fnvg::Mem m, fnvg::gaddr obj, float scale) {
    uint32_t sc; memcpy(&sc, &scale, 4);                                      // broadcast scalar (raw bits)
    for (int32_t i = 0; i < (int32_t)m.u32(obj + 0x1cu); ++i) {              // re-read m_nCallbackId each iter
        const fnvg::gaddr v = m.u32(obj + 0x18u) + (uint32_t)i * 0x40u + 0x10u;   // re-read m_pA; &m_pA[i].m_v
        m.st<uint32_t>(v + 0x0u, b31_sse_mul(sc, m.u32(v + 0x0u)));
        m.st<uint32_t>(v + 0x4u, b31_sse_mul(sc, m.u32(v + 0x4u)));
        m.st<uint32_t>(v + 0x8u, b31_sse_mul(sc, m.u32(v + 0x8u)));
        m.st<uint32_t>(v + 0xcu, b31_sse_mul(sc, m.u32(v + 0xcu)));
    }
    for (int32_t i = 0; i < (int32_t)m.u32(obj + 0x28u); ++i) {              // re-read m_nB each iter
        const fnvg::gaddr v0 = m.u32(obj + 0x24u) + (uint32_t)i * 0x70u + 0x10u;  // re-read m_pB; &m_pB[i].m_v0
        m.st<uint32_t>(v0 + 0x0u, b31_sse_mul(sc, m.u32(v0 + 0x0u)));
        m.st<uint32_t>(v0 + 0x4u, b31_sse_mul(sc, m.u32(v0 + 0x4u)));
        m.st<uint32_t>(v0 + 0x8u, b31_sse_mul(sc, m.u32(v0 + 0x8u)));
        m.st<uint32_t>(v0 + 0xcu, b31_sse_mul(sc, m.u32(v0 + 0xcu)));
        const fnvg::gaddr v1 = m.u32(obj + 0x24u) + (uint32_t)i * 0x70u + 0x40u;  // re-read m_pB; &m_pB[i].m_v1
        m.st<uint32_t>(v1 + 0x0u, b31_sse_mul(sc, m.u32(v1 + 0x0u)));
        m.st<uint32_t>(v1 + 0x4u, b31_sse_mul(sc, m.u32(v1 + 0x4u)));
        m.st<uint32_t>(v1 + 0x8u, b31_sse_mul(sc, m.u32(v1 + 0x8u)));
        m.st<uint32_t>(v1 + 0xcu, b31_sse_mul(sc, m.u32(v1 + 0xcu)));
    }
}

// @fnv 0x00867510 ret=int  InitializeFields() -> gaddr(this). __thiscall (self=ecx). x87. ret 0x0.
// Flat field init (no reads of this -> no aliasing; unwritten bytes 0x18, 0x41-0x43, 0x45+ keep the harness fill, same both
// sides). Writes DAT_01012054 (-1.0f) to 0x0,0x4,0x8,0xc,0x10,0x14,0x1c,0x20,0x24,0x28,0x2c (fld/fstp passthrough -> rf, a
// no-op for the finite constant); 0x30=0x34=0xffffffff (int -1); 0x40 = 0x00 (single BYTE); 0x38=0x3c=0.0f (fldz); 0x44=0 (int).
// Returns this (eax). The constant is fld'd fresh each store in the exe but it's read-only .rdata, so cached.
fnvg::gaddr InitializeFields_00867510(fnvg::Mem m, fnvg::gaddr self) {
    const float cst = rf((double)m.f32(0x01012054u));            // DAT_01012054 = -1.0f
    m.st<float>(self + 0x0u,  cst); m.st<float>(self + 0x4u,  cst); m.st<float>(self + 0x8u,  cst);
    m.st<float>(self + 0xcu,  cst); m.st<float>(self + 0x10u, cst); m.st<float>(self + 0x14u, cst);
    m.st<float>(self + 0x1cu, cst); m.st<float>(self + 0x20u, cst); m.st<float>(self + 0x24u, cst);
    m.st<float>(self + 0x28u, cst); m.st<float>(self + 0x2cu, cst);
    m.st<uint32_t>(self + 0x30u, 0xffffffffu);                   // unk30 = -1
    m.st<uint32_t>(self + 0x34u, 0xffffffffu);                   // unk34 = -1
    m.st<uint8_t>(self + 0x40u, 0x0u);                           // unk40 = false (BYTE)
    m.st<float>(self + 0x38u, 0.0f);                             // unk38 = 0.0f
    m.st<float>(self + 0x3cu, 0.0f);                             // unk3c = 0.0f
    m.st<uint32_t>(self + 0x44u, 0x0u);                          // unk44 = 0
    return self;
}

// @fnv 0x00cbebf0 chain args=r0x4:p,i,r0x20:f  Runtime_ProcessEntries(BoundVector** points, int n, PointBounds* bounds) -> void. __cdecl. SSE. ret 0x0.
// Bounds reduction. bounds -> PointBounds {min@0x0, max@0x10} (32B). points -> array of BoundVector*, each ->quad (16B).
// if (n==0): min = broadcast(DAT_0104da48), max = broadcast(DAT_0104e148) (NO w-zero, early return). else: min = max = pa[0]->
// quad; for i in [1,n): min = minps(pa[i]->quad, min), max = maxps(pa[i]->quad, max) (dest = pa[i]->quad, src = the running
// bound -> src wins on NaN/tie); then min.w (bounds+0xc) = 0, max.w (bounds+0x1c) = 0. NEVER-CACHE: every iteration re-reads
// pd->min, pd->max, *points and pa[i]->quad (pa[i] re-read for min AND max); the init re-reads pa[0]->quad for max — so a bounds
// aliasing points/pa is faithful. Exact order: read quad+min, minps, read max (before the min store), store min, re-read pa[i]
// +quad, maxps, store max. Each quad read is 4 lanes up front (movaps-atomic). HARNESS: points is a 3-level chase (ptr->array of
// ptrs->quads); chain must reach n BoundVector* -> 16B quads, bounds a 32B buffer, n small. Confirm the form, like c4cf00.
void Runtime_ProcessEntries_00cbebf0(fnvg::Mem m, fnvg::gaddr points, int32_t n, fnvg::gaddr bounds) {
    if (n == 0) {
        const uint32_t cmin = m.u32(0x0104da48u);                            // broadcast(DAT_0104da48)
        m.st<uint32_t>(bounds+0x0u,cmin); m.st<uint32_t>(bounds+0x4u,cmin); m.st<uint32_t>(bounds+0x8u,cmin); m.st<uint32_t>(bounds+0xcu,cmin);
        const uint32_t cmax = m.u32(0x0104e148u);                            // broadcast(DAT_0104e148)
        m.st<uint32_t>(bounds+0x10u,cmax); m.st<uint32_t>(bounds+0x14u,cmax); m.st<uint32_t>(bounds+0x18u,cmax); m.st<uint32_t>(bounds+0x1cu,cmax);
        return;
    }
    { const fnvg::gaddr p0 = m.u32(points);                                   // pa[0]; min = pa[0]->quad
      const uint32_t f0=m.u32(p0+0x0u),f1=m.u32(p0+0x4u),f2=m.u32(p0+0x8u),f3=m.u32(p0+0xcu);
      m.st<uint32_t>(bounds+0x0u,f0); m.st<uint32_t>(bounds+0x4u,f1); m.st<uint32_t>(bounds+0x8u,f2); m.st<uint32_t>(bounds+0xcu,f3); }
    { const fnvg::gaddr p0 = m.u32(points);                                   // re-read; max = pa[0]->quad
      const uint32_t g0=m.u32(p0+0x0u),g1=m.u32(p0+0x4u),g2=m.u32(p0+0x8u),g3=m.u32(p0+0xcu);
      m.st<uint32_t>(bounds+0x10u,g0); m.st<uint32_t>(bounds+0x14u,g1); m.st<uint32_t>(bounds+0x18u,g2); m.st<uint32_t>(bounds+0x1cu,g3); }
    for (int32_t i = 1; i < n; ++i) {
        const fnvg::gaddr pai = m.u32(points + (uint32_t)i * 4u);             // pa[i]
        const uint32_t q0=m.u32(pai+0x0u),q1=m.u32(pai+0x4u),q2=m.u32(pai+0x8u),q3=m.u32(pai+0xcu);  // pa[i]->quad
        const uint32_t mn0=m.u32(bounds+0x0u),mn1=m.u32(bounds+0x4u),mn2=m.u32(bounds+0x8u),mn3=m.u32(bounds+0xcu);  // pd->min
        const uint32_t nmn0=b31_minps(q0,mn0),nmn1=b31_minps(q1,mn1),nmn2=b31_minps(q2,mn2),nmn3=b31_minps(q3,mn3);  // minps(quad, min)
        const uint32_t mx0=m.u32(bounds+0x10u),mx1=m.u32(bounds+0x14u),mx2=m.u32(bounds+0x18u),mx3=m.u32(bounds+0x1cu); // pd->max (read before min store)
        m.st<uint32_t>(bounds+0x0u,nmn0); m.st<uint32_t>(bounds+0x4u,nmn1); m.st<uint32_t>(bounds+0x8u,nmn2); m.st<uint32_t>(bounds+0xcu,nmn3);
        const fnvg::gaddr pai2 = m.u32(points + (uint32_t)i * 4u);            // pa[i] re-read
        const uint32_t r0=m.u32(pai2+0x0u),r1=m.u32(pai2+0x4u),r2=m.u32(pai2+0x8u),r3=m.u32(pai2+0xcu);
        const uint32_t nmx0=b31_maxps(r0,mx0),nmx1=b31_maxps(r1,mx1),nmx2=b31_maxps(r2,mx2),nmx3=b31_maxps(r3,mx3);  // maxps(quad, max)
        m.st<uint32_t>(bounds+0x10u,nmx0); m.st<uint32_t>(bounds+0x14u,nmx1); m.st<uint32_t>(bounds+0x18u,nmx2); m.st<uint32_t>(bounds+0x1cu,nmx3);
    }
    m.st<float>(bounds+0xcu, 0.0f);                                          // pd->min.w = 0 (fldz; fst)
    m.st<float>(bounds+0x1cu, 0.0f);                                         // pd->max.w = 0 (fstp)
}

// @fnv 0x00de4f20 ret=int args=r0x40:f,r0x40:f,r0x40:f,r0x40:f  InitializeFields(const Vec4i* p0, const Vec4i* p1, const Vec4i* p2, const Vec4i* p3) -> gaddr(this). __thiscall (self=ecx). x87. ret 0x10.
// Identity-rotation + endpoint init. Writes (lifted order): this+0x8=0, 0x50=7 (ints); 0x6=1 (u16); zero 16B at 0x10/0x20/0x30
// (rotation rows); then diagonal 1.0 -> 0x10, 0x24, 0x38 (fst/fstp); zero 16B at 0x40; 0x0 = 0x010d828c (m_vptr); then copy the
// 4 Vec4i params (4 raw dwords each): *p0 -> 0x60, *p2 -> 0x70, *p1 -> 0x80, *p3 -> 0x90 (NOTE the p0/p2/p1/p3 field order).
// The param reads happen AFTER all this-init writes and are interleaved per-dword (read *pN[k], write), so a this aliasing a
// param sees the earlier writes (faithful). 1.0 is exact (no quieting). Returns this (eax=ecx).
fnvg::gaddr InitializeFields_00de4f20(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr p0, fnvg::gaddr p1, fnvg::gaddr p2, fnvg::gaddr p3) {
    m.st<uint32_t>(self + 0x8u, 0x0u);                                       // m_08 = 0
    m.st<uint32_t>(self + 0x50u, 0x7u);                                      // m_50 = 7
    m.st<uint16_t>(self + 0x6u, 0x1u);                                       // m_06 = 1 (u16)
    m.st<uint32_t>(self + 0x10u, 0u); m.st<uint32_t>(self + 0x14u, 0u); m.st<uint32_t>(self + 0x18u, 0u); m.st<uint32_t>(self + 0x1cu, 0u); // zero m_rot0 (0x10)
    m.st<uint32_t>(self + 0x20u, 0u); m.st<uint32_t>(self + 0x24u, 0u); m.st<uint32_t>(self + 0x28u, 0u); m.st<uint32_t>(self + 0x2cu, 0u); // zero m_rot1 (0x20)
    m.st<uint32_t>(self + 0x30u, 0u); m.st<uint32_t>(self + 0x34u, 0u); m.st<uint32_t>(self + 0x38u, 0u); m.st<uint32_t>(self + 0x3cu, 0u); // zero m_rot2 (0x30)
    m.st<float>(self + 0x10u, 1.0f);                                         // m_rot0.x = 1 (diagonal)
    m.st<float>(self + 0x24u, 1.0f);                                         // m_rot1.y = 1
    m.st<float>(self + 0x38u, 1.0f);                                         // m_rot2.z = 1
    m.st<uint32_t>(self + 0x40u, 0u); m.st<uint32_t>(self + 0x44u, 0u);      // zero m_kAxisEndPoints (0x40)
    m.st<uint32_t>(self + 0x48u, 0u); m.st<uint32_t>(self + 0x4cu, 0u);
    m.st<uint32_t>(self + 0x0u, 0x010d828cu);                               // m_vptr = &DAT_010d828c
    m.st<uint32_t>(self + 0x60u, m.u32(p0 + 0x0u)); m.st<uint32_t>(self + 0x64u, m.u32(p0 + 0x4u));  // m_60 = *p0
    m.st<uint32_t>(self + 0x68u, m.u32(p0 + 0x8u)); m.st<uint32_t>(self + 0x6cu, m.u32(p0 + 0xcu));
    m.st<uint32_t>(self + 0x70u, m.u32(p2 + 0x0u)); m.st<uint32_t>(self + 0x74u, m.u32(p2 + 0x4u));  // m_70 = *p2
    m.st<uint32_t>(self + 0x78u, m.u32(p2 + 0x8u)); m.st<uint32_t>(self + 0x7cu, m.u32(p2 + 0xcu));
    m.st<uint32_t>(self + 0x80u, m.u32(p1 + 0x0u)); m.st<uint32_t>(self + 0x84u, m.u32(p1 + 0x4u));  // m_80 = *p1
    m.st<uint32_t>(self + 0x88u, m.u32(p1 + 0x8u)); m.st<uint32_t>(self + 0x8cu, m.u32(p1 + 0xcu));
    m.st<uint32_t>(self + 0x90u, m.u32(p3 + 0x0u)); m.st<uint32_t>(self + 0x94u, m.u32(p3 + 0x4u));  // m_90 = *p3
    m.st<uint32_t>(self + 0x98u, m.u32(p3 + 0x8u)); m.st<uint32_t>(self + 0x9cu, m.u32(p3 + 0xcu));
    return self;
}

// @fnv 0x00a74880 args=i,r0x40:f,r0x40:f,r0x40:f  NiTransformVectorsPentium(unsigned short count, const float* src, float* dst, const float* matrix) -> void. __cdecl. x87. ret 0x0.
// Transform `count` 3-vectors by a 3x3 matrix (m0..m8 @ matrix+0..0x20). count = movzx word (low 16 bits); count==0 -> return.
// Per vector (s=src+i*0xc, d=dst+i*0xc, matrix fixed): dst[0] = (sz*m2) + ((sx*m0)+(sy*m1)); dst[1] = ((sx*m3)+(sy*m4)) + (sz*
// m5); dst[2] = ((sx*m6)+(sy*m7)) + (sz*m8). Note dst[0]'s nesting differs (outer dest = sz*m2); each product dest = its src
// operand; each add dest = its first operand (from the lifted's fxch-juggled faddp order). Each dst[k] rf'd. NEVER-CACHE/order:
// src and matrix are RE-READ fresh at every product, interleaved with the dst stores exactly as the exe does — the sx*m6 (and
// m6/m7/m8 matrix) reads happen AFTER the dst[0] store, so a dst aliasing src or matrix sees the store. (double) = cvtss2sd.
// HARNESS: src/dst hold count*0xc bytes; the 64B regions = 5 vectors, so keep count small (large count -> OOB, faults both sides).
void NiTransformVectorsPentium_00a74880(fnvg::Mem m, uint32_t count, fnvg::gaddr src, fnvg::gaddr dst, fnvg::gaddr matrix) {
    uint32_t n = count & 0xffffu;                                            // movzx word [ebp+8]
    if (n == 0u) return;
    fnvg::gaddr s = src, d = dst;
    do {
        const double P0 = b31_x87mul((double)m.f32(s + 0x0u), (double)m.f32(matrix + 0x0u));   // sx*m0
        const double P1 = b31_x87mul((double)m.f32(s + 0x4u), (double)m.f32(matrix + 0x4u));   // sy*m1
        const double P2 = b31_x87mul((double)m.f32(s + 0x8u), (double)m.f32(matrix + 0x8u));   // sz*m2
        const double A  = b31_x87add(P0, P1);                                                  // sx*m0 + sy*m1
        const double Q0 = b31_x87mul((double)m.f32(s + 0x0u), (double)m.f32(matrix + 0xcu));   // sx*m3 (re-read sx)
        const double B  = b31_x87add(P2, A);                                                   // dst[0] = sz*m2 + A
        const double Q1 = b31_x87mul((double)m.f32(s + 0x4u), (double)m.f32(matrix + 0x10u));  // sy*m4
        const double Q2 = b31_x87mul((double)m.f32(s + 0x8u), (double)m.f32(matrix + 0x14u));  // sz*m5
        m.st<float>(d + 0x0u, rf(B));                                                          // store dst[0]
        const double C  = b31_x87add(Q0, Q1);                                                  // sx*m3 + sy*m4
        const double R0 = b31_x87mul((double)m.f32(s + 0x0u), (double)m.f32(matrix + 0x18u));  // sx*m6 (re-read AFTER dst[0] store)
        const double D  = b31_x87add(C, Q2);                                                   // dst[1] = C + sz*m5
        const double R1 = b31_x87mul((double)m.f32(s + 0x4u), (double)m.f32(matrix + 0x1cu));  // sy*m7
        const double R2 = b31_x87mul((double)m.f32(s + 0x8u), (double)m.f32(matrix + 0x20u));  // sz*m8
        const double E  = b31_x87add(R0, R1);                                                  // sx*m6 + sy*m7
        m.st<float>(d + 0x4u, rf(D));                                                          // store dst[1]
        const double F  = b31_x87add(E, R2);                                                   // dst[2] = E + sz*m8
        m.st<float>(d + 0x8u, rf(F));                                                          // store dst[2]
        s += 0xcu; d += 0xcu;
    } while (--n != 0u);
}

// @fnv 0x00d679c0 ret=int args=r0x40:f  Object_GetSignedLargestComponentIndex(const __m128* apVector) -> int. __cdecl. x87. ret 0x0.
// Finds the largest-|component| lane via squared magnitudes, encodes the sign of that component in the result. vSquared[i] =
// (v[i]*v[i]) & DAT_01017d10 (sign-bit-clear mask). idx: if (ys > xs) idx = (zs > ys)?2:1; else idx = (zs > xs)?2:0 (ordered
// float fcom; a NaN square -> the '>' is false -> else/lower branch, matching the lifted's jne). SIGN-EXACT: positive = (original
// v[idx] > 0.0f) ? 1 : 0 (NaN/<=0 -> 0, matching fcomp 0,v[idx] + jp). return idx + positive*3. Squared lanes compared from the
// raw b31_sse_mul(v,v)&mask bits (a sNaN there is already quiet from the mul, so the fcom result is identical). lane3 unused.
int32_t Object_GetSignedLargestComponentIndex_00d679c0(fnvg::Mem m, fnvg::gaddr apVector) {
    const uint32_t v0 = m.u32(apVector + 0x0u), v1 = m.u32(apVector + 0x4u), v2 = m.u32(apVector + 0x8u);
    const uint32_t sq0 = b31_sse_mul(v0, v0) & m.u32(0x01017d10u + 0x0u);    // (v.x*v.x) & mask
    const uint32_t sq1 = b31_sse_mul(v1, v1) & m.u32(0x01017d10u + 0x4u);    // (v.y*v.y) & mask
    const uint32_t sq2 = b31_sse_mul(v2, v2) & m.u32(0x01017d10u + 0x8u);    // (v.z*v.z) & mask
    float xs, ys, zs; memcpy(&xs, &sq0, 4); memcpy(&ys, &sq1, 4); memcpy(&zs, &sq2, 4);
    int32_t idx;
    if (ys > xs) idx = (zs > ys) ? 2 : 1;                                    // y_sq > x_sq (decomp x<y)
    else         idx = (zs > xs) ? 2 : 0;                                    // y_sq <= x_sq or NaN
    const float vidx = m.f32(apVector + (uint32_t)idx * 4u);                 // ORIGINAL v[idx]
    const int32_t positive = (vidx > 0.0f) ? 1 : 0;                          // v[idx] > 0 (NaN/<=0 -> 0)
    return idx + positive * 3;
}

// @fnv 0x00df6380 ret=x87 ptrs=0x74 chain args=r0x80:f  InertiaHolder::ProcessAndReturnValue(const Pair4* p) -> float(ST0). __thiscall (self=ecx). SSE. ret 0x4.
// (ptrs=0x74 marks m_pRot as a pool pointer on the real layout — chain only shapes the pool; ptrs= overrides that one word, keeping the rest of the decomp leaves.)
// m_pRot@self+0x74 -> rotation rows r0@0,r1@0x10,r2@0x20. p: pa@p+0 (p->a), pb@p+0x10 (p->b). m_invMass@self+0x60. DAT@0x010c7200.
// v[i] = r_i . pb (i=0,1,2): v[i] = (pb.y*r_i.y + pb.x*r_i.x) + pb.z*r_i.z (matrix transpose via unpck/movlh/shufps collapses to
// row dots; add/mul dest from the lifted). d = maxps(m_invMass, DAT) (src=DAT wins NaN/tie). inv = 2*rc - (rc*d)*rc, rc=rcpps(d)
// [exact 1/d, Newton-refined]. result[i] = (v[i]*v[i])*inv[i] + inv.w*(pa[i]*pa[i])  (i=0,1,2). return result.y+result.x then
// +result.z (hAdd3, addss). PURE: writes no guest memory (reads self/p/rot, returns ST0) -> NO aliasing. All SSE dest-first NaN;
// b31_rcp exact (sign-exact). inv.w = inv[3] (needs all 4 lanes of d/rc/inv). HARNESS: self+0x74 is a pool pointer (chain) to the
// 3-row rot matrix; self+0x60 = m_invMass (16B in the this); p is a flat 128B buffer. Confirm chain reaches m_pRot's rows.
float ProcessAndReturnValue_00df6380(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr p) {
    const fnvg::gaddr mpRot = m.u32(self + 0x74u);
    const uint32_t r00=m.u32(mpRot+0x0u), r01=m.u32(mpRot+0x4u), r02=m.u32(mpRot+0x8u);                 // r0.xyz
    const uint32_t r10=m.u32(mpRot+0x10u),r11=m.u32(mpRot+0x14u),r12=m.u32(mpRot+0x18u);                // r1.xyz
    const uint32_t r20=m.u32(mpRot+0x20u),r21=m.u32(mpRot+0x24u),r22=m.u32(mpRot+0x28u);                // r2.xyz
    const uint32_t pbx=m.u32(p+0x10u), pby=m.u32(p+0x14u), pbz=m.u32(p+0x18u);                          // p->b.xyz
    // v[i] = (pb.y*r_i.y + pb.x*r_i.x) + pb.z*r_i.z   (mul dests: pby*col1, pbx*col0, col2*pbz; add dest = first)
    const uint32_t v0=b31_sse_add(b31_sse_add(b31_sse_mul(pby,r01), b31_sse_mul(pbx,r00)), b31_sse_mul(r02,pbz));
    const uint32_t v1=b31_sse_add(b31_sse_add(b31_sse_mul(pby,r11), b31_sse_mul(pbx,r10)), b31_sse_mul(r12,pbz));
    const uint32_t v2=b31_sse_add(b31_sse_add(b31_sse_mul(pby,r21), b31_sse_mul(pbx,r20)), b31_sse_mul(r22,pbz));
    // d = maxps(m_invMass, DAT); inv = 2*rc - (rc*d)*rc  (per lane, unrolled; need lane 3 for inv.w)
    uint32_t inv[4];
    { const uint32_t d=b31_maxps(m.u32(self+0x60u),m.u32(0x010c7200u+0x0u)),rc=b31_rcp(d); inv[0]=b31_sse_sub(b31_sse_add(rc,rc),b31_sse_mul(b31_sse_mul(rc,d),rc)); }
    { const uint32_t d=b31_maxps(m.u32(self+0x64u),m.u32(0x010c7200u+0x4u)),rc=b31_rcp(d); inv[1]=b31_sse_sub(b31_sse_add(rc,rc),b31_sse_mul(b31_sse_mul(rc,d),rc)); }
    { const uint32_t d=b31_maxps(m.u32(self+0x68u),m.u32(0x010c7200u+0x8u)),rc=b31_rcp(d); inv[2]=b31_sse_sub(b31_sse_add(rc,rc),b31_sse_mul(b31_sse_mul(rc,d),rc)); }
    { const uint32_t d=b31_maxps(m.u32(self+0x6cu),m.u32(0x010c7200u+0xcu)),rc=b31_rcp(d); inv[3]=b31_sse_sub(b31_sse_add(rc,rc),b31_sse_mul(b31_sse_mul(rc,d),rc)); }
    const uint32_t pa0=m.u32(p+0x0u), pa1=m.u32(p+0x4u), pa2=m.u32(p+0x8u);                             // p->a.xyz
    const uint32_t iw = inv[3];                                                                         // broadcast(inv.w)
    // result[i] = (v[i]*v[i])*inv[i] + inv.w*(pa[i]*pa[i])   (dest: vv=v*v, vvInv=vv*inv; linInv=invW*lin; result=linInv+vvInv)
    const uint32_t res0=b31_sse_add(b31_sse_mul(iw, b31_sse_mul(pa0,pa0)), b31_sse_mul(b31_sse_mul(v0,v0), inv[0]));
    const uint32_t res1=b31_sse_add(b31_sse_mul(iw, b31_sse_mul(pa1,pa1)), b31_sse_mul(b31_sse_mul(v1,v1), inv[1]));
    const uint32_t res2=b31_sse_add(b31_sse_mul(iw, b31_sse_mul(pa2,pa2)), b31_sse_mul(b31_sse_mul(v2,v2), inv[2]));
    const uint32_t hsum = b31_sse_add(res2, b31_sse_add(res1, res0));                                   // addss: (res.y+res.x) then +res.z
    float r; memcpy(&r, &hsum, 4); return r;                                                            // movss; fld -> ST0
}

// @fnv 0x00e34720 size=0x50 floats=0x3c,0x40 args=i,f,r0x4:i,r0x4:f,r0x1:i  hkaSplineCompressedAnimation::GetBlockAndTime(uint frame, float delta, int& blockOut, float& blockTimeOut, uchar& quantizedTimeOut) -> void. __thiscall (self=ecx). x87. ret 0x14.
// m_numBlocks@self+0x2c, m_maxFramesPerBlock@0x30, m_blockInverseDuration@0x3c, m_frameDuration@0x40 (all inline). divisor =
// mfpb-1; divisor==0 (mfpb==1) -> #DE trap (unsigned div). q = frame / divisor (unsigned). blockOut = min(max((int)q,0),
// numBlocks-1). ffob = divisor*blockOut (32-bit). localFrame = (double)(uint32)(frame-ffob) + delta (the exe adds 2^32 when the
// signed int is negative, = unsigned). blockTime = rf(rf(localFrame) * m_frameDuration) -> *blockTimeOut. quantized = fistp-
// truncate( (blockTime*m_blockInverseDuration)*(int)(mfpb-1) ); low byte -> *quantizedTimeOut (NaN/overflow -> INT32_MIN low byte).
// NEVER-CACHE: mfpb re-read for the divisor, the imul, and the quantized step; numBlocks re-read after the first blockOut store
// (the exe stores blockOut twice) -> an out-ptr aliasing a this field is faithful. HARNESS: no i686 layout, so size=0x50 (int
// words) + floats=0x3c,0x40; the 3 out-params are small out buffers (blockOut int, blockTime float, quantized 1 byte).
void GetBlockAndTime_00e34720(fnvg::Mem m, fnvg::gaddr self, uint32_t frame, float delta, fnvg::gaddr blockOutP, fnvg::gaddr blockTimeOutP, fnvg::gaddr quantizedTimeOutP) {
    const uint32_t divisor = m.u32(self + 0x30u) - 1u;                      // m_maxFramesPerBlock - 1
    if (divisor == 0u) __builtin_trap();                                    // div edi by 0 -> #DE
    const uint32_t q = frame / divisor;                                     // unsigned div (edx=0:frame)/divisor
    const int32_t blockRaw = ((int32_t)q > 0) ? (int32_t)q : 0;            // max((int)q, 0)  (setle/and)
    m.st<uint32_t>(blockOutP, (uint32_t)blockRaw);                          // first store (00e3473e)
    const int32_t numBlocksM1 = (int32_t)m.u32(self + 0x2cu) - 1;          // m_numBlocks - 1 (read AFTER first store)
    const int32_t blockOut = (blockRaw >= numBlocksM1) ? numBlocksM1 : blockRaw;  // min(blockRaw, numBlocks-1)
    m.st<uint32_t>(blockOutP, (uint32_t)blockOut);                          // final store (00e3474a)
    const uint32_t ffob = (m.u32(self + 0x30u) - 1u) * (uint32_t)blockOut; // (mfpb-1)*blockOut (imul low 32; mfpb re-read)
    const uint32_t localFrameInt = frame - ffob;                           // 32-bit sub
    double lf = (double)(int32_t)localFrameInt;                            // fild (signed)
    if ((int32_t)localFrameInt < 0) lf = b31_x87add(lf, 4294967296.0);     // + 2^32 when negative (-> unsigned value)
    lf = b31_x87add(lf, (double)delta);                                    // + delta
    const float lff = rf(lf);                                             // fstp->float; fld
    const float blockTime = rf(b31_x87mul((double)lff, (double)m.f32(self + 0x40u)));  // * m_frameDuration
    m.st<float>(blockTimeOutP, blockTime);                                // *blockTimeOut = blockTime (fst)
    double q2 = b31_x87mul((double)blockTime, (double)m.f32(self + 0x3cu));  // * m_blockInverseDuration
    q2 = b31_x87mul(q2, (double)(int32_t)(m.u32(self + 0x30u) - 1u));      // fimul (mfpb-1) (mfpb re-read)
    int32_t quantized;
    if (q2 >= -2147483648.0 && q2 < 2147483648.0) quantized = (int32_t)q2; // fistp truncate (CW |0xc00)
    else quantized = (int32_t)0x80000000u;                                // NaN/overflow -> INT32_MIN
    m.st<uint8_t>(quantizedTimeOutP, (uint8_t)quantized);                 // low byte -> *quantizedTimeOut
}

// @fnv 0x00d6c3c0 regs=edi,esi,edx,stack chain args=r0x80:f,r0x40:ffffffffffffffpp,r0x40:f,r0x40:f  Object_RotateBodyVectorBundles(const LocalOrientations& local, const ConstraintQuery& input, RigidTransform& outputA, RigidTransform& outputB) -> void. __cdecl+custom regs. SSE. ret 0x0.
// CUSTOM ABI: local=EDI, input=ESI, outputA=EDX (register inputs); outputB=[ebp+8] (stack). Rotates two 4-column bundles: localA
// (@local+0x40, columns descending to +0x10) by rotA (*input.transformA@+0x38) -> outputA (+0x30 down to +0x0); then localB
// (@local+0x70 down to +0x40) by rotB (*input.transformB@+0x3c) -> outputB. Each out column = rot * local column (via b31_d6c_rot4).
// ORDER/aliasing: rotB/localB read AFTER the first bundle's writes, local columns re-read per iteration, rot rows read once per
// bundle -> an output aliasing input/local is faithful. HARNESS: input+0x38/+0x3c are pool pointers (chain, word-kinds pp @ 0x38/
// 0x3c) -> 3-row rot matrices; local reaches 0x80 (probe gave 0x70 -> too small, set r0x80:f); outputs are flat 64B buffers.
void Object_RotateBodyVectorBundles_00d6c3c0(fnvg::Mem m, fnvg::gaddr local, fnvg::gaddr input, fnvg::gaddr outputA, fnvg::gaddr outputB) {
    b31_d6c_rot4(m, m.u32(input + 0x38u), local + 0x40u, outputA + 0x30u);   // localA by transformA -> outputA
    b31_d6c_rot4(m, m.u32(input + 0x3cu), local + 0x70u, outputB + 0x30u);   // localB by transformB -> outputB (rotB/localB read now)
}

// @fnv 0x00d7a350 ret=int ptrs=0x24 chain args=r0x10:f,r0x10:f  ProcessEntries(const LocalM128& p) -> SpatialSimd(sret). __thiscall (self=ecx). x87. ret 0x8.
// Walks the node list at m_24(self+0x24); for each node dist = SpatialDist4(p - node->m_pos) (squared-distance = sq.x+sq.y+sq.z).
// Keeps the FARTHEST node: if (dist > bestF) bestF = dist, bestPt = node->m_pos (initial bestF = DAT_01011d78, bestPt = p; fcompp
// jp means dist>bestF ORDERED, NaN dist -> no update). After the list, sret = SpatialDist4(p - bestPt) = {dist, sq.z, sq.z, sq.z}
// (the horizontal-sum leftover fills lanes 1-3 with sq.z). node->m_next@node+0, m_pos@node+0x10. PURE until the sret store, so p
// is cached (read once, like xmm2 held). All SSE dest-first. ret=int returns sret (16-byte, written). HARNESS: self+0x24 is a pool
// pointer (ptrs=0x24 chain) to nodes {m_next@0 (pool ptr), m_pos@0x10 (16B)}; the list terminates on a 0 m_next (10ms caps a cycle).
fnvg::gaddr ProcessEntries_00d7a350(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr sret, fnvg::gaddr p) {
    const uint32_t px=m.u32(p+0x0u), py=m.u32(p+0x4u), pz=m.u32(p+0x8u);    // *p (query, cached — xmm2 held through the loop)
    uint32_t bestF = m.u32(0x01011d78u);                                    // initial bestF = DAT (bestS.x)
    uint32_t bx=px, by=py, bz=pz;                                           // bestPt = p
    for (fnvg::gaddr node = m.u32(self + 0x24u); node != 0u; node = m.u32(node + 0x0u)) {  // m_24 head; node->m_next@0
        const uint32_t q0=m.u32(node+0x10u), q1=m.u32(node+0x14u), q2=m.u32(node+0x18u);   // node->m_pos.xyz (read once)
        const uint32_t d0=b31_sse_sub(px,q0), d1=b31_sse_sub(py,q1), d2=b31_sse_sub(pz,q2); // p - pos
        const uint32_t dist=b31_sse_add(b31_sse_mul(d2,d2), b31_sse_add(b31_sse_mul(d1,d1), b31_sse_mul(d0,d0))); // SpatialDist4
        float distF, bestFF; memcpy(&distF,&dist,4); memcpy(&bestFF,&bestF,4);
        if (distF > bestFF) { bestF = dist; bx=q0; by=q1; bz=q2; }          // farther -> update best (NaN dist -> skip)
    }
    const uint32_t D0=b31_sse_sub(px,bx), D1=b31_sse_sub(py,by), D2=b31_sse_sub(pz,bz);     // p - bestPt
    const uint32_t S2=b31_sse_mul(D2,D2);
    const uint32_t fdist=b31_sse_add(S2, b31_sse_add(b31_sse_mul(D1,D1), b31_sse_mul(D0,D0)));
    m.st<uint32_t>(sret+0x0u, fdist); m.st<uint32_t>(sret+0x4u, S2); m.st<uint32_t>(sret+0x8u, S2); m.st<uint32_t>(sret+0xcu, S2); // {dist, sq.z, sq.z, sq.z}
    return sret;
}

// @fnv 0x00da0c30 ret=x87 chain args=r0x14:pffpi  Object_ProcessEntries(TriIndexSet* self) -> float(ST0). __cdecl. x87/SSE. ret 0x0.
// (free __cdecl taking TriIndexSet* as arg0 -> NO `this`, so describe the struct as the arg: r0x14 word kinds p/f/f/p/i = verts
//  ptr@0x0, float filler@0x4/0x8, record ptr@0xc, count int@0x10. engine-port, b31.)
// Sum of signed tetra volumes / 6. self: m_00=vertices(__m128*)@0x0, m_0c=record(TriIndexRec*)@0xc, m_10=count(int)@0x10. Loop count
// times (do-while; count<=0 -> skip, signed): rec{m_00,m_04,m_08 int indices}@[0,4,8] -> a=verts[m_08], b=verts[m_04], c=verts[m_00]
// (verts[i]=base+i*16). SSE scalar triple product: first=bc*ad (shuf a 0xd2=(a2,a0,a1), b 0xc9=(b1,b2,b0)); second=bd*ac (shuf b
// 0xd2=(b2,b0,b1), a 0xc9=(a1,a2,a0)); product=(first-second)*c; value=product2 + (product1+product0) (addss hAdd). dest-first:
// first dest=bc, second dest=bd, sub dest=first, product dest=diff, adds dest=product2/product1. Lane 3 unused (not summed) -> skip.
// Accumulate in x87: sum = rf((double)value + (double)sum) (fld value; fadd sum; fstp -> float; sum0 = fldz = 0.0f). verts/rec bases
// register-held (loaded once, rec advances +0x10); PURE (no guest stores -> no aliasing). Final: rf((double)sum / DAT_01034208)
// (fdiv qword = double 6.0; fstp -> float). HARNESS (confirmed): the p word kinds make self+0x0/+0xc pool pointers (chain); record
// index words are byte/small-int so 0..7 is common, and verts is itself a pool pointer so verts[idx] lands at the SAME address both
// runs -> an out-of-range index reads other pool memory or faults on BOTH sides, never a native-only OOB. DAT_01034208 = .rdata 6.0.
float Object_ProcessEntries_00da0c30(fnvg::Mem m, fnvg::gaddr self) {
    const int32_t count0 = (int32_t)m.u32(self + 0x10u);                      // m_10 count (signed test/jle)
    float sum = 0.0f;                                                        // fldz
    if (count0 > 0) {
        const fnvg::gaddr verts = m.u32(self + 0x0u);                        // m_00 vertices base (esi, held)
        fnvg::gaddr rec = m.u32(self + 0xcu);                                // m_0c record base (edx)
        for (int32_t count = count0; count != 0; --count) {
            const uint32_t i8 = m.u32(rec + 0x8u), i4 = m.u32(rec + 0x4u), i0 = m.u32(rec + 0x0u);
            const fnvg::gaddr pa = verts + (i8 << 4), pb = verts + (i4 << 4), pc = verts + (i0 << 4);
            const uint32_t a0=m.u32(pa+0x0u), a1=m.u32(pa+0x4u), a2=m.u32(pa+0x8u);   // a = verts[m_08]
            const uint32_t b0=m.u32(pb+0x0u), b1=m.u32(pb+0x4u), b2=m.u32(pb+0x8u);   // b = verts[m_04]
            const uint32_t c0=m.u32(pc+0x0u), c1=m.u32(pc+0x4u), c2=m.u32(pc+0x8u);   // c = verts[m_00]
            const uint32_t f0=b31_sse_mul(b1,a2), f1=b31_sse_mul(b2,a0), f2=b31_sse_mul(b0,a1);  // first = bc*ad
            const uint32_t s0=b31_sse_mul(b2,a1), s1=b31_sse_mul(b0,a2), s2=b31_sse_mul(b1,a0);  // second = bd*ac
            const uint32_t d0=b31_sse_sub(f0,s0), d1=b31_sse_sub(f1,s1), d2=b31_sse_sub(f2,s2);  // first - second
            const uint32_t p0=b31_sse_mul(d0,c0), p1=b31_sse_mul(d1,c1), p2=b31_sse_mul(d2,c2);  // * c
            const uint32_t val = b31_sse_add(p2, b31_sse_add(p1, p0));       // product2 + (product1 + product0)
            float valueF; memcpy(&valueF, &val, 4);
            sum = fnvg::rf((double)valueF + (double)sum);                    // fld value; fadd sum; fstp sum
            rec += 0x10u;                                                    // ++record
        }
    }
    return fnvg::rf((double)sum / m.f64(0x01034208u));                       // fld sum; fdiv qword 6.0; fstp -> ST0
}

// @fnv 0x00e2baf0 ret=int args=r0x70:f,r0x10:f,r0x10:f,r0x10:f,r0x10:f,r0x10:f,r0x10:f,r0x10:f,r0x10:f,i  hkVector4_UpdateState(RayQuerySet& sret, const hkVector4& p0..p7, int mask) -> sret. __cdecl + sret. SSE. ret 0x0.
// Pure SoA transpose (movaps/shufps only -> RAW bit copy, NO NaN quieting, lane 3/w unused). The 8 vector args alternate: EVEN
// p0,p2,p4,p6 transpose into rows [0x00]=x, [0x10]=y, [0x20]=z; ODD p1,p3,p5,p7 into [0x30]=x, [0x40]=y, [0x50]=z. Each row lane =
// {pA.comp, pB.comp, pC.comp, pD.comp}. sret[0x60] = mask (int copy). The exe reads ALL 8 input pointers into regs BEFORE the first
// sret store (00e2bb98), so read-all-then-write is exact even if sret aliases an input. HARNESS: sret is the 112-byte (0x70) hidden
// first arg (ret=int returns it); p0..p7 are 8 separate 16-byte float regions passed by pointer (r0x10:f); mask is the trailing int.
fnvg::gaddr hkVector4_UpdateState_00e2baf0(fnvg::Mem m, fnvg::gaddr sret,
        fnvg::gaddr p0, fnvg::gaddr p1, fnvg::gaddr p2, fnvg::gaddr p3,
        fnvg::gaddr p4, fnvg::gaddr p5, fnvg::gaddr p6, fnvg::gaddr p7, uint32_t mask) {
    // read all inputs first (lanes 0,1,2 = x,y,z; w unused) — matches the exe's load-all-then-store order
    const uint32_t a0=m.u32(p0+0x0u),a1=m.u32(p0+0x4u),a2=m.u32(p0+0x8u);   // p0
    const uint32_t b0=m.u32(p1+0x0u),b1=m.u32(p1+0x4u),b2=m.u32(p1+0x8u);   // p1
    const uint32_t c0=m.u32(p2+0x0u),c1=m.u32(p2+0x4u),c2=m.u32(p2+0x8u);   // p2
    const uint32_t d0=m.u32(p3+0x0u),d1=m.u32(p3+0x4u),d2=m.u32(p3+0x8u);   // p3
    const uint32_t e0=m.u32(p4+0x0u),e1=m.u32(p4+0x4u),e2=m.u32(p4+0x8u);   // p4
    const uint32_t f0=m.u32(p5+0x0u),f1=m.u32(p5+0x4u),f2=m.u32(p5+0x8u);   // p5
    const uint32_t g0=m.u32(p6+0x0u),g1=m.u32(p6+0x4u),g2=m.u32(p6+0x8u);   // p6
    const uint32_t h0=m.u32(p7+0x0u),h1=m.u32(p7+0x4u),h2=m.u32(p7+0x8u);   // p7
    // bundle A (even): rows x/y/z = {p0,p2,p4,p6}.comp
    m.st<uint32_t>(sret+0x00u,a0); m.st<uint32_t>(sret+0x04u,c0); m.st<uint32_t>(sret+0x08u,e0); m.st<uint32_t>(sret+0x0cu,g0);
    m.st<uint32_t>(sret+0x10u,a1); m.st<uint32_t>(sret+0x14u,c1); m.st<uint32_t>(sret+0x18u,e1); m.st<uint32_t>(sret+0x1cu,g1);
    m.st<uint32_t>(sret+0x20u,a2); m.st<uint32_t>(sret+0x24u,c2); m.st<uint32_t>(sret+0x28u,e2); m.st<uint32_t>(sret+0x2cu,g2);
    // bundle B (odd): rows x/y/z = {p1,p3,p5,p7}.comp
    m.st<uint32_t>(sret+0x30u,b0); m.st<uint32_t>(sret+0x34u,d0); m.st<uint32_t>(sret+0x38u,f0); m.st<uint32_t>(sret+0x3cu,h0);
    m.st<uint32_t>(sret+0x40u,b1); m.st<uint32_t>(sret+0x44u,d1); m.st<uint32_t>(sret+0x48u,f1); m.st<uint32_t>(sret+0x4cu,h1);
    m.st<uint32_t>(sret+0x50u,b2); m.st<uint32_t>(sret+0x54u,d2); m.st<uint32_t>(sret+0x58u,f2); m.st<uint32_t>(sret+0x5cu,h2);
    m.st<uint32_t>(sret+0x60u, mask);                                        // [eax+0x60] = edx (mask int)
    return sret;
}

// @fnv 0x00c75910 ptrs=0x4c,0x2a4 chain  C75910Water::UpdateShaderParams() -> void. __thiscall (self=ecx). x87. ret 0x0.
// Two-level chain: settings = this->m_pkSource(self+0x2a4)->m_pkSettings(+0x18); pkParams = *this->m_ppkParams(self+0x4c). If
// settings==0 -> return (no stores). NEVER-CACHE: the exe RE-READS the full m_pkSource->m_pkSettings chain before stores 2..5
// (store1 uses the ENTRY settings), but reads pkParams ONCE (held in eax) -> I cache pk, re-walk settings each time; width+height
// share one m_pkSource read (00c7595f) but each re-read [+0x18] (store-in-between faithful). 3 float stores: pk->f0c = rf(settings
// ->f10 * 0.3[0x10290d0]); pk->f10 = rf(settings->f0c * 0.1[0x101ffa0]); pk->f1c = rf(settings->f18 * 0.0[0x1012060]) (fld/fmul
// qword/fstp -> double mul, narrow+quiet). 2 reflect dims: this->u29c = trunc((double)(uint32)settings->u38 * 0.25[0x10290b0]);
// this->u298 = trunc((uint32)settings->u3c * 0.25) (fild signed + conditional +2^32 = unsigned, then fistp qword truncate; low32;
// uint*0.25 always >=0 & < 2^31 -> no overflow). HARNESS: self+0x4c (m_ppkParams, double-deref) and self+0x2a4 (m_pkSource) are
// pool pointers (ptrs=0x4c,0x2a4 chain); the chain must also give m_pkSource+0x18 a non-null settings pointer and *m_ppkParams a
// valid pkParams pool, else the body is dead (null settings) or both sides SEGV (null pkParams). Confirm the 2-level chain reaches
// settings{f0c,f10,f18,u38,u3c} and pkParams{+0xc,+0x10,+0x1c}.
void UpdateShaderParams_00c75910(fnvg::Mem m, fnvg::gaddr self) {
    const fnvg::gaddr se0 = m.u32(m.u32(self + 0x2a4u) + 0x18u);            // entry settings (null check + store1)
    if (se0 == 0u) return;                                                 // test edx; je 0xc759ec
    const fnvg::gaddr pk = m.u32(m.u32(self + 0x4cu));                      // *m_ppkParams (read ONCE, held in eax)
    m.st<float>(pk + 0xcu,  rf((double)m.f32(se0 + 0x10u) * m.f64(0x010290d0u)));   // uses ENTRY settings; * 0.3
    { const fnvg::gaddr se = m.u32(m.u32(self + 0x2a4u) + 0x18u);           // re-walk chain
      m.st<float>(pk + 0x10u, rf((double)m.f32(se + 0xcu)  * m.f64(0x0101ffa0u))); } // * 0.1
    { const fnvg::gaddr se = m.u32(m.u32(self + 0x2a4u) + 0x18u);           // re-walk chain
      m.st<float>(pk + 0x1cu, rf((double)m.f32(se + 0x18u) * m.f64(0x01012060u))); } // * 0.0
    const fnvg::gaddr ms = m.u32(self + 0x2a4u);                            // m_pkSource (held for width+height)
    { const fnvg::gaddr se = m.u32(ms + 0x18u);                             // settings for width (re-read)
      m.st<uint32_t>(self + 0x29cu, (uint32_t)b31_ftol((double)m.u32(se + 0x38u) * m.f64(0x010290b0u))); } // trunc(u38 * 0.25)
    { const fnvg::gaddr se = m.u32(ms + 0x18u);                             // settings for height (re-read, same ms)
      m.st<uint32_t>(self + 0x298u, (uint32_t)b31_ftol((double)m.u32(se + 0x3cu) * m.f64(0x010290b0u))); } // trunc(u3c * 0.25)
}

// @fnv 0x00c759f0 size=0x2a8 ptrs=0x4c,0x2a4 floats=0x290 chain  bhkRagdollController::ResetDriveGains() -> void. __thiscall (self=ecx). x87. ret 0x0.
// Near-identical sibling of 0x00c75910 BUT the 3 vector stores are PURE x87 fld/fstp PASSTHROUGHS (no fmul constant) + one extra
// passthrough to this+0x290; the 2 reflect dims (*0.25) are the same. No i686 layout -> shell (size=0x2a8 = the sibling's 680-byte
// class). settings = this->m_pkSource(self+0x2a4)->m_pkSettings(+0x18); pkParams = *this->m_ppkParams(self+0x4c). settings==0 ->
// return. NEVER-CACHE: re-walk m_pkSource->m_pkSettings before stores 2..6 (store1 uses ENTRY settings); pkParams read ONCE; the
// m_pkSource read at store4 (this+0x290) is HELD for store4+width+height, SE re-read for each. PASSTHROUGH QUIETS sNaN (fld/fstp)
// -> store rf((double)pick): pk+0xc=settings->f10, pk+0x10=settings->f0c, pk+0x1c=settings->f18, this+0x290=settings->f4. Reflect:
// this+0x29c=trunc((uint32)settings->u38 * 0.25[0x10290b0]); this+0x298=trunc((uint32)settings->u3c * 0.25). HARNESS: shell this
// (size=0x2a8); ptrs=0x4c,0x2a4 + chain (2-level: m_pkSource+0x18 -> settings non-null, *m_ppkParams -> pkParams). floats=0x290 is
// the only this-level float field. Pool float fields (settings{f4,f0c,f10,f18}, pkParams{+0xc,+0x10,+0x1c}) are chain-shaped — the
// comparison is bit-exact either way (both sides do the same rf passthrough), but float typing exercises the sNaN cases.
void ResetDriveGains_00c759f0(fnvg::Mem m, fnvg::gaddr self) {
    const fnvg::gaddr se0 = m.u32(m.u32(self + 0x2a4u) + 0x18u);            // entry settings (null check + store1)
    if (se0 == 0u) return;                                                 // test edx; je 0xc75ac6
    const fnvg::gaddr pk = m.u32(m.u32(self + 0x4cu));                      // *m_ppkParams (read ONCE, held in eax)
    m.st<float>(pk + 0xcu,  rf((double)m.f32(se0 + 0x10u)));                // entry settings; passthrough
    { const fnvg::gaddr se = m.u32(m.u32(self + 0x2a4u) + 0x18u);           // re-walk chain
      m.st<float>(pk + 0x10u, rf((double)m.f32(se + 0xcu))); }              // passthrough
    { const fnvg::gaddr se = m.u32(m.u32(self + 0x2a4u) + 0x18u);           // re-walk chain
      m.st<float>(pk + 0x1cu, rf((double)m.f32(se + 0x18u))); }             // passthrough
    const fnvg::gaddr ms = m.u32(self + 0x2a4u);                            // m_pkSource (held for store4+width+height)
    { const fnvg::gaddr se = m.u32(ms + 0x18u);                             // SE for store4
      m.st<float>(self + 0x290u, rf((double)m.f32(se + 0x4u))); }           // this+0x290 = settings->f4 passthrough
    { const fnvg::gaddr se = m.u32(ms + 0x18u);                             // SE for width (re-read)
      m.st<uint32_t>(self + 0x29cu, (uint32_t)b31_ftol((double)m.u32(se + 0x38u) * m.f64(0x010290b0u))); } // trunc(u38 * 0.25)
    { const fnvg::gaddr se = m.u32(ms + 0x18u);                             // SE for height (re-read, same ms)
      m.st<uint32_t>(self + 0x298u, (uint32_t)b31_ftol((double)m.u32(se + 0x3cu) * m.f64(0x010290b0u))); } // trunc(u3c * 0.25)
}

// @fnv 0x00de9590 args=r0x80:f  Hkgeometryprocessing_GetCubeBoundsFromLargestExtent(CubeBox* box) -> void. __cdecl. SSE/x87. ret 0x0.
// box: lower@0x0, upper@0x10 (each a 16B vector). Recompute as a cube around the center sized by the LARGEST extent axis. All read
// first (into regs) then written -> read-all-then-write (output overwrites box[0]/box[0x10]). diff=U-L (dest U), sum=L+U (dest L);
// extent=diff*C1[0x10c71d0] (signed), center=sum*C1. abs = C2[0x1017d10] & extent (andps, bitwise). idx = argmax(|ex.x|,|ex.y|,
// |ex.z|) via fcom chain: first ay>ax? -> then az>ay?2:1 ; else az>ax?2:0 (ordered '>'; NaN-unordered keeps the running max's axis,
// matching test ah,0x41 jne/je). size = SIGNED extent[idx] through an x87 fld/fstp -> QUIETS sNaN (rf). vRadius = {size,size,size,
// DAT_01011d78[w]} (triple-unpcklps collapses to exactly this). lower = center - vRadius (dest center); upper = center + vRadius
// (dest center); w lane uses DAT not size. HARNESS: box is a flat 128B float region by pointer (r0x80:f, compared in place); no
// pointer chase. Mutation coverage wants extents where each of the 3 axes is largest (incl. ties/NaN) to kill the compare mutants.
void GetCubeBoundsFromLargestExtent_00de9590(fnvg::Mem m, fnvg::gaddr box) {
    const uint32_t l0=m.u32(box+0x0u), l1=m.u32(box+0x4u), l2=m.u32(box+0x8u), l3=m.u32(box+0xcu);    // lower L
    const uint32_t u0=m.u32(box+0x10u),u1=m.u32(box+0x14u),u2=m.u32(box+0x18u),u3=m.u32(box+0x1cu);   // upper U
    const uint32_t c0=m.u32(0x010c71d0u),c1=m.u32(0x010c71d4u),c2=m.u32(0x010c71d8u),c3=m.u32(0x010c71dcu); // C1 (*0.5)
    const uint32_t m0=m.u32(0x01017d10u),m1=m.u32(0x01017d14u),m2=m.u32(0x01017d18u);                 // C2 abs mask x,y,z
    const uint32_t D = m.u32(0x01011d78u);                                                            // vRadius.w const
    const uint32_t ex0=b31_sse_mul(b31_sse_sub(u0,l0),c0), ex1=b31_sse_mul(b31_sse_sub(u1,l1),c1),    // extent = (U-L)*C1
                   ex2=b31_sse_mul(b31_sse_sub(u2,l2),c2), ex3=b31_sse_mul(b31_sse_sub(u3,l3),c3);
    const uint32_t cn0=b31_sse_mul(b31_sse_add(l0,u0),c0), cn1=b31_sse_mul(b31_sse_add(l1,u1),c1),    // center = (L+U)*C1
                   cn2=b31_sse_mul(b31_sse_add(l2,u2),c2), cn3=b31_sse_mul(b31_sse_add(l3,u3),c3);
    float ax,ay,az; { uint32_t t;                                                                     // abs = C2 & extent
        t=m0&ex0; memcpy(&ax,&t,4); t=m1&ex1; memcpy(&ay,&t,4); t=m2&ex2; memcpy(&az,&t,4); }
    uint32_t idx;                                                                                      // longest-axis argmax (fcom)
    if (ay > ax) idx = (az > ay) ? 2u : 1u;
    else         idx = (az > ax) ? 2u : 0u;
    const uint32_t sizeBits = (idx==0u)?ex0:(idx==1u)?ex1:ex2;                                         // SIGNED extent[idx]
    float sizeF; memcpy(&sizeF,&sizeBits,4);
    const float sizeQ = rf((double)sizeF);                                                            // fld/fstp passthrough quiets sNaN
    uint32_t sz; memcpy(&sz,&sizeQ,4);
    m.st<uint32_t>(box+0x0u,  b31_sse_sub(cn0, sz)); m.st<uint32_t>(box+0x4u,  b31_sse_sub(cn1, sz));  // lower = center - vRadius
    m.st<uint32_t>(box+0x8u,  b31_sse_sub(cn2, sz)); m.st<uint32_t>(box+0xcu,  b31_sse_sub(cn3, D));
    m.st<uint32_t>(box+0x10u, b31_sse_add(cn0, sz)); m.st<uint32_t>(box+0x14u, b31_sse_add(cn1, sz));  // upper = center + vRadius
    m.st<uint32_t>(box+0x18u, b31_sse_add(cn2, sz)); m.st<uint32_t>(box+0x1cu, b31_sse_add(cn3, D));
    (void)ex3;                                                                                         // ex.w computed by the exe, unused for size
}

}  // namespace fnvg::hand
