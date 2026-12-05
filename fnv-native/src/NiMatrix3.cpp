// Bodies from the decomp, one per original function; addresses in the comments. Arithmetic is kept in the exe's
// order and precision (float vs double sub-expressions) so results match the original compiled with SSE; build with
// -ffp-contract=off (see Makefile) or the compiler fuses a*b+c into FMA on aarch64 and the low bits change.
#include "fnv/NiMatrix3.h"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "fnv/Memory.h"
#include "fnv/NiBinaryStream.h"

namespace fnv {

const NiMatrix3 NiMatrix3::ZERO (0, 0, 0, 0, 0, 0, 0, 0, 0);
const NiMatrix3 NiMatrix3::IDENTITY (1, 0, 0, 0, 1, 0, 0, 0, 1);

// 0x004a1b80-ish copies inline it; blk_004a0000_od.cpp MakeZero writes column by column (same result).
void NiMatrix3::MakeZero()
{
    SetCol(0, 0.0f, 0.0f, 0.0f);
    SetCol(1, 0.0f, 0.0f, 0.0f);
    SetCol(2, 0.0f, 0.0f, 0.0f);
}

void NiMatrix3::MakeIdentity()
{
    SetRow(0, 1.0f, 0.0f, 0.0f);
    SetRow(1, 0.0f, 1.0f, 0.0f);
    SetRow(2, 0.0f, 0.0f, 1.0f);
}

void NiMatrix3::MakeDiagonal(float d0, float d1, float d2)
{
    SetRow(0, d0, 0.0f, 0.0f);
    SetRow(1, 0.0f, d1, 0.0f);
    SetRow(2, 0.0f, 0.0f, d2);
}

// tesobjectweap.cpp
void NiMatrix3::MakeXRotation(float fAngle)
{
    float s, c;
    NiSinCos(fAngle, s, c);
    SetRow(0, 1.0f, 0.0f, 0.0f);
    SetRow(1, 0.0f, c, s);
    SetRow(2, 0.0f, (float)(-(double)(s)), c);
}

// 0x0043f850
void NiMatrix3::MakeYRotation(float fAngle)
{
    float s, c;
    NiSinCos(fAngle, s, c);
    SetRow(0, c, 0.0f, (float)(-(double)(s)));
    SetRow(1, 0.0f, 1.0f, 0.0f);
    SetRow(2, s, 0.0f, c);
}

// tesnpc.cpp (written there as nine *(float*)((char*)this + 0xNN) stores)
void NiMatrix3::MakeZRotation(float fAngle)
{
    float s, c;
    NiSinCos(fAngle, s, c);
    SetRow(0, c, s, 0.0f);
    SetRow(1, (float)(-(double)(s)), c, 0.0f);
    SetRow(2, 0.0f, 0.0f, 1.0f);
}

// 0x004168a0
void NiMatrix3::MakeRotation(float fAngle, float x, float y, float z)
{
    float s, c;
    NiSinCos(fAngle, s, c);
    float omc = (float)((double)(1.0f) - (double)(c));
    float x2 = (float)((double)(x) * (double)(x)), y2 = (float)((double)(y) * (double)(y)), z2 = (float)((double)(z) * (double)(z));
    float xy = (float)(((double)(x) * (double)(y)) * (double)(omc)), xz = (float)(((double)(x) * (double)(z)) * (double)(omc)), yz = (float)(((double)(y) * (double)(z)) * (double)(omc));
    float xs = (float)((double)(x) * (double)(s)), ys = (float)((double)(y) * (double)(s)), zs = (float)((double)(z) * (double)(s));
    m_pEntry[0][0] = (float)(((double)(x2) * (double)(omc)) + (double)(c));
    m_pEntry[0][1] = (float)((double)(xy) + (double)(zs));
    m_pEntry[0][2] = (float)((double)(xz) - (double)(ys));
    m_pEntry[1][0] = (float)((double)(xy) - (double)(zs));
    m_pEntry[1][1] = (float)(((double)(y2) * (double)(omc)) + (double)(c));
    m_pEntry[1][2] = (float)((double)(yz) + (double)(xs));
    m_pEntry[2][0] = (float)((double)(xz) + (double)(ys));
    m_pEntry[2][1] = (float)((double)(yz) - (double)(xs));
    m_pEntry[2][2] = (float)(((double)(z2) * (double)(omc)) + (double)(c));
}

// 0x004d9ae0
bool NiMatrix3::operator==(const NiMatrix3& m) const
{
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++)
            if (!(m_pEntry[r][c] == m.m_pEntry[r][c]))
                return false;
    return true;
}

// 0x0043f8d0
NiMatrix3 NiMatrix3::operator*(const NiMatrix3& m) const
{
    NiMatrix3 out;
    for (int c = 0; c < 3; c++)
        for (int r = 0; r < 3; r++)
            out.m_pEntry[r][c] = (float)((((double)(m_pEntry[r][0]) * (double)(m.m_pEntry[0][c])) + ((double)(m_pEntry[r][1]) * (double)(m.m_pEntry[1][c]))) + ((double)(m_pEntry[r][2]) * (double)(m.m_pEntry[2][c])));
    return out;
}

// 0x004b4500
NiPoint3 NiMatrix3::operator*(const NiPoint3& v) const
{
    return NiPoint3((float)((((double)(m_pEntry[0][0]) * (double)(v.x)) + ((double)(m_pEntry[0][1]) * (double)(v.y))) + ((double)(m_pEntry[0][2]) * (double)(v.z))),
                    (float)((((double)(m_pEntry[1][0]) * (double)(v.x)) + ((double)(m_pEntry[1][1]) * (double)(v.y))) + ((double)(m_pEntry[1][2]) * (double)(v.z))),
                    (float)((((double)(m_pEntry[2][0]) * (double)(v.x)) + ((double)(m_pEntry[2][1]) * (double)(v.y))) + ((double)(m_pEntry[2][2]) * (double)(v.z))));
}

// 0x00a588a0: this^T * m
NiMatrix3 NiMatrix3::TransposeTimes(const NiMatrix3& m) const
{
    NiMatrix3 out;
    for (int c = 0; c < 3; c++)
        for (int r = 0; r < 3; r++)
            out.m_pEntry[r][c] = (float)((((double)(m_pEntry[0][r]) * (double)(m.m_pEntry[0][c])) + ((double)(m_pEntry[1][r]) * (double)(m.m_pEntry[1][c]))) + ((double)(m_pEntry[2][r]) * (double)(m.m_pEntry[2][c])));
    return out;
}

// 0x004768c0: rows become columns through the column constructor.
NiMatrix3 NiMatrix3::Transpose() const
{
    NiPoint3 r0, r1, r2;
    GetRow(0, r0);
    GetRow(1, r1);
    GetRow(2, r2);
    return NiMatrix3(r0, r1, r2);
}

// 0x004b46a0
bool NiMatrix3::Inverse(NiMatrix3& out) const
{
    const float (&m)[3][3] = m_pEntry;
    out.m_pEntry[0][0] = (float)(((double)(m[1][1]) * (double)(m[2][2])) - ((double)(m[1][2]) * (double)(m[2][1])));
    out.m_pEntry[0][1] = (float)(((double)(m[0][2]) * (double)(m[2][1])) - ((double)(m[0][1]) * (double)(m[2][2])));
    out.m_pEntry[0][2] = (float)(((double)(m[0][1]) * (double)(m[1][2])) - ((double)(m[0][2]) * (double)(m[1][1])));
    out.m_pEntry[1][0] = (float)(((double)(m[1][2]) * (double)(m[2][0])) - ((double)(m[1][0]) * (double)(m[2][2])));
    out.m_pEntry[1][1] = (float)(((double)(m[0][0]) * (double)(m[2][2])) - ((double)(m[0][2]) * (double)(m[2][0])));
    out.m_pEntry[1][2] = (float)(((double)(m[0][2]) * (double)(m[1][0])) - ((double)(m[0][0]) * (double)(m[1][2])));
    out.m_pEntry[2][0] = (float)(((double)(m[1][0]) * (double)(m[2][1])) - ((double)(m[1][1]) * (double)(m[2][0])));
    out.m_pEntry[2][1] = (float)(((double)(m[0][1]) * (double)(m[2][0])) - ((double)(m[0][0]) * (double)(m[2][1])));
    out.m_pEntry[2][2] = (float)(((double)(m[0][0]) * (double)(m[1][1])) - ((double)(m[0][1]) * (double)(m[1][0])));
    float fDet = (float)((((double)(m[0][0]) * (double)(out.m_pEntry[0][0])) + ((double)(m[0][1]) * (double)(out.m_pEntry[1][0]))) + ((double)(m[0][2]) * (double)(out.m_pEntry[2][0])));
    if (NiAbs(fDet) <= NI_EPSILON_D)
        return false;
    float fInv = (float)((double)(1.0f) / (double)(fDet));
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++)
            [&]() -> float& { const double r_ = (double)(fInv); float& l_ = out.m_pEntry[r][c]; l_ = (float)((double)l_ * r_); return l_; }();
    return true;
}

NiMatrix3 NiMatrix3::Inverse() const
{
    NiMatrix3 out;
    if (!Inverse(out))
        out.MakeZero();
    return out;
}

// 0x00a58550 (decomp: FUN_00a58550_cls::GetAxisAngle on a struct of nine unkNN floats)
void NiMatrix3::ExtractAngleAndAxis(float& fAngle, float& fX, float& fY, float& fZ) const
{
    const float (&m)[3][3] = m_pEntry;
    float fTrace = (float)(((double)(m[0][0]) + (double)(m[1][1])) + (double)(m[2][2]));
    float fCos = (fTrace - 1.0) * 0.5;
    fAngle = NiACos(fCos);

    fX = (float)((double)(m[1][2]) - (double)(m[2][1]));
    fY = (float)((double)(m[2][0]) - (double)(m[0][2]));
    fZ = (float)((double)(m[0][1]) - (double)(m[1][0]));

    float fLen = NiSqrt((float)((((double)(fX) * (double)(fX)) + ((double)(fY) * (double)(fY))) + ((double)(fZ) * (double)(fZ))));
    if (fLen > 1e-6f)
    {
        float fInv = (float)((double)(1.0f) / (double)(fLen));
        fX = (float)((double)(fX) * (double)(fInv));
        fY = (float)((double)(fY) * (double)(fInv));
        fZ = (float)((double)(fZ) * (double)(fInv));
        return;
    }

    if (fAngle > 1.0f)
    {
        fX = NiSqrt((m[0][0] + 1.0) * 0.5);
        fY = NiSqrt((m[1][1] + 1.0) * 0.5);
        fZ = NiSqrt((m[2][2] + 1.0) * 0.5);

        // Try the sign combinations until M * axis == axis (180-degree rotation).
        auto residual = [&]() {
            float t1 = (float)(((((double)(fX) * (double)(m[0][0])) + ((double)(m[0][1]) * (double)(fY))) + ((double)(m[0][2]) * (double)(fZ))) - (double)(fX));
            float t2 = (float)(((((double)(m[1][0]) * (double)(fX)) + ((double)(m[1][1]) * (double)(fY))) + ((double)(m[1][2]) * (double)(fZ))) - (double)(fY));
            float t3 = (float)(((((double)(m[2][0]) * (double)(fX)) + ((double)(m[2][1]) * (double)(fY))) + ((double)(m[2][2]) * (double)(fZ))) - (double)(fZ));
            return (float)((((double)(t1) * (double)(t1)) + ((double)(t2) * (double)(t2))) + ((double)(t3) * (double)(t3)));
        };
        if (residual() < 1e-6f)
            return;
        fZ = (float)(-(double)(fZ));
        if (residual() < 1e-6f)
            return;
        fY = (float)(-(double)(fY));
        (void)residual();  // the exe computes and tests it, then returns either way
    }
    else
    {
        fX = 1.0f;
        fY = 0.0f;
        fZ = 0.0f;
    }
}

// 0x00a592c0
bool NiMatrix3::ToEulerAnglesXYZ(float& rfX, float& rfY, float& rfZ) const
{
    rfY = (float)(-(double)(NiASin(m_pEntry[0][2])));
    if (rfY < NI_HALF_PI)
    {
        if (rfY > (-(double)(NI_HALF_PI)))
        {
            rfX = (float)(-(double)(NiFastATan2((float)(-(double)(m_pEntry[1][2])), m_pEntry[2][2])));
            rfZ = (float)(-(double)(NiFastATan2((float)(-(double)(m_pEntry[0][1])), m_pEntry[0][0])));
            return true;
        }
        float fRmY = NiFastATan2(m_pEntry[1][0], m_pEntry[1][1]);
        rfZ = 0.0f;
        rfX = (float)((double)(fRmY) - (double)(rfZ));
        return false;
    }
    float fRpY = NiFastATan2(m_pEntry[1][0], m_pEntry[1][1]);
    rfZ = 0.0f;
    rfX = (float)((double)(rfZ) - (double)(fRpY));
    return false;
}

// 0x00a59540: X * (Y * Z). The decomp builds the factors in a float[4][9] scratch buffer reinterpreted as Mat3.
void NiMatrix3::FromEulerAnglesXYZ(float fX, float fY, float fZ)
{
    NiMatrix3 kX, kY, kZ;
    kX.MakeXRotation(fX);
    kY.MakeYRotation(fY);
    kZ.MakeZRotation(fZ);
    *this = kX * (kY * kZ);
}

// 0x00a59660: Z * (X * Y)
void NiMatrix3::FromEulerAnglesZXY(float fZ, float fX, float fY)
{
    NiMatrix3 kX, kY, kZ;
    kX.MakeXRotation(fX);
    kY.MakeYRotation(fY);
    kZ.MakeZRotation(fZ);
    *this = kZ * (kX * kY);
}

// 0x00a59780: Z * (Y * X)
void NiMatrix3::FromEulerAnglesZYX(float fZ, float fY, float fX)
{
    NiMatrix3 kX, kY, kZ;
    kX.MakeXRotation(fX);
    kY.MakeYRotation(fY);
    kZ.MakeZRotation(fZ);
    *this = kZ * (kY * kX);
}

// 0x00a58990: Householder reduction of a symmetric matrix; leaves the rotation in *this.
bool NiMatrix3::Tridiagonal(float* afDiag, float* afSubd)
{
    float m01 = m_pEntry[0][1], m02 = m_pEntry[0][2], m11 = m_pEntry[1][1], m12 = m_pEntry[1][2], m22 = m_pEntry[2][2];
    afDiag[0] = m_pEntry[0][0];
    if (std::fabs(static_cast<double>(m02)) >= 1e-08f)
    {
        afSubd[0] = static_cast<float>(std::sqrt(static_cast<double>((float)(((double)(m02) * (double)(m02)) + ((double)(m01) * (double)(m01))))));
        float fInv = (float)((double)(1.0f) / (double)(afSubd[0]));
        m01 = (float)((double)(m01) * (double)(fInv));
        m02 = (float)((double)(m02) * (double)(fInv));
        float fTmp = (float)((((double)(2.0f) * (double)(m01)) * (double)(m12)) + ((double)(m02) * ((double)(m22) - (double)(m11))));
        afDiag[1] = (float)((double)(m11) + ((double)(m02) * (double)(fTmp)));
        afDiag[2] = (float)((double)(m22) - ((double)(m02) * (double)(fTmp)));
        afSubd[1] = (float)((double)(m12) - ((double)(m01) * (double)(fTmp)));
        SetRow(0, 1.0f, 0.0f, 0.0f);
        SetRow(1, 0.0f, m01, m02);
        SetRow(2, 0.0f, m02, (float)(-(double)(m01)));
        return true;
    }
    afDiag[1] = m11;
    afDiag[2] = m22;
    afSubd[0] = m01;
    afSubd[1] = m12;
    MakeIdentity();
    return false;
}

static inline float Fabs(float f) { return static_cast<float>(std::fabs(static_cast<double>(f))); }
static inline float SqrtD(double d) { return static_cast<float>(std::sqrt(d)); }

// 0x00a58b00: implicit-shift QL on the 3x3 tridiagonal form, at most 32 sweeps.
bool NiMatrix3::QLAlgorithm(float* afDiag, float* afSubd)
{
    float (&m)[3][3] = m_pEntry;
    float scratch, sine, cosine, sum, difference, discriminant, low, high;
    for (int iteration = 0; iteration < 32; ++iteration)
    {
        sum = (float)((double)(Fabs(afDiag[0])) + (double)(Fabs(afDiag[1])));
        if (((double)(Fabs(afSubd[0])) + (double)(sum)) == sum)
        {
            afSubd[0] = 0.0f;
            sum = (float)((double)(Fabs(afDiag[1])) + (double)(Fabs(afDiag[2])));
            if (((double)(Fabs(afSubd[1])) + (double)(sum)) == sum)
            {
                afSubd[1] = 0.0f;
                return true;
            }
            sum = (float)((double)(afDiag[2]) + (double)(afDiag[1]));
            difference = (float)((double)(afDiag[1]) - (double)(afDiag[2]));
            discriminant = SqrtD(static_cast<float>(4.0 * (double)(afSubd[1]) * (double)(afSubd[1]) + (double)(difference) * (double)(difference)));
            low = static_cast<float>(0.5 * ((double)(sum) - (double)(discriminant)));
            high = static_cast<float>(0.5 * ((double)(sum) + (double)(discriminant)));
            if (difference >= 0.0f)
            {
                cosine = afSubd[1];
                sine = (float)((double)(afDiag[1]) - (double)(low));
            }
            else
            {
                cosine = (float)((double)(afDiag[2]) - (double)(low));
                sine = afSubd[1];
            }
            scratch = (float)((double)(1.0f) / (double)(SqrtD(static_cast<float>((float)(((double)(cosine) * (double)(cosine)) + ((double)(sine) * (double)(sine)))))));
            cosine = (float)((double)(cosine) * (double)(scratch));
            sine = (float)((double)(sine) * (double)(scratch));
            for (int r = 0; r < 3; ++r)
            {
                scratch = m[r][2];
                m[r][2] = (float)(((double)(sine) * (double)(m[r][1])) + ((double)(cosine) * (double)(scratch)));
                m[r][1] = (float)(((double)(cosine) * (double)(m[r][1])) - ((double)(sine) * (double)(scratch)));
            }
            afDiag[1] = low;
            afDiag[2] = high;
            afSubd[1] = 0.0f;
            return true;
        }
        sum = (float)((double)(Fabs(afDiag[1])) + (double)(Fabs(afDiag[2])));
        if (((double)(Fabs(afSubd[1])) + (double)(sum)) == sum)
        {
            afSubd[1] = 0.0f;
            sum = (float)((double)(Fabs(afDiag[0])) + (double)(Fabs(afDiag[1])));
            if (((double)(Fabs(afSubd[0])) + (double)(sum)) == sum)
            {
                afSubd[0] = 0.0f;
                return true;
            }
            sum = (float)((double)(afDiag[0]) + (double)(afDiag[1]));
            difference = (float)((double)(afDiag[0]) - (double)(afDiag[1]));
            discriminant = SqrtD(static_cast<float>(4.0 * (double)(afSubd[0]) * (double)(afSubd[0]) + (double)(difference) * (double)(difference)));
            low = static_cast<float>(0.5 * ((double)(sum) - (double)(discriminant)));
            high = static_cast<float>(0.5 * ((double)(sum) + (double)(discriminant)));
            if (difference >= 0.0f)
            {
                cosine = afSubd[0];
                sine = (float)((double)(afDiag[0]) - (double)(low));
            }
            else
            {
                cosine = (float)((double)(afDiag[1]) - (double)(low));
                sine = afSubd[0];
            }
            scratch = (float)((double)(1.0f) / (double)(SqrtD(static_cast<float>((float)(((double)(cosine) * (double)(cosine)) + ((double)(sine) * (double)(sine)))))));
            cosine = (float)((double)(cosine) * (double)(scratch));
            sine = (float)((double)(sine) * (double)(scratch));
            for (int r = 0; r < 3; ++r)
            {
                scratch = m[r][1];
                m[r][1] = (float)(((double)(sine) * (double)(m[r][0])) + ((double)(cosine) * (double)(scratch)));
                m[r][0] = (float)(((double)(cosine) * (double)(m[r][0])) - ((double)(sine) * (double)(scratch)));
            }
            afDiag[0] = low;
            afDiag[1] = high;
            afSubd[0] = 0.0f;
            return true;
        }
        float ratio = (float)(((double)(afDiag[1]) - (double)(afDiag[0])) / ((double)(2.0f) * (double)(afSubd[0])));
        float root = SqrtD(static_cast<float>((float)(((double)(ratio) * (double)(ratio)) + (double)(1.0f))));
        float off = afSubd[1];
        float shifted = (float)((double)(afDiag[2]) - (double)(afDiag[0]));
        if (ratio >= 0.0f)
            shifted = (float)((double)(shifted) + ((double)(afSubd[0]) / ((double)(ratio) + (double)(root))));
        else
            shifted = (float)((double)(shifted) + ((double)(afSubd[0]) / ((double)(ratio) - (double)(root))));
        if (Fabs(off) >= Fabs(shifted))
        {
            ratio = (float)((double)(shifted) / (double)(off));
            sine = (float)((double)(1.0f) / (double)(SqrtD(static_cast<float>((double)(ratio) * (double)(ratio) + 1.0))));
            cosine = (float)((double)(ratio) * (double)(sine));
        }
        else
        {
            ratio = (float)((double)(off) / (double)(shifted));
            cosine = (float)((double)(1.0f) / (double)(SqrtD(static_cast<float>((double)(ratio) * (double)(ratio) + 1.0))));
            sine = (float)((double)(ratio) * (double)(cosine));
        }
        for (int r = 0; r < 3; ++r)
        {
            scratch = m[r][2];
            m[r][2] = (float)(((double)(sine) * (double)(m[r][1])) + ((double)(cosine) * (double)(scratch)));
            m[r][1] = (float)(((double)(cosine) * (double)(m[r][1])) - ((double)(sine) * (double)(scratch)));
        }
        float update = (float)((((double)(afDiag[1]) - (double)(afDiag[2])) * (double)(sine)) + (((double)(2.0f) * (double)(afSubd[1])) * (double)(cosine)));
        float coupled = (float)((double)(cosine) * (double)(afSubd[0]));
        off = (float)((double)(sine) * (double)(afSubd[0]));
        shifted = (float)(((double)(cosine) * (double)(update)) - (double)(afSubd[1]));
        update = (float)((double)(update) * (double)(sine));
        if (Fabs(off) >= Fabs(shifted))
        {
            ratio = (float)((double)(shifted) / (double)(off));
            root = SqrtD(static_cast<float>((float)(((double)(ratio) * (double)(ratio)) + (double)(1.0f))));
            afSubd[1] = (float)((double)(off) * (double)(root));
            sine = (float)((double)(1.0f) / (double)(root));
            cosine = (float)((double)(ratio) * (double)(sine));
        }
        else
        {
            ratio = (float)((double)(off) / (double)(shifted));
            root = SqrtD(static_cast<float>((float)(((double)(ratio) * (double)(ratio)) + (double)(1.0f))));
            afSubd[1] = (float)((double)(shifted) * (double)(root));
            cosine = (float)((double)(1.0f) / (double)(root));
            sine = (float)((double)(ratio) * (double)(cosine));
        }
        for (int r = 0; r < 3; ++r)
        {
            scratch = m[r][1];
            m[r][1] = (float)(((double)(sine) * (double)(m[r][0])) + ((double)(cosine) * (double)(scratch)));
            m[r][0] = (float)(((double)(cosine) * (double)(m[r][0])) - ((double)(sine) * (double)(scratch)));
        }
        float middle = (float)((double)(afDiag[1]) - (double)(update));
        [&]() -> float& { const double r_ = (double)(update); float& l_ = afDiag[2]; l_ = (float)((double)l_ + r_); return l_; }();
        update = (float)((((double)(afDiag[0]) - (double)(middle)) * (double)(sine)) + (((double)(2.0f) * (double)(coupled)) * (double)(cosine)));
        afSubd[0] = (float)(((double)(cosine) * (double)(update)) - (double)(coupled));
        update = (float)((double)(update) * (double)(sine));
        afDiag[1] = (float)((double)(middle) + (double)(update));
        [&]() -> float& { const double r_ = (double)(update); float& l_ = afDiag[0]; l_ = (float)((double)l_ - r_); return l_; }();
    }
    return false;
}

// 0x00a59980: eigenvectors are the columns of the reduced matrix; the third flips sign when Tridiagonal reflected.
void NiMatrix3::EigenSolveSymmetric(float* afEigenvalue, NiPoint3* akEigenvector) const
{
    NiMatrix3 kWork = *this;
    float afSubd[2];
    bool bReflect = kWork.Tridiagonal(afEigenvalue, afSubd);
    kWork.QLAlgorithm(afEigenvalue, afSubd);
    kWork.GetCol(0, akEigenvector[0]);
    kWork.GetCol(1, akEigenvector[1]);
    kWork.GetCol(2, akEigenvector[2]);
    if (bReflect)
        akEigenvector[2] = -akEigenvector[2];
}

// 0x00a598a0
void NiMatrix3::Snap()
{
    for (auto& row : m_pEntry)
        for (float& f : row)
            if (static_cast<double>(Fabs(f)) <= NI_SNAP_EPSILON_D && f != 0.0f)
                f = 0.0f;
}

// 0x00a582f0 (GAMEBRYO_LIB). Note the term order (translation added second): it changes rounding.
void NiMatrix3::TransformVertices(const NiMatrix3& rot, const NiPoint3& trn, unsigned int count, const NiPoint3* in,
                                  NiPoint3* out)
{
    const float* r = &rot.m_pEntry[0][0];
    for (unsigned int i = 0; i < count; ++i)
    {
        NiPoint3 v = in[i];
        out[i].x = (float)(((((double)(r[0]) * (double)(v.x)) + (double)(trn.x)) + ((double)(r[1]) * (double)(v.y))) + ((double)(v.z) * (double)(r[2])));
        out[i].y = (float)(((((double)(r[3]) * (double)(v.x)) + (double)(trn.y)) + ((double)(r[4]) * (double)(v.y))) + ((double)(r[5]) * (double)(v.z)));
        out[i].z = (float)(((((double)(r[6]) * (double)(v.x)) + (double)(trn.z)) + ((double)(v.y) * (double)(r[7]))) + ((double)(r[8]) * (double)(v.z)));
    }
}

// 0x00a59a30
void NiMatrix3::LoadBinary(NiBinaryStream& s)
{
    for (auto& row : m_pEntry)
        for (float& f : row)
            s.Read(&f);
}

// 0x00a59a90
void NiMatrix3::SaveBinary(NiBinaryStream& s)
{
    Snap();
    for (auto& row : m_pEntry)
        for (float& f : row)
            s.Write(&f);
}

// 0x00a598f0
char* NiMatrix3::GetViewerString(const char* pPrefix) const
{
    size_t uiSize = std::strlen(pPrefix) + 128;
    char* p = static_cast<char*>(NiMalloc(uiSize));
    const float (&m)[3][3] = m_pEntry;
    std::snprintf(p, uiSize, "%s = ((%g,%g,%g),(%g,%g,%g),(%g,%g,%g))", pPrefix, m[0][0], m[0][1], m[0][2], m[1][0],
                  m[1][1], m[1][2], m[2][0], m[2][1], m[2][2]);
    return p;
}

}  // namespace fnv
