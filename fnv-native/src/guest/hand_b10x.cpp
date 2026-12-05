// Guest-layout hand-port batch 10 (fork X) — triangle support vertex, box-motion projected velocity, capsule AABB.
// Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch10.md. SSE single-precision; x87 double where noted.
// -ffp-contract=off. Full 16-byte reads for every movaps-loaded vector (page-fault footprint must match the exe).
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

// Load the 4 lanes of a movaps-read vector (matches the exe's 16-byte read footprint).
static inline void ld4(fnvg::Mem m, fnvg::gaddr a, float* v) {
    v[0] = m.f32(a + 0x0u); v[1] = m.f32(a + 0x4u); v[2] = m.f32(a + 0x8u); v[3] = m.f32(a + 0xcu);
}

// @fnv 0x00d1eba0 args=r0x10:f,r0x10:f,r0x4:f,r0x4:f  hkpBoxMotion::GetProjectedPointVelocity(pos, normal, velOut, invVirtMassOut).
// __thiscall, SSE single. arm=cross(relPos=pos-com@0x60, normal); velOut=dot3(angVel@0xe0 * arm)+dot3(transVel@0xd0 * normal).
// armLocal=R^T(rows@0x10/0x20/0x30)·arm; invVirtMassOut=rf(invInertia.w@0xcc + dot3(invInertia@0xc0 * armLocal * armLocal)).
void hkpBoxMotion_GetProjectedPointVelocity(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr pos, fnvg::gaddr normal,
                                            fnvg::gaddr velOut, fnvg::gaddr invVirtMassOut) {
    float com[4], P[4], N[4];
    ld4(m, self + 0x60u, com); ld4(m, pos, P); ld4(m, normal, N);
    float r[4];
    for (int i = 0; i < 4; ++i) r[i] = P[i] - com[i];
    // arm = cross(relPos, normal) = (nzxy*ryzx) - (nyzx*rzxy)
    float arm[3];
    arm[0] = (N[2] * r[1]) - (N[1] * r[2]);
    arm[1] = (N[0] * r[2]) - (N[2] * r[0]);
    arm[2] = (N[1] * r[0]) - (N[0] * r[1]);
    float angV[4], transV[4];
    ld4(m, self + 0xe0u, angV); ld4(m, self + 0xd0u, transV);
    const float A0 = angV[0] * arm[0], A1 = angV[1] * arm[1], A2 = angV[2] * arm[2];
    const float B0 = transV[0] * N[0], B1 = transV[1] * N[1], B2 = transV[2] * N[2];
    const float dotA = A2 + (A1 + A0);
    const float dotB = B2 + (B1 + B0);
    m.st<float>(velOut, dotA + dotB);                      // movss/fld/fstp bit-move
    // armLocal = R^T * arm (rows built from self 0x10/0x20/0x30 with the exe's shuffle lane picks)
    float r1[4], r2[4], r3[4];
    ld4(m, self + 0x10u, r1); ld4(m, self + 0x20u, r2); ld4(m, self + 0x30u, r3);
    const float row0[4] = { r1[0], r2[0], r3[0], r3[1] };
    const float row1[4] = { r1[1], r2[1], r3[1], r3[3] };
    const float row2[4] = { r1[2], r2[2], r3[2], r3[3] };
    float inv[4];
    ld4(m, self + 0xc0u, inv);
    float rr[3];
    for (int i = 0; i < 3; ++i) {
        const float armL = (arm[1] * row1[i] + arm[0] * row0[i]) + arm[2] * row2[i];
        rr[i] = (inv[i] * armL) * armL;
    }
    const float dot = rr[2] + (rr[1] + rr[0]);
    m.st<float>(invVirtMassOut, rf((double)m.f32(self + 0xccu) + (double)dot));
}

// @fnv 0x00d225e0  hkpCapsuleShape::CalculateAabb(const hkTransform& localToWorld, float tolerance, hkAabb& out) const.
// __thiscall, SSE single (+one x87 round). tol = rf(m_radius@0x10 + tolerance). Transform vertexB@0x30, vertexA@0x20
// by localToWorld (obj = (v.y*col1 + v.x*col0) + (v.z*col2 + col3), cols @ltw+0/0x10/0x20/0x30). out.min = min(objA,objB)-tol,
// out.max = max(objA,objB)+tol (x86 min/max: NaN/tie -> 2nd operand objB).
void hkpCapsuleShape_CalculateAabb(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr ltw, float tolerance, fnvg::gaddr out) {
    const float tol = rf((double)m.f32(self + 0x10u) + (double)tolerance);
    float c0[4], c1[4], c2[4], c3[4];
    ld4(m, ltw + 0x00u, c0); ld4(m, ltw + 0x10u, c1); ld4(m, ltw + 0x20u, c2); ld4(m, ltw + 0x30u, c3);
    auto xform = [&](fnvg::gaddr v, float* o) {
        float vv[4];
        ld4(m, v, vv);                                     // full 16-byte vertex read
        for (int l = 0; l < 4; ++l)
            o[l] = (vv[1] * c1[l] + vv[0] * c0[l]) + (vv[2] * c2[l] + c3[l]);
    };
    float objB[4], objA[4];
    xform(self + 0x30u, objB);                             // vertexB processed first (obj @ esp+0x50)
    xform(self + 0x20u, objA);                             // vertexA (obj @ esp+0x40)
    for (int l = 0; l < 4; ++l) {
        const float mx = (objA[l] > objB[l]) ? objA[l] : objB[l];   // maxps(objA, objB)
        const float mn = (objA[l] < objB[l]) ? objA[l] : objB[l];   // minps(objA, objB)
        m.st<float>(out + 0x10u + (uint32_t)l * 4u, mx + tol);
        m.st<float>(out + 0x00u + (uint32_t)l * 4u, mn - tol);
    }
}

// @fnv 0x00d20270 args=r0x10:f,r0x10:f  hkpTriangleShape::GetSupportVertex(const hkVector4& direction, Vector4WithInt24W& out).
// __thiscall, SSE. dots = dot(direction, {A@0x20,B@0x30,C@0x40}); idx = argmax(dotA,dotB,dotC) via two x87 compares
// (NaN-aware: winner=(dotB<dotC)?dotC:dotB, idx1=(dotB<dotC)?2:1; idx=(winner<dotA)?0:idx1). out = vertex[idx];
// if dot3(direction*m_extrusion@0x50) > 0: out = vertex[idx] + m_extrusion, idx+=3. out.w@0xc = idx | 0x3f000000.
void hkpTriangleShape_GetSupportVertex(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr direction, fnvg::gaddr out) {
    float A[4], B[4], C[4], d[4];
    ld4(m, self + 0x20u, A); ld4(m, self + 0x30u, B); ld4(m, self + 0x40u, C); ld4(m, direction, d);
    const float dotA = (d[1] * A[1] + d[0] * A[0]) + d[2] * A[2];   // order: d.y*row1 + d.x*row0 + d.z*row2
    const float dotB = (d[1] * B[1] + d[0] * B[0]) + d[2] * B[2];
    const float dotC = (d[1] * C[1] + d[0] * C[0]) + d[2] * C[2];
    float winner;
    int idx1;
    if (dotB < dotC) { winner = dotC; idx1 = 2; } else { winner = dotB; idx1 = 1; }  // fcom/jp, NaN keeps dotB
    int idx = (winner < dotA) ? 0 : idx1;                           // fcompp/jp, NaN keeps idx1
    float V[4];
    ld4(m, self + 0x20u + (uint32_t)idx * 0x10u, V);                // vertex[idx] (A@0x20/B@0x30/C@0x40)
    float E[4], dd[4];
    ld4(m, self + 0x50u, E); ld4(m, direction, dd);                 // m_extrusion, direction (reloaded, matches exe)
    const float vP0 = dd[0] * E[0], vP1 = dd[1] * E[1], vP2 = dd[2] * E[2];
    const float fE = vP2 + (vP1 + vP0);
    int idxTag = idx;
    if (0.0f < fE) {                                                // fcomp 0.0 vs fE (NaN -> skip)
        for (int l = 0; l < 4; ++l) V[l] = E[l] + V[l];             // addps(m_extrusion, vertex)
        idxTag = idx + 3;
    }
    for (int l = 0; l < 4; ++l) m.st<float>(out + (uint32_t)l * 4u, V[l]);
    m.st<uint32_t>(out + 0xcu, (uint32_t)idxTag | 0x3f000000u);     // w-lane int tag (overwrites vertex lane3)
}

}  // namespace fnvg::hand
