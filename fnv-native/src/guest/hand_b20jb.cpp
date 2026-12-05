// Guest-layout hand-port batch 20 (set JB). Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch20.md.
// SSE single-precision per op; x87 in host double with rf() at fstp dword. movaps = full 16 bytes. -ffp-contract=off.
#include "fnvg/guest.h"
#include <string.h>

namespace fnvg::hand {

// prelude: 16-byte movaps block + raw-bits<->float helpers.
struct V16jb { uint32_t w[4]; };
static inline float    jb_f(uint32_t b){ float f; memcpy(&f,&b,4); return f; }
static inline uint32_t jb_b(float f){ uint32_t b; memcpy(&b,&f,4); return b; }
// x86-SSE NaN propagation: a binary op keeps the DEST (first) operand's NaN (quieted |0x00400000), or the default
// 0xffc00000 on an invalid op. Use in the exe's exact operand order where a NaN lands in a stored float output.
static inline float jb_sse_mul(float a, float b){
    if (a != a) return jb_f(jb_b(a) | 0x00400000u);
    if (b != b) return jb_f(jb_b(b) | 0x00400000u);
    float r = a * b; return (r != r) ? jb_f(0xffc00000u) : r;
}
static inline float jb_sse_add(float a, float b){
    if (a != a) return jb_f(jb_b(a) | 0x00400000u);
    if (b != b) return jb_f(jb_b(b) | 0x00400000u);
    float r = a + b; return (r != r) ? jb_f(0xffc00000u) : r;
}
static inline float jb_sse_sub(float a, float b){
    if (a != a) return jb_f(jb_b(a) | 0x00400000u);
    if (b != b) return jb_f(jb_b(b) | 0x00400000u);
    float r = a - b; return (r != r) ? jb_f(0xffc00000u) : r;
}

// @fnv 0x00d551d0 size=0x40 args=r0x10:f,r0x40:f  hkpPlaneShape ctor(const hkVector4& p, const hkVector4* box) -> gaddr(this).
// __thiscall. SSE. vtable@0=0x10d0e18, m_userData@8=0, m_type@0xc=0x1c, m_referenceCount@6=1(u16); m_plane@0x10 = p (movaps);
// m_aabbCenter@0x20 = (box[1]+box[0]) * K@0x10c71d0 (0.5); m_aabbHalfExtents@0x30 = (box[1]-box[0]) * K. box[1] first. ret 0x8.
fnvg::gaddr hkpPlaneShape_ctor_00d551d0(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr p, fnvg::gaddr box) {
    m.st<uint32_t>(self + 0x8u, 0u);                     // m_userData
    m.st<uint32_t>(self + 0xcu, 0x1cu);                  // m_type
    m.st<uint32_t>(self + 0x0u, 0x010d0e18u);            // vtable
    m.st<uint16_t>(self + 0x6u, (uint16_t)1u);           // m_referenceCount
    m.st<V16jb>(self + 0x10u, m.ld<V16jb>(p));           // m_plane = p (movaps)
    const V16jb b0 = m.ld<V16jb>(box + 0x00u), b1 = m.ld<V16jb>(box + 0x10u), K = m.ld<V16jb>(0x010c71d0u);
    V16jb center, ext;
    for (int l = 0; l < 4; ++l) {
        // x86-exact dest-first SSE: addps/subps dest = box[1], mulps dest = the sum/diff. inf-inf -> 0xffc00000.
        center.w[l] = jb_b(jb_sse_mul(jb_sse_add(jb_f(b1.w[l]), jb_f(b0.w[l])), jb_f(K.w[l])));   // addps(box1,box0); mulps K
        ext.w[l]    = jb_b(jb_sse_mul(jb_sse_sub(jb_f(b1.w[l]), jb_f(b0.w[l])), jb_f(K.w[l])));   // subps(box1,box0); mulps K
    }
    m.st<V16jb>(self + 0x20u, center);                   // m_aabbCenter
    m.st<V16jb>(self + 0x30u, ext);                      // m_aabbHalfExtents
    return self;
}

// @fnv 0x00d40940 size=0xe0 floats=0xd0-0xe0  RotatedDir_d409::UpdateFields_00d40940() -> void. __thiscall. SSE.
// m_dirCopy@0xc0 = m_dir@0x50 (movaps); then m_localDir@0xd0 = rotation^T * dir, where rotation rows are r0@0x20,r1@0x30,
// r2@0x40 and the transpose columns (built by the exe's unpck/movlhps/movhlps/shufps) are:
//   col0={r0.x,r1.x,r2.x,r2.y} col1={r0.y,r1.y,r2.y,r2.w} col2={r0.z,r1.z,r2.z,r2.w}; dir re-read from m_dirCopy@0xc0.
// result[l] = (dir.y*col1[l] + dir.x*col0[l]) + dir.z*col2[l], single-precision, exe order. Pure arithmetic (no mask decision).
void UpdateFields_00d40940(fnvg::Mem m, fnvg::gaddr self) {
    m.st<V16jb>(self + 0xc0u, m.ld<V16jb>(self + 0x50u));                 // m_dirCopy = m_dir (movaps)
    const V16jb r0 = m.ld<V16jb>(self + 0x20u), r1 = m.ld<V16jb>(self + 0x30u), r2 = m.ld<V16jb>(self + 0x40u);
    const V16jb dir = m.ld<V16jb>(self + 0xc0u);                         // movaps [ecx+0xc0] (re-read)
    const float dx = jb_f(dir.w[0]), dy = jb_f(dir.w[1]), dz = jb_f(dir.w[2]);
    const float col0[4] = { jb_f(r0.w[0]), jb_f(r1.w[0]), jb_f(r2.w[0]), jb_f(r2.w[1]) };  // r0.x,r1.x,r2.x,r2.y
    const float col1[4] = { jb_f(r0.w[1]), jb_f(r1.w[1]), jb_f(r2.w[1]), jb_f(r2.w[3]) };  // r0.y,r1.y,r2.y,r2.w
    const float col2[4] = { jb_f(r0.w[2]), jb_f(r1.w[2]), jb_f(r2.w[2]), jb_f(r2.w[3]) };  // r0.z,r1.z,r2.z,r2.w
    // result = ((dir.y*col1 + dir.x*col0) + dir.z*col2) per lane; exe dest(first)-operand order: mulps dir.yyyy,col1;
    // mulps dir.xxxx,col0; addps (dir.y*col1)+(dir.x*col0); mulps dir.zzzz,col2; addps sum+(dir.z*col2) @00d4098e/9f.
    // x86-NaN helpers so a NaN input yields the exe's NaN payload per lane (floats=0xd0-0xe0 covers any residual).
    V16jb out;
    for (int l = 0; l < 4; ++l)
        out.w[l] = jb_b(jb_sse_add(jb_sse_add(jb_sse_mul(dy, col1[l]), jb_sse_mul(dx, col0[l])), jb_sse_mul(dz, col2[l])));
    m.st<V16jb>(self + 0xd0u, out);                                      // m_localDir
}

// @fnv 0x00b66700 size=0xe4 floats=0xe0  SetClamped(float afValue) -> void. __thiscall. x87. ret 0x4.
// m_fE0@0xe0 = clamp(afValue, 0.0@0x1012060, 1.0(fld1)). fcom afValue vs 0.0 (test ah,0x5 jp): afValue<0 -> 0.0; else
// fcom 1.0 vs afValue (test ah,0x41 jne): afValue<1.0 -> afValue; else -> 1.0. NaN takes the >=0 path then the >=1 path -> 1.0.
void SetClamped_00b66700(fnvg::Mem m, fnvg::gaddr self, float afValue) {
    float r;
    if (afValue < 0.0f)      r = 0.0f;        // strictly <0 (NaN -> false -> else)
    else if (afValue < 1.0f) r = afValue;     // [0,1) (NaN -> false -> else)
    else                     r = 1.0f;        // >=1.0 or NaN
    m.st<float>(self + 0xe0u, r);
}

}  // namespace fnvg::hand
