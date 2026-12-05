// 32-bit decomp oracle for the alpha-pass sort: the decomp's own source of 0x00b99630 (SortList) and 0x00b98b20
// (CompareSortPassesByDepth), extracted at build time into build/decomp_bsbatch.inc, behind the adapter of
// tests/vectors_bsbatch.h. Freestanding i686, like oracle.cpp.
//
// Built with -ffp-eval-method=double: the exe is MSVC x87 code, whose float expressions are evaluated at register
// precision and rounded where they are stored, which the recomp models as double (fnvg::rf). Evaluating the
// decomp's float expressions in double and rounding at each assignment and return is the same model. Compiled with
// plain SSE float arithmetic instead, the decomp's NiPoint3-style Dot would round after every operation and would not
// be the exe.
#include "shim32.h"

namespace orig {

// The declarations the two bodies need, as the decomp file declares them before the bodies (the layout is the exe's)
class BSBatchRenderer__PassList
{
public:
    void* vfptr;                    // the decomp's class has a virtual destructor
    void* pHead;
    void* pTail;
    void* m_pCachedListItems;
    struct AllocatorData { unsigned int ItemUpdateArray; } Allocator;
    void ResetPassList() {}         // 0x00b63e90: returns cached nodes to the shared pool; no-op here (no cache)
};
struct Node
{
    Node* m_pkNext;
    Node* m_pkPrev;
    void* m_element;
};
struct FUN_00b99630_shell : public BSBatchRenderer__PassList
{
    void SortList(int(__cdecl* cmp)(const void*, const void*));
};
// The exe stores Dot's result as a float, then subtracts the radius at x87 precision and rounds once more. clang's
// -ffp-eval-method=double rounds the return but then evaluates `Dot(...) - fRadius` as a float subtraction (seen in
// its IR). The two differ only where double-then-float rounding differs from one float rounding (an exponent gap of
// more than 29 bits and a halfway case), which these vectors do not happen to hit; this return type keeps the
// subtraction in double, as the exe does. Everything else in the bodies is unchanged.
struct DotResult
{
    float v;
    operator float() const { return v; }
};
inline double operator-(DotResult a, float b) { return (double)a.v - (double)b; }
struct SortPt
{
    float x, y, z;
    DotResult Dot(const SortPt& pt) const { return {(float)(x * pt.x + y * pt.y + z * pt.z)}; }
};
struct SortBound
{
    SortPt kTargetCenter;
    float fRadius;
};
SortBound DAT_011f4288;
char DAT_011ffe35;
int DAT_011ffe38;
struct SortCamera
{
    char pad[0x68];
    float m00, m01, m02;
    float m10, m11, m12;
    float m20, m21, m22;
    SortPt GetWorldTranslation() const { SortPt p; p.x = m00; p.y = m10; p.z = m20; return p; }
};
struct SortGeom
{
    char pad[0x20];
    SortBound* pWorldBound;
    const SortBound& GetBoundingVolume() const { return pWorldBound ? *pWorldBound : DAT_011f4288; }
};
struct SortPass
{
    SortGeom* pGeom;
};

#include "decomp_bsbatch.inc"

}  // namespace orig

#include "../vectors_bsbatch.h"

namespace {
orig::SortCamera g_cam;
orig::SortBound g_bounds[kMaxBsbatchItems];
orig::SortGeom g_geoms[kMaxBsbatchItems];
orig::SortPass g_passes[kMaxBsbatchItems];
orig::Node g_nodes[kMaxBsbatchItems];
unsigned g_nb, g_np;
}  // namespace

struct Orig
{
    static void Reset(const float* c, const float* d)
    {
        g_cam.m00 = c[0];
        g_cam.m10 = c[1];
        g_cam.m20 = c[2];
        orig::DAT_011f4288.kTargetCenter.x = d[0];
        orig::DAT_011f4288.kTargetCenter.y = d[1];
        orig::DAT_011f4288.kTargetCenter.z = d[2];
        orig::DAT_011f4288.fRadius = d[3];
        g_nb = g_np = 0;
    }
    static unsigned Bound(const float* b)
    {
        orig::SortBound& x = g_bounds[g_nb];
        x.kTargetCenter.x = b[0];
        x.kTargetCenter.y = b[1];
        x.kTargetCenter.z = b[2];
        x.fRadius = b[3];
        return g_nb++;
    }
    static unsigned Pass(unsigned bound)
    {
        g_geoms[g_np].pWorldBound = bound == kNoBound ? nullptr : &g_bounds[bound];
        g_passes[g_np].pGeom = &g_geoms[g_np];
        return g_np++;
    }
    static void Globals(bool closest)
    {
        orig::DAT_011ffe38 = (int)(__INTPTR_TYPE__)&g_cam;
        orig::DAT_011ffe35 = closest;
    }
    static int Compare(unsigned a, unsigned b, bool closest)
    {
        Globals(closest);
        orig::SortPass* pa = &g_passes[a];
        orig::SortPass* pb = &g_passes[b];
        return orig::CompareSortPassesByDepth(&pa, &pb);
    }
    static bool Sort(const unsigned* passes, unsigned n, bool closest, unsigned* order)
    {
        Globals(closest);
        orig::FUN_00b99630_shell list;
        list.vfptr = nullptr;
        list.pHead = list.pTail = list.m_pCachedListItems = nullptr;
        for (unsigned i = 0; i < n; i++)
        {
            g_nodes[i].m_element = &g_passes[passes[i]];
            g_nodes[i].m_pkPrev = i ? &g_nodes[i - 1] : nullptr;
            g_nodes[i].m_pkNext = i + 1 < n ? &g_nodes[i + 1] : nullptr;
        }
        list.pHead = n ? &g_nodes[0] : nullptr;
        list.pTail = n ? &g_nodes[n - 1] : nullptr;
        list.SortList(orig::CompareSortPassesByDepth);
        bool ok = true;
        unsigned k = 0;
        orig::Node* prev = nullptr;
        for (orig::Node* p = (orig::Node*)list.pHead; p && k < n; p = p->m_pkNext)
        {
            ok = ok && p->m_pkPrev == prev;
            order[k++] = (unsigned)((orig::SortPass*)p->m_element - g_passes);
            prev = p;
        }
        return ok && k == n && list.pTail == prev;
    }
};

// freestanding i686: Linux int 0x80 syscalls only (as oracle.cpp)
extern "C" void* memcpy(void* d, const void* s, __SIZE_TYPE__ n) { char* a = (char*)d; const char* b = (const char*)s; while (n--) *a++ = *b++; return d; }
extern "C" void* memset(void* d, int c, __SIZE_TYPE__ n) { char* a = (char*)d; while (n--) *a++ = (char)c; return d; }
static int sys_write(int fd, const void* b, unsigned n) { int r; asm volatile("int $0x80" : "=a"(r) : "a"(4), "b"(fd), "c"(b), "d"(n) : "memory"); return r; }
struct Sink { void put(const char* b, int n) { sys_write(1, b, (unsigned)n); } };
extern "C" [[noreturn]] __attribute__((force_align_arg_pointer)) void _start()
{
    Sink s;
    RunBsbatchVectors<Orig>(s);
    asm volatile("int $0x80" : : "a"(1), "b"(0));
    __builtin_unreachable();
}
