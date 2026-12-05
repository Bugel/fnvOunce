// Guest-layout hand-port batch 23 (Claude's set) — a point scale, a Frobenius norm, a rigid-body transform copy, and a
// bounds validator. Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch23.md. x87 in host double, rf() at each
// fstp dword; SSE/movaps = raw 16-byte copies (bit-exact). CRT sqrt in double. -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>
#include <string.h>

namespace fnvg::hand {

using fnvg::rf;

struct V16b23 { uint32_t w[4]; };   // movaps block: raw 16-byte copy, preserves any bit pattern (incl NaN).

// x87 x86-exact binary op (mirrors tests/lifted/lifted_x86nan.h X87_*, option B): two NaNs -> larger significand quieted
// (tie -> left/dest); one NaN -> it quieted; invalid op -> default -qNaN 0xfff8... (rf -> 0xffc00000). For strict exactness.
static inline bool   b23_dnan(double d){ uint64_t u; memcpy(&u,&d,8); return (u & 0x7fffffffffffffffull) > 0x7ff0000000000000ull; }
static inline double b23_x87pick(double a, double b){
    uint64_t ba, bv; memcpy(&ba,&a,8); memcpy(&bv,&b,8);
    const bool na = b23_dnan(a), nb = b23_dnan(b);
    uint64_t w = (na && nb) ? (((bv & 0x000fffffffffffffull) > (ba & 0x000fffffffffffffull)) ? bv : ba)
                            : (na ? ba : bv);
    w |= 0x0008000000000000ull;
    double r; memcpy(&r,&w,8); return r;
}
static inline double b23_x87fix(double r){ if (b23_dnan(r)){ uint64_t w=0xfff8000000000000ull; double d; memcpy(&d,&w,8); return d; } return r; }
static inline double b23_x87mul(double a, double b){ return (b23_dnan(a)||b23_dnan(b)) ? b23_x87pick(a,b) : b23_x87fix(a*b); }
static inline double b23_x87div(double a, double b){ return (b23_dnan(a)||b23_dnan(b)) ? b23_x87pick(a,b) : b23_x87fix(a/b); }
static inline double b23_x87add(double a, double b){ return (b23_dnan(a)||b23_dnan(b)) ? b23_x87pick(a,b) : b23_x87fix(a+b); }
static inline double b23_x87sub(double a, double b){ return (b23_dnan(a)||b23_dnan(b)) ? b23_x87pick(a,b) : b23_x87fix(a-b); }

// SSE lane op, x86-exact (mirrors lx86::sse_lane): dest(first) NaN wins quieted (|0x00400000), else src NaN quieted, else
// the op; an invalid op on non-NaN inputs -> default NaN 0xffc00000. op: 0=add, 1=sub, 2=mul. Operates on raw 32-bit bits.
static inline bool     b23_fnan(float f){ uint32_t u; memcpy(&u,&f,4); return (u & 0x7fffffffu) > 0x7f800000u; }
static inline uint32_t b23_sse(uint32_t da, uint32_t sb, int op){
    float a, b; memcpy(&a,&da,4); memcpy(&b,&sb,4);
    if (b23_fnan(a)) return da | 0x00400000u;
    if (b23_fnan(b)) return sb | 0x00400000u;
    const float r = (op == 0) ? (a + b) : (op == 1) ? (a - b) : (a * b);
    if (b23_fnan(r)) return 0xffc00000u;
    uint32_t rb; memcpy(&rb,&r,4); return rb;
}
static inline uint32_t b23_sse_add(uint32_t a, uint32_t b){ return b23_sse(a,b,0); }
static inline uint32_t b23_sse_sub(uint32_t a, uint32_t b){ return b23_sse(a,b,1); }
static inline uint32_t b23_sse_mul(uint32_t a, uint32_t b){ return b23_sse(a,b,2); }

// x86 MINPS/MAXPS lane select on RAW bits. MINPS dst,src = (dst<src)?dst:src; MAXPS dst,src = (dst>src)?dst:src.
// The compare is a float <; C '<'/'>' are false when unordered (NaN), so a NaN in EITHER operand -> src wins, matching
// x86 (minps/maxps return the second operand on unordered). +0 vs -0: 0<0 / 0>0 both false -> src wins, also matching.
// The winning lane's FULL 32 bits are copied (payloads, signed zero preserved) — so select on bits, not on the float.
static inline uint32_t b23_minps(uint32_t dst, uint32_t src){ float a, b; memcpy(&a,&dst,4); memcpy(&b,&src,4); return (a < b) ? dst : src; }
static inline uint32_t b23_maxps(uint32_t dst, uint32_t src){ float a, b; memcpy(&a,&dst,4); memcpy(&b,&src,4); return (a > b) ? dst : src; }

// @fnv 0x00633b40 args=r0x30:f,f  NiPoint3::ScaleTo(NiPoint3* dst, float scale) -> gaddr(dst). __thiscall. x87. ret 0x8.
// this={x@0,y@4,z@8}. The exe copies this.x/y/z to stack locals, computes fx=rf(x*scale), fy, fz (all 3), THEN stores
// to dst (compute-all-before-store, so dst==this aliasing is safe). fld this[off]; fmul scale -> this[off] first operand.
fnvg::gaddr NiPoint3_ScaleTo_00633b40(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr dst, float scale) {
    const float fx = rf((double)m.f32(self + 0x0u) * (double)scale);   // fld this.x; fmul scale; fstp dword
    const float fy = rf((double)m.f32(self + 0x4u) * (double)scale);
    const float fz = rf((double)m.f32(self + 0x8u) * (double)scale);
    m.st<float>(dst + 0x0u, fx);
    m.st<float>(dst + 0x4u, fy);
    m.st<float>(dst + 0x8u, fz);
    return dst;
}

// @fnv 0x00cd5340 ret=x87 regs=eax args=r0xc0:f  _frobeniusNorm(const Mat* M) -> float(ST0). __cdecl, M passed in EAX
// (noinline static, LTCG register convention — the exe uses eax as M with no stack load). x87.
// sum=0.0f; for 3 column-groups (base 0,4,8): sum = rf(M[base]^2 + sum); sum = rf(M[base+0x10]^2 + sum);
// sum = rf(M[base+0x20]^2 + sum). Each square stays in x87 double (NOT rounded), add in double, round to float at the
// fstp [esp] store of sum. Then return rf(sqrt((double)sum)) — fsqrt in double, rounded to float, reloaded as ST0.
float frobeniusNorm_00cd5340(fnvg::Mem m, fnvg::gaddr M) {
    float sum = 0.0f;
    for (uint32_t base = 0u; base <= 0x8u; base += 4u) {
        const double e0 = (double)m.f32(M + base + 0x0u);
        sum = rf(e0 * e0 + (double)sum);
        const double e1 = (double)m.f32(M + base + 0x10u);
        sum = rf(e1 * e1 + (double)sum);
        const double e2 = (double)m.f32(M + base + 0x20u);
        sum = rf(e2 * e2 + (double)sum);
    }
    return rf(sqrt((double)sum));   // fld sum; fsqrt (double); fstp dword (round); fld; ret ST0
}

// @fnv 0x00c8d280 args=r0x100:f  bhkRigidBody::GetTransform(S8d280_Mat* arTrans) -> gaddr(arTrans). __thiscall (self=ecx).
// x87+SSE. phkObject@this+0x8. If this && phkObject: copy 4 rows (16B movaps each) from phk+0xf0/+0x100/+0x110/+0x120
// to arTrans+0x0/0x10/0x20/0x30. Else setIdentity: zero all 0x40 bytes, then diag arTrans+0x0/+0x14/+0x28 = 1.0f.
fnvg::gaddr bhkRigidBody_GetTransform_00c8d280(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr arTrans) {
    if (self != 0u) {
        const fnvg::gaddr phk = m.u32(self + 0x8u);
        if (phk != 0u) {
            for (uint32_t r = 0; r < 4u; ++r)
                m.st<V16b23>(arTrans + r * 0x10u, m.ld<V16b23>(phk + 0xf0u + r * 0x10u));   // movaps rows (raw 16B)
            return arTrans;
        }
    }
    const V16b23 zero = {{0u, 0u, 0u, 0u}};
    for (uint32_t r = 0; r < 4u; ++r) m.st<V16b23>(arTrans + r * 0x10u, zero);              // xorps/movaps: zero 0x40
    m.st<float>(arTrans + 0x0u,  1.0f);                                                     // diag [0][0]
    m.st<float>(arTrans + 0x14u, 1.0f);                                                     // diag [1][1]
    m.st<float>(arTrans + 0x28u, 1.0f);                                                     // diag [2][2]
    return arTrans;
}

// @fnv 0x00da0b30 args=r0x10:i  FnvBounds::ValidateBounds(char* pbValid) -> gaddr(pbValid). __thiscall. x87.
// this: minimum[3]@0x0, maximum[3]@0x10. Per axis 0..2: if min[axis]'s exponent is all-ones (inf OR NaN) -> invalid;
// else if max[axis]'s exponent is all-ones -> invalid; else if min[axis] > max[axis] -> invalid. By the time the float
// compare runs both operands are finite (inf/NaN already rejected), so no NaN reaches the fcompp. *pbValid=valid?1:0.
fnvg::gaddr FnvBounds_ValidateBounds_00da0b30(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr pbValid) {
    for (uint32_t axis = 0u; axis < 3u; ++axis) {
        const uint32_t minb = m.u32(self + axis * 4u);
        if ((minb & 0x7f800000u) == 0x7f800000u) { m.st<uint8_t>(pbValid, 0u); return pbValid; }
        const uint32_t maxb = m.u32(self + 0x10u + axis * 4u);
        if ((maxb & 0x7f800000u) == 0x7f800000u) { m.st<uint8_t>(pbValid, 0u); return pbValid; }
        if (m.f32(self + axis * 4u) > m.f32(self + 0x10u + axis * 4u)) { m.st<uint8_t>(pbValid, 0u); return pbValid; }
    }
    m.st<uint8_t>(pbValid, 1u);
    return pbValid;
}

// @fnv 0x00e31470 args=r0x4:p,r0x10:f  hkArrayBase_ProcessEntries(sret, const hkArrayBase<MinVec4>& arr) -> gaddr(sret).
// __cdecl, sret convention (sret=[ebp+8] first positional pointer; arr=[ebp+0xc]). SSE. arr: m_data@0, m_iElementCount@4.
// result = m_data[0]; for i=1..count-1: result = MINPS(result, m_data[i]) per lane; store to sret. count<=1 => just copy.
fnvg::gaddr hkArrayBase_ProcessEntries_min_00e31470(fnvg::Mem m, fnvg::gaddr sret, fnvg::gaddr arr) {
    const fnvg::gaddr data = m.u32(arr + 0x0u);
    const int32_t count = (int32_t)m.u32(arr + 0x4u);
    V16b23 acc = m.ld<V16b23>(data);              // m_data[0]
    m.st<V16b23>(sret, acc);                       // exe writes sret early (mov [eax],esi x4)
    for (int32_t i = 1; i < count; ++i) {          // loop runs count-1 times over m_data[1..count-1]
        const V16b23 v = m.ld<V16b23>(data + (uint32_t)i * 0x10u);
        acc.w[0] = b23_minps(acc.w[0], v.w[0]);   // lanes unrolled (no l<4 count for the mutator to bump past the array)
        acc.w[1] = b23_minps(acc.w[1], v.w[1]);   // minps xmm0(acc),xmm1(v)
        acc.w[2] = b23_minps(acc.w[2], v.w[2]);
        acc.w[3] = b23_minps(acc.w[3], v.w[3]);
    }
    if (count > 1) m.st<V16b23>(sret, acc);        // movaps [eax],xmm0 only when the loop ran
    return sret;
}

// @fnv 0x00e314c0 args=r0x4:p,r0x10:f  hkArrayBase_ProcessEntries(sret, const hkArrayBase<MaxVec4>& arr) -> gaddr(sret).
// Twin of 0xe31470 but MAXPS. __cdecl sret. SSE. result = m_data[0]; for i=1..count-1: result = MAXPS(result, m_data[i]).
fnvg::gaddr hkArrayBase_ProcessEntries_max_00e314c0(fnvg::Mem m, fnvg::gaddr sret, fnvg::gaddr arr) {
    const fnvg::gaddr data = m.u32(arr + 0x0u);
    const int32_t count = (int32_t)m.u32(arr + 0x4u);
    V16b23 acc = m.ld<V16b23>(data);
    m.st<V16b23>(sret, acc);
    for (int32_t i = 1; i < count; ++i) {
        const V16b23 v = m.ld<V16b23>(data + (uint32_t)i * 0x10u);
        acc.w[0] = b23_maxps(acc.w[0], v.w[0]);   // lanes unrolled (no l<4 count for the mutator to bump past the array)
        acc.w[1] = b23_maxps(acc.w[1], v.w[1]);   // maxps xmm0(acc),xmm1(v)
        acc.w[2] = b23_maxps(acc.w[2], v.w[2]);
        acc.w[3] = b23_maxps(acc.w[3], v.w[3]);
    }
    if (count > 1) m.st<V16b23>(sret, acc);
    return sret;
}

// @fnv 0x005a7220 size=0x28  FUN_005a7220::Initialize() -> gaddr(this). __thiscall (self=ecx). x87. ret 0x0.
// Constant init: this[0]=this[4]=this[8]=this[0xc]=0 (int); this[0x10]=0.0f; this[0x14]=6 (int);
// this[0x18]=this[0x1c]=this[0x20] = dword@0x1023cd8 (255.0f, via fld/fstp round-trip = identity bit copy);
// this[0x24]=1 (int). Returns this (eax=[ebp-4]).
fnvg::gaddr FUN_005a7220_Initialize(fnvg::Mem m, fnvg::gaddr self) {
    m.st<uint32_t>(self + 0x0u, 0u);
    m.st<uint32_t>(self + 0x4u, 0u);
    m.st<uint32_t>(self + 0x8u, 0u);
    m.st<uint32_t>(self + 0xcu, 0u);
    m.st<float>(self + 0x10u, 0.0f);                       // fldz; fstp
    m.st<uint32_t>(self + 0x14u, 0x6u);
    const uint32_t c255 = m.u32(0x01023cd8u);              // the 255.0f constant (float->double->float is identity)
    m.st<uint32_t>(self + 0x18u, c255);
    m.st<uint32_t>(self + 0x1cu, c255);
    m.st<uint32_t>(self + 0x20u, c255);
    m.st<uint32_t>(self + 0x24u, 0x1u);
    return self;
}

// @fnv 0x00ac10c0 args=r0x30:f,r0x30:f  FUN_00ac10c0::AddOffset(NiPoint3* pDest, NiPoint3* pSource) -> gaddr(pDest).
// __thiscall (self=ecx). x87. ret 0x8. this={f0@0,f4@4,f8@8}. pDest[l] = rf(pSource[l] + this[l]) for l in x,y,z
// (pSource first operand, this second). Compute all 3 before storing (safe under pDest==pSource / pDest==this aliasing).
fnvg::gaddr FUN_00ac10c0_AddOffset(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr pDest, fnvg::gaddr pSource) {
    const float cx = rf((double)m.f32(pSource + 0x0u) + (double)m.f32(self + 0x0u));   // fld pSource.x; fadd this.f0
    const float cy = rf((double)m.f32(pSource + 0x4u) + (double)m.f32(self + 0x4u));
    const float cz = rf((double)m.f32(pSource + 0x8u) + (double)m.f32(self + 0x8u));
    m.st<float>(pDest + 0x0u, cx);
    m.st<float>(pDest + 0x4u, cy);
    m.st<float>(pDest + 0x8u, cz);
    return pDest;
}

// @fnv 0x006347c0 size=0x36c ret=x87 args=i,f,f  FUN_006347c0::InterpolateByIndex(int aiIndex, float b, float c) -> float(ST0).
// __thiscall (self=ecx). x87. ret 0xc. v=0x33 default. if (this[0x368](int32) > 0): if (aiIndex >= this[0x368]) aiIndex=0
// (the EXE's own reset, signed cmp); v = (uint8_t)this[0x64 + aiIndex]. Then
// return rf((double)(unsigned)v * DAT_010231e8[qword/double] * ((double)b - (double)c) + (double)c) — all x87 double,
// single rf at the fstp. NO extra bounds clamp of our own: read exactly this+0x64+aiIndex in the exe's order (count-check
// first, THEN the byte). A fuzzed garbage count that lets aiIndex land past the object faults into the guard page here
// just as the lifted does (fault_both). size=0x36c covers the count dword at 0x368; the object ends at its page end.
float FUN_006347c0_InterpolateByIndex(fnvg::Mem m, fnvg::gaddr self, int32_t aiIndex, float b, float c) {
    uint8_t v = 0x33u;
    const int32_t count = (int32_t)m.u32(self + 0x368u);           // cmp [this+0x368],0
    if (count > 0) {                                               // jle -> skip (v stays 0x33) when count <= 0
        if (aiIndex >= count) aiIndex = 0;                         // 006347e7: exe resets aiIndex to 0 (signed >=)
        v = m.u8(self + 0x64u + (uint32_t)aiIndex);                // mov cl, byte [this + aiIndex + 0x64] (32-bit wrap)
    }
    // Route every x87 op through the propagate/two-NaN pick so a NaN operand propagates (exe kept 7fc12345's payload;
    // plain host ops produced the canonical 7ff8.. — engine-port NaN bounce). Each op's first arg is the x87 dest (tie side).
    const double t = b23_x87mul((double)(uint32_t)v, m.f64(0x010231e8u)); // fild v; fmul qword (dest=v)
    const double d = b23_x87sub((double)b, (double)c);                    // fld b; fsub c (dest=b, tie->b)
    return rf(b23_x87add(b23_x87mul(t, d), (double)c));                   // fmulp (dest=t*…); fadd c (dest=t*d); fstp dword; ret ST0
}

// @fnv 0x00b13040 args=r0xc:f,r0xc:f  CVec3::Diff(sret, const CVec3& pt) -> gaddr(sret). __thiscall (this=ecx). x87. ret 0x8.
// sret convention: first positional pointer ([ebp+8]) = sret; pt = [ebp+0xc]. result[l] = rf(this[l] - pt[l]) (the exe uses
// fsubr dword[this] after fld pt, i.e. this - pt), computed x,y,z then stored to sret. Returns sret.
fnvg::gaddr CVec3_Diff_00b13040(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr sret, fnvg::gaddr pt) {
    const float dx = rf((double)m.f32(self + 0x0u) - (double)m.f32(pt + 0x0u));
    const float dy = rf((double)m.f32(self + 0x4u) - (double)m.f32(pt + 0x4u));
    const float dz = rf((double)m.f32(self + 0x8u) - (double)m.f32(pt + 0x8u));
    m.st<float>(sret + 0x0u, dx);
    m.st<float>(sret + 0x4u, dy);
    m.st<float>(sret + 0x8u, dz);
    return sret;
}

// @fnv 0x00b8aea0  ImageSpaceManager::ResetWeatherData() -> void. __thiscall (self=ecx). x87 (fld1/fldz constants). ret 0x0.
// Two constant-fill loops. I REPLICATE the exe's exact eax arithmetic (eax += 4 BEFORE each pair of stores, per the
// instruction order add@aeb1 then fst@aeb7) rather than precompute offsets, so the written addresses match the exe exactly
// regardless of any symx87 off-by-one. Loop1: eax=self+0x14c, 15 iters -> [eax-0x9c]=1.0, [eax-0x4]=0.0. Middle:
// self[0xf0/0xf4/0xf8]=1.0, self[0x188/0x18c/0x190]=0.0. Loop2: eax=self+0x1b0, 12 iters -> [eax-0x9c]=1.0, [eax-0x4]=0.0.
void ResetWeatherData_00b8aea0(fnvg::Mem m, fnvg::gaddr self) {
    fnvg::gaddr eax = self + 0x14cu;
    for (int edx = 15; edx > 0; --edx) { eax += 4u; m.st<float>(eax - 0x9cu, 1.0f); m.st<float>(eax - 0x4u, 0.0f); }
    m.st<float>(self + 0xf0u, 1.0f);  m.st<float>(self + 0xf4u, 1.0f);  m.st<float>(self + 0xf8u, 1.0f);
    m.st<float>(self + 0x188u, 0.0f); m.st<float>(self + 0x18cu, 0.0f); m.st<float>(self + 0x190u, 0.0f);
    eax = self + 0x1b0u;
    for (int c = 12; c > 0; --c) { eax += 4u; m.st<float>(eax - 0x9cu, 1.0f); m.st<float>(eax - 0x4u, 0.0f); }
}

// @fnv 0x00cdd320 args=r0x40:p,r0x40:f,r0x40:f  CopySelectedElements(obj, src, dst) -> void. __cdecl. SSE. ret 0x0.
// count = obj[0x1c](int32). if count<=0 return. for i=0..count-1: flags = obj[0x18] (ptr, RE-READ each iter); if
// flags[i*8 + 4](byte) != 0: copy 16 bytes src[i*0x30] -> dst[i*0x30] (movaps). Stride 0x30 on src/dst (the exe tracks
// src as esi=src-dst then [esi+dst_cur]), stride 8 on the flag array.
// FLAG: obj->unk18 (obj+0x18) is a 2nd-level pointer to the flag array; it must resolve to >= count*8 bytes.
void CopySelectedElements_00cdd320(fnvg::Mem m, fnvg::gaddr obj, fnvg::gaddr src, fnvg::gaddr dst) {
    const int32_t count = (int32_t)m.u32(obj + 0x1cu);
    if (count <= 0) return;                                            // test edx; jle
    for (int32_t i = 0; i < count; ++i) {
        const fnvg::gaddr flags = m.u32(obj + 0x18u);                  // mov ebx,[edi+0x18] RE-READ each iter
        if (m.u8(flags + (uint32_t)i * 8u + 4u) != 0u)                 // cmp byte[ebx+8*eax+4],0; je skip
            m.st<V16b23>(dst + (uint32_t)i * 0x30u, m.ld<V16b23>(src + (uint32_t)i * 0x30u));  // movaps copy 16B
    }
}

// @fnv 0x00c90e60 size=0x60 args=f,f  UpdateFields_00c90e60(float fRadius, float glyph) -> void. __thiscall (self=ecx). x87+SSE. ret 0x8.
// self[0x4]=fRadius; fHalf=rf(0.5[qword@0x1011588] * fRadius); self[0xc]=fHalf; self[0x8]=glyph; self[0x50]=rf(glyph/fRadius);
// self[0x58]=rf(glyph/fHalf); self[0x54]=rf(fRadius/glyph); self[0x30..0x3f]=broadcast(self[0x54]);
// self[0x40..0x4f]=broadcast(self[0x50]); self[0x5c]=rf(fHalf/glyph). Scalar math x87 double, rf at each fstp; fHalf is the
// ROUNDED float (fstp then reloaded) used in the two /fHalf divides. Broadcasts read the STORED float bits of 0x54/0x50.
void UpdateFields_00c90e60(fnvg::Mem m, fnvg::gaddr self, float fRadius, float glyph) {
    m.st<float>(self + 0x4u, rf((double)fRadius));                             // fld/fstp quiets sNaN passthrough
    const float fHalf = rf(b23_x87mul(m.f64(0x01011588u), (double)fRadius));   // 0.5(double) * fRadius; fstp dword (round)
    m.st<float>(self + 0xcu, fHalf);
    m.st<float>(self + 0x8u, rf((double)glyph));                               // fld/fstp quiets sNaN passthrough
    m.st<float>(self + 0x50u, rf(b23_x87div((double)glyph, (double)fRadius)));  // x87 larger-significand on two-NaN
    m.st<float>(self + 0x58u, rf(b23_x87div((double)glyph, (double)fHalf)));
    m.st<float>(self + 0x54u, rf(b23_x87div((double)fRadius, (double)glyph)));
    const uint32_t b54 = m.u32(self + 0x54u);                         // movss [ecx+0x54]; shufps 0 -> broadcast
    for (uint32_t k = 0; k < 4u; ++k) m.st<uint32_t>(self + 0x30u + k * 4u, b54);
    const uint32_t b50 = m.u32(self + 0x50u);                         // movss [ecx+0x50]; shufps 0 -> broadcast
    for (uint32_t k = 0; k < 4u; ++k) m.st<uint32_t>(self + 0x40u + k * 4u, b50);
    m.st<float>(self + 0x5cu, rf(b23_x87div((double)fHalf, (double)glyph)));
}

// @fnv 0x00c9dcd0 args=r0x20:p,i,r0x40:f  convertVertexIdsToVerticesImpl(ids, int count, output) -> void. __thiscall (self=ecx). SSE. ret 0xc.
// self->halfExtents@0x20. for i = count-1 downto 0 (count iters): id = *ids (u16); output->quad(16B) = DAT_010c7030[id] *
// halfExtents (mulps, DAT first operand, per-lane single); output[+0xc] = id | 0x3f000000 (overwrites lane 3); output+=0x10;
// ids+=2. halfExtents RE-READ each iteration (movaps [ecx+0x20] inside the loop). DAT_010c7030[id] = *(0x10c7030 + id*0x10).
void convertVertexIdsToVerticesImpl_00c9dcd0(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr ids, int32_t count, fnvg::gaddr output) {
    for (int32_t i = count - 1; i >= 0; --i) {
        const uint32_t id = m.u16(ids);                               // movzx eax, word [esi]
        const V16b23 he  = m.ld<V16b23>(self + 0x20u);                // movaps [ecx+0x20] re-read each iter
        const V16b23 tbl = m.ld<V16b23>(0x010c7030u + id * 0x10u);    // DAT_010c7030[id]
        V16b23 val;
        for (int l = 0; l < 4; ++l) {                                 // mulps xmm0(DAT),xmm1(he) per-lane single
            float a, b; memcpy(&a, &tbl.w[l], 4); memcpy(&b, &he.w[l], 4);
            const float r = a * b; memcpy(&val.w[l], &r, 4);
        }
        m.st<V16b23>(output + 0x0u, val);                             // movaps output->quad
        m.st<uint32_t>(output + 0xcu, id | 0x3f000000u);              // output->id (overwrites lane 3)
        output += 0x10u;
        ids    += 0x2u;
    }
}

// @fnv 0x00c7f690 args=r0x40:f,r0x40:f  hkVector4_setTransformedInversePos(apMatrix, apVector) -> void. __thiscall
// (NOT a caveat: the sphere-box agents 0xd3c5b0/0xd3c910/0xd3cc00 copy this result's SIGN BITS into the contact normal
//  via andps sign-mask/xorps, so the NaN sign is observable behaviour — made EXACT with dest-first SSE, not floats=.)
// (self=ecx = OUTPUT vector). SSE. ret 0x8. Columns: c0=mat[0], c1=mat[0x10], c2=mat[0x20], c3=mat[0x30].
// vDelta = apVector->q - c3 (subps, per-lane single). A transposed 3x3 is assembled by the exe's shuffle chain
// (unpcklps/unpckhps/movlhps/movhlps/shufps) into three rows, reproduced here as RAW 32-bit lane moves (bit-exact):
//   a0 = [c0.0, c1.0, c2.0, c2.1]   (movlhps(vTmp0,c2); vTmp0=unpcklps(c0,c1))
//   a1 = [c0.1, c1.1, c2.1, c2.3]   (movhlps(a0,vTmp0) then shufps(...,c2,0xd4))
//   a2 = [c0.2, c1.2, c2.2, c2.3]   (shufps(unpckhps(c0,c1), c2, 0xe4))
// x/y/z = broadcast vDelta lane 0/1/2. result[i] = (vD.1*a1[i] + vD.0*a0[i]) + a2[i]*vD.2 — per-lane single, dest-first
// (mulps y,a1 / x,a0 / a2,z), grouping fixed as (y*a1)+(x*a0) then +(a2*z). Stored (movaps) to self.
// (Fallback if the oracle shows NaN-payload-only diffs on this float-typed vector output: add floats=0x0-0x10 for the
//  manual_nan caveat — do NOT regroup. The oracle compiles the lifted at -O2, which only commutes add operands within the
//  same grouping, so a persistent NaN-choice diff on these float cells is a caveat, not an arithmetic error.)
void hkVector4_setTransformedInversePos_00c7f690(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr apMatrix, fnvg::gaddr apVector) {
    const V16b23 c0 = m.ld<V16b23>(apMatrix + 0x00u);
    const V16b23 c1 = m.ld<V16b23>(apMatrix + 0x10u);
    const V16b23 c2 = m.ld<V16b23>(apMatrix + 0x20u);
    const V16b23 c3 = m.ld<V16b23>(apMatrix + 0x30u);
    const V16b23 vq = m.ld<V16b23>(apVector);
    uint32_t vd[4];                                                   // vDelta = apVector->q - c3 (subps dest=vq, x86-exact)
    for (int i = 0; i < 4; ++i) vd[i] = b23_sse_sub(vq.w[i], c3.w[i]);
    const uint32_t a0b[4] = { c0.w[0], c1.w[0], c2.w[0], c2.w[1] };    // raw lane moves (bit-exact, NaN payloads kept)
    const uint32_t a1b[4] = { c0.w[1], c1.w[1], c2.w[1], c2.w[3] };
    const uint32_t a2b[4] = { c0.w[2], c1.w[2], c2.w[2], c2.w[3] };
    const uint32_t xb = vd[0], yb = vd[1], zb = vd[2];                // broadcasts of vDelta lanes 0/1/2
    V16b23 out;
    for (int i = 0; i < 4; ++i) {
        const uint32_t s1 = b23_sse_mul(yb, a1b[i]);                  // mulps y, a1  (dest y)
        const uint32_t s2 = b23_sse_mul(xb, a0b[i]);                  // mulps x, a0  (dest x)
        const uint32_t s3 = b23_sse_mul(a2b[i], zb);                  // mulps a2, z  (dest a2)
        out.w[i] = b23_sse_add(b23_sse_add(s1, s2), s3);              // (y*a1 + x*a0) + (a2*z), dest-first
    }
    m.st<V16b23>(self, out);                                           // movaps [ecx]
}

}  // namespace fnvg::hand
