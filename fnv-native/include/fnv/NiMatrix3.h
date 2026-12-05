// NiMatrix3 ported from include/NiMatrix3.h plus the bodies spread over ~15 decomp units (console/nimatrix3.cpp,
// nimatrix3.inl, tesnpc.cpp, tesobjectweap.cpp, interfacemanager.cpp, globalfunc.cpp, blk_004a0000_od.cpp, ...).
// Row-major float[3][3]; operator* (vector) is M * v with v a column.
#pragma once

#include "NiPoint3.h"

namespace fnv {

class NiBinaryStream;

class NiMatrix3
{
public:
    float m_pEntry[3][3];

    NiMatrix3() = default;
    constexpr NiMatrix3(float m00, float m01, float m02, float m10, float m11, float m12, float m20, float m21, float m22)
        : m_pEntry{{m00, m01, m02}, {m10, m11, m12}, {m20, m21, m22}}
    {
    }
    // 0x00476980: the three arguments are columns (the decomp passes them as `int`).
    NiMatrix3(const NiPoint3& col0, const NiPoint3& col1, const NiPoint3& col2)
    {
        SetCol(0, col0);
        SetCol(1, col1);
        SetCol(2, col2);
    }

    void GetRow(unsigned int r, NiPoint3& row) const { row = NiPoint3(m_pEntry[r][0], m_pEntry[r][1], m_pEntry[r][2]); }
    void SetRow(unsigned int r, float f0, float f1, float f2) { m_pEntry[r][0] = f0; m_pEntry[r][1] = f1; m_pEntry[r][2] = f2; }
    void SetRow(unsigned int r, const NiPoint3& row) { SetRow(r, row.x, row.y, row.z); }
    void GetCol(unsigned int c, NiPoint3& col) const { col = NiPoint3(m_pEntry[0][c], m_pEntry[1][c], m_pEntry[2][c]); }
    void SetCol(unsigned int c, float f0, float f1, float f2) { m_pEntry[0][c] = f0; m_pEntry[1][c] = f1; m_pEntry[2][c] = f2; }
    void SetCol(unsigned int c, const NiPoint3& col) { SetCol(c, col.x, col.y, col.z); }
    float GetEntry(unsigned int r, unsigned int c) const { return m_pEntry[r][c]; }
    void SetEntry(unsigned int r, unsigned int c, float f) { m_pEntry[r][c] = f; }

    void MakeZero();
    void MakeIdentity();
    void MakeDiagonal(float d0, float d1, float d2);
    void MakeXRotation(float fAngle);
    void MakeYRotation(float fAngle);
    void MakeZRotation(float fAngle);
    void MakeRotation(float fAngle, float x, float y, float z);
    void MakeRotation(float fAngle, const NiPoint3& axis) { MakeRotation(fAngle, axis.x, axis.y, axis.z); }

    bool operator==(const NiMatrix3& m) const;
    bool operator!=(const NiMatrix3& m) const { return !(*this == m); }
    NiMatrix3 operator*(const NiMatrix3& m) const;
    NiPoint3 operator*(const NiPoint3& v) const;
    NiMatrix3 TransposeTimes(const NiMatrix3& m) const;
    NiMatrix3 Transpose() const;
    bool Inverse(NiMatrix3& out) const;
    NiMatrix3 Inverse() const;

    void ExtractAngleAndAxis(float& fAngle, float& fX, float& fY, float& fZ) const;
    bool ToEulerAnglesXYZ(float& fX, float& fY, float& fZ) const;
    void FromEulerAnglesXYZ(float fX, float fY, float fZ);
    void FromEulerAnglesZXY(float fZ, float fX, float fY);
    void FromEulerAnglesZYX(float fZ, float fY, float fX);

    bool Tridiagonal(float* afDiag, float* afSubd);
    bool QLAlgorithm(float* afDiag, float* afSubd);
    void EigenSolveSymmetric(float* afEigenvalue, NiPoint3* akEigenvector) const;

    void Snap();  // 0x00a598a0 (decomp: ZeroSmallValues)

    static void TransformVertices(const NiMatrix3& rot, const NiPoint3& trn, unsigned int count, const NiPoint3* in,
                                  NiPoint3* out);

    void LoadBinary(NiBinaryStream& s);
    void SaveBinary(NiBinaryStream& s);  // snaps first, like the exe
    char* GetViewerString(const char* pPrefix) const;

    static const NiMatrix3 ZERO, IDENTITY;
};

static_assert(sizeof(NiMatrix3) == 36, "NiMatrix3 is nine floats on every target");

}  // namespace fnv
