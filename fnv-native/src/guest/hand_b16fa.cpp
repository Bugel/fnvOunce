// Guest-layout hand-port batch 16 (set FA) — three constructors/initializers. Ground truth = lifted f_XXXXXXXX +
// symx87 in guest_hand_batch16.md. x87 fld/fstp of a memory float is a bit-exact copy (float->double->float is
// lossless), so those are raw u32 copies; fld1/fldz store 1.0f/0.0f. SSE ctor uses movaps (full 16 bytes). -ffp-contract=off.
#include "fnvg/guest.h"
#include <string.h>

namespace fnvg::hand {

struct V16fa { uint32_t w[4]; };   // 16-byte movaps-footprint block

// @fnv 0x00aea730 size=0x4c  BSWin32AudioListener_BSWin32AudioListener(int aiValue) -> gaddr(this). __thiscall. x87.
// Writes vtbl twice (0x10a3bb4 then 0x10a3b7c overwrites), [0x48]=0 then =aiValue (overwrite), [0x3c]=0.0f (fldz). ret this.
fnvg::gaddr BSWin32AudioListener_ctor_00aea730(fnvg::Mem m, fnvg::gaddr self, uint32_t aiValue) {
    m.st<uint32_t>(self + 0x0u, 0x010a3bb4u);   // vtbl (first write)
    m.st<uint32_t>(self + 0x0u, 0x010a3b7cu);   // vtbl (overwrite)
    m.st<uint32_t>(self + 0x48u, 0u);           // [0x48] = 0
    m.st<float>(self + 0x3cu, 0.0f);            // fldz; fstp [0x3c]
    m.st<uint32_t>(self + 0x48u, aiValue);      // [0x48] = aiValue (overwrite)
    return self;
}

// @fnv 0x00ce5310 size=0x64  hkaSkeletonMapperData_hkaSkeletonMapperData() -> void. __thiscall. SSE.
// Scalar inits: [0..0xc]=0, [0x10]=0x80000000, [0x14]/[0x18]=0, [0x1c]=0x80000000, [0x20]/[0x24]=0, [0x28]=0x80000000,
// byte [0x60]=1. movaps: [0x30]=0, [0x40]=DAT_010c71b0 (16B), [0x50]=broadcast(float@0x1012068) (movss+shufps 0).
void hkaSkeletonMapperData_ctor_00ce5310(fnvg::Mem m, fnvg::gaddr self) {
    m.st<uint32_t>(self + 0x00u, 0u);
    m.st<uint32_t>(self + 0x04u, 0u);
    m.st<uint32_t>(self + 0x08u, 0u);
    m.st<uint32_t>(self + 0x0cu, 0u);
    m.st<uint32_t>(self + 0x10u, 0x80000000u);
    m.st<uint32_t>(self + 0x14u, 0u);
    m.st<uint32_t>(self + 0x18u, 0u);
    m.st<uint32_t>(self + 0x1cu, 0x80000000u);
    m.st<uint32_t>(self + 0x20u, 0u);
    m.st<uint32_t>(self + 0x24u, 0u);
    m.st<uint32_t>(self + 0x28u, 0x80000000u);
    m.st<uint8_t>(self + 0x60u, 1u);
    const V16fa zero{{0u, 0u, 0u, 0u}};
    m.st<V16fa>(self + 0x30u, zero);                        // movaps [0x30] = xorps 0
    m.st<V16fa>(self + 0x40u, m.ld<V16fa>(0x010c71b0u));    // movaps [0x40] = DAT_010c71b0
    const uint32_t bc = m.u32(0x01012068u);                // movss [0x1012068] -> broadcast lane 0
    const V16fa b{{bc, bc, bc, bc}};
    m.st<V16fa>(self + 0x50u, b);                           // movaps [0x50] = broadcast
}

// @fnv 0x00e44280 size=0x30  InitializeDefaults() -> gaddr(this). __thiscall. x87.
// Copies 5 runtime float-setting globals (bit-exact fld/fstp), sets [0x6]=u16 1, [0x0]=&DAT_010e62a4,
// [0x18]=[0x1c]=1.0f (fld1), [0x20]=[0x24]=[0x28]=0.0f (fldz), [0x2c]=float@0x1013970. ret this. (exe store order.)
fnvg::gaddr InitializeDefaults_00e44280(fnvg::Mem m, fnvg::gaddr self) {
    m.st<uint32_t>(self + 0x8u,  m.u32(0x01013974u));   // [0x8] = float@0x1013974
    m.st<uint16_t>(self + 0x6u,  1u);                   // [0x6] = 1 (u16)
    m.st<uint32_t>(self + 0xcu,  m.u32(0x0104fabcu));   // [0xc] = float@0x104fabc
    m.st<uint32_t>(self + 0x0u,  0x010e62a4u);          // [0x0] = &DAT_010e62a4
    m.st<uint32_t>(self + 0x10u, m.u32(0x01050b78u));   // [0x10] = float@0x1050b78
    m.st<uint32_t>(self + 0x14u, m.u32(0x01022454u));   // [0x14] = float@0x1022454
    m.st<float>(self + 0x18u, 1.0f);                    // fld1 -> [0x18]
    m.st<float>(self + 0x1cu, 1.0f);                    //         [0x1c]
    m.st<float>(self + 0x20u, 0.0f);                    // fldz -> [0x20]
    m.st<float>(self + 0x24u, 0.0f);                    //         [0x24]
    m.st<float>(self + 0x28u, 0.0f);                    //         [0x28]
    m.st<uint32_t>(self + 0x2cu, m.u32(0x01013970u));   // [0x2c] = float@0x1013970
    return self;
}

}  // namespace fnvg::hand
