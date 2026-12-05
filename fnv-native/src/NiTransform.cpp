#include "fnv/NiTransform.h"

#include "fnv/NiBinaryStream.h"

namespace fnv {

// 0x00a86bf0
void NiTransform::MakeIdentity()
{
    m_Rotate.MakeIdentity();
    m_Translate = NiPoint3::ZERO;
    m_fScale = 1.0f;
}

// 0x0062c250
NiTransform NiTransform::operator*(const NiTransform& t) const
{
    NiTransform r;
    r.m_fScale = (float)((double)(m_fScale) * (double)(t.m_fScale));
    r.m_Rotate = m_Rotate * t.m_Rotate;
    r.m_Translate = m_Translate + m_fScale * (m_Rotate * t.m_Translate);
    return r;
}

// 0x004b4880
void NiTransform::Invert(NiTransform& out) const
{
    out.m_Rotate = m_Rotate.Transpose();
    out.m_fScale = (float)((double)(1.0f) / (double)(m_fScale));
    out.m_Translate = out.m_fScale * (out.m_Rotate * -m_Translate);
}

// 0x00a86c30
bool NiTransform::operator!=(const NiTransform& t) const
{
    return !(m_Rotate == t.m_Rotate) || m_Translate != t.m_Translate || !(m_fScale == t.m_fScale);
}

// 0x00a86c80
void NiTransform::LoadBinary(NiBinaryStream& s)
{
    m_Rotate.LoadBinary(s);
    m_Translate.LoadBinary(s);
    s.Read(&m_fScale);
}

// 0x00a86cd0
void NiTransform::SaveBinary(NiBinaryStream& s)
{
    m_Rotate.SaveBinary(s);
    m_Translate.SaveBinary(s);
    s.Write(&m_fScale);
}

}  // namespace fnv
