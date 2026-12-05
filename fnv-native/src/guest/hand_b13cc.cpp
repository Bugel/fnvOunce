// Guest-layout hand-port batch 13 (set CC). Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch13.md.
// x87-double where arithmetic; 16-byte movaps copies via V16; -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;
struct V16 { uint32_t w[4]; };
static inline float asf(uint32_t b) { float r; memcpy(&r, &b, 4); return r; }

// @fnv 0x00d59710 size=0x64 floats=0x10  FUN_00d59710::ctor(float fScale) -> void. __thiscall. x87 (field inits, shell).
// m_fScale@0x10=fScale; m_uiType@0x6=1(u16); @8=0; m_uiNumShapes@0xc=6; vtbl@0=0x10d0fc4; @0x40/0x44/0x50/0x54/0x58/0x60=0;
// @0x48/0x5c=0x80000000.
void FUN_00d59710_ctor(fnvg::Mem m, fnvg::gaddr self, float fScale) {
    m.st<float>(self + 0x10u, fScale);              // fld/fstp float arg (bit-copy)
    m.st<uint16_t>(self + 0x6u, 1u);
    m.st<uint32_t>(self + 0x8u, 0u);
    m.st<uint32_t>(self + 0xcu, 6u);
    m.st<uint32_t>(self + 0x0u, 0x010d0fc4u);        // vtbl
    m.st<uint32_t>(self + 0x40u, 0u);
    m.st<uint32_t>(self + 0x44u, 0u);
    m.st<uint32_t>(self + 0x48u, 0x80000000u);
    m.st<uint32_t>(self + 0x50u, 0u);
    m.st<uint32_t>(self + 0x54u, 0u);
    m.st<uint32_t>(self + 0x58u, 0u);
    m.st<uint32_t>(self + 0x5cu, 0x80000000u);
    m.st<uint32_t>(self + 0x60u, 0u);
}

// @fnv 0x00dcedd0 args=r0x10:f,i,r0x8:p  Hkpbuildjacobianfromatoms_WriteType1ARecordAndAdvance(value, object, cursor) -> void.
// __cdecl, x87. record=*cursor; record.value = *value (16B movaps); record[0] = rf((double)value.x + FLT_EPSILON@0x10c9300),
// then low byte overwritten with type tag 0x1a; record[0x10] = object; *cursor = record + 0x20.
// FLAG: cursor is a pointer-to-pointer → record pool must have >=0x20 bytes free at *cursor (count/advance-dependent).
void Hkpbuildjacobianfromatoms_WriteType1ARecordAndAdvance(fnvg::Mem m, fnvg::gaddr value, uint32_t object, fnvg::gaddr cursor) {
    const fnvg::gaddr record = m.u32(cursor);
    const V16 v = m.ld<V16>(value);                 // movaps 16B
    m.st<V16>(record, v);                            // record->value = *value
    const double eps = m.f64(0x010c9300u);          // FLT_EPSILON (qword)
    m.st<float>(record + 0x0u, rf((double)asf(v.w[0]) + eps));  // record.value.x + eps (x87 double)
    m.st<uint8_t>(record + 0x0u, 0x1au);            // type tag overwrites low byte
    m.st<uint32_t>(record + 0x10u, object);         // record->object
    m.st<uint32_t>(cursor, record + 0x20u);         // *cursor = record + 1
}

// @fnv 0x00dd4c70 args=r0x28:f  Destination::CopyFromSourceData(srcAddress) -> void. __thiscall. x87. Field copies src->self:
// self+0x40/0x44/0x48 = src+0/4/8 (float); self+0x50 = src+0x10 (16B movaps); self+0x60 = src+0x20 (u32); self+0x64 = src+0x24 (byte).
void Destination_CopyFromSourceData(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr srcAddress) {
    m.st<uint32_t>(self + 0x40u, m.u32(srcAddress + 0x0u));   // fld/fstp float copies (bit-exact)
    m.st<uint32_t>(self + 0x44u, m.u32(srcAddress + 0x4u));
    m.st<uint32_t>(self + 0x48u, m.u32(srcAddress + 0x8u));
    m.st<V16>(self + 0x50u, m.ld<V16>(srcAddress + 0x10u));   // movaps 16B
    m.st<uint32_t>(self + 0x60u, m.u32(srcAddress + 0x20u));
    m.st<uint8_t>(self + 0x64u, m.u8(srcAddress + 0x24u));
}

}  // namespace fnvg::hand
