// Guest-layout hand-port batch 21 (set KD). Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch21.md.
// x87 in host double, rf() at each fstp dword; SSE single-precision per op; consts read at runtime. -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>
#include <string.h>

namespace fnvg::hand {

using fnvg::rf;

// prelude: 16-byte movaps block + raw-bits<->float helpers.
struct V16kd { uint32_t w[4]; };
static inline float  fkd(uint32_t b){ float f; memcpy(&f,&b,4); return f; }
static inline uint32_t bkd(float f){ uint32_t b; memcpy(&b,&f,4); return b; }

// @fnv 0x00e376e0 size=0xc0 ptrs=0x1c args=f,r0x30:f  TorqueVehicle::UpdateFields(float dt, output) -> void. __thiscall. x87+SSE. ret 0x8.
// d = m_data@self[0x1c] (pointer leaf). if (d->m_extraTorqueFactor@0x6c == 0.0 [fcomp 0.0 vs factor; test ah,0x44; jnp])
// return — skip ONLY when equal (NaN proceeds, matching C '!='). t = rf((m_mainSteeringAngle@self[0xbc] * factor) * dt)
// [x87 double, round at fstp]. Broadcast t; impulse = (t * d->col0@d[0x30]) * d->invDiag@d[0x180];
// output->angVel@output[0x20] = impulse + output->angVel (movaps). SSE single per op. FLAG: d needs a >=0x190-byte pool.
void TorqueVehicle_UpdateFields_00e376e0(fnvg::Mem m, fnvg::gaddr self, float dt, fnvg::gaddr output) {
    const fnvg::gaddr d = m.u32(self + 0x1cu);                  // m_data (pointer leaf)
    const float factor = m.f32(d + 0x6cu);                      // m_extraTorqueFactor
    if (factor == 0.0f) return;                                 // skip only when equal; NaN proceeds
    const float t = rf(((double)m.f32(self + 0xbcu) * (double)factor) * (double)dt);  // steer*factor*dt, round at fstp
    const V16kd col0    = m.ld<V16kd>(d + 0x30u);               // m_chassisOrientation.m_kColumn0
    const V16kd invDiag = m.ld<V16kd>(d + 0x180u);             // m_chassisFrictionInertiaInvDiag
    const V16kd angVel  = m.ld<V16kd>(output + 0x20u);          // output->angularVelocity
    V16kd outv;
    for (int l = 0; l < 4; ++l) {
        const float imp = (t * fkd(col0.w[l])) * fkd(invDiag.w[l]);   // mulps t*col0 ; mulps *invDiag (single)
        outv.w[l] = bkd(imp + fkd(angVel.w[l]));                      // addps + angVel
    }
    m.st<V16kd>(output + 0x20u, outv);                          // movaps [output+0x20]
}

// @fnv 0x00a462b0 size=0x20 args=r0x8:f  NiTextureTransform_SetScale(NiPoint2* kScale) -> void. __thiscall. x87. ret 0x4.
// changed = m_1c@0x1c(byte) || (m_0c.x@0xc != kScale.x@0) || (m_0c.y@0x10 != kScale.y@4); m_1c = changed?1:0;
// then m_0c.x = kScale.x, m_0c.y = kScale.y (bit-exact u32 copies). fucompp '!=': NaN -> unordered -> changed (C '!=' matches).
void NiTextureTransform_SetScale_00a462b0(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr kScale) {
    const uint8_t oldFlag = m.u8(self + 0x1cu);
    const float ox = m.f32(self + 0xcu), oy = m.f32(self + 0x10u);
    const float sx = m.f32(kScale + 0x0u), sy = m.f32(kScale + 0x4u);
    const bool changed = (oldFlag != 0u) || (ox != sx) || (oy != sy);   // NaN -> != -> changed
    m.st<uint8_t>(self + 0x1cu, changed ? 1u : 0u);                     // flag written before the copy
    m.st<uint32_t>(self + 0xcu, m.u32(kScale + 0x0u));                  // m_0c.x = kScale.x (re-read, raw copy)
    m.st<uint32_t>(self + 0x10u, m.u32(kScale + 0x4u));                 // m_0c.y = kScale.y
}

// @fnv 0x00630120 ret=x87 size=0x2c ptrs=0x20 args=i,i  B630120Grid::GetValue(uint uiX, uint uiY) -> float (ST0). __thiscall. x87. ret 0x8.
// uiIndex = uiY * m_uiSize@0x28 + uiX (low 32 bits, wraps). if (uiIndex < m_uiSize*m_uiSize, UNSIGNED jae)
// return m_pfValues@0x20[uiIndex]; else return g_fInvalid@0x1015f5c (-FLT_MAX). m_pfValues is a pointer leaf (needs uiIndex*4+4 pool).
float B630120Grid_GetValue_00630120(fnvg::Mem m, fnvg::gaddr self, uint32_t uiX, uint32_t uiY) {
    const uint32_t size = m.u32(self + 0x28u);                  // m_uiSize
    const uint32_t uiIndex = uiY * size + uiX;                  // imul (low 32) + add — unsigned wrap
    if (uiIndex < size * size) {                                // cmp; jae (unsigned)
        const fnvg::gaddr pv = m.u32(self + 0x20u);             // m_pfValues (pointer leaf)
        return m.f32(pv + uiIndex * 4u);                        // fld [pv + uiIndex*4]
    }
    return m.f32(0x01015f5cu);                                  // g_fInvalid (-FLT_MAX)
}

}  // namespace fnvg::hand
