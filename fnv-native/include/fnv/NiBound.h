// NiBound ported from include/NiBound.h and the units that define its bodies (nibound.inl,
// globalfunc.cpp, bgsprimitive.cpp, bsorderednode.cpp). pdb: class NiBound, size 0x10, 3 members.
// Layout: m_kCenter (NiPoint3) at 0x00, m_fRadius (float) at 0x0c. Floats only, so the layout is
// identical under ILP32 and LP64. The decomp unions the radius as
// m_fRadius / m_fBoundRadius / m_iRadius / radiusBits; the int views are bit views of the same
// float, exposed as accessors rather than a second member.
#ifndef FNV_NIBOUND_H
#define FNV_NIBOUND_H

#include "NiPoint3.h"

namespace fnv {

class NiPlane;
class NiTransform;

class NiBound
{
public:
    NiPoint3 m_kCenter;   // 0x00
    float    m_fRadius;   // 0x0c

    NiBound() = default;
    constexpr NiBound(const NiPoint3& kCenter, float fRadius)
        : m_kCenter(kCenter), m_fRadius(fRadius) {}

    const NiPoint3& GetCenter() const { return m_kCenter; }
    float           GetRadius() const { return m_fRadius; }

    // Radius bit-view alias (decomp's m_iRadius / radiusBits): same storage as m_fRadius.
    int RadiusBits() const { int i; __builtin_memcpy(&i, &m_fRadius, sizeof i); return i; }

    void SetCenterAndRadius(const NiPoint3& kCenter, float fRadius);   // 0x004a51d0
    void SetRadius(float fRadius);                                     // 0x0063f790
    NiBound& operator=(const NiBound& kBound);                         // 0x004a5250

    void Update(const NiBound& kBound, const NiTransform& kTransform); // 0x00a7fdd0
    int  WhichSide(const NiPlane& kPlane) const;                       // 0x004b6100

    bool operator==(const NiBound& kBound) const   // decomp inline, unannotated (bsorderednode.cpp:70)
    { return m_kCenter == kBound.m_kCenter && m_fRadius == kBound.m_fRadius; }
    bool operator!=(const NiBound& kBound) const { return !(*this == kBound); }
    bool IsDifferent(const NiBound& kBound) const;  // @fnv 0x00a926b0 — defined in src/NiBound.cpp

    // NiBound::Merge 0x00a7f3f0 deferred: needs kSphereEpsilon, undefined in the decomp (exe data).
};

static_assert(sizeof(NiBound) == 0x10, "NiBound is NiPoint3 + float on every target");

}  // namespace fnv

#endif  // FNV_NIBOUND_H
