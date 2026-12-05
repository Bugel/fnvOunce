// Guest-layout hand-port batch 9 (set S): UpdateBoundsFromElements, GetShapeForKey, SetPhase.
// Ground truth = lifted f_XXXXXXXX + per-path symx87 in guest_hand_batch9.md. x87 = double intermediates, rf()
// at float stores; SSE = single-precision. Verify with tools/guestoracle.py --hand. Build -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>
#include <string.h>

namespace fnvg::hand {

using fnvg::rf;

// x87 x86-exact add (mirrors lifted_x86nan.h X87_ADD): two NaNs -> larger significand quieted (tie -> dest/left); one
// NaN -> it quieted; invalid op -> default -qNaN 0xfff8... (rf -> 0xffc00000). Needed for m_34 + a/b where BOTH can be NaN
// (plain C takes the dest m_34; x87 takes the larger significand — they differ, e.g. ffffffff vs 7fc12345).
static inline bool   s9_dnan(double d){ uint64_t u; memcpy(&u,&d,8); return (u & 0x7fffffffffffffffull) > 0x7ff0000000000000ull; }
static inline double s9_x87add(double a, double b){
    const bool na = s9_dnan(a), nb = s9_dnan(b);
    if (na || nb) {
        uint64_t ba, bv; memcpy(&ba,&a,8); memcpy(&bv,&b,8);
        uint64_t w = (na && nb) ? (((bv & 0x000fffffffffffffull) > (ba & 0x000fffffffffffffull)) ? bv : ba)
                                : (na ? ba : bv);
        w |= 0x0008000000000000ull; double r; memcpy(&r,&w,8); return r;
    }
    double r = a + b;
    if (s9_dnan(r)) { uint64_t w=0xfff8000000000000ull; double d; memcpy(&d,&w,8); return d; }
    return r;
}

// @fnv 0x00cafef0  S00cafef0_Obj::UpdateBoundsFromElements() -> void. __thiscall. x87.
// p=m_30@0x30; if p: flat loop over m_10@0x10 * m_14@0x14 elements (stride 0xc, ez@+0x8): a=running min, b=running
// max of ez (NaN -> takes the new value). Then m_18@0x18 = rf(m_34@0x34 + a), m_1c@0x1c = rf(m_34 + b).
// FIXTURE: m_30 points to a (m_10*m_14)-element array (stride 0xc); harness must point it into a pool; counts small.
void UpdateBoundsFromElements(fnvg::Mem m, fnvg::gaddr self) {
    const fnvg::gaddr p0 = m.u32(self + 0x30u);
    if (p0 == 0u) return;                        // test edx; je  (m_30 null check FIRST)
    const int32_t m10 = (int32_t)m.u32(self + 0x10u);   // cmp [ecx+0x10] (read m_10)
    float a = m.f32(p0 + 0x8u);                 // min seed (fld [edx+8] -> [esp+4]); read UNCONDITIONALLY when p0!=0
    float b = m.f32(p0 + 0x8u);                 // max seed (fld [edx+8] -> [esp])
    if (m10 > 0) {
        const int32_t m14 = (int32_t)m.u32(self + 0x14u);  // mov ebx,[ecx+0x14] — read ONLY inside the m_10>0 branch
        fnvg::gaddr p = p0;
        for (int32_t i = 0; i < m10; ++i) {
            for (int32_t j = 0; j < m14; ++j) {
                const float c = m.f32(p + 0x8u);
                a = (c > a) ? a : c;            // fcom c vs a; keep a iff c>a (ordered), else a=c (incl NaN)
                b = (b > c) ? b : c;            // fcomp b vs c; keep b iff b>c (ordered), else b=c (incl NaN)
                p += 0xcu;
            }
        }
    }
    const double base = (double)m.f32(self + 0x34u);
    m.st<float>(self + 0x1cu, rf(s9_x87add(base, (double)b)));   // m_34 + b (max) X87_ADD (dest=m_34, larger-sig on 2 NaN)
    m.st<float>(self + 0x18u, rf(s9_x87add(base, (double)a)));   // m_34 + a (min) X87_ADD
}

// @fnv 0x00e3c430 args=i,r0x60:f ptrs=0x8,0x14 selfaux=0x8:0,0x14:1 aux=r0x40:f,r0x100:i  hkpSimpleMeshShape::GetShapeForKey(key, buffer) -> gaddr. __thiscall. x87.
// (selfaux=OFF:N -> self word at OFF points to aux N: m_vertices(+0x8)->aux0 (4 vertices, so the i<=16 mutant's extra read faults at page end); m_triangles(+0x14)->aux1 (int indices).)
// (ptrs= types self's m_vertices@0x8 and m_triangles@0x14 pointer leaves so the harness resolves them in-pool.)
// Builds an hkpTriangleShape in buffer from m_triangles@self+0x14[key] + m_vertices@self+0x8[idx]. If buffer==0,
// skips the header and returns 0, but STILL writes the 3 vertices (to [0+0x20..] in that case).
// FIXTURE: nested chase — m_triangles/m_vertices are pointer leaves; each triangle's 3 u32 indices must be in-pool.
fnvg::gaddr hkpSimpleMeshShape_GetShapeForKey(fnvg::Mem m, fnvg::gaddr self, uint32_t key, fnvg::gaddr buffer) {
    // Only the WELDING read precedes the writes in the exe (movzx word @45b, before the vtable write @47b) — read it
    // first. The 3 vertex-index reads happen AFTER the header writes in the exe (00e3c493+), each re-reading tris and
    // m_vertices from self — so DON'T hoist them (hoisting diverged under tris/buffer aliasing -> the wild-address faults).
    const fnvg::gaddr tris = m.u32(self + 0x14u);        // ebx = [ecx+0x14]
    const uint16_t welding = m.u16(tris + key * 0x10u + 0x0cu);  // movzx edi, word [key<<4 + ebx + 0xc]
    fnvg::gaddr result = buffer;
    if (buffer != 0u) {
        m.st<float>(buffer + 0x10u, m.f32(self + 0x2cu));          // [eax+0x10] = m_radius (fld/fstp)
        m.st<uint16_t>(buffer + 0x06u, 1u);            // [eax+6] = bx = 1 (refCount; mov ebx,1 @0xe3c463)
        m.st<uint32_t>(buffer + 0x08u, 0u);            // [eax+8] = ebx = 0  (xor ebx,ebx @0xe3c46c zeroes it first)
        m.st<uint32_t>(buffer + 0x0cu, 3u);            // [eax+0xc] = 3 (type)
        m.st<uint32_t>(buffer + 0x00u, 0x010c749cu);   // [eax] = vtable
        m.st<uint16_t>(buffer + 0x14u, welding);       // [eax+0x14] = di (m_weldingInfo)
        m.st<uint8_t>(buffer + 0x16u, m.u8(self + 0x30u));         // [eax+0x16] = dl (m_weldingType)
        for (uint32_t i = 0; i < 16u; i += 4u) m.st<uint32_t>(buffer + 0x50u + i, 0u);  // movaps [eax+0x50] = 0
        m.st<uint8_t>(buffer + 0x17u, 0u);             // [eax+0x17] = bl = 0  (ebx still 0 from the xor)
    } else {
        result = 0u;
    }
    // vertices: index read AFTER the writes; tris and m_vertices re-read from self each time (matches 00e3c493+).
    const uint32_t ia = m.u32(m.u32(self + 0x14u) + key * 0x10u + 0x0u);
    for (uint32_t i = 0; i < 16u; i += 4u) m.st<uint32_t>(result + 0x20u + i, m.u32(m.u32(self + 0x8u) + ia * 0x10u + i)); // A
    const uint32_t ib = m.u32(m.u32(self + 0x14u) + key * 0x10u + 0x4u);
    for (uint32_t i = 0; i < 16u; i += 4u) m.st<uint32_t>(result + 0x30u + i, m.u32(m.u32(self + 0x8u) + ib * 0x10u + i)); // B
    const uint32_t ic = m.u32(m.u32(self + 0x14u) + key * 0x10u + 0x8u);
    for (uint32_t i = 0; i < 16u; i += 4u) m.st<uint32_t>(result + 0x40u + i, m.u32(m.u32(self + 0x8u) + ic * 0x10u + i)); // C
    return result;
}

// @fnv 0x00a328b0  NiControllerSequence::SetPhase(float afPhase, bool abUpdateControllers) -> void. __thiscall. x87.
// m_fSequenceOffset@0x48 = rf(m_fFirstKeyTime@0x2c + afPhase). If abUpdateControllers != 0, for each of the
// m_uiNumControlledBlocks@0xc blocks: controller = m_pInterpArray@0x14[i].ctlr@+4, type = m_pkIDTags@0x18[i].type@+8;
// store afPhase to controller+0x10 iff controller && type != DAT_0109b220 && (type==0 || type[2]!='T' || type[7]!='f').
// FIXTURE: m_pInterpArray/m_pkIDTags are pointer leaves; the type pointer is a further string deref.
void NiControllerSequence_SetPhase(fnvg::Mem m, fnvg::gaddr self, float afPhase, uint32_t abUpdateControllers) {
    const float currentTime = rf(s9_x87add((double)m.f32(self + 0x2cu), (double)afPhase)); // faddp m_2c+afPhase; x87 NaN (dest=m_2c; invalid inf-inf -> 0xffc00000)
    if ((abUpdateControllers & 0xffu) != 0u) {                                     // cmp byte [esp+8], 0
        const uint32_t dat = m.u32(0x0109b220u);                                   // .rdata const (read-only) -> cache OK
        // RE-READ m_uiNumControlledBlocks from self+0xc EVERY iteration (exe's `cmp ebp,[ecx+0xc]`): a controller+0x10 store can
        // ALIAS self+0xc (num itself) -> num becomes afPhase's bits (huge) and the loop keeps running onto wild tags (never-cache).
        for (uint32_t i = 0; i < m.u32(self + 0x0cu); ++i) {                       // unsigned ebp < m_uiNumControlledBlocks
            const fnvg::gaddr controller = m.u32(m.u32(self + 0x14u) + i * 0x10u + 0x4u);
            if (controller == 0u) continue;
            const fnvg::gaddr type = m.u32(m.u32(self + 0x18u) + i * 0x14u + 0x8u);
            if (type == dat) continue;
            if (type == 0u || m.u8(type + 0x2u) != 0x54u || m.u8(type + 0x7u) != 0x66u)
                m.st<float>(controller + 0x10u, rf((double)afPhase));              // fst [edx+0x10]; afPhase was fld'd -> quiets sNaN
        }
    }
    m.st<float>(self + 0x48u, currentTime);
}

}  // namespace fnvg::hand
