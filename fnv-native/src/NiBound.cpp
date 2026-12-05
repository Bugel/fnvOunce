// NiBound bodies. Layout decision in include/fnv/NiBound.h (size 0x10, floats only).
// Each definition carries its // @fnv address so tools/autoport.py can find the slot.
// All functions are pure float leaves; compute matches the decomp's SSE float semantics.
#include "fnv/NiBound.h"
#include "fnv/NiPlane.h"
#include "fnv/NiTransform.h"

namespace fnv {

// @fnv 0x004a51d0  NiBound::SetCenterAndRadius(const NiPoint3&, float) — plain stores.
void NiBound::SetCenterAndRadius(const NiPoint3& kCenter, float fRadius)
{
    m_kCenter = kCenter;
    m_fRadius = fRadius;
}

// @fnv 0x0063f790  NiBound::SetRadius(float) — plain store.
void NiBound::SetRadius(float fRadius)
{
    m_fRadius = fRadius;
}

// @fnv 0x004a5250  NiBound::operator= — delegates to SetCenterAndRadius (decomp L1).
NiBound& NiBound::operator=(const NiBound& kBound)
{
    SetCenterAndRadius(kBound.m_kCenter, kBound.m_fRadius);
    return *this;
}

// @fnv 0x00a7fdd0  NiBound::Update(const NiBound&, const NiTransform&)
//   m_kCenter = T.Translate + (T.Rotate * b.Center) * T.Scale
//   m_fRadius = b.Radius * T.Scale
// Operand order kept exactly: matrix*point, then *scale, then +translate.
void NiBound::Update(const NiBound& kBound, const NiTransform& kTransform)
{
    m_kCenter = kTransform.m_Translate
              + (kTransform.m_Rotate * kBound.m_kCenter) * kTransform.m_fScale;
    m_fRadius = (float)((double)(kBound.m_fRadius) * (double)(kTransform.m_fScale));
}

// @fnv 0x004b6100  NiBound::WhichSide(const NiPlane&)
//   d = plane.Distance(center); 2 if d <= -r, 1 if d >= r, else 0. NaN falls through to 0.
int NiBound::WhichSide(const NiPlane& kPlane) const
{
    const float d = kPlane.Distance(m_kCenter);
    const float r = m_fRadius;
    if (d <= (-(double)(r))) return 2;
    if (d >= r)  return 1;
    return 0;
}

// @fnv 0x00a926b0  NiBound::IsDifferent(const NiBound&) — true when the bounds differ (= !operator==).
// operator== itself is decomp-inline/unannotated and lives in the header. Float compare on
// x, y, z and radius: NaN differs, -0 == +0.
bool NiBound::IsDifferent(const NiBound& kBound) const
{
    return !(*this == kBound);
}

}  // namespace fnv
