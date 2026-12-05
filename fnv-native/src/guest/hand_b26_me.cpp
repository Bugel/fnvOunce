// Guest-layout hand-port batch 26 (Claude's set) — ported x86-EXACT from the start (option B): SSE dest-first NaN +
// 0xffc00000 default; x87 larger-significand NaN (tie->dest) + 0xfff8...; minps/maxps keep the SOURCE operand on any NaN;
// never-cache; size= on objects without a layout. Ground truth = lifted + symx87 in guest_hand_batch26.md. -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>
#include <string.h>

namespace fnvg::hand {

using fnvg::rf;

struct V16b26 { uint32_t w[4]; };

// x87 x86-exact binary op (larger significand of two NaNs, tie -> dest/left; one NaN -> it; invalid -> 0xfff8...).
static inline bool   b26_dnan(double d){ uint64_t u; memcpy(&u,&d,8); return (u & 0x7fffffffffffffffull) > 0x7ff0000000000000ull; }
static inline double b26_x87pick(double a, double b){
    uint64_t ba, bv; memcpy(&ba,&a,8); memcpy(&bv,&b,8);
    const bool na = b26_dnan(a), nb = b26_dnan(b);
    uint64_t w = (na && nb) ? (((bv & 0x000fffffffffffffull) > (ba & 0x000fffffffffffffull)) ? bv : ba)
                            : (na ? ba : bv);
    w |= 0x0008000000000000ull;
    double r; memcpy(&r,&w,8); return r;
}
static inline double b26_x87fix(double r){ if (b26_dnan(r)){ uint64_t w=0xfff8000000000000ull; double d; memcpy(&d,&w,8); return d; } return r; }
static inline double b26_x87mul(double a, double b){ return (b26_dnan(a)||b26_dnan(b)) ? b26_x87pick(a,b) : b26_x87fix(a*b); }
static inline double b26_x87add(double a, double b){ return (b26_dnan(a)||b26_dnan(b)) ? b26_x87pick(a,b) : b26_x87fix(a+b); }
static inline double b26_x87sub(double a, double b){ return (b26_dnan(a)||b26_dnan(b)) ? b26_x87pick(a,b) : b26_x87fix(a-b); }
static inline double b26_x87div(double a, double b){ return (b26_dnan(a)||b26_dnan(b)) ? b26_x87pick(a,b) : b26_x87fix(a/b); }
// __ftol2 (call used for a float->int cast with the round-toward-zero control word): truncate the double toward zero to
// int64; NaN or out-of-int64-range -> integer indefinite 0x8000000000000000. The callers below take only eax (low 32 bits).
static inline int32_t b26_ftol(double x){
    if (!(x >= -9223372036854775808.0 && x < 9223372036854775808.0)) return 0; // low 32 of 0x8000000000000000
    return (int32_t)(int64_t)x;                                                // truncate toward zero, keep low 32 (eax)
}

// SSE lane op, x86-exact (dest(first) NaN quieted, else src NaN quieted, else op; invalid -> 0xffc00000). op 0=add,1=sub,2=mul.
static inline bool     b26_fnan(float f){ uint32_t u; memcpy(&u,&f,4); return (u & 0x7fffffffu) > 0x7f800000u; }
static inline uint32_t b26_sse(uint32_t da, uint32_t sb, int op){
    float a, b; memcpy(&a,&da,4); memcpy(&b,&sb,4);
    if (b26_fnan(a)) return da | 0x00400000u;
    if (b26_fnan(b)) return sb | 0x00400000u;
    const float r = (op == 0) ? (a + b) : (op == 1) ? (a - b) : (a * b);
    if (b26_fnan(r)) return 0xffc00000u;
    uint32_t rb; memcpy(&rb,&r,4); return rb;
}
static inline uint32_t b26_sse_add(uint32_t a, uint32_t b){ return b26_sse(a,b,0); }
static inline uint32_t b26_sse_sub(uint32_t a, uint32_t b){ return b26_sse(a,b,1); }
static inline uint32_t b26_sse_mul(uint32_t a, uint32_t b){ return b26_sse(a,b,2); }
// MINPS/MAXPS: dst,src -> (dst<src)?dst:src / (dst>src)?dst:src; a NaN in either OR a ±0 tie -> src wins (hardware).
static inline uint32_t b26_minps(uint32_t dst, uint32_t src){ float a,b; memcpy(&a,&dst,4); memcpy(&b,&src,4); return (a < b) ? dst : src; }
static inline uint32_t b26_maxps(uint32_t dst, uint32_t src){ float a,b; memcpy(&a,&dst,4); memcpy(&b,&src,4); return (a > b) ? dst : src; }
// RSQRTPS/RSQRTSS: the x86-exact reference models it as EXACT 1.0f/sqrtf(x) per lane (the real HW approximation differs
// Intel/AMD, so there's no single exe truth). NaN input -> quieted input NaN (sqrtf keeps payload, 1/qNaN=qNaN);
// negative -> sqrtf(neg)=0xffc00000 default on the x86 host; +0 -> +inf. Done via the host's 1.0f/sqrtf.
static inline uint32_t b26_rsqrt(uint32_t xb){ float x; memcpy(&x,&xb,4); const float r = 1.0f / sqrtf(x); uint32_t rb; memcpy(&rb,&r,4); return rb; }

// @fnv 0x00cca9c0 size=0x40 args=f  hkTriangleShapeCinfo_Scale(float afScale) -> void. __thiscall (self=ecx). x87. ret 0x4.
// Scales 12 floats this[0x10..0x3c] by afScale. this[0x10..0x38] = rf(this[off] * afScale) (this[off] first/dest); the
// last, this[0x3c] = rf(afScale * this[0x3c]) (afScale first/dest — the exe keeps afScale in st0 for the final fmul).
void hkTriangleShapeCinfo_Scale_00cca9c0(fnvg::Mem m, fnvg::gaddr self, float afScale) {
    const double s = (double)afScale;
    for (uint32_t off = 0x10u; off <= 0x38u; off += 4u)
        m.st<float>(self + off, rf(b26_x87mul((double)m.f32(self + off), s)));          // this[off] * afScale
    m.st<float>(self + 0x3cu, rf(b26_x87mul(s, (double)m.f32(self + 0x3cu))));          // afScale * this[0x3c]
}

// @fnv 0x00d1bad0 ret=x87 args=r0x40:f,r0x40:f  Runtime_ComputeValues(float* a, float* b) -> float(ST0). __cdecl. SSE. ret 0x0.
// va=a[0..3], va2=a[4..7]@a+0x10, vb=b[0..3]. overlap = cmple(va,vb) & cmple(vb,va2); if ((movemask(overlap) & 7) == 7)
// return 0. else clamped = max(min(vb,va2), va); d = clamped - vb; sq = d*d; return sq.z + (sq.y + sq.x). Compares are
// plain C '<=' (NaN -> false, matching cmple + its sign bit); min/max hardware src-on-NaN; sub/mul/add dest-first.
// FLAG: the dest operand order is inferred from the _mm intrinsics (first arg = dest); revisit if NaN-payload diffs show.
float Runtime_ComputeValues_00d1bad0(fnvg::Mem m, fnvg::gaddr a, fnvg::gaddr b) {
    const V16b26 va  = m.ld<V16b26>(a + 0x0u);
    const V16b26 va2 = m.ld<V16b26>(a + 0x10u);
    const V16b26 vb  = m.ld<V16b26>(b + 0x0u);
    int mask = 0;
    for (int l = 0; l < 4; ++l) {
        float xa, xb, x2; memcpy(&xa,&va.w[l],4); memcpy(&xb,&vb.w[l],4); memcpy(&x2,&va2.w[l],4);
        if (xa <= xb && xb <= x2) mask |= (1 << l);                     // cmple(va,vb) & cmple(vb,va2) -> movemask bit
    }
    if ((mask & 7) == 7) return 0.0f;
    uint32_t sq[4];
    for (int l = 0; l < 4; ++l) {
        const uint32_t cl = b26_maxps(b26_minps(vb.w[l], va2.w[l]), va.w[l]);   // max(min(vb,va2), va)
        const uint32_t d  = b26_sse_sub(cl, vb.w[l]);                          // clamped - vb (dest=clamped)
        sq[l] = b26_sse_mul(d, d);                                             // d*d
    }
    const uint32_t sumb = b26_sse_add(sq[2], b26_sse_add(sq[1], sq[0]));        // sq.z + (sq.y + sq.x)
    float sum; memcpy(&sum, &sumb, 4);
    return sum;
}

// @fnv 0x00ce2a50 args=r0x40:f,r0x40:f regs=ecx,eax  hkVector4_ComputeValues(hkVector4* a, hkVector4* b) -> void. __cdecl
// (a in ECX, b in EAX). SSE. ret 0x0. la = lengthSq3(a) = a.x^2+a.y^2+a.z^2 (addss chain); lb = lengthSq3(b);
// len2 = [la,la,la,lb]. rsqrt = 1/sqrt(len2) per lane (b26_rsqrt). Newton refine: inv = (DAT3 - (rsqrt*len2)*rsqrt) *
// (rsqrt * DAT05), DAT3=[0x10c71c0]=3.0, DAT05=[0x10c71d0]=0.5 (dest-first SSE throughout). Then a = broadcast(inv.x) * a;
// b = broadcast(inv.w) * b (inv.x=lane0, inv.w=lane3; mulps dest=the broadcast).
void hkVector4_ComputeValues_00ce2a50(fnvg::Mem m, fnvg::gaddr a, fnvg::gaddr b) {
    const V16b26 va = m.ld<V16b26>(a);
    const V16b26 vb = m.ld<V16b26>(b);
    uint32_t aa[4], bb[4];
    for (int l = 0; l < 4; ++l) { aa[l] = b26_sse_mul(va.w[l], va.w[l]); bb[l] = b26_sse_mul(vb.w[l], vb.w[l]); }
    const uint32_t la = b26_sse_add(aa[2], b26_sse_add(aa[1], aa[0]));        // a.z^2 + (a.y^2 + a.x^2)
    const uint32_t lb = b26_sse_add(bb[2], b26_sse_add(bb[1], bb[0]));
    const uint32_t len2[4] = { la, la, la, lb };
    const V16b26 d3  = m.ld<V16b26>(0x010c71c0u);                            // 3.0 (broadcast)
    const V16b26 d05 = m.ld<V16b26>(0x010c71d0u);                            // 0.5 (broadcast)
    uint32_t inv[4];
    for (int l = 0; l < 4; ++l) {
        const uint32_t rs      = b26_rsqrt(len2[l]);
        const uint32_t rs2len  = b26_sse_mul(b26_sse_mul(rs, len2[l]), rs);  // (rsqrt*len2)*rsqrt
        const uint32_t halfrs  = b26_sse_mul(rs, d05.w[l]);                  // rsqrt*0.5
        const uint32_t three_m = b26_sse_sub(d3.w[l], rs2len);              // 3 - rsqrt^2*len2
        inv[l] = b26_sse_mul(three_m, halfrs);                             // (3 - ...) * (rsqrt*0.5)
    }
    V16b26 na, nb;
    for (int l = 0; l < 4; ++l) { na.w[l] = b26_sse_mul(inv[0], va.w[l]); nb.w[l] = b26_sse_mul(inv[3], vb.w[l]); }
    m.st<V16b26>(a, na);                                                     // a = broadcast(inv.x) * a
    m.st<V16b26>(b, nb);                                                     // b = broadcast(inv.w) * b
}

// @fnv 0x00d55160 args=r0x8:pi,r0x40:f  hkpPlaneShape_collideSpheres(source, destination) -> void. __thiscall (this=ecx). SSE+x87. ret 0x8.
// (source = r0x8:pi: word 0 is the points POINTER, word 1 the int count, so count-1 loops are actually reached.)
// points = source->points@0x0; count = source->count@0x4 - 1; if (count < 0) return. Loop (count+1 times, point/output
// += 0x10): output[0..3] = this->m_plane@0x10 (movaps); product = point*plane (dest=point); value = (product.z + plane.w)
// + (product.y + product.x) [sum = product.z+plane.w; term = product.y+product.x; value = sum+term, all dest-first]; then
// output[3] = rf(value - points[3]) (x87, overwrites plane.w). plane re-read each iter. output[3]'s SIGN is consumed by
// callers, so dest-first SSE + x87 sub for strict NaN.
void hkpPlaneShape_collideSpheres_00d55160(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr source, fnvg::gaddr destination) {
    const fnvg::gaddr points0 = m.u32(source + 0x0u);          // source->points
    int32_t count = (int32_t)m.u32(source + 0x4u) - 1;          // count - 1
    if (count < 0) return;
    fnvg::gaddr output = destination, points = points0;
    do {
        const V16b26 plane = m.ld<V16b26>(self + 0x10u);       // this->m_plane (re-read each iter)
        m.st<V16b26>(output, plane);                           // output = plane
        const V16b26 point = m.ld<V16b26>(points);
        uint32_t prod[4];
        for (int l = 0; l < 4; ++l) prod[l] = b26_sse_mul(point.w[l], plane.w[l]);     // point*plane (dest=point)
        const uint32_t sum0 = b26_sse_add(prod[2], plane.w[3]);                        // product.z + plane.w
        const uint32_t term = b26_sse_add(prod[1], prod[0]);                           // product.y + product.x
        const uint32_t valb = b26_sse_add(sum0, term);                                 // sum + term
        float value; memcpy(&value, &valb, 4);
        m.st<float>(output + 0xcu, rf(b26_x87sub((double)value, (double)m.f32(points + 0xcu))));   // value - points[3]
        output += 0x10u; points += 0x10u; --count;
    } while (count >= 0);
}

// @fnv 0x00dad6a0 ret=int args=r0x20:p,r0x480:f,r0xc0:f regs=eax,edx,esi  Object_ProcessAndReturnValue(rec, vecs, out) -> int. __cdecl (rec=eax, vecs=edx, out=esi). SSE+x87. ret 0x0.
// pa = *(vecs + rec->m_kPointA@+4[byte]); pb = *(vecs + rec->m_kPointB@+5[byte]); d = pa - pb (dest=pa); sq = d*d;
// f = sq.z + (sq.y + sq.x). if (f > vecs->m_pFreeList@0x11c) return 1 (NaN f -> else). else: out->m_v10@0x10 = d,
// out->m_v20@0x20 = vecs->m_v100@0x100, out->m_v0@0x0 = pa; return 0. d is stored, so dest-first keeps its NaN bits exact.
int32_t Object_ProcessAndReturnValue_00dad6a0(fnvg::Mem m, fnvg::gaddr rec, fnvg::gaddr vecs, fnvg::gaddr out) {
    const fnvg::gaddr paAddr = vecs + m.u8(rec + 0x4u);                 // vecs + m_kPointA
    const fnvg::gaddr pbAddr = vecs + m.u8(rec + 0x5u);                 // vecs + m_kPointB
    const V16b26 pa = m.ld<V16b26>(paAddr);
    const V16b26 pb = m.ld<V16b26>(pbAddr);
    V16b26 d;
    for (int l = 0; l < 4; ++l) d.w[l] = b26_sse_sub(pa.w[l], pb.w[l]);  // pa - pb (dest=pa)
    uint32_t sq[4];
    for (int l = 0; l < 4; ++l) sq[l] = b26_sse_mul(d.w[l], d.w[l]);
    const uint32_t sb = b26_sse_add(sq[2], b26_sse_add(sq[1], sq[0]));   // sq.z + (sq.y + sq.x)
    float f; memcpy(&f, &sb, 4);
    if (f > m.f32(vecs + 0x11cu)) return 1;                            // f > m_pFreeList (NaN -> else)
    m.st<V16b26>(out + 0x10u, d);                                      // out->m_v10 = d
    m.st<V16b26>(out + 0x20u, m.ld<V16b26>(vecs + 0x100u));            // out->m_v20 = vecs->m_v100
    m.st<V16b26>(out + 0x0u, pa);                                      // out->m_v0 = pa
    return 0;
}

// @fnv 0x00e31180 args=r0x40:f,i,i,i,i,r0x4:p  Object_ProcessEntries(base, stride, count, mul, offset, __m128** dst) -> void. __cdecl. SSE. ret 0x0.
// if (count <= 0) return. idx = stride*mul + offset. For i<count: (*dst)[i] = setr_ps(base[idx + i*stride], DAT, DAT, DAT)
// where DAT = DAT_01011d78 (the "0.0", read once; the exe builds the vector via movss + unpcklps). *dst is RE-READ each
// iter (mov ebx,[edi]; never-cache). No FP arithmetic — only the element value and the zero-lane constant. FLAG: dst is a
// pointer-to-pointer (double indirection) — needs *dst to resolve to a >= count*0x10 array.
void Object_ProcessEntries_00e31180(fnvg::Mem m, fnvg::gaddr base, int32_t stride, int32_t count, int32_t mul, int32_t offset, fnvg::gaddr dst) {
    if (count <= 0) return;                                             // test edx; jle (signed)
    const uint32_t zb = m.u32(0x01011d78u);                            // DAT_01011d78 (zero-lane fill)
    fnvg::gaddr elem = base + (uint32_t)(stride * mul + offset) * 4u;   // &base[stride*mul + offset]
    for (int32_t i = 0; i < count; ++i) {
        const fnvg::gaddr arr = m.u32(dst);                            // *dst RE-READ each iter
        const uint32_t v = m.u32(elem);                                // base[idx + i*stride]
        const V16b26 vec = {{ v, zb, zb, zb }};                        // setr_ps(v, DAT, DAT, DAT)
        m.st<V16b26>(arr + (uint32_t)i * 0x10u, vec);                  // (*dst)[i]
        elem += (uint32_t)stride * 4u;                                 // next element (+ stride*4)
    }
}

// @fnv 0x00b43ce0 ret=x87 args=f  Normal::Density(float x) -> float(ST0). __thiscall (self=ecx, unused). x87 + CRT fabs/exp. ret 0x4.
// faf = rf(fabs((double)x)). if (faf > 8.0[qword@0x10240b0]) return 0.0 (NaN -> else). else t = rf(x*-x / 2.0[qword@0x1011590]);
// e = rf(exp((double)t)); return rf(e * 0.3989422917366028[qword@0x10a5a78]). fabs/exp are the HOST CRT (the recomp models
// them as host calls, so they match). x87 larger-significand on the muls/div.
float Normal_Density_00b43ce0(fnvg::Mem m, fnvg::gaddr self, float x) {
    (void)self;
    const float faf = rf(fabs((double)x));                             // fabs(x); fstp dword
    if ((double)faf > m.f64(0x010240b0u)) return 0.0f;                 // fabs > 8.0 (NaN -> else)
    const float t = rf(b26_x87div(b26_x87mul((double)x, -(double)x), m.f64(0x01011590u)));   // x*-x / 2.0 (x first)
    const float e = rf(exp((double)t));                                // exp(t)
    return rf(b26_x87mul((double)e, m.f64(0x010a5a78u)));              // 0.3989422917366028 * exp(t)
}

// @fnv 0x00e423d0 chain args=r0x350:fffffffffffffpffffpf,i,r0xc0:f  InitializeMissedWheelContact(pkVehicle, ucWheelNum, kCdInfo) -> void. __stdcall. x87+SSE. ret 0xc.
// (pkVehicle is an args= region, so per-word kinds mark its pointer words: word 13 = +0x34 (m_suspension) and word 18 =
//  +0x48 (m_wheelsInfo.m_data) are p; the trailing f repeats for the rest. size=/ptrs= only shape self, so they're dropped.)
// fRestLength = pkVehicle->m_suspension@0x34 ->m_wheelParams@0x8 [ucWheel*0x30 + 0x20] (fld/fst, quiets sNaN). kWheel =
// pkVehicle->m_wheelsInfo.m_data@0x48 + ucWheel*0xe0. Stores to kCdInfo: m_pUserData@0x24=0; m_fContactFriction@0x48=fRest;
// m_fValueAtOffset4C@0x4c=0.0; m_position@0x0 = kWheel->m_rayEndPointWs@0x60 (movaps). kNormal = -kWheel->
// m_suspensionDirectionWs@0x80 (xorps signmask@0x10c44d0). m_separatingNormal@0x10 = setXYZ(kNormal) keeping its OLD w,
// then m_separatingNormal(3)@0x1c = fRestLength (overwrites w). m_fSuspensionLength@0x20=0.0; m_fValueAtOffset50@0x50=1.0.
void InitializeMissedWheelContact_00e423d0(fnvg::Mem m, fnvg::gaddr pkVehicle, int32_t ucWheelNum, fnvg::gaddr kCdInfo) {
    const uint32_t wheel = (uint32_t)(uint8_t)ucWheelNum;
    const fnvg::gaddr wheelParams = m.u32(m.u32(pkVehicle + 0x34u) + 0x8u);     // m_suspension->m_wheelParams
    const float fRestLength = rf((double)m.f32(wheelParams + wheel * 0x30u + 0x20u));
    const fnvg::gaddr kWheel = m.u32(pkVehicle + 0x48u) + wheel * 0xe0u;        // m_wheelsInfo.m_data + wheel*0xe0
    m.st<uint32_t>(kCdInfo + 0x24u, 0u);                                        // m_pUserData = 0
    m.st<float>(kCdInfo + 0x48u, fRestLength);                                  // m_fContactFriction
    m.st<float>(kCdInfo + 0x4cu, 0.0f);                                         // m_fValueAtOffset4C
    m.st<V16b26>(kCdInfo + 0x0u, m.ld<V16b26>(kWheel + 0x60u));                 // m_position = m_rayEndPointWs
    const V16b26 sdir = m.ld<V16b26>(kWheel + 0x80u);
    const V16b26 sign = m.ld<V16b26>(0x010c44d0u);
    const V16b26 oldN = m.ld<V16b26>(kCdInfo + 0x10u);                          // old separatingNormal (keep its w)
    V16b26 norm;
    norm.w[0] = sdir.w[0] ^ sign.w[0];                                          // -sdir.x
    norm.w[1] = sdir.w[1] ^ sign.w[1];                                          // -sdir.y
    norm.w[2] = sdir.w[2] ^ sign.w[2];                                          // -sdir.z
    norm.w[3] = oldN.w[3];                                                      // setXYZ keeps old w
    m.st<V16b26>(kCdInfo + 0x10u, norm);                                        // m_separatingNormal
    m.st<float>(kCdInfo + 0x20u, 0.0f);                                         // m_fSuspensionLength
    m.st<float>(kCdInfo + 0x50u, 1.0f);                                         // m_fValueAtOffset50
    m.st<float>(kCdInfo + 0x1cu, fRestLength);                                  // m_separatingNormal(3) = fRestLength
}

// @fnv 0x00bc1cc0 size=0x18c args=f,f  BoltShaderProperty_CleanupBolt(float afTimeDelta, float afSpeed) -> void. __thiscall (this=ecx). x87. ret 0x8.
// fProduct = rf(afTimeDelta * afSpeed). iValue = ftol(afTimeDelta * ((double)(int)m_i188@0x188 / m_f70@0x70)); if !(iValue>0)
// iValue=1. iRem = iValue % m_i140@0x140 (x86 signed idiv, traps on /0 or INT32_MIN/-1 — iValue is >0 here so only /0 traps).
// m_i78@0x78 += iRem; if (m_b174@0x174 && m_i78>=m_i140){ m_i78-=m_i140; m_b174=0; } if (!m_b174 && m_i78>=m_i7c@0x7c) m_i78=m_i7c.
// m_i184@0x184 -= iRem; m_f180@0x180 = rf(m_f180 + fProduct). The x87 chain into ftol is plain-safe (every NaN/inf/overflow
// collapses to the same indefinite -> eax forces iValue=1); the two float stores use the x87 helpers for NaN-exact payloads.
void BoltShaderProperty_CleanupBolt_00bc1cc0(fnvg::Mem m, fnvg::gaddr self, float afTimeDelta, float afSpeed) {
    const float fProduct = rf(b26_x87mul((double)afTimeDelta, (double)afSpeed));

    const double prod = b26_x87mul((double)afTimeDelta,
                                   b26_x87div((double)(int32_t)m.u32(self + 0x188u), (double)m.f32(self + 0x70u)));
    int32_t iValue = b26_ftol(prod);
    if (!(iValue > 0)) iValue = 1;

    const int32_t m_i140 = (int32_t)m.u32(self + 0x140u);
    if (m_i140 == 0 || (iValue == (int32_t)0x80000000 && m_i140 == -1)) __builtin_trap();   // x86 idiv fault
    const int32_t iRem = iValue % m_i140;                                                   // edx (quotient eax unused)

    int32_t m_i78 = (int32_t)m.u32(self + 0x78u) + iRem;
    m.st<uint32_t>(self + 0x78u, (uint32_t)m_i78);
    uint8_t m_b174 = m.u8(self + 0x174u);
    if (m_b174 != 0 && m_i78 >= m_i140) {
        m_i78 -= m_i140;
        m.st<uint32_t>(self + 0x78u, (uint32_t)m_i78);
        m_b174 = 0;
        m.st<uint8_t>(self + 0x174u, 0u);
    }
    if (m_b174 == 0) {
        const int32_t m_i7c = (int32_t)m.u32(self + 0x7cu);
        if (m_i78 >= m_i7c) m.st<uint32_t>(self + 0x78u, (uint32_t)m_i7c);   // m_i78 = m_i7c
    }

    m.st<uint32_t>(self + 0x184u, (uint32_t)((int32_t)m.u32(self + 0x184u) - iRem));
    m.st<float>(self + 0x180u, rf(b26_x87add((double)m.f32(self + 0x180u), (double)fProduct)));
}

// @fnv 0x00c6cde0 size=0x80  C_00c6cde0::InitializeVectorDefaults() -> void. __thiscall (self=ecx). x87+SSE. ret 0x0.
// Pure constant initializer (codegen refused only for the _mm_setr_ps(0,0,0,0) builder). Every value is a .rdata float
// constant read by absolute guest address (fld dword then fst dword is identity — exact) plus fld1/fldz and int immediates;
// no runtime arithmetic, so no NaN/rounding concerns. The SSE movss/unpcklps chains just broadcast the scalar at 0x1011d78
// into m00/m10 = {x0,x0,x0,x0}, and build m30 = {x0,q,x0,x0} with q at 0x1012068 (the exe's "0.0f"/"1.0f" source words).
void C_00c6cde0_InitializeVectorDefaults_00c6cde0(fnvg::Mem m, fnvg::gaddr self) {
    const float x0 = m.f32(0x01011d78u);                   // movss xmm0 source (= 0.0f); broadcast into m00/m10 and m30.xzw
    const float q  = m.f32(0x01012068u);                   // m30.y source (= 1.0f)
    for (uint32_t l = 0; l < 4u; ++l) {                    // movaps [eax] / [eax+0x10] <- {x0,x0,x0,x0}
        m.st<float>(self + 0x00u + l * 4u, x0);
        m.st<float>(self + 0x10u + l * 4u, x0);
    }
    m.st<float>(self + 0x20u, 1.0f);                       // fld1
    m.st<float>(self + 0x24u, 0.0f);                       // fldz
    m.st<float>(self + 0x28u, m.f32(0x0101e2bcu));         // 0.1f
    m.st<float>(self + 0x40u, 0.0f);
    m.st<float>(self + 0x44u, 0.0f);
    m.st<uint32_t>(self + 0x48u, 0u);                      // xor ecx,ecx -> mov [eax+0x48], ecx
    m.st<uint32_t>(self + 0x54u, 4u);
    m.st<uint32_t>(self + 0x6cu, 10u);                     // 0xa
    m.st<float>(self + 0x4cu, m.f32(0x010181bcu));         // 0.05f
    m.st<float>(self + 0x50u, m.f32(0x01017b78u));         // 10.0f
    m.st<float>(self + 0x58u, m.f32(0x01017b78u));         // 10.0f (same source)
    m.st<float>(self + 0x5cu, m.f32(0x0104da48u));         // DAT_0104da48 (~3.4028e38)
    m.st<uint8_t>(self + 0x70u, 0u);                       // mov [eax+0x70], cl (ecx=0)
    m.st<float>(self + 0x60u, 0.0f);
    m.st<float>(self + 0x64u, m.f32(0x0101ff38u));         // 1.5707964f (pi/2)
    m.st<float>(self + 0x68u, 1.0f);                       // fld1
    m.st<float>(self + 0x30u, x0);                         // movaps [eax+0x30] <- m30 = {x0,q,x0,x0}
    m.st<float>(self + 0x34u, q);
    m.st<float>(self + 0x38u, x0);
    m.st<float>(self + 0x3cu, x0);
}

// @fnv 0x00ce0ca0 size=0x10 args=r0x10:f  Quaternion::SetQuaternionProduct(this, const Quaternion& rhs) -> void. __thiscall (this=ecx). SSE. ret 0x4.
// Hamilton product q = this(a) * rhs(b) via shufps/mulps/subps/addps (codegen refused the __m128 CXXConstructExpr). The
// shuffles, unpckhps and the final 2-source shufps are pure lane moves (no NaN quieting); every mul/sub/add uses the
// x86-exact dest-first lane model (b26_sse_*), and the two addss touch lane 0 only (dest lanes 1-3 unchanged).
void Quaternion_SetQuaternionProduct_00ce0ca0(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr rhs) {
    const V16b26 a = m.ld<V16b26>(self);                                        // xmm0 = this->value
    const V16b26 b = m.ld<V16b26>(rhs);                                         // xmm1 = rhs->value
    auto perm = [](const V16b26& x, unsigned imm){ V16b26 r; for (int i=0;i<4;++i) r.w[i]=x.w[(imm>>(2*i))&3u]; return r; };

    V16b26 v;  { const V16b26 pv=perm(a,0xc9u), pt=perm(b,0xd2u); for (int i=0;i<4;++i) v.w[i]=b26_sse_mul(pv.w[i],pt.w[i]); } // v = a.c9 * b.d2
    { const V16b26 pt=perm(a,0xd2u), pu=perm(b,0xc9u); V16b26 t; for (int i=0;i<4;++i) t.w[i]=b26_sse_mul(pt.w[i],pu.w[i]);    // t = a.d2 * b.c9
      for (int i=0;i<4;++i) v.w[i]=b26_sse_sub(v.w[i],t.w[i]); }                                                              // v = v - t

    V16b26 t;  for (int i=0;i<4;++i) t.w[i]=b26_sse_mul(a.w[3],b.w[i]);          // t = broadcast(a.w) * b   (dest = a.w)
    for (int i=0;i<4;++i) t.w[i]=b26_sse_add(t.w[i],v.w[i]);                     // t = t + v

    V16b26 vp; for (int i=0;i<4;++i) vp.w[i]=b26_sse_mul(b.w[3],a.w[i]);         // vp = broadcast(b.w) * a  (dest = b.w)
    for (int i=0;i<4;++i) vp.w[i]=b26_sse_add(vp.w[i],t.w[i]);                   // vp = vp + t  (vector-part accumulation)

    V16b26 ab; for (int i=0;i<4;++i) ab.w[i]=b26_sse_mul(a.w[i],b.w[i]);         // ab = a * b

    V16b26 t2 = perm(ab,0x55u); t2.w[0]=b26_sse_add(t2.w[0],ab.w[0]);           // addss: ab.y + ab.x  (lane 0)
    V16b26 q  = perm(ab,0xaau); q.w[0]=b26_sse_add(q.w[0],t2.w[0]);             // addss: ab.z + (ab.y+ab.x)  (lane 0)
    const V16b26 saved = vp;                                                     // xmm3 = xmm2 (save vp before it is consumed)
    { const uint32_t s0=q.w[0]; for (int i=0;i<4;++i) q.w[i]=s0; }               // broadcast lane 0 (sum of ab.xyz)
    V16b26 w; for (int i=0;i<4;++i) w.w[i]=b26_sse_sub(ab.w[i],q.w[i]);          // w = ab - sum   (dest = ab)
    V16b26 uh; uh.w[0]=vp.w[2]; uh.w[1]=w.w[2]; uh.w[2]=vp.w[3]; uh.w[3]=w.w[3]; // unpckhps(vp, w)
    V16b26 res; res.w[0]=saved.w[0]; res.w[1]=saved.w[1]; res.w[2]=uh.w[0]; res.w[3]=uh.w[3]; // shufps(saved, uh, 0xc4)
    m.st<V16b26>(self, res);
}

// @fnv 0x00df3170 args=r0x10:i,r0x10:f regs=eax,ecx  hkVector4_ComputeValues(const u16* src, hkVector4* d) -> void. SSE2. ret 0x0.
// Custom reg convention (static noinline): src=eax (read), d=ecx (written). Loads 8 u16, zero-extends via punpcklwd/
// punpckhwd(data,0) to lo={s0..s3}, hi={s4..s7}; each 32-bit lane is split into its high/low 16 bits by pslld/psrld, each
// cvtdq2ps'd (exact for u16), then d = (hiHigh*K + hiLow) - (loHigh*K + loLow) with K=DAT_010cd644 (k1==k2). Because the
// lanes are zero-extended u16, the >>16 "high" halves are exactly 0, so the K-multiply contributes 0 and the net is
// {s4-s0, s5-s1, s6-s2, s7-s3} — but the full pipeline is reproduced with dest-first b26_sse_* (codegen refused _mm_setzero).
void hkVector4_ComputeValues_00df3170(fnvg::Mem m, fnvg::gaddr src, fnvg::gaddr d) {
    const float K = m.f32(0x010cd644u);
    uint32_t Kb; memcpy(&Kb, &K, 4);
    uint16_t s[8];
    for (int i = 0; i < 8; ++i) s[i] = m.u16(src + (uint32_t)i * 2u);        // movdqu xmm1, [src]
    const uint32_t lo[4] = { s[0], s[1], s[2], s[3] };                       // punpcklwd(data, 0)
    const uint32_t hi[4] = { s[4], s[5], s[6], s[7] };                       // punpckhwd(data, 0)
    V16b26 out;
    for (int i = 0; i < 4; ++i) {
        const float fHiHigh = (float)(int32_t)(hi[i] >> 16);                 // psrld hi,16 ; cvtdq2ps
        const float fHiLow  = (float)(int32_t)((hi[i] << 16) >> 16);         // pslld;psrld hi ; cvtdq2ps
        const float fLoHigh = (float)(int32_t)(lo[i] >> 16);                 // psrld lo,16 ; cvtdq2ps
        const float fLoLow  = (float)(int32_t)((lo[i] << 16) >> 16);         // pslld;psrld lo ; cvtdq2ps
        uint32_t bHH,bHL,bLH,bLL;
        memcpy(&bHH,&fHiHigh,4); memcpy(&bHL,&fHiLow,4); memcpy(&bLH,&fLoHigh,4); memcpy(&bLL,&fLoLow,4);
        const uint32_t hiRes = b26_sse_add(b26_sse_mul(bHH, Kb), bHL);       // mulps xmm2,K ; addps xmm2,hiLow
        const uint32_t loRes = b26_sse_add(b26_sse_mul(bLH, Kb), bLL);       // mulps xmm1,K ; addps xmm1,loLow
        out.w[i] = b26_sse_sub(hiRes, loRes);                               // subps xmm2,xmm1
    }
    m.st<V16b26>(d, out);
}

// @fnv 0x00e406d0 size=0x54 ptrs=0x44,0x50 args=i,f  FUN_00e406d0::ClampBoundsAt(int index, float value) -> void. __thiscall (self=ecx). x87. ret 0x8.
// m_44@0x44 and m_50@0x50 are POINTERS (mov eax,[ecx+0x44]) to float arrays indexed by index*4. Two clamps, each a pure
// selection of one input float: m_44[index] = (a<value)?a:value, m_50[index] = (b>value)?b:value. The selection is plain-
// safe — the exe's fcom+(fnstsw;test ah,0x41;jne) picks `value` on any unordered/NaN or equal, which is exactly what C
// '<'/'>' give (NaN->false->value). TWO subtleties the oracle enforces: (1) the exe reads the m_50 pointer (mov ecx,[ecx+
// 0x50] @00e40705) BEFORE it stores m_44[index] (fstp [edx] @00e40708); if m_44[index] aliases self+0x50, reading p50 after
// the store would fetch the just-written float as a pointer -> SEGV. So read p50 first. (2) each value is fld dword/fstp
// dword through the x87 stack, which quiets a signalling NaN (|0x00400000); store rf((double)pick) so an sNaN input matches.
// FLAG: index is unbounded (4*esi); harness keeps it in-array (same as c6c720 AccumulateValue).
void ClampBoundsAt_00e406d0(fnvg::Mem m, fnvg::gaddr self, int32_t index, float value) {
    const uint32_t off = (uint32_t)index * 4u;
    const fnvg::gaddr p44 = m.u32(self + 0x44u);                    // m_44 (pointer)
    const float a = m.f32(p44 + off);
    const float lo = (a < value) ? a : value;                      // min-select; NaN -> value
    const fnvg::gaddr p50 = m.u32(self + 0x50u);                    // m_50 (pointer) — READ before the m_44 store (00e40705 < 00e40708)
    m.st<float>(p44 + off, rf((double)lo));                         // rf() quiets an sNaN like the exe's fld/fstp
    const float b = m.f32(p50 + off);                              // m_50[index] (read after the m_44 store)
    const float hi = (b > value) ? b : value;                      // max-select; NaN -> value
    m.st<float>(p50 + off, rf((double)hi));
}

// @fnv 0x00e493a0 size=0x1c ptrs=0x18 chain args=r0x10:iifi  Owner::AccumulateControlPointStatistics(Stats* pkStats) -> void. __thiscall (self=ecx). x87. ret 0x4.
// Pointer chase: self->m_pkLayout@0x18 (L). L fields: m_piSizes@0x8 (ptr), m_piIndices@0x14 (ptr), m_iNumIndices@0x18 (int),
// m_iBase@0x24 (int). Stats(pkStats): m_iTotal@0x0, m_iArrayLength@0x4, m_fAverage@0x8, m_iMaxControlPoint@0xc.
//   iTotal += L.m_iBase; iArrayLength += L.m_iBase;
//   for i in [0, L.m_iNumIndices): iSize = L.m_piSizes[L.m_piIndices[i]]; iTotal += iSize; iMax = max(iMax, iSize) (signed);
//   iArrayLength += L.m_iNumIndices; m_fAverage = (float)((double)(int)iTotal / (double)(int)iArrayLength)  // fild/fidiv
// The final op is an x87 FP divide with an int divisor (fidiv) — NOT idiv, so no trap: iArrayLength==0 gives ±inf (or the
// x86 default qNaN 0xffc00000 for 0/0) exactly as the lifted's plain double division does. All int adds wrap (fwrapv).
// never-cache: m_pkLayout and its sub-pointers/count are RE-READ inside the loop (the exe reloads [ecx+0x18] every iter).
void AccumulateControlPointStatistics_00e493a0(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr pkStats) {
    m.st<uint32_t>(pkStats + 0x0u, m.u32(pkStats + 0x0u) + m.u32(m.u32(self + 0x18u) + 0x24u)); // iTotal += L.m_iBase
    m.st<uint32_t>(pkStats + 0x4u, m.u32(pkStats + 0x4u) + m.u32(m.u32(self + 0x18u) + 0x24u)); // iArrayLength += L.m_iBase
    for (int32_t i = 0; i < (int32_t)m.u32(m.u32(self + 0x18u) + 0x18u); ++i) {                 // i < L.m_iNumIndices (re-read)
        const fnvg::gaddr L   = m.u32(self + 0x18u);                                            // m_pkLayout (re-read each iter)
        const uint32_t    idx = m.u32(m.u32(L + 0x14u) + (uint32_t)i * 4u);                     // L.m_piIndices[i]
        const int32_t     iSize = (int32_t)m.u32(m.u32(L + 0x8u) + idx * 4u);                   // L.m_piSizes[idx]
        m.st<uint32_t>(pkStats + 0x0u, m.u32(pkStats + 0x0u) + (uint32_t)iSize);                // iTotal += iSize
        const int32_t curMax = (int32_t)m.u32(pkStats + 0xcu);
        m.st<uint32_t>(pkStats + 0xcu, (uint32_t)(curMax > iSize ? curMax : iSize));            // iMax = max(iMax, iSize)
    }
    const int32_t iTotal = (int32_t)m.u32(pkStats + 0x0u);                                      // fild [eax] (captured before +=)
    m.st<uint32_t>(pkStats + 0x4u, m.u32(pkStats + 0x4u) + m.u32(m.u32(self + 0x18u) + 0x18u)); // iArrayLength += L.m_iNumIndices
    const int32_t iLen = (int32_t)m.u32(pkStats + 0x4u);
    m.st<float>(pkStats + 0x8u, rf((double)iTotal / (double)iLen));                             // fidiv -> fstp float
}

// @fnv 0x00e59230 args=r0x40:f,i  DifferenceInPlace(float* samples, unsigned count) -> void. __cdecl. x87. ret 0x0.
// Backward first-difference: for i = count-1 downto 1, samples[i] = samples[i] - samples[i-1] (x87 fsub, minuend = the
// higher-index element, stored to float). The exe unrolls into groups of 4 + a remainder, but every samples[i-1] is read
// before it is overwritten (strict high->low write order), so a plain descending loop is bit-identical. count 0/1 -> no ops.
// x87 sub uses the larger-significand NaN rule (b26_x87sub); inf-inf -> x86 default -qNaN (0xffc00000 at the float store).
// FLAG: samples is sized to the 16-float (0x40) param region; the harness should keep count <= 16 for the tame cases
// (an out-of-region index is the same address on both sides -> compared bytes or fault_both).
void DifferenceInPlace_00e59230(fnvg::Mem m, fnvg::gaddr samples, uint32_t count) {
    for (uint32_t i = count; i-- > 1u; ) {                               // i = count-1 downto 1
        const float hi = m.f32(samples + i * 4u);                       // samples[i]   (minuend)
        const float lo = m.f32(samples + (i - 1u) * 4u);                // samples[i-1] (still original)
        m.st<float>(samples + i * 4u, rf(b26_x87sub((double)hi, (double)lo)));
    }
}

}  // namespace fnvg::hand
