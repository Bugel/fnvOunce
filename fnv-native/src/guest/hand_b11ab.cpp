// Guest-layout hand-port batch 11 set AB. Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch11.md.
// SSE single-precision; -ffp-contract=off. Verify with tools/guestoracle.py --hand.
#include "fnvg/guest.h"
#include <math.h>
#include <string.h>

namespace fnvg::hand {

using fnvg::rf;

// --- SSE lane model (prelude), for the op-by-op transcription of TestTriangle ---
namespace {
struct R { uint32_t u[4]; };
inline float F(uint32_t b) { float r; memcpy(&r, &b, 4); return r; }
inline uint32_t B(float f) { uint32_t r; memcpy(&r, &f, 4); return r; }
inline R rdR(fnvg::Mem m, fnvg::gaddr a) { R v; for (int i = 0; i < 4; ++i) v.u[i] = m.u32(a + (uint32_t)i * 4u); return v; }
inline void wrR(fnvg::Mem m, fnvg::gaddr a, const R& v) { for (int i = 0; i < 4; ++i) m.st<uint32_t>(a + (uint32_t)i * 4u, v.u[i]); }
// x86-exact SSE lane (lifted_x86nan.h, option B): DEST(a, the first/exe-dest operand) NaN wins quieted (|0x00400000),
// else src(b) NaN quieted, else the op; an invalid op on non-NaN inputs -> default NaN 0xffc00000. The normal stored at
// self+0x120 feeds getSupportingVertex's sign-select, so this NaN choice is observable (not a caveat).
inline uint32_t sse_lane(uint32_t da, uint32_t sb, int op) {
    const float a = F(da), b = F(sb);
    if (a != a) return da | 0x00400000u;
    if (b != b) return sb | 0x00400000u;
    const float r = (op == 0) ? (a - b) : (op == 1) ? (a * b) : (a + b);
    return (r != r) ? 0xffc00000u : B(r);
}
inline R subps(const R& a, const R& b) { R r; for (int i = 0; i < 4; ++i) r.u[i] = sse_lane(a.u[i], b.u[i], 0); return r; }
inline R mulps(const R& a, const R& b) { R r; for (int i = 0; i < 4; ++i) r.u[i] = sse_lane(a.u[i], b.u[i], 1); return r; }
inline R addps(const R& a, const R& b) { R r; for (int i = 0; i < 4; ++i) r.u[i] = sse_lane(a.u[i], b.u[i], 2); return r; }
inline R addss(const R& a, const R& b) { R r = a; r.u[0] = sse_lane(a.u[0], b.u[0], 2); return r; }   // lane0 only
inline R xorps(const R& a, const R& b) { R r; for (int i = 0; i < 4; ++i) r.u[i] = a.u[i] ^ b.u[i]; return r; }
inline R shuf(const R& d, const R& s, unsigned imm) { R r; r.u[0]=d.u[imm&3]; r.u[1]=d.u[(imm>>2)&3]; r.u[2]=s.u[(imm>>4)&3]; r.u[3]=s.u[(imm>>6)&3]; return r; }
inline R unpckh(const R& a, const R& b) { R r; r.u[0]=a.u[2]; r.u[1]=b.u[2]; r.u[2]=a.u[3]; r.u[3]=b.u[3]; return r; }
inline R unpckl(const R& a, const R& b) { R r; r.u[0]=a.u[0]; r.u[1]=b.u[0]; r.u[2]=a.u[1]; r.u[3]=b.u[1]; return r; }
inline R movlh(const R& a, const R& b) { R r=a; r.u[2]=b.u[0]; r.u[3]=b.u[1]; return r; }           // dst[2,3]=src[0,1]
inline R movhl(const R& a, const R& b) { R r=a; r.u[0]=b.u[2]; r.u[1]=b.u[3]; return r; }           // dst[0,1]=src[2,3]
inline int movmsk(const R& a) { int m=0; for (int i=0;i<4;++i) if (a.u[i]>>31) m|=(1<<i); return m; }
inline R cmpltps(const R& a, const R& b) { R r; for (int i=0;i<4;++i) r.u[i] = (F(a.u[i]) < F(b.u[i])) ? 0xffffffffu : 0u; return r; }
}  // namespace

// @fnv 0x00a964c0  NiParticlesData::vf41 (RemoveParticle)(unsigned short usParticle) -> void. __thiscall.
// Copies the LAST particle (last=m_usActive-1) over usParticle in each optional array, then --m_usActive@0x50.
// Arrays & element sizes (all pointer leaves off self): m_pkVertex@0x20(12B,unconditional), m_pkColor@0x28(16B),
// m_pkNormal@0x24(12B), m_pfRadii@0x4c(4B), m_pfSizes@0x54(4B), m_pkRotations@0x58(16B), m_pfRotationAngles@0x5c(4B),
// m_pkRotationAxes@0x60(12B), m_pucTextureIndices@0x64(1B). usParticle = stack u16. Lifted order preserved.
void NiParticlesData_vf41(fnvg::Mem m, fnvg::gaddr self, uint32_t usParticle) {
    usParticle &= 0xffffu;
    const uint32_t active = m.u16(self + 0x50u);
    const uint32_t last = (active - 1u) & 0xffffu;
    if (usParticle != last) {
        auto cpN = [&](uint32_t off, uint32_t elem, uint32_t bytes) {    // integer `mov` copy (raw, no quieting)
            const fnvg::gaddr b = m.u32(self + off);
            for (uint32_t i = 0; i < bytes; i += 4u)
                m.st<uint32_t>(b + usParticle * elem + i, m.u32(b + last * elem + i));
        };
        auto cpF = [&](uint32_t off) {                                   // single-float fld/fstp copy (quiets sNaN via rf)
            const fnvg::gaddr b = m.u32(self + off);
            float srcf; { const uint32_t sb = m.u32(b + last * 4u); memcpy(&srcf, &sb, 4); }
            const float dstf = fnvg::rf((double)srcf);                   // exe fld/fstp quiets sNaN
            uint32_t db; memcpy(&db, &dstf, 4);
            m.st<uint32_t>(b + usParticle * 4u, db);
        };
        cpN(0x20u, 12u, 12u);                                            // m_pkVertex (unconditional, mov)
        if (m.u32(self + 0x28u)) cpN(0x28u, 16u, 16u);                   // m_pkColor (mov)
        if (m.u32(self + 0x24u)) cpN(0x24u, 12u, 12u);                   // m_pkNormal (mov)
        if (m.u32(self + 0x4cu)) cpF(0x4cu);                             // m_pfRadii (fld/fstp — rf)
        if (m.u32(self + 0x54u)) cpF(0x54u);                             // m_pfSizes (fld/fstp — rf)
        if (m.u32(self + 0x58u)) cpN(0x58u, 16u, 16u);                   // m_pkRotations (mov)
        if (m.u32(self + 0x5cu)) cpF(0x5cu);                             // m_pfRotationAngles (fld/fstp — rf)
        if (m.u32(self + 0x60u)) cpN(0x60u, 12u, 12u);                   // m_pkRotationAxes
        if (const fnvg::gaddr b = m.u32(self + 0x64u))                   // m_pucTextureIndices (1 byte)
            m.st<uint8_t>(b + usParticle, m.u8(b + last));
    }
    m.st<uint16_t>(self + 0x50u, (uint16_t)(m.u16(self + 0x50u) - 1));  // --m_usActive (fresh u16 read-dec-write)
}

// @fnv 0x00da8500 args=r0x40:f,r0x60:f,i  Simplex::TestTriangleOrientationAndSwapVertices(point, vertices, orient) -> int.
// __thiscall. SSE. Normal = cross(v2-v1, v0-v2); 3 signed-volume side tests assembled into weights@0x160; bits =
// movemask(weights<0)&7. If orient: result@0x120 = normal; if bits==7 and the a[0]@0x20..verticesB[0]@0xa0 dot<0:
// negate normal, swap vertices[0]<->[1] and [4]<->[5] (16B) and weights[0]<->[1] (4B), status@0x14=1. Returns bits.
// FLAG: vertices region needs >=0x60 (index 5 @ +0x50); args sizes it. Op-by-op SSE transcription of the lifted.
int32_t Simplex_TestTriangleOrientationAndSwapVertices(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr point,
                                                       fnvg::gaddr vertices, int32_t orient) {
    const fnvg::gaddr edx = vertices, eax = point, ecx = self;
    R x0, x1, x2, x3, x4, x5, x6, x7;
    R esp10, esp20, esp30;                                   // stack temps
    x2 = rdR(m, edx + 0x20u);                                // v2
    x5 = rdR(m, edx + 0x10u);                                // v1
    x3 = rdR(m, edx);                                        // v0
    x0 = x2; x0 = subps(x0, x5);                             // ea = v2 - v1
    x7 = shuf(x0, x0, 0xd2);
    x0 = shuf(x0, x0, 0xc9);
    x1 = x3; x1 = subps(x1, x2);                             // eb = v0 - v2
    x6 = shuf(x1, x1, 0xc9);
    x1 = shuf(x1, x1, 0xd2);
    esp10 = x0;                                              // shuf(ea,0xc9)
    x4 = x0; x4 = mulps(x4, x1);
    esp20 = x1;                                              // shuf(eb,0xd2)
    x1 = rdR(m, edx + 0x20u);                                // v2 reload
    x2 = x5; x2 = subps(x2, x3);                             // ec = v1 - v0
    x3 = rdR(m, eax);                                        // point
    x0 = x7; x0 = mulps(x0, x6);
    x4 = subps(x4, x0);                                      // x4 = normal = ea x eb
    x0 = x3; x0 = subps(x0, x5);                             // p1 = point - v1
    x5 = x3; x5 = subps(x5, x1);                             // p2 = point - v2
    x1 = rdR(m, edx);                                        // v0
    x3 = subps(x3, x1);                                      // p0 = point - v0
    x1 = shuf(x0, x0, 0xd2);
    x1 = mulps(x1, esp10);
    x0 = shuf(x0, x0, 0xc9);
    esp30 = x3;                                              // p0
    x0 = mulps(x0, x7);
    x0 = subps(x0, x1);                                      // t0_vec
    x3 = shuf(x5, x5, 0xc9);
    x3 = mulps(x3, esp20);
    x1 = shuf(x5, x5, 0xd2);
    x5 = esp30;                                              // p0
    x1 = mulps(x1, x6);
    x3 = subps(x3, x1);                                      // t1_vec
    x6 = shuf(x2, x2, 0xd2);
    x1 = shuf(x5, x5, 0xc9);
    x1 = mulps(x1, x6);
    x0 = mulps(x0, x4);                                      // t0_vec * normal
    x2 = shuf(x2, x2, 0xc9);
    x6 = x5;
    x3 = mulps(x3, x4);                                      // t1_vec * normal
    x6 = shuf(x6, x5, 0xd2);
    x6 = mulps(x6, x2);
    x5 = x0;
    x0 = unpckh(x0, x3);
    x5 = unpckl(x5, x3);
    x1 = subps(x1, x6);                                      // t2_vec
    x1 = mulps(x1, x4);                                      // t2_vec * normal
    x3 = x5;
    x3 = movlh(x3, x1);
    x2 = x3;
    x2 = movhl(x2, x5);
    x2 = shuf(x2, x1, 0xd4);
    x0 = shuf(x0, x1, 0xe4);
    x2 = addps(x2, x3);
    x0 = addps(x0, x2);                                      // x0 = weights (3 side tests + lane3)
    wrR(m, ecx + 0x160u, x0);                               // store weights
    R zero; zero.u[0]=zero.u[1]=zero.u[2]=zero.u[3]=0u;
    R cmp = cmpltps(x0, zero);
    int32_t bits = movmsk(cmp) & 7;
    if (orient != 0) {                                      // cmp [ebp+0x10],0 — orient
        wrR(m, ecx + 0x120u, x4);                           // result = normal
        if (bits == 7) {
            R b0 = rdR(m, ecx + 0xa0u);                     // verticesB[0]
            R a0 = rdR(m, ecx + 0x20u);                     // a[0]
            R d = subps(a0, b0);
            d = mulps(d, x4);                               // (a[0]-verticesB[0]) * normal
            R dy = shuf(d, d, 0x55);
            R dz = shuf(d, d, 0xaa);
            R dot = addss(dy, d);                           // d.y + d.x  (lane0)
            dot = addss(dz, dot);                           // d.z + (d.y+d.x)
            if (movmsk(dot) & 1) {                          // dot < 0 (sign bit)
                R sm = rdR(m, 0x010c44d0u);                 // sign mask
                x4 = xorps(x4, sm);                         // negate normal
                wrR(m, ecx + 0x120u, x4);                   // result = -normal
                // swap vertices[0] <-> vertices[1]
                R v0 = rdR(m, edx + 0x00u), v1 = rdR(m, edx + 0x10u);
                wrR(m, edx + 0x00u, v1); wrR(m, edx + 0x10u, v0);
                // swap vertices[4] <-> vertices[5]
                R v4 = rdR(m, edx + 0x40u), v5 = rdR(m, edx + 0x50u);
                wrR(m, edx + 0x40u, v5); wrR(m, edx + 0x50u, v4);
                // swap weights[0] <-> weights[1] (float, fld/fstp = bit copy)
                const uint32_t w0 = m.u32(ecx + 0x160u), w1 = m.u32(ecx + 0x164u);
                m.st<uint32_t>(ecx + 0x160u, w1); m.st<uint32_t>(ecx + 0x164u, w0);
                m.st<uint32_t>(ecx + 0x14u, 1u);            // status = 1
            }
        }
    }
    return bits;
}

}  // namespace fnvg::hand
