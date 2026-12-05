// Guest-layout hand-port batch 18 (set HB) — two vehicle speed calcs + a scaled-field getter. Ground truth = lifted
// f_XXXXXXXX + symx87 in guest_hand_batch18.md. SSE single-precision for the length; x87 double for the unit scaling,
// rf() at the final fstp dword. -ffp-contract=off. All three return a float widened to ST0 (ret=x87).
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// Shared speed core for 0xe37820 / 0xe37880 (byte-identical but for the divisor). The velocity vec is movaps'd from
// m_entity(self+0x18) + 0x1b0; length3 = sqrtss( vz*vz + (vy*vy + vx*vx) ) — true single-precision sqrt, addss order
// (sy+sx) then +sz. Then x87: (len / div) * 3600.0@0x1012640, rounded to float. (mulps squares all 4 lanes; the w lane
// is part of the movaps footprint so it is read and discarded.)
static inline float hb_vehicleSpeed(fnvg::Mem m, fnvg::gaddr self, uint32_t divAddr) {
    const fnvg::gaddr vp = m.u32(self + 0x18u) + 0x1b0u;             // m_entity->linearVelocity (movaps)
    const float vx = m.f32(vp + 0x0u), vy = m.f32(vp + 0x4u), vz = m.f32(vp + 0x8u);
    m.touch(vp, 16);                                                // full movaps footprint; lane 3 (vp+0xc) unused — m.touch survives -O2
    const float len = sqrtf(vz * vz + (vy * vy + vx * vx));          // mulps; addss sy+sx; addss +sz; sqrtss (single)
    const double r = ((double)len / m.f64(divAddr)) * m.f64(0x01012640u);  // fdiv div; fmul 3600.0
    return rf(r);                                                    // fstp dword -> float
}

// @fnv 0x00e37820 ptrs=0x18 ret=x87  hkpVehicleInstance_calcKMPH() -> float (ST0). __thiscall. x87+SSE.
// km/h = (|linearVelocity| / 1000.0@0x1017b70) * 3600.0@0x1012640. velocity at m_entity(self+0x18)+0x1b0 (needs >=0x1c0 pool).
float hkpVehicleInstance_calcKMPH_00e37820(fnvg::Mem m, fnvg::gaddr self) {
    return hb_vehicleSpeed(m, self, 0x01017b70u);                   // divisor 1000.0
}

// @fnv 0x00e37880 ptrs=0x18 ret=x87  hkpVehicleInstance_calcMPH() -> float (ST0). __thiscall. x87+SSE.
// mph = (|linearVelocity| / 1609.300048828125@0x10eb828) * 3600.0@0x1012640. Same shape as calcKMPH, different divisor.
float hkpVehicleInstance_calcMPH_00e37880(fnvg::Mem m, fnvg::gaddr self) {
    return hb_vehicleSpeed(m, self, 0x010eb828u);                   // divisor 1609.300048828125
}

// @fnv 0x009a0b30 ptrs=0xc4 size=0xc8 ret=x87  GetScaledValue() -> float (ST0). __thiscall. x87.
// p = self[0xc4]; return p ? rf( (double)*(float*)(p+0x18) * 0.9@0x106b9e8(qword) ) : 0.0f.
// (exe computes in double, stores qword, then rounds to float at the return fstp dword.)
float GetScaledValue_009a0b30(fnvg::Mem m, fnvg::gaddr self) {
    const fnvg::gaddr p = m.u32(self + 0xc4u);                      // cmp [eax+0xc4],0; je -> 0.0
    if (p == 0u) return 0.0f;
    return rf((double)m.f32(p + 0x18u) * m.f64(0x0106b9e8u));       // fld dword; fmul qword(0.9); fstp qword; fstp dword
}

}  // namespace fnvg::hand
