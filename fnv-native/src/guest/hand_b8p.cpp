// Guest-layout hand-port batch 8 (Fork P) — search + land-texture + inertia/contact x87 leaves. Ground truth =
// lifted f_XXXXXXXX + per-path symx87 in guest_hand_batch8.md. x87 = double intermediates, rf() at float stores;
// SSE = plain single-precision. -ffp-contract=off. Verify with tools/guestoracle.py --hand. Each section's entry
// function comes first after its @fnv line; no shared preludes.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// x86-exact SSE lane (lifted_x86nan.h, option B): DEST(a)-operand NaN wins quieted (|0x00400000), else src(b) quieted,
// else op; invalid op -> 0xffc00000. df2510's result feeds virtual contact listeners, so its NaN choice is observable.
static inline uint32_t b8p_bits(float f){ uint32_t b; memcpy(&b,&f,4); return b; }
static inline float    b8p_frm(uint32_t b){ float f; memcpy(&f,&b,4); return f; }
static inline float b8p_mul(float a, float b){ if (a!=a) return b8p_frm(b8p_bits(a)|0x00400000u); if (b!=b) return b8p_frm(b8p_bits(b)|0x00400000u); float r=a*b; return (r!=r)?b8p_frm(0xffc00000u):r; }
static inline float b8p_add(float a, float b){ if (a!=a) return b8p_frm(b8p_bits(a)|0x00400000u); if (b!=b) return b8p_frm(b8p_bits(b)|0x00400000u); float r=a+b; return (r!=r)?b8p_frm(0xffc00000u):r; }
static inline float b8p_sub(float a, float b){ if (a!=a) return b8p_frm(b8p_bits(a)|0x00400000u); if (b!=b) return b8p_frm(b8p_bits(b)|0x00400000u); float r=a-b; return (r!=r)?b8p_frm(0xffc00000u):r; }

// @fnv 0x00a3d5d0 noself args=f,r0x40:f,i,r0x4:i,i  NiAnimationKey::FindKeyIndex(fTime, pkKeys, uiNumKeys, uiIndex&, ucKeySize) -> uint8_t. __cdecl.
// (noself drops the decomp's spurious `this` — it's a free function, not a method; was causing "too many arguments".)
// *uiIndex=0; walks keys[idx] (byte stride ucKeySize, m_fTime@0). key<fTime -> idx++ (store uiIndex), loop while idx<num.
// key>=fTime (or NaN): return key>fTime ? 1 : 0. Float compares match fcom/jp/je incl NaN. (regions had a spurious 'this';
// keys region must cover uiNumKeys*ucKeySize bytes.)
uint8_t NiAnimationKey_FindKeyIndex(fnvg::Mem m, float fTime, fnvg::gaddr pkKeys, uint32_t uiNumKeys,
        fnvg::gaddr uiIndex, uint32_t ucKeySize) {
    m.st<uint32_t>(uiIndex, 0u);
    if (uiNumKeys == 0u) return 1u;
    ucKeySize &= 0xffu;
    for (;;) {
        const uint32_t idx = m.u32(uiIndex);
        const float keyTime = m.f32(pkKeys + idx * ucKeySize);
        if (keyTime < fTime) {                     // jp-not-taken branch (ordered strictly less)
            const uint32_t ni = idx + 1u;
            m.st<uint32_t>(uiIndex, ni);
            if (ni < uiNumKeys) continue;          // jb
            return 1u;                             // exhausted
        }
        return (keyTime > fTime) ? 1u : 0u;        // >fTime -> 1; ==fTime or NaN -> 0
    }
}

// @fnv 0x0053a8a0  C53A8A0Owner::TESObjectLAND_SetTexturePercent(ucTable, usRow, usColumn, fValue) -> void. __thiscall. x87.
// Bound checks (ucTable<4, usRow<0x121, usColumn<6, m_pUserData@0x28 != 0); then fValue>gModifierZero(@0x1012060 dbl) ->
// tables[ucTable][usRow][usColumn]=fValue, else if tables[ucTable] -> that cell=0. FLAG: nested pool pointer chase
// (m_pUserData -> +0x40+table*4 -> +row*4 -> +col*4); harness must point m_pUserData into a pool with valid sub-pointers.
void TESObjectLAND_SetTexturePercent(fnvg::Mem m, fnvg::gaddr self, uint32_t ucTable, uint32_t usRow,
        uint32_t usColumn, float fValue) {
    ucTable &= 0xffu; usRow &= 0xffffu; usColumn &= 0xffffu;
    if (ucTable >= 4u) return;
    if (usRow >= 0x121u) return;
    if (usColumn >= 6u) return;
    const fnvg::gaddr userData = m.u32(self + 0x28u);
    if (userData == 0u) return;
    const double gModZero = m.f64(0x01012060u);
    const fnvg::gaddr tableT = m.u32(userData + 0x40u + ucTable * 4u);
    if ((double)fValue > gModZero) {                         // fValue > gModifierZero (NaN -> else)
        const fnvg::gaddr rowPtr = m.u32(tableT + usRow * 4u);
        m.st<float>(rowPtr + usColumn * 4u, fValue);
    } else {
        if (tableT == 0u) return;                            // else if (m_appfTables[ucTable])
        const fnvg::gaddr rowPtr = m.u32(tableT + usRow * 4u);
        m.st<float>(rowPtr + usColumn * 4u, 0.0f);
    }
}

// @fnv 0x00ceba60 args=f,f,r0x140:f  hkpInertiaTensorComputer_computeSphereVolumeMassProperties(radius, mass, result) -> int. __cdecl. x87.
// mass<=0 (ordered) -> return 1; radius<=0 -> return 1 (NaN continues). Zero result[0x10..0x4f]; result[0]=y, [4]=mass,
// [0x20]=[0x34]=[0x48]=x. x=rf(((radius*mass)*radius)*C2@0x10290c0=0.4); y=rf(radius*((radius*C1@0x10cbf40)*radius)).
int32_t hkpInertiaTensorComputer_computeSphereVolumeMassProperties(fnvg::Mem m, float radius, float mass, fnvg::gaddr result) {
    if (mass <= 0.0f) return 1;
    if (radius <= 0.0f) return 1;
    const double r = (double)radius, ms = (double)mass;
    const double C1 = m.f64(0x010cbf40u);
    const double C2 = m.f64(0x010290c0u);
    const float x = rf((((r * ms) * r) * C2));
    const float y = rf(r * ((r * C1) * r));
    for (uint32_t i = 0x10u; i < 0x50u; i += 4u) m.st<uint32_t>(result + i, 0u);   // m_v10/20/30/40 = 0
    m.st<float>(result + 0x00u, y);
    m.st<float>(result + 0x04u, mass);
    m.st<float>(result + 0x20u, x);
    m.st<float>(result + 0x34u, x);
    m.st<float>(result + 0x48u, x);
    return 0;
}

// @fnv 0x00df2510 ret=x87  hkpSimpleContactConstraintUtil_calculateSeparatingVelocity(a, b, centerA, centerB, contact) -> float(ST0). __cdecl. SSE.
// For each body: vel = cross(ang@0x1c0, contactPos - center) + lin@0x1b0; rel = velA - velB; dot(rel, normal@0x10).
// Result = p2 + (p1 + p0) with p = rel*normal (single-precision). Cross/mul/add/sub operand order preserved. regions given.
double hkpSimpleContactConstraintUtil_calculateSeparatingVelocity(fnvg::Mem m, fnvg::gaddr a, fnvg::gaddr b,
        fnvg::gaddr centerA, fnvg::gaddr centerB, fnvg::gaddr contact) {
    float rA[4], rB[4], angA[4], angB[4], linA[4], linB[4], norm[4];
    for (uint32_t l = 0; l < 4u; ++l) {
        const float cp = m.f32(contact + l * 4u);
        rA[l]   = b8p_sub(cp, m.f32(centerA + l * 4u));
        rB[l]   = b8p_sub(cp, m.f32(centerB + l * 4u));
        angA[l] = m.f32(a + 0x1c0u + l * 4u);
        angB[l] = m.f32(b + 0x1c0u + l * 4u);
        linA[l] = m.f32(a + 0x1b0u + l * 4u);
        linB[l] = m.f32(b + 0x1b0u + l * 4u);
        norm[l] = m.f32(contact + 0x10u + l * 4u);
    }
    // crossA = angA x rA (exe operand order angA[i]*rA[j]); velA = crossA + linA
    const float cA0 = b8p_sub(b8p_mul(angA[1], rA[2]), b8p_mul(angA[2], rA[1]));
    const float cA1 = b8p_sub(b8p_mul(angA[2], rA[0]), b8p_mul(angA[0], rA[2]));
    const float cA2 = b8p_sub(b8p_mul(angA[0], rA[1]), b8p_mul(angA[1], rA[0]));
    const float cB0 = b8p_sub(b8p_mul(angB[1], rB[2]), b8p_mul(angB[2], rB[1]));
    const float cB1 = b8p_sub(b8p_mul(angB[2], rB[0]), b8p_mul(angB[0], rB[2]));
    const float cB2 = b8p_sub(b8p_mul(angB[0], rB[1]), b8p_mul(angB[1], rB[0]));
    const float velA0 = b8p_add(cA0, linA[0]), velA1 = b8p_add(cA1, linA[1]), velA2 = b8p_add(cA2, linA[2]);
    const float velB0 = b8p_add(cB0, linB[0]), velB1 = b8p_add(cB1, linB[1]), velB2 = b8p_add(cB2, linB[2]);
    const float p0 = b8p_mul(b8p_sub(velA0, velB0), norm[0]);
    const float p1 = b8p_mul(b8p_sub(velA1, velB1), norm[1]);
    const float p2 = b8p_mul(b8p_sub(velA2, velB2), norm[2]);
    const float dot = b8p_add(p2, b8p_add(p1, p0));
    return (double)dot;
}

}  // namespace fnvg::hand
