// Hand-ported guest-layout leaves, batch 1 (written by the porting session; verify with
// tools/guestoracle.py --hand). Ground truth = the lifted listing in guest_hand_batch1.md.
// Signature: RET name(fnvg::Mem m, fnvg::gaddr self, params in exe order); refs/ptrs are gaddr;
// float result returns as double (unrounded ST0); rf() at float stores.
#include "fnvg/guest.h"

namespace fnvg::hand {

// @fnv 0x0063f790  NiBound::SetRadius(float) — fld [arg]; fstp dword [this+0xc]. Store the radius at +0xc.
void NiBound_SetRadius(fnvg::Mem m, fnvg::gaddr self, float afRadius) {
    m.st<float>(self + 0xc, fnvg::rf((double)afRadius));
}

// @fnv 0x004a51d0  NiBound::SetCenterAndRadius(const NiPoint3&, float)
// Copies the 3 center words (raw dword moves, bit-exact) from apCenter to this+0, then radius at +0xc.
void NiBound_SetCenterAndRadius(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr apCenter, float fRadius) {
    m.st<uint32_t>(self + 0x0, m.u32(apCenter + 0x0));
    m.st<uint32_t>(self + 0x4, m.u32(apCenter + 0x4));
    m.st<uint32_t>(self + 0x8, m.u32(apCenter + 0x8));
    m.st<float>(self + 0xc, fnvg::rf((double)fRadius));
}

// @fnv 0x00d11620  hkp3AxisSweep::getNumObjects() -> int32_t. mov eax,[ecx+0xa4]; dec eax.
int32_t hkp3AxisSweep_getNumObjects(fnvg::Mem m, fnvg::gaddr self) {
    return (int32_t)m.u32(self + 0xa4) - 1;
}

// @fnv 0x00cf2fb0  hkpConstraintInstance::isConstrainedToWorld() const -> hkBool (as uint8_t).
// m_entities@0x14: [1]@0x18, [0]@0x14; m_world@+0x8 of entity[0]; m_fixedRigidBody@+0x24 of world.
// true if m_entities[1]==0, OR (m_entities[0]->m_world && m_entities[1]==m_world->m_fixedRigidBody).
uint8_t hkpConstraintInstance_isConstrainedToWorld(fnvg::Mem m, fnvg::gaddr self) {
    fnvg::gaddr e1 = m.u32(self + 0x18);
    if (e1 == 0) return 1;
    fnvg::gaddr e0 = m.u32(self + 0x14);
    fnvg::gaddr world = m.u32(e0 + 0x8);
    if (world == 0) return 0;
    return (e1 == m.u32(world + 0x24)) ? 1 : 0;
}

// @fnv 0x00e467d0 ptrs=0x2c ints=0x30  hkpDisableEntityCollisionFilter::IsCollisionEnabled(const hkpCollidable& kA, const hkpCollidable& kB) const -> hkBool.
// (hint: decomp puts m_disabledEntities@0x34 but the exe uses data ptr @0x2c + size @0x30 with a vtable at 0x30-ish; lifted listing is ground truth.)
// m_disabledEntities: data ptr @0x2c, logical size @0x30 (signed). Each entity's m_kCollidable is entity+0x10.
// false if any disabled entity's collidable == kA or kB; else true.
uint8_t hkpDisableEntityCollisionFilter_IsCollisionEnabled(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr kA, fnvg::gaddr kB) {
    int32_t size = (int32_t)m.u32(self + 0x30);
    if (size <= 0) return 1;
    fnvg::gaddr arr = m.u32(self + 0x2c);
    for (int32_t i = 0; i < size; ++i) {
        fnvg::gaddr collidable = m.u32(arr + (uint32_t)i * 4u) + 0x10u;
        if (collidable == kA || collidable == kB) return 0;
    }
    return 1;
}

// @fnv 0x00d22440  hkpCapsuleShape::GetCentre(hkVector4& centreOut) const. SSE, per-lane single float.
// centreOut[i] = kHalf * (m_vertexB[i] + m_vertexA[i]); vertexA@0x20, vertexB@0x30; kHalf=0.5 @0x1016248 (.rdata).
void hkpCapsuleShape_GetCentre(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr centreOut) {
    const float kHalf = m.f32(0x1016248u);
    for (uint32_t i = 0; i < 4u; ++i) {
        const float a = m.f32(self + 0x20u + i * 4u);     // m_vertexA[i]
        const float b = m.f32(self + 0x30u + i * 4u);     // m_vertexB[i]
        const float sum = b + a;                          // addps xmm0(B), xmm1(A)
        m.st<float>(centreOut + i * 4u, kHalf * sum);     // mulps kHalf, sum
    }
}

// @fnv 0x00cd4cc0  hkMatrix3::SetDiagonalElements(const hkVector4& r). SSE. Builds the skew-symmetric (cross)
// matrix from r. Negations are subss (C1 - x), NOT a sign-flip. Columns: m_kColumn0@0x0, 1@0x10, 2@0x20.
// Constants from .rdata: C0=f32(0x1011d78) (the zero/diagonal), C1=f32(0x10c4990) (the subtract-from value).
void hkMatrix3_SetDiagonalElements(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr r) {
    const float C0 = m.f32(0x1011d78u);
    const float C1 = m.f32(0x10c4990u);
    const float v0 = m.f32(r + 0x0u), v1 = m.f32(r + 0x4u), v2 = m.f32(r + 0x8u);
    // col0 = {C0, v2, C1-v1, C0}
    m.st<float>(self + 0x00u, C0);  m.st<float>(self + 0x04u, v2);
    m.st<float>(self + 0x08u, C1 - v1);  m.st<float>(self + 0x0cu, C0);
    // col1 = {C1-v2, C0, v0, C0}
    m.st<float>(self + 0x10u, C1 - v2);  m.st<float>(self + 0x14u, C0);
    m.st<float>(self + 0x18u, v0);  m.st<float>(self + 0x1cu, C0);
    // col2 = {v1, C1-v0, C0, C0}
    m.st<float>(self + 0x20u, v1);  m.st<float>(self + 0x24u, C1 - v0);
    m.st<float>(self + 0x28u, C0);  m.st<float>(self + 0x2cu, C0);
}

// @fnv 0x00cd4ba0  hkMatrix3::_setTranspose(const hkMatrix3& s) — transpose s into this (3x3 in 3 columns of
// 4 floats @0x0/0x10/0x20; w-lanes @+0xc zeroed). x87 fld/fstp copies mirrored as rf((double)f32) (NaN-faithful).
// Lifted order: diagonal, then w=0, then the off-diagonal swaps. this and param are distinct regions.
void hkMatrix3__setTranspose(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr s) {
    m.st<float>(self + 0x00u, fnvg::rf((double)m.f32(s + 0x00u)));   // (0,0)
    m.st<float>(self + 0x14u, fnvg::rf((double)m.f32(s + 0x14u)));   // (1,1)
    m.st<float>(self + 0x28u, fnvg::rf((double)m.f32(s + 0x28u)));   // (2,2)
    m.st<float>(self + 0x0cu, 0.0f);  m.st<float>(self + 0x1cu, 0.0f);  m.st<float>(self + 0x2cu, 0.0f);
    m.st<float>(self + 0x04u, fnvg::rf((double)m.f32(s + 0x10u)));   // (1,0)<-(0,1)
    m.st<float>(self + 0x10u, fnvg::rf((double)m.f32(s + 0x04u)));   // (0,1)<-(1,0)
    m.st<float>(self + 0x08u, fnvg::rf((double)m.f32(s + 0x20u)));   // (2,0)<-(0,2)
    m.st<float>(self + 0x20u, fnvg::rf((double)m.f32(s + 0x08u)));   // (0,2)<-(2,0)
    m.st<float>(self + 0x18u, fnvg::rf((double)m.f32(s + 0x24u)));   // (2,1)<-(1,2)
    m.st<float>(self + 0x24u, fnvg::rf((double)m.f32(s + 0x18u)));   // (1,2)<-(2,1)
}

// @fnv 0x00cb2e70  hkRotation::IsOrthonormal(float epsilon) const -> hkBool (uint8_t).
// Each column: lengthSquared3 (SSE: square lanes, add as sq2+(sq1+sq0)); then x87 (colNorm-1.0) in double,
// rounded to float, |.|, and fail if > epsilon (NaN/equal/less -> continue). Then (col0 x col1) must match
// col2 within epsilon on all 3 components (SSE cross via shuffles, |.| via sign-mask, cmple all three).
static inline bool orthonormal_col_ok(fnvg::Mem m, fnvg::gaddr col, float eps) {
    const float c0 = m.f32(col + 0u), c1 = m.f32(col + 4u), c2 = m.f32(col + 8u);
    const float sq0 = c0 * c0, sq1 = c1 * c1, sq2 = c2 * c2;
    const float colNorm = sq2 + (sq1 + sq0);                 // addss order: (sq1+sq0), then +sq2
    const float diff = (float)((double)colNorm - 1.0);       // x87: colNorm-1 in double, round to float
    const float adiff = __builtin_fabsf(diff);
    return !(adiff > eps);                                   // continue unless adiff > eps (NaN -> continue)
}
uint8_t hkRotation_IsOrthonormal(fnvg::Mem m, fnvg::gaddr self, float epsilon) {
    if (!orthonormal_col_ok(m, self + 0x00u, epsilon)) return 0;
    if (!orthonormal_col_ok(m, self + 0x10u, epsilon)) return 0;
    if (!orthonormal_col_ok(m, self + 0x20u, epsilon)) return 0;
    const float a0 = m.f32(self + 0x00u), a1 = m.f32(self + 0x04u), a2 = m.f32(self + 0x08u);  // col0
    const float b0 = m.f32(self + 0x10u), b1 = m.f32(self + 0x14u), b2 = m.f32(self + 0x18u);  // col1
    const float x0 = m.f32(self + 0x20u), x1 = m.f32(self + 0x24u), x2 = m.f32(self + 0x28u);  // col2
    const float cross0 = b2 * a1 - b1 * a2;                  // (col0 x col1), exe operand order
    const float cross1 = b0 * a2 - b2 * a0;
    const float cross2 = b1 * a0 - b0 * a1;
    const float d0 = __builtin_fabsf(cross0 - x0);
    const float d1 = __builtin_fabsf(cross1 - x1);
    const float d2 = __builtin_fabsf(cross2 - x2);
    return (d0 <= epsilon && d1 <= epsilon && d2 <= epsilon) ? 1 : 0;
}

// @fnv 0x00a39180  NiQuatTransform::IsInvalid() const -> hkBool (uint8_t). (decomp body empty; from the listing.)
// Returns 1 iff fields at self+0x1c, +0x10, +0x0 all EQUAL the double sentinel at 0x10241b0 (.rdata). Each is a
// float loaded to x87-double and fucom'd against the double const; not-equal or NaN (unordered) -> return 0.
uint8_t NiQuatTransform_IsInvalid(fnvg::Mem m, fnvg::gaddr self) {
    const double k = m.f64(0x10241b0u);
    if (!((double)m.f32(self + 0x1cu) == k)) return 0;
    if (!((double)m.f32(self + 0x10u) == k)) return 0;
    if (!((double)m.f32(self + 0x00u) == k)) return 0;
    return 1;
}

// @fnv 0x00e43c00  hkpVehicleDefaultTransmission_calcIsReversing(ObjA* pkA, ObjB* pkB) __stdcall -> hkBool.
// Free function (no `this`): false if pkA->m_bEnableState (byte @0xb0) == 0, OR pkB->m_cLevel (signed byte @0xe)
// > 0; else true. (If the harness expects a self slot for free fns, tell me and I'll add it.)
uint8_t hkpVehicleDefaultTransmission_calcIsReversing(fnvg::Mem m, fnvg::gaddr pkA, fnvg::gaddr pkB) {
    if (m.u8(pkA + 0xb0u) == 0) return 0;
    if ((int8_t)m.u8(pkB + 0xeu) > 0) return 0;
    return 1;
}

// @fnv 0x00d11470  hkp3AxisSweep::areAabbsOverlapping(int* bhA, int* bhB) -> bool (in al, NOT hidden ptr).
// entries base @self+0xa0; eA = base + (*bhA)*16, eB = base + (*bhB)*16. 16-bit wrapping overlap test on the
// min/max words, then a 32-bit confirm; any "negative" (high bit) result means no overlap -> false.
uint8_t hkp3AxisSweep_areAabbsOverlapping(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr bhA, fnvg::gaddr bhB) {
    const fnvg::gaddr base = m.u32(self + 0xa0u);
    const fnvg::gaddr eA = base + m.u32(bhA) * 16u;   // *bhA = index A
    const fnvg::gaddr eB = base + m.u32(bhB) * 16u;   // *bhB = index B
    const uint16_t s0 = (uint16_t)(m.u16(eB + 0xau) - m.u16(eA + 0x8u));
    const uint16_t s1 = (uint16_t)(m.u16(eA + 0xau) - m.u16(eB + 0x8u));
    const uint16_t s2 = (uint16_t)(m.u16(eB + 0x4u) - m.u16(eA + 0x0u));
    const uint16_t s3 = (uint16_t)(m.u16(eA + 0x4u) - m.u16(eB + 0x0u));
    if ((uint16_t)(s0 | s1 | s2 | s3) & 0x8000u) return 0;
    const uint32_t d0 = m.u32(eB + 0x4u) - m.u32(eA + 0x0u);
    const uint32_t d1 = m.u32(eA + 0x4u) - m.u32(eB + 0x0u);
    if ((d0 | d1) & 0x80008000u) return 0;
    return 1;
}

// @fnv 0x00a6de50  NiQuaternion::GetAngleAxis(float* angle, NiPoint3* axis). x87 double intermediates.
// fields W@0x0, X@0x4, Y@0x8, Z@0xc. len = sqrt(Y^2+X^2+Z^2) (exe add order (Y^2+X^2)+Z^2). If len < epsilon
// (f32@0x109c9c0): angle=0, axis=0. Else halfAngle = (w>f64@0x101a6b0 ? (w<1 ? acos(w):0) : f32@0x109c9c4);
// *angle = 2*halfAngle; invLen = 1/len; axis = X*invLen, invLen*Y, invLen*Z. sqrt/acos are host libm (double).
void NiQuaternion_GetAngleAxis(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr angle, fnvg::gaddr axis) {
    const float X = m.f32(self + 0x4u), Y = m.f32(self + 0x8u), Z = m.f32(self + 0xcu);
    const float fSquaredLength = (float)(((double)Y * Y + (double)X * X) + (double)Z * Z);
    const float length = (float)__builtin_sqrt((double)fSquaredLength);   // call 0xec6040 (double sqrt)
    if (m.f32(0x109c9c0u) > length) {                                     // epsilon > length (NaN len -> else)
        m.st<float>(angle, 0.0f);
        m.st<float>(axis + 0x0u, 0.0f);
        m.st<float>(axis + 0x4u, 0.0f);
        m.st<float>(axis + 0x8u, 0.0f);
        return;
    }
    const float w = m.f32(self + 0x0u);
    float fHalfAngle;
    if (w > m.f64(0x101a6b0u)) {
        fHalfAngle = (1.0f > w) ? (float)__builtin_acos((double)w) : 0.0f; // call 0xeca1d0 (double acos)
    } else {
        fHalfAngle = m.f32(0x109c9c4u);
    }
    m.st<float>(angle, (float)((double)fHalfAngle + (double)fHalfAngle));
    const float invLength = (float)(1.0 / (double)length);                // fdivrp: 1.0 / length
    m.st<float>(axis + 0x0u, (float)((double)X * (double)invLength));      // exe: X * invLength
    m.st<float>(axis + 0x4u, (float)((double)invLength * (double)Y));      // exe: invLength * Y
    m.st<float>(axis + 0x8u, (float)((double)invLength * (double)Z));      // exe: invLength * Z
}

// @fnv 0x00cebe80  hkpInertiaTensorComputer_shiftInertiaToCom(hkVector4* pThis, float fScale, float* pMatrix)
// __cdecl (no self). pThis: x@0x0,y@0x4,z@0x8. x87 double intermediates, round once per store. Diagonals
// [0]/[5]/[10] -= (sum)*fScale with the exe's sum order (z²+y², z²+x², y²+x²); off-diagonals round once and
// store to the two symmetric slots. Operand orders match the listing exactly.
void hkpInertiaTensorComputer_shiftInertiaToCom(fnvg::Mem m, fnvg::gaddr pThis, float fScale, fnvg::gaddr pMatrix) {
    const double x = (double)m.f32(pThis + 0x0u);
    const double y = (double)m.f32(pThis + 0x4u);
    const double z = (double)m.f32(pThis + 0x8u);
    const double fs = (double)fScale;
    m.st<float>(pMatrix + 0x00u, (float)((double)m.f32(pMatrix + 0x00u) - (z * z + y * y) * fs));  // [0]
    m.st<float>(pMatrix + 0x14u, (float)((double)m.f32(pMatrix + 0x14u) - (z * z + x * x) * fs));  // [5]
    m.st<float>(pMatrix + 0x28u, (float)((double)m.f32(pMatrix + 0x28u) - (y * y + x * x) * fs));  // [10]
    const float m1 = (float)((x * fs) * y + (double)m.f32(pMatrix + 0x04u));  // [1]=[4]
    m.st<float>(pMatrix + 0x04u, m1);  m.st<float>(pMatrix + 0x10u, m1);
    const float m6 = (float)((fs * y) * z + (double)m.f32(pMatrix + 0x18u));  // [6]=[9]
    m.st<float>(pMatrix + 0x18u, m6);  m.st<float>(pMatrix + 0x24u, m6);
    const float m8 = (float)((fs * z) * x + (double)m.f32(pMatrix + 0x20u));  // [8]=[2]
    m.st<float>(pMatrix + 0x20u, m8);  m.st<float>(pMatrix + 0x08u, m8);
}

}  // namespace fnvg::hand
