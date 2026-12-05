// NiPoint3 ported from include/NiPoint3.h and the units that define its bodies. The decomp header declares 150+
// members because every unit that matched a folded or inlined copy added its own alias (FUN_00439e90,
// SubtractIntoVector, AddVector, Sum, Sub, ...). They collapse onto the Gamebryo API below; the alias map is in
// docs/alias_map.md.
#pragma once

#include <cstddef>

#include "NiMath.h"

namespace fnv {

class NiBinaryStream;

class NiPoint3
{
public:
    float x, y, z;

    NiPoint3() = default;
    constexpr NiPoint3(float fX, float fY, float fZ) : x(fX), y(fY), z(fZ) {}

    float& operator[](unsigned int i) { return (&x)[i]; }
    const float& operator[](unsigned int i) const { return (&x)[i]; }

    bool operator==(const NiPoint3& p) const { return p.x == x && p.y == y && p.z == z; }
    bool operator!=(const NiPoint3& p) const { return !(*this == p); }

    NiPoint3 operator+(const NiPoint3& p) const { return NiPoint3((float)((double)(x) + (double)(p.x)), (float)((double)(y) + (double)(p.y)), (float)((double)(z) + (double)(p.z))); }
    NiPoint3 operator-(const NiPoint3& p) const { return NiPoint3((float)((double)(x) - (double)(p.x)), (float)((double)(y) - (double)(p.y)), (float)((double)(z) - (double)(p.z))); }
    NiPoint3 operator-() const { return NiPoint3((float)(-(double)(x)), (float)(-(double)(y)), (float)(-(double)(z))); }
    NiPoint3 operator*(float s) const { return NiPoint3((float)((double)(s) * (double)(x)), (float)((double)(s) * (double)(y)), (float)((double)(s) * (double)(z))); }
    // The exe multiplies by the reciprocal; x / s would round differently.
    NiPoint3 operator/(float s) const
    {
        float inv = (float)((double)(1.0f) / (double)(s));
        return NiPoint3((float)((double)(x) * (double)(inv)), (float)((double)(y) * (double)(inv)), (float)((double)(z) * (double)(inv)));
    }
    float operator*(const NiPoint3& p) const { return Dot(p); }

    NiPoint3& operator+=(const NiPoint3& p) { x = (float)((double)(x) + (double)(p.x)); y = (float)((double)(y) + (double)(p.y)); z = (float)((double)(z) + (double)(p.z)); return *this; }
    NiPoint3& operator-=(const NiPoint3& p) { x = (float)((double)(x) - (double)(p.x)); y = (float)((double)(y) - (double)(p.y)); z = (float)((double)(z) - (double)(p.z)); return *this; }
    NiPoint3& operator*=(float s) { x = (float)((double)(x) * (double)(s)); y = (float)((double)(y) * (double)(s)); z = (float)((double)(z) * (double)(s)); return *this; }
    NiPoint3& operator/=(float s) { float inv = (float)((double)(1.0f) / (double)(s)); x = (float)((double)(x) * (double)(inv)); y = (float)((double)(y) * (double)(inv)); z = (float)((double)(z) * (double)(inv)); return *this; }

    // x87 FP contract: accumulate in double (exact float*float products), round to float only at the
    // store/return — matches the exe/recomp, which keep x87 double intermediates. Build with -ffp-contract=off.
    // 0x004b6190 (NiPoint3::Dot)
    float Dot(const NiPoint3& p) const {
        return (float)((double)x * p.x + (double)y * p.y + (double)z * p.z);
    }
    // 0x004b3800 (NiPoint3::Cross)
    NiPoint3 Cross(const NiPoint3& p) const {
        return NiPoint3((float)((double)y * p.z - (double)z * p.y),
                        (float)((double)z * p.x - (double)x * p.z),
                        (float)((double)x * p.y - (double)y * p.x));
    }
    float SqrLength() const { return (float)((double)x * x + (double)y * y + (double)z * z); }
    float Length() const;          // 0x00457990 (decomp: ComputeMagnitude)
    float Unitize();               // 0x00457910 (decomp: GetLengthSquared - the name is wrong, it normalises)
    NiPoint3 UnitCross(const NiPoint3& p) const;  // 0x0053d1a0 (decomp: CrossProduct)

    void LoadBinary(NiBinaryStream& s);
    void SaveBinary(NiBinaryStream& s) const;
    // 0x00a59af0. Caller frees with NiFree.
    char* GetViewerString(const char* pPrefix) const;

    // 0x00a7e960: normalise `count` vectors `stride` bytes apart with the sqrt lookup table.
    static void UnitizeVectors(NiPoint3* p, unsigned int count, unsigned int stride);

    static const NiPoint3 ZERO, UNIT_X, UNIT_Y, UNIT_Z;
};

// 0x004a3760 (decomp: NiPosData::ComputePositionAtTime - identical-code-folded name)
inline NiPoint3 operator*(float s, const NiPoint3& p) { return NiPoint3((float)((double)(s) * (double)(p.x)), (float)((double)(s) * (double)(p.y)), (float)((double)(s) * (double)(p.z))); }

static_assert(sizeof(NiPoint3) == 12, "NiPoint3 is three floats on every target");

}  // namespace fnv
