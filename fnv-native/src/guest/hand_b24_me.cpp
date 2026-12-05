// Guest-layout hand-port batch 24 (Claude's set). Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch24.md.
// SSE single-precision per op; x87 in host double, rf() at float stores; movaps = raw 16-byte copy. -ffp-contract=off.
// NaN semantics follow the x86-exact reference (tests/lifted/lifted_x86nan.h, option B): SSE min/max keep the hardware
// rule (the SOURCE operand on any NaN); the winning lane's full 32 bits copy (payload/signed-zero preserved).
#include "fnvg/guest.h"
#include <math.h>
#include <string.h>

namespace fnvg::hand {

using fnvg::rf;

struct V16b24 { uint32_t w[4]; };

// x86 MINPS/MAXPS lane select on RAW bits: MINPS dst,src = (dst<src)?dst:src; MAXPS dst,src = (dst>src)?dst:src. A NaN in
// either operand (C '<'/'>' false when unordered) OR a +0/-0 tie -> src wins, matching hardware; winner's 32 bits copy.
static inline uint32_t b24_minps(uint32_t dst, uint32_t src){ float a, b; memcpy(&a,&dst,4); memcpy(&b,&src,4); return (a < b) ? dst : src; }
static inline uint32_t b24_maxps(uint32_t dst, uint32_t src){ float a, b; memcpy(&a,&dst,4); memcpy(&b,&src,4); return (a > b) ? dst : src; }

// x87 x86-exact binary op (mirrors tests/lifted/lifted_x86nan.h X87_*, option B): two NaNs -> larger significand quieted
// (equal significand -> left/dest); one NaN -> it quieted; invalid op on non-NaN inputs -> default -qNaN 0xfff8... (rf ->
// 0xffc00000). Use for STRICT exactness on x87 float math whose two-NaN result would otherwise diverge from plain C.
static inline bool   b24_dnan(double d){ uint64_t u; memcpy(&u,&d,8); return (u & 0x7fffffffffffffffull) > 0x7ff0000000000000ull; }
static inline double b24_x87pick(double a, double b){
    uint64_t ba, bv; memcpy(&ba,&a,8); memcpy(&bv,&b,8);
    const bool na = b24_dnan(a), nb = b24_dnan(b);
    uint64_t w = (na && nb) ? (((bv & 0x000fffffffffffffull) > (ba & 0x000fffffffffffffull)) ? bv : ba)
                            : (na ? ba : bv);
    w |= 0x0008000000000000ull;
    double r; memcpy(&r,&w,8); return r;
}
static inline double b24_x87fix(double r){ if (b24_dnan(r)){ uint64_t w=0xfff8000000000000ull; double d; memcpy(&d,&w,8); return d; } return r; }
static inline double b24_x87mul(double a, double b){ return (b24_dnan(a)||b24_dnan(b)) ? b24_x87pick(a,b) : b24_x87fix(a*b); }
static inline double b24_x87add(double a, double b){ return (b24_dnan(a)||b24_dnan(b)) ? b24_x87pick(a,b) : b24_x87fix(a+b); }
static inline double b24_x87sub(double a, double b){ return (b24_dnan(a)||b24_dnan(b)) ? b24_x87pick(a,b) : b24_x87fix(a-b); }
static inline double b24_x87div(double a, double b){ return (b24_dnan(a)||b24_dnan(b)) ? b24_x87pick(a,b) : b24_x87fix(a/b); }

// SSE lane op, x86-exact (mirrors lx86::sse_lane): dest(first) NaN wins quieted (|0x00400000), else src NaN quieted, else
// the op; an invalid op on non-NaN inputs (inf-inf, 0*inf) -> default NaN 0xffc00000. op: 0=add, 2=mul.
static inline bool     b24_fnan(float f){ uint32_t u; memcpy(&u,&f,4); return (u & 0x7fffffffu) > 0x7f800000u; }
static inline uint32_t b24_sse(uint32_t da, uint32_t sb, int op){
    float a, b; memcpy(&a,&da,4); memcpy(&b,&sb,4);
    if (b24_fnan(a)) return da | 0x00400000u;
    if (b24_fnan(b)) return sb | 0x00400000u;
    const float r = (op == 0) ? (a + b) : (a * b);
    if (b24_fnan(r)) return 0xffc00000u;
    uint32_t rb; memcpy(&rb,&r,4); return rb;
}
static inline uint32_t b24_sse_add(uint32_t a, uint32_t b){ return b24_sse(a,b,0); }
static inline uint32_t b24_sse_mul(uint32_t a, uint32_t b){ return b24_sse(a,b,2); }

// @fnv 0x00de8830 size=0x40  CopyTransposedMatrix(float* afMatrix) -> void. __thiscall (self=ecx). x87 (fld/fstp copies). ret 0x4.
// Transposes a 4x4 float matrix from afMatrix into this. Each element goes through fld dword; fstp dword, so an sNaN input
// is quieted (float->double->float) — mirrored with rf((double)m.f32(..)). I replicate the exe's EXACT fld/fstp ORDER
// (diagonal first, then the swapped off-diagonal pairs) so an in-place transpose (this==afMatrix) resolves as the exe does.
void CopyTransposedMatrix_00de8830(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr afMatrix) {
    m.st<float>(self + 0x0u,  rf((double)m.f32(afMatrix + 0x0u)));    // diag
    m.st<float>(self + 0x14u, rf((double)m.f32(afMatrix + 0x14u)));
    m.st<float>(self + 0x28u, rf((double)m.f32(afMatrix + 0x28u)));
    m.st<float>(self + 0x3cu, rf((double)m.f32(afMatrix + 0x3cu)));
    m.st<float>(self + 0x4u,  rf((double)m.f32(afMatrix + 0x10u)));   // off-diagonal pairs (read a, write b)
    m.st<float>(self + 0x10u, rf((double)m.f32(afMatrix + 0x4u)));
    m.st<float>(self + 0x8u,  rf((double)m.f32(afMatrix + 0x20u)));
    m.st<float>(self + 0x20u, rf((double)m.f32(afMatrix + 0x8u)));
    m.st<float>(self + 0xcu,  rf((double)m.f32(afMatrix + 0x30u)));
    m.st<float>(self + 0x30u, rf((double)m.f32(afMatrix + 0xcu)));
    m.st<float>(self + 0x18u, rf((double)m.f32(afMatrix + 0x24u)));
    m.st<float>(self + 0x24u, rf((double)m.f32(afMatrix + 0x18u)));
    m.st<float>(self + 0x1cu, rf((double)m.f32(afMatrix + 0x34u)));
    m.st<float>(self + 0x34u, rf((double)m.f32(afMatrix + 0x1cu)));
    m.st<float>(self + 0x2cu, rf((double)m.f32(afMatrix + 0x38u)));
    m.st<float>(self + 0x38u, rf((double)m.f32(afMatrix + 0x2cu)));
}

// @fnv 0x00ce5560 args=r0xc0:f,i,r0x40:f,r0x40:f  Object_GetPathOffsetBounds(apVertices, int count, apMin, apMax) -> void.
// __cdecl. SSE. ret 0x0. *apMin = broadcast(DAT_0104da48); *apMax = broadcast(DAT_0104e148). For i=0..count-1:
// apMin = MINPS(apMin, apVertices[i].pathOffset@+0); apMax = MAXPS(apMax, same). Vertex stride 0x30; apMin/apMax re-read
// each iter. minps/maxps dest = apMin/apMax (first), src = vertex — hardware src-on-NaN rule via b24_minps/b24_maxps.
void Object_GetPathOffsetBounds_00ce5560(fnvg::Mem m, fnvg::gaddr apVertices, int32_t count, fnvg::gaddr apMin, fnvg::gaddr apMax) {
    const uint32_t minInit = m.u32(0x0104da48u);                      // movss; shufps 0 -> broadcast
    const uint32_t maxInit = m.u32(0x0104e148u);
    for (uint32_t k = 0; k < 4u; ++k) m.st<uint32_t>(apMin + k * 4u, minInit);
    for (uint32_t k = 0; k < 4u; ++k) m.st<uint32_t>(apMax + k * 4u, maxInit);
    for (int32_t i = 0; i < count; ++i) {
        const V16b24 vert = m.ld<V16b24>(apVertices + (uint32_t)i * 0x30u);
        V16b24 cmin = m.ld<V16b24>(apMin);                            // movaps [ecx] re-read each iter
        cmin.w[0] = b24_minps(cmin.w[0], vert.w[0]);  cmin.w[1] = b24_minps(cmin.w[1], vert.w[1]);
        cmin.w[2] = b24_minps(cmin.w[2], vert.w[2]);  cmin.w[3] = b24_minps(cmin.w[3], vert.w[3]);
        m.st<V16b24>(apMin, cmin);
        V16b24 cmax = m.ld<V16b24>(apMax);                            // movaps [edx] re-read each iter
        cmax.w[0] = b24_maxps(cmax.w[0], vert.w[0]);  cmax.w[1] = b24_maxps(cmax.w[1], vert.w[1]);
        cmax.w[2] = b24_maxps(cmax.w[2], vert.w[2]);  cmax.w[3] = b24_maxps(cmax.w[3], vert.w[3]);
        m.st<V16b24>(apMax, cmax);
    }
}

// @fnv 0x0058bf50  BGSCameraShot::ResetFormData() -> void. __thiscall (self=ecx). x87 (fld1/fldz constants). ret 0x0.
// Constant init: ints this[0x38]=2, [0x3c]=2, [0x40]=0, [0x44]=3; floats [0x50]=1.0, [0x48]=[0x4c]=[0x54]=[0x58]=[0x5c]=0.0.
void BGSCameraShot_ResetFormData_0058bf50(fnvg::Mem m, fnvg::gaddr self) {
    m.st<uint32_t>(self + 0x38u, 0x2u);
    m.st<uint32_t>(self + 0x3cu, 0x2u);
    m.st<uint32_t>(self + 0x40u, 0x0u);
    m.st<float>(self + 0x50u, 1.0f);
    m.st<float>(self + 0x48u, 0.0f);
    m.st<float>(self + 0x4cu, 0.0f);
    m.st<uint32_t>(self + 0x44u, 0x3u);
    m.st<float>(self + 0x54u, 0.0f);
    m.st<float>(self + 0x58u, 0.0f);
    m.st<float>(self + 0x5cu, 0.0f);
}

// @fnv 0x00b37510 args=r0x40:f  SetFromSource(const float* afSource) -> void. __thiscall (self=ecx). x87. ret 0x4.
// this[0x18]=source[0], this[0x1c]=source[1] (fld/fstp — sNaN quieted). this[0x20]=rf(DAT_010a5784 * source[6] * this[0x1c]);
// this[0x24]=rf(DAT_010a5788 * source[6] * this[0x18]) — two fmuls in x87 double, one fstp; the exe reads the STORED
// this[0x1c]/this[0x18] (not source directly). this[0x4]=source[6]. source[6] re-read each fmul.
void SetFromSource_00b37510(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr afSource) {
    m.st<float>(self + 0x18u, rf((double)m.f32(afSource + 0x0u)));                                 // this[0x18] = source[0]
    m.st<float>(self + 0x1cu, rf((double)m.f32(afSource + 0x4u)));                                 // this[0x1c] = source[1]
    const double d84 = (double)m.f32(0x010a5784u);                                                 // DAT_010a5784 (~8.0)
    m.st<float>(self + 0x20u, rf(b24_x87mul(b24_x87mul(d84, (double)m.f32(afSource + 0x18u)), (double)m.f32(self + 0x1cu))));
    const double d88 = (double)m.f32(0x010a5788u);                                                 // DAT_010a5788 (~180.0)
    m.st<float>(self + 0x24u, rf(b24_x87mul(b24_x87mul(d88, (double)m.f32(afSource + 0x18u)), (double)m.f32(self + 0x18u))));
    m.st<float>(self + 0x4u,  rf((double)m.f32(afSource + 0x18u)));                                // this[0x4] = source[6]
}

// @fnv 0x00dfb1e0 args=i,i,r0x40:f,f,i,i,i,i  TransformRadiusInput::UpdateFields_00dfb1e0(int a1, int a2,
// const __m128* source, float a4, int a5, int a6, int a7, int a8) -> void. __thiscall (self=ecx). x87+SSE. ret 0x20.
// this[0]/[0x10]/[0x20]/[0x30] = source[0..3] (movaps 16B). this[0x50]=rf(a4*a4) (fld a4 quiets sNaN). this[0x40] =
// broadcast(a4) (movss RAW bits). ints this[0x54]=a1,[0x58]=a2,[0x60]=a5,[0x64]=a6,[0x68]=a7,[0x6c]=a8; this[0x5c]=0.
// self is a distinct region from source, so write order is free.
void UpdateFields_00dfb1e0(fnvg::Mem m, fnvg::gaddr self, int32_t a1, int32_t a2, fnvg::gaddr source, float a4,
                           int32_t a5, int32_t a6, int32_t a7, int32_t a8) {
    m.st<V16b24>(self + 0x0u,  m.ld<V16b24>(source + 0x0u));          // source[0]
    m.st<V16b24>(self + 0x10u, m.ld<V16b24>(source + 0x10u));         // source[1]
    m.st<V16b24>(self + 0x20u, m.ld<V16b24>(source + 0x20u));         // source[2]
    m.st<V16b24>(self + 0x30u, m.ld<V16b24>(source + 0x30u));         // source[3]
    m.st<float>(self + 0x50u, rf(b24_x87mul((double)a4, (double)a4)));   // a4*a4 (fld quiets sNaN; x87 larger-significand)
    uint32_t a4b; memcpy(&a4b, &a4, 4);                               // movss raw bits
    for (uint32_t k = 0; k < 4u; ++k) m.st<uint32_t>(self + 0x40u + k * 4u, a4b);   // broadcast(a4)
    m.st<uint32_t>(self + 0x54u, (uint32_t)a1);
    m.st<uint32_t>(self + 0x58u, (uint32_t)a2);
    m.st<uint32_t>(self + 0x5cu, 0x0u);
    m.st<uint32_t>(self + 0x60u, (uint32_t)a5);
    m.st<uint32_t>(self + 0x64u, (uint32_t)a6);
    m.st<uint32_t>(self + 0x68u, (uint32_t)a7);
    m.st<uint32_t>(self + 0x6cu, (uint32_t)a8);
}

// @fnv 0x00e21e60 ret=x87 args=r0xc0:f  hkgpMesh_WeldingPolicy_addLeaf(leaf) -> float(1.0). __thiscall (self=ecx). SSE+x87. ret 0x4.
// sum = leaf->v10(+0x10) + leaf->v00(+0x0); mid = sum * broadcast(0.5@0x1016248); d = mid - this->m_v10(self+0x10);
// sq = d*d; dist = sq.z + (sq.y + sq.x). if (dist <= this->m_f20@self+0x20) this->m_u24@self+0x24 = leaf->m_u20@leaf+0x20.
// return 1.0. PLAIN-safe: no float output; the only decision is dist<=m_f20, where a NaN dist (ANY payload) makes the C
// '<=' false and skips the store exactly as the exe's unordered fcompp does — so the SSE NaN choice is irrelevant here.
float hkgpMesh_WeldingPolicy_addLeaf_00e21e60(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr leaf) {
    const V16b24 v00 = m.ld<V16b24>(leaf + 0x0u);
    const V16b24 v10 = m.ld<V16b24>(leaf + 0x10u);
    const float   half = m.f32(0x01016248u);                         // 0.5 (broadcast)
    const V16b24 tv10 = m.ld<V16b24>(self + 0x10u);                  // this->m_v10
    float sq[4];
    for (int l = 0; l < 4; ++l) {
        float a, b, c;
        memcpy(&a, &v10.w[l], 4); memcpy(&b, &v00.w[l], 4); memcpy(&c, &tv10.w[l], 4);
        const float sum = a + b;                                     // addps dest=v10
        const float mid = sum * half;                                // mulps dest=sum
        const float d   = mid - c;                                   // subps dest=mid, src=this->m_v10
        sq[l] = d * d;                                               // mulps
    }
    const float dist = sq[2] + (sq[1] + sq[0]);                      // addss (sq.y+sq.x), then sq.z + that
    if (dist <= m.f32(self + 0x20u)) m.st<uint32_t>(self + 0x24u, m.u32(leaf + 0x20u));
    return 1.0f;
}

// @fnv 0x007fb730 args=r0x30:f,r0x30:f  FUN_007fb730::Add(output, const* input) -> gaddr(output). __thiscall (this=ecx). x87. ret 0x8.
// this={x@0,y@4,z@8}. output[l] = rf(this[l] + input[l]) (fld this; fadd input; this first operand), computed x,y,z then
// stored to output (compute-all-before-store). return output. x87 larger-significand on two-NaN via b24_x87add.
fnvg::gaddr FUN_007fb730_Add(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr output, fnvg::gaddr input) {
    const float rx = rf(b24_x87add((double)m.f32(self + 0x0u), (double)m.f32(input + 0x0u)));
    const float ry = rf(b24_x87add((double)m.f32(self + 0x4u), (double)m.f32(input + 0x4u)));
    const float rz = rf(b24_x87add((double)m.f32(self + 0x8u), (double)m.f32(input + 0x8u)));
    m.st<float>(output + 0x0u, rx);
    m.st<float>(output + 0x4u, ry);
    m.st<float>(output + 0x8u, rz);
    return output;
}

// @fnv 0x005f2ac0 args=i,f  SetRecordValue(uint uiIndex, float afValue) -> void. __thiscall (this=ecx). x87. ret 0x8.
// if (uiIndex < this->m_34@0x34 [UNSIGNED] && this->m_38@0x38 != 0): val = afValue * DAT_010484f0[qword double, ~250.0];
// the exe sets round-toward-zero then fistp -> (int32_t)val (indefinite 0x80000000 on NaN/overflow); store its low byte
// to this->m_38[uiIndex].m_04 = *(m_38) + uiIndex*0x10 + 4.
void SetRecordValue_005f2ac0(fnvg::Mem m, fnvg::gaddr self, uint32_t uiIndex, float afValue) {
    if (uiIndex >= m.u32(self + 0x34u)) return;                          // jb (unsigned): proceed only if uiIndex < m_34
    const fnvg::gaddr arr = m.u32(self + 0x38u);
    if (arr == 0u) return;
    const double val = (double)afValue * m.f64(0x010484f0u);            // fmul qword DAT (double)
    int32_t iv;
    if (val != val || val >= 2147483648.0 || val < -2147483648.0) iv = (int32_t)0x80000000u;  // fistp indefinite
    else iv = (int32_t)val;                                             // truncate toward zero (RC set to 0xc00)
    m.st<uint8_t>(arr + uiIndex * 0x10u + 0x4u, (uint8_t)iv);
}

// @fnv 0x00e31410 args=r0x40:f,r0x20:f  Runtime_ProcessEntries(out, AvgSrc* s) -> gaddr(out). __cdecl. SSE+x87. ret 0x0.
// n = s->count@+4. *out = 0. if (n>0): p = s->values@+0 (ptr); sum += load_ps(p + i*0x10) for i<n (addps dest = the loaded
// value, first operand); *out = sum. inv = rf(1.0 / (double)(int32_t)n) (x87 fild/fld1/fdivrp). *out = broadcast(inv) * *out
// (mulps dest = broadcast(inv), first). return out. SSE dest-first + 0xffc00000 on invalid (n=0 -> inv=inf, 0*inf -> NaN).
fnvg::gaddr Runtime_ProcessEntries_00e31410(fnvg::Mem m, fnvg::gaddr out, fnvg::gaddr s) {
    const int32_t n = (int32_t)m.u32(s + 0x4u);
    V16b24 sum = {{0u, 0u, 0u, 0u}};
    m.st<V16b24>(out, sum);                                             // xorps; movaps [out] = 0
    if (n > 0) {
        fnvg::gaddr p = m.u32(s + 0x0u);                                // s->values
        for (int32_t i = 0; i < n; ++i) {
            const V16b24 v = m.ld<V16b24>(p);
            sum.w[0] = b24_sse_add(v.w[0], sum.w[0]);  sum.w[1] = b24_sse_add(v.w[1], sum.w[1]);   // addps value,sum dest=value
            sum.w[2] = b24_sse_add(v.w[2], sum.w[2]);  sum.w[3] = b24_sse_add(v.w[3], sum.w[3]);
            p += 0x10u;
        }
        m.st<V16b24>(out, sum);
    }
    const float inv = rf(1.0 / (double)n);                              // fild n; fld1; fdivrp -> 1.0/n; fstp dword
    uint32_t invb; memcpy(&invb, &inv, 4);
    const V16b24 cur = m.ld<V16b24>(out);                              // movaps [out] (reload)
    V16b24 res;
    res.w[0] = b24_sse_mul(invb, cur.w[0]);  res.w[1] = b24_sse_mul(invb, cur.w[1]);   // mulps bcast(inv),out dest=inv
    res.w[2] = b24_sse_mul(invb, cur.w[2]);  res.w[3] = b24_sse_mul(invb, cur.w[3]);
    m.st<V16b24>(out, res);
    return out;
}

// @fnv 0x00cd55b0  MProduct::hkMatrix3_setMul(const MProduct& aTb, const MProduct& bTc) -> void. __thiscall (this=ecx). SSE. ret 0x8.
// aTb=[ebp+8], bTc=[ebp+0xc]. aTb columns col0/col1/col2 @ aTb+0/0x10/0x20 are cached up front (so this==aTb aliasing uses
// the originals). For each column i: this->col_i = bTc_i.x*col0 + bTc_i.y*col1 + bTc_i.z*col2, where x/y/z are broadcasts of
// bTc col i lanes 0/1/2. Dest-first SSE (b24_sse) for strict NaN: mul dest = the broadcast; adds dest = the running sum.
void hkMatrix3_setMul_00cd55b0(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr aTb, fnvg::gaddr bTc) {
    const V16b24 col0 = m.ld<V16b24>(aTb + 0x0u);
    const V16b24 col1 = m.ld<V16b24>(aTb + 0x10u);
    const V16b24 col2 = m.ld<V16b24>(aTb + 0x20u);
    for (uint32_t i = 0; i < 3u; ++i) {
        const V16b24 v = m.ld<V16b24>(bTc + i * 0x10u);
        const uint32_t x = v.w[0], y = v.w[1], z = v.w[2];               // broadcast lanes 0/1/2
        V16b24 r;
        for (int l = 0; l < 4; ++l) {
            const uint32_t xy = b24_sse_add(b24_sse_mul(x, col0.w[l]), b24_sse_mul(y, col1.w[l]));  // x*col0 + y*col1
            r.w[l] = b24_sse_add(xy, b24_sse_mul(z, col2.w[l]));         // + z*col2
        }
        m.st<V16b24>(self + i * 0x10u, r);
    }
}

// @fnv 0x00800740 size=0x2ac  FOVATSEffectManager_UpdateBurst(float f) -> void. __thiscall (self=ecx). x87. ret 0x4.
// v = f - this[0x29c]. if (v > this[0x2a0]) this[0x298](byte)=0; else { r = 1.0 - v/this[0x2a0]; this[0x2a8] = this[0x2a4]*r }.
// A NaN v takes the else branch (the exe's unordered fcompp -> jp else, matching C 'v > thresh' == false). x87 helpers keep
// the NaN payload strict on the float output this[0x2a8].
void UpdateBurst_00800740(fnvg::Mem m, fnvg::gaddr self, float f) {
    const float v = rf(b24_x87sub((double)f, (double)m.f32(self + 0x29cu)));   // v = f - this[0x29c]
    const double thresh = (double)m.f32(self + 0x2a0u);
    if ((double)v > thresh) {                                                  // v > thresh (NaN -> false -> else)
        m.st<uint8_t>(self + 0x298u, 0u);
    } else {
        const float r = rf(b24_x87sub(1.0, b24_x87div((double)v, thresh)));    // 1.0 - v/thresh (x87, one rf)
        m.st<float>(self + 0x2a8u, rf(b24_x87mul((double)m.f32(self + 0x2a4u), (double)r)));  // this[0x2a4] * r
    }
}

// @fnv 0x00c9a6e0  BlendKeyArrayReset::ResetEntriesAndCapacity() -> void. __thiscall (self=ecx). x87. ret 0x0.
// count = this->m_uiSize@0xc (unsigned; count==0 skips the loop). negOne = DAT_01012054 (-1.0); fZero = rf(0.0 /
// DAT_01017a40[qword, 100.0]) = 0.0. For i<count: base=this->m_pBase@0x4; base[i*0xc + 0]=negOne, +4=fZero, +8=fZero (fst,
// so stored as float). Then this[0x10]=0 (m_uiESize), this[0xc]=0 (m_uiSize).
void ResetEntriesAndCapacity_00c9a6e0(fnvg::Mem m, fnvg::gaddr self) {
    if (m.u32(self + 0xcu) != 0u) {                                      // cmp [ecx+0xc],0; jbe skip (count==0)
        const float negOne = m.f32(0x01012054u);                         // fld [0x1012054] (-1.0) — held in x87 across loop
        const float fZero  = rf(0.0 / m.f64(0x01017a40u));               // fldz; fdiv qword (100.0) -> 0.0 — held across loop
        for (uint32_t i = 0; ; ++i) {
            const fnvg::gaddr base = m.u32(self + 0x4u);                  // mov eax,[ecx+0x4] RE-READ each iter (never-cache:
            const fnvg::gaddr e = base + i * 0xcu;                        //   if entries alias self, a prior store rewrote base)
            m.st<float>(e + 0x0u, negOne);                               // fst (store x87 double as float)
            m.st<float>(e + 0x4u, fZero);
            m.st<float>(e + 0x8u, fZero);
            if (i + 1u >= m.u32(self + 0xcu)) break;                      // inc edx; cmp edx,[ecx+0xc] RE-READ; jb loops while <
        }
    }
    m.st<uint32_t>(self + 0x10u, 0u);                                     // m_uiESize = 0
    m.st<uint32_t>(self + 0xcu,  0u);                                     // m_uiSize  = 0
}

// @fnv 0x00ddd040 args=r0x1:p,r0x10:f,r0x10:f  IsDotProductBelowThreshold(out, a, b) -> gaddr(out). __cdecl. SSE+x87. ret 0x0.
// a=[ebp+0xc], b=[ebp+0x10] are pointers to __m128 (S_P-by-value wraps a pointer). prod = a->q * b->q (mulps); dot = prod.z
// + (prod.y + prod.x) (addss chain); d = fabs(dot). *out = (|dot| < DAT_0103c7c8[qword double ~0.05]) ? 1 : 0. return out.
// PLAIN-safe: output is a byte, and a NaN dot (any payload) makes the C '<' false -> *out=0, exactly as the exe's unordered
// fcomp -> jp -> r=0. So the SSE NaN choice is irrelevant.
fnvg::gaddr IsDotProductBelowThreshold_00ddd040(fnvg::Mem m, fnvg::gaddr out, fnvg::gaddr a, fnvg::gaddr b) {
    const V16b24 va = m.ld<V16b24>(a);
    const V16b24 vb = m.ld<V16b24>(b);
    float prod[4];
    for (int l = 0; l < 4; ++l) { float x, y; memcpy(&x,&va.w[l],4); memcpy(&y,&vb.w[l],4); prod[l] = x * y; }  // mulps
    const float dot = prod[2] + (prod[1] + prod[0]);                     // addss: (prod.y+prod.x), then prod.z + that
    const float d = fabsf(dot);                                          // fabs
    const uint8_t r = ((double)d < m.f64(0x0103c7c8u)) ? 1u : 0u;        // fcomp qword; NaN -> false -> 0
    m.st<uint8_t>(out, r);
    return out;
}

// @fnv 0x00e3a4d0 args=i,r0x10:f  hkpPoweredChainMapper::SetLinkVector(int chainIndex, const __m128& vec) -> void. __thiscall (this=ecx). SSE. ret 0x8.
// No FP math — a movaps copy loop. linkInfo = this->m_links.m_data@0x8 + chainIndex*0xc; count = linkInfo->m_iLinkIndex@+4
// (signed; <=0 skips). For i<count: target = this->m_targets.m_data@0x14 + (linkInfo->m_iChainIndex@+0 + i)*8;
// runtime = (*target@+0)->m_pRuntime@+0x18; idx = target->m_targetIndex@+4; copy vec (16B) to runtime + idx*0x50 + 0x20.
// vec, this[0x14], linkInfo fields are re-read each iter (never-cache). FLAG: deep pointer chain (this[8]->links,
// this[0x14]->targets, target[0]->m_pChainInstance, inst[0x18]->m_pRuntime) needs a valid object graph in the harness;
// vec is a pointer to a 16-byte __m128.
void SetLinkVector_00e3a4d0(fnvg::Mem m, fnvg::gaddr self, int32_t chainIndex, fnvg::gaddr vec) {
    const fnvg::gaddr linkInfo = m.u32(self + 0x8u) + (uint32_t)chainIndex * 0xcu;   // m_links.m_data + chainIndex*12
    for (int32_t i = 0; i < (int32_t)m.u32(linkInfo + 0x4u); ++i) {                  // m_iLinkIndex (re-read each iter)
        const int32_t chainIdx = (int32_t)m.u32(linkInfo + 0x0u);                    // m_iChainIndex
        const fnvg::gaddr targets = m.u32(self + 0x14u);                             // m_targets.m_data
        const V16b24 v = m.ld<V16b24>(vec);                                          // movaps [ebx] (vec, re-read)
        const fnvg::gaddr target = targets + (uint32_t)(chainIdx + i) * 0x8u;        // target (8 bytes)
        const uint32_t idx = m.u32(target + 0x4u);                                   // m_targetIndex
        const fnvg::gaddr inst = m.u32(target + 0x0u);                               // m_pChainInstance
        const fnvg::gaddr runtime = m.u32(inst + 0x18u);                             // m_pRuntime
        m.st<V16b24>(runtime + idx * 0x50u + 0x20u, v);                              // m_pRuntime[idx].m_vVectorData
    }
}

// @fnv 0x00e43540 ret=x87 args=i,r0x340:f,r0x40:f,i  calcAcceleratorInput(int aiUnused, Arg1* a1, Arg2* a2, int aiUnused2)
// -> float(ST0). __thiscall (self=ecx). x87. ret 0x10. v = (a1->unkcc@0xcc != 0 && this->m_autoReverse@0x14 != 0) ?
// rf(-a2->unk0c@0xc) : rf(a2->unk0c) (fchs path vs plain; fstp rounds to float). if (m_autoReverse==0 && a1->unkcc!=0)
// return 1.0. if (v > 0.0) return 0.0 (a NaN v -> else, matching the unordered fcom). else return rf(v * DAT_0101a6b0
// [qword -1.0]) — v is the first/dest operand; x87 larger-significand via b24_x87mul (a NaN v propagates quieted).
float calcAcceleratorInput_00e43540(fnvg::Mem m, fnvg::gaddr self, int32_t aiUnused, fnvg::gaddr a1, fnvg::gaddr a2, int32_t aiUnused2) {
    (void)aiUnused; (void)aiUnused2;
    const uint8_t unkcc   = m.u8(a1 + 0xccu);                 // a1->unkcc
    const uint8_t autoRev = m.u8(self + 0x14u);              // this->m_autoReverse
    const float v = (unkcc != 0u && autoRev != 0u)
                      ? rf(-(double)m.f32(a2 + 0xcu))         // fld a2->unk0c; fchs; fstp (rounded)
                      : rf((double)m.f32(a2 + 0xcu));         // fld a2->unk0c; fstp
    if (autoRev == 0u && unkcc != 0u) return 1.0f;            // fld1; ret
    if ((double)v > 0.0) return 0.0f;                         // fcom v vs 0.0; v>0 -> return 0.0 (NaN -> else)
    return rf(b24_x87mul((double)v, m.f64(0x0101a6b0u)));     // v * -1.0 (DAT qword); v first operand
}

}  // namespace fnvg::hand
