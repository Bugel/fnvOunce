// Guest-layout hand-port batch 10 — transform-inverse-mul / floor-to-int / inverse-lengths. Ground truth = lifted
// f_XXXXXXXX + symx87 in guest_hand_batch10.md. SSE single-precision; x87 double where noted; rf() at float stores.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// 16-byte block (matches the exe's movaps read footprint, so a region-boundary fault happens as a unit like the exe).
struct V16 { uint32_t w[4]; };
static inline float asf(uint32_t b) { float r; memcpy(&r, &b, 4); return r; }

// x86-exact SSE lane (lifted_x86nan.h, option B): DEST(a)-operand NaN wins quieted (|0x00400000), else src(b) quieted,
// else op; invalid op -> 0xffc00000. cb22f0's output feeds hkpGskCache_initTriangle's sign test (NaN choice observable).
static inline uint32_t b10_bits(float f){ uint32_t b; memcpy(&b,&f,4); return b; }
static inline float    b10_frm(uint32_t b){ float f; memcpy(&f,&b,4); return f; }
static inline float b10_sse_mul(float a, float b){ if (a!=a) return b10_frm(b10_bits(a)|0x00400000u); if (b!=b) return b10_frm(b10_bits(b)|0x00400000u); float r=a*b; return (r!=r)?b10_frm(0xffc00000u):r; }
static inline float b10_sse_add(float a, float b){ if (a!=a) return b10_frm(b10_bits(a)|0x00400000u); if (b!=b) return b10_frm(b10_bits(b)|0x00400000u); float r=a+b; return (r!=r)?b10_frm(0xffc00000u):r; }
static inline float b10_sse_sub(float a, float b){ if (a!=a) return b10_frm(b10_bits(a)|0x00400000u); if (b!=b) return b10_frm(b10_bits(b)|0x00400000u); float r=a-b; return (r!=r)?b10_frm(0xffc00000u):r; }

// @fnv 0x00cb22f0 args=r0x40:f,r0x40:f  hkTransform_setMulInverseMul(kA, kB) -> void. __thiscall. SSE single.
// self.rotation = kAT * kB.rotation; self.translation = kAT * (kB.t - kA.t). kAT = transpose of kA.rotation:
// AT0=[kA+0,0x10,0x20,0x24], AT1=[+4,0x14,0x24,0x2c], AT2=[+8,0x18,0x28,0x2c] (same idiom as SetTransposeProduct).
void hkTransform_setMulInverseMul(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr kA, fnvg::gaddr kB) {
    const float AT0[4] = { m.f32(kA + 0x00u), m.f32(kA + 0x10u), m.f32(kA + 0x20u), m.f32(kA + 0x24u) };
    const float AT1[4] = { m.f32(kA + 0x04u), m.f32(kA + 0x14u), m.f32(kA + 0x24u), m.f32(kA + 0x2cu) };
    const float AT2[4] = { m.f32(kA + 0x08u), m.f32(kA + 0x18u), m.f32(kA + 0x28u), m.f32(kA + 0x2cu) };
    for (uint32_t i = 0; i < 3u; ++i) {                   // rotation columns
        const fnvg::gaddr bc = kB + i * 0x10u;
        const float bx = m.f32(bc + 0x0u), by = m.f32(bc + 0x4u), bz = m.f32(bc + 0x8u);
        for (uint32_t l = 0; l < 4u; ++l)
            m.st<float>(self + i * 0x10u + l * 4u,
                        b10_sse_add(b10_sse_add(b10_sse_mul(by, AT1[l]), b10_sse_mul(bx, AT0[l])), b10_sse_mul(bz, AT2[l])));
    }
    const float dx = b10_sse_sub(m.f32(kB + 0x30u), m.f32(kA + 0x30u));  // kDiff = kB.t - kA.t (dest kB.t)
    const float dy = b10_sse_sub(m.f32(kB + 0x34u), m.f32(kA + 0x34u));
    const float dz = b10_sse_sub(m.f32(kB + 0x38u), m.f32(kA + 0x38u));
    for (uint32_t l = 0; l < 4u; ++l)
        m.st<float>(self + 0x30u + l * 4u,
                    // NOTE: the translation's dz term has dest = the COLUMN (lifted 00cb23c5 mulps xmm3=AT2, xmm0=dz),
                    // unlike the rotation where dest = the bz broadcast. So dest-first = AT2[l], not dz.
                    b10_sse_add(b10_sse_add(b10_sse_mul(dy, AT1[l]), b10_sse_mul(dx, AT0[l])), b10_sse_mul(AT2[l], dz)));
}

// @fnv 0x00cbfe20  hkMath_hkFloorToInt(float r) -> int32_t. __cdecl. Branchless bit-manip floor-to-int (== HAVOK_LIB
// decomp, matches lifted int ops). fld/fstp = bit-move. Variable shift counts masked &31 per x86 shr/sar/shl.
int32_t hkMath_hkFloorToInt(fnvg::Mem m, float r) {
    (void)m;
    uint32_t u;
    memcpy(&u, &r, sizeof(u));
    if ((u & 0x7fffffffu) > 0x7f800000u) u |= 0x00400000u;   // exe fld/fstp quiets sNaN BEFORE the bit-manip reads the bits
    int32_t ci = (int32_t)u;
    int32_t fracMask = (int32_t)0xff800000u;
    uint32_t exp = (u & 0x7f800000u) >> 23;
    exp -= 127u;
    int32_t lshift = (int32_t)exp - 23;
    int32_t rshift = 23 - (int32_t)exp;
    int32_t sign = (lshift - 1) >> 31;
    lshift &= ~sign;
    rshift &= sign;
    int32_t nexp = (ci & 0x7fffffff);
    nexp = (nexp - 1) >> 31;
    ci &= ~nexp;
    fracMask >>= (((23 & sign) - rshift) & 31);
    fracMask |= ~sign;
    int32_t signB = ci >> 31;                             // convert.u reads the MASKED ci (union alias)
    int32_t iExpSign = (int32_t)exp >> 31;
    int32_t iNotExpSign = ~iExpSign;
    int32_t iHalfBit = (int32_t)(0x800000u >> (exp & 31u));
    int32_t iRoundBit = ~((~fracMask & ci) - 1) & iHalfBit;
    int32_t iMantissa = (iRoundBit & signB) + (iNotExpSign & ci);
    int32_t y = ((iMantissa & 0x7fffff) | (((iExpSign & signB) | iNotExpSign) & 0x800000)) & fracMask;
    int32_t res = (y << 1) - 1;
    res |= signB;
    res -= y;
    res += 1;
    res >>= (rshift & 31);
    res <<= (lshift & 31);
    return res;
}

// @fnv 0x00cd72a0 args=r0x40:f,r0x40:f  ComputeInverseLengths(LocalM128* pts, float* out) -> void. __cdecl. SSE single + 1 x87 mul.
// Triangle edges u=a-c, v=c-b, w=b-a; cross x=u×v. lens={|v|²,|u|²,|w|²,|x|²} (sum order z²+(y²+x²)); per lane
// inv=(C1-(r·l)·r)·(C2·r), r=1/sqrtf(l), C1@0x10c71c0 C2@0x10c71d0. out[0..3]=inv; out[4]=rf(|x|²·inv[3]).
void ComputeInverseLengths(fnvg::Mem m, fnvg::gaddr pts, fnvg::gaddr out) {
    const V16 A = m.ld<V16>(pts + 0x00u), B = m.ld<V16>(pts + 0x10u), C = m.ld<V16>(pts + 0x20u);  // movaps footprint
    const float ax = asf(A.w[0]), ay = asf(A.w[1]), az = asf(A.w[2]);
    const float bx = asf(B.w[0]), by = asf(B.w[1]), bz = asf(B.w[2]);
    const float cx = asf(C.w[0]), cy = asf(C.w[1]), cz = asf(C.w[2]);
    const float ux = ax - cx, uy = ay - cy, uz = az - cz;  // u = a - c
    const float vx = cx - bx, vy = cy - by, vz = cz - bz;  // v = c - b
    const float wx = bx - ax, wy = by - ay, wz = bz - az;  // w = b - a
    const float x0 = uz * vy - uy * vz, x1 = ux * vz - uz * vx, x2 = uy * vx - ux * vy;  // x = u × v
    float lens[4];
    lens[0] = vz * vz + (vy * vy + vx * vx);
    lens[1] = uz * uz + (uy * uy + ux * ux);
    lens[2] = wz * wz + (wy * wy + wx * wx);
    lens[3] = x2 * x2 + (x1 * x1 + x0 * x0);
    float inv[4];
    for (uint32_t i = 0; i < 4u; ++i) {
        const float l = lens[i];
        const float rr = 1.0f / sqrtf(l);                 // rsqrtps = recomp-exact 1/sqrtf
        const float t = (rr * l) * rr;
        const float k1 = m.f32(0x010c71c0u + i * 4u) - t;
        const float k2 = m.f32(0x010c71d0u + i * 4u) * rr;
        inv[i] = k1 * k2;
    }
    m.st<float>(out + 0x00u, inv[0]);
    m.st<float>(out + 0x04u, inv[1]);
    m.st<float>(out + 0x08u, inv[2]);
    m.st<float>(out + 0x0cu, inv[3]);
    m.st<float>(out + 0x10u, rf((double)lens[3] * (double)inv[3]));  // x87 double mul, round once
}

}  // namespace fnvg::hand
