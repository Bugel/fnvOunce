#include "fnv/NiPoint3.h"

#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "fnv/Memory.h"
#include "fnv/NiBinaryStream.h"

namespace fnv {

const NiPoint3 NiPoint3::ZERO(0.0f, 0.0f, 0.0f);
const NiPoint3 NiPoint3::UNIT_X(1.0f, 0.0f, 0.0f);
const NiPoint3 NiPoint3::UNIT_Y(0.0f, 1.0f, 0.0f);
const NiPoint3 NiPoint3::UNIT_Z(0.0f, 0.0f, 1.0f);

// 0x00457990
float NiPoint3::Length() const { return NiSqrt((float)((((double)(x) * (double)(x)) + ((double)(y) * (double)(y))) + ((double)(z) * (double)(z)))); }

// 0x00457910: normalise in place, return the old length (0 for a degenerate vector).
float NiPoint3::Unitize()
{
    float fLength = Length();
    if (fLength > NI_EPSILON_D)
    {
        float fInv = (float)((double)(1.0f) / (double)(fLength));
        x = (float)((double)(x) * (double)(fInv));
        y = (float)((double)(y) * (double)(fInv));
        z = (float)((double)(z) * (double)(fInv));
    }
    else
    {
        x = y = z = 0.0f;
        fLength = 0.0f;
    }
    return fLength;
}

// 0x0053d1a0: normalised cross product, zero when the cross product is degenerate.
NiPoint3 NiPoint3::UnitCross(const NiPoint3& p) const
{
    NiPoint3 kCross = Cross(p);
    float fLength = kCross.Length();
    if (fLength > NI_EPSILON_D)
    {
        float fInv = (float)((double)(1.0f) / (double)(fLength));  // 0x0053d280
        return NiPoint3((float)((double)(fInv) * (double)(kCross.x)), (float)((double)(fInv) * (double)(kCross.y)), (float)((double)(fInv) * (double)(kCross.z)));
    }
    return NiPoint3(0.0f, 0.0f, 0.0f);
}

void NiPoint3::LoadBinary(NiBinaryStream& s)
{
    s.Read(&x);
    s.Read(&y);
    s.Read(&z);
}

void NiPoint3::SaveBinary(NiBinaryStream& s) const
{
    s.Write(&x);
    s.Write(&y);
    s.Write(&z);
}

// 0x00a59af0
char* NiPoint3::GetViewerString(const char* pPrefix) const
{
    size_t uiLen = std::strlen(pPrefix) + 0x40;
    char* pString = static_cast<char*>(NiMalloc(uiLen));
    std::snprintf(pString, uiLen, "%s = (%g,%g,%g)", pPrefix, x, y, z);
    return pString;
}

// 0x00a59b50 (decomp: BuildSqrtLut). The table holds the 23-bit mantissas of sqrt(m) for m in [1, 4) sampled on the
// top 7 mantissa bits.
static unsigned int* BuildSqrtTable()
{
    static unsigned int s_auiTable[256];
    for (unsigned int i = 0; i < 0x80; i++)
    {
        float f = std::bit_cast<float>((i | 0x3f80u) << 16);
        s_auiTable[i] = std::bit_cast<unsigned int>(std::sqrt(f)) & 0x7fffff;
        f = std::bit_cast<float>((i | 0x4000u) << 16);
        s_auiTable[i + 0x80] = std::bit_cast<unsigned int>(std::sqrt(f)) & 0x7fffff;
    }
    return s_auiTable;
}

const unsigned int* NiGetSqrtTable()
{
    static const unsigned int* s_pTable = BuildSqrtTable();  // exe: NiPoint3::ms_pSqrtTable 0x011f4aa8, set at init
    return s_pTable;
}

// 0x00a7e960. The approximate 1/sqrt is part of the game's look (vertex normals), so it is kept rather than replaced
// by an exact normalise.
void NiPoint3::UnitizeVectors(NiPoint3* p, unsigned int count, unsigned int stride)
{
    const unsigned int* pTable = NiGetSqrtTable();
    unsigned char* pCursor = reinterpret_cast<unsigned char*>(p);
    for (unsigned int i = 0; i < count; ++i, pCursor += stride)
    {
        NiPoint3& v = *reinterpret_cast<NiPoint3*>(pCursor);
        unsigned int u = std::bit_cast<unsigned int>((float)((((double)(v.x) * (double)(v.x)) + ((double)(v.y) * (double)(v.y))) + ((double)(v.z) * (double)(v.z))));
        float fInvLen;
        if (u == 0)
        {
            fInvLen = 0.0f;
        }
        else
        {
            unsigned short usExponent = static_cast<unsigned short>((u >> 23) - 127);
            u &= 0x7fffff;
            if (usExponent & 1)
                u |= 0x800000;
            int iExponent = (static_cast<short>(usExponent) >> 1) + 127;
            u >>= 16;
            u = (static_cast<unsigned int>(iExponent) << 23) | pTable[u];
            fInvLen = (float)((double)(1.0f) / (double)(std::bit_cast<float>(u)));
        }
        v.x = (float)((double)(v.x) * (double)(fInvLen));
        v.y = (float)((double)(v.y) * (double)(fInvLen));
        v.z = (float)((double)(v.z) * (double)(fInvLen));
    }
}

}  // namespace fnv
