// Declarations the extracted decomp bodies need, inside namespace orig. Everything here is the minimum to compile the
// original function text unchanged; each item is a porting cost the native code pays for real (see FEASIBILITY.md).
// Compiled for i686 freestanding (the oracle), and optionally for x86_64 (-DORACLE_LP64) to show what breaks.
#pragma once

#include "../../src/detm_math.h"

#define __cdecl
#define __fastcall
#define __thiscall
#define __forceinline inline
#define __declspec(x)

namespace orig {

inline double fabs(double d) { return __builtin_fabs(d); }
inline double sqrt(double d) { return __builtin_sqrt(d); }
inline double acos(double d) { return detm::acos(d); }
inline double asin(double d) { return detm::asin(d); }

// bump heap (the oracle has no libc)
inline void* _NiMalloc_00aa1070(unsigned int n)
{
    static unsigned char s_heap[8 << 20];
    static unsigned int s_used;
    void* p = s_heap + s_used;
    s_used += (n + 15) & ~15u;
    return p;
}

// --- exe data bound by address in units.json (values read from the 1.4.0.525 exe; numeric facts only)
extern const double DAT_01017cf8;   // (double)1e-6f
extern float DAT_0109afc4;          // 1e-8f
extern const float g_fA58510Pi;     // pi
extern float DAT_011ab3f8;          // pi/2
static float DAT_011a9444 = 1.5707964f;
static const float kPi = 3.1415927f;
extern void* NiPoint3_ms_pSqrtTable;

// --- x87 helpers (fnv_asm_helpers.h / NiSinCos_004169a0 are __asm fsincos in the decomp)
inline void fnv_SinCos(float a, float& s, float& c) { s = detm::sinf(a); c = detm::cosf(a); }
inline void NiSinCos_004169a0(float a, float& s, float& c) { fnv_SinCos(a, s, c); }
inline double NiAbs_00408820(float f) { return __builtin_fabs(f); }
inline float NiSqrt_004579e0(float f) { return (float)sqrt(f); }

class NiPoint3
{
public:
    float x, y, z;
    NiPoint3() {}
    NiPoint3(float a, float b, float c) : x(a), y(b), z(c) {}
    NiPoint3 operator+(const NiPoint3& p) const { return NiPoint3(x + p.x, y + p.y, z + p.z); }
    bool operator!=(const NiPoint3& p) const { return !(p.x == x && p.y == y && p.z == z); }
    NiPoint3 GetNegatedVector() const { return NiPoint3(-x, -y, -z); }
    void Set(float a, float b, float c) { x = a; y = b; z = c; }
    float ComputeMagnitude() const;
    float GetLengthSquared();
    NiPoint3 CrossProduct(const NiPoint3& pt) const;
    NiPoint3 ProcessAndReturnValue_0053d280(float) const;
    // nibound_h_unit.cpp inline (its volatile middle load only orders x87 loads; the same math under SSE)
    NiPoint3 operator*(float s) const { return NiPoint3(x * s, y * s, z * s); }
    float Dot(void* apPoint);                                  // 0x004b6190 (globalfunc.cpp)
    float Dot(const NiPoint3& p) const { return const_cast<NiPoint3*>(this)->Dot((void*)&p); }  // MSVC accepts the const call
    static const NiPoint3 ZERO;
};

class NiMatrix3
{
public:
    NiMatrix3() {}
    // 0x00476980 (FUN_00476980_S: three FUN_004769c0 SetCol calls; the decomp passes the points as int)
    NiMatrix3(const NiPoint3& c0, const NiPoint3& c1, const NiPoint3& c2)
    {
        const NiPoint3* c[3] = {&c0, &c1, &c2};
        for (int i = 0; i < 3; i++)
        {
            m_pEntry[0][i] = c[i]->x;
            m_pEntry[1][i] = c[i]->y;
            m_pEntry[2][i] = c[i]->z;
        }
    }
    void GetRow(unsigned int, NiPoint3&) const;
    void GetCol(unsigned int c, NiPoint3& col) const  // nibacktofrontaccumulator.cpp inline
    {
        const float* e = reinterpret_cast<const float*>(this);
        col.x = e[c];
        col.y = e[3 + c];
        col.z = e[6 + c];
    }
    void MakeIdentity()  // nitransform.cpp inline
    {
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 3; c++)
                m_pEntry[r][c] = r == c ? 1.0f : 0.0f;
    }
    bool operator==(const NiMatrix3&) const;
    NiMatrix3 operator*(const NiMatrix3&) const;
    NiPoint3 operator*(const NiPoint3&) const;
    NiMatrix3 Transpose() const;
    NiMatrix3 TransposeTimes(const NiMatrix3&) const;
    void MakeXRotation(float);
    void MakeYRotation(float);
    void MakeZRotation(float);
    void MakeRotation(float, float, float, float);
    bool Inverse(NiMatrix3&) const;
    void EigenSolveSymmetric(float*, NiPoint3*);
    bool Tridiagonal(float*, float*);
    bool QLAlgorithm(float*, float*);
    bool ToEulerAnglesXYZ(float&, float&, float&) const;
    void FromEulerAnglesXYZ(float, float, float);
    void FromEulerAnglesZXY(float, float, float);
    void FromEulerAnglesZYX(float, float, float);
    float m_pEntry[3][3];
};

// Mat3: the decomp's second name for the same 36-byte matrix; FUN_0043f8d0 is NiMatrix3::operator* (0x0043f8d0).
struct Mat3
{
    float m00, m01, m02, m10, m11, m12, m20, m21, m22;
    Mat3* FUN_0043f8d0(Mat3* result, Mat3* input)
    {
        *reinterpret_cast<NiMatrix3*>(result) =
            *reinterpret_cast<NiMatrix3*>(this) * *reinterpret_cast<NiMatrix3*>(input);
        return result;
    }
};

struct NiPosData
{
    static NiPoint3* ComputePositionAtTime(NiPoint3*, float, const NiPoint3*);
    static NiPoint3 ComputePositionAtTime(float f, const NiPoint3& p)
    {
        NiPoint3 r;
        ComputePositionAtTime(&r, f, &p);
        return r;
    }
};

class NiTransform
{
public:
    NiMatrix3 m_Rotate;
    NiPoint3 m_Translate;
    float m_fScale;
    NiTransform() {}
    NiTransform operator*(const NiTransform&) const;
    void CalculateInverse(NiTransform&);
    void ResetToIdentity();
};

// include/NiPlane.h (pdb size 0x10): the decomp types the normal as float m_kNormal followed by y, z
class NiPlane
{
public:
    float m_kNormal, y, z;
    float m_fConstant;
    float Distance(const NiPoint3& kPoint) const;              // 0x004b6160 (globalfunc.cpp)
};

// include/NiBound.h (pdb size 0x10)
class NiBound
{
public:
    NiPoint3 m_kCenter;
    union
    {
        float m_fRadius;
        float m_fBoundRadius;
        int m_iRadius;
    };
    NiBound() {}
    void SetCenterAndRadius(const NiPoint3&, float);           // 0x004a51d0
    const NiBound& operator=(const NiBound&);                  // 0x004a5250
    void SetRadius(float);                                     // 0x0063f790
    int WhichSide(void*);                                      // 0x004b6100
    void Update(const NiBound&, const NiTransform&);           // 0x00a7fdd0
    bool IsDifferent(const NiBound&);                          // 0x00a926b0
    bool operator==(const NiBound& b) const                    // bsorderednode.cpp:70 inline
    {
        return m_kCenter.x == b.m_kCenter.x && m_kCenter.y == b.m_kCenter.y && m_kCenter.z == b.m_kCenter.z &&
               m_fRadius == b.m_fRadius;
    }
};

// file-local helpers of console/nimatrix3.cpp that sit between annotated functions
inline float NiACos(float f) { return -1.0f < f ? (f < 1.0f ? float(acos(f)) : 0.0f) : g_fA58510Pi; }
inline float NiSqrt(float f) { return float(sqrt(f)); }
static inline float S_00a592c0_ASin(float f)
{
    return -1.0f < f ? (f < 1.0f ? float(asin(f)) : DAT_011a9444) : -DAT_011a9444;
}
float NiFastATan2(float, float);
struct FUN_00a58550_cls
{
    float unk00, unk04, unk08, unk0C, unk10, unk14, unk18, unk1C, unk20;
    void GetAxisAngle(float*, float*, float*, float*) const;
};
#define NIM3_ROWCOL(r, c) m_pEntry[r][0] * kRhs.m_pEntry[0][c] + m_pEntry[r][1] * kRhs.m_pEntry[1][c] + m_pEntry[r][2] * kRhs.m_pEntry[2][c]
#define NIM3_COLCOL(r, c) m_pEntry[0][r] * kMat.m_pEntry[0][c] + m_pEntry[1][r] * kMat.m_pEntry[1][c] + m_pEntry[2][r] * kMat.m_pEntry[2][c]
#define M3_ROW_DOT_V(i) m_pEntry[i][0] * kV.x + m_pEntry[i][1] * kV.y + m_pEntry[i][2] * kV.z
#define WEAP_M3_ROW(r, a, b, c) m_pEntry[r][0] = a; m_pEntry[r][1] = b; m_pEntry[r][2] = c;

// BSSimpleArray policy helpers: the decomp's stand-in classes. Field types as a 32-bit build sees them; the raw
// offsets inside the bodies assume vptr@0, pBuffer@4, iSize@8, capacity@0xc.
struct BSArrayView
{
    void* vfptr;
    void* pBuffer;
    unsigned int iSize;
    unsigned int m_0c;
};
struct FUN_00438b90_class : BSArrayView { char BSSimpleArray_NavMeshInfo_1024_ShouldGrow(); };
struct FUN_009a3910_cls : BSArrayView { int BSSimpleArray_NavMeshInfo_1024_GetNewSizeForGrow(); };
struct FUN_006f3170_Class : BSArrayView { bool BSSimpleArray_HasSufficientCapacity(); };
struct FUN_00869600_Class : BSArrayView { unsigned int BSSimpleArray_GetOptimalCapacity(); };

// NiTArray as include/NiTArray.h declares it; bodies come from nitarray.inl.
template <class T> struct NiTMallocInterface
{
    static T* Allocate(unsigned int n) { return (T*)_NiMalloc_00aa1070(n * sizeof(T)); }
    static void Deallocate(T*) {}
};
template <class T, class Allocator> class NiTArray
{
public:
    NiTArray(unsigned int uiMax = 0, unsigned int uiGrow = 1)
    {
        m_usMaxSize = (unsigned short)uiMax;
        m_usGrowBy = (unsigned short)uiGrow;
        m_usSize = 0;
        m_usESize = 0;
        m_pBase = m_usMaxSize ? Allocator::Allocate(m_usMaxSize) : 0;
    }
    virtual ~NiTArray() { Allocator::Deallocate(m_pBase); }
    void SetSize(unsigned int);
    void SetAt(unsigned int, const T&);
    unsigned int SetAtGrow(unsigned int, const T&);
    unsigned int Add(const T& e) { return SetAtGrow(m_usSize, e); }
    T* m_pBase;
    unsigned short m_usMaxSize, m_usSize, m_usESize, m_usGrowBy;
};

}  // namespace orig
