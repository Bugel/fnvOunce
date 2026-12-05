// NiPlane ported from include/NiPlane.h. pdb: class NiPlane, size 0x10, floats only.
// Layout: m_kNormal (NiPoint3) at 0x00 (the decomp mis-types this as `float m_kNormal`),
// m_fConstant (float) at 0x0c. Identical under ILP32 and LP64.
#ifndef FNV_NIPLANE_H
#define FNV_NIPLANE_H

#include "NiPoint3.h"

namespace fnv {

class NiPlane
{
public:
    NiPoint3 m_kNormal;    // 0x00
    float    m_fConstant;  // 0x0c

    NiPlane() = default;
    constexpr NiPlane(const NiPoint3& kNormal, float fConstant)
        : m_kNormal(kNormal), m_fConstant(fConstant) {}

    // Signed distance from the plane to a point: normal . p - constant  (globalfunc.cpp:1037).
    float Distance(const NiPoint3& kPoint) const { return (float)((double)(m_kNormal.Dot(kPoint)) - (double)(m_fConstant)); }
};

static_assert(sizeof(NiPlane) == 0x10, "NiPlane is NiPoint3 + float on every target");

}  // namespace fnv

#endif  // FNV_NIPLANE_H
