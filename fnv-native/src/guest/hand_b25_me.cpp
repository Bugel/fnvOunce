// Guest-layout hand-port batch 25 (Claude's set) — ported x86-EXACT from the start (option B): SSE dest-first NaN +
// 0xffc00000 default; x87 larger-significand NaN (tie->dest) + 0xfff8... default; fistp per control word; never-cache.
// Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch25.md. x87 in host double, rf() at fstp dword. -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>
#include <string.h>

namespace fnvg::hand {

using fnvg::rf;

struct V16b25 { uint32_t w[4]; };

// x87 x86-exact binary op (larger significand of two NaNs, tie -> dest/left; one NaN -> it; invalid -> 0xfff8...).
static inline bool   b25_dnan(double d){ uint64_t u; memcpy(&u,&d,8); return (u & 0x7fffffffffffffffull) > 0x7ff0000000000000ull; }
static inline double b25_x87pick(double a, double b){
    uint64_t ba, bv; memcpy(&ba,&a,8); memcpy(&bv,&b,8);
    const bool na = b25_dnan(a), nb = b25_dnan(b);
    uint64_t w = (na && nb) ? (((bv & 0x000fffffffffffffull) > (ba & 0x000fffffffffffffull)) ? bv : ba)
                            : (na ? ba : bv);
    w |= 0x0008000000000000ull;
    double r; memcpy(&r,&w,8); return r;
}
static inline double b25_x87fix(double r){ if (b25_dnan(r)){ uint64_t w=0xfff8000000000000ull; double d; memcpy(&d,&w,8); return d; } return r; }
static inline double b25_x87mul(double a, double b){ return (b25_dnan(a)||b25_dnan(b)) ? b25_x87pick(a,b) : b25_x87fix(a*b); }
static inline double b25_x87add(double a, double b){ return (b25_dnan(a)||b25_dnan(b)) ? b25_x87pick(a,b) : b25_x87fix(a+b); }
static inline double b25_x87sub(double a, double b){ return (b25_dnan(a)||b25_dnan(b)) ? b25_x87pick(a,b) : b25_x87fix(a-b); }
static inline double b25_x87div(double a, double b){ return (b25_dnan(a)||b25_dnan(b)) ? b25_x87pick(a,b) : b25_x87fix(a/b); }

// SSE lane op, x86-exact (dest(first) NaN quieted, else src NaN quieted, else op; invalid -> 0xffc00000). op 0=add,1=sub,2=mul.
static inline bool     b25_fnan(float f){ uint32_t u; memcpy(&u,&f,4); return (u & 0x7fffffffu) > 0x7f800000u; }
static inline uint32_t b25_sse(uint32_t da, uint32_t sb, int op){
    float a, b; memcpy(&a,&da,4); memcpy(&b,&sb,4);
    if (b25_fnan(a)) return da | 0x00400000u;
    if (b25_fnan(b)) return sb | 0x00400000u;
    const float r = (op == 0) ? (a + b) : (op == 1) ? (a - b) : (a * b);
    if (b25_fnan(r)) return 0xffc00000u;
    uint32_t rb; memcpy(&rb,&r,4); return rb;
}
static inline uint32_t b25_sse_mul(uint32_t a, uint32_t b){ return b25_sse(a,b,2); }
static inline uint32_t b25_sse_add(uint32_t a, uint32_t b){ return b25_sse(a,b,0); }

// @fnv 0x00b3c5a0 ret=x87  ComputeRootOfSumSquares() -> float(ST0). __thiscall (self=ecx). x87. ret 0x0.
// data inline @this+0, count @this+0x14. fSum=0; for i<count: fSum = rf(data[i]*data[i] + fSum) (x87 double, rf each iter,
// data[i]^2 first operand). return rf(sqrt((double)fSum)) — sqrt is called on the double-promoted float fSum, fstp dword
// rounds. count re-read each iteration (never-cache; this is not written by the loop but matches the exe).
float ComputeRootOfSumSquares_00b3c5a0(fnvg::Mem m, fnvg::gaddr self) {
    float fSum = 0.0f;
    for (int32_t i = 0; i < (int32_t)m.u32(self + 0x14u); ++i) {        // cmp edx,[ecx+0x14] (signed jge)
        const double d = (double)m.f32(self + (uint32_t)i * 4u);        // data[i]
        fSum = rf(b25_x87add(b25_x87mul(d, d), (double)fSum));          // data[i]*data[i] + fSum (sq first)
    }
    return rf(sqrt((double)fSum));                                      // fld fSum; sqrt(double); fstp dword
}

// @fnv 0x00c8cdf0 size=0xc0 args=f  bhkRigidBodyCinfo_Scale(float afScale) -> void. __thiscall (self=ecx). x87+SSE. ret 0x4.
// scale3 = rf(afScale*afScale*afScale) (x87, stored/reloaded as float). this->unkA0[4] @0xa0 (SSE) = broadcast(afScale) *
// unkA0 (mulps dest=broadcast). Then 3-iter loop (eax=this+0x80, +4 each) — replicating the exe's exact eax arithmetic:
//   v1=[eax-0x10]; eax+=4; [eax-0x14]=v1*scale3; v2=[eax-0x4]; [eax-0x4]=v2*scale3; [eax+0xc]=scale3*[eax+0xc].
// Finally this->unkB0 @0xb0 = afScale * unkB0 (dest=afScale). All x87 muls larger-significand, the SSE mulps dest-first.
void bhkRigidBodyCinfo_Scale_00c8cdf0(fnvg::Mem m, fnvg::gaddr self, float afScale) {
    const double a = (double)afScale;
    const float scale3 = rf(b25_x87mul(b25_x87mul(a, a), a));          // afScale^3, fstp/fld -> float
    uint32_t afb; memcpy(&afb, &afScale, 4);                           // movss afScale broadcast bits
    for (int l = 0; l < 4; ++l)                                        // unkA0 = broadcast(afScale) * unkA0 (mulps dest=bcast)
        m.st<uint32_t>(self + 0xa0u + (uint32_t)l * 4u, b25_sse_mul(afb, m.u32(self + 0xa0u + (uint32_t)l * 4u)));
    fnvg::gaddr eax = self + 0x80u;
    for (int edx = 3; edx > 0; --edx) {
        const double v1 = (double)m.f32(eax - 0x10u);                  // fld [eax-0x10]
        eax += 4u;                                                     // add eax, 4
        m.st<float>(eax - 0x14u, rf(b25_x87mul(v1, (double)scale3)));  // [eax-0x14] = v1 * scale3
        const double v2 = (double)m.f32(eax - 0x4u);                   // fld [eax-0x4]
        m.st<float>(eax - 0x4u, rf(b25_x87mul(v2, (double)scale3)));   // [eax-0x4] = v2 * scale3
        m.st<float>(eax + 0xcu, rf(b25_x87mul((double)scale3, (double)m.f32(eax + 0xcu))));  // scale3 * [eax+0xc]
    }
    m.st<float>(self + 0xb0u, rf(b25_x87mul(a, (double)m.f32(self + 0xb0u))));   // unkB0 = afScale * unkB0
}

// @fnv 0x00dfb2d0 size=0x40 ptrs=0x14 args=i  FUN_00dfb2d0::ctor(int flag) -> void. __thiscall (self=ecx). no FP. ret 0x4.
// Int/pointer stores gated on flag (the m_bFinishing value): this[0] is set to a series of DAT consts; this[0xc]/[0x10]
// conditionally when flag != 0; and when flag == 1, copies from this->unk14@0x14's object. No arithmetic.
void FUN_00dfb2d0_ctor_00dfb2d0(fnvg::Mem m, fnvg::gaddr self, int32_t flag) {
    m.st<uint32_t>(self + 0x0u, 0x010305a8u);
    if (flag != 0) m.st<uint32_t>(self + 0xcu, 0u);
    m.st<uint32_t>(self + 0x0u, 0x010ce3c8u);
    if (flag != 0) { m.st<uint32_t>(self + 0xcu, 0x8u); m.st<uint8_t>(self + 0x10u, 0x2u); }
    m.st<uint32_t>(self + 0x0u, 0x010d0d70u);
    if (flag != 0) m.st<uint8_t>(self + 0x10u, 0u);
    m.st<uint32_t>(self + 0x0u, 0x010d0dacu);
    m.st<uint32_t>(self + 0x30u, 0x010c6fd0u);
    if (flag == 1) {
        const fnvg::gaddr p = m.u32(self + 0x14u);                      // this->unk14
        m.st<uint32_t>(self + 0xcu, 0xau);
        m.st<V16b25>(self + 0x20u, m.ld<V16b25>(p + 0x10u));           // movaps [p+0x10] -> this[0x20]
        m.st<uint32_t>(self + 0x18u, m.u32(p + 0x20u));
        m.st<uint32_t>(self + 0x1cu, m.u32(p + 0x24u));
    }
}

// @fnv 0x006492a0 ret=x87 args=f,f  MagicFormulas_GetMagicTargetResistance(float a, float b) -> float(ST0). __cdecl. x87. ret 0x0.
// g_d100 = DAT_01017a40 (qword, 100.0). if (a >= g_d100 || b >= g_d100) return 0.0 (NaN a/b -> not >=, continue). else:
// fNormA = rf(a/100), fNormB = rf(b/100); result = rf(1 - ((1 - fNormA)*fNormB + fNormA)) — the inner chain is x87 double
// (one rf at the end). All x87 larger-significand.
float MagicFormulas_GetMagicTargetResistance_006492a0(fnvg::Mem m, float a, float b) {
    const double g100 = m.f64(0x01017a40u);
    if ((double)a >= g100 || (double)b >= g100) return 0.0f;           // fcomp; NaN -> false -> continue
    const float fNormA = rf(b25_x87div((double)a, g100));
    const float fNormB = rf(b25_x87div((double)b, g100));
    const double t1 = b25_x87sub(1.0, (double)fNormA);                 // 1 - fNormA (fsubrp, 1.0 dest)
    const double t2 = b25_x87mul(t1, (double)fNormB);                  // * fNormB
    const double t3 = b25_x87add(t2, (double)fNormA);                  // + fNormA
    return rf(b25_x87sub(1.0, t3));                                    // 1 - t3
}

// @fnv 0x00937810 ret=x87 args=f,f,i  ClampSumByMode(float a, float b, int mode) -> float(ST0). __cdecl. x87. ret 0x0.
// result = rf(a + b) (a first). _gModifierZero = DAT_01012060 (0.0). mode 0: if (result > 0) result = 0. mode 1: if
// (result < 0) result = 0. default: unchanged. NaN result -> neither compare fires -> result stays NaN. return result.
float ClampSumByMode_00937810(fnvg::Mem m, float a, float b, int32_t mode) {
    float result = rf(b25_x87add((double)a, (double)b));              // a + b (a dest)
    const double z = m.f64(0x01012060u);                             // _gModifierZero (0.0)
    if (mode == 0) { if ((double)result > z) result = 0.0f; }        // fcomp; >0 -> 0 (NaN -> no)
    else if (mode == 1) { if ((double)result < z) result = 0.0f; }   // <0 -> 0 (NaN -> no)
    return result;
}

// @fnv 0x00c23c00 args=r0x24:f,r0x24:f  Mat3::operator+(sret, const Mat3& other) -> gaddr(sret). __thiscall (this=ecx). x87. ret 0x8.
// result = *this (rep movsd, 9 dwords). Then per element: element 0 = sret[0] + other[0] (dest = sret[0]/this[0]);
// elements 1..8 = other[i] + sret[i] (dest = other[i]) — the exe's operand order differs for element 0 vs the rest, which
// only matters for x87 significand ties. Returns sret.
fnvg::gaddr Mat3_operatorPlus_00c23c00(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr sret, fnvg::gaddr other) {
    for (uint32_t off = 0; off < 0x24u; off += 4u) m.st<uint32_t>(sret + off, m.u32(self + off));   // result = *this
    m.st<float>(sret + 0x0u, rf(b25_x87add((double)m.f32(sret + 0x0u), (double)m.f32(other + 0x0u))));   // elem0: sret first
    for (uint32_t off = 0x4u; off < 0x24u; off += 4u)
        m.st<float>(sret + off, rf(b25_x87add((double)m.f32(other + off), (double)m.f32(sret + off)))); // elem1-8: other first
    return sret;
}

// @fnv 0x00c23c70 args=r0x24:f,r0x24:f  Mat3::operator-(sret, const Mat3& other) -> gaddr(sret). __thiscall (this=ecx). x87. ret 0x8.
// result = *this (rep movsd, 9 dwords). Then all 9 elements: result[off] = result[off] - other[off] (dest = result[off]/
// this[off], uniform — unlike operator+). Returns sret.
fnvg::gaddr Mat3_operatorMinus_00c23c70(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr sret, fnvg::gaddr other) {
    for (uint32_t off = 0; off < 0x24u; off += 4u) m.st<uint32_t>(sret + off, m.u32(self + off));   // result = *this
    for (uint32_t off = 0; off < 0x24u; off += 4u)
        m.st<float>(sret + off, rf(b25_x87sub((double)m.f32(sret + off), (double)m.f32(other + off))));  // result - other (dest=result)
    return sret;
}

// @fnv 0x00c9e120 args=r0x40:f,r0x10:f,f,r0x20:f  ComputeAabbFromTransform(kLocalToWorld, m_kPoint2, fExtraRadius, kAabbOut)
// -> void. __cdecl. SSE. ret 0x0. Columns col0@0,col1@0x10,col2@0x20,translation@0x30 of the 0x40 transform.
// kX=bcast(p2.x)*col0, kY=bcast(p2.y)*col1, kZ=bcast(p2.z)*col2 (mulps dest=broadcast); abs each via andps mask@0x1017d10;
// kExtent = (|kY|+|kX|) + (|kZ| + bcast(fExtraRadius)) (addps dest-first per the lifted); kNeg = kExtent XOR signmask@0x10c44d0
// (xyz sign, w untouched); kAabbOut.max@+0x10 = translation + kExtent (dest=trans); kAabbOut.min@0 = kNeg + translation (dest=neg).
void ComputeAabbFromTransform_00c9e120(fnvg::Mem m, fnvg::gaddr transform, fnvg::gaddr m_kPoint2, float fExtraRadius, fnvg::gaddr kAabbOut) {
    const V16b25 p2    = m.ld<V16b25>(m_kPoint2);
    const V16b25 col0  = m.ld<V16b25>(transform + 0x0u);
    const V16b25 col1  = m.ld<V16b25>(transform + 0x10u);
    const V16b25 col2  = m.ld<V16b25>(transform + 0x20u);
    const V16b25 trans = m.ld<V16b25>(transform + 0x30u);
    const V16b25 absM  = m.ld<V16b25>(0x01017d10u);                    // abs mask {0x7fffffff x4}
    const V16b25 negM  = m.ld<V16b25>(0x010c44d0u);                    // negate mask {0x80000000 x3, 0}
    uint32_t eb; memcpy(&eb, &fExtraRadius, 4);                        // broadcast(fExtraRadius)
    V16b25 kMin, kMax;
    for (int l = 0; l < 4; ++l) {
        const uint32_t kx = b25_sse_mul(p2.w[0], col0.w[l]);          // p2.x * col0 (dest=bcast)
        const uint32_t ky = b25_sse_mul(p2.w[1], col1.w[l]);          // p2.y * col1
        const uint32_t kz = b25_sse_mul(p2.w[2], col2.w[l]);          // p2.z * col2
        const uint32_t xy  = b25_sse_add(ky & absM.w[l], kx & absM.w[l]);   // |kY| + |kX| (dest=|kY|)
        const uint32_t ze  = b25_sse_add(kz & absM.w[l], eb);              // |kZ| + extra (dest=|kZ|)
        const uint32_t ext = b25_sse_add(xy, ze);                         // kExtent (dest=xy)
        const uint32_t neg = ext ^ negM.w[l];                             // -kExtent (xorps signmask)
        kMin.w[l] = b25_sse_add(neg, trans.w[l]);                         // kNeg + translation (dest=neg)
        kMax.w[l] = b25_sse_add(trans.w[l], ext);                         // translation + kExtent (dest=trans)
    }
    m.st<V16b25>(kAabbOut + 0x10u, kMax);                              // m_kMaximumCorner
    m.st<V16b25>(kAabbOut + 0x0u,  kMin);                              // m_kMinimumCorner
}

// @fnv 0x00cd53a0 ret=x87  _offDiagNorm() -> float(ST0). __thiscall (self=ecx). x87. ret 0x0.
// Sum of the 6 OFF-diagonal squares then sqrt. Traced from the lifted (ecx starts this+0x20, +4 per outer i, skipping the
// diagonal each row): the terms accumulate in this exact order — this[0x10],0x20,0x4,0x24,0x8,0x18. Each: sum = rf(t*t +
// sum) (t^2 first, x87 larger-significand). return rf(sqrt((double)sum)) (sqrt on the double-promoted float sum).
float _offDiagNorm_00cd53a0(fnvg::Mem m, fnvg::gaddr self) {
    static const uint32_t offs[6] = { 0x10u, 0x20u, 0x4u, 0x24u, 0x8u, 0x18u };
    float sum = 0.0f;
    for (int k = 0; k < 6; ++k) {
        const double t = (double)m.f32(self + offs[k]);
        sum = rf(b25_x87add(b25_x87mul(t, t), (double)sum));           // t*t + sum
    }
    return rf(sqrt((double)sum));                                      // fld sum; sqrt(double); fstp dword
}

// @fnv 0x00dee640 ret=x87 args=r0x40:f  UpdateNearestDistance(void* pair) -> float(1.0). __thiscall (self=ecx). SSE+x87. ret 0x4.
// vMid = (ab[0] + ab[1]) * DAT_010c71d0; d = m_vec10@0x10 - vMid; d = d*d; fDistSq = d.z + (d.y + d.x). if (fDistSq <
// m_fDist20@0x20) { m_fDist20 = fDistSq; m_pTag30@0x30 = pair }. return 1.0. PLAIN-safe: a NaN fDistSq makes the C '<'
// false -> no store (so m_fDist20 only ever takes a finite value), exactly as the unordered fcomp; no NaN output.
float UpdateNearestDistance_00dee640(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr pair) {
    const V16b25 ab0 = m.ld<V16b25>(pair + 0x0u);
    const V16b25 ab1 = m.ld<V16b25>(pair + 0x10u);
    const V16b25 dat = m.ld<V16b25>(0x010c71d0u);
    const V16b25 v10 = m.ld<V16b25>(self + 0x10u);                    // m_vec10
    float d[4];
    for (int l = 0; l < 4; ++l) {
        float a, b, dt, v; memcpy(&a,&ab0.w[l],4); memcpy(&b,&ab1.w[l],4); memcpy(&dt,&dat.w[l],4); memcpy(&v,&v10.w[l],4);
        const float mid = (a + b) * dt;                              // (ab0+ab1)*DAT
        const float di = v - mid;                                    // m_vec10 - vMid
        d[l] = di * di;
    }
    const float fDistSq = d[2] + (d[1] + d[0]);                       // addss (d.y+d.x), then d.z + that
    if (fDistSq < m.f32(self + 0x20u)) {                             // fDistSq < m_fDist20 (NaN -> false -> skip)
        m.st<float>(self + 0x20u, fDistSq);
        m.st<uint32_t>(self + 0x30u, pair);
    }
    return 1.0f;
}

// @fnv 0x00d6c1d0 args=r0x40:f,r0x40:f,r0x40:f regs=stack,esi,edi  MultiplyAffineTransformColumns(out, a, b) -> void. SSE. ret 0x0.
// FLAG: register convention — a in ESI, b in EDI, out on the stack ([ebp+8]). Columns c0=a[0], c1=a[0x10], c2=a[0x20]
// cached. For i=3..0: v=b[i]; out[i] = v.x*c0 + v.y*c1 + v.z*c2 (broadcasts; dest-first SSE: mul dest=broadcast, adds
// dest=running sum). Then out[3] = a[3] + out[3] (dest=a[3]). __restrict (no aliasing).
void MultiplyAffineTransformColumns_00d6c1d0(fnvg::Mem m, fnvg::gaddr out, fnvg::gaddr a, fnvg::gaddr b) {
    const V16b25 c0 = m.ld<V16b25>(a + 0x0u);
    const V16b25 c1 = m.ld<V16b25>(a + 0x10u);
    const V16b25 c2 = m.ld<V16b25>(a + 0x20u);
    for (int i = 3; i >= 0; --i) {
        const V16b25 v = m.ld<V16b25>(b + (uint32_t)i * 0x10u);
        const uint32_t vx = v.w[0], vy = v.w[1], vz = v.w[2];
        V16b25 r;
        for (int l = 0; l < 4; ++l) {
            const uint32_t xy = b25_sse_add(b25_sse_mul(vx, c0.w[l]), b25_sse_mul(vy, c1.w[l]));   // v.x*c0 + v.y*c1
            r.w[l] = b25_sse_add(xy, b25_sse_mul(vz, c2.w[l]));                                    // + v.z*c2
        }
        m.st<V16b25>(out + (uint32_t)i * 0x10u, r);
    }
    const V16b25 a3 = m.ld<V16b25>(a + 0x30u);
    const V16b25 o3 = m.ld<V16b25>(out + 0x30u);
    V16b25 s3;
    for (int l = 0; l < 4; ++l) s3.w[l] = b25_sse_add(a3.w[l], o3.w[l]);   // out[3] = a[3] + out[3] (dest=a[3])
    m.st<V16b25>(out + 0x30u, s3);
}

// @fnv 0x00b2bc70 size=0x128 args=f  CTreeEngine::SetWind(float fStrength) -> void. __thiscall (self=ecx). x87. ret 0x4.
// this[0x124] = fStrength. fY = rf(DAT_010a5664[f] * fStrength * this[0x110]); fX = rf(DAT_010a5668[f] * fStrength *
// this[0x10c]) (TreeVectorComponent(&m_sub10c@0x10c, 1/0) = this[0x110]/this[0x10c]; inlined — two fmuls, one fstp each).
// Then SetTreeVector inlined to this+0x118: this[0x118] = -fX (fchs of the stored fX), this[0x11c] = fX, this[0x120] = fY.
void CTreeEngine_SetWind_00b2bc70(fnvg::Mem m, fnvg::gaddr self, float fStrength) {
    m.st<float>(self + 0x124u, rf((double)fStrength));                     // fld/fstp quiets sNaN passthrough
    const double s = (double)fStrength;
    const float fY = rf(b25_x87mul(b25_x87mul((double)m.f32(0x010a5664u), s), (double)m.f32(self + 0x110u)));
    const float fX = rf(b25_x87mul(b25_x87mul((double)m.f32(0x010a5668u), s), (double)m.f32(self + 0x10cu)));
    m.st<float>(self + 0x118u, -fX);                                       // fchs(fX)
    m.st<float>(self + 0x11cu, fX);
    m.st<float>(self + 0x120u, fY);
}

// @fnv 0x00b3cc30  RangeInitializer::UpdateState_00b3cc30() -> void. __thiscall (self=ecx). x87 (fld/fstp constants). ret 0x0.
// first@0x0, second@0x18. first[2]=first[1]=first[0]=DAT_01016970; second[2]=second[1]=second[0]=DAT_01015f5c (floats,
// each fld/fstp so an sNaN const would quiet — these are normal consts). Store order matches the exe (high -> low).
void UpdateState_00b3cc30(fnvg::Mem m, fnvg::gaddr self) {
    const float d1 = rf((double)m.f32(0x01016970u));
    m.st<float>(self + 0x8u, d1);  m.st<float>(self + 0x4u, d1);  m.st<float>(self + 0x0u, d1);   // first[2],[1],[0]
    const float d2 = rf((double)m.f32(0x01015f5cu));
    m.st<float>(self + 0x20u, d2); m.st<float>(self + 0x1cu, d2); m.st<float>(self + 0x18u, d2);  // second[2],[1],[0]
}

// @fnv 0x00c4dcf0 ret=int args=f,f,f,f,f,f,f,f,f  GetPointSide(afX1,afY1,afU1,afX2,afY2,afU2,afX3,afY3,afU3) -> int. __thiscall (self=ecx, unused). x87. ret 0x24.
// r = rf((afX1-afX2)*(afY3-afY1) - (afY1-afY2)*(afX3-afX1)) — all x87 double, one rf. if (r<0) return 1; if (r>0) return -1;
// else (r==0 OR r NaN) return 0. PLAIN-safe: the decision is the SIGN of a finite r (exact in x87 double), and a NaN r of
// ANY sign/payload returns 0 (both unordered fcomps fall to the else), so the NaN choice never affects the output.
int32_t GetPointSide_00c4dcf0(fnvg::Mem m, fnvg::gaddr self, float afX1, float afY1, float afU1, float afX2, float afY2,
                              float afU2, float afX3, float afY3, float afU3) {
    (void)self; (void)afU1; (void)afU2; (void)afU3;
    const double p1 = ((double)afX1 - (double)afX2) * ((double)afY3 - (double)afY1);   // (afX1-afX2)*(afY3-afY1)
    const double p2 = ((double)afY1 - (double)afY2) * ((double)afX3 - (double)afX1);   // (afY1-afY2)*(afX3-afX1)
    const float  r  = rf(p1 - p2);                                                     // fstp dword (round)
    if ((double)r < 0.0) return 1;                                                     // r < 0
    if ((double)r > 0.0) return -1;                                                    // r > 0 (NaN/0 -> fall through)
    return 0;
}

// @fnv 0x00c6cc10 ret=x87 args=f,f  FUN_00c6cc10::Evaluate(float afBase, float afAmount) -> float(ST0). __thiscall (self=ecx). x87. ret 0x8.
// if (m_f52c@0x52c > 0.0): consumed = Min(m_f52c, afAmount) = (m_f52c > afAmount) ? afAmount : m_f52c (NaN -> m_f52c);
//   result = rf(afBase + m_f528@0x528 * consumed) (m_f528*consumed first, then +afBase; one rf); m_f52c = rf(m_f52c -
//   afAmount); m_f528 = rf(m_f528 - DAT_0103c7c8[qword double, 0.05]) — all using the ORIGINAL m_f528. return result.
// else (m_f52c <= 0 OR NaN): m_f528 = 0.0; return afBase. x87 larger-significand on the muls/adds/subs.
float Evaluate_00c6cc10(fnvg::Mem m, fnvg::gaddr self, float afBase, float afAmount) {
    const float mf52c = m.f32(self + 0x52cu);
    if (0.0 < (double)mf52c) {                                         // fcom 0.0 vs m_f52c; m_f52c > 0 (NaN -> else)
        const float consumed = ((double)mf52c > (double)afAmount) ? afAmount : mf52c;   // Min (NaN -> m_f52c)
        const float mf528 = m.f32(self + 0x528u);                     // original m_f528
        const float result = rf(b25_x87add((double)afBase, b25_x87mul((double)mf528, (double)consumed)));
        m.st<float>(self + 0x52cu, rf(b25_x87sub((double)mf52c, (double)afAmount)));     // m_f52c -= afAmount
        m.st<float>(self + 0x528u, rf(b25_x87sub((double)mf528, m.f64(0x0103c7c8u))));   // m_f528 -= DAT (0.05, qword)
        return result;
    }
    m.st<float>(self + 0x528u, 0.0f);                                 // m_f528 = 0
    return afBase;
}

}  // namespace fnvg::hand
