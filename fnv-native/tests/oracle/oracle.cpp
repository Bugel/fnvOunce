// The 32-bit oracle: original decomp function bodies (extracted at build time into decomp_bodies.inc) behind the
// adapter interface of vectors.h. Built freestanding for i686 (runs on an x86_64 kernel without 32-bit libc).
#include "shim32.h"
#if !defined(ORACLE_HOSTED)
void* operator new(__SIZE_TYPE__, void* p) noexcept;
#else
#include <new>
#endif

namespace orig {
const double DAT_01017cf8 = (double)1e-6f;
float DAT_0109afc4 = 1e-8f;
const float g_fA58510Pi = 3.1415927f;
float DAT_011ab3f8 = 1.5707964f;
void* NiPoint3_ms_pSqrtTable;
const NiPoint3 NiPoint3::ZERO(0.0f, 0.0f, 0.0f);
#include "decomp_bodies.inc"
}  // namespace orig

#include "../vectors.h"

using namespace orig;

static NiMatrix3 M(const float* p) { NiMatrix3 m; __builtin_memcpy(&m, p, 36); return m; }
static void S(const NiMatrix3& m, float* p) { __builtin_memcpy(p, &m, 36); }
static NiTransform X(const float* p) { NiTransform t; __builtin_memcpy(&t.m_Rotate, p, 36); t.m_Translate = NiPoint3(p[9], p[10], p[11]); t.m_fScale = p[12]; return t; }
static void XS(const NiTransform& t, float* p) { __builtin_memcpy(p, &t.m_Rotate, 36); p[9] = t.m_Translate.x; p[10] = t.m_Translate.y; p[11] = t.m_Translate.z; p[12] = t.m_fScale; }

struct Orig
{
    static void MatMul(const float* a, const float* b, float* c) { S(M(a) * M(b), c); }
    static void MatVec(const float* a, const float* v, float* o) { NiPoint3 r = M(a) * NiPoint3(v[0], v[1], v[2]); o[0] = r.x; o[1] = r.y; o[2] = r.z; }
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
    static void AngleAxis(const float* a, float* o) { FUN_00a58550_cls s; __builtin_memcpy(&s, a, 36); s.GetAxisAngle(&o[0], &o[1], &o[2], &o[3]); }
    static void Eigen(const float* a, float* ev, float* vec) { NiMatrix3 m = M(a); NiPoint3 v[3]; m.EigenSolveSymmetric(ev, v); __builtin_memcpy(vec, v, 36); }
    static void Snap(float* a) { NiMatrix3 m = M(a); ZeroSmallValues(&m); S(m, a); }
    static void TransformVertices(const float* a, const float* t, unsigned int n, const float* in, float* out) { NiMatrix3_TransformVertices(a, t, n, (const NiPoint3*)in, (NiPoint3*)out); }
    static float Length(const float* v) { return NiPoint3(v[0], v[1], v[2]).ComputeMagnitude(); }
    static float Unitize(float* v) { NiPoint3 p(v[0], v[1], v[2]); float l = p.GetLengthSquared(); v[0] = p.x; v[1] = p.y; v[2] = p.z; return l; }
    static void UnitCross(const float* a, const float* b, float* o) { NiPoint3 r = NiPoint3(a[0], a[1], a[2]).CrossProduct(NiPoint3(b[0], b[1], b[2])); o[0] = r.x; o[1] = r.y; o[2] = r.z; }
    static void UnitizeVectors(float* p, unsigned int n, unsigned int stride) { if (!NiPoint3_ms_pSqrtTable) NiPoint3_ms_pSqrtTable = BuildSqrtLut(); NormalizePoints((NiPoint3*)p, n, stride); }
    static float FastATan2(float y, float x) { return NiFastATan2(y, x); }
    static float ACos(float f) { return AcosClamped(f); }
    static void XfMul(const float* a, const float* b, float* c) { XS(X(a) * X(b), c); }
    static void XfInvert(const float* a, float* c) { NiTransform t = X(a), r; t.CalculateInverse(r); XS(r, c); }
    static bool XfNeq(const float* a, const float* b) { NiTransform x = X(a), y = X(b); return TransformNotEqual(&x, 0, y); }
    static void XfIdentity(float* c) { NiTransform t; t.ResetToIdentity(); XS(t, c); }
    static void SqrtTable(unsigned int* t) { __builtin_memcpy(t, BuildSqrtLut(), 1024); }

    template <class C> static C View(unsigned int size, unsigned int cap) { C c; c.vfptr = 0; c.pBuffer = (void*)&c; c.iSize = size; c.m_0c = cap; return c; }
    static unsigned int ShouldGrow(unsigned int s, unsigned int c) { return View<FUN_00438b90_class>(s, c).BSSimpleArray_NavMeshInfo_1024_ShouldGrow(); }
    static unsigned int GrowSize(unsigned int s, unsigned int c) { return View<FUN_009a3910_cls>(s, c).BSSimpleArray_NavMeshInfo_1024_GetNewSizeForGrow(); }
    static unsigned int ShouldShrink(unsigned int s, unsigned int c) { return View<FUN_006f3170_Class>(s, c).BSSimpleArray_HasSufficientCapacity(); }
    static unsigned int ShrinkSize(unsigned int s, unsigned int c) { return View<FUN_00869600_Class>(s, c).BSSimpleArray_GetOptimalCapacity(); }

    typedef NiTArray<unsigned int, NiTMallocInterface<unsigned int> > TArray;
    static TArray* NewTArray(unsigned int m, unsigned int g) { static unsigned char mem[sizeof(TArray)]; return new (mem) TArray(m, g); }
    static void TSetAtGrow(TArray* a, unsigned int i, unsigned int v) { a->SetAtGrow(i, v); }
    static void TAdd(TArray* a, unsigned int v) { a->Add(v); }
    static void TSetSize(TArray* a, unsigned int n) { a->SetSize(n); }
    static void TSetAt(TArray* a, unsigned int i, unsigned int v) { a->SetAt(i, v); }
    static unsigned int TState(TArray* a, int k) { return k == 0 ? a->m_usSize : k == 1 ? a->m_usMaxSize : a->m_usESize; }
    static unsigned int TGet(TArray* a, unsigned int i) { return a->m_pBase[i]; }

    static NiBound B(const float* p) { NiBound b; __builtin_memcpy(&b, p, 16); return b; }
    static void BS(const NiBound& b, float* p) { __builtin_memcpy(p, &b, 16); }
    static void BoundSet(const float* b, float* o) { NiBound r; r.SetCenterAndRadius(NiPoint3(b[0], b[1], b[2]), b[3]); BS(r, o); }
    static void BoundSetRadius(const float* b, float rr, float* o) { NiBound r = B(b); r.SetRadius(rr); BS(r, o); }
    static void BoundAssign(const float* b, float* o) { NiBound r, s = B(b); r = s; BS(r, o); }
    static void BoundUpdate(const float* b, const float* xf, float* o) { NiBound r, s = B(b); NiTransform t = X(xf); r.Update(s, t); BS(r, o); }
    static unsigned int BoundWhichSide(const float* b, const float* pl) { NiBound s = B(b); NiPlane p; __builtin_memcpy(&p, pl, 16); return (unsigned int)s.WhichSide(&p); }
    static unsigned int BoundDiff(const float* a, const float* b) { NiBound x = B(a), y = B(b); return x.IsDifferent(y); }
};

#if defined(ORACLE_HOSTED)
#include <cstdio>
#include <new>
struct Sink { void put(const char* b, int n) { fwrite(b, 1, n, stdout); } };
int main() { Sink s; RunVectors<Orig>(s); return 0; }
#else
// freestanding i686: Linux int 0x80 syscalls only
void* operator new(__SIZE_TYPE__, void* p) noexcept { return p; }
void operator delete(void*, __SIZE_TYPE__) noexcept {}
void operator delete(void*) noexcept {}
extern "C" void* memcpy(void* d, const void* s, __SIZE_TYPE__ n) { char* a = (char*)d; const char* b = (const char*)s; while (n--) *a++ = *b++; return d; }
extern "C" void* memset(void* d, int c, __SIZE_TYPE__ n) { char* a = (char*)d; while (n--) *a++ = (char)c; return d; }
static int sys_write(int fd, const void* b, unsigned n) { int r; asm volatile("int $0x80" : "=a"(r) : "a"(4), "b"(fd), "c"(b), "d"(n) : "memory"); return r; }
struct Sink { void put(const char* b, int n) { sys_write(1, b, (unsigned)n); } };
extern "C" [[noreturn]] __attribute__((force_align_arg_pointer)) void _start()
{
    Sink s;
    RunVectors<Orig>(s);
    asm volatile("int $0x80" : : "a"(1), "b"(0));
    __builtin_unreachable();
}
#endif
