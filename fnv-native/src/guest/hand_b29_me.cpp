// Guest-layout hand-port batch 29 (Claude's set) — x86-EXACT (option B): SSE dest-first NaN + 0xffc00000 default; x87
// larger-significand NaN (tie->dest) + 0xfff8...; minps/maxps keep the SOURCE operand on any NaN; an x87 fld/fstp
// passthrough quiets an sNaN (store rf((double)pick)); dead/masked lanes zero-init + lane loops unrolled (mutation gate);
// never-cache; noself for a __cdecl decomp-method; ret=u8 for plain bool, explicit sret form for hkBool with args=.
// Ground truth = lifted + symx87 in guest_hand_batch29.md. g++ 14.2 x86-64 -O2 -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>
#include <string.h>

namespace fnvg::hand {

using fnvg::rf;

struct V16b29 { uint32_t w[4]; };

// x87 x86-exact binary op (larger significand of two NaNs, tie -> dest/left; one NaN -> it; invalid -> 0xfff8...).
static inline bool   b29_dnan(double d){ uint64_t u; memcpy(&u,&d,8); return (u & 0x7fffffffffffffffull) > 0x7ff0000000000000ull; }
static inline double b29_x87pick(double a, double b){
    uint64_t ba, bv; memcpy(&ba,&a,8); memcpy(&bv,&b,8);
    const bool na = b29_dnan(a), nb = b29_dnan(b);
    uint64_t w = (na && nb) ? (((bv & 0x000fffffffffffffull) > (ba & 0x000fffffffffffffull)) ? bv : ba)
                            : (na ? ba : bv);
    w |= 0x0008000000000000ull;
    double r; memcpy(&r,&w,8); return r;
}
static inline double b29_x87fix(double r){ if (b29_dnan(r)){ uint64_t w=0xfff8000000000000ull; double d; memcpy(&d,&w,8); return d; } return r; }
static inline double b29_x87mul(double a, double b){ return (b29_dnan(a)||b29_dnan(b)) ? b29_x87pick(a,b) : b29_x87fix(a*b); }
static inline double b29_x87add(double a, double b){ return (b29_dnan(a)||b29_dnan(b)) ? b29_x87pick(a,b) : b29_x87fix(a+b); }
static inline double b29_x87sub(double a, double b){ return (b29_dnan(a)||b29_dnan(b)) ? b29_x87pick(a,b) : b29_x87fix(a-b); }
static inline double b29_x87div(double a, double b){ return (b29_dnan(a)||b29_dnan(b)) ? b29_x87pick(a,b) : b29_x87fix(a/b); }
// __ftol2 (float->int cast, round-toward-zero CW): truncate to int64; NaN/out-of-int64-range -> 0x8000000000000000; low 32 = eax.
static inline int32_t b29_ftol(double x){
    if (!(x >= -9223372036854775808.0 && x < 9223372036854775808.0)) return 0;
    return (int32_t)(int64_t)x;
}

// SSE lane op, x86-exact (dest(first) NaN quieted, else src NaN quieted, else op; invalid -> 0xffc00000). op 0=add,1=sub,2=mul.
static inline bool     b29_fnan(float f){ uint32_t u; memcpy(&u,&f,4); return (u & 0x7fffffffu) > 0x7f800000u; }
static inline uint32_t b29_sse(uint32_t da, uint32_t sb, int op){
    float a, b; memcpy(&a,&da,4); memcpy(&b,&sb,4);
    if (b29_fnan(a)) return da | 0x00400000u;
    if (b29_fnan(b)) return sb | 0x00400000u;
    const float r = (op == 0) ? (a + b) : (op == 1) ? (a - b) : (op == 2) ? (a * b) : (a / b);  // op 3 = div
    if (b29_fnan(r)) return 0xffc00000u;
    uint32_t rb; memcpy(&rb,&r,4); return rb;
}
static inline uint32_t b29_sse_add(uint32_t a, uint32_t b){ return b29_sse(a,b,0); }
static inline uint32_t b29_sse_sub(uint32_t a, uint32_t b){ return b29_sse(a,b,1); }
static inline uint32_t b29_sse_mul(uint32_t a, uint32_t b){ return b29_sse(a,b,2); }
static inline uint32_t b29_sse_div(uint32_t a, uint32_t b){ return b29_sse(a,b,3); }  // divss (0/0 -> 0xffc00000, x/0 -> inf)
// MINPS/MAXPS: dst,src -> (dst<src)?dst:src / (dst>src)?dst:src; a NaN in either OR a ±0 tie -> src wins (hardware).
static inline uint32_t b29_minps(uint32_t dst, uint32_t src){ float a,b; memcpy(&a,&dst,4); memcpy(&b,&src,4); return (a < b) ? dst : src; }
static inline uint32_t b29_maxps(uint32_t dst, uint32_t src){ float a,b; memcpy(&a,&dst,4); memcpy(&b,&src,4); return (a > b) ? dst : src; }
// RSQRTPS/RSQRTSS modeled as EXACT 1.0f/sqrtf(x) per lane; NaN -> quieted input; negative -> 0xffc00000; +0 -> +inf.
static inline uint32_t b29_rsqrt(uint32_t xb){ float x; memcpy(&x,&xb,4); const float r = 1.0f / sqrtf(x); uint32_t rb; memcpy(&rb,&r,4); return rb; }
// sign of cmpltps(x,0) lane: true if the float stored in `bits` is < 0.0 (NaN -> false, faithful ordered compare).
static inline bool b29_ltz(uint32_t bits){ float f; memcpy(&f, &bits, 4); return f < 0.0f; }
// Model x87 fld/fstp sNaN-quieting for a PASSTHROUGH store on `bits`: set the quiet bit on an sNaN (exp all-1s, mantissa!=0,
// quiet bit clear). Needed because g++ -O2 ELIDES a pure `rf((double)floatval)` round-trip AND folds `(float)fabs((double)x)`
// to `fabsf(x)` (neither quiets), so rf cannot be relied on to quiet a passthrough value — quiet explicitly on the stored bits.
static inline uint32_t b29_qnan_store(uint32_t bits){ if ((bits & 0x7f800000u) == 0x7f800000u && (bits & 0x007fffffu) != 0u) bits |= 0x00400000u; return bits; }

// @fnv 0x00a1c1f0 args=r0x80:f,i  ConstructElements(elem* apFirstAddr, unsigned aiCount) -> void. __thiscall (self=ecx, unused). x87. ret 0x8.
// Placement-new loop (BSSimpleArray::_ConstructItems). For i in [0,aiCount): addr = apFirstAddr + i*0x20 (element stride 32);
// if (addr != 0) the ctor zeroes 4 floats at addr+0x10/0x14/0x18/0x1c (fldz/fstp — only the second 16 bytes; +0x0..0xf are
// left untouched). The saved `this` and the `item` local are dead. The addr!=0 test is the standard placement-new guard.
// FLAG: aiCount unbounded — harness must keep apFirstAddr + aiCount*0x20 in the region (OOB -> same address both sides).
void ConstructElements_00a1c1f0(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr apFirstAddr, uint32_t aiCount) {
    (void)self;
    for (uint32_t i = 0; i < aiCount; ++i) {                 // cmp i,aiCount; jae exit (unsigned)
        const fnvg::gaddr addr = apFirstAddr + i * 0x20u;    // &apFirstAddr[i] (shl i,5 + apFirstAddr)
        if (addr != 0u) {                                    // placement-new null check (je skip)
            m.st<float>(addr + 0x10u, 0.0f);                 // ctor zeroes 4 floats (fldz/fstp)
            m.st<float>(addr + 0x14u, 0.0f);
            m.st<float>(addr + 0x18u, 0.0f);
            m.st<float>(addr + 0x1cu, 0.0f);
        }
    }
}

// @fnv 0x00a6fb90 size=0xec args=f,i  NiCamera_AdjustAspectRatio(float scale, unsigned char flag) -> void. __thiscall (self=ecx). x87. ret 0x8.
// Fields: left@0xdc, right@0xe0, top@0xe4, bottom@0xe8. DAT_01011588 = 0.5 (double qword). flag!=0 (je on byte): adjust
// top/bottom with d = right-left divided by scale; flag==0: adjust right/left with d = top-bottom multiplied by scale.
//   d = rf(a - b); tc = rf((d {/|*} scale) * 0.5); fSum = rf(0.5 * (p + q)); hi = rf(fSum + tc); lo = rf(fSum - tc).
// Per-op rounding: d is rf'd (stored to a float temp), then the quotient/product and the partial sum (p+q) stay in DOUBLE —
// only tc, fSum, and the two results round. Operand order (for x87 NaN): d = sub(a,b); 0.5*(p+q) has 0.5 as dest; fSum±tc
// has fSum as dest. All reads happen before the writes (fSum reads the fields it overwrites). All arith via b29_x87*.
void NiCamera_AdjustAspectRatio_00a6fb90(fnvg::Mem m, fnvg::gaddr self, float scale, uint8_t flag) {
    const double c = m.f64(0x01011588u);                                      // 0.5
    if (flag != 0) {
        const float d    = rf(b29_x87sub((double)m.f32(self + 0xe0u), (double)m.f32(self + 0xdcu)));   // right - left
        const float tc   = rf(b29_x87mul(b29_x87div((double)d, (double)scale), c));                    // (d/scale) * 0.5
        const float fSum = rf(b29_x87mul(c, b29_x87add((double)m.f32(self + 0xe8u), (double)m.f32(self + 0xe4u)))); // 0.5*(bottom+top)
        m.st<float>(self + 0xe4u, rf(b29_x87add((double)fSum, (double)tc)));   // top    = fSum + tc
        m.st<float>(self + 0xe8u, rf(b29_x87sub((double)fSum, (double)tc)));   // bottom = fSum - tc
    } else {
        const float d    = rf(b29_x87sub((double)m.f32(self + 0xe4u), (double)m.f32(self + 0xe8u)));   // top - bottom
        const float tc   = rf(b29_x87mul(b29_x87mul((double)d, (double)scale), c));                    // (d*scale) * 0.5
        const float fSum = rf(b29_x87mul(c, b29_x87add((double)m.f32(self + 0xe0u), (double)m.f32(self + 0xdcu)))); // 0.5*(right+left)
        m.st<float>(self + 0xe0u, rf(b29_x87add((double)fSum, (double)tc)));   // right = fSum + tc
        m.st<float>(self + 0xdcu, rf(b29_x87sub((double)fSum, (double)tc)));   // left  = fSum - tc
    }
}

// @fnv 0x00b12810 size=0xc ret=int args=r0xc:f,r0xc:f  NiPoint3::Cross(NiPoint3* sret, const NiPoint3& pt) -> gaddr(sret). __thiscall (self=ecx). x87. ret 0x8.
// Cross product this x pt, returned via the hidden sret pointer (explicit first arg, since args= is given; eax = sret).
// this = {x@0,y@4,z@8}, pt likewise. Products stay in x87 DOUBLE; only each component's subtraction rounds (rf):
//   c0 = rf(pt.z*this.y - pt.y*this.z)  (= this.y*pt.z - this.z*pt.y); c1 = rf(pt.x*this.z - pt.z*this.x);
//   c2 = rf(pt.y*this.x - pt.x*this.y). Operand order from the lifted (dest = the first-listed product; fsubrp = t_b - t_a).
// sret[0..2] = c0,c1,c2 (3 floats). All arith via b29_x87*.
fnvg::gaddr NiPoint3_Cross_00b12810(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr sret, fnvg::gaddr pt) {
    const double tx = (double)m.f32(self + 0x0u), ty = (double)m.f32(self + 0x4u), tz = (double)m.f32(self + 0x8u);
    const double px = (double)m.f32(pt + 0x0u),   py = (double)m.f32(pt + 0x4u),   pz = (double)m.f32(pt + 0x8u);
    const float c0 = rf(b29_x87sub(b29_x87mul(pz, ty), b29_x87mul(py, tz)));   // this.y*pt.z - this.z*pt.y
    const float c1 = rf(b29_x87sub(b29_x87mul(px, tz), b29_x87mul(pz, tx)));   // this.z*pt.x - this.x*pt.z
    const float c2 = rf(b29_x87sub(b29_x87mul(py, tx), b29_x87mul(px, ty)));   // this.x*pt.y - this.y*pt.x
    m.st<float>(sret + 0x0u, c0);
    m.st<float>(sret + 0x4u, c1);
    m.st<float>(sret + 0x8u, c2);
    return sret;
}

// @fnv 0x00cec7f0 args=r0x40:f,i,r0x40:f,r0x40:f  ComputePointsAabbCenterAndExtent(M128* apPoints, int aiCount, M128* apCenter, M128* apExtent) -> void. __cdecl (free fn, no self). sse. ret 0x0.
// AABB of count 16-byte points, then a center = lerp(min,max,t) and extent = max-min.
//   kMin = broadcast(DAT_0104da48)  (FLT_MAX); kMax[lane] = DAT_010c44d0[lane] ^ bits(kMin) (= -FLT_MAX via sign mask).
//   *apCenter = *apExtent = 0 (unconditionally, up front). Fold: for i in [0,count): kMin=minps(point,kMin); kMax=maxps(point,kMax)
//   — minps/maxps dst=point src=kMin/kMax, so on NaN/tie the SOURCE (the running accumulator) wins (b29_minps/maxps).
//   if (count != 0): t=broadcast(DAT_01016248); oneMinusT[lane]=sub(DAT_010ec7f0[lane], t);
//     center[lane] = add( mul(oneMinusT, kMin), mul(t, kMax) )  [addps dst=oneMinusT*kMin, src=t*kMax];
//     extent[lane] = sub(kMax, kMin). All SSE arith via b29_sse_* (dest-first NaN). count is SIGNED: negative -> loop skipped
//     (0<neg false) but count!=0 TRUE, so center/extent computed from the FLT_MAX/-FLT_MAX inits (faithful to the exe).
// Lanes unrolled (no loop-bound/index constant to mutate); every lane live (no masked lane).
void ComputePointsAabbCenterAndExtent_00cec7f0(fnvg::Mem m, fnvg::gaddr apPoints, int32_t aiCount,
                                               fnvg::gaddr apCenter, fnvg::gaddr apExtent) {
    const uint32_t minBits = m.u32(0x0104da48u);                 // movss xmm2,[0x104da48]; shufps 0 -> broadcast
    V16b29 kMin = { minBits, minBits, minBits, minBits };
    V16b29 kMax;                                                 // DAT_010c44d0 (16B) xorps broadcast(minBits)
    kMax.w[0] = m.u32(0x010c44d0u + 0x0u) ^ minBits;
    kMax.w[1] = m.u32(0x010c44d0u + 0x4u) ^ minBits;
    kMax.w[2] = m.u32(0x010c44d0u + 0x8u) ^ minBits;
    kMax.w[3] = m.u32(0x010c44d0u + 0xcu) ^ minBits;

    m.st<float>(apCenter + 0x0u, 0.0f); m.st<float>(apCenter + 0x4u, 0.0f);   // *apCenter = 0 (movaps xmm0=0)
    m.st<float>(apCenter + 0x8u, 0.0f); m.st<float>(apCenter + 0xcu, 0.0f);
    m.st<float>(apExtent + 0x0u, 0.0f); m.st<float>(apExtent + 0x4u, 0.0f);   // *apExtent = 0
    m.st<float>(apExtent + 0x8u, 0.0f); m.st<float>(apExtent + 0xcu, 0.0f);

    for (int32_t i = 0; i < aiCount; ++i) {                     // jle skips: only positive counts fold
        const fnvg::gaddr p = apPoints + (fnvg::gaddr)i * 0x10u;
        const uint32_t p0 = m.u32(p + 0x0u), p1 = m.u32(p + 0x4u), p2 = m.u32(p + 0x8u), p3 = m.u32(p + 0xcu);
        kMax.w[0] = b29_maxps(p0, kMax.w[0]);  kMin.w[0] = b29_minps(p0, kMin.w[0]);   // dst=point, src=accumulator
        kMax.w[1] = b29_maxps(p1, kMax.w[1]);  kMin.w[1] = b29_minps(p1, kMin.w[1]);
        kMax.w[2] = b29_maxps(p2, kMax.w[2]);  kMin.w[2] = b29_minps(p2, kMin.w[2]);
        kMax.w[3] = b29_maxps(p3, kMax.w[3]);  kMin.w[3] = b29_minps(p3, kMin.w[3]);
    }

    if (aiCount != 0) {                                         // test edx,edx; je -> runs for nonzero (incl. negative)
        const uint32_t tBits = m.u32(0x01016248u);             // broadcast(DAT_01016248) = t
        uint32_t omt[4], d0[4], ctr[4], ext[4];
        d0[0] = m.u32(0x010ec7f0u + 0x0u); d0[1] = m.u32(0x010ec7f0u + 0x4u);
        d0[2] = m.u32(0x010ec7f0u + 0x8u); d0[3] = m.u32(0x010ec7f0u + 0xcu);
        omt[0] = b29_sse_sub(d0[0], tBits); omt[1] = b29_sse_sub(d0[1], tBits);   // oneMinusT = DAT_010ec7f0 - t
        omt[2] = b29_sse_sub(d0[2], tBits); omt[3] = b29_sse_sub(d0[3], tBits);
        ctr[0] = b29_sse_add(b29_sse_mul(omt[0], kMin.w[0]), b29_sse_mul(tBits, kMax.w[0]));  // (1-t)*min + t*max
        ctr[1] = b29_sse_add(b29_sse_mul(omt[1], kMin.w[1]), b29_sse_mul(tBits, kMax.w[1]));
        ctr[2] = b29_sse_add(b29_sse_mul(omt[2], kMin.w[2]), b29_sse_mul(tBits, kMax.w[2]));
        ctr[3] = b29_sse_add(b29_sse_mul(omt[3], kMin.w[3]), b29_sse_mul(tBits, kMax.w[3]));
        ext[0] = b29_sse_sub(kMax.w[0], kMin.w[0]);  ext[1] = b29_sse_sub(kMax.w[1], kMin.w[1]);  // max - min
        ext[2] = b29_sse_sub(kMax.w[2], kMin.w[2]);  ext[3] = b29_sse_sub(kMax.w[3], kMin.w[3]);
        m.st<uint32_t>(apCenter + 0x0u, ctr[0]); m.st<uint32_t>(apCenter + 0x4u, ctr[1]);
        m.st<uint32_t>(apCenter + 0x8u, ctr[2]); m.st<uint32_t>(apCenter + 0xcu, ctr[3]);
        m.st<uint32_t>(apExtent + 0x0u, ext[0]); m.st<uint32_t>(apExtent + 0x4u, ext[1]);
        m.st<uint32_t>(apExtent + 0x8u, ext[2]); m.st<uint32_t>(apExtent + 0xcu, ext[3]);
    }
}

// @fnv 0x00db0dc0 regs=stack,stack,stack,eax,edx args=r0x40:f,l,l,r0x40:f,r0x10:i  Object_UpdateFields(float* pFirst, lane idxFirst, lane idxSecond, float* pSecond(eax), u8* pOut(edx)) -> void. __cdecl+custom regs. x87/SSE. ret 0x0.
// idx args use the `l` kind (lane index 0..3) — the exe's precondition; outside that range the exe corrupts its own frame (unmatchable), confirmed by engine-port.
// CUSTOM ABI (lifted is ground truth; the decomp signature is the low-confidence guess with the WRONG order):
//   pSecond arrives in EAX, pOut in EDX; pFirst=[ebp+8], idxFirst=[ebp+c], idxSecond=[ebp+10].
// Copies *pFirst (4 raw dwords) to a first block F and *pSecond to a second block S (ADJACENT on the stack: F at esp+0x10,
// S at esp+0x20, so a combined b[8] with F=b[0..3], S=b[4..7]). Writes 1.0f into F[idxFirst] (fst) then S[idxSecond] (fstp).
// ORDER MATTERS: the exe snapshots the first block (movaps) BEFORE the second write, so maskFirst must be computed from the
// first block's state AFTER the first write but BEFORE the second (overlap only when idxSecond in [-4,-1]).
//   maskFirst  = movmskps(cmpltps(F,0))  = sum over i: (F[i] < 0) ? (1<<i) : 0   (NaN -> 0, faithful IEEE ordered <)
//   maskSecond = movmskps(cmpltps(S,0))  (S read AFTER both writes)
//   pOut[0] = (u8)((u8)((u8)(maskFirst | 0xf8) << 4) | (u8)idxFirst)          (or cl,0xf8; shl cl,4; or cl,al)
//   pOut[1] = (u8)((u8)(((u8)(~maskSecond) & 7) << 4) + (u8)idxSecond)        (not al; and al,7; shl al,4; add al,bl)
// Raw-dword copy (integer moves in the exe) keeps exact bits — NO sNaN quieting; compare via reinterpret, not an fp load.
// NOTE to oracle: idxFirst/idxSecond are LANE indices; harness must feed them in [0,3] (not gen_int's full range), else b[]
// overflows. Index arith base: F[idxFirst]=b[idxFirst], S[idxSecond]=b[4+idxSecond] (matches the adjacent esp+0x10/+0x20).
// (b29_ltz is defined with the shared helpers above so this entry is the FIRST function after the @fnv block.)
void Object_UpdateFields_00db0dc0(fnvg::Mem m, fnvg::gaddr pFirst, int32_t idxFirst, int32_t idxSecond,
                                  fnvg::gaddr pSecond, fnvg::gaddr pOut) {
    uint32_t b[8];
    b[0] = m.u32(pFirst + 0x0u); b[1] = m.u32(pFirst + 0x4u); b[2] = m.u32(pFirst + 0x8u); b[3] = m.u32(pFirst + 0xcu);
    b[4] = m.u32(pSecond + 0x0u); b[5] = m.u32(pSecond + 0x4u); b[6] = m.u32(pSecond + 0x8u); b[7] = m.u32(pSecond + 0xcu);

    b[idxFirst] = 0x3f800000u;                                   // fst  [esp+4*idxFirst+0x10] = 1.0f (first block)
    const uint32_t f0 = b[0], f1 = b[1], f2 = b[2], f3 = b[3];   // movaps xmm1,[esp+0x10] — snapshot BEFORE the 2nd write
    b[4 + idxSecond] = 0x3f800000u;                              // fstp [esp+4*idxSecond+0x20] = 1.0f (second block, base +4)

    const uint32_t maskFirst  = (b29_ltz(f0) ? 1u : 0u) | (b29_ltz(f1) ? 2u : 0u) | (b29_ltz(f2) ? 4u : 0u) | (b29_ltz(f3) ? 8u : 0u);
    const uint32_t maskSecond = (b29_ltz(b[4]) ? 1u : 0u) | (b29_ltz(b[5]) ? 2u : 0u) | (b29_ltz(b[6]) ? 4u : 0u) | (b29_ltz(b[7]) ? 8u : 0u);

    const uint8_t cl = (uint8_t)((uint8_t)((uint8_t)(maskFirst | 0xf8u) << 4) | (uint8_t)(uint32_t)idxFirst);
    const uint8_t al = (uint8_t)((uint8_t)(((uint8_t)(~maskSecond) & 0x7u) << 4) + (uint8_t)(uint32_t)idxSecond);
    m.st<uint8_t>(pOut + 0x0u, cl);
    m.st<uint8_t>(pOut + 0x1u, al);
}

// @fnv 0x00aadd20 ret=int args=r0x40:f,r0x40:f  Object_ComputeValue(S_Vector* out, S_Vector* in) -> gaddr(out). __cdecl. x87. ret 0x0.
// 2x2 inverse (pdb: futMatInverse). in = {x@0,y@4,z@8,w@0xc}. v = in.x*in.w - in.y*in.z; recip = 1/v;
//   out = { in.w*recip, -in.y*recip, -in.z*recip, in.x*recip }. Returns out (eax = [ebp+8]).
// Per-op x87 rounding: v (fstp->float) and recip (fstp->float) each rounded; the two products inside det stay DOUBLE (only
// the final fsubp result rounds). Each out lane = one x87 mul then fstp (rf). fchs negates the promoted double (sign flip,
// NaN-safe). (double) promotion = cvtss2sd (quiets sNaN identically on both sides). det operand order in.x*in.w - in.y*in.z
// (fsubp dest = the first product). v==0 -> recip = +inf (x87 divide never traps). All reads of in precede every store (out
// may alias in), so the 4 fields are cached up front.
fnvg::gaddr Object_ComputeValue_00aadd20(fnvg::Mem m, fnvg::gaddr out, fnvg::gaddr in) {
    const double x = (double)m.f32(in + 0x0u), y = (double)m.f32(in + 0x4u);
    const double z = (double)m.f32(in + 0x8u), w = (double)m.f32(in + 0xcu);
    const float v   = rf(b29_x87sub(b29_x87mul(x, w), b29_x87mul(y, z)));   // det = x*w - y*z (products stay double)
    const float rcp = rf(b29_x87div(1.0, (double)v));                       // 1/v  (fld1; fdivrp)
    const float rx  = rf(b29_x87mul(w, (double)rcp));                       // in.w * (1/v)
    const float ry  = rf(b29_x87mul(-y, (double)rcp));                      // -in.y * (1/v)  (fchs then fmul)
    const float rz  = rf(b29_x87mul(-z, (double)rcp));                      // -in.z * (1/v)
    const float rw  = rf(b29_x87mul(x, (double)rcp));                       // in.x * (1/v)
    m.st<float>(out + 0x0u, rx);
    m.st<float>(out + 0x4u, ry);
    m.st<float>(out + 0x8u, rz);
    m.st<float>(out + 0xcu, rw);
    return out;
}

// @fnv 0x00c4cf00 size=0x28 ptrs=0x0 chain  BSPolygon2D_RemoveZ() -> void. __thiscall (self=ecx). x87. ret 0x0.
// (NO args= — RemoveZ takes no explicit params; self is described directly. self+0x0 is a pool pointer (m_pData); `chain`
//  makes pool words pointers, so pData+0x4 (m_pItems) lands on a valid pool pointer, and the pool is shared by both sides.
//  self+0x24 (length) is a small int leaf (0..31), keeping the loop short. No nested auto-alloc — the pool makes the 2-level
//  chase reachable, as with InitializeMissedWheelContact. engine-port treats any gate survivor here as a fixture gap.)
// For each i in [0, self->m_iArrayLength@0x24): entry = self->m_pData(@0x0)->m_pItems(@+0x4)[i] (12-byte item x@0,y@4,z@8);
// read x,y,z; set z=0.0f (fldz/fstp -> 0x00000000); write x,y,z back (x,y bit-unchanged via integer movs). Net: zeroes each
// item's z. NEVER-CACHE: the exe reloads m_iArrayLength every iteration (loop cond), and reloads self->m_pData and
// pData->m_pItems SEPARATELY for the source read and the dest write — so both chains are re-read inside the loop (pool
// aliasing). The z read is dead (immediately overwritten) but kept for faithful fault/read behavior. i*0xc is a 32-bit imul.
// HARNESS NOTE: two-level pointer chase with a length-driven array — self->m_pData must point to a Data struct whose +0x4 is a
// pointer to an array of (m_iArrayLength) 12-byte items. The `piiiiiiiii` hint only describes the 40-byte `this`; engine-port
// must wire the nested m_pData->m_pItems[len] buffers (len = this[0x24]) in the harness.
void BSPolygon2D_RemoveZ_00c4cf00(fnvg::Mem m, fnvg::gaddr self) {
    for (int32_t i = 0; i < (int32_t)m.u32(self + 0x24u); ++i) {          // reload m_iArrayLength each iteration
        const uint32_t off = (uint32_t)(i * 0xc);                        // imul i, 0xc (32-bit)
        const fnvg::gaddr pDataS  = m.u32(self + 0x0u);                  // src chain: self->m_pData
        const fnvg::gaddr pItemsS = m.u32(pDataS + 0x4u);               // pData->m_pItems
        const fnvg::gaddr entS    = pItemsS + off;                      // &m_pItems[i]
        const uint32_t ex = m.u32(entS + 0x0u);                         // entry.x
        const uint32_t ey = m.u32(entS + 0x4u);                         // entry.y
        m.touch(entS + 0x8u, 4);                                        // entry.z read, then discarded — m.touch so -O2 keeps the fault
        const uint32_t ez = 0x00000000u;                               // fldz; fstp -> 0.0f
        const fnvg::gaddr pDataD  = m.u32(self + 0x0u);                 // dest chain: RELOADED (exe re-reads self->m_pData)
        const fnvg::gaddr pItemsD = m.u32(pDataD + 0x4u);             // RELOADED pData->m_pItems
        const fnvg::gaddr entD    = pItemsD + off;
        m.st<uint32_t>(entD + 0x0u, ex);                               // write back x (unchanged)
        m.st<uint32_t>(entD + 0x4u, ey);                               // write back y
        m.st<uint32_t>(entD + 0x8u, ez);                               // z = 0
    }
}

// @fnv 0x00ddce10 ret=int args=f  FindAngleIndex(float angle) -> int. __cdecl. x87. ret 0x0.
// Scan index 0..30 for the first candidate = (float)((double)index * C1 - C2) with candidate >= angle (ORDERED >=), where
// C1 = DAT_010cd5a8 (0.20943951606750488 = pi/15) and C2 = DAT_0101ff40 (3.1415927410125732) are both doubles (fld qword).
// candidate stays x87-double through the mul/sub, only the fstp->float rounds (rf). On a match: if (angle > 0.0f &&
// candidate != angle) --index; return index. If no match by index 31, return 31. NaN angle: `candidate >= angle` is false
// for every index (fcom C0=1, unordered), so the loop exhausts and returns 31 — the three x87 compares + the MSVC parity-flag
// (jp/jnp) trick reduce exactly to these ordered C comparisons. candidate is always finite (never NaN), and a (s)NaN angle
// gives identical >=/>/!= outcomes whether quieted or not, so no NaN helpers are needed. Both sides run 64-bit SSE2 doubles.
int32_t FindAngleIndex_00ddce10(fnvg::Mem m, float angle) {
    const double c1 = m.f64(0x010cd5a8u);                       // fld qword [0x10cd5a8]
    const double c2 = m.f64(0x0101ff40u);                       // fld qword [0x101ff40]
    for (int32_t index = 0; index < 31; ++index) {              // cmp ecx,0x1f; jl (signed)
        const float candidate = rf((double)index * c1 - c2);   // fild; fmul; fsub; fstp->float
        if (candidate >= angle) {                              // fcom: ordered >= (false if angle NaN)
            if (angle > 0.0f && candidate != angle) --index;   // fcomp 0,angle (>0) ; fucompp candidate,angle (!=)
            return index;
        }
    }
    return 31;
}

// @fnv 0x00ddea00 ret=int args=r0x110:f  CopyFromSource(const Src* src) -> gaddr(this). __thiscall (self=ecx). SSE moves (NO fp arith). ret 0x4.
// Pure 0x44-byte copy src -> self: self[0x00..0x3F] = src[0x00..0x3F] (the exe stages src into a 16-aligned stack scratch via
// integer movs, then 4x movaps scratch->self), and self[0x40] = src[0x40]. Every move is a bit copy (no quieting, no FP). The
// scratch staging means ALL reads of src precede ALL writes to self, so it's overlap-safe even if self aliases src — the 17
// source dwords are read up front (initializer list, no loop bound), then stored. Returns this (eax). ret 0x4 (callee pops arg).
fnvg::gaddr CopyFromSource_00ddea00(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr src) {
    const uint32_t w[17] = {
        m.u32(src + 0x00u), m.u32(src + 0x04u), m.u32(src + 0x08u), m.u32(src + 0x0cu),   // -> self m_v00
        m.u32(src + 0x10u), m.u32(src + 0x14u), m.u32(src + 0x18u), m.u32(src + 0x1cu),   // -> self m_v10
        m.u32(src + 0x20u), m.u32(src + 0x24u), m.u32(src + 0x28u), m.u32(src + 0x2cu),   // -> self m_v20
        m.u32(src + 0x30u), m.u32(src + 0x34u), m.u32(src + 0x38u), m.u32(src + 0x3cu),   // -> self m_v30
        m.u32(src + 0x40u),                                                               // -> self m_i40
    };
    for (uint32_t k = 0; k < 17u; ++k) m.st<uint32_t>(self + k * 4u, w[k]);   // write loop bound is killable (every store observable)
    return self;
}

// @fnv 0x00a424e0 args=r0x70:ffif,r0x70:ffif  CopyControllerSettings(Ctl* pkSrc, Ctl* pkDest) -> void. __cdecl. x87. ret 0x0.
// (flags word at +0x8 typed int (word 2 = `ffif`) so its low bits 0..4 vary across all patterns — int leaves get 0..31
//  plus full-range, exercising the AnimType/CycleType/PlayBackwards/Active branches; as floats those bits are mantissa noise.)
// arg0=src (esi, READ), arg1=dst (eax, WRITTEN). A 16-bit flags word lives at +0x8; the inlined Get/Set accessors twiddle it:
//   SetAnimType(GetAnimType()):     dst.flags = (dst.flags & 0xfffe) | (src.flags & 1), store; then bit3 = ~(src bit0) (a
//                                   TEMPORARY — overwritten by SetActive at the end), store.
//   SetCycleType(GetCycleType()):   cx = (running flags) ^ src.flags; cx &= 6; dst.flags ^= cx  (copies bits 1,2).
//   SetPlayBackwards(GetPlayBwd()): bit4 of dst = bit4 of src, store.
//   m_fFrequency/m_fLoKeyTime/m_fHiKeyTime: float copies at 0xc/0x14/0x18 via fld/fstp -> QUIETS sNaN (store rf((double)f)).
//   SetActive(GetActive()):         bit3 of dst = bit3 of src (read dst.flags fresh; or 0x8 / and 0xfff7), store.
// EVERY src read is fresh and interleaved with the dst stores exactly as the exe does them, so an aliased dst==src is faithful
// (reads then see the just-written flags). Offset 0x10 is NOT copied. All bit ops are 16-bit on the flags word.
void CopyControllerSettings_00a424e0(fnvg::Mem m, fnvg::gaddr src, fnvg::gaddr dst) {
    // SetAnimType: copy bit0, then set temporary bit3 = inverse of src bit0
    uint32_t ecx = m.u16(dst + 0x8u);                              // movzx ecx,[dst+8]
    const uint32_t edx0 = m.u16(src + 0x8u) & 0x1u;                // edx = src.flags & 1
    ecx = (ecx & 0xfffeu) | edx0;                                  // cx = (dst&0xfffe)|(src&1)
    m.st<uint16_t>(dst + 0x8u, (uint16_t)ecx);                     // mov [dst+8], cx
    ecx = (edx0 != 0u) ? (ecx & 0xfff7u) : (ecx | 0x8u);           // src bit0 set -> clear bit3, else set bit3
    m.st<uint16_t>(dst + 0x8u, (uint16_t)ecx);                     // mov [dst+8], cx
    // SetCycleType: copy bits 1,2 via xor-diff
    ecx = ((uint16_t)ecx ^ (uint16_t)m.u16(src + 0x8u)) & 0xffffu; // xor cx, [src+8]  (fresh src read)
    ecx = ecx & 0x6u;                                              // and cx, 6
    {
        uint16_t t = (uint16_t)m.u16(dst + 0x8u);                 // xor word [dst+8], cx  (fresh dst read)
        t = (uint16_t)(t ^ (uint16_t)ecx);
        m.st<uint16_t>(dst + 0x8u, t);
    }
    // SetPlayBackwards: copy bit4
    const uint32_t srcB1 = m.u8(src + 0x8u);                       // dl = byte [src+8]
    ecx = m.u16(dst + 0x8u);                                       // movzx ecx,[dst+8]
    ecx = (((srcB1 >> 4) & 0x1u) != 0u) ? (ecx | 0x10u) : (ecx & 0xffefu);  // bit4 of src -> bit4 of dst
    m.st<uint16_t>(dst + 0x8u, (uint16_t)ecx);                     // mov [dst+8], cx
    // float copies (fld/fstp quiet sNaN): store rf((double)src.f)
    m.st<float>(dst + 0x0cu, rf((double)m.f32(src + 0x0cu)));      // m_fFrequency
    m.st<float>(dst + 0x14u, rf((double)m.f32(src + 0x14u)));      // m_fLoKeyTime
    m.st<float>(dst + 0x18u, rf((double)m.f32(src + 0x18u)));      // m_fHiKeyTime
    // SetActive: copy bit3 (overwrites the temporary bit3 set by SetAnimType)
    const uint32_t srcB2 = m.u8(src + 0x8u);                       // cl = byte [src+8]
    if (((srcB2 >> 3) & 0x1u) != 0u) {                            // src bit3 set
        uint16_t t = (uint16_t)m.u16(dst + 0x8u);                // or word [dst+8], 8
        m.st<uint16_t>(dst + 0x8u, (uint16_t)(t | 0x8u));
    } else {                                                     // src bit3 clear
        uint16_t t = (uint16_t)m.u16(dst + 0x8u);                // and word [dst+8], 0xfff7
        m.st<uint16_t>(dst + 0x8u, (uint16_t)(t & 0xfff7u));
    }
}

// @fnv 0x00cfa6e0 args=r0x4c0:f,r0x40:i,i  hkpConstraintQueryIn_set(Src* apSource, Pair* apPair, int aiValue) -> void. __thiscall (self=ecx=dst). x87. ret 0xc.
// Scatters fields from apSource(eax)/apPair/aiValue into this(=dst). Float passthroughs (fld/fstp) QUIET sNaN -> rf((double)f);
// products (fld;fmul;fstp) -> rf(x87mul(dest,src)) with dest = the first-fld operand; raw int copies for i0c/i10/i68; and a
// movss of src.f128 whose RAW 32-bit bits go to i50 (movss is a bit-copy, NOT quieting) with i54/i58/i5c = 0 (lanes zeroed).
// EXACT lifted order preserved and every src field re-read fresh at its point, so an aliased dst==src (e.g. the step-2 write
// to dst+0x4 then the step-6 read of src+0x4, or dst+0x8 written then re-read at 0x24/0x44) is faithful. dst never writes
// offsets >= 0x70, so src.f10c/f11c/f120/f128/f110 (all >= 0x110) are never overwritten; src.f54/f5c are read before the
// i54/i5c zeroing writes. All products via b29_x87mul (NaN larger-significand); (double) promotion = cvtss2sd (quiets like fld).
void hkpConstraintQueryIn_set_00cfa6e0(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr apSource, fnvg::gaddr apPair, int32_t aiValue) {
    const fnvg::gaddr s = apSource, d = self;
    m.st<float>(d + 0x00u, rf((double)m.f32(s + 0x10cu)));                                         // f00 = src.f10c
    m.st<float>(d + 0x04u, rf(b29_x87mul((double)m.f32(s + 0x11cu), (double)m.f32(s + 0x10cu))));  // f04 = f11c*f10c
    m.st<float>(d + 0x08u, rf((double)m.f32(s + 0x110u)));                                         // f08 = src.f110
    m.st<float>(d + 0x14u, rf((double)m.f32(s + 0x120u)));                                         // f14 = src.f120
    m.st<float>(d + 0x18u, rf(b29_x87mul((double)m.f32(s + 0x120u), (double)m.f32(s + 0x11cu))));  // f18 = f120*f11c
    m.st<float>(d + 0x40u, rf((double)m.f32(s + 0x04u)));                                          // f40 = src.f04
    const double f44v = (double)m.f32(s + 0x08u);                                                  // fld [src+8] (held for f44)
    m.st<uint32_t>(d + 0x68u, (uint32_t)aiValue);                                                  // i68 = aiValue (before fstp)
    m.st<float>(d + 0x44u, rf(f44v));                                                              // f44 = src.f08
    m.st<float>(d + 0x20u, rf(b29_x87mul((double)m.f32(s + 0x54u), (double)m.f32(s + 0x110u))));   // f20 = f54*f110
    m.st<float>(d + 0x24u, rf((double)m.f32(s + 0x08u)));                                          // f24 = src.f08 (re-read)
    m.st<float>(d + 0x28u, rf(b29_x87mul((double)m.f32(s + 0x5cu), (double)m.f32(s + 0x110u))));   // f28 = f5c*f110
    m.st<uint32_t>(d + 0x0cu, m.u32(apPair + 0x08u));                                              // i0c = pair.i08
    m.st<uint32_t>(d + 0x10u, m.u32(apPair + 0x0cu));                                              // i10 = pair.i0c
    m.st<uint32_t>(d + 0x50u, m.u32(s + 0x128u));                                                  // i50 = RAW bits of src.f128 (movss, not quieted)
    m.st<uint32_t>(d + 0x54u, 0x00000000u);                                                        // i54 = 0 (movss zeroed lane 1)
    m.st<uint32_t>(d + 0x58u, 0x00000000u);                                                        // i58 = 0 (lane 2)
    m.st<uint32_t>(d + 0x5cu, 0x00000000u);                                                        // i5c = 0 (lane 3)
}

// @fnv 0x00dd62e0 args=r0x40:p,i,i,i,r0x40:f  Object_UpdateFields(VectorArray* self, int a, int b, int c, LocalM128* out) -> void. __cdecl. SSE. ret 0x0.
// Signed cross product + conditional negate. field_00 is a POINTER at self+0 to an array of 16-byte vectors; x=field_00[b],
// y=field_00[a], z=field_00[c]. cross = sub( mul(shuf(x,0xd2),shuf(y,0xc9)), mul(shuf(x,0xc9),shuf(y,0xd2)) ) per lane
// (dest-first NaN; A is dest of the sub, and each product's dest is its first operand). *out = cross. Then product = mul(z,
// cross) (dest=z), dot = addss(product.z, addss(product.y, product.x)); if (dot > 0.0f) *out = cross ^ DAT_010c44d0 (negate).
// The `dot>0` MSVC parity trick (fcomp 0,dot; test ah,5; jp) == ordered dotf>0.0f (NaN/<=0 -> no flip). NEVER-CACHE: the exe
// re-reads the self+0 base pointer for z AFTER storing cross to out (so an out that aliases self+0 sees the store) — base is
// re-read fresh. x,y are read before any store (safe). a/b/c are plain int indices (`i`); *16 stride. lane3 is observable.
// self+0 is a pool pointer (r0x40:p) into a 64KB+ pool, so small indices 0..31 stay in-pool; large ones compute an OOB address
// and fault identically on both sides (same as the exe's `movaps [eax+edx]`), which is why `i` (not `l`) is the honest kind here.
void Object_UpdateFields_00dd62e0(fnvg::Mem m, fnvg::gaddr self, int32_t a, int32_t b, int32_t c, fnvg::gaddr out) {
    const fnvg::gaddr base1 = m.u32(self + 0x0u);                         // edx = *self (field_00 base), read once for x,y
    const fnvg::gaddr xp = base1 + (((uint32_t)b) << 4);                  // &field_00[b]
    const fnvg::gaddr yp = base1 + (((uint32_t)a) << 4);                  // &field_00[a]
    const uint32_t x0 = m.u32(xp + 0x0u), x1 = m.u32(xp + 0x4u), x2 = m.u32(xp + 0x8u), x3 = m.u32(xp + 0xcu);
    const uint32_t y0 = m.u32(yp + 0x0u), y1 = m.u32(yp + 0x4u), y2 = m.u32(yp + 0x8u), y3 = m.u32(yp + 0xcu);
    // cross = A - B, A=mul(shuf(x,0xd2),shuf(y,0xc9)) dest, B=mul(shuf(x,0xc9),shuf(y,0xd2)) src. shuf(v,0xd2)={v2,v0,v1,v3}, shuf(v,0xc9)={v1,v2,v0,v3}
    const uint32_t cr0 = b29_sse_sub(b29_sse_mul(x2, y1), b29_sse_mul(x1, y2));   // A0=x2*y1, B0=x1*y2
    const uint32_t cr1 = b29_sse_sub(b29_sse_mul(x0, y2), b29_sse_mul(x2, y0));   // A1=x0*y2, B1=x2*y0
    const uint32_t cr2 = b29_sse_sub(b29_sse_mul(x1, y0), b29_sse_mul(x0, y1));   // A2=x1*y0, B2=x0*y1
    const uint32_t cr3 = b29_sse_sub(b29_sse_mul(x3, y3), b29_sse_mul(x3, y3));   // A3=B3=x3*y3 (0 if finite, NaN propagates)
    m.st<uint32_t>(out + 0x0u, cr0); m.st<uint32_t>(out + 0x4u, cr1);             // *out = cross (first store, before z read)
    m.st<uint32_t>(out + 0x8u, cr2); m.st<uint32_t>(out + 0xcu, cr3);
    const fnvg::gaddr base2 = m.u32(self + 0x0u);                         // RE-READ *self for z (exe's 2nd `[esi]` load)
    const fnvg::gaddr zp = base2 + (((uint32_t)c) << 4);                  // &field_00[c]
    const uint32_t p0 = b29_sse_mul(m.u32(zp + 0x0u), cr0);              // product = mul(field_00[c], cross), dest = field_00[c]
    const uint32_t p1 = b29_sse_mul(m.u32(zp + 0x4u), cr1);
    const uint32_t p2 = b29_sse_mul(m.u32(zp + 0x8u), cr2);
    m.touch(zp, 16);                                                     // mulps reads zp 16B; product.w (lane 3) unused by the dot — m.touch keeps the full-width fault under -O2
    const uint32_t s1  = b29_sse_add(p1, p0);                            // addss product.y + product.x (dest=product.y)
    const uint32_t dot = b29_sse_add(p2, s1);                           // addss product.z + s1 (dest=product.z)
    float dotf; memcpy(&dotf, &dot, 4);
    if (dotf > 0.0f) {                                                   // ordered dot > 0 -> negate out via xor mask
        m.st<uint32_t>(out + 0x0u, cr0 ^ m.u32(0x010c44d0u + 0x0u));
        m.st<uint32_t>(out + 0x4u, cr1 ^ m.u32(0x010c44d0u + 0x4u));
        m.st<uint32_t>(out + 0x8u, cr2 ^ m.u32(0x010c44d0u + 0x8u));
        m.st<uint32_t>(out + 0xcu, cr3 ^ m.u32(0x010c44d0u + 0xcu));
    }
}

// @fnv 0x00e40740 size=0x6c ptrs=0x5c,0x68 chain args=i,f  UpdateMinMax(int index, float value) -> void. __thiscall (self=ecx). x87. ret 0x8.
// Per-index clamp: a = |value|; m_pMinArray[index] = (lo < a) ? lo : a;  m_pMaxArray[index] = (hi > b) ? hi : b  (b == a).
// m_pMinArray @ self+0x5c, m_pMaxArray @ self+0x68 (pointers to float arrays). a = rf(fabs((double)value)) — (double) promotion
// is cvtss2sd (quiets sNaN identically on both sides), fabs clears the sign bit. The fcom+parity selects (test ah,0x41 jne for
// min; test ah,0x5 jp for max) reduce to ordered (lo<a)/(hi>b): a NaN value makes both comparisons false, so the result is a/b
// (the |value| side) — matching the exe. ORDER/never-cache: the exe reads BOTH array pointers (and computes maxSlot) BEFORE
// the min store, then reads hi AFTER it, so an aliased m_pMinArray[index]==m_pMaxArray[index] sees the min result. Reproduced
// exactly. Stores go through fld/fstp (rf((double)res)) but a selected value is never sNaN (sNaN compares unordered -> |value|
// chosen), so the round-trip is lossless there. HARNESS: self+0x5c/+0x68 are pool pointers (chain) to >=~32-float arrays;
// index is `i` (small 0..31 stay in-pool, large faults on both sides). engine-port: confirm size/ptrs/chain + args=i,f form.
void UpdateMinMax_00e40740(fnvg::Mem m, fnvg::gaddr self, int32_t index, float value) {
    const fnvg::gaddr minArr = m.u32(self + 0x5cu);                  // mov eax,[ecx+0x5c] (m_pMinArray), read early
    const float a = rf(fabs((double)value));                        // fld value; fabs; fstp->float
    const fnvg::gaddr minSlot = minArr + (uint32_t)index * 4u;       // lea [eax + 4*index]
    const float lo = m.f32(minSlot);                                // fld [edx]
    const float minRes = (lo < a) ? lo : a;                         // (lo<a)?lo:a  (NaN -> a)
    const fnvg::gaddr maxArr = m.u32(self + 0x68u);                 // mov ecx,[ecx+0x68] (m_pMaxArray) — BEFORE the min store
    const fnvg::gaddr maxSlot = maxArr + (uint32_t)index * 4u;      // lea [ecx + 4*index]
    uint32_t minBits; memcpy(&minBits, &minRes, 4);
    m.st<uint32_t>(minSlot, b29_qnan_store(minBits));             // fstp [edx] = m_pMinArray[index] (quiets sNaN, not elided)
    const float hi = m.f32(maxSlot);                               // fld [ecx] — AFTER the min store (aliasing visible)
    const float b = a;                                            // same fabs(value) (exe reuses the stored |value|)
    const float maxRes = (hi > b) ? hi : b;                       // (hi>b)?hi:b  (NaN -> b)
    uint32_t maxBits; memcpy(&maxBits, &maxRes, 4);
    m.st<uint32_t>(maxSlot, b29_qnan_store(maxBits));             // fstp [ecx] = m_pMaxArray[index] (quiets sNaN)
}

// @fnv 0x00de9410 ret=u8 args=r0x40:f,r0x40:f,r0x40:f,r0x40:f  Runtime_ComputeValues(const __m128* start, const __m128* end, const __m128* plane, float* out) -> bool. __cdecl. SSE. ret 0x0.
// Ray-plane-ish intersect. a=*start, b=*end, p=*plane. prod = (b-a)*p (componentwise). dot = prod.x + prod.y + prod.z
// (addss order: prod.y+prod.x, then +prod.z). sq = dot*dot. If !(sq > DAT_0104da4c (~FLT_EPSILON 1.19e-7)) return false.
// Else: w = p.w; pa = p*a; dist = pa.x + pa.y + pa.z + w; t = (DAT_010c7160.x - dist) / dot; *out = t; return true.
// All SSE via b29_sse_* (dest-first NaN; each addss/mulss/subss/divss dest = its first operand; divss 0/0->0xffc00000). The
// fcomp(threshold,sq)+test ah,5+jp parity == ordered sq>threshold (NaN sq -> false). (double) promotion is exact float->double
// so the float compare `sqf>threshf` matches the x87 double fcomp. *out is stored via fld/fstp (rf((double)t)); t is never
// sNaN (b29_sse quiets), so lossless. All reads are up front; the single *out store has no aliasing concern. ret=u8 (AL only).
// Only prod.x/y/z and pa.x/y/z feed the result; lane 3 of prod/pa is discarded (w uses p.w directly), so lanes 0-2 computed.
uint8_t Runtime_ComputeValues_00de9410(fnvg::Mem m, fnvg::gaddr start, fnvg::gaddr end, fnvg::gaddr plane, fnvg::gaddr out) {
    const uint32_t a0 = m.u32(start + 0x0u), a1 = m.u32(start + 0x4u), a2 = m.u32(start + 0x8u);
    const uint32_t b0 = m.u32(end + 0x0u),   b1 = m.u32(end + 0x4u),   b2 = m.u32(end + 0x8u);
    const uint32_t p0 = m.u32(plane + 0x0u), p1 = m.u32(plane + 0x4u), p2 = m.u32(plane + 0x8u), p3 = m.u32(plane + 0xcu);
    const uint32_t pr0 = b29_sse_mul(b29_sse_sub(b0, a0), p0);       // prod = (b-a)*p
    const uint32_t pr1 = b29_sse_mul(b29_sse_sub(b1, a1), p1);
    const uint32_t pr2 = b29_sse_mul(b29_sse_sub(b2, a2), p2);
    const uint32_t xy  = b29_sse_add(pr1, pr0);                     // addss prod.y + prod.x
    const uint32_t dot = b29_sse_add(pr2, xy);                      // addss prod.z + xy
    const uint32_t sq  = b29_sse_mul(dot, dot);                     // mulss dot*dot
    const float threshf = m.f32(0x0104da4cu);                      // DAT_0104da4c
    float sqf; memcpy(&sqf, &sq, 4);
    if (!(sqf > threshf)) return 0u;                               // sq <= threshold or NaN -> false
    const uint32_t w   = p3;                                       // shuffle(p,0xff).x = p.w
    const uint32_t pa0 = b29_sse_mul(p0, a0);                      // p*a (dest = p)
    const uint32_t pa1 = b29_sse_mul(p1, a1);
    const uint32_t pa2 = b29_sse_mul(p2, a2);
    const uint32_t xy2 = b29_sse_add(pa1, pa0);                    // addss pa.y + pa.x
    const uint32_t xyz = b29_sse_add(pa2, xy2);                    // addss pa.z + xy2
    const uint32_t dist= b29_sse_add(xyz, w);                      // addss xyz + w
    const uint32_t c0  = m.u32(0x010c7160u);                       // DAT_010c7160.x
    const uint32_t tnum= b29_sse_sub(c0, dist);                    // subss C - dist (dest = C)
    const uint32_t t   = b29_sse_div(tnum, dot);                   // divss (C-dist) / dot
    float tf; memcpy(&tf, &t, 4);
    m.st<float>(out, rf((double)tf));                              // fld [esp+c]; fstp [out]
    return 1u;
}

// @fnv 0x0067e700 ret=u8 args=i,i,f  IsHourInRange(int start, int duration, float hour) -> bool. __cdecl. x87. ret 0x0.
// current = (int)hour via __ftol2 (call 0xec62c0): truncate-toward-zero to int64, keep low 32 (= b29_ftol; NaN/overflow ->
// low32 of INT64_MIN = 0, matching the reference's cvttsd2si). end = start + duration (32-bit wrap). Then pure signed-int
// wrap-around range test (decomp verbatim, matches all 9 lifted paths): current==start -> true; if end>23 the window wraps
// midnight (wrapped=end-24) and true iff (current>start || current<wrapped) && current<end; else true iff start<current<end.
// All compares signed (jle/jg/jge). -fwrapv makes start+duration / end-24 wrap like the exe's 32-bit add/sub. ret=u8 (AL only).
uint8_t IsHourInRange_0067e700(fnvg::Mem m, int32_t start, int32_t duration, float hour) {
    (void)m;
    const int32_t current = b29_ftol((double)hour);         // (int)hour, __ftol2 truncate (low 32)
    const int32_t end = start + duration;                   // 32-bit wrap (-fwrapv)
    if (current == start) return 1u;
    if (end > 23) {                                         // window wraps past midnight
        const int32_t wrapped = end - 24;
        if ((current > start || current < wrapped) && current < end) return 1u;
    } else if (current > start && current < end) {          // non-wrapping window
        return 1u;
    }
    return 0u;
}

}  // namespace fnvg::hand
