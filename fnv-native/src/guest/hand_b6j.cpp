// Guest-layout hand-port batch 6 set J. Ground truth = lifted f_XXXXXXXX + per-path symx87 in guest_hand_batch6.md.
// SSE ops are single-precision (no double intermediate); SetExtentsAndRadius is x87 (compares only, rf not needed on
// copies). Build -ffp-contract=off. Verify with tools/guestoracle.py --hand.
#include "fnvg/guest.h"
#include <string.h>

namespace fnvg::hand {

using fnvg::rf;

// ---- small SSE helpers (operate on 4 lanes of raw float bits) ----
static inline float  f_(uint32_t b){ float f; memcpy(&f,&b,4); return f; }
static inline uint32_t b_(float f){ uint32_t b; memcpy(&b,&f,4); return b; }
// x86-exact dest-first SSE lane: dest(first) NaN wins quieted, else src NaN quieted, else the op; invalid (inf-inf etc.) -> 0xffc00000.
static inline float j6_sse_mul(float a, float b){ if (a!=a) return f_(b_(a)|0x00400000u); if (b!=b) return f_(b_(b)|0x00400000u); float r=a*b; return (r!=r)?f_(0xffc00000u):r; }
static inline float j6_sse_add(float a, float b){ if (a!=a) return f_(b_(a)|0x00400000u); if (b!=b) return f_(b_(b)|0x00400000u); float r=a+b; return (r!=r)?f_(0xffc00000u):r; }
// 16-byte SSE register value: read/stored in one memcpy so the memory footprint matches a movaps exactly
// (the oracle distinguishes a single 16-byte access from four 4-byte ones at a region boundary).
struct V16 { uint32_t w[4]; };
// shufps dst,src,imm -> {dst[imm&3], dst[(imm>>2)&3], src[(imm>>4)&3], src[(imm>>6)&3]}
static inline void shuf4(uint32_t out[4], const uint32_t dst[4], const uint32_t src[4], unsigned imm){
    uint32_t t0=dst[imm&3], t1=dst[(imm>>2)&3], t2=src[(imm>>4)&3], t3=src[(imm>>6)&3];
    out[0]=t0; out[1]=t1; out[2]=t2; out[3]=t3;
}

// @fnv 0x00cbeb70 args=r0x100:f,i,r0x20:f  hkAabbUtil_calcAabb_00cbeb70(void* apPoints, int count, PointBoundsOutput p).
// __cdecl, SSE. count==0 -> p[0]=bcast(DAT_0104da48), p[0x10]=bcast(DAT_0104e148). Else mn/mx = minps/maxps over
// count points; p[0]=mask&mn, p[0x10]=mask&mx (mask@0x010c4c10). FLAG: apPoints is count*16 bytes (count-dependent) —
// bound count so count*16 <= apPoints region, and p is 32 bytes.
void hkAabbUtil_calcAabb(fnvg::Mem m, fnvg::gaddr apPoints, int32_t count, fnvg::gaddr p) {
    if (count == 0) {                 // test ecx,ecx; jne  (==0 -> DAT broadcast)
        const float c0 = m.f32(0x0104da48u), c1 = m.f32(0x0104e148u);  // exe: movss (4-byte reads)
        V16 v0, v1;
        for (uint32_t l = 0; l < 4u; l++) { v0.w[l] = b_(c0); v1.w[l] = b_(c1); }
        m.st<V16>(p, v0);            // movaps [eax]      (16-byte store)
        m.st<V16>(p + 0x10u, v1);    // movaps [eax+0x10]
        return;
    }
    V16 mn = m.ld<V16>(apPoints);    // movaps point 0 (one 16-byte read, faults like the exe)
    V16 mx = mn;
    for (int32_t k = 1; k < count; k++) {               // cmp ecx,1; jle (signed): count<=1 -> point 0 only; negative -> point 0
        const V16 q = m.ld<V16>(apPoints + (uint32_t)k * 0x10u);  // movaps point k (16-byte read)
        for (uint32_t l = 0; l < 4u; l++) {
            // minps(mn,q)=(mn<q)?mn:q ; maxps(mx,q)=(mx>q)?mx:q  (NaN/ties -> q)
            if (!(f_(mn.w[l]) < f_(q.w[l]))) mn.w[l] = q.w[l];
            if (!(f_(mx.w[l]) > f_(q.w[l]))) mx.w[l] = q.w[l];
        }
    }
    const V16 mask = m.ld<V16>(0x010c4c10u);   // movaps [0x10c4c10] (16-byte read)
    V16 lo, hi;
    for (uint32_t l = 0; l < 4u; l++) { lo.w[l] = mask.w[l] & mn.w[l]; hi.w[l] = mask.w[l] & mx.w[l]; }
    m.st<V16>(p, lo);                // movaps [eax]      (16-byte store)
    m.st<V16>(p + 0x10u, hi);        // movaps [eax+0x10]
}

// @fnv 0x00dd3120 args=r0x10:f,r0x10:f,r0x10:f regs=ecx,stack,eax  hkpProcessFlyingColors(const LocalM128* self, OW other, const LocalM128* a) -> int.
// (all 3 are pointers the exe derefs with movaps; typing them as 16-float regions makes the harness pass real in-arena
//  pointers instead of a random int for the by-value-typed `other` — fixes the near-universal both-side fault.)
// SSE, no memory stores — returns movemask in eax. self=ecx, other=[ebp+8] (stack), a=eax. k=DAT_010c7170.
// CONVENTION VERIFIED from the lifted: self(ecx) and a(eax) are register pointers; `other` (OW, a 4-byte pointer
// wrapper) is a STACK pointer that is dereferenced (edx=[ebp+8]; movaps [edx]) — NOT a 16-byte by-value struct, so
// the regs=ecx,stack,eax layout is correct and needs no 4-stack-words expansion. All 3 inputs are pointer leaves;
// low clean-vector coverage is a pointer-pool fixture matter, not a port/ABI bug.
int32_t hkpProcessFlyingColors(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr other, fnvg::gaddr a) {
    uint32_t xmm0[4], xmm1[4], xmm2[4], xmm3[4], xmm4[4], xmm5[4], tmp[4];
    for (uint32_t l = 0; l < 4u; l++) {
        xmm2[l] = m.u32(a + l * 4u);               // av
        xmm4[l] = m.u32(0x010c7170u + l * 4u);     // k
        xmm1[l] = m.u32(other + l * 4u);           // *other
        xmm0[l] = m.u32(self + l * 4u);            // *self
    }
    for (uint32_t l = 0; l < 4u; l++) xmm0[l] = (f_(xmm0[l]) <  f_(xmm1[l])) ? 0xFFFFFFFFu : 0u; // cmpltps xmm0,xmm1
    for (uint32_t l = 0; l < 4u; l++) xmm0[l] &= xmm2[l];                                        // andps xmm0,xmm2 (t0)
    for (uint32_t l = 0; l < 4u; l++) xmm1[l] = xmm2[l];                                         // movaps xmm1,xmm2
    for (uint32_t l = 0; l < 4u; l++) xmm2[l] &= xmm4[l];                                        // andps xmm2,xmm4
    for (uint32_t l = 0; l < 4u; l++) xmm5[l] = 0u;                                              // xorps xmm5,xmm5
    for (uint32_t l = 0; l < 4u; l++) xmm1[l] = (~xmm1[l]) & xmm5[l];                            // andnps xmm1,xmm5
    for (uint32_t l = 0; l < 4u; l++) xmm1[l] |= xmm2[l];                                        // orps xmm1,xmm2
    for (uint32_t l = 0; l < 4u; l++) xmm1[l] = b_(f_(xmm1[l]) * f_(xmm4[l]));                   // mulps xmm1,xmm4
    for (uint32_t l = 0; l < 4u; l++) xmm2[l] = xmm1[l];                                         // movaps xmm2,xmm1
    shuf4(tmp, xmm2, xmm1, 0x4e); for (uint32_t l=0;l<4u;l++) xmm2[l]=tmp[l];                    // shufps xmm2,xmm1,0x4e
    for (uint32_t l = 0; l < 4u; l++) xmm2[l] = b_(f_(xmm2[l]) + f_(xmm1[l]));                   // addps xmm2,xmm1
    for (uint32_t l = 0; l < 4u; l++) xmm1[l] = xmm0[l];                                         // movaps xmm1,xmm0
    for (uint32_t l = 0; l < 4u; l++) xmm0[l] &= xmm4[l];                                        // andps xmm0,xmm4
    for (uint32_t l = 0; l < 4u; l++) xmm1[l] = (~xmm1[l]) & xmm5[l];                            // andnps xmm1,xmm5
    for (uint32_t l = 0; l < 4u; l++) xmm1[l] |= xmm0[l];                                        // orps xmm1,xmm0
    for (uint32_t l = 0; l < 4u; l++) xmm3[l] = xmm2[l];                                         // movaps xmm3,xmm2
    for (uint32_t l = 0; l < 4u; l++) xmm1[l] = b_(f_(xmm1[l]) * f_(xmm4[l]));                   // mulps xmm1,xmm4
    shuf4(tmp, xmm3, xmm2, 0xb1); for (uint32_t l=0;l<4u;l++) xmm3[l]=tmp[l];                    // shufps xmm3,xmm2,0xb1
    for (uint32_t l = 0; l < 4u; l++) xmm3[l] = b_(f_(xmm3[l]) + f_(xmm2[l]));                   // addps xmm3,xmm2
    for (uint32_t l = 0; l < 4u; l++) xmm2[l] = xmm1[l];                                         // movaps xmm2,xmm1
    shuf4(tmp, xmm2, xmm1, 0x4e); for (uint32_t l=0;l<4u;l++) xmm2[l]=tmp[l];                    // shufps xmm2,xmm1,0x4e
    for (uint32_t l = 0; l < 4u; l++) xmm2[l] = b_(f_(xmm2[l]) + f_(xmm1[l]));                   // addps xmm2,xmm1
    for (uint32_t l = 0; l < 4u; l++) xmm0[l] = xmm2[l];                                         // movaps xmm0,xmm2
    shuf4(tmp, xmm0, xmm2, 0xb1); for (uint32_t l=0;l<4u;l++) xmm0[l]=tmp[l];                    // shufps xmm0,xmm2,0xb1
    for (uint32_t l = 0; l < 4u; l++) xmm0[l] = b_(f_(xmm0[l]) + f_(xmm2[l]));                   // addps xmm0,xmm2
    shuf4(tmp, xmm0, xmm0, 0x00); for (uint32_t l=0;l<4u;l++) xmm0[l]=tmp[l];                    // shufps xmm0,xmm0,0x0
    for (uint32_t l = 0; l < 4u; l++) xmm1[l] = xmm3[l];                                         // movaps xmm1,xmm3
    shuf4(tmp, xmm1, xmm3, 0x00); for (uint32_t l=0;l<4u;l++) xmm1[l]=tmp[l];                    // shufps xmm1,xmm3,0x0
    for (uint32_t l = 0; l < 4u; l++) xmm0[l] = b_(f_(xmm0[l]) + f_(xmm0[l]));                   // addps xmm0,xmm0
    for (uint32_t l = 0; l < 4u; l++) xmm1[l] = (f_(xmm1[l]) <= f_(xmm0[l])) ? 0xFFFFFFFFu : 0u; // cmpleps xmm1,xmm0
    int32_t mask = 0;                                                                            // movmskps eax,xmm1
    for (uint32_t l = 0; l < 4u; l++) if (xmm1[l] & 0x80000000u) mask |= (1 << l);
    return mask;
}

// @fnv 0x00da0ce0 args=r0x40:f,r0x8:p  hkTransform_ProcessEntries_00da0ce0(const hkTransform& t, hkArray<hkVector4>& points) -> void.
// __cdecl, SSE. Per element: v = points.m_data[i]; result = ((v.y*col1 + v.x*col0) + v.z*col2) + translation.
// t: col0@0x0 col1@0x10 col2@0x20 translation@0x30. points (ptr to 8B hkArray): m_data(ptr)@0x0, m_iElementCount@0x4.
// Offsets confirmed from the lifted (edi=[ebp+0xc]; [edi]=m_data, [edi+4]=count, both deref'd — points is BY POINTER).
// RE-READ: the exe reloads BOTH m_data (00da0d00 mov ecx,[edi]) AND count (00da0d45 cmp esi,[edi+0x4]) every
// iteration. Under the harness's intentional pool aliasing, an element write can land on points+0x4 (count): the exe
// then sees the shrunk count and stops, so count MUST be re-read in the loop condition (never cached) — else the port
// over-runs and derefs the float now sitting in m_data (fault 0x40e00010 = 7.0f+0x10). signed jl.
void hkTransform_ProcessEntries(fnvg::Mem m, fnvg::gaddr t, fnvg::gaddr points) {
    for (int32_t i = 0; i < (int32_t)m.u32(points + 0x4u); i++) {   // cmp esi,[edi+0x4]; jl — count RE-READ each iter
        const fnvg::gaddr data = m.u32(points + 0x0u);          // mov ecx,[edi] — m_data RE-READ each iter
        const fnvg::gaddr v = data + (uint32_t)i * 0x10u;       // element addr = ecx + edx (edx = i*0x10 running offset)
        const V16 el  = m.ld<V16>(v);                           // movaps xmm0,[ecx+edx] — element i
        // RE-READ the 4 transform columns as MOVAPS each iteration, in the lifted's order, BEFORE the store. The exe
        // reads [eax+0x10]/[eax]/[eax+0x20]/[eax+0x30] in the loop body; a prior element store can alias the transform
        // (the m_data pool sits just below it), so caching the columns would use stale values after the clobber.
        const V16 c1v = m.ld<V16>(t + 0x10u);                   // movaps xmm2,[eax+0x10] — col1
        const V16 c0v = m.ld<V16>(t + 0x00u);                   // movaps xmm3,[eax]      — col0
        const V16 c2v = m.ld<V16>(t + 0x20u);                   // movaps xmm0,[eax+0x20] — col2
        const V16 trv = m.ld<V16>(t + 0x30u);                   // movaps xmm0,[eax+0x30] — translation
        const float vx = f_(el.w[0]), vy = f_(el.w[1]), vz = f_(el.w[2]);
        V16 out;
        for (uint32_t l = 0; l < 4u; ++l)                       // ((v.y*col1 + v.x*col0) + v.z*col2) + translation
            // x86-exact dest-first SSE (lifted 00da0d16..00da0d3b): mul dest = v.y/v.x/v.z broadcast; adds dest = running sum.
            out.w[l] = b_(j6_sse_add(j6_sse_add(j6_sse_add(j6_sse_mul(vy, f_(c1v.w[l])),
                                                           j6_sse_mul(vx, f_(c0v.w[l]))),
                                                j6_sse_mul(vz, f_(c2v.w[l]))),
                                     f_(trv.w[l])));
        m.st<V16>(v, out);                                      // movaps [ecx],xmm1 — 16-byte write (same addr)
    }
}

// @fnv 0x00c9ddb0  hkpBoxShape::SetExtentsAndRadius(const hkVector4& extents, float radius) -> gaddr (this). __thiscall. x87.
// Header fill + half-extents copy; w = min(min(x,y), z) with the exe's NaN rules (fcompp+jne / fcomp+jp):
//   smaller = (y>x)?x:y  (NaN->y); w = (z<smaller)?z:smaller (NaN->smaller).
fnvg::gaddr hkpBoxShape_SetExtentsAndRadius(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr extents, float radius) {
    m.st<uint16_t>(self + 0x6u, (uint16_t)1u);          // m_referenceCount
    m.st<float>(self + 0x10u, rf((double)radius));      // m_radius (fld/fstp QUIETS sNaN)
    m.st<uint32_t>(self + 0x8u, 0u);                    // m_userData
    m.st<uint32_t>(self + 0xcu, 4u);                    // m_type
    m.st<uint32_t>(self + 0x0u, 0x010c70b4u);           // vtable ptr
    const uint32_t xb = m.u32(extents + 0x0u), yb = m.u32(extents + 0x4u), zb = m.u32(extents + 0x8u);
    m.st<uint32_t>(self + 0x20u, xb);                   // m_halfExtents.x
    m.st<uint32_t>(self + 0x24u, yb);                   // .y
    m.st<uint32_t>(self + 0x28u, zb);                   // .z
    m.st<uint32_t>(self + 0x2cu, m.u32(extents + 0xcu));// .w = extents[3] (transient)
    const uint32_t smaller = (f_(yb) > f_(xb)) ? xb : yb;   // fcompp+jne (NaN -> y)
    const uint32_t w = (f_(zb) < f_(smaller)) ? zb : smaller; // fcomp+jp (NaN -> smaller)
    m.st<float>(self + 0x2cu, rf((double)f_(w)));       // m_halfExtents.w = min (fld/fstp QUIETS the selected value)
    return self;
}

}  // namespace fnvg::hand
