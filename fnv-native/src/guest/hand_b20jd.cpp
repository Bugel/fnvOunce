// Guest-layout hand-port batch 20 (set JD) — reset/init field writers. Ground truth = lifted f_XXXXXXXX + symx87 in
// guest_hand_batch20.md. x87 double, rf() at each fstp dword (only fldz 0.0 stores here, bit-exact). -ffp-contract=off.
#include "fnvg/guest.h"

namespace fnvg::hand {

// @fnv 0x008c6eb0 size=0x268  ActorValueStore::ResetCacheValues() -> void. __thiscall. x87.
// Cache@self, 77 (0x4d) entries of stride 8. for i in 0..0x4c (signed, cmp i,0x4d; jge exit): entry=self+i*8;
// entry[0x4]=0.0f (fldz/fstp, fValue), then entry[0]=1 (byte, m_bIsDirty=true). Store order: fValue then flag.
void ActorValueStore_ResetCacheValues(fnvg::Mem m, fnvg::gaddr self) {
    for (int32_t i = 0; i < 0x4d; ++i) {                 // cmp [ebp-4],0x4d; jge (signed)
        const fnvg::gaddr entry = self + (uint32_t)i * 8u;
        m.st<float>(entry + 0x4u, 0.0f);                 // fldz; fstp dword [entry+4]
        m.st<uint8_t>(entry + 0x0u, 1u);                 // mov byte [entry], 1
    }
}

// @fnv 0x00aa50f0 size=0x20  BSTimer_Init(uint32_t aiTime) -> void. __thiscall. x87 (fldz stores). ret 0x4.
// this[0]=0(u8), this[4]/[8]/[0xc]=0.0f (fldz), this[0x14]=0(u32), this[0x18]=aiTime(u32 plain mov), this[0x1d]=0,
// this[0x1c]=0 (u8). Store order preserved (byte[0], f[4], f[8], f[0xc], d[0x14], d[0x18]=aiTime, b[0x1d], b[0x1c]).
void BSTimer_Init_00aa50f0(fnvg::Mem m, fnvg::gaddr self, uint32_t aiTime) {
    m.st<uint8_t>(self + 0x0u, 0u);
    m.st<float>(self + 0x4u, 0.0f);
    m.st<float>(self + 0x8u, 0.0f);
    m.st<float>(self + 0xcu, 0.0f);
    m.st<uint32_t>(self + 0x14u, 0u);
    m.st<uint32_t>(self + 0x18u, aiTime);
    m.st<uint8_t>(self + 0x1du, 0u);
    m.st<uint8_t>(self + 0x1cu, 0u);
}

// @fnv 0x00cdf290 size=0xf3 args=r0x34:p,i  SetFlagAndClearFloats(int a, char b) -> void. __thiscall. x87. ret 0x8.
// this[0xa2]=b (byte); this[0xf2]=(b==0)?1:0 (sete al = !b). Then if (a && *(a+0x30) && *(*(a+0x30)+0x1c)):
// base=*(*(a+0x30)+0x1c); zero 12 floats at base in exe store order base+0x18,+0x1c,+0x20,+0x24,+0x28,+0x2c, then
// +0,+4,+8,+0xc,+0x10,+0x14 (all 0.0f). FLAG: a is a guest pointer (IntegralToPointer) with a NESTED chain
// a->+0x30->+0x1c->base(needs >=0x30 bytes) — harness must resolve the two inner pointer leaves.
void SetFlagAndClearFloats_00cdf290(fnvg::Mem m, fnvg::gaddr self, uint32_t a, uint32_t b) {
    m.st<uint8_t>(self + 0xa2u, (uint8_t)(b & 0xffu));                       // mov [ecx+0xa2], al (=b)
    m.st<uint8_t>(self + 0xf2u, (uint8_t)((b & 0xffu) == 0u ? 1u : 0u));     // sete al; mov [ecx+0xf2], al (=!b)
    if (a == 0u) return;                                                     // test eax; je
    const fnvg::gaddr p1 = m.u32(a + 0x30u);                                 // mov eax,[eax+0x30]
    if (p1 == 0u) return;                                                    // test; je
    const fnvg::gaddr base = m.u32(p1 + 0x1cu);                              // mov eax,[eax+0x1c]
    if (base == 0u) return;                                                  // test; je
    static const uint32_t off[12] = { 0x18u,0x1cu,0x20u,0x24u,0x28u,0x2cu, 0x00u,0x04u,0x08u,0x0cu,0x10u,0x14u };
    for (uint32_t k = 0; k < 12u; ++k) m.st<float>(base + off[k], 0.0f);     // fst/fstp dword, all 0.0f, exe store order
}

}  // namespace fnvg::hand
