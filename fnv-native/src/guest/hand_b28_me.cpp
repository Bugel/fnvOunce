// Guest-layout hand-port batch 28 (Claude's set) — x86-EXACT (option B): SSE dest-first NaN + 0xffc00000 default; x87
// larger-significand NaN (tie->dest) + 0xfff8...; minps/maxps keep the SOURCE operand on any NaN; an x87 fld/fstp
// passthrough quiets an sNaN (store rf((double)pick)); dead/masked lanes are zero-init'd + lane loops unrolled (mutation
// gate); never-cache. Ground truth = lifted + symx87 in guest_hand_batch28.md. g++ 14.2 x86-64 -O2 -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>
#include <string.h>

namespace fnvg::hand {

using fnvg::rf;

struct V16b28 { uint32_t w[4]; };

// x87 x86-exact binary op (larger significand of two NaNs, tie -> dest/left; one NaN -> it; invalid -> 0xfff8...).
static inline bool   b28_dnan(double d){ uint64_t u; memcpy(&u,&d,8); return (u & 0x7fffffffffffffffull) > 0x7ff0000000000000ull; }
static inline double b28_x87pick(double a, double b){
    uint64_t ba, bv; memcpy(&ba,&a,8); memcpy(&bv,&b,8);
    const bool na = b28_dnan(a), nb = b28_dnan(b);
    uint64_t w = (na && nb) ? (((bv & 0x000fffffffffffffull) > (ba & 0x000fffffffffffffull)) ? bv : ba)
                            : (na ? ba : bv);
    w |= 0x0008000000000000ull;
    double r; memcpy(&r,&w,8); return r;
}
static inline double b28_x87fix(double r){ if (b28_dnan(r)){ uint64_t w=0xfff8000000000000ull; double d; memcpy(&d,&w,8); return d; } return r; }
static inline double b28_x87mul(double a, double b){ return (b28_dnan(a)||b28_dnan(b)) ? b28_x87pick(a,b) : b28_x87fix(a*b); }
static inline double b28_x87add(double a, double b){ return (b28_dnan(a)||b28_dnan(b)) ? b28_x87pick(a,b) : b28_x87fix(a+b); }
static inline double b28_x87sub(double a, double b){ return (b28_dnan(a)||b28_dnan(b)) ? b28_x87pick(a,b) : b28_x87fix(a-b); }
static inline double b28_x87div(double a, double b){ return (b28_dnan(a)||b28_dnan(b)) ? b28_x87pick(a,b) : b28_x87fix(a/b); }
// __ftol2 (float->int cast with round-toward-zero CW): truncate to int64; NaN/out-of-int64-range -> 0x8000000000000000; low 32 = eax.
static inline int32_t b28_ftol(double x){
    if (!(x >= -9223372036854775808.0 && x < 9223372036854775808.0)) return 0;
    return (int32_t)(int64_t)x;
}

// SSE lane op, x86-exact (dest(first) NaN quieted, else src NaN quieted, else op; invalid -> 0xffc00000). op 0=add,1=sub,2=mul.
static inline bool     b28_fnan(float f){ uint32_t u; memcpy(&u,&f,4); return (u & 0x7fffffffu) > 0x7f800000u; }
static inline uint32_t b28_sse(uint32_t da, uint32_t sb, int op){
    float a, b; memcpy(&a,&da,4); memcpy(&b,&sb,4);
    if (b28_fnan(a)) return da | 0x00400000u;
    if (b28_fnan(b)) return sb | 0x00400000u;
    const float r = (op == 0) ? (a + b) : (op == 1) ? (a - b) : (a * b);
    if (b28_fnan(r)) return 0xffc00000u;
    uint32_t rb; memcpy(&rb,&r,4); return rb;
}
static inline uint32_t b28_sse_add(uint32_t a, uint32_t b){ return b28_sse(a,b,0); }
static inline uint32_t b28_sse_sub(uint32_t a, uint32_t b){ return b28_sse(a,b,1); }
static inline uint32_t b28_sse_mul(uint32_t a, uint32_t b){ return b28_sse(a,b,2); }
// MINPS/MAXPS: dst,src -> (dst<src)?dst:src / (dst>src)?dst:src; a NaN in either OR a ±0 tie -> src wins (hardware).
static inline uint32_t b28_minps(uint32_t dst, uint32_t src){ float a,b; memcpy(&a,&dst,4); memcpy(&b,&src,4); return (a < b) ? dst : src; }
static inline uint32_t b28_maxps(uint32_t dst, uint32_t src){ float a,b; memcpy(&a,&dst,4); memcpy(&b,&src,4); return (a > b) ? dst : src; }
// RSQRTPS/RSQRTSS modeled as EXACT 1.0f/sqrtf(x) per lane (no single HW truth); NaN -> quieted input; negative -> 0xffc00000; +0 -> +inf.
static inline uint32_t b28_rsqrt(uint32_t xb){ float x; memcpy(&x,&xb,4); const float r = 1.0f / sqrtf(x); uint32_t rb; memcpy(&rb,&r,4); return rb; }

// @fnv 0x00cf08c0 ret=u8 chain args=r0x8:pi,r0x8:pi  bhkStream_IsEqual(const VectorArray* arArray1, const VectorArray* arArray2) -> bool(al). __cdecl. SSE. ret 0x0.
// (ret=u8, NOT ret=int: a bool return lives in AL only — the exe leaves garbage in the upper 3 bytes of eax — so the oracle
//  must compare al alone.)
// VectorArray: values@0x0 (pointer to count 16-byte vectors), count@0x4. equal = (count1 == count2); if equal and count>0,
// for each i: delta = values1[i] - values2[i] (dest-first subps); absd = delta & DAT_01017d10 (abs mask 0x7fffffff x4);
// equal = movemask(cmple(absd, bcast(DAT_01017d00 tolerance))) & 0xf == 0xf (all lanes within tolerance). Loop stops early
// once equal goes false. cmple is '<=' (NaN -> false -> lane fails -> equal=0). Lanes unrolled: the movemask&0xf check makes
// a 4->5 loop-bound mutation (lane 4, masked out) un-killable, so there's no lane loop.
uint8_t bhkStream_IsEqual_00cf08c0(fnvg::Mem m, fnvg::gaddr arArray1, fnvg::gaddr arArray2) {
    const int32_t count1 = (int32_t)m.u32(arArray1 + 0x4u);
    const int32_t count2 = (int32_t)m.u32(arArray2 + 0x4u);
    uint8_t equal = (count1 == count2) ? 1u : 0u;          // cmp; sete al
    if (equal == 0) return equal;                          // je (!equal)
    if (count1 <= 0) return equal;                         // test esi,esi; jle -> returns equal (1)
    const V16b28 absMask = m.ld<V16b28>(0x01017d10u);      // movaps [0x1017d10]
    const float tol = m.f32(0x01017d00u);                  // movss [0x1017d00] (tolerance)
    for (int32_t i = 0; i < count1; ++i) {
        if (equal == 0) break;                             // test al,al; je (top of loop)
        const V16b28 a = m.ld<V16b28>(m.u32(arArray1 + 0x0u) + (uint32_t)i * 0x10u);  // values1[i]
        const V16b28 b = m.ld<V16b28>(m.u32(arArray2 + 0x0u) + (uint32_t)i * 0x10u);  // values2[i]
        auto within = [&](int l) -> int {
            const uint32_t absd = b28_sse_sub(a.w[l], b.w[l]) & absMask.w[l];  // |v1-v2| (subps then andps)
            float fa; memcpy(&fa, &absd, 4);
            return (fa <= tol) ? 1 : 0;                     // cmpleps + movmskps (NaN -> false)
        };
        const int bits = within(0) | (within(1) << 1) | (within(2) << 2) | (within(3) << 3);
        equal = ((bits & 0xf) == 0xf) ? 1u : 0u;
    }
    return equal;
}

// @fnv 0x00de47e0 size=0xc0 chain args=r0x1c:fffffpp,r0x40:f,r0x40:f  hkpConstraintDrawer_updateCommonParameters(char* a1, __m128* refLocalToWorld, __m128* attLocalToWorld) -> void. __thiscall (self=ecx). SSE. ret 0xc.
// Pure 16-byte movaps copies (no arithmetic/NaN). pFirst = *(a1+0x18), pSecond = *(a1+0x14); pSrcA = pFirst+0xf0,
// pSrcB = pSecond+0xf0 (each 4 vectors). refLocalToWorld[0..3] = pSrcA[0..3]; attLocalToWorld[0..3] = pSrcB[0..3]. Then the
// this fields are copied back FROM the output buffers (the exe re-reads [eax]/[edx]): this+0x90/0xa0/0xb0 = ref[0/1/2],
// this+0x60/0x70/0x80 = att[0/1/2], this+0x30 = ref[3], this+0x20 = att[3]. Unrolled (a 4->5 loop mutation would be a
// harmless out-of-buffer copy). Order matches the lifted (write ref, write att, then read them back into this).
void hkpConstraintDrawer_updateCommonParameters_00de47e0(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr a1, fnvg::gaddr refLocalToWorld, fnvg::gaddr attLocalToWorld) {
    const fnvg::gaddr pSrcA = m.u32(a1 + 0x18u) + 0xf0u;   // *(a1+0x18) (pFirst) + 0xf0
    const fnvg::gaddr pSrcB = m.u32(a1 + 0x14u) + 0xf0u;   // *(a1+0x14) (pSecond) + 0xf0
    m.st<V16b28>(refLocalToWorld + 0x00u, m.ld<V16b28>(pSrcA + 0x00u));
    m.st<V16b28>(refLocalToWorld + 0x10u, m.ld<V16b28>(pSrcA + 0x10u));
    m.st<V16b28>(refLocalToWorld + 0x20u, m.ld<V16b28>(pSrcA + 0x20u));
    m.st<V16b28>(refLocalToWorld + 0x30u, m.ld<V16b28>(pSrcA + 0x30u));
    m.st<V16b28>(attLocalToWorld + 0x00u, m.ld<V16b28>(pSrcB + 0x00u));
    m.st<V16b28>(attLocalToWorld + 0x10u, m.ld<V16b28>(pSrcB + 0x10u));
    m.st<V16b28>(attLocalToWorld + 0x20u, m.ld<V16b28>(pSrcB + 0x20u));
    m.st<V16b28>(attLocalToWorld + 0x30u, m.ld<V16b28>(pSrcB + 0x30u));
    m.st<V16b28>(self + 0x90u, m.ld<V16b28>(refLocalToWorld + 0x00u));   // this fields copied back from the buffers
    m.st<V16b28>(self + 0xa0u, m.ld<V16b28>(refLocalToWorld + 0x10u));
    m.st<V16b28>(self + 0xb0u, m.ld<V16b28>(refLocalToWorld + 0x20u));
    m.st<V16b28>(self + 0x60u, m.ld<V16b28>(attLocalToWorld + 0x00u));
    m.st<V16b28>(self + 0x70u, m.ld<V16b28>(attLocalToWorld + 0x10u));
    m.st<V16b28>(self + 0x80u, m.ld<V16b28>(attLocalToWorld + 0x20u));
    m.st<V16b28>(self + 0x30u, m.ld<V16b28>(refLocalToWorld + 0x30u));
    m.st<V16b28>(self + 0x20u, m.ld<V16b28>(attLocalToWorld + 0x30u));
}

// @fnv 0x00df3330 ret=int args=r0x20:i,r0x40:f,r0x40:f,i,i,i  Runtime_ProcessEntries(FNVPair8* out, FNVVec16* src, __m128* dst, unsigned index, unsigned n, int count) -> int. __cdecl. SSE. ret 0x0.
// out[index] (8-byte pair): m_uiKey@+0 = n & 0x7fffffff, m_iArrayLength@+4 = count. Then for i in [0,count): dst[n+i] =
// src[n+i] (raw 16-byte copy; the exe round-trips through a dword scratch but it's bit-preserving — no fld/fstp). Returns
// 2*count-2 (lea esi+esi-2). count<=0 skips the loop but still returns 2*count-2. Real 32-bit int return (ret=int, not u8).
// FLAG: the harness must keep index within out, and n+count within the src/dst 0x40 regions.
int32_t Runtime_ProcessEntries_00df3330(fnvg::Mem m, fnvg::gaddr out, fnvg::gaddr src, fnvg::gaddr dst, uint32_t index, uint32_t n, int32_t count) {
    m.st<uint32_t>(out + index * 8u + 0x0u, n & 0x7fffffffu);        // out[index].m_uiKey
    m.st<uint32_t>(out + index * 8u + 0x4u, (uint32_t)count);        // out[index].m_iArrayLength
    const fnvg::gaddr srcBase = src + n * 0x10u;                     // src += n (16-byte elems)
    const fnvg::gaddr dstBase = dst + n * 0x10u;                     // dst + n
    for (int32_t i = 0; i < count; ++i)                             // test esi,esi; jle skip
        m.st<V16b28>(dstBase + (uint32_t)i * 0x10u, m.ld<V16b28>(srcBase + (uint32_t)i * 0x10u));  // dst[n+i] = src[n+i]
    return count + count - 2;                                       // 2*count - 2
}

// @fnv 0x00e0a6c0 size=0x14 ret=x87 args=r0x38:iifffifffffffi  hkpMoppCostFunction_costNumUnBalanced(const Parameters* p) -> float(ST0). __thiscall (self=ecx). x87. ret 0x4.
// diff = m_14@0x14 - m_34@0x34 (int). absDiff = rf(fabs((double)diff)). value = rf(absDiff * m_1c@0x1c). Then on signed
// m_00@0x0 < m_04@0x4: value = rf(value - DAT_0101de30 (double)); value = rf(value * DAT_01034208 (double, =6.0)); if
// (value < 0.0f) return 0.0 (fcom vs 0; NaN -> continue). else: value = rf(value*value). Then value^4 via an x87 chain whose
// v²/v³ stay in double (only the final v⁴ is rf'd): v4 = rf(v * ((v*v)*v)). return rf(v4 * m_10@this+0x10), reloaded as ST0.
// Constants read as doubles by absolute address (fld/fsub/fmul qword). All float arith via b28_x87* for NaN; fabs is host.
double hkpMoppCostFunction_costNumUnBalanced_00e0a6c0(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr p) {
    const int32_t diff = (int32_t)m.u32(p + 0x14u) - (int32_t)m.u32(p + 0x34u);   // m_14 - m_34 (fild of this)
    const float absDiff = rf(fabs((double)diff));                                 // fild; fabs; fstp
    float value = rf(b28_x87mul((double)absDiff, (double)m.f32(p + 0x1cu)));       // * m_1c
    double v;
    if ((int32_t)m.u32(p + 0x0u) < (int32_t)m.u32(p + 0x4u)) {                     // m_00 < m_04 (signed)
        value = rf(b28_x87sub((double)value, m.f64(0x0101de30u)));                 // value - DAT_0101de30
        value = rf(b28_x87mul((double)value, m.f64(0x01034208u)));                 // value * DAT_01034208 (6.0)
        if (value < 0.0f) return 0.0;                                             // fcom vs 0: <0 -> 0.0 (NaN -> continue)
        v = (double)value;
    } else {
        value = rf(b28_x87mul((double)value, (double)value));                      // value²
        v = (double)value;
    }
    const double vv  = b28_x87mul(v, v);                                           // v²
    const double vvv = b28_x87mul(vv, v);                                          // v² * v (dest = v²)
    const double v4  = b28_x87mul(v, vvv);                                         // v * v³ (dest = v)
    const float value4 = rf(v4);
    return (double)rf(b28_x87mul((double)value4, (double)m.f32(self + 0x10u)));    // value^4 * m_10, fld -> ST0
}

// @fnv 0x00aaf2b0 ret=int args=r0x8:f,r0x10:f,r0x8:f  Runtime_UpdateState(float* out, float* mat, float* v) -> gaddr(out). __cdecl. x87. ret 0x0.
// 2x2 matrix * 2-vector. Row stride 8 bytes (shl eax,3): r0 = mat[0]*v0 + mat[4]*v1; r1 = mat[8]*v0 + mat[12]*v1. The two
// PRODUCTS stay in x87 double (NOT rounded) — only the SUM is fstp'd, so each row is rf(x87add(x87mul(.,.), x87mul(.,.)))
// with no rf on the products (faddp dest = the first product). out[0]=r0, out[1]=r1, return out. The dead r0=r1=0.0 init is
// overwritten. Dots computed (from mat/v) before the out stores (reads-before-writes). b28_x87mul/add give NaN-exact.
fnvg::gaddr Runtime_UpdateState_00aaf2b0(fnvg::Mem m, fnvg::gaddr out, fnvg::gaddr mat, fnvg::gaddr v) {
    const double v0 = (double)m.f32(v + 0x0u);
    const double v1 = (double)m.f32(v + 0x4u);
    const float r0 = rf(b28_x87add(b28_x87mul((double)m.f32(mat + 0x0u), v0),       // mat[0]*v0 + mat[4]*v1
                                   b28_x87mul((double)m.f32(mat + 0x4u), v1)));
    const float r1 = rf(b28_x87add(b28_x87mul((double)m.f32(mat + 0x8u), v0),       // mat[8]*v0 + mat[12]*v1
                                   b28_x87mul((double)m.f32(mat + 0xcu), v1)));
    m.st<float>(out + 0x0u, r0);
    m.st<float>(out + 0x4u, r1);
    return out;
}

// @fnv 0x00b12790 size=0xc  LocalVec::Normalize() -> void. __thiscall (self=ecx). x87 + CRT sqrt. ret 0x0.
// x@0x0,y@0x4,z@0x8. sumSq = x*x + y*y + z*z (products/sums stay in x87 double; ONLY the final sum is rf'd to float).
// sqrtVal = rf(sqrt((double)sumSq)) — the exe rounds sumSq to float, reloads as double, then calls 0xec6054 (host sqrt).
// invSqrt = rf(1.0 / (double)sqrtVal) (fdivrp, dest=1.0). Then x/y/z *= invSqrt, each re-read from memory and rf'd. The
// reference lifts the sqrt call as host sqrt(), so the same g++/libm is bit-exact. All float arith via b28_x87*.
void LocalVec_Normalize_00b12790(fnvg::Mem m, fnvg::gaddr self) {
    const double x = (double)m.f32(self + 0x0u);
    const double y = (double)m.f32(self + 0x4u);
    const double z = (double)m.f32(self + 0x8u);
    const float sumSq   = rf(b28_x87add(b28_x87add(b28_x87mul(x, x), b28_x87mul(y, y)), b28_x87mul(z, z)));
    const float sqrtVal = rf(sqrt((double)sumSq));                       // fstp qword; call 0xec6054 (sqrt); fstp float
    const float invSqrt = rf(b28_x87div(1.0, (double)sqrtVal));          // fld1; fdivrp -> 1.0 / sqrtVal
    m.st<float>(self + 0x0u, rf(b28_x87mul((double)m.f32(self + 0x0u), (double)invSqrt)));   // x *= invSqrt
    m.st<float>(self + 0x4u, rf(b28_x87mul((double)m.f32(self + 0x4u), (double)invSqrt)));   // y *= invSqrt
    m.st<float>(self + 0x8u, rf(b28_x87mul((double)m.f32(self + 0x8u), (double)invSqrt)));   // z *= invSqrt
}

// @fnv 0x00cf5ea0 size=0xc0 ret=int  Owner::InitializePhysicsFields() -> gaddr(this). __thiscall (self=ecx). x87+SSE. ret 0x0.
// hkpRigidBodyCinfo ctor: constant stores only. Zero vectors at 0x10/0x30/0x40/0x50/0x60/0x70/0x80; rotation@0x20 =
// identityRotation (DAT_010c71b0); then axis diagonals axisX.x@0x50=axisY.y@0x64=axisZ.z@0x78=1.0 (set AFTER their vectors
// are zeroed). Scalars: mass@0x90=1, drag@0x94=0, tolerance@0x98=0.05, friction@0x9c=1, restitution@0xa0=0.5, damping@0xa4=
// 0.4, maxSpeed@0xa8=maxAngularSpeed@0xac=200, limit@0xb0=-1; bytes enabled@0xb4=awake@0xb5=active@0xc=1, mode@0xb6=2,
// group@0xb7=0xff, flag0..3@0xb8..0xbb=0; mask@0xe=0xffff (u16); unk00/04/08=0 (int). Float constants read by address to
// match the fld dword loads. Return this. All stores distinct/observable -> explicit (mutation-robust).
fnvg::gaddr InitializePhysicsFields_00cf5ea0(fnvg::Mem m, fnvg::gaddr self) {
    V16b28 zero{};
    m.st<V16b28>(self + 0x10u, zero);                       // position = 0
    m.st<V16b28>(self + 0x20u, m.ld<V16b28>(0x010c71b0u));  // rotation = identityRotation
    m.st<V16b28>(self + 0x30u, zero);                       // velocity = 0
    m.st<V16b28>(self + 0x40u, zero);                       // angularVelocity = 0
    m.st<V16b28>(self + 0x50u, zero);                       // axisX = 0
    m.st<V16b28>(self + 0x60u, zero);                       // axisY = 0
    m.st<V16b28>(self + 0x70u, zero);                       // axisZ = 0
    m.st<float>(self + 0x50u, 1.0f);                        // axisX.x = 1
    m.st<float>(self + 0x64u, 1.0f);                        // axisY.y = 1
    m.st<float>(self + 0x78u, 1.0f);                        // axisZ.z = 1
    m.st<uint8_t>(self + 0xb4u, 1u);                        // enabled = 1
    m.st<float>(self + 0x90u, 1.0f);                        // mass = 1
    m.st<V16b28>(self + 0x80u, zero);                       // translation = 0
    m.st<float>(self + 0x94u, 0.0f);                        // drag = 0
    m.st<float>(self + 0x98u, m.f32(0x010181bcu));          // tolerance = 0.05
    m.st<float>(self + 0x9cu, 1.0f);                        // friction = 1
    m.st<float>(self + 0xa0u, m.f32(0x01016248u));          // restitution = 0.5
    m.st<float>(self + 0xa4u, m.f32(0x010231a8u));          // damping = 0.4
    m.st<float>(self + 0xa8u, m.f32(0x0102226cu));          // maxSpeed = 200
    m.st<float>(self + 0xacu, m.f32(0x0102226cu));          // maxAngularSpeed = 200
    m.st<float>(self + 0xb0u, m.f32(0x01012054u));          // limit = -1
    m.st<uint8_t>(self + 0xb5u, 1u);                        // awake = 1
    m.st<uint8_t>(self + 0xcu,  1u);                        // active = 1
    m.st<uint16_t>(self + 0xeu, 0xffffu);                   // mask = 0xffff
    m.st<uint8_t>(self + 0xb6u, 2u);                        // mode = 2
    m.st<uint8_t>(self + 0xb7u, 0xffu);                     // group = 0xff
    m.st<uint32_t>(self + 0x0u, 0u);                        // unk00 = 0
    m.st<uint32_t>(self + 0x4u, 0u);                        // unk04 = 0
    m.st<uint32_t>(self + 0x8u, 0u);                        // unk08 = 0
    m.st<uint8_t>(self + 0xb8u, 0u);                        // flag0 = 0
    m.st<uint8_t>(self + 0xb9u, 0u);                        // flag1 = 0
    m.st<uint8_t>(self + 0xbau, 0u);                        // flag2 = 0
    m.st<uint8_t>(self + 0xbbu, 0u);                        // flag3 = 0
    return self;
}

// @fnv 0x00cf89c0 size=0x2c ret=x87  Sim::GetClampedSimulationTime() -> float(ST0). __thiscall (self=ecx). x87. ret 0x0.
// Fields: m_currentPsi@0x18, m_simUntil@0x20, m_frameMarkerPsiSnap@0x24. -1.0 sentinel.
//   if (m_simUntil != -1.0) { if (fabs(m_simUntil - m_currentPsi) < snap) m_simUntil = m_currentPsi; }  // write-back to 0x20
//   retVal = (m_simUntil == -1.0) ? m_currentPsi : min2(m_currentPsi, m_simUntil); return retVal.
// All compares are the fcom + (test ah,{0x44|0x41}) + (jnp|jne) idiom and map to plain C (!=/==/>; NaN -> the C-false
// branch, matching the exe: != -1.0 enters on NaN, snap>|diff| skips on NaN, ==-1.0 goes to min2 on NaN). min2 keeps
// m_simUntil on <=/equal/unordered. diff via b28_x87sub (rf'd), fabs host. self+0x20 re-read each use (it may be updated).
double GetClampedSimulationTime_00cf89c0(fnvg::Mem m, fnvg::gaddr self) {
    if (m.f32(self + 0x20u) != -1.0f) {                                   // fcom -1.0,m_simUntil; jnp (==-1.0 skips)
        const float diff = rf(b28_x87sub((double)m.f32(self + 0x20u), (double)m.f32(self + 0x18u)));  // m_simUntil - m_currentPsi
        const float absDiff = rf(fabs((double)diff));                     // fabs
        if (m.f32(self + 0x24u) > absDiff)                                // snap > |diff|  (NaN -> false -> skip)
            m.st<float>(self + 0x20u, m.f32(self + 0x18u));               // m_simUntil = m_currentPsi
    }
    if (m.f32(self + 0x20u) == -1.0f)                                     // fcomp -1.0,m_simUntil; jnp (==-1.0)
        return (double)m.f32(self + 0x18u);                              // retVal = m_currentPsi
    const float cp = m.f32(self + 0x18u);                                // min2(m_currentPsi, m_simUntil):
    const float su = m.f32(self + 0x20u);
    return (su > cp) ? (double)cp : (double)su;                          // m_simUntil > m_currentPsi ? m_currentPsi : m_simUntil
}

// @fnv 0x00d6b330 regs=esi,stack args=r0x10:f,f  ClampVectorLength(Vec4Clamp* apVec, float maxLen) -> void. __cdecl (custom: apVec=esi). SSE+x87. ret 0x0.
// v = apVec->m_vComponents. fLenSq = (SSE, single) vSq.z + (vSq.y + vSq.x), vSq = v*v (mulps), sums via addss (lane 0). maxSq
// = rf(maxLen*maxLen) (x87). If fLenSq > maxSq (fcomp maxSq,fLenSq; test ah,0x5; jp -> no-clamp on <=/equal/unordered, so
// plain C '>' with NaN->no clamp): s = rf(maxLen / sqrt(fLenSq)) = rf((rf(1/rf(sqrt(fLenSq)))) * maxLen) [the exe: sqrt
// (0xec6040, host), fld1/fdivrp, fmul maxLen]; apVec = s(broadcast) * v (mulps, all 4 lanes). Lanes unrolled (mutation gate).
void ClampVectorLength_00d6b330(fnvg::Mem m, fnvg::gaddr apVec, float maxLen) {
    const V16b28 v = m.ld<V16b28>(apVec);
    const uint32_t sq0 = b28_sse_mul(v.w[0], v.w[0]);                       // vSq.x
    const uint32_t sq1 = b28_sse_mul(v.w[1], v.w[1]);                       // vSq.y
    const uint32_t sq2 = b28_sse_mul(v.w[2], v.w[2]);                       // vSq.z
    const uint32_t lenSqBits = b28_sse_add(sq2, b28_sse_add(sq1, sq0));     // vSq.z + (vSq.y + vSq.x)
    const float maxSq = rf(b28_x87mul((double)maxLen, (double)maxLen));     // maxLen * maxLen
    float fLenSq; memcpy(&fLenSq, &lenSqBits, 4);
    if (fLenSq > maxSq) {                                                   // clamp (NaN -> false -> no clamp)
        const float sqrtVal = rf(sqrt((double)fLenSq));                     // call 0xec6040 (host sqrt)
        const float invLen  = rf(b28_x87div(1.0, (double)sqrtVal));         // 1.0 / sqrtVal
        const float s       = rf(b28_x87mul((double)invLen, (double)maxLen)); // invLen * maxLen
        uint32_t sb; memcpy(&sb, &s, 4);
        V16b28 out;
        out.w[0] = b28_sse_mul(sb, v.w[0]);                                 // s * v (dest = s_broadcast)
        out.w[1] = b28_sse_mul(sb, v.w[1]);
        out.w[2] = b28_sse_mul(sb, v.w[2]);
        out.w[3] = b28_sse_mul(sb, v.w[3]);
        m.st<V16b28>(apVec, out);
    }
}

// @fnv 0x00ddced0 noself ret=int args=r0x4:i,r0x50:f,r0x50:f  ForwardCall(hkBool* sret, const hkpTriangleShape& kA, const hkpTriangleShape& kB) -> gaddr(sret). __cdecl. SSE. ret 0x0.
// (noself: the decomp declares this as a method hkUtilDDCE::ForwardCall, so without it the harness prepends a `this` in ecx
//  and the port gets "too many arguments"; but the exe is actually __cdecl with no this — noself tells the harness to skip it.)
// result = WeldingVectorsEqual3(A.vertexA,B.vertexA) && (..vertexB@0x30..) && (..vertexC@0x40..). Each equal3: delta =
// A.v - B.v (dest-first subps), absd = delta & DAT_01017d10 (abs mask), and the 3 lanes x/y/z (movemask & 7 == 7) must all
// have |delta| <= DAT_01017d00 (tolerance, cmpleps, NaN->false). Short-circuits on the first failing vertex (the exe jne's
// out), matching its read pattern. Lanes unrolled (the movemask&7 masks lane 3, so a lane-loop 3->4 mutation is un-killable).
// hkBool via a hidden sret pointer: because args= is given, the harness does NOT synthesize the sret, so it is an explicit
// first arg (sret@[ebp+8], kA@[ebp+0xc], kB@[ebp+0x10]). Write ONLY the byte (mov byte [eax],al) so the other 3 bytes of the
// sret dword keep the harness fill (both sides match), and return sret (eax = the pointer, as the exe does).
fnvg::gaddr ForwardCall_00ddced0(fnvg::Mem m, fnvg::gaddr sret, fnvg::gaddr kA, fnvg::gaddr kB) {
    const V16b28 mask = m.ld<V16b28>(0x01017d10u);     // abs mask {0x7fffffff x4}
    const float tol = m.f32(0x01017d00u);              // tolerance
    auto equal3 = [&](uint32_t off) -> bool {
        const V16b28 a = m.ld<V16b28>(kA + off);
        const V16b28 b = m.ld<V16b28>(kB + off);
        auto within = [&](int l) -> bool {
            const uint32_t absd = b28_sse_sub(a.w[l], b.w[l]) & mask.w[l];   // |A.v - B.v|
            float fa; memcpy(&fa, &absd, 4);
            return fa <= tol;                                               // cmpleps lane (NaN -> false)
        };
        return within(0) && within(1) && within(2);                        // movemask & 7 == 7
    };
    const bool result = equal3(0x20u) && equal3(0x30u) && equal3(0x40u);   // vertexA && vertexB && vertexC
    m.st<uint8_t>(sret, result ? 1u : 0u);                                 // mov byte [sret], al — ONLY the byte
    return sret;                                                           // eax = sret
}

// @fnv 0x00648d70 args=r0x4:f,r0x4:f,r0x4:f,f,f,i  ComputeInjuryEffectScalars(float* afResistanceTime, float* afMagnitude, float* afMouseScalar, float afInjuryPercent, float afPainPercent, int aiMedicineSkill) -> void. __cdecl. x87. ret 0x0.
// All-double arithmetic; only the final store rounds to float (rf). Constants (double qword loads): g_d100@0x1017a40=100.0,
// 0.7@0x104ee98, 0.2@0x1018a90, 0.1@0x101ffa0. skill = (double)(int)aiMedicineSkill (fild).
//   *afResistanceTime = *afMouseScalar = ((skill/100 * 0.7) + ((1-inj)*0.2)) + ((1-pain)*0.1)   (left-assoc, exe recomputes
//     the mouse value identically — same bits, so computed once); *afMagnitude = (((100-skill)/100 * 0.7) + (inj*0.2)) +
//     (pain*0.1). Stores in the exe order (resistance, magnitude, mouse). Operand order preserved for NaN via b28_x87*.
void ComputeInjuryEffectScalars_00648d70(fnvg::Mem m, fnvg::gaddr afResistanceTime, fnvg::gaddr afMagnitude, fnvg::gaddr afMouseScalar,
                                         float afInjuryPercent, float afPainPercent, int32_t aiMedicineSkill) {
    const double skill = (double)aiMedicineSkill;        // fild
    const double g100 = m.f64(0x01017a40u);              // 100.0
    const double c7 = m.f64(0x0104ee98u);                // 0.7
    const double c2 = m.f64(0x01018a90u);                // 0.2
    const double c1 = m.f64(0x0101ffa0u);                // 0.1
    const double inj = (double)afInjuryPercent, pain = (double)afPainPercent;
    const float resist = rf(b28_x87add(b28_x87add(
        b28_x87mul(b28_x87div(skill, g100), c7),         // skill/100 * 0.7
        b28_x87mul(b28_x87sub(1.0, inj), c2)),           // (1-inj) * 0.2
        b28_x87mul(b28_x87sub(1.0, pain), c1)));         // (1-pain) * 0.1
    m.st<float>(afResistanceTime, resist);
    const float mag = rf(b28_x87add(b28_x87add(
        b28_x87mul(b28_x87div(b28_x87sub(g100, skill), g100), c7),  // (100-skill)/100 * 0.7
        b28_x87mul(inj, c2)),                            // inj * 0.2
        b28_x87mul(pain, c1)));                          // pain * 0.1
    m.st<float>(afMagnitude, mag);
    m.st<float>(afMouseScalar, resist);                  // identical to resistance
}

// @fnv 0x00800a00 size=0x200 ret=u8 args=i,r0x4:f  GetRatioByIndex(unsigned uiIndex, float* pfOut) -> bool. __thiscall (self=ecx). x87. ret 0x8.
// if (this[uiIndex + 0x1ac] (byte) != 0): denom = this[4*uiIndex + 0x1bc] (u32); *pfOut = rf(denom>0 ? (double)numer /
// (double)denom : 0.0) with numer = this[4*uiIndex + 0x1fc] (u32), both converted via fild QWORD (zero-extended, exact for
// u32); return true. else *pfOut = -1.0 (DAT_01012054); return false. NOTE: the byte uses +uiIndex, the dwords use +4*uiIndex.
// `denom > 0` is unsigned (jbe == 0 -> the 0.0 branch). FLAG: uiIndex is unbounded — the harness must keep the three
// accesses (byte @ 0x1ac+i, dwords @ 0x1bc+4i / 0x1fc+4i) inside the self region.
uint8_t GetRatioByIndex_00800a00(fnvg::Mem m, fnvg::gaddr self, uint32_t uiIndex, fnvg::gaddr pfOut) {
    if (m.u8(self + uiIndex + 0x1acu) != 0) {                           // byte flag
        const uint32_t denom = m.u32(self + uiIndex * 4u + 0x1bcu);
        double ratio;
        if (denom > 0u) {                                              // unsigned: != 0
            const uint32_t numer = m.u32(self + uiIndex * 4u + 0x1fcu);
            ratio = (double)numer / (double)denom;                     // fild qword / fild qword / fdivp (no NaN; denom>0)
        } else {
            ratio = 0.0;
        }
        m.st<float>(pfOut, rf(ratio));                                 // fstp dword
        return 1u;
    }
    m.st<float>(pfOut, m.f32(0x01012054u));                            // -1.0
    return 0u;
}

// @fnv 0x00c31e90 size=0x1c ret=u8 args=r0x1c:f  Point3ParameterData::Equals(const Point3ParameterData& kData) -> bool. __thiscall (self=ecx). x87. ret 0x4.
// PLAIN bool (al, ret=u8 — NOT hkBool/sret; the exe returns al and ret 0x4). Equal iff all 6 floats @0x0/0x4/0x8/0xc/0x10/
// 0x14 are ordered-equal AND the 2 u16s @0x18/0x1a are equal. Each float uses fucompp + test ah,0x44 + jp, which returns
// false on less/greater/UNORDERED — exactly C `a != b` (NaN -> not equal -> false). Short-circuits on the first mismatch,
// matching the exe's jp/jne-out read pattern. FLAG: harness coverage of the true path needs this==kData sometimes.
uint8_t Point3ParameterData_Equals_00c31e90(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr kData) {
    if (m.f32(self + 0x00u) != m.f32(kData + 0x00u)) return 0u;   // m_kValue.x
    if (m.f32(self + 0x04u) != m.f32(kData + 0x04u)) return 0u;   // m_kValue.y
    if (m.f32(self + 0x08u) != m.f32(kData + 0x08u)) return 0u;   // m_kValue.z
    if (m.f32(self + 0x0cu) != m.f32(kData + 0x0cu)) return 0u;   // m_fXValue
    if (m.f32(self + 0x10u) != m.f32(kData + 0x10u)) return 0u;   // m_fYValue
    if (m.f32(self + 0x14u) != m.f32(kData + 0x14u)) return 0u;   // m_fZValue
    if (m.u16(self + 0x18u) != m.u16(kData + 0x18u)) return 0u;   // m_usFirstValue
    if (m.u16(self + 0x1au) != m.u16(kData + 0x1au)) return 0u;   // m_usSecondValue
    return 1u;
}

// @fnv 0x00c7f7a0 size=0x10 args=r0x30:f,r0x10:f  hkVector4::SetTransformedPoint(const hkQsTransform& a, const hkVector4& b) -> void. __thiscall (self=ecx, out). SSE. ret 0x8.
// a: translation@0x0, rotation(quaternion q)@0x10, scale@0x20 (each 16-byte). d = scale * b (scaled dir). Quaternion rotate
// (SetRotatedDirection), then *this = translation + 2*ret. All dest-first SSE (b28_sse_*), operand order taken from the lifted:
//   p = q*d; idd = p.z + (p.y + p.x) (addss, lane 0); qreal = q.w (broadcast); cross = (q.c9 * d.d2) - (q.d2 * d.c9);
//   ret = (cross*qreal) + ( ((qreal*qreal + DAT_010c71e0) * d) + (idd * q) );  out = translation + (ret + ret).
// Lanes fully unrolled (all 4 are observable output, so a 4->5 lane-loop mutation would be un-killable). c9/d2 = the two
// shufps index perms. DAT read by absolute address.
void hkVector4_SetTransformedPoint_00c7f7a0(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr a, fnvg::gaddr b) {
    const V16b28 q     = m.ld<V16b28>(a + 0x10u);   // rotation quaternion
    const V16b28 scale = m.ld<V16b28>(a + 0x20u);
    const V16b28 trans = m.ld<V16b28>(a + 0x00u);
    const V16b28 bv    = m.ld<V16b28>(b);
    const V16b28 DAT   = m.ld<V16b28>(0x010c71e0u);
    V16b28 d;                                        // d = scale * b (mulps scale,b)
    d.w[0] = b28_sse_mul(scale.w[0], bv.w[0]); d.w[1] = b28_sse_mul(scale.w[1], bv.w[1]);
    d.w[2] = b28_sse_mul(scale.w[2], bv.w[2]); d.w[3] = b28_sse_mul(scale.w[3], bv.w[3]);
    // imagDotDir = (q*d).z + ((q*d).y + (q*d).x)   (addss chain, lane 0)
    const uint32_t p0 = b28_sse_mul(q.w[0], d.w[0]), p1 = b28_sse_mul(q.w[1], d.w[1]), p2 = b28_sse_mul(q.w[2], d.w[2]);
    const uint32_t idd = b28_sse_add(p2, b28_sse_add(p1, p0));
    const uint32_t qreal = q.w[3];                   // shufps q,0xff broadcast
    static const int c9[4] = {1, 2, 0, 3};           // shufps imm 0xc9 perm
    static const int d2[4] = {2, 0, 1, 3};           // shufps imm 0xd2 perm
    auto lane = [&](int l) -> uint32_t {
        const uint32_t cross = b28_sse_sub(b28_sse_mul(q.w[c9[l]], d.w[d2[l]]),   // q.c9 * d.d2
                                           b28_sse_mul(q.w[d2[l]], d.w[c9[l]]));  // q.d2 * d.c9
        const uint32_t crossQreal = b28_sse_mul(cross, qreal);                   // cross * qreal
        const uint32_t qqD = b28_sse_add(b28_sse_mul(qreal, qreal), DAT.w[l]);   // qreal*qreal + DAT
        const uint32_t termA = b28_sse_mul(qqD, d.w[l]);                         // (qreal²+DAT) * d
        const uint32_t termB = b28_sse_mul(idd, q.w[l]);                         // idd * q
        const uint32_t ret = b28_sse_add(crossQreal, b28_sse_add(termA, termB));
        const uint32_t ret2 = b28_sse_add(ret, ret);                            // 2*ret
        return b28_sse_add(trans.w[l], ret2);                                   // translation + 2*ret
    };
    V16b28 out;
    out.w[0] = lane(0); out.w[1] = lane(1); out.w[2] = lane(2); out.w[3] = lane(3);
    m.st<V16b28>(self, out);
}

// @fnv 0x00ce0110 noself args=r0x10:f  hkaLookAtIkSolver_cartesianFromSpherical(float* v) -> void. __cdecl. x87 + CRT cos/sin. ret 0x0.
// Spherical -> cartesian. x=v[0], y=v[1], z=v[2] (each fld/fstp, sNaN-quieted). a = rf(cos(z)*x); p = rf(cos(y)*a); q =
// rf(sin(y)*a); r = rf(sin(z)*x) — each cos/sin result is rf'd to float then reloaded, and each product is dest-first (the
// transcendental first). v = {p, q, r, 0.0} stored as one movaps. cos=0xec9f70, sin=0xeca0a0 (recomp lifts as host cos/sin
// on the double-promoted angle, so same g++/libm is bit-exact). The 0.0 lane is DAT_01011d78 (the 0.0f source). __cdecl free
// function declared method-style in the decomp -> noself.
void hkaLookAtIkSolver_cartesianFromSpherical_00ce0110(fnvg::Mem m, fnvg::gaddr v) {
    const float x = rf((double)m.f32(v + 0x0u));                      // volatile x (fld/fstp)
    const float y = rf((double)m.f32(v + 0x4u));
    const float z = rf((double)m.f32(v + 0x8u));
    const float cosZ = rf(cos((double)z));
    const float a    = rf(b28_x87mul((double)cosZ, (double)x));       // cos(z) * x
    const float cosY = rf(cos((double)y));
    const float p    = rf(b28_x87mul((double)cosY, (double)a));       // cos(y) * a
    const float sinY = rf(sin((double)y));
    const float q    = rf(b28_x87mul((double)sinY, (double)a));       // sin(y) * a
    const float sinZ = rf(sin((double)z));
    const float r    = rf(b28_x87mul((double)sinZ, (double)x));       // sin(z) * x
    const float zero = m.f32(0x01011d78u);                           // 0.0f source
    V16b28 out;
    memcpy(&out.w[0], &p, 4); memcpy(&out.w[1], &q, 4); memcpy(&out.w[2], &r, 4); memcpy(&out.w[3], &zero, 4);
    m.st<V16b28>(v, out);                                            // movaps {p,q,r,0.0}
}

}  // namespace fnvg::hand
