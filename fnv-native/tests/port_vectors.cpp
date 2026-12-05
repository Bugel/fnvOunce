// The native port behind the same adapter interface as the oracle; prints the same vector lines.
#include <cstdio>
#include <cstring>

#include "fnv/NiTArray.h"
#include "fnv/NiTransform.h"
#include "fnv/BSSimpleArray.h"
#include "fnv/NiBound.h"
#include "fnv/NiPlane.h"
#include "vectors.h"

using namespace fnv;

static NiMatrix3 M(const float* p) { NiMatrix3 m; std::memcpy(m.m_pEntry, p, 36); return m; }
static void S(const NiMatrix3& m, float* p) { std::memcpy(p, m.m_pEntry, 36); }
static NiPoint3 P(const float* p) { return NiPoint3(p[0], p[1], p[2]); }
static void PS(const NiPoint3& v, float* p) { p[0] = v.x; p[1] = v.y; p[2] = v.z; }
static NiTransform X(const float* p) { NiTransform t; t.m_Rotate = M(p); t.m_Translate = P(p + 9); t.m_fScale = p[12]; return t; }
static void XS(const NiTransform& t, float* p) { S(t.m_Rotate, p); PS(t.m_Translate, p + 9); p[12] = t.m_fScale; }

// exposes the policy helpers on a BSSimpleArray in a given (size, capacity) state
template <class T> struct PolicyProbe : BSSimpleArray<T>
{
    PolicyProbe(unsigned int s, unsigned int c) { this->iSize = s; this->iAllocSize = c; }
    ~PolicyProbe() { this->iSize = 0; this->iAllocSize = 0; this->pBuffer = nullptr; }
};

struct Port
{
    static void MatMul(const float* a, const float* b, float* c) { S(M(a) * M(b), c); }
    static void MatVec(const float* a, const float* v, float* o) { PS(M(a) * P(v), o); }
    static void Transpose(const float* a, float* c) { S(M(a).Transpose(), c); }
    static void TransposeTimes(const float* a, const float* b, float* c) { S(M(a).TransposeTimes(M(b)), c); }
    static bool Inverse(const float* a, float* c) { NiMatrix3 r; bool ok = M(a).Inverse(r); S(r, c); return ok; }
    static bool Eq(const float* a, const float* b) { return M(a) == M(b); }
    static void MakeX(float f, float* c) { NiMatrix3 m; m.MakeXRotation(f); S(m, c); }
    static void MakeY(float f, float* c) { NiMatrix3 m; m.MakeYRotation(f); S(m, c); }
    static void MakeZ(float f, float* c) { NiMatrix3 m; m.MakeZRotation(f); S(m, c); }
    static void MakeRot(float f, const float* ax, float* c) { NiMatrix3 m; m.MakeRotation(f, ax[0], ax[1], ax[2]); S(m, c); }
    static void FromXYZ(float a, float b, float d, float* c) { NiMatrix3 m; m.FromEulerAnglesXYZ(a, b, d); S(m, c); }
    static void FromZXY(float a, float b, float d, float* c) { NiMatrix3 m; m.FromEulerAnglesZXY(a, b, d); S(m, c); }
    static void FromZYX(float a, float b, float d, float* c) { NiMatrix3 m; m.FromEulerAnglesZYX(a, b, d); S(m, c); }
    static bool ToXYZ(const float* a, float* e) { return M(a).ToEulerAnglesXYZ(e[0], e[1], e[2]); }
    static void AngleAxis(const float* a, float* o) { M(a).ExtractAngleAndAxis(o[0], o[1], o[2], o[3]); }
    static void Eigen(const float* a, float* ev, float* vec) { NiPoint3 v[3]; M(a).EigenSolveSymmetric(ev, v); for (int k = 0; k < 3; k++) PS(v[k], vec + 3 * k); }
    static void Snap(float* a) { NiMatrix3 m = M(a); m.Snap(); S(m, a); }
    static void TransformVertices(const float* a, const float* t, unsigned int n, const float* in, float* out)
    {
        NiMatrix3::TransformVertices(M(a), P(t), n, reinterpret_cast<const NiPoint3*>(in), reinterpret_cast<NiPoint3*>(out));
    }
    static float Length(const float* v) { return P(v).Length(); }
    static float Unitize(float* v) { NiPoint3 p = P(v); float l = p.Unitize(); PS(p, v); return l; }
    static void UnitCross(const float* a, const float* b, float* o) { PS(P(a).UnitCross(P(b)), o); }
    static void UnitizeVectors(float* p, unsigned int n, unsigned int stride) { NiPoint3::UnitizeVectors(reinterpret_cast<NiPoint3*>(p), n, stride); }
    static float FastATan2(float y, float x) { return NiFastATan2(y, x); }
    static float ACos(float f) { return NiACos(f); }
    static void XfMul(const float* a, const float* b, float* c) { XS(X(a) * X(b), c); }
    static void XfInvert(const float* a, float* c) { NiTransform r; X(a).Invert(r); XS(r, c); }
    static bool XfNeq(const float* a, const float* b) { return X(a) != X(b); }
    static void XfIdentity(float* c) { NiTransform t; t.MakeIdentity(); XS(t, c); }
    static void SqrtTable(unsigned int* t) { std::memcpy(t, NiGetSqrtTable(), 1024); }

    static unsigned int ShouldGrow(unsigned int s, unsigned int c) { return PolicyProbe<int>(s, c).ShouldGrow(); }
    static unsigned int GrowSize(unsigned int s, unsigned int c) { return PolicyProbe<int>(s, c).GetNewSizeForGrow(); }
    static unsigned int ShouldShrink(unsigned int s, unsigned int c) { return PolicyProbe<int>(s, c).ShouldShrink(); }
    static unsigned int ShrinkSize(unsigned int s, unsigned int c) { return PolicyProbe<int>(s, c).GetNewSizeForShrink(); }

    struct TArray : NiTArray<unsigned int>
    {
        using NiTArray::NiTArray;
        unsigned int State(int k) const { return k == 0 ? m_usSize : k == 1 ? m_usMaxSize : m_usESize; }
    };
    static TArray* NewTArray(unsigned int m, unsigned int g) { return new TArray(m, g); }
    static void TSetAtGrow(TArray* a, unsigned int i, unsigned int v) { a->SetAtGrow(i, v); }
    static void TAdd(TArray* a, unsigned int v) { a->Add(v); }
    static void TSetSize(TArray* a, unsigned int n) { a->SetSize(n); }
    static void TSetAt(TArray* a, unsigned int i, unsigned int v) { a->SetAt(i, v); }
    static unsigned int TState(TArray* a, int k) { return a->State(k); }
    static unsigned int TGet(TArray* a, unsigned int i) { return a->GetAt(i); }

    static NiBound B(const float* p) { NiBound b; std::memcpy(&b, p, 16); return b; }
    static void BS(const NiBound& b, float* p) { std::memcpy(p, &b, 16); }
    static void BoundSet(const float* b, float* o) { NiBound r; r.SetCenterAndRadius(P(b), b[3]); BS(r, o); }
    static void BoundSetRadius(const float* b, float rr, float* o) { NiBound r = B(b); r.SetRadius(rr); BS(r, o); }
    static void BoundAssign(const float* b, float* o) { NiBound r, s = B(b); r = s; BS(r, o); }
    static void BoundUpdate(const float* b, const float* xf, float* o) { NiBound r, s = B(b); r.Update(s, X(xf)); BS(r, o); }
    static unsigned int BoundWhichSide(const float* b, const float* pl) { NiPlane p; std::memcpy(&p, pl, 16); return (unsigned int)B(b).WhichSide(p); }
    static unsigned int BoundDiff(const float* a, const float* b) { return B(a).IsDifferent(B(b)); }
};

struct Sink { void put(const char* b, int n) { std::fwrite(b, 1, n, stdout); } };

int main()
{
    Sink s;
    RunVectors<Port>(s);
    return 0;
}
