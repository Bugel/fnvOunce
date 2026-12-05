// Guest-layout hand-port batch 22 (set LC). Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch22.md.
// SSE single-precision per op; x87 double + rf() at float stores; -ffp-contract=off. movaps = full 16 bytes.
#include "fnvg/guest.h"

namespace fnvg::hand {

// @fnv 0x00de88a0 size=0x40 floats=0x0-0x40 args=r0x10:f,r0x40:f  ScaleMatrix::ProcessAndReturnValue(const __m128* scalar, const ScaleMatrix* matrix)
// -> gaddr(scalar). __thiscall (this = output 4x4 @ self[0..0x3f]). SSE. ret 0x8. For each row l=0..3:
// (floats=0x0-0x40: the whole 0x40 output is the scaled 4x4 float matrix. The 65 diffs are all NaN-choice — x86 makes
//  the default NaN 0xffc00000 on inf*0/inf-inf where aarch64 propagates/clears the input NaN's sign. These NaNs are final
//  float-typed matrix cells, consumed as floats downstream (no mask/branch/bit-trick), so they take the manual_nan caveat.)
// this[l*0x10 + k*4] = scalar.x * matrix[l*0x10 + k*4]  (shufps 0 broadcasts lane0 of *scalar; mulps scalar.xxxx * matrix.rowN).
// *scalar is RE-READ (movaps [eax]) at the start of EVERY row (never-cache). Returns scalar (eax).
fnvg::gaddr ScaleMatrix_ProcessAndReturnValue_00de88a0(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr scalar, fnvg::gaddr matrix) {
    for (uint32_t row = 0; row < 4u; ++row) {
        const float sx = m.f32(scalar + 0x0u);                       // movaps [eax] re-read each row; shufps 0 -> lane0
        for (uint32_t k = 0; k < 4u; ++k)
            m.st<float>(self + row * 0x10u + k * 4u, sx * m.f32(matrix + row * 0x10u + k * 4u));  // scalar.xxxx * matrix.rowN
    }
    return scalar;
}

// @fnv 0x00df07c0 args=r0x1:i,r0xc0:f  Object_ProcessEntries_00df07c0(const uint8_t* pucLockedAxes, Motion* pkMotion) -> void. __cdecl. SSE.
// if (*pucLockedAxes != 0): for i=0..2: if ((*pucLockedAxes >> (i*2)) & 3) { motion->transVel[i]@(0x30+i*0x10) = 0 (movaps);
// motion->angVel[i]@(0x90+i*0x10) = 0 (movaps) }. *pucLockedAxes RE-READ each iteration (mov dl,[edi] in the loop).
// FLAG: pkMotion must resolve to a >=0xc0-byte pool (writes 0x30..0xbf). trans store precedes ang store per the lifted.
void Object_ProcessEntries_00df07c0(fnvg::Mem m, fnvg::gaddr pucLockedAxes, fnvg::gaddr pkMotion) {
    if (m.u8(pucLockedAxes) == 0u) return;                           // cmp byte[edi],0; je end
    for (uint32_t i = 0; i < 3u; ++i) {                              // eax=0,2,4; cmp 6; jl
        const uint8_t axes = m.u8(pucLockedAxes);                    // mov dl,[edi] RE-READ each iteration
        if (((axes >> (i * 2u)) & 3u) != 0u) {                       // shr dl,cl; test dl,3; je skip
            for (uint32_t k = 0; k < 4u; ++k)                        // xorps xmm0; movaps [esi-0x60] (transVel[i])
                m.st<uint32_t>(pkMotion + 0x30u + i * 0x10u + k * 4u, 0u);
            for (uint32_t k = 0; k < 4u; ++k)                        // movaps [esi] (angVel[i])
                m.st<uint32_t>(pkMotion + 0x90u + i * 0x10u + k * 4u, 0u);
        }
    }
}

// @fnv 0x00b3c4b0 size=0x18 args=i  UpdateState_00b3c4b0(int a) -> gaddr(this). __thiscall. x87. ret 0x4.
// Zero 5 floats this[0x10],[0xc],[0x8],[0x4],[0x0] = 0.0f (fldz/fstp, that high->low order); a = (a > 5) ? 5 : a (signed);
// this[0x14] = a; return this.
fnvg::gaddr UpdateState_00b3c4b0(fnvg::Mem m, fnvg::gaddr self, int32_t a) {
    m.st<float>(self + 0x10u, 0.0f);
    m.st<float>(self + 0xcu, 0.0f);
    m.st<float>(self + 0x8u, 0.0f);
    m.st<float>(self + 0x4u, 0.0f);
    m.st<float>(self + 0x0u, 0.0f);
    if (a > 5) a = 5;                                                // cmp [ebp+8],5; jle (signed) -> clamp to 5
    m.st<uint32_t>(self + 0x14u, (uint32_t)a);                       // this[0x14] = clamped a
    return self;
}

}  // namespace fnvg::hand
