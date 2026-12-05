// NiTransform ported from include/NiTransform.h, nitransform.cpp, console/nimatrix3.inl and console/nitransform.inl.
#pragma once

#include "NiMatrix3.h"

namespace fnv {

class NiTransform
{
public:
    NiMatrix3 m_Rotate;
    NiPoint3 m_Translate;
    float m_fScale;

    void MakeIdentity();                                // 0x00a86bf0 (decomp: ResetToIdentity)
    NiTransform operator*(const NiTransform& t) const;  // 0x0062c250
    void Invert(NiTransform& out) const;                // 0x004b4880 (decomp: CalculateInverse)
    bool operator!=(const NiTransform& t) const;        // 0x00a86c30 (decomp: TransformNotEqual, __fastcall)
    bool operator==(const NiTransform& t) const { return !(*this != t); }

    void LoadBinary(NiBinaryStream& s);
    void SaveBinary(NiBinaryStream& s);
};

static_assert(sizeof(NiTransform) == 52, "no pointers: same layout on ILP32 and LP64");

}  // namespace fnv
