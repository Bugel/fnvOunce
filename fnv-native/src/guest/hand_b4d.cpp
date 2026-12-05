// Guest-layout hand-port batch 4 — the 2 hardest symx87-assisted branched leaves. Ground truth = per-path symx87
// store lists + lifted listings in guest_hand_batch4.md. x87 double intermediates, rf() at float stores; SSE ops are
// single-precision; -ffp-contract=off. Verify with tools/guestoracle.py --hand.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00cac890  hkpCharacterProxy_convertFractionToDistance(VecNode* nodes, int count, const __m128* axis). __stdcall.
// Loop over `count` nodes (stride 0x70): value = node->w@0x1c; node->copyW@0xc = value;
//   dot = axis·v (v@0x10) in SINGLE precision: prod=v*axis (mulps), dot = prod[2] + (prod[1]+prod[0]) (addss chain);
//   node->w@0x1c = value * -dot  (x87: value and dot widened to double, product exact, rounded to float).
void hkpCharacterProxy_convertFractionToDistance(fnvg::Mem m, fnvg::gaddr nodes, int32_t count, fnvg::gaddr axis) {
    fnvg::gaddr cur = nodes;
    for (int32_t c = count - 1; c >= 0; --c) {              // do{..}while(--ecx >= 0); enters only if count-1 >= 0
        const float value = m.f32(cur + 0x1cu);            // cur->w
        const float v0 = m.f32(cur + 0x10u);               // v = *(__m128*)&cur->x
        const float v1 = m.f32(cur + 0x14u);
        const float v2 = m.f32(cur + 0x18u);
        const float a0 = m.f32(axis + 0x0u);
        const float a1 = m.f32(axis + 0x4u);
        const float a2 = m.f32(axis + 0x8u);
        m.st<float>(cur + 0x0cu, value);                   // cur->copyW = value (fst, exact)
        const float p0 = v0 * a0;                          // mulps lane0 (single)
        const float p1 = v1 * a1;                          // lane1
        const float p2 = v2 * a2;                          // lane2
        const float s1 = p1 + p0;                          // addss xmm1,xmm0  (prod[1]+prod[0])
        const float dot = p2 + s1;                         // addss xmm2,xmm1  (prod[2] + s1)
        m.st<float>(cur + 0x1cu, rf((double)value * -(double)dot)); // cur->w = value * -dot  (fchs; fmulp; fstp)
        cur += 0x70u;                                      // cur = (float*)cur + 28
    }
}

// @fnv 0x00b8a6e0  S_00b8a6e0_Foo::ImageSpaceShaderParam_SetTextureOffsets(int iSlot, uint arg1, uint arg2). __thiscall, x87.
// If iSlot >= 3 (signed): no-op. Else value0/1 default 0; if (iSlot == 0 || this[iSlot+0x54] != 0):
//   value0 = rf(DAT_01011588(f64=0.5) / num0), value1 = rf(DAT / num1), numN = (double)(int32)argN (+2^32 if argN<0,
//   i.e. (double)(uint32)argN via the exe's fild + conditional fadd). output = this->unk3c@0x3c;
//   output[iSlot*4 .. +3] (byte iSlot*16 + {0,4,8,0xc}) = {value0, value1, 0, 0}.
void S_00b8a6e0_Foo_ImageSpaceShaderParam_SetTextureOffsets(fnvg::Mem m, fnvg::gaddr self,
        int32_t iSlot, uint32_t arg1, uint32_t arg2) {
    if (iSlot >= 3) return;                                            // cmp eax,3 ; jge  (signed)
    float value0 = 0.0f, value1 = 0.0f;                               // fldz zero register (also used for +2/+3 stores)
    if (iSlot == 0 || m.u8(self + (uint32_t)iSlot + 0x54u) != 0) {     // je (iSlot==0) / jne (byte!=0) -> divide path
        const double DAT = m.f64(0x01011588u);                        // fld qword (= 0.5)
        const double big = (double)m.f32(0x01099378u);                // fadd dword (= 2^32) for signed->unsigned fixup
        double num0 = (double)(int32_t)arg1;                          // fild dword [esp+8]
        if ((int32_t)arg1 < 0) num0 += big;                           // test/jge: add 2^32 when negative
        value0 = rf(DAT / num0);                                      // fdivrp -> DAT / num0 ; fstp
        double num1 = (double)(int32_t)arg2;                          // fild dword [esp+c]
        if ((int32_t)arg2 < 0) num1 += big;
        value1 = rf(DAT / num1);                                      // fdivp -> DAT / num1 ; fstp
    }
    const fnvg::gaddr output = m.u32(self + 0x3cu);                   // this->unk3c (float* output)
    const uint32_t off = (uint32_t)iSlot * 16u;                       // 4 * (iSlot<<2) bytes
    m.st<float>(output + off + 0x0u, value0);
    m.st<float>(output + off + 0x4u, value1);
    m.st<float>(output + off + 0x8u, 0.0f);
    m.st<float>(output + off + 0xcu, 0.0f);
}

}  // namespace fnvg::hand
