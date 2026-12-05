// Guest-layout hand-port batch 17 (set GD) — SSE matrix row ops + an x87 inertia-diagonal writer.
// Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch17.md. SSE = single-precision / bitwise per op;
// movaps touches the full 16 bytes (V16). -ffp-contract=off.
#include "fnvg/guest.h"
#include <string.h>

namespace fnvg::hand {

// prelude: 16-byte movaps-footprint block.
struct V16gd { uint32_t w[4]; };

// Shared row-mask copy used by 0xcb2050 and 0xcb20b0: rows 0..2 = andps(src.rowN, DAT_010c4c10) (mask RE-READ per row,
// as the exe does); row3 = shufps(src.row3, unpackhi(src.row3, DAT_010c7170), 0xc4) = {r3[0],r3[1],r3[2],mask2[3]}.
static inline void gd_maskedRows(fnvg::Mem m, fnvg::gaddr src, fnvg::gaddr dst) {
    for (uint32_t r = 0; r < 3u; ++r) {
        const V16gd mask = m.ld<V16gd>(0x010c4c10u);       // movaps [0x10c4c10] — reloaded each row
        const V16gd row  = m.ld<V16gd>(src + r * 0x10u);   // movaps [src + r*0x10]
        V16gd o;
        for (int l = 0; l < 4; ++l) o.w[l] = row.w[l] & mask.w[l];   // andps (bitwise)
        m.st<V16gd>(dst + r * 0x10u, o);
    }
    const V16gd row3  = m.ld<V16gd>(src + 0x30u);
    const V16gd mask2 = m.ld<V16gd>(0x010c7170u);
    V16gd hi;   // unpckhps(row3, mask2) = {row3[2], mask2[2], row3[3], mask2[3]}
    hi.w[0] = row3.w[2]; hi.w[1] = mask2.w[2]; hi.w[2] = row3.w[3]; hi.w[3] = mask2.w[3];
    V16gd o3;   // shufps(row3, hi, 0xc4) = {row3[0], row3[1], hi[0], hi[3]} = {r3[0],r3[1],r3[2],mask2[3]}
    o3.w[0] = row3.w[0]; o3.w[1] = row3.w[1]; o3.w[2] = hi.w[0]; o3.w[3] = hi.w[3];
    m.st<V16gd>(dst + 0x30u, o3);
}

// @fnv 0x00cb2050 size=0x40 args=r0x40:f  CopyMaskedMatrixRows(apOut) -> void. __thiscall. SSE. ret 0x4.
// rows 0..2 of apOut = abs-mask(self.rowN); apOut.row3 = masked-shuffle(self.row3). src=self, dst=apOut.
void CopyMaskedMatrixRows_00cb2050(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr apOut) {
    gd_maskedRows(m, self, apOut);
}

// @fnv 0x00cb20b0 size=0x40 args=r0x40:f  hkTransform_set4x4ColumnMajor(p) -> gaddr(p). __thiscall. SSE. ret 0x4.
// Same op as 0xcb2050 but src=p(param), dst=self(this); returns the param pointer p.
fnvg::gaddr hkTransform_set4x4ColumnMajor(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr p) {
    gd_maskedRows(m, p, self);
    return p;
}

// @fnv 0x00d1e7b0 size=0xcc args=r0x40:f  hkpBoxMotion::WriteInverseInertiaDiagonal(pOut) -> void. __thiscall. x87. ret 0x4.
// Saves m_inertiaAndMassInv.{x,y,z}@self+0xc0/0xc4/0xc8 FIRST (pre-zero, so pOut/self aliasing is safe), zeroes 48 bytes
// of pOut (3 movaps of xorps 0), then writes the diagonal: pOut[0]=x, pOut[5]=y (0x14), pOut[10]=z (0x28). Float bit copies.
void WriteInverseInertiaDiagonal_00d1e7b0(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr pOut) {
    const uint32_t x = m.u32(self + 0xc0u);     // m_inertiaAndMassInv.x (fld/fstp = bit-exact float copy)
    const uint32_t y = m.u32(self + 0xc4u);     // .y
    const uint32_t z = m.u32(self + 0xc8u);     // .z
    V16gd zero; zero.w[0] = zero.w[1] = zero.w[2] = zero.w[3] = 0u;   // xorps xmm0,xmm0
    m.st<V16gd>(pOut + 0x00u, zero);            // movaps [eax]
    m.st<V16gd>(pOut + 0x10u, zero);            // movaps [eax+0x10]
    m.st<V16gd>(pOut + 0x20u, zero);            // movaps [eax+0x20]
    m.st<uint32_t>(pOut + 0x00u, x);            // pOut[0]  = x  (overwrites the zero)
    m.st<uint32_t>(pOut + 0x14u, y);            // pOut[5]  = y
    m.st<uint32_t>(pOut + 0x28u, z);            // pOut[10] = z
}

}  // namespace fnvg::hand
