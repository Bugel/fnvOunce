// Unit tests with expected values derived by reading the decomp (no oracle needed), plus LP64 layout checks and
// container behaviour against a std::vector model.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <random>
#include <string>
#include <vector>

#include "fnv/BSSimpleArray.h"
#include "fnv/Memory.h"
#include "fnv/NiBinaryStream.h"
#include "fnv/NiTArray.h"
#include "fnv/NiTransform.h"

using namespace fnv;

static int g_iFail = 0, g_iPass = 0;
#define CHECK(c) do { if (c) ++g_iPass; else { ++g_iFail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
static bool Near(float a, float b, float e = 1e-5f) { return std::fabs(a - b) <= e; }
static bool Near(const NiMatrix3& a, const NiMatrix3& b, float e = 1e-5f)
{
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++)
            if (!Near(a.m_pEntry[r][c], b.m_pEntry[r][c], e)) return false;
    return true;
}

static void TestLayout()
{
    // math types have no pointers: identical layout on ILP32 and LP64 (file formats read them raw)
    CHECK(sizeof(NiPoint3) == 12 && sizeof(NiMatrix3) == 36 && sizeof(NiTransform) == 52);
    CHECK(offsetof(NiTransform, m_Translate) == 36 && offsetof(NiTransform, m_fScale) == 48);
    // containers grow with the pointer size: 16 bytes in the exe, 24 on LP64
    CHECK(sizeof(NiTArray<int>) == 2 * sizeof(void*) + 8);
    CHECK(sizeof(BSSimpleArray<int>) == 2 * sizeof(void*) + 8);
}

static void TestPoint()
{
    NiPoint3 a(1, 2, 3), b(4, 5, 6);
    CHECK(a + b == NiPoint3(5, 7, 9));
    CHECK(a.Dot(b) == 32.0f);
    CHECK(a.Cross(b) == NiPoint3(-3, 6, -3));
    CHECK(Near(NiPoint3(3, 4, 0).Length(), 5.0f));
    NiPoint3 u(0, 3, 4);
    CHECK(u.Unitize() == 5.0f && Near(u.y, 0.6f) && Near(u.z, 0.8f));
    NiPoint3 z(1e-7f, 0, 0);
    CHECK(z.Unitize() == 0.0f && z == NiPoint3::ZERO);  // below NI_EPSILON_D -> zeroed
    CHECK(NiPoint3::UNIT_X.UnitCross(NiPoint3::UNIT_Y) == NiPoint3::UNIT_Z);
    CHECK(a.UnitCross(a) == NiPoint3::ZERO);
    NiPoint3 vs[2] = {NiPoint3(10, 0, 0), NiPoint3(0, 0, -2)};
    NiPoint3::UnitizeVectors(vs, 2, sizeof(NiPoint3));
    CHECK(Near(vs[0].x, 1.0f, 2e-3f) && Near(vs[1].z, -1.0f, 2e-3f));  // table-based, ~7 bits of mantissa
    char* s = NiPoint3(1, 2.5f, -3).GetViewerString("pos");
    CHECK(std::strcmp(s, "pos = (1,2.5,-3)") == 0);
    NiFree(s);
}

static void TestMatrix()
{
    NiMatrix3 I = NiMatrix3::IDENTITY, R;
    R.MakeZRotation(NI_HALF_PI);
    NiPoint3 v = R * NiPoint3::UNIT_X;  // rows (c, s, 0), (-s, c, 0): x axis -> (0, -1, 0)
    CHECK(Near(v.x, 0) && Near(v.y, -1) && Near(v.z, 0));
    CHECK(Near(R * R.Transpose(), I));
    CHECK(Near(R.TransposeTimes(R), I));
    NiMatrix3 A(2, 0, 1, 1, 3, 0, 0, 1, 4), Ai;
    CHECK(A.Inverse(Ai) && Near(A * Ai, I));
    NiMatrix3 S(1, 2, 3, 2, 4, 6, 0, 0, 1), Si;
    CHECK(!S.Inverse(Si));
    NiMatrix3 Rx, Ry, Rz;
    Rx.MakeXRotation(0.3f); Ry.MakeYRotation(-0.7f); Rz.MakeZRotation(1.1f);
    NiMatrix3 E; E.FromEulerAnglesXYZ(0.3f, -0.7f, 1.1f);
    CHECK(Near(E, Rx * (Ry * Rz)));
    float x, y, z;
    CHECK(E.ToEulerAnglesXYZ(x, y, z));
    CHECK(Near(x, 0.3f, 1e-4f) && Near(y, -0.7f, 1e-4f) && Near(z, 1.1f, 1e-4f));  // NiFastATan2 ~1e-5 rad
    NiMatrix3 AA; AA.MakeRotation(0.9f, 0.0f, 0.6f, 0.8f);
    float ang, ax, ay, az; AA.ExtractAngleAndAxis(ang, ax, ay, az);
    CHECK(Near(ang, 0.9f, 1e-4f) && Near(ax, 0) && Near(ay, 0.6f, 1e-4f) && Near(az, 0.8f, 1e-4f));
    NiMatrix3 Sym(2, 1, 0, 1, 2, 0, 0, 0, 5);
    float ev[3]; NiPoint3 evec[3];
    Sym.EigenSolveSymmetric(ev, evec);
    std::vector<float> vals(ev, ev + 3); std::sort(vals.begin(), vals.end());
    CHECK(Near(vals[0], 1) && Near(vals[1], 3) && Near(vals[2], 5));
    for (int k = 0; k < 3; k++) { NiPoint3 l = Sym * evec[k], r = ev[k] * evec[k]; CHECK(Near(l.x, r.x, 1e-4f) && Near(l.y, r.y, 1e-4f) && Near(l.z, r.z, 1e-4f)); }
    NiMatrix3 Sn(1e-9f, 1, 0, 0, -5e-9f, 2, 3, 0, 1e-7f); Sn.Snap();
    CHECK(Sn.m_pEntry[0][0] == 0 && Sn.m_pEntry[1][1] == 0 && Sn.m_pEntry[2][2] == 1e-7f);
    CHECK(Near(NiFastATan2(1, 1), NI_PI / 4, 2e-5f) && Near(NiFastATan2(-1, -1), -3 * NI_PI / 4, 2e-5f));
    CHECK(NiACos(2.0f) == 0.0f && NiACos(-2.0f) == NI_PI);
    char* s = NiMatrix3::IDENTITY.GetViewerString("m");
    CHECK(std::strcmp(s, "m = ((1,0,0),(0,1,0),(0,0,1))") == 0);
    NiFree(s);
}

static void TestTransform()
{
    NiTransform A, B, Ai;
    A.m_Rotate.MakeZRotation(0.5f); A.m_Translate = NiPoint3(1, 2, 3); A.m_fScale = 2.0f;
    B.m_Rotate.MakeXRotation(-1.2f); B.m_Translate = NiPoint3(-4, 0, 1); B.m_fScale = 0.5f;
    NiTransform AB = A * B;
    // applying AB to a point equals applying B then A
    NiPoint3 p(0.3f, -2, 5);
    auto apply = [](const NiTransform& t, const NiPoint3& q) { return t.m_Translate + t.m_fScale * (t.m_Rotate * q); };
    NiPoint3 l = apply(AB, p), r = apply(A, apply(B, p));
    CHECK(Near(l.x, r.x, 1e-4f) && Near(l.y, r.y, 1e-4f) && Near(l.z, r.z, 1e-4f));
    A.Invert(Ai);
    NiTransform Id = A * Ai;
    CHECK(Near(Id.m_Rotate, NiMatrix3::IDENTITY) && Near(Id.m_Translate.x, 0, 1e-5f) && Near(Id.m_fScale, 1));
    CHECK(A != B && A == A);
    NiTransform T; T.MakeIdentity();
    CHECK(T.m_Rotate == NiMatrix3::IDENTITY && T.m_Translate == NiPoint3::ZERO && T.m_fScale == 1.0f);

    // stream round trip; SaveBinary snaps tiny entries first (as the exe does)
    NiMemStream s;
    A.m_Rotate.m_pEntry[2][1] = 1e-9f;
    A.SaveBinary(s);
    CHECK(s.m_kData.size() == 52 && s.m_uiAbsoluteCurrentPos == 52);
    NiTransform C; C.LoadBinary(s);
    CHECK(C.m_Rotate.m_pEntry[2][1] == 0.0f && C.m_Translate == A.m_Translate && C.m_fScale == 2.0f);
}

static void TestNiTArray()
{
    NiTArray<int*> a(2, 3);
    int x = 1, y = 2;
    CHECK(a.Add(&x) == 0 && a.GetSize() == 1 && a.GetEffectiveSize() == 1);
    CHECK(a.SetAtGrow(5, &y) == 5);  // grows to 5 + 3
    CHECK(a.GetAllocatedSize() == 8 && a.GetSize() == 6 && a.GetEffectiveSize() == 2 && a.GetAt(3) == nullptr);
    a.SetAt(0, nullptr);
    CHECK(a.GetEffectiveSize() == 1 && a.GetSize() == 6);
    CHECK(a.RemoveAt(5) == &y && a.GetSize() == 5 && a.GetEffectiveSize() == 0);
    a.SetAtGrow(1, &x);
    a.SetSize(1);  // drops slot 1
    CHECK(a.GetSize() == 1 && a.GetEffectiveSize() == 0 && a.GetAllocatedSize() == 1);
    a.RemoveAll();
    CHECK(a.GetSize() == 0);
}

template <class T> static bool Same(const BSSimpleArray<T>& a, const std::vector<T>& m)
{
    if (a.GetSize() != m.size()) return false;
    for (unsigned int i = 0; i < m.size(); i++) if (!(a.GetAt(i) == m[i])) return false;
    return a.GetAllocSize() >= a.GetSize();
}

template <class T, class Gen> static void ModelTest(Gen gen, unsigned int seed)
{
    std::mt19937 rng(seed);
    BSSimpleArray<T> a;
    std::vector<T> m;
    bool ok = true;
    for (int step = 0; step < 20000 && ok; step++)
    {
        unsigned int op = rng() % 10, n = static_cast<unsigned int>(m.size());
        T v = gen(rng);
        switch (op)
        {
        case 0: case 1: case 2: a.Add(v); m.push_back(v); break;
        case 3: { unsigned int i = n ? rng() % (n + 1) : 0; a.Insert(i, v); m.insert(m.begin() + i, v); break; }
        case 4: if (n) { unsigned int i = rng() % n; a.Remove(i, rng() & 1); m.erase(m.begin() + i); } break;
        case 5: if (n) { unsigned int i = rng() % n, c = 1 + rng() % (n - i); a.RemoveRange(i, c, rng() & 1); if (c >= n) m.clear(); else m.erase(m.begin() + i, m.begin() + i + c); } break;
        case 6: if (n) { unsigned int i = rng() % n; unsigned int c = 1 + rng() % (n - i);
                  // model of RemoveFast: hole filled with the last min(tail, c) elements
                  unsigned int tail = n - i - c, mv = tail < c ? tail : c;
                  std::vector<T> r(m.begin(), m.begin() + i);
                  r.insert(r.end(), m.end() - mv, m.end());
                  r.insert(r.end(), m.begin() + i + c, m.end() - mv);
                  a.RemoveFast(i, c); m = r; } break;
        case 7: if (rng() % 50 == 0) { bool f = rng() & 1; a.Clear(f); m.clear(); } break;
        case 8: if (rng() % 10 == 0) { unsigned int s = rng() % 3000; a.SetSize(s, rng() & 1); m.resize(s); } break;
        case 9: if (rng() % 20 == 0) { a.Reverse(); std::reverse(m.begin(), m.end()); } break;
        }
        ok = Same(a, m);
    }
    CHECK(ok);
}

static int CmpInt(const void* a, const void* b) { int x = *static_cast<const int*>(a), y = *static_cast<const int*>(b); return x < y ? -1 : x > y; }

static void TestBSSimpleArray()
{
    BSSimpleArray<int> a;
    CHECK(a.GetAllocSize() == 0);
    a.Add(1);
    CHECK(a.GetAllocSize() == 4);  // first allocation is 4
    for (int i = 0; i < 4; i++) a.Add(i);
    CHECK(a.GetAllocSize() == 8);  // doubles up to 1024
    BSSimpleArray<int> big(1024, 1024);
    big.Add(0);
    CHECK(big.GetAllocSize() == 2048);  // then +1024
    big.Add(0);
    BSSimpleArray<int> b2(2048, 2048); b2.Add(0);
    CHECK(b2.GetAllocSize() == 3072);
    // shrink policy: removing down to <= cap/4 halves the buffer (when removing with bShrink)
    // (tested on the size before the removal, as the exe does: 17 of 64 keeps the buffer, 16 of 64 halves it)
    BSSimpleArray<int> s(64, 17);
    s.Remove(0, true);
    CHECK(s.GetSize() == 16 && s.GetAllocSize() == 64);
    s.Remove(0, true);
    CHECK(s.GetSize() == 15 && s.GetAllocSize() == 32);
    // deviation guard: capacity 1500 (only SetReservedSize/SetSize make it) never shrinks below the size
    BSSimpleArray<int> d(1500, 1400);
    d.Remove(0, true);
    CHECK(d.GetAllocSize() == 1500 && d.GetSize() == 1399);

    BSSimpleArray<int> sorted;
    std::mt19937 rng(7);
    std::vector<int> ref;
    for (int i = 0; i < 500; i++) { int v = rng() % 100; sorted.SortedInsert(v, CmpInt); ref.insert(std::upper_bound(ref.begin(), ref.end(), v), v); }
    bool ok = true;
    for (unsigned int i = 0; i < ref.size(); i++) ok = ok && sorted[i] == ref[i];
    CHECK(ok);
    int probe = ref[123];
    unsigned int idx = sorted.SortedFind(probe, CmpInt);
    CHECK(idx != sorted.NOT_FOUND && sorted[idx] == probe);
    int missing = 1000;
    CHECK(sorted.SortedFind(missing, CmpInt) == sorted.NOT_FOUND);
    CHECK(sorted.IsInArray(ref[0]) && !sorted.IsInArray(missing));
    BSSimpleArray<int, 8> copy;
    sorted.CopyTo(copy);
    CHECK(copy.GetSize() == sorted.GetSize() && copy[499] == sorted[499]);

    ModelTest<int>([](std::mt19937& r) { return static_cast<int>(r()); }, 1);
    struct Big { double d[5]; bool operator==(const Big& o) const { return std::memcmp(d, o.d, sizeof d) == 0; } };  // 40 bytes like PathingLocation
    ModelTest<Big>([](std::mt19937& r) { Big b; for (double& x : b.d) x = r(); return b; }, 2);
    // non-trivially-copyable element: the exe memcpy's elements; the port must move-construct
    ModelTest<std::string>([](std::mt19937& r) { return std::string(r() % 40, char('a' + r() % 26)); }, 3);
}

int main()
{
    TestLayout();
    TestPoint();
    TestMatrix();
    TestTransform();
    TestNiTArray();
    TestBSSimpleArray();
    std::printf("unit: %d passed, %d failed (sizeof(void*) = %zu)\n", g_iPass, g_iFail, sizeof(void*));
    return g_iFail ? 1 : 0;
}
