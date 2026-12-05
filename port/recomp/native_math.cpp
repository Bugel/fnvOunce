// Native replacements for hot recompiled functions (docs/RECOMP.md stage 5): written against the original 32-bit
// guest layout, so they take and return the same guest pointers and registers as the lifted code they replace.
// tools/recomp.py NATIVE_FUNCS keeps the lifted original under fo_XXXXXXXX and leaves f_XXXXXXXX to this file.
//
// Exactness: each function rounds where the lifted code rounds. The lifted x87 code computes in double and rounds to
// float at every fstp, so these do the same, in the same order, with contraction off (an FMA would skip a rounding).
// FNV_NATIVE_CHECK=1 runs native and lifted on the same live inputs and compares outputs and registers: the oracle
// method of fnv-native, on the game's own data.
#include "fnv_recomp.h"
#include "fnv_recomp_host.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <vector>

#if defined(__clang__)
#pragma clang fp contract(off)
#elif defined(__GNUC__)
#pragma GCC optimize("fp-contract=off")
#endif

void fo_0043f8d0(FnvCpu& s);
void fo_0062c250(FnvCpu& s);
void fo_004b6190(FnvCpu& s);
void fo_004b6160(FnvCpu& s);
void fo_004b6100(FnvCpu& s);
void fo_0049da80(FnvCpu& s);
void fo_00b9bbb0(FnvCpu& s);
void fo_00b9f5b0(FnvCpu& s);
void f_00b9f480(FnvCpu& s);
uintptr_t fnv_host_spawn(void (*fn)(void*), void* arg);

namespace {

inline float rd(uint32_t a) { float f; memcpy(&f, (const void*)FNV_G(a), 4); return f; }
inline uint32_t bits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }

// NiMatrix3 (row-major float[3][3]) * NiMatrix3, as 0x0043f8d0 rounds it: ((a0*b0 + a1*b1) + a2*b2) in double, then float
inline void mat_mul(uint32_t a, uint32_t b, float out[9])
{
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
        {
            double x = (double)rd(a + 12 * i) * (double)rd(b + 4 * j);
            x = x + (double)rd(a + 12 * i + 4) * (double)rd(b + 12 + 4 * j);
            x = x + (double)rd(a + 12 * i + 8) * (double)rd(b + 24 + 4 * j);
            out[3 * i + j] = (float)x;
        }
}

// ---- the check (FNV_NATIVE_CHECK=1) -------------------------------------------------------------------------------
bool check_on()
{
    static const bool on = [] { const char* e = getenv("FNV_NATIVE_CHECK"); return e && *e && *e != '0'; }();
    return on;
}
struct Stat { const char* name; std::atomic<uint64_t> n{0}, bad{0}; };
Stat g_stat_mat{"NiMatrix3::operator* 0043f8d0"}, g_stat_xf{"NiTransform::operator* 0062c250"},
    g_stat_dot{"NiPoint3::Dot 004b6190"}, g_stat_dist{"NiPlane::Distance 004b6160"},
    g_stat_side{"NiBound::WhichSide 004b6100"}, g_stat_cls{"NiCamera::ClassifyPoint 0049da80"},
    g_stat_tsf{"ShadowSceneLight::TestSphereFrustum 00b9bbb0"};

void report(Stat& st, bool ok, const char* detail)
{
    uint64_t n = ++st.n;
    if (!ok)
    {
        uint64_t b = ++st.bad;
        if (b <= 8 || (b & (b - 1)) == 0)
        {
            char line[512];
            snprintf(line, sizeof line, "[native] MISMATCH %s (%llu of %llu): %s\n", st.name, (unsigned long long)b,
                     (unsigned long long)n, detail);
            fnv_host_log(line);
        }
    }
    if ((n & (n - 1)) == 0 && n >= 1024)
    {
        char line[256];
        snprintf(line, sizeof line, "[native] %s: %llu checked, %llu mismatches\n", st.name, (unsigned long long)n,
                 (unsigned long long)st.bad.load());
        fnv_host_log(line);
    }
}

// Runs `native` and then the lifted original on the same state: the output bytes and the registers a caller can see
// must match. The output area is put back between the two (it may alias an input).
template <typename Native>
void checked(FnvCpu& s, Stat& st, void (*lifted)(FnvCpu&), uint32_t out, uint32_t out_len, Native native)
{
    uint8_t before[64], mine[64];
    if (out_len) memcpy(before, (const void*)FNV_G(out), out_len);
    const FnvCpu entry = s;                         // registers only matter; the struct copy is cheap enough here
    native(s);
    if (out_len) memcpy(mine, (const void*)FNV_G(out), out_len);
    const uint32_t eax = s.eax, ecx = s.ecx, edx = s.edx, esp = s.esp;
    const int depth = s.depth, c0 = s.c0, c2 = s.c2, c3 = s.c3;
    const double st0 = depth > entry.depth ? s.st[depth - 1] : 0.0;
    if (out_len) memcpy((void*)FNV_G(out), before, out_len);
    s.eax = entry.eax; s.ecx = entry.ecx; s.edx = entry.edx; s.esp = entry.esp;
    s.depth = entry.depth; s.c0 = entry.c0; s.c2 = entry.c2; s.c3 = entry.c3;
    lifted(s);
    bool ok = (!out_len || !memcmp(mine, (const void*)FNV_G(out), out_len)) && eax == s.eax && ecx == s.ecx && edx == s.edx &&
              esp == s.esp && s.ebx == entry.ebx && s.esi == entry.esi && s.edi == entry.edi && s.ebp == entry.ebp &&
              s.depth == depth && c0 == s.c0 && c2 == s.c2 && c3 == s.c3 &&
              (depth == entry.depth || !memcmp(&st0, &s.st[s.depth - 1], 8));
    char detail[384] = "";
    if (!ok)
    {
        int k = 0;
        for (; out_len && k < (int)out_len / 4; ++k)
            if (memcmp(mine + 4 * k, (const uint8_t*)FNV_G(out) + 4 * k, 4)) break;
        uint32_t m = 0, l = 0;
        if (out_len && k < (int)out_len / 4) { memcpy(&m, mine + 4 * k, 4); memcpy(&l, (const uint8_t*)FNV_G(out) + 4 * k, 4); }
        snprintf(detail, sizeof detail, "out %08x word %d native %08x lifted %08x; eax %08x/%08x ecx %08x/%08x "
                 "edx %08x/%08x esp %08x/%08x depth %d/%d st0 %.9g/%.9g c0c2c3 %d%d%d/%d%d%d", out, k, m, l, eax,
                 s.eax, ecx, s.ecx, edx, s.edx, esp, s.esp, depth, s.depth, st0, s.depth ? s.st[s.depth - 1] : 0.0,
                 c0, c2, c3, s.c0, s.c2, s.c3);
    }
    report(st, ok, detail);
}

// ---- NiMatrix3::operator*(const NiMatrix3&) const: thiscall, [esp+4] = result, [esp+8] = other; ret 8 -----------
void mat3_mul_native(FnvCpu& s)
{
    const uint32_t r = M32(s.esp + 4), b = M32(s.esp + 8);
    float m[9];
    mat_mul(s.ecx, b, m);
    memcpy((void*)FNV_G(r), m, 36);
    s.eax = r;
    s.ecx = 0;                                      // rep movsd leaves ecx = 0
    s.edx = b;                                      // the last load into edx
    s.esp += 12;
}

// ---- NiTransform::operator*(const NiTransform&) const: thiscall, [esp+4] = result, [esp+8] = other; ret 8 --------
// NiTransform = { NiMatrix3 rot; NiPoint3 trans (0x24); float scale (0x30) }:
//   rot = A.rot * B.rot; trans = A.trans + A.scale * (A.rot * B.trans); scale = A.scale * B.scale
void xform_mul_native(FnvCpu& s)
{
    const uint32_t a = s.ecx, r = M32(s.esp + 4), b = M32(s.esp + 8);
    float t[13];
    t[12] = (float)((double)rd(a + 0x30) * (double)rd(b + 0x30));
    mat_mul(a, b, t);
    float mv[3], sv[3];
    const uint32_t v = b + 0x24;
    for (int i = 0; i < 3; ++i)                     // 0x004b4500 NiMatrix3 * NiPoint3
    {
        double x = (double)rd(a + 12 * i) * (double)rd(v);
        x = x + (double)rd(a + 12 * i + 4) * (double)rd(v + 4);
        x = x + (double)rd(a + 12 * i + 8) * (double)rd(v + 8);
        mv[i] = (float)x;
    }
    const double sc = (double)rd(a + 0x30);
    for (int i = 0; i < 3; ++i) sv[i] = (float)(sc * (double)mv[i]);                   // 0x004a3760 float * NiPoint3
    for (int i = 0; i < 3; ++i) t[9 + i] = (float)((double)rd(a + 0x24 + 4 * i) + (double)sv[i]);   // 0x00439e90 +
    memcpy((void*)FNV_G(r), t, 52);
    s.eax = r;
    s.ecx = 0;                                      // rep movsd
    s.edx = bits(t[10]);                            // mov edx, [eax + 4]: the sum's y
    s.esp += 12;
}

// ---- culling: plane tests -----------------------------------------------------------------------------------------
// x87 compares as the lifted FCOM sets them (fnv_lift_ops.h): unordered -> all three, else c3 = equal, c0 = less
inline void fcom(FnvCpu& s, double a, double b)
{
    if (a != a || b != b) { s.c3 = s.c2 = s.c0 = 1; }
    else { s.c3 = a == b; s.c2 = 0; s.c0 = a < b; }
}
// NiPoint3::Dot as 0x004b6190 rounds it: ((x*x' + y*y') + z*z') in double, stored as float
inline float dot3(uint32_t a, uint32_t b)
{
    double x = (double)rd(a) * (double)rd(b);
    x = x + (double)rd(a + 4) * (double)rd(b + 4);
    x = x + (double)rd(a + 8) * (double)rd(b + 8);
    return (float)x;
}
inline void fpush(FnvCpu& s, double v) { s.st[s.depth++] = v; }

// NiPoint3::Dot(const NiPoint3&) const: thiscall, [esp+4] = other; ret 4; result on the x87 stack
void dot_native(FnvCpu& s)
{
    const uint32_t a = s.ecx, b = M32(s.esp + 4);
    fpush(s, (double)dot3(a, b));
    s.eax = b; s.edx = b;                           // ecx stays this
    s.esp += 8;
}
// NiPlane::Distance(const NiPoint3&) const: (normal . p) - constant, both rounded to float; ret 4; x87 result
inline float plane_dist(uint32_t plane, uint32_t p) { return (float)((double)dot3(plane, p) - (double)rd(plane + 12)); }
void dist_native(FnvCpu& s)
{
    const uint32_t pl = s.ecx, p = M32(s.esp + 4);
    fpush(s, (double)plane_dist(pl, p));
    s.eax = p; s.edx = p;                           // ecx stays the plane
    s.esp += 8;
}
// NiBound::WhichSide(const NiPlane&) const: this = bound {center, radius at 0xc}; 2 = behind (d <= -r),
// 1 = in front (d >= r), 0 = straddles or NaN
void side_native(FnvCpu& s)
{
    const uint32_t b = s.ecx, pl = M32(s.esp + 4);
    const double d = (double)plane_dist(pl, b), r = (double)rd(b + 12);
    fcom(s, d, -r);
    if (!(d > -r) && !(d != d || r != r)) s.eax = 2;
    else
    {
        fcom(s, r, d);
        s.eax = !(r > d) && !(d != d || r != r) ? 1 : 0;
    }
    s.ecx = b; s.edx = b;
    s.esp += 8;
}
// NiCamera::ClassifyPoint-style plane test (0x0049da80): d = float(dot (unrounded) - constant) against the double at
// 0x01012060; 2 = below, 1 = above, 0 = on it or NaN
void cls_native(FnvCpu& s)
{
    const uint32_t pl = s.ecx, p = M32(s.esp + 4);
    double x = (double)rd(pl) * (double)rd(p);
    x = x + (double)rd(pl + 4) * (double)rd(p + 4);
    x = x + (double)rd(pl + 8) * (double)rd(p + 8);
    const double d = (double)(float)(x - (double)rd(pl + 12));
    double k; memcpy(&k, (const void*)FNV_G(0x01012060u), 8);
    fcom(s, d, k);
    if (d < k) s.eax = 2;
    else
    {
        fcom(s, d, k);
        s.eax = d > k ? 1 : 0;
    }
    s.ecx = pl; s.edx = p;
    s.esp += 8;
}

// ShadowSceneLight::TestSphereFrustum(const NiBound&): thiscall, ret 4. The light's six frustum planes sit at
// this+0x144 (normal xyz, constant), the planes still to test in the mask at this+0x1a4. A sphere wholly behind an
// active plane: 0. Wholly in front: that plane's bit is cleared (its children need not test it). 1 otherwise. The
// registers end as the original leaves them: ax from its last fnstsw, ecx the plane index, edx that plane's bit (or
// its complement when the last tested plane's bit was just cleared).
inline uint32_t fsw_at(const FnvCpu& s, int rel)
{
    return (uint32_t)((s.c0 << 8) | (s.c2 << 10) | (((8 - (s.depth + rel)) & 7) << 11) | (s.c3 << 14));
}
void tsf_native(FnvCpu& s)
{
    const uint32_t t = s.ecx, sp = M32(s.esp + 4), mask = t + 0x1a4;
    uint32_t eax = s.eax, edx = 0, i;
    for (i = 0; i < 6; ++i)
    {
        edx = 1u << i;
        if (!(M32(mask) & edx)) continue;
        const uint32_t pl = t + 0x144 + 16 * i;
        double x = (double)rd(pl + 4) * (double)rd(sp + 4);
        x = x + (double)rd(pl) * (double)rd(sp);
        x = x + (double)rd(sp + 8) * (double)rd(pl + 8);
        const double dist = (double)(float)((double)(float)x - (double)rd(pl + 12));
        const double r = (double)rd(sp + 12);
        fcom(s, -r, dist);                          // fcomp: -r against the distance
        eax = (eax & 0xffff0000u) | fsw_at(s, 1);
        if (!s.c0)                                  // not -r < dist (or NaN handled as the original: C0 set)
        {
            s.eax = eax & 0xffffff00u;              // xor al, al
            s.ecx = i;
            s.edx = edx;
            s.esp += 8;
            return;
        }
        fcom(s, r, dist);                           // fcompp: r against the distance
        eax = (eax & 0xffff0000u) | fsw_at(s, 0);
        if (__builtin_parity((eax >> 8) & 0x41))    // jp not taken: r <= dist, wholly in front
        {
            edx = ~edx;                             // not edx; and [mask], edx
            M32(mask) &= edx;
        }
    }
    s.eax = (eax & 0xffffff00u) | 1u;               // mov al, bl (bl = 1)
    s.ecx = i;
    s.edx = edx;
    s.esp += 8;
}

} // namespace

void f_00b9bbb0(FnvCpu& s_)
{
    FNV_ENTER(0x00b9bbb0u);
    FnvCpu& s = s_;
    if (check_on()) checked(s, g_stat_tsf, fo_00b9bbb0, s.ecx + 0x1a4, 4, tsf_native);
    else tsf_native(s);
    FNV_PROF_LEAVE();
}

void f_004b6190(FnvCpu& s_)
{
    FNV_ENTER(0x004b6190u);
    FnvCpu& s = s_;
    if (check_on()) checked(s, g_stat_dot, fo_004b6190, 0, 0, dot_native);
    else dot_native(s);
    FNV_PROF_LEAVE();
}
void f_004b6160(FnvCpu& s_)
{
    FNV_ENTER(0x004b6160u);
    FnvCpu& s = s_;
    if (check_on()) checked(s, g_stat_dist, fo_004b6160, 0, 0, dist_native);
    else dist_native(s);
    FNV_PROF_LEAVE();
}
void f_004b6100(FnvCpu& s_)
{
    FNV_ENTER(0x004b6100u);
    FnvCpu& s = s_;
    if (check_on()) checked(s, g_stat_side, fo_004b6100, 0, 0, side_native);
    else side_native(s);
    FNV_PROF_LEAVE();
}
void f_0049da80(FnvCpu& s_)
{
    FNV_ENTER(0x0049da80u);
    FnvCpu& s = s_;
    if (check_on()) checked(s, g_stat_cls, fo_0049da80, 0, 0, cls_native);
    else cls_native(s);
    FNV_PROF_LEAVE();
}

void f_0043f8d0(FnvCpu& s_)
{
    FNV_ENTER(0x0043f8d0u);
    FnvCpu& s = s_;
    if (check_on()) checked(s, g_stat_mat, fo_0043f8d0, M32(s.esp + 4), 36, mat3_mul_native);
    else mat3_mul_native(s);
    FNV_PROF_LEAVE();
}

void f_0062c250(FnvCpu& s_)
{
    FNV_ENTER(0x0062c250u);
    FnvCpu& s = s_;
    if (check_on()) checked(s, g_stat_xf, fo_0062c250, M32(s.esp + 4), 52, xform_mul_native);
    else xform_mul_native(s);
    FNV_PROF_LEAVE();
}

// ---- ShadowSceneLight::ParseObjectAddFrustum 0x00b9f5b0 -----------------------------------------------------------
// The per-light scene walk: thiscall (this = the light), one argument (an NiAVObject), ret 4. Recursive over NiNode
// children; geometry that passes goes to 0x00b9f480 (which adds the light to the geometry and the geometry to the
// light's list: shared state, so those calls stay on the game's thread, in the original order).
//
// Everything else the walk does only reads the scene: object flags and bounds, the light's six planes and its plane
// mask (this+0x1a4, changed by TestSphereFrustum for a subtree and put back after it), and two NiRTTI virtual calls
// whose targets are "return this" / "return 0" bodies. So the walk is split: the top levels are walked here, the
// subtrees below them are walked on worker threads into per-subtree lists of geometry, and the game's thread then
// makes the 0x00b9f480 calls in the original depth-first order. A subtree whose walk meets a virtual target that is
// not one of the known bodies is walked again here the original way (poaf_serial), so nothing is guessed.
//
// Registers: the callers (0x00ba0110 and the walk itself) overwrite eax, ecx and edx before reading them, so their
// final values are not reproduced; ebx/ebp/esi/edi are never touched in s. FNV_NATIVE_CHECK=1 walks in parallel,
// then walks the original way making the real calls, and compares the two sequences of geometry.
namespace {

// The bodies a no-argument virtual call can be answered without: 1 = returns this, 2 = returns 0, 0 = unknown.
// Optimised ("mov eax, ecx; ret") and unoptimised ("push ebp; mov ebp, esp; push ecx; mov [ebp-4], ecx; ...") forms;
// the unoptimised ones only store ecx below the stack pointer, which nothing reads.
int vkind(uint32_t target)
{
    if (target < 0x00401000u || target >= 0x01000000u) return 0;
    const uint8_t* p = (const uint8_t*)FNV_G(target);
    if (p[0] == 0x8b && p[1] == 0xc1 && p[2] == 0xc3) return 1;
    if (p[0] == 0x33 && p[1] == 0xc0 && p[2] == 0xc3) return 2;
    static const uint8_t kThis[] = {0x55, 0x8b, 0xec, 0x51, 0x89, 0x4d, 0xfc, 0x8b, 0x45, 0xfc, 0x8b, 0xe5, 0x5d, 0xc3};
    static const uint8_t kZero[] = {0x55, 0x8b, 0xec, 0x51, 0x89, 0x4d, 0xfc, 0x33, 0xc0, 0x8b, 0xe5, 0x5d, 0xc3};
    if (!memcmp(p, kThis, sizeof kThis)) return 1;
    if (!memcmp(p, kZero, sizeof kZero)) return 2;
    return 0;
}

// the original way, with guest calls for unknown virtual targets; rec (check mode) records the geometry it adds
std::vector<uint32_t>* g_rec;
template <uint32_t RET>
inline void vcall0(FnvCpu& s, uint32_t target)
{
    const int kind = check_on() ? 0 : vkind(target);
    if (kind) { s.eax = kind == 1 ? s.ecx : 0u; return; }
    PUSH(RET);
    FNV_DISPATCH(s, target);
}
void add_geom(FnvCpu& s, uint32_t self, uint32_t obj)
{
    if (g_rec) g_rec->push_back(obj);
    PUSH(obj);
    s.ecx = self;
    PUSH(0x00b9f689u);
    f_00b9f480(s);
}
void poaf_serial(FnvCpu& s, const uint32_t self, const uint32_t obj)
{
    const uint32_t mask = M32(self + 0x1a4);
    if (obj == M32(self + 0x128)) goto out;
    {
        s.eax = M32(obj + 0x30);
        if (s.eax >> 23 & 1) goto out;                              // shr ecx, 0x17; not cl; test cl, 1; je
        if (mask && !(s.eax >> 11 & 1))
        {
            s.eax = M32(obj + 0x20);
            if (!s.eax) s.eax = 0x11f4288u;
            PUSH(s.eax);
            s.ecx = self;
            PUSH(0x00b9f5fdu);
            f_00b9bbb0(s);
            if (!(s.eax & 0xff)) goto out;
        }
        s.ecx = obj;
        vcall0<0x00b9f60fu>(s, M32(M32(obj) + 0xc));
        const uint32_t node = s.eax;
        if (!node)
        {
            s.ecx = obj;
            vcall0<0x00b9f67du>(s, M32(M32(obj) + 0x1c));
            if (s.eax) add_geom(s, self, obj);
            goto out;
        }
        for (uint32_t i = 0; i < M16(node + 0xa6); ++i)
        {
            const uint32_t ch = M32(M32(node + 0xa0) + 4 * i);
            if (!ch) continue;
            const uint32_t fl = M32(ch + 0x30);
            bool go = fl >> 11 & 1;
            if (!go)
            {
                const uint32_t b = M32(ch + 0x20);
                if (!b) continue;
                go = !((double)rd(b + 0xc) == 0.0);                 // fldz; fcomp [b+0xc]: skipped when equal only
            }
            if (go && !(fl & 1)) poaf_serial(s, self, ch);
        }
    }
out:
    M32(self + 0x1a4) = mask;
}

// TestSphereFrustum's decisions (see tsf_native) on a mask held here instead of at this+0x1a4: false = the sphere is
// wholly behind a plane; planes the sphere is wholly in front of are cleared from mask
bool tsf_pure(uint32_t t, uint32_t sp, uint32_t& mask)
{
    for (uint32_t i = 0; i < 6; ++i)
    {
        const uint32_t bit = 1u << i;
        if (!(mask & bit)) continue;
        const uint32_t pl = t + 0x144 + 16 * i;
        double x = (double)rd(pl + 4) * (double)rd(sp + 4);
        x = x + (double)rd(pl) * (double)rd(sp);
        x = x + (double)rd(sp + 8) * (double)rd(pl + 8);
        const double dist = (double)(float)((double)(float)x - (double)rd(pl + 12));
        const double r = (double)rd(sp + 12);
        const bool unordered = r != r || dist != dist;
        if (!unordered && !(-r < dist)) return false;
        if (!unordered && r <= dist) mask &= ~bit;
    }
    return true;
}

// The pure walk: geometry into out, in the original order. depth >= 0: subtrees at that depth become tasks instead
// (the top levels, walked on the game's thread). false: a virtual target it cannot answer.
struct Item { uint32_t obj, mask; int task; };         // task -1: geometry obj; else subtree obj with its mask
struct Walk
{
    uint32_t self, excl;
    std::vector<Item>* items;                         // top levels only
    std::vector<uint32_t>* out;                       // subtree walks only
    int split;                                        // the depth whose subtrees become tasks (top levels)
    int ntasks;
};
bool walk(Walk& w, uint32_t obj, uint32_t mask, int depth)
{
    if (obj == w.excl) return true;
    const uint32_t f = M32(obj + 0x30);
    if (f >> 23 & 1) return true;
    if (mask && !(f >> 11 & 1))
    {
        uint32_t sp = M32(obj + 0x20);
        if (!sp) sp = 0x11f4288u;
        if (!tsf_pure(w.self, sp, mask)) return true;
    }
    const int k = vkind(M32(M32(obj) + 0xc));
    if (!k) return false;
    if (k == 2)
    {
        const int k2 = vkind(M32(M32(obj) + 0x1c));
        if (!k2) return false;
        if (k2 == 1)
        {
            if (w.items) w.items->push_back({obj, 0, -1});
            else w.out->push_back(obj);
        }
        return true;
    }
    for (uint32_t i = 0; i < M16(obj + 0xa6); ++i)
    {
        const uint32_t ch = M32(M32(obj + 0xa0) + 4 * i);
        if (!ch) continue;
        const uint32_t fl = M32(ch + 0x30);
        bool go = fl >> 11 & 1;
        if (!go)
        {
            const uint32_t b = M32(ch + 0x20);
            if (!b) continue;
            go = !((double)rd(b + 0xc) == 0.0);
        }
        if (!go || (fl & 1)) continue;
        if (w.items && depth + 1 == w.split) w.items->push_back({ch, mask, w.ntasks++});
        else if (!walk(w, ch, mask, depth + 1)) return false;
    }
    return true;
}

// ---- the workers --------------------------------------------------------------------------------------------------
struct Task { uint32_t obj, mask; std::vector<uint32_t> out; std::atomic<int> state{0}; };   // 1 done, 2 unknown
struct Pool
{
    uint32_t self = 0, excl = 0;
    static constexpr int kMaxTasks = 512;
    std::unique_ptr<Task[]> tasks{new Task[kMaxTasks]};
    std::atomic<int> ntasks{0}, next{0}, busy{0};
    std::atomic<uint32_t> gen{0};
    std::atomic<int> sleepers{0};
    std::mutex m;
    std::condition_variable cv;
};
Pool g_pool;
int g_workers = -1;

void run_task(Pool& p, int k)
{
    Task& t = p.tasks[k];
    t.out.clear();
    Walk w{p.self, p.excl, nullptr, &t.out, -1, 0};
    const bool ok = walk(w, t.obj, t.mask, 0);
    t.state.store(ok ? 1 : 2, std::memory_order_release);
}
void take_tasks(Pool& p)
{
    for (int k; (k = p.next.fetch_add(1, std::memory_order_acq_rel)) < p.ntasks.load(std::memory_order_acquire);)
        run_task(p, k);
}
void worker(void*)
{
    Pool& p = g_pool;
    uint32_t seen = p.gen.load();
    for (;;)
    {
        uint32_t g;
        int spins = 0;
        while ((g = p.gen.load(std::memory_order_acquire)) == seen)
        {
            if (++spins < 20000) { std::atomic_signal_fence(std::memory_order_seq_cst); continue; }
            std::unique_lock<std::mutex> lk(p.m);
            p.sleepers.fetch_add(1);
            p.cv.wait_for(lk, std::chrono::milliseconds(50), [&] { return p.gen.load() != seen; });
            p.sleepers.fetch_sub(1);
            spins = 0;
        }
        seen = g;
        p.busy.fetch_add(1, std::memory_order_acq_rel);
        if (p.gen.load(std::memory_order_acquire) == g) take_tasks(p);
        p.busy.fetch_sub(1, std::memory_order_acq_rel);
    }
}
int workers()
{
    if (g_workers >= 0) return g_workers;
#if defined(__EMSCRIPTEN__)
    g_workers = 0;
#else
    const char* e = getenv("FNV_CULL_WORKERS");
    g_workers = e && *e ? atoi(e) : 3;
    if (g_workers < 0) g_workers = 0;
    if (g_workers > 8) g_workers = 8;
    for (int i = 0; i < g_workers; ++i) fnv_host_spawn(worker, nullptr);
    char line[96];
    snprintf(line, sizeof line, "[native] shadow-light culling on %d worker threads\n", g_workers);
    fnv_host_log(line);
#endif
    return g_workers;
}

Stat g_stat_par{"ShadowSceneLight::ParseObjectAddFrustum 00b9f5b0 (parallel)"};

void poaf_parallel(FnvCpu& s, const uint32_t self, const uint32_t obj)
{
    Pool& p = g_pool;
    const uint32_t mask = M32(self + 0x1a4);
    std::vector<Item> items;
    items.reserve(256);
    // the top levels: deepen the split until there are enough subtrees to share out
    Walk w{self, M32(self + 0x128), &items, nullptr, 1, 0};
    for (;;)
    {
        items.clear();
        w.ntasks = 0;
        if (!walk(w, obj, mask, 0)) { poaf_serial(s, self, obj); return; }
        if (w.ntasks >= 24 || w.split >= 4 || w.ntasks == 0) break;
        ++w.split;
    }
    if (w.ntasks > Pool::kMaxTasks) { poaf_serial(s, self, obj); return; }
    p.self = self;
    p.excl = w.excl;
    for (const Item& it : items)
        if (it.task >= 0)
        {
            Task& t = p.tasks[it.task];
            t.obj = it.obj;
            t.mask = it.mask;
            t.state.store(0, std::memory_order_relaxed);
        }
    p.ntasks.store(w.ntasks, std::memory_order_release);
    p.next.store(0, std::memory_order_release);
    if (w.ntasks > 1 && workers() > 0)
    {
        p.gen.fetch_add(1, std::memory_order_acq_rel);
        if (p.sleepers.load()) { std::lock_guard<std::mutex> lk(p.m); p.cv.notify_all(); }
    }
    take_tasks(p);
    std::vector<uint32_t> rec;
    if (check_on()) rec.reserve(1024);
    // the 0x00b9f480 calls, in the original order (check mode: the sequence only)
    auto add = [&](uint32_t g) { if (check_on()) rec.push_back(g); else add_geom(s, self, g); };
    for (const Item& it : items)
    {
        if (it.task < 0) { add(it.obj); continue; }
        Task& t = p.tasks[it.task];
        int st;
        while (!(st = t.state.load(std::memory_order_acquire))) {}
        if (st == 1) { for (uint32_t g : t.out) add(g); continue; }
        // an unknown virtual target below: this subtree the original way, from the mask it was reached with
        if (check_on()) { rec.push_back(0xffffffffu); continue; }
        M32(self + 0x1a4) = it.mask;
        poaf_serial(s, self, it.obj);
        M32(self + 0x1a4) = mask;
    }
    while (p.busy.load(std::memory_order_acquire)) {}
    p.ntasks.store(0, std::memory_order_release);
    if (check_on())
    {
        std::vector<uint32_t> real;
        g_rec = &real;
        poaf_serial(s, self, obj);
        g_rec = nullptr;
        const bool unknown = std::find(rec.begin(), rec.end(), 0xffffffffu) != rec.end();
        char d[160];
        snprintf(d, sizeof d, "root %08x: %zu geometry in parallel, %zu the original way%s", obj, rec.size(), real.size(),
                 unknown ? " (a subtree with an unknown virtual target)" : "");
        report(g_stat_par, unknown || rec == real, d);
    }
    M32(self + 0x1a4) = mask;
}

bool parallel_on()
{
    static const bool on = [] { const char* e = getenv("FNV_PAR_CULL"); return !(e && *e == '0'); }();
    return on;
}

} // namespace

void f_00b9f5b0(FnvCpu& s_)
{
    FNV_ENTER(0x00b9f5b0u);
    FnvCpu& s = s_;
    const uint32_t obj = M32(s.esp + 4);
    if (parallel_on()) poaf_parallel(s, s.ecx, obj);
    else poaf_serial(s, s.ecx, obj);
    s.esp += 8;
    FNV_PROF_LEAVE();
}
