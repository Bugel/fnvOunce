// Guest-layout hand-port batch 4 — the 5 straight-line x87/SSE math leaves (symx87 store lists + hand-decoded
// SSE/int lines). Ground truth = the lifted f_XXXXXXXX in guest_hand_batch4.md. x87 runs in double, rf() at float
// stores; -ffp-contract=off mandatory. Verify with tools/guestoracle.py --hand.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// @fnv 0x00d1e750  hkpBoxMotion::StoreInertiaLocal(const hkMatrix3& inertia) -> gaddr (returns inertia). __thiscall.
// Reads inertia diagonal (col0.x@0x0, col1.y@0x14, col2.z@0x28); writes self+0xc0 = {1/c0x, 1/c1y, 1/c2z, m_w}.
// Each reciprocal = 1.0/(double)component rounded to float (x87 fld1/fdivrp/fstp). Lane3 (m_w@0xcc) copied through.
fnvg::gaddr hkpBoxMotion_StoreInertiaLocal(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr inertia) {
    const float c0x = m.f32(inertia + 0x00u);
    const float c1y = m.f32(inertia + 0x14u);
    const float c2z = m.f32(inertia + 0x28u);
    const uint32_t wbits = m.u32(self + 0xccu);           // movss xmm3, [ecx+0xcc] -> movaps lane3
    m.st<float>(self + 0xc0u, rf(1.0 / (double)c0x));
    m.st<float>(self + 0xc4u, rf(1.0 / (double)c1y));
    m.st<float>(self + 0xc8u, rf(1.0 / (double)c2z));
    m.st<uint32_t>(self + 0xccu, wbits);                  // lane3 = m_w, bit-exact copy
    return inertia;
}

// @fnv 0x00d1e6f0 size=0xd0 floats=0xc0,0xc4,0xc8,0xcc  hkpBoxMotion::GetInertiaLocal(hkMatrix3& out) const -> void.
// __thiscall; decomp has clang errors so regions were None (size=/floats= describe self; out is a 48-byte param).
// afInertia[i] = maxps(DAT_0104da4c, m_inertiaAndMassInv[i]); out zeroed (48B) then diagonal = 1/afInertia[i].
void hkpBoxMotion_GetInertiaLocal(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr out) {
    const float DAT = m.f32(0x0104da4cu);
    // x86 MAXPS(dest,src): returns src unless dest strictly greater (so NaN/ties -> src). dest=DAT, src=inv_i.
    auto maxps = [](float dest, float src) { return (dest > src) ? dest : src; };
    const float a0 = maxps(DAT, m.f32(self + 0xc0u));
    const float a1 = maxps(DAT, m.f32(self + 0xc4u));
    const float a2 = maxps(DAT, m.f32(self + 0xc8u));
    for (uint32_t i = 0; i < 48u; i += 4u) m.st<uint32_t>(out + i, 0u);   // movaps [eax]/[+0x10]/[+0x20] = xorps 0
    m.st<float>(out + 0x00u, rf(1.0 / (double)a0));
    m.st<float>(out + 0x14u, rf(1.0 / (double)a1));
    m.st<float>(out + 0x28u, rf(1.0 / (double)a2));
}

// @fnv 0x00cd54d0 regs=ecx,eax  hkMatrix3_InitializeIdentityMatrixAndSelectedValues(Matrix34* dest, const SrcRec* src) -> void.
// LTCG custom convention: dest->ecx, src->eax (regs= binds params in order: stack/ecx/edx/eax). Pure float copies
// (no arithmetic) + 1.0 identity diagonal; fchs modeled as ^0x80000000.
//   dest zeroed (48B); m[0]=m[5]=m[10]=1.0; then 4 selected cells from src (unk00@0,unk04@4,unk08@8,unk0C@c).
void hkMatrix3_InitializeIdentityMatrixAndSelectedValues(fnvg::Mem m, fnvg::gaddr dest, fnvg::gaddr src) {
    for (uint32_t i = 0; i < 48u; i += 4u) m.st<uint32_t>(dest + i, 0u);  // xorps + 3x movaps
    m.st<float>(dest + 0x00u, 1.0f);   // m[0]  (fst, no pop)
    m.st<float>(dest + 0x14u, 1.0f);   // m[5]
    m.st<float>(dest + 0x28u, 1.0f);   // m[10]
    const uint32_t unk00 = m.u32(src + 0x0u);   // raw float bits
    const uint32_t unk04 = m.u32(src + 0x4u);
    const uint32_t i08 = m.u32(src + 0x8u);
    const uint32_t i0c = m.u32(src + 0xcu);
    // The exe copies these cells via fld/fstp (x87), which QUIETS a signalling NaN (7f81.. -> 7fc1..). The
    // fchs cell is fld/fchs/fstp = quiet-then-sign-flip. Raw u32 copies left the sNaN unquieted (engine-port NaN bounce).
    auto fldfstp = [](uint32_t bits) -> uint32_t {              // fld then fstp: rf((double)f)
        float f; memcpy(&f, &bits, 4);
        const float q = fnvg::rf((double)f);
        uint32_t qb; memcpy(&qb, &q, 4); return qb;
    };
    auto fldchsfstp = [](uint32_t bits) -> uint32_t {           // fld, fchs, fstp: rf(-(double)f) (quiet then flip sign)
        float f; memcpy(&f, &bits, 4);
        const float q = fnvg::rf(-(double)f);
        uint32_t qb; memcpy(&qb, &q, 4); return qb;
    };
    m.st<uint32_t>(dest + (i08 * 5u) * 4u, fldfstp(unk00));          // m[unk08*5] = fld/fstp(unk00)
    m.st<uint32_t>(dest + (i08 + 4u * i0c) * 4u, fldfstp(unk04));    // m[unk0C*4 + unk08] = fld/fstp(unk04)
    m.st<uint32_t>(dest + (i0c + 4u * i08) * 4u, fldchsfstp(unk04)); // m[unk0C + unk08*4] = fld/fchs/fstp(-unk04)
    m.st<uint32_t>(dest + (i0c * 5u) * 4u, fldfstp(unk00));          // m[unk0C*5] = fld/fstp(unk00)
}

// @fnv 0x00e36670  hkpVehicleWheelCollide::InitializeWheelCollisionOutput(pkVehicle, ucWheelNum, kCdInfo) -> void.
// __thiscall (self = hkpVehicleWheelCollide, unused). No real FP arithmetic: copies/negates vectors, writes 0/1 consts.
void hkpVehicleWheelCollide_InitializeWheelCollisionOutput(fnvg::Mem m, fnvg::gaddr self,
        fnvg::gaddr pkVehicle, uint32_t ucWheelNum, fnvg::gaddr kCdInfo) {
    (void)self;
    ucWheelNum &= 0xffu;                                        // movzx eax, byte [ebp+0xc]
    const fnvg::gaddr wheelParams = m.u32(m.u32(pkVehicle + 0x34u) + 0x8u); // m_suspension->m_wheelParams
    const float fRestLength = m.f32(wheelParams + ucWheelNum * 0x30u + 0x20u);
    const fnvg::gaddr kWheel = m.u32(pkVehicle + 0x48u) + ucWheelNum * 0xe0u; // m_wheelsInfo.m_data[idx]
    m.st<uint32_t>(kCdInfo + 0x24u, 0u);                       // m_pUserData = 0
    m.st<float>(kCdInfo + 0x48u, fRestLength);                 // m_fContactFriction
    m.st<float>(kCdInfo + 0x4cu, 0.0f);                        // m_fValueAtOffset4C
    for (uint32_t i = 0; i < 16u; i += 4u)                     // m_vContactPoint.m_position = kWheel.unk60
        m.st<uint32_t>(kCdInfo + i, m.u32(kWheel + 0x60u + i));
    // m_separatingNormal.xyz = -kWheel.unk80 (xorps sign mask). The exe reads kWheel+0x80 with a MOVAPS (16 bytes):
    // touch all 4 lanes so the read footprint/faults match (reading 12 faulted one-sided at a region edge), store only xyz
    // (lane 3 is overwritten by separatingNormal(3)=fRestLength below).
    const uint32_t nrm0 = m.u32(kWheel + 0x80u), nrm1 = m.u32(kWheel + 0x84u), nrm2 = m.u32(kWheel + 0x88u);
    m.touch(kWheel + 0x80u, 16);                              // 4th movaps lane: full 16B fault footprint, value unused — m.touch survives -O2
    m.st<uint32_t>(kCdInfo + 0x10u, nrm0 ^ m.u32(0x010c44d0u));
    m.st<uint32_t>(kCdInfo + 0x14u, nrm1 ^ m.u32(0x010c44d4u));
    m.st<uint32_t>(kCdInfo + 0x18u, nrm2 ^ m.u32(0x010c44d8u));
    m.st<float>(kCdInfo + 0x20u, 0.0f);                        // m_fSuspensionLength
    m.st<float>(kCdInfo + 0x50u, 1.0f);                        // m_fValueAtOffset50
    m.st<float>(kCdInfo + 0x1cu, fRestLength);                 // m_separatingNormal(3)
}

// @fnv 0x00a38560  NiQuaternion::MakeUnitLength() -> void. __thiscall. w@0x0,x@0x4,y@0x8,z@0xc. x87 double model.
// fNorm = rf((x*x + w*w + y*y + z*z)); fScale = rf(1 / rf(sqrt(fNorm))); each component *= fScale (exe operand order).
void NiQuaternion_MakeUnitLength(fnvg::Mem m, fnvg::gaddr self) {
    const double w = (double)m.f32(self + 0x0u);
    const double x = (double)m.f32(self + 0x4u);
    const double y = (double)m.f32(self + 0x8u);
    const double z = (double)m.f32(self + 0xcu);
    const float fNorm  = rf(((x * x + w * w) + y * y) + z * z);
    const float sq     = rf(sqrt((double)fNorm));
    const float fScale = rf(1.0 / (double)sq);
    m.st<float>(self + 0x0u, rf(w * (double)fScale));          // w * fScale
    m.st<float>(self + 0x4u, rf((double)fScale * x));          // fScale * x
    m.st<float>(self + 0x8u, rf(y * (double)fScale));          // y * fScale
    m.st<float>(self + 0xcu, rf((double)fScale * z));          // fScale * z
}

}  // namespace fnvg::hand
