// Guest-layout hand-port batch 22 (set LD). Ground truth = lifted f_XXXXXXXX + symx87/sse in guest_hand_batch22.md.
// x87 in host double, rf() at each fstp dword; CRT sin/cos in double; SSE single-precision per op. -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>
#include <string.h>

namespace fnvg::hand {

using fnvg::rf;

// prelude: 16-byte movaps block + raw-bits<->float + x86 dest-operand NaN helpers (dest NaN wins quieted, invalid->ffc00000).
struct V16ld { uint32_t w[4]; };
static inline float  fld(uint32_t b){ float f; memcpy(&f,&b,4); return f; }
static inline uint32_t bld(float f){ uint32_t b; memcpy(&b,&f,4); return b; }
static inline float ld_mul(float a, float b){
    if (a != a) return fld(bld(a) | 0x00400000u);
    if (b != b) return fld(bld(b) | 0x00400000u);
    float r = a * b; return (r != r) ? fld(0xffc00000u) : r;
}
static inline float ld_add(float a, float b){
    if (a != a) return fld(bld(a) | 0x00400000u);
    if (b != b) return fld(bld(b) | 0x00400000u);
    float r = a + b; return (r != r) ? fld(0xffc00000u) : r;
}

// @fnv 0x00bb7290 size=0x68 ptrs=0x64 args=i,f,f,f,f,f  BSDistantTreeShaderProperty_SetInstance(uiInstance, afX, afY, afZ,
// afRotZ, afScale) -> void. __thiscall. x87. ret 0x18. entry = m_pkEntryArray@self[0x64] (RE-READ each store) + uiInstance*0x20.
// entry+0=afX, +4=afY, +8=afZ, +0xc=afScale, +0x10=f32{cos(afRotZ)}, +0x14=f32{sin(afRotZ)} (CRT cos@0xec9f70/sin@0xeca0a0, round to float).
void BSDistantTreeShaderProperty_SetInstance_00bb7290(fnvg::Mem m, fnvg::gaddr self, int32_t uiInstance,
        float afX, float afY, float afZ, float afRotZ, float afScale) {
    const uint32_t off = (uint32_t)uiInstance * 0x20u;                 // shl esi,0x5
    m.st<float>(m.u32(self + 0x64u) + off + 0x0u,  rf((double)afX));    // m_pkEntryArray re-read; fld/fstp quiets sNaN
    m.st<float>(m.u32(self + 0x64u) + off + 0x4u,  rf((double)afY));
    m.st<float>(m.u32(self + 0x64u) + off + 0x8u,  rf((double)afZ));
    m.st<float>(m.u32(self + 0x64u) + off + 0xcu,  rf((double)afScale));
    m.st<float>(m.u32(self + 0x64u) + off + 0x10u, rf(cos((double)afRotZ)));
    m.st<float>(m.u32(self + 0x64u) + off + 0x14u, rf(sin((double)afRotZ)));
}

// @fnv 0x00e606e0 size=0x20 ptrs=0x18 args=r0x40:f  CopyVerticesWithRadius(Vec4* apDestVertices) -> gaddr(apDestVertices). __thiscall. x87. ret 0x4.
// count=m_iStridedVertexCount@0x1c (signed jle/jl). Per i<count: apDest[i] = movaps m_kVertices@0x18[i] (16B, stride 0x10);
// apDest[i].w@0xc = m_fSphereRadius@0x10. count, m_kVertices, m_fSphereRadius ALL RE-READ each iteration (never-cache). Returns apDest.
fnvg::gaddr CopyVerticesWithRadius_00e606e0(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr apDestVertices) {
    for (int32_t i = 0; i < (int32_t)m.u32(self + 0x1cu); ++i) {       // m_iStridedVertexCount RE-READ (signed jl)
        const fnvg::gaddr verts = m.u32(self + 0x18u);                 // m_kVertices RE-READ each iter
        const fnvg::gaddr dst = apDestVertices + (uint32_t)i * 0x10u;
        m.st<V16ld>(dst, m.ld<V16ld>(verts + (uint32_t)i * 0x10u));    // movaps apDest[i] = m_kVertices[i] (16 bytes)
        m.st<float>(dst + 0xcu, m.f32(self + 0x10u));                  // apDest[i].w = m_fSphereRadius (re-read, fstp)
    }
    return apDestVertices;
}

// @fnv 0x00cd4d90 size=0x30 args=r0x40:f,r0x40:f  ScaleRows(const __m128* scale, const __m128* matrix) -> gaddr(scale). __thiscall. SSE. ret 0x8.
// For k=0,1,2: m_row[k]@(k*0x10) = (scale.xxxx * matrix[k]) + m_row[k]. scale RE-READ each row (movaps [eax] per row); x86
// dest-operand NaN order (mulps dest=scale.xxxx broadcast; addps dest=product). shuffle(scale,0)=scale lane 0 broadcast. Returns scale.
fnvg::gaddr ScaleRows_00cd4d90(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr scale, fnvg::gaddr matrix) {
    for (uint32_t k = 0; k < 3u; ++k) {
        const float sx = m.f32(scale + 0x0u);                         // movaps [eax] RE-READ each row; scale.xxxx (lane 0)
        const V16ld mk = m.ld<V16ld>(matrix + k * 0x10u);             // matrix[k]
        const V16ld rk = m.ld<V16ld>(self + k * 0x10u);               // m_row[k]
        V16ld out;
        for (int l = 0; l < 4; ++l)
            out.w[l] = bld(ld_add(ld_mul(sx, fld(mk.w[l])), fld(rk.w[l])));   // (scale.x*matrix[k][l]) + m_row[k][l]
        m.st<V16ld>(self + k * 0x10u, out);                           // movaps [ecx + k*0x10]
    }
    return scale;
}

}  // namespace fnvg::hand
