// Hook: NiAVObject::Cull 0x00a59e00 -> the native scene culling walk (include/fnvg/cull.h). Slice 3a.
//
// Natively: Cull, BSCullingProcess::Process 0x00c4ee90 (except its compound-frustum path), NiCullingProcess::DoCulling
// 0x00a694e0 with NiBound::WhichSide 0x004b6100 and GetWorldBound 0x0043d450 inline, and NiNode::OnVisible
// 0x00a5dbe0, which recurses natively with no guest-stack frames. Every other OnVisible (fade nodes, geometry ->
// culler->Append, multibound and tree nodes...) and the compound path are called as guest code, with the arguments,
// stack layout and return addresses the original uses. They call Cull for their children, which comes back here.
//
// Registers: Cull's callers include a virtual function that returns right after the call
// (tools/dead_after_call.py 00a59e00), so eax/ecx/edx and c0/c2/c3 are reproduced exactly as the original's
// instructions leave them on every path; esp after `ret 4`; ebx/esi/edi/ebp kept. The stack slots the original
// writes below its final esp (frames, the argument slot Cull overwrites) are dead and not reproduced.
//
// FNV_NATIVE_CHECK=1 (in game): before each object, the lifted Process 0x00c4ee90 is asked the same question on the
// same state, with the object's vtable pointer swapped for a copy whose OnVisible slot records instead of acting.
// So the lifted decision logic runs with no side effects. Whether OnVisible is called, and with which plane mask, must
// match the native decision. Registers and memory are checked offline (tests/lifted/check_cull.cpp).
#include "fnv_hook.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <chrono>
#include <mutex>
#include <utility>
#include <vector>

#include "fnvg/cull.h"
#include "guest_heap.h"

void fo_00a59e00(FnvCpu& s);   // the lifted original (tools/hook_overlay.py)
// hook/census/ssn_census.cpp (a measuring build only): weak, so normal builds have none
extern std::atomic<uint64_t> g_ssn_culls_children __attribute__((weak)), g_ssn_culls_always __attribute__((weak)),
    g_ssn_culls_total __attribute__((weak));
extern std::atomic<int> g_ssn_active __attribute__((weak));
#define g_ssn_census_on (&g_ssn_active != nullptr)

FNV_HOOK(00a59e00, "NiAVObject::Cull (scene culling walk)");

void ssn_portal(FnvCpu& s, uint32_t culler);   // ShadowSceneNode::OnVisible with a portal graph (slice 3f, below)

namespace {

using GA = fnvg::gaddr;        // (the recomp's headers have a function named gaddr)
namespace cu = fnvg::cull;
namespace off = fnvg::cull::off;

cu::Regs regs(const FnvCpu& s) { return {s.eax, s.ecx, s.edx, s.c0, s.c2, s.c3}; }
void put(FnvCpu& s, const cu::Regs& r)
{
    s.eax = r.eax; s.ecx = r.ecx; s.edx = r.edx;
    s.c0 = r.c0; s.c2 = r.c2; s.c3 = r.c3;
}
uint32_t fsw(const FnvCpu& s) { return (uint32_t)((s.c0 << 8) | (s.c2 << 10) | (((8 - s.depth) & 7) << 11) | (s.c3 << 14)); }

void cull(FnvCpu& s, GA culler, uint32_t ret);
void check_object(FnvCpu& s, GA culler, GA obj);

// a guest call the original makes: push the argument and the return address, dispatch (the callee pops both)
GA g_walk_culler;                                           // the culler of the walk in progress (effect log)
uint32_t g_walk_base;                                       // the esp the logged walk started at (effects' esp offsets)
int g_effects_quiet;                                        // > 0 inside a guest call or a deferred fade node
void log_effect(int kind, uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e, uint32_t f = 0, uint32_t esp = 0);
void guest_call1(FnvCpu& s, GA target, uint32_t arg, uint32_t ret)
{
    if (g_walk_culler)
        log_effect(1, target, s.ecx, arg, ret, M32(g_walk_culler + off::kPlaneMask), M32(g_walk_culler + off::kCullMode),
                   s.esp);
    PUSH(arg);
    PUSH(ret);
    ++g_effects_quiet;                                      // what the guest does inside is one effect, as recorded
    FNV_DISPATCH(s, target);
    --g_effects_quiet;
}

// NiNode::OnVisible 0x00a5dbe0, s.ecx = the node
void node_on_visible(FnvCpu& s, GA culler)
{
    const fnvg::Mem m = fnvhook::mem();
    const GA node = s.ecx;
    cu::Regs r = regs(s);
    const bool zero = cu::zero_bound(m, node, r);
    put(s, r);
    if (r.eax) s.eax = (r.eax & 0xffff0000u) | fsw(s);    // fnstsw ax
    if (zero) return;
    const uint32_t n = M16(node + off::kChildCount);
    s.esp -= 16;                                            // push edi, ebx, esi, ebp: the original's frame (below)
    for (uint32_t i = 0; i < n; ++i)
    {
        s.eax = M32(node + off::kChildren);
        s.ecx = M32(s.eax + 4 * i);
        if (s.ecx) cull(s, culler, 0x00a5dc23u);
    }
    s.esp += 16;
}

// ---- BSFadeNode::OnVisible 0x00b4e490 (slice 3b) -------------------------------------------------------------------
// A literal transcription of the lifted code: x87 arithmetic in double, rounded where the exe stores a float, every
// compare's c0/c2/c3 and every fnstsw's status word (its TOP field depends on the live x87 depth) into eax, and ecx/edx
// as the original's instructions leave them. The helpers stay guest calls (0x00b6bb30 RecursiveSetPropertyFadeAlpha,
// 0x00b4df80 GetMaxAlpha, 0x0043b300 IsKindOf, 0x00b63500 RenderBound, 0x00b63090 DispatchBatchRenderer), except
// the float min/max leaves 0x0040ebd0/0x00404010 (inline, with their own compare and fnstsw) and the CRT sqrt the
// recomp already inlines. The children: native NiNode::OnVisible.
struct X87
{
    FnvCpu& s;
    double v[8];
    int n = 0;                                              // live items above the entry depth
    void push(double x) { v[n++] = x; }
    double pop() { return v[--n]; }
    double& st(int i) { return v[n - 1 - i]; }
    void fcom(double a, double b)                           // FCOM(a, b): a is ST(0)
    {
        if (a != a || b != b) s.c3 = s.c2 = s.c0 = 1;
        else { s.c3 = a == b; s.c2 = 0; s.c0 = a < b; }
    }
    void fnstsw() { s.eax = (s.eax & 0xffff0000u) | (uint32_t)((s.c0 << 8) | (s.c2 << 10) | (((8 - (s.depth + n)) & 7) << 11) | (s.c3 << 14)); }
    uint32_t ah() const { return (s.eax >> 8) & 0xffu; }
};
inline bool parity_even(uint32_t x) { return !__builtin_parity(x & 0xffu); }
inline double f32(GA a) { return (double)MF(a); }
inline float r32(double d) { return (float)d; }

// the min/max leaves (cdecl, two floats, result in st0 rounded to float): min = b if b <= a or unordered, else a;
// max = a if b < a (ordered), else b. Each compares b with a (fcompp) and stores the status word in eax.
double fmin_leaf(X87& x, float a, float b)
{
    x.fcom((double)b, (double)a);
    x.fnstsw();
    return (double)((x.ah() & 0x41) ? b : a);
}
double fmax_leaf(X87& x, float a, float b)
{
    x.fcom((double)b, (double)a);
    x.fnstsw();
    return (double)(parity_even(x.ah() & 0x05) ? b : a);
}

constexpr GA kFadeOnVisibleFn = 0x00b4e490u;
constexpr GA kFadeEnabled = 0x011ad7b4u, kFadeMults = 0x011ad7b8u, kFadeInRate = 0x011ad7e4u, kFadeOutRate = 0x011ad7e8u;
constexpr GA kFadeInThresh = 0x011ad7ecu, kFadeOutThresh = 0x011ad7f0u, kFadeDistScale = 0x011ad7f4u;
constexpr GA kFadeMaxStep = 0x011ad7f8u, kFrameTime = 0x011f63a0u, kFrameCounter = 0x011f9138u;
constexpr GA kShaderManager = 0x011f4748u, kAccumRTTI = 0x011fa000u, kConstTwoTenths = 0x0101df44u;
constexpr GA kConst600 = 0x0101786cu;

// cdecl RecursiveSetPropertyFadeAlpha(node, alpha)
void set_fade_alpha(FnvCpu& s, GA node, float alpha, uint32_t ret)
{
    uint32_t bits;
    memcpy(&bits, &alpha, 4);
    PUSH(bits);
    PUSH(node);
    PUSH(ret);
    ++g_effects_quiet;
    FNV_DISPATCH(s, 0x00b6bb30u);
    --g_effects_quiet;
    s.esp += 8;                                             // add esp, 8
}

// How the fade code reaches memory and the guest (template parameter P of fade_on_visible_t):
//   r32/w32/rf/wf    the fields it changes (flags 0x30, last fade 0xb4, current fade 0xb8, frame stamp 0xc8)
//   fade_alpha       RecursiveSetPropertyFadeAlpha(node, alpha) 0x00b6bb30
//   max_alpha        GetMaxAlpha 0x00b4df80's result
//   children         NiNode::OnVisible on the node's children
// The serial policy is memory and guest calls (and, in check mode, a log of its effects); the parallel walk's record
// policy keeps the writes in an overlay and turns every effect into an event (slice 3c).
// An effect: kind, then six words. Kinds: 1 guest call (target, ecx, argument, return address, plane mask, cull
// mode), 2 field write (address, value), 3 property fade alpha (node, alpha bits, return address), 4 deferred fade
// node (node, plane mask, cull mode), 5 a task's events (task index), 7/8 begin/end of a multibound node the record
// walk did natively (7: node, return address, plane mask, cull mode, shape, tested | result << 1): in a comparison
// with the serial walk, which calls the original for these, the group stands for that one guest call.
// The eighth word: where the serial walk's esp is at the effect, as bytes below the walk's starting esp (kinds 1 and 3:
// before the call's pushes; 4 and 14: at the callee's entry, [esp] = return address; 7: as 1), so replay makes
// each guest call at the original's esp (stack objects and /GS cookies see the same addresses). Kinds 13 and-mask
// write (address, mask), 14 a ShadowSceneNode with a portal graph (node, culler, return address, plane mask, cull
// mode), both slice 3f.
constexpr size_t kEv = 8;                                   // words per effect
struct EffectLog
{
    std::vector<uint32_t> v;
};
EffectLog* g_effects;                                       // check mode: the serial walk's effects, for comparison
void log_effect(int kind, uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e, uint32_t f, uint32_t esp)
{
    if (g_effects && !g_effects_quiet)
        g_effects->v.insert(g_effects->v.end(), {(uint32_t)kind, a, b, c, d, e, f, esp ? g_walk_base - esp : 0});
}
struct SerialFade
{
    uint32_t r32(GA a) { return M32(a); }
    void w32(GA a, uint32_t v) { M32(a) = v; log_effect(2, a, v, 0, 0, 0); }
    float rf(GA a) { return MF(a); }
    void wf(GA a, float v) { uint32_t u; memcpy(&u, &v, 4); w32(a, u); }
    void fade_alpha(FnvCpu& s, GA node, float alpha, uint32_t ret)
    {
        uint32_t u;
        memcpy(&u, &alpha, 4);
        log_effect(3, node, u, ret, 0, 0, 0, s.esp);
        set_fade_alpha(s, node, alpha, ret);
    }
    float max_alpha(FnvCpu& s, GA node)
    {
        PUSH(0x00b4e777u);
        FNV_DISPATCH(s, 0x00b4df80u);                        // result in st0
        const float v = (float)s.st[s.depth - 1];
        s.depth -= 1;
        return v;
    }
    void children(FnvCpu& s, GA node, GA culler)
    {
        s.esp -= 8;                                         // push culler; call NiNode::OnVisible
        node_on_visible(s, culler);
        s.esp += 8;
    }
};

// the fade-in step (both copies in the exe): cur = min(1, min(frametime / in_rate, max_step) + cur), and the
// fade alpha set; returns with the compare of 1 against the new value done
template <class P> void fade_in_step(FnvCpu& s, X87& x, GA node, uint32_t ret1, P& p)
{
    const float q = r32(f32(kFrameTime) / f32(kFadeInRate));
    const double m1 = fmin_leaf(x, q, MF(kFadeMaxStep));
    const float t = r32(m1 + (double)p.rf(node + 0xb8));
    const float v = r32(fmin_leaf(x, 1.0f, t));
    p.wf(node + 0xb8, v);
    p.fade_alpha(s, node, v, ret1);
    p.wf(node + 0xb4, p.rf(node + 0xb8));
    x.fcom(1.0, (double)p.rf(node + 0xb8));
    x.fnstsw();
    if (!parity_even(x.ah() & 0x41)) p.w32(node + 0x30, p.r32(node + 0x30) | 0x4000);
}

// s.ecx = the fade node, the culler is the argument
template <class P> void fade_on_visible_t(FnvCpu& s, GA culler, P& p, bool* special = nullptr)
{
    struct Frame { FnvCpu& s; uint32_t esp; Frame(FnvCpu& c) : s(c), esp(c.esp) { s.esp -= 0x18; } ~Frame() { s.esp = esp; } } frame(s);
    X87 x{s, {}, 0};
    const GA node = s.ecx;
    auto recurse = [&](uint32_t) {                          // push culler; mov ecx, esi; call NiNode::OnVisible
        s.ecx = node;
        p.children(s, node, culler);
    };
    if (!M8(kFadeEnabled))
    {
        s.edx = culler;                                     // L_00b4ea03
        recurse(0x00b4ea0fu);
        return;
    }
    s.ecx = p.r32(node + 0x30);
    s.eax = s.ecx >> 15;
    if (s.eax & 1)
    {
        s.edx = culler;
        recurse(0x00b4ea0fu);
        return;
    }
    s.eax = M32(node + 0xc4);
    if (s.eax == 6)
    {
        s.ecx >>= 14;
        if (!(s.ecx & 1)) fade_in_step(s, x, node, 0x00b4e52du, p);
        s.ecx = culler;
        recurse(0x00b4e55eu);
        return;
    }
    // L_00b4e565
    const float fmult = MF(kFadeMults + 4 * s.eax);
    s.edx = culler;
    s.esp -= 8;                                             // push ebx; push edi (popped before the return)
    const GA cam = M32(culler + 0x0c);
    x.push(0.0);
    x.push((double)fmult);
    x.fcom(x.st(0), x.st(1));
    x.fnstsw();
    x.st(1) = x.st(0);                                      // fstp st(1)
    x.pop();
    x.push(1.0);
    float dist_scale;
    if (!(x.ah() & 0x41))
    {
        x.pop();                                            // fstp st(0)
        dist_scale = r32(f32(cam + 0x110) / x.pop());       // fdivr; fstp
    }
    else
    {
        x.st(1) = x.st(0);                                  // L_00b4e59a: fstp st(1) -> st0 = 1
        x.pop();
        s.ecx |= 0x4000;
        dist_scale = MF(kConstTwoTenths);
        p.w32(node + 0x30, s.ecx);
        p.wf(node + 0xb8, r32(x.st(0)));
        p.wf(node + 0xb4, r32(x.pop()));
        p.fade_alpha(s, node, p.rf(node + 0xb8), 0x00b4e5cbu);
    }
    // L_00b4e5ce: distance to the camera, times the scale
    const float d0 = r32(f32(node + 0x8c) - f32(cam + 0x8c));
    const float d1 = r32(f32(node + 0x90) - f32(cam + 0x90));
    const float d2 = r32(f32(node + 0x94) - f32(cam + 0x94));
    const float len2 = r32(((double)d1 * (double)d1 + (double)d0 * (double)d0) + (double)d2 * (double)d2);
    const float len = r32(sqrt((double)len2));
    const float fdist = r32((double)len * (double)dist_scale);
    float fade = 1.0f;
    x.push(1.0);                                            // fld1; fst [fade]
    const double k = f32(kFadeDistScale);
    const float fnear = r32(f32(node + 0xac) * k);
    x.push(k);
    x.push((double)fdist);
    x.push((double)fnear);
    x.fcom(x.st(0), x.st(1));
    x.fnstsw();
    if (!parity_even(x.ah() & 0x05))                        // near < dist
    {
        const double dn = (double)fdist - (double)fnear;
        const float ffar = r32(k * f32(node + 0xb0));
        const double q = dn / ((double)ffar - (double)fnear);
        x.n -= 3;                                           // fnear, fdist, k consumed; st0 = 1
        fade = r32(1.0 - q);
    }
    else
        x.n -= 3;                                           // L_00b4e688: three pops; st0 = 1
    // L_00b4e68e
    s.eax = M32(node + 0xc4);
    if (s.eax == 10)
    {
        s.ecx = p.r32(node + 0x30) >> 28;
        fade = (s.ecx & 1) ? r32(x.st(0)) : 0.0f;
    }
    x.push((double)fade);                                   // L_00b4e6b0: fld fade (st1 = 1)
    if (s.eax == 8) x.n -= 2;
    else
    {
        s.edx = M32(kFrameCounter) + 0xffffffecu;
        if ((int32_t)p.r32(node + 0xc8) >= (int32_t)s.edx) x.n -= 2;
        else
        {
            x.fcom(f32(kConst600), f32(node + 0xbc));
            x.fnstsw();
            if (x.ah() & 0x41) x.n -= 2;
            else
            {
                x.push(f32(kFadeInThresh));
                x.fcom(x.st(0), x.st(1));
                x.pop();
                x.fnstsw();
                bool on;
                if (!parity_even(x.ah() & 0x05)) { x.pop(); on = true; }          // L_00b4e73a
                else
                {
                    s.eax = p.r32(node + 0x30) >> 14;
                    if (s.eax & 1)
                    {
                        x.push(f32(kFadeOutThresh));
                        x.fcom(x.st(0), x.st(1));
                        x.n -= 2;
                        x.fnstsw();
                        on = !parity_even(x.ah() & 0x05);
                        if (!on) x.pop();                   // jmp L_00b4e716
                    }
                    else { x.pop(); x.pop(); on = false; }  // L_00b4e714, L_00b4e716
                }
                if (on)
                {
                    p.fade_alpha(s, node, r32(x.pop()), 0x00b4e746u);
                    p.wf(node + 0xb8, 1.0f);
                    p.w32(node + 0x30, p.r32(node + 0x30) | 0x4000);
                    p.wf(node + 0xb4, 1.0f);
                }
                else
                {
                    p.fade_alpha(s, node, 0.0f, 0x00b4e724u);
                    p.wf(node + 0xb8, 0.0f);
                    p.w32(node + 0x30, p.r32(node + 0x30) & 0xffffbfffu);
                    p.wf(node + 0xb4, 0.0f);
                }
            }
        }
    }
    // L_00b4e764
    s.ecx = M32(kFrameCounter);
    p.w32(node + 0xc8, s.ecx);
    s.ecx = node;
    const float target = p.max_alpha(s, node);              // GetMaxAlpha 0x00b4df80 (result in st0, rounded)
    s.ecx = p.r32(node + 0x30);
    x.push((double)target);
    s.ecx >>= 14;
    bool queued = false;                                    // bl
    s.ecx = (s.ecx & 0xffffff00u) | (s.ecx & 1u);
    const bool faded_in = s.ecx & 0xff;
    bool done = false;
    if (faded_in)
    {
        x.push(0.0);
        x.fcom(x.st(0), x.st(1));
        x.pop();
        x.fnstsw();
        if (!parity_even(x.ah() & 0x05))                    // 0 < target
        {
            x.push(1.0);
            x.fcom(x.st(0), x.st(1));
            x.n -= 2;
            x.fnstsw();
            if (!(x.ah() & 0x41))                           // target < 1: the special alpha group
            {
                s.edx = M32(kShaderManager);
                const GA accum = M32(s.edx + 8);
                PUSH(accum);
                PUSH(kAccumRTTI);
                PUSH(0x00b4e7b6u);
                FNV_DISPATCH(s, 0x0043b300u);               // IsKindOf (cdecl)
                s.esp += 8;
                if (s.eax & 0xff)
                {
                    s.eax = M32(node + 0x20);
                    if (!s.eax) s.eax = cu::kDefaultBound;
                    PUSH(1u);
                    PUSH(s.eax);
                    s.ecx = accum;
                    PUSH(0x00b4e7d7u);
                    FNV_DISPATCH(s, 0x00b63500u);           // RenderBound (thiscall, ret 8)
                    queued = true;
                    p.fade_alpha(s, node, target, 0x00b4e7e7u);
                    p.wf(node + 0xb8, target);
                    p.wf(node + 0xb4, target);
                }
                done = true;
            }
        }
        else x.pop();                                       // L_00b4e7ff
    }
    else x.pop();                                           // L_00b4e7ff
    if (!done)
    {
        // L_00b4e801: stack (fade, in_thresh)
        x.push(f32(kFadeInThresh));
        x.push((double)fade);
        bool step_in = false;
        bool to_8e0 = false;
        if (!faded_in)
        {
            x.fcom(x.st(0), x.st(1));
            x.fnstsw();
            if (!(x.ah() & 0x41)) step_in = true;           // fade > in_thresh
        }
        if (!step_in)
        {
            x.push(0.0);                                    // L_00b4e818
            x.fcom(x.st(0), (double)p.rf(node + 0xb8));
            x.fnstsw();
            if (parity_even(x.ah() & 0x05)) to_8e0 = true;  // 0 >= cur
            else
            {
                x.push(1.0);
                x.fcom(x.st(0), (double)p.rf(node + 0xb8));
                x.pop();
                x.fnstsw();
                if (x.ah() & 0x41) to_8e0 = true;           // 1 <= cur
                else
                {
                    std::swap(x.st(0), x.st(2));            // fxch st(2): (in_thresh, fade, 0)
                    x.fcom(x.st(0), x.st(1));
                    x.pop();
                    x.fnstsw();
                    if (parity_even(x.ah() & 0x05)) goto L_8e0;   // in_thresh >= fade: stack (fade, 0)
                    step_in = true;
                }
            }
            if (to_8e0)
            {
                x.st(2) = x.st(0);                          // L_00b4e8de: fstp st(2) -> (fade, 0)
                x.pop();
            }
        }
        if (step_in)
        {
            x.n -= 2;                                       // L_00b4e84d
            fade_in_step(s, x, node, 0x00b4e8b0u, p);
            goto L_9be;
        }
    L_8e0:
        {
            // stack (fade, X)
            x.push(f32(kFadeOutThresh));
            bool step_out = false;
            if (faded_in)
            {
                x.fcom(x.st(0), x.st(1));
                x.fnstsw();
                if (!(x.ah() & 0x41)) { x.n -= 3; step_out = true; }   // out_thresh > fade: L_00b4e928
            }
            if (!step_out)
            {
                x.push(1.0);                                // L_00b4e8f3
                x.fcom(x.st(0), (double)p.rf(node + 0xb8));
                x.pop();
                x.fnstsw();
                if (x.ah() & 0x41) x.n -= 3;                // 1 <= cur: L_00b4e9b8, L_00b4e9ba
                else
                {
                    std::swap(x.st(0), x.st(2));            // fxch st(2): (X, fade, out_thresh)
                    x.fcom(x.st(0), (double)p.rf(node + 0xb8));
                    x.pop();
                    x.fnstsw();
                    if (parity_even(x.ah() & 0x05)) x.n -= 2;   // 0 >= cur: L_00b4e9ba
                    else
                    {
                        x.fcom(x.st(0), x.st(1));           // fade vs out_thresh
                        x.n -= 2;
                        x.fnstsw();
                        step_out = !parity_even(x.ah() & 0x05);   // fade < out_thresh
                    }
                }
            }
            if (step_out)
            {
                // L_00b4e92e: cur = max(0, cur - min(frametime / out_rate, max_step))
                const double cur = (double)p.rf(node + 0xb8);
                const float q = r32(f32(kFrameTime) / f32(kFadeOutRate));
                const double m1 = fmin_leaf(x, q, MF(kFadeMaxStep));
                const float r = r32(cur - m1);
                const float v = r32(fmax_leaf(x, 0.0f, r));
                p.wf(node + 0xb8, v);
                p.fade_alpha(s, node, v, 0x00b4e995u);
                p.wf(node + 0xb4, p.rf(node + 0xb8));
                x.fcom(0.0, (double)p.rf(node + 0xb8));
                x.fnstsw();
                if (!(x.ah() & 0x01)) p.w32(node + 0x30, p.r32(node + 0x30) & 0xffffbfffu);
            }
        }
    }
L_9be:
    x.push(0.0);
    x.fcom(0.0, (double)p.rf(node + 0xb8));
    x.fnstsw();
    if (!parity_even(x.ah() & 0x05))                        // 0 < cur
    {
        x.fcom(0.0, (double)target);
        x.pop();
        x.fnstsw();
        if (parity_even(x.ah() & 0x44))                     // target != 0
        {
            s.eax = culler;
            recurse(0x00b4e9e4u);
        }
    }
    else x.pop();
    if (special) *special = queued;
    if (queued)
    {
        s.ecx = M32(M32(kShaderManager) + 8);
        PUSH(0x00b4e9fcu);
        FNV_DISPATCH(s, 0x00b63090u);                       // DispatchBatchRenderer
    }
}

void fade_on_visible(FnvCpu& s, GA culler, bool* special = nullptr)
{
    SerialFade p;
    fade_on_visible_t(s, culler, p, special);
}

// FNV_FADE_NATIVE=0: fade nodes the original way (A/B, bisecting)
bool fade_native()
{
    static const bool on = [] { const char* e = fnvhook::env("FNV_FADE_NATIVE"); return !(e && *e == '0'); }();
    return on;
}

// FNV_NATIVE_CHECK=1: after the native call, the lifted BSFadeNode::OnVisible runs on the state the native call
// started from, its children hidden (child count 0 for the call, so nothing below runs twice); its fade state (flags,
// current/last fade, frame stamp) must equal the native run's, and the original's result is the one kept. When the
// native call took the special alpha-group path (accumulator RenderBound/Dispatch, which cannot be repeated) the
// node is not checked; if the native code were wrong about that path, the lifted run would take it and differ.
fnvhook::Stat g_stat_fade{"BSFadeNode::OnVisible 00b4e490 (fade state vs lifted)"};
fnvhook::Stat g_stat_fade_skip{"BSFadeNode::OnVisible 00b4e490 not checked (special alpha path)"};
struct FadeState
{
    uint32_t flags, cur, last, frame;
    bool operator==(const FadeState& o) const { return flags == o.flags && cur == o.cur && last == o.last && frame == o.frame; }
};
FadeState fade_state(GA n) { return {M32(n + 0x30), M32(n + 0xb8), M32(n + 0xb4), M32(n + 0xc8)}; }
void put_fade_state(GA n, const FadeState& f)
{
    M32(n + 0x30) = f.flags; M32(n + 0xb8) = f.cur; M32(n + 0xb4) = f.last; M32(n + 0xc8) = f.frame;
}
void fade_checked(FnvCpu& s, GA node, GA culler)
{
    const FadeState before = fade_state(node);
    bool special = false;
    fade_on_visible(s, culler, &special);
    if (special) { fnvhook::report(g_stat_fade_skip, true, ""); return; }
    const FadeState native = fade_state(node);
    const FnvCpu keep = s;
    put_fade_state(node, before);
    const uint16_t kids = M16(node + 0xa6);
    M16(node + 0xa6) = 0;
    s.ecx = node;
    PUSH(culler);
    PUSH(0x00a69561u);
    FNV_DISPATCH(s, kFadeOnVisibleFn);
    M16(node + 0xa6) = kids;
    const FadeState lifted = fade_state(node);
    s = keep;
    char d[200] = "";
    if (!(native == lifted))
        snprintf(d, sizeof d, "node %08x: flags %08x/%08x cur %08x/%08x last %08x/%08x frame %u/%u", node, native.flags,
                 lifted.flags, native.cur, lifted.cur, native.last, lifted.last, native.frame, lifted.frame);
    fnvhook::report(g_stat_fade, native == lifted, d);
}

// Whether a worker can know GetMaxAlpha 0x00b4df80's answer for this node without calling the guest: no custom
// function (1.0), or the game's MaxAlphaCallback 0x0086a050 on a node whose user data (+0xcc) is missing or whose
// +0x100 virtual is 0x0047c850 ("return false": not an actor) -> 1.0. The census on the Ultra crowd benchmark: 99.2%
// of calls; actors (+0x100 = 0x008d0360) read their process state and are walked serially at replay.
constexpr GA kMaxAlphaFn = 0x011f9134u, kMaxAlphaCallback = 0x0086a050u, kRefNotActor = 0x0047c850u;
bool native_max_alpha(GA node)
{
    const GA fn = M32(kMaxAlphaFn);
    if (!fn) return true;
    if (fn != kMaxAlphaCallback) return false;
    const GA user = M32(node + 0xcc);
    return !user || M32(M32(user) + 0x100) == kRefNotActor;
}

// diagnostics: multibound nodes the serial walk leaves to the original (outside the parallel walk), counted, logged at
// powers of two with the share whose walk started at the main scene's cull
std::atomic<uint64_t> g_serial_mb{0};
uint32_t g_walk_root_ret;                                   // the return address of the outermost Cull in progress
void count_serial_mb(uint32_t)
{
    const uint64_t n = ++g_serial_mb;
    if ((n & (n - 1)) == 0 && n >= 4096)
    {
        char line[160];
        snprintf(line, sizeof line, "[fnv-native] multibound nodes walked serially (outside the parallel walk): %llu\n",
                 (unsigned long long)n);
        fnv_host_log(line);
    }
}

// ---- ShadowSceneNode::OnVisible 0x00b5f9b0 outdoors (slice 3e) -------------------------------------------------------
// No portal graph (this+0x1e0 == 0): PreOnVisible 0x00b5e870(culler); a reference on the accumulator (0x00b4f5c0,
// refcount +4 through InterlockedIncrement, taken again when the count is then 1); NiNode::OnVisible(culler) on its
// children; the reference released (DeleteThis, vtable +4, at 0). Its frame: an SEH registration (fs:[0] = esp+0xc8
// while it runs) and a /GS cookie ([0x011c16bc] ^ esp) that ends in ecx. The registers it leaves: eax = the release's
// count (or DeleteThis's), ecx = the cookie, edx as the children (or DeleteThis) left it.
constexpr GA kShadowSceneOnVisibleFn = 0x00b5f9b0u, kShadowScenePreOnVisible = 0x00b5e870u, kGetAccumulator = 0x00b4f5c0u;
constexpr GA kSecurityCookie = 0x011c16bcu, kIatInterlockedIncrement = 0x00fdf1c0u;
bool ssn_native()
{
    static const bool on = [] { const char* e = fnvhook::env("FNV_SSN_NATIVE"); return !(e && *e == '0'); }();
    return on;
}
bool ssn_outdoors(GA node) { return ssn_native() && !M32(node + 0x1e0); }

void ssn_on_visible(FnvCpu& s, GA culler)
{
    const GA node = s.ecx;
    const uint32_t e = s.esp;                               // entry: [e] return address, [e+4] the culler
    const uint32_t seh_prev = M32(s.fs_base);
    M32(e - 4) = 0xffffffffu;                               // the SEH record: try level, handler, previous
    M32(e - 8) = 0x00f27a16u;
    M32(e - 12) = seh_prev;
    const uint32_t cookie = M32(kSecurityCookie) ^ (e - 0xd0);
    M32(e - 0xd4) = cookie;
    M32(s.fs_base) = e - 0x0c;
    s.esp = e - 0xd4;
    guest_call1(s, kShadowScenePreOnVisible, culler, 0x00b5f9ecu);   // ecx = node
    PUSH(0x00b5f9f1u);
    FNV_DISPATCH(s, kGetAccumulator);
    const GA accum = s.eax;
    log_effect(11, node, 0, 0, 0, 0, 0, s.esp);
    const GA inc = M32(kIatInterlockedIncrement);
    if (accum)
    {
        PUSH(accum + 4);
        PUSH(0x00b5fa07u);
        FNV_DISPATCH(s, inc);
    }
    s.ecx = M32(accum + 4);
    s.eax = accum + 4;
    M32(e - 4) = 0;                                         // try level 0
    if (s.ecx == 1)
    {
        PUSH(s.eax);
        PUSH(0x00b5fa20u);
        FNV_DISPATCH(s, inc);
    }
    s.ecx = node;                                           // L_00b5fd19: push ebx; mov ecx, ebp; call
    s.esp -= 8;
    node_on_visible(s, culler);
    s.esp += 8;
    M32(e - 4) = 0xffffffffu;
    s.eax = __atomic_sub_fetch((uint32_t*)FNV_G(accum + 4), 1u, __ATOMIC_SEQ_CST);   // the inlined InterlockedDecrement
    log_effect(12, node, 0, 0, 0, 0, 0, s.esp);
    if (!s.eax)
    {
        s.edx = M32(accum);
        s.eax = M32(s.edx + 4);
        s.ecx = accum;
        PUSH(0x00b5fd43u);
        FNV_DISPATCH(s, s.eax);                             // DeleteThis
    }
    M32(s.fs_base) = seh_prev;
    s.ecx = cookie;                                         // pop ecx
    s.esp = e;
}

// the OnVisible call sites: s.ecx = the object; native for NiNode and BSFadeNode, else the guest's
void on_visible(FnvCpu& s, GA obj, GA culler, GA target, uint32_t ret)
{
    struct Call { FnvCpu& s; bool on; Call(FnvCpu& c, bool o) : s(c), on(o) { if (on) s.esp -= 8; } ~Call() { if (on) s.esp += 8; } };
    const bool native_target = target == cu::kNodeOnVisibleFn || (target == kFadeOnVisibleFn && fade_native()) ||
                               (target == kShadowSceneOnVisibleFn && ssn_native());
    Call call(s, native_target);                            // push culler; call: as the callee's frame starts
    if (target == cu::kNodeOnVisibleFn) node_on_visible(s, culler);
    else if (target == kShadowSceneOnVisibleFn && ssn_outdoors(obj)) ssn_on_visible(s, culler);
    else if (target == kShadowSceneOnVisibleFn && ssn_native())
    {
        // with a portal graph: one effect (kind 14) in the walk's log; its own walks are checked inside
        log_effect(14, obj, culler, ret, M32(culler + off::kPlaneMask), M32(culler + off::kCullMode), 0, s.esp);
        ++g_effects_quiet;
        ssn_portal(s, culler);
        --g_effects_quiet;
    }
    else if (target == kFadeOnVisibleFn && fade_native())
    {
        const bool deferred = g_effects && !native_max_alpha(obj);
        if (deferred)
        {
            log_effect(4, obj, M32(culler + off::kPlaneMask), M32(culler + off::kCullMode), 0, 0, 0, s.esp);
            ++g_effects_quiet;
        }
        if (fnvhook::check_on()) fade_checked(s, obj, culler);
        else fade_on_visible(s, culler);
        if (deferred) --g_effects_quiet;
    }
    else
    {
        if (target == cu::kMultiBoundOnVisibleFn) count_serial_mb(ret);
        guest_call1(s, target, culler, ret);
    }
    (void)obj;
}

// NiCullingProcess::DoCulling 0x00a694e0, s.ecx = the culler
void do_culling(FnvCpu& s, GA obj)
{
    const fnvg::Mem m = fnvhook::mem();
    const GA culler = s.ecx;
    cu::Regs r = regs(s);
    const bool zero = cu::zero_bound(m, obj, r);
    put(s, r);
    if (r.eax) s.eax = (r.eax & 0xffff0000u) | fsw(s);
    if (zero)
    {
        s.ecx = culler;                                     // pop ecx
        return;
    }
    const uint32_t saved = M32(culler + off::kPlaneMask);
    s.ecx = saved;
    uint32_t mask = saved;
    r = regs(s);
    const bool visible = cu::planes_visible(m, culler, obj, mask, r);
    put(s, r);
    M32(culler + off::kPlaneMask) = mask;
    if (visible)
    {
        s.ecx = obj;
        s.eax = M32(obj);
        s.edx = M32(s.eax + off::kVOnVisible);
        s.esp -= 8;                                         // push ecx, push ebp: DoCulling's frame at this call
        on_visible(s, obj, culler, s.edx, 0x00a69561u);
        s.esp += 8;
    }
    s.eax = saved;
    M32(culler + off::kPlaneMask) = saved;
    s.ecx = saved;          // pop ecx: the entry's `push ecx` slot holds the saved mask by now (early exits: the culler)
}

// BSCullingProcess::Process 0x00c4ee90 (not the compound path), s.ecx = the culler. The decision is
// cu::process_path's (the one the in-game check compares with the lifted Process); the register writes are the
// original's on that path.
void process(FnvCpu& s, GA obj)
{
    const fnvg::Mem m = fnvhook::mem();
    const GA culler = s.ecx;
    struct Frame { FnvCpu& s; Frame(FnvCpu& c) : s(c) { s.esp -= 0x10; } ~Frame() { s.esp += 0x10; } } frame(s);   // ebp, 0xc
    const cu::Path path = cu::process_path(m, culler, obj, M32(culler + off::kPlaneMask), M32(culler + off::kCullMode));
    const uint32_t mode = M32(culler + off::kCullMode);
    if (mode == 2 || mode == 1)
    {
        s.eax = culler;
        if (path == cu::Path::kOnVisible)
        {
            s.ecx = obj;
            s.eax = M32(obj);
            s.edx = M32(s.eax + off::kVOnVisible);
            on_visible(s, obj, culler, s.edx, 0x00c4f069u);
        }
        return;
    }
    const uint32_t f = M32(obj + off::kFlags);
    uint32_t b = (f & cu::flag::kForceVisit) ? 1 : 0;
    s.eax = obj; s.ecx = b; s.edx = b;
    if (b)
    {
        b = (f & cu::flag::kForceHidden) ? 1 : 0;
        s.eax = obj; s.ecx = b; s.edx = b;
        if (path != cu::Path::kOnVisible) return;
        s.edx = M32(obj);
        s.ecx = obj;
        s.eax = M32(s.edx + off::kVOnVisible);
        on_visible(s, obj, culler, s.eax, 0x00c4ef05u);
        return;
    }
    s.ecx = culler;
    const GA ctrl = M32(culler + off::kCompound);
    if (ctrl)
    {
        s.eax = ctrl;
        b = M32(ctrl + off::kCompoundCount) == 0;
        s.ecx = b; s.edx = b;
        if (!b) s.eax = culler;                             // (mode == 3 here: the compound path is not native)
    }
    b = (f & cu::flag::kAlwaysVisible) ? 1 : 0;             // L_00c4ef3b
    s.ecx = obj; s.edx = b; s.eax = b;
    if (!b)
    {
        s.ecx = culler;
        s.edx = M32(culler + off::kPlaneMask) != 0;
        s.eax = s.edx;
    }
    if (path == cu::Path::kPlanes)
    {
        s.eax = obj;
        s.ecx = culler;
        s.esp -= 8;                                         // push eax; call: DoCulling's argument and return address
        do_culling(s, obj);
        s.esp += 8;
        return;
    }
    s.ecx = obj;                                            // L_00c4ef68
    s.eax = M32(obj);
    s.edx = M32(s.eax + off::kVOnVisible);
    on_visible(s, obj, culler, s.edx, 0x00c4ef7cu);
}

// NiAVObject::Cull 0x00a59e00, s.ecx = the object; ret: the return address the original's caller pushed
void cull(FnvCpu& s, GA culler, uint32_t ret)
{
    const fnvg::Mem m = fnvhook::mem();
    const GA obj = s.ecx;
    if (M8(obj + off::kFlags) & cu::flag::kAppCulled) return;
    if (fnvhook::check_on()) check_object(s, culler, obj);
    const GA vt = M32(culler);
    const GA target = M32(vt + off::kVProcess);
    s.eax = target; s.ecx = culler; s.edx = vt;
    if (target == cu::kProcessFn && cu::process_path(m, culler, obj, M32(culler + off::kPlaneMask), M32(culler + off::kCullMode)) != cu::Path::kCompound)
    {
        s.esp -= 8;                                         // [return address][argument] of Cull's caller, as Process sees them
        process(s, obj);
        s.esp += 8;
    }
    else guest_call1(s, target, obj, ret);                  // the original's tail jump, same stack layout
}

// ---- FNV_NATIVE_CHECK ----------------------------------------------------------------------------------------------
fnvhook::Stat g_stat{"scene culling decisions 00a59e00 (vs lifted Process)"};
struct Probe
{
    bool called;
    uint32_t mask;
};
thread_local Probe t_probe;
uint32_t g_probe_fn;                                       // the recorder's guest address (fnv_host_register)

void probe_on_visible(FnvCpu& s)                            // thiscall, 1 argument: ret 4
{
    t_probe.called = true;
    t_probe.mask = M32(M32(s.esp + 4) + off::kPlaneMask);
    s.esp += 8;
}

void check_object(FnvCpu& s, GA culler, GA obj)
{
    const fnvg::Mem m = fnvhook::mem();
    if (M32(M32(culler) + off::kVProcess) != cu::kProcessFn) return;
    const cu::Path path = cu::process_path(m, culler, obj, M32(culler + off::kPlaneMask), M32(culler + off::kCullMode));
    if (path == cu::Path::kCompound) return;               // left to the original anyway
    static thread_local GA probe_vt;
    if (!g_probe_fn) g_probe_fn = fnv_host_register("fnv-native cull probe", probe_on_visible);
    if (!probe_vt) probe_vt = gheap_alloc(0x400, true);
    if (!probe_vt) return;
    // the native decision
    bool want = path == cu::Path::kOnVisible;
    uint32_t want_mask = M32(culler + off::kPlaneMask);
    if (path == cu::Path::kPlanes)
    {
        cu::Regs r{};
        cu::Regs zr{};
        want = !cu::zero_bound(m, obj, zr) && cu::planes_visible(m, culler, obj, want_mask, r);
    }
    // the lifted decision, OnVisible recorded instead of called
    const GA vt = M32(obj);
    memcpy((void*)FNV_G(probe_vt), (const void*)FNV_G(vt), 0x400);
    M32(probe_vt + off::kVOnVisible) = g_probe_fn;
    const FnvCpu keep = s;
    t_probe = {false, 0};
    M32(obj) = probe_vt;
    s.ecx = culler;
    PUSH(obj);
    PUSH(0x00a59e17u);
    FNV_DISPATCH(s, cu::kProcessFn);
    M32(obj) = vt;
    const Probe got = t_probe;
    s = keep;
    const bool ok = got.called == want && (!want || got.mask == want_mask);
    char d[200] = "";
    if (!ok)
        snprintf(d, sizeof d, "object %08x (OnVisible %08x) culler %08x path %d: lifted %s mask %08x, native %s mask %08x",
                 obj, M32(vt + off::kVOnVisible), culler, (int)path, got.called ? "visible" : "culled", got.mask,
                 want ? "visible" : "culled", want_mask);
    fnvhook::report(g_stat, ok, d);
}

}  // namespace

// ---- slice 3c: the parallel walk -------------------------------------------------------------------------------------
// Only for the main scene's cull (Cull called from BSCullingProcess::Process(camera, scene, set) 0x00c4f070, return
// address 0x00c4f176) when that function has a visible set or an accumulator: then its epilogue overwrites
// eax/ecx/edx on every path (the x87 condition codes are dead across calls program-wide: tools/x87_status_scan.py),
// so the walk's registers do not matter and only its effects do. Workers walk subtrees in record mode: they write no
// guest memory, and every effect becomes an event (the EffectLog kinds); the main thread then replays the events in
// the serial order, so memory and the sequence of guest calls equal the serial walk's (checked in game by
// FNV_NATIVE_CHECK=1, which compares the recorded events with the effects the serial walk actually has).
// ---- the culling summary in the log (every 10 s; main thread only) ----------------------------------------------
// For measuring on the console, where there is no profiler at this grain: main-thread time in the culling hook
// (top-level calls: the game's own, not the walk's recursion), in the portal ShadowSceneNode, and in its parallel walks
// (recording: workers busy, main thread waits and helps; replay: the guest calls in order; serial: walks done serially).
uint64_t now_ns() { return (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
struct CullStats
{
    uint64_t t0 = 0;
    uint64_t top = 0, top_ns = 0, par_roots = 0;
    uint64_t portals = 0, branch_a = 0, portal_ns = 0;
    uint64_t walks = 0, record_ns = 0, replay_ns = 0, serial_walks = 0, serial_ns = 0, tasks = 0, events = 0, revisits = 0;
};
thread_local CullStats g_cs;                                  // (logged for the main thread)
thread_local int g_hook_depth;                              // f_00a59e00 nesting
void cull_stats_tick(uint64_t now)
{
    if (!g_cs.t0) { g_cs.t0 = now; return; }
    const double secs = (now - g_cs.t0) * 1e-9;
    if (secs < 10.0) return;
    const double p = g_cs.portals ? (double)g_cs.portals : 1.0, w = g_cs.walks ? (double)g_cs.walks : 1.0;
    char line[640];
    snprintf(line, sizeof line,
             "[fnv-native] culling, last %.1f s: %llu top-level Culls (%llu parallel roots), %.2f ms/s on the main "
             "thread; portal ShadowSceneNode %llu calls (branch A %llu), %.3f ms each: record %.3f, replay %.3f, serial "
             "%.3f (%llu serial walks, %llu for an always-render revisit); %.1f tasks, %.0f events per recorded walk; "
             "%d workers\n",
             secs, (unsigned long long)g_cs.top, (unsigned long long)g_cs.par_roots, g_cs.top_ns * 1e-6 / secs,
             (unsigned long long)g_cs.portals, (unsigned long long)g_cs.branch_a, g_cs.portal_ns * 1e-6 / p,
             g_cs.record_ns * 1e-6 / p, g_cs.replay_ns * 1e-6 / p, g_cs.serial_ns * 1e-6 / p,
             (unsigned long long)g_cs.serial_walks, (unsigned long long)g_cs.revisits, g_cs.tasks / w, g_cs.events / w,
             fnvhook::jobs().workers());
    fnv_host_log(line);
    g_cs = CullStats{};
    g_cs.t0 = now;
}

struct Task
{
    GA obj;
    uint32_t mask, mode;
    std::vector<uint32_t> ev;
    uint32_t nun;                                           // the walker's unmarked-object count when it was split off
    uint32_t sp;                                            // the esp its Cull is called at (before the pushes)
};
// census of the multibound shapes the record walk meets (logged at powers of two)
std::atomic<uint64_t> g_mb_counts[6];                       // AABB, OBB, sphere, capsule, other, cached answer
const char* const kMbNames[6] = {"AABB (native)", "OBB", "sphere", "capsule", "other", "cached answer"};
void mb_count(int k)
{
    const uint64_t n = ++g_mb_counts[k];
    uint64_t all = 0;
    for (auto& c : g_mb_counts) all += c.load(std::memory_order_relaxed);
    if ((all & (all - 1)) == 0 && all >= (1u << 16))
    {
        char line[256];
        int o = snprintf(line, sizeof line, "[fnv-native] multibound shapes in the parallel walk (%llu):", (unsigned long long)all);
        for (int i = 0; i < 6; ++i)
            o += snprintf(line + o, sizeof line - o, " %s %.1f%%", kMbNames[i], 100.0 * g_mb_counts[i].load() / all);
        snprintf(line + o, sizeof line - o, "\n");
        fnv_host_log(line);
    }
    (void)n;
}
struct Walker;
struct RecordFade                                           // fade_on_visible_t's policy in record mode
{
    Walker& w;
    uint32_t mask, mode;
    int depth;
    struct Field { GA a; uint32_t v; };
    Field ov[8];
    int nov = 0;
    uint32_t r32(GA a);
    void w32(GA a, uint32_t v);
    float rf(GA a) { const uint32_t u = r32(a); float f; memcpy(&f, &u, 4); return f; }
    void wf(GA a, float v) { uint32_t u; memcpy(&u, &v, 4); w32(a, u); }
    void fade_alpha(FnvCpu&, GA node, float alpha, uint32_t ret);
    float max_alpha(FnvCpu&, GA) { return 1.0f; }          // only for nodes native_max_alpha() accepts
    void children(FnvCpu&, GA node, GA culler);
};
bool multibound_native();
// FNV_CULL_DIAG=1: which OnVisible targets the record walk leaves to the original, logged at powers of two
bool cull_diag()
{
    static const bool on = [] { const char* e = fnvhook::env("FNV_CULL_DIAG"); return e && *e == '1'; }();
    return on;
}
std::mutex g_diag_m;
std::vector<std::pair<uint64_t, uint64_t>> g_diag;          // (target << 32 | portal-graph flag) -> count
uint64_t g_diag_n;
void diag_left(GA target, GA obj)
{
    std::lock_guard<std::mutex> lk(g_diag_m);
    const uint64_t key = (uint64_t)target << 32 | (target == 0x00b5f9b0u ? M32(obj + 0x1e0) != 0 : 0);
    bool found = false;
    for (auto& d : g_diag)
        if (d.first == key) { ++d.second; found = true; }
    if (!found) g_diag.push_back({key, 1});
    if ((++g_diag_n & (g_diag_n - 1)) == 0 && g_diag_n >= 64)
    {
        char line[400];
        int o = snprintf(line, sizeof line, "[fnv-native] diag: left to the original by the record walk (%llu):", (unsigned long long)g_diag_n);
        for (auto& d : g_diag)
            if (o < 380) o += snprintf(line + o, sizeof line - o, " %08x%s %llu", (uint32_t)(d.first >> 32),
                                       (d.first & 1) ? "(portal)" : "", (unsigned long long)d.second);
        snprintf(line + o, sizeof line - o, "\n");
        fnv_host_log(line);
    }
}
struct Walker
{
    fnvg::Mem m;
    GA culler, vt_process;
    std::vector<uint32_t>* out;
    std::vector<Task>* tasks;                               // the top levels only: children at depth `split` become tasks
    int split;
    FnvCpu* scratch;                                        // the fade code's register writes (dead here)
    bool groups;                                            // check mode: mark native multibound nodes (kinds 7/8)
    struct Cached { GA shape; uint32_t state; };
    Cached mb_cache[16];                                    // this walk's own shape-state writes (an overlay)
    int nmb = 0;
    // the portal branch's always-render objects this walk sees with their app-culled bit already cleared (the
    // first nun of *un; slice 3f): their flags word reads without bit 0
    const std::vector<GA>* un = nullptr;
    uint32_t nun = 0;
    std::atomic<bool>* revisit = nullptr;                   // set: an object already culled earlier in the walk met again
    uint32_t rd32(GA a) const
    {
        const uint32_t v = M32(a);
        if (un)
            for (uint32_t k = 0; k < nun; ++k)
                if ((*un)[k] + off::kFlags == a) return v & ~cu::flag::kAppCulled;
        return v;
    }
    uint32_t base = 0;                                      // the serial walk's esp at this walk's start
    // sp: the serial walk's esp at the effect (0: none), as kinds 1, 3, 4, 7 and 14 carry it
    void emit(uint32_t k, uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e, uint32_t f = 0, uint32_t sp = 0)
    {
        out->insert(out->end(), {k, a, b, c, d, e, f, sp ? base - sp : 0});
    }
    uint32_t mb_state(GA shape)
    {
        for (int i = nmb - 1; i >= 0; --i)
            if (mb_cache[i].shape == shape) return mb_cache[i].state;
        return M32(shape + cu::off::kMbState);
    }
    // BSMultiBoundNode::OnVisible natively (cu:: notes); false: a shape this walk does not test (left to the original)
    bool multibound(GA n, uint32_t mask, uint32_t mode, uint32_t ret, int depth, uint32_t sp)
    {
        // which shape, if one has to be tested: a shape this walk cannot test leaves the node to the original
        const bool enabled = M16(n + cu::off::kMbEnabled) != 0;
        const GA mbound = enabled && mode != 3 && mode != 1 ? M32(n + cu::off::kMbBound) : 0;
        const GA shape = mbound ? M32(mbound + cu::off::kMbShape) : 0;
        uint32_t state = shape ? mb_state(shape) : 0;
        const bool tested = shape && (mode == 4 || state == 0);
        if (tested)
        {
            const GA within = M32(M32(shape) + cu::off::kVWithin);
            const int kind = within == cu::kAabbWithinFn ? 0 : within == cu::kObbWithinFn ? 1
                             : within == cu::kSphereWithinFn ? 2 : within == cu::kCapsuleWithinFn ? 3 : 4;
            mb_count(kind);
            if (kind != 0) return false;
        }
        else if (shape) mb_count(5);
        const size_t begin = out->size();
        if (groups) emit(7, n, ret, mask, mode, shape, 0, sp);
        if (!enabled)
        {
            if (groups) emit(8, 0, 0, 0, 0, 0);
            return true;
        }
        bool accepted = true;
        if (shape)
        {
            if (mode == 4)
            {
                accepted = cu::aabb_within(m, shape, culler, mask);
                state = accepted ? 1 : 2;
            }
            if (state == 0)
            {
                accepted = cu::aabb_within(m, shape, culler, mask);
                const uint32_t v = accepted ? 1 : 2;
                if (nmb < 16) mb_cache[nmb++] = {shape, v};
                emit(2, shape + cu::off::kMbState, v, 0, 0, 0);
            }
            else if (mode != 4) accepted = state == 1;
            if (groups) (*out)[begin + 6] = (tested ? 1u : 0u) | (accepted ? 2u : 0u);
        }
        if (accepted)
        {
            const uint32_t child_mode = mode != 3 ? M32(n + cu::off::kMbChildMode) : mode;
            const uint32_t count = M16(n + off::kChildCount);
            for (uint32_t i = 0; i < count; ++i)
            {
                const GA child = M32(M32(n + off::kChildren) + 4 * i);
                if (child) cull(child, mask, child_mode, 0x00c4712du, depth + 1, sp - 8 - 0x5c);   // push ebp; sub esp, 0x58
            }
        }
        if (groups) emit(8, 0, 0, 0, 0, 0);
        return true;
    }
    // sp: the esp the serial walk calls OnVisible at (before its push of the culler); the callee's entry is sp - 8
    void on_visible(GA obj, uint32_t mask, uint32_t mode, uint32_t ret, int depth, uint32_t sp)
    {
        const GA target = M32(M32(obj) + off::kVOnVisible);
        const uint32_t e = sp - 8;
        if (target == cu::kNodeOnVisibleFn) node(obj, mask, mode, depth, e);
        else if (target == kFadeOnVisibleFn && fade_native())
        {
            if (!native_max_alpha(obj)) { emit(4, obj, mask, mode, 0, 0, 0, e); return; }
            RecordFade p{*this, mask, mode, depth, {}, 0};
            const uint32_t keep_esp = scratch->esp;         // (a fade node's children may hold fade nodes)
            scratch->ecx = obj;
            scratch->esp = e;
            fade_on_visible_t(*scratch, culler, p);
            scratch->esp = keep_esp;
        }
        else if (target == cu::kMultiBoundOnVisibleFn && multibound_native() && multibound(obj, mask, mode, ret, depth, sp)) {}
        else if (target == kShadowSceneOnVisibleFn && ssn_outdoors(obj))
        {
            emit(1, kShadowScenePreOnVisible, obj, culler, 0x00b5f9ecu, mask, mode, e - 0xd4);
            emit(11, obj, 0, 0, 0, 0, 0, e - 0xd4);
            node(obj, mask, mode, depth, e - 0xd4 - 8);
            emit(12, obj, 0, 0, 0, 0, 0, e - 0xd4);
        }
        else if (target == kShadowSceneOnVisibleFn && ssn_native())
            emit(14, obj, culler, ret, mask, mode, 0, e);   // with a portal graph: run natively at replay (ssn_portal)
        else
        {
            if (cull_diag()) diag_left(target, obj);
            emit(1, target, obj, culler, ret, mask, mode, sp);
        }
    }
    // e: NiNode::OnVisible's entry esp ([e] = return address); its children's Cull is called at e - 16
    void node(GA n, uint32_t mask, uint32_t mode, int depth, uint32_t e)
    {
        cu::Regs r{};
        if (cu::zero_bound(m, n, r)) return;
        const uint32_t count = M16(n + off::kChildCount);
        for (uint32_t i = 0; i < count; ++i)
        {
            const GA child = M32(M32(n + off::kChildren) + 4 * i);
            if (!child) continue;
            if (tasks && depth + 1 == split)
            {
                emit(5, (uint32_t)tasks->size(), 0, 0, 0, 0);
                tasks->push_back({child, mask, mode, {}, nun, e - 16});
            }
            else cull(child, mask, mode, 0x00a5dc23u, depth + 1, e - 16);
        }
    }
    // sp: the esp the serial walk calls Cull at (before its pushes); Process runs at sp - 8 with a 0x10 frame,
    // DoCulling at sp - 0x20 with an 8-byte frame
    void cull(GA obj, uint32_t mask, uint32_t mode, uint32_t ret, int depth, uint32_t sp)
    {
        if (M32(obj + off::kFlags) & cu::flag::kAppCulled)
        {
            // marked, unless an always-render object this walk has unmarked: then culled. One unmarked before the
            // current one (the last) is culled a second time in the serial walk, after its first visit's writes,
            // which this walk did not apply: the caller walks serially instead
            uint32_t k = 0;
            while (un && k < nun && (*un)[k] != obj) ++k;
            if (!un || k == nun) return;
            if (k + 1 < nun) revisit->store(true, std::memory_order_relaxed);
        }
        if (vt_process != cu::kProcessFn) { emit(1, vt_process, culler, obj, ret, mask, mode, sp); return; }
        switch (cu::process_path(m, culler, obj, mask, mode))
        {
        case cu::Path::kNone: return;
        case cu::Path::kCompound: emit(1, cu::kProcessFn, culler, obj, ret, mask, mode, sp); return;
        case cu::Path::kOnVisible:
        {
            const uint32_t at = mode == 1 ? 0x00c4f069u
                                : (M32(obj + off::kFlags) & cu::flag::kForceVisit) ? 0x00c4ef05u : 0x00c4ef7cu;
            on_visible(obj, mask, mode, at, depth, sp - 0x18);
            return;
        }
        case cu::Path::kPlanes:
        {
            cu::Regs r{};
            if (cu::zero_bound(m, obj, r)) return;
            uint32_t mk = mask;
            if (cu::planes_visible(m, culler, obj, mk, r)) on_visible(obj, mk, mode, 0x00a69561u, depth, sp - 0x28);
            return;
        }
        }
    }
};
uint32_t RecordFade::r32(GA a)
{
    for (int i = nov - 1; i >= 0; --i)
        if (ov[i].a == a) return ov[i].v;
    return w.rd32(a);
}
void RecordFade::w32(GA a, uint32_t v)
{
    int i = 0;
    while (i < nov && ov[i].a != a) ++i;
    if (i == nov && nov < 8) ++nov;
    ov[i] = {a, v};
    w.emit(2, a, v, 0, 0, 0);
}
void RecordFade::fade_alpha(FnvCpu& s, GA node, float alpha, uint32_t ret)
{
    uint32_t u;
    memcpy(&u, &alpha, 4);
    w.emit(3, node, u, ret, 0, 0, 0, s.esp);
}
void RecordFade::children(FnvCpu& s, GA node, GA) { w.node(node, mask, mode, depth, s.esp - 8); }   // push; call

// the serial order: tasks expanded where they were split off
// (with groups: a native multibound node becomes the guest call the serial walk makes; its contents are skipped)
void flatten(const std::vector<uint32_t>& ev, const std::vector<Task>& tasks, std::vector<uint32_t>& out, GA culler,
             std::vector<uint32_t>* tests = nullptr)
{
    int skip = 0;
    for (size_t i = 0; i + kEv <= ev.size(); i += kEv)
    {
        const uint32_t* e = &ev[i];
        if (e[0] == 7)
        {
            if (!skip)
            {
                out.insert(out.end(), {1u, cu::kMultiBoundOnVisibleFn, e[1], culler, e[2], e[3], e[4], e[7]});
                if (tests && (e[6] & 1)) tests->insert(tests->end(), {e[5], e[3], e[6] >> 1});
            }
            else if (tests && (e[6] & 1)) tests->insert(tests->end(), {e[5], e[3], e[6] >> 1});
            ++skip;
        }
        else if (e[0] == 8) --skip;
        else if (e[0] == 5)
        {
            if (!skip) flatten(tasks[e[1]].ev, tasks, out, culler, tests);
            else
            {
                std::vector<uint32_t> inside;                // a task inside a native multibound node: only its tests
                flatten(tasks[e[1]].ev, tasks, inside, culler, tests);
            }
        }
        else if (!skip) out.insert(out.end(), ev.begin() + i, ev.begin() + i + kEv);
    }
}

std::vector<GA> g_replay_accum;                             // the accumulators of the ShadowSceneNodes being replayed
// s.esp: the esp the recorded walk started at (Walker::base); each guest call is made at its recorded esp
void replay(FnvCpu& s, GA culler, const std::vector<uint32_t>& ev, const std::vector<Task>& tasks)
{
    const uint32_t base = s.esp;
    for (size_t i = 0; i + kEv <= ev.size(); i += kEv)
    {
        const uint32_t* e = &ev[i];
        switch (e[0])
        {
        case 1:
            M32(culler + off::kPlaneMask) = e[5];
            M32(culler + off::kCullMode) = e[6];
            s.ecx = e[2];
            s.esp = base - e[7];
            guest_call1(s, e[1], e[3], e[4]);
            s.esp = base;
            break;
        case 2: M32(e[1]) = e[2]; break;
        case 3:
        {
            float a;
            memcpy(&a, &e[2], 4);
            s.esp = base - e[7];
            set_fade_alpha(s, e[1], a, e[3]);
            s.esp = base;
            break;
        }
        case 4:
            M32(culler + off::kPlaneMask) = e[2];
            M32(culler + off::kCullMode) = e[3];
            s.ecx = e[1];
            s.esp = base - e[7];
            fade_on_visible(s, culler);
            s.esp = base;
            break;
        case 5: replay(s, culler, tasks[e[1]].ev, tasks); break;
        case 11:                                            // a ShadowSceneNode's reference on the accumulator
        {
            s.esp = base - e[7];
            PUSH(0x00b5f9f1u);
            FNV_DISPATCH(s, kGetAccumulator);
            const GA accum = s.eax;
            g_replay_accum.push_back(accum);
            const GA inc = M32(kIatInterlockedIncrement);
            if (accum) { PUSH(accum + 4); PUSH(0x00b5fa07u); FNV_DISPATCH(s, inc); }
            if (M32(accum + 4) == 1) { PUSH(accum + 4); PUSH(0x00b5fa20u); FNV_DISPATCH(s, inc); }
            s.esp = base;
            break;
        }
        case 13: M32(e[1]) &= e[2]; break;                   // and-mask write (the portal branch's flag restores)
        case 14:                                            // a ShadowSceneNode with a portal graph: OnVisible natively
            M32(culler + off::kPlaneMask) = e[4];
            M32(culler + off::kCullMode) = e[5];
            s.ecx = e[1];
            s.esp = base - e[7];
            M32(s.esp) = e[3];
            M32(s.esp + 4) = e[2];
            ssn_portal(s, e[2]);
            s.esp = base;
            break;
        case 12:
        {
            const GA accum = g_replay_accum.back();
            g_replay_accum.pop_back();
            if (!__atomic_sub_fetch((uint32_t*)FNV_G(accum + 4), 1u, __ATOMIC_SEQ_CST))
            {
                s.ecx = accum;
                s.esp = base - e[7];
                PUSH(0x00b5fd43u);
                FNV_DISPATCH(s, M32(M32(accum) + 4));
                s.esp = base;
            }
            break;
        }
        }
    }
}

bool multibound_native()
{
    static const bool on = [] { const char* e = fnvhook::env("FNV_MB_NATIVE"); return !(e && *e == '0'); }();
    return on;
}

bool parallel_on()
{
    // Off by default (1.10): every stable long session ran with the serial walk; the parallel walk is opt-in
    // (FNV_PAR_WALK=1) until it has had the same soak testing.
    static const bool on = [] { const char* e = fnvhook::env("FNV_PAR_WALK"); return e && *e == '1'; }();
    return on;
}

// the record walk: the top levels here (start(w) walks them), subtrees as jobs
template <class Start>
void record_walk_from(GA culler, uint32_t base, std::vector<uint32_t>& ev, std::vector<Task>& tasks, bool groups,
                      Start&& start, const std::vector<GA>* un = nullptr, std::atomic<bool>* revisit = nullptr)
{
    static thread_local FnvCpu* scratch = new FnvCpu();
    const fnvg::Mem m = fnvhook::mem();
    const GA vtp = M32(M32(culler) + off::kVProcess);
    for (int split = 1;; ++split)                           // deepen the split until there are enough subtrees
    {
        ev.clear();
        tasks.clear();
        Walker w{m, culler, vtp, &ev, &tasks, split, scratch, groups};
        w.un = un;
        w.revisit = revisit;
        w.base = base;
        start(w);
        if (tasks.size() >= 24 || split >= 4) break;
    }
    auto run = [&](uint32_t b, uint32_t e) {
        static thread_local FnvCpu* sc = new FnvCpu();
        for (uint32_t i = b; i < e; ++i)
        {
            Walker w{m, culler, vtp, &tasks[i].ev, nullptr, -1, sc, groups};
            w.un = un;
            w.revisit = revisit;
            w.nun = tasks[i].nun;
            w.base = base;
            w.cull(tasks[i].obj, tasks[i].mask, tasks[i].mode, 0x00a5dc23u, 0, tasks[i].sp);
        }
    };
    fnvhook::jobs().parallel_for((uint32_t)tasks.size(), 1, run);
}
void record_walk(GA culler, uint32_t base, GA root, uint32_t ret, std::vector<uint32_t>& ev, std::vector<Task>& tasks,
                 bool groups)
{
    const uint32_t mask = M32(culler + off::kPlaneMask), mode = M32(culler + off::kCullMode);
    record_walk_from(culler, base, ev, tasks, groups, [&](Walker& w) { w.cull(root, mask, mode, ret, 0, base); });
}

fnvhook::Stat g_stat_par{"parallel scene culling 00a59e00 (events vs the serial walk)"};
fnvhook::Stat g_stat_mb{"multibound AABB tests in the parallel walk (vs lifted WithinFrustum)"};

// ---- slice 3e: the main scene's root, a ShadowSceneNode -----------------------------------------------------------
// ShadowSceneNode::OnVisible 0x00b5f9b0 outdoors (no portal graph, this+0x1e0 == 0) is: PreOnVisible 0x00b5e870
// (clears the culler's shared map, updates the scene lights, sets scene globals), a reference on the accumulator
// (0x00b4f5c0; refcount +4, taken twice when it was 0), NiNode::OnVisible on its children (the whole outdoor scene),
// and the reference released (DeleteThis, vtable +4, at 0). At the main scene's cull it is the root, and nothing
// happens before it: so the main thread runs PreOnVisible and the reference for real, then the children are walked in
// parallel (record and replay) from the state PreOnVisible left, then the reference is released. In check mode the
// children are walked serially (natively, effects logged) and compared with the recording instead of replayed.
fnvhook::Stat g_stat_ssn{"parallel main scene (ShadowSceneNode root) vs the serial walk"};
void compare_effects(fnvhook::Stat& st, GA root, std::vector<uint32_t>& want, std::vector<uint32_t>& got);
// true: handled (the root was a ShadowSceneNode without a portal graph that Process makes visible)
bool shadow_scene_root(FnvCpu& s, GA culler, GA root)
{
    const fnvg::Mem m = fnvhook::mem();
    if (!ssn_native() || M32(M32(culler) + off::kVProcess) != cu::kProcessFn) return false;
    if (M8(root + off::kFlags) & cu::flag::kAppCulled) return false;
    if (M32(M32(root) + off::kVOnVisible) != kShadowSceneOnVisibleFn || M32(root + 0x1e0)) return false;
    const uint32_t mask0 = M32(culler + off::kPlaneMask), mode0 = M32(culler + off::kCullMode);
    const cu::Path path = cu::process_path(m, culler, root, mask0, mode0);
    uint32_t mk = mask0;
    if (path == cu::Path::kPlanes)
    {
        cu::Regs r{};
        if (cu::zero_bound(m, root, r) || !cu::planes_visible(m, culler, root, mk, r)) return false;
    }
    else if (path != cu::Path::kOnVisible) return false;
    M32(culler + off::kPlaneMask) = mk;                     // as DoCulling has it during OnVisible
    // the original's frames: Process (Cull's call, 0x10), DoCulling (8 + 8), OnVisible's call (8), then its own
    // 0xd4: every guest call below is made at the esp the original makes it at
    const uint32_t esp0 = s.esp;
    const uint32_t e = esp0 - (path == cu::Path::kPlanes ? 0x30 : 0x20);
    s.esp = e - 0xd4;
    const uint32_t base = s.esp;
    s.ecx = root;
    guest_call1(s, kShadowScenePreOnVisible, culler, 0x00b5f9ecu);
    PUSH(0x00b5f9f1u);
    FNV_DISPATCH(s, kGetAccumulator);
    const GA accum = s.eax;
    uint32_t* rc = (uint32_t*)FNV_G(accum + 4);
    __atomic_add_fetch(rc, 1, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(rc, __ATOMIC_SEQ_CST) == 1) __atomic_add_fetch(rc, 1, __ATOMIC_SEQ_CST);
    // NiNode::OnVisible(root): its children, from the state PreOnVisible left
    const uint32_t mask1 = M32(culler + off::kPlaneMask), mode1 = M32(culler + off::kCullMode);
    cu::Regs r{};
    if (!cu::zero_bound(m, root, r))
    {
        std::vector<uint32_t> ev;
        std::vector<Task> tasks;
        const bool check = fnvhook::check_on();
        record_walk_from(culler, base, ev, tasks, check, [&](Walker& w) { w.node(root, mask1, mode1, 0, base - 8); });
        if (check)
        {
            std::vector<uint32_t> want, got;
            flatten(ev, tasks, want, culler);
            EffectLog log;
            g_effects = &log;
            g_walk_culler = culler;
            g_walk_base = base;
            s.ecx = root;
            s.esp = base - 8;                               // push ebx; call NiNode::OnVisible
            node_on_visible(s, culler);
            s.esp = base;
            g_effects = nullptr;
            g_walk_culler = 0;
            got.swap(log.v);
            compare_effects(g_stat_ssn, root, want, got);
        }
        else replay(s, culler, ev, tasks);
        M32(culler + off::kPlaneMask) = mask1;
        M32(culler + off::kCullMode) = mode1;
    }
    if (__atomic_sub_fetch(rc, 1, __ATOMIC_SEQ_CST) == 0)
    {
        s.ecx = accum;
        PUSH(0x00b5fd43u);
        FNV_DISPATCH(s, M32(M32(accum) + 4));                 // DeleteThis
    }
    s.esp = esp0;
    // DoCulling puts its saved mask back; when Process called OnVisible directly, the mask stays as PreOnVisible left it
    if (path == cu::Path::kPlanes) M32(culler + off::kPlaneMask) = mask0;
    return true;
}

// check mode: each native box test of a record walk (flatten's tests: shape, mask, result) against the lifted
// WithinFrustum on the same planes and mask (a pure function)
void check_mb_tests(FnvCpu& s, GA culler, const std::vector<uint32_t>& tests)
{
    const uint32_t mask = M32(culler + off::kPlaneMask);
    for (size_t i = 0; i + 2 < tests.size(); i += 3)
    {
        const FnvCpu keep = s;
        M32(culler + off::kPlaneMask) = tests[i + 1];
        s.ecx = tests[i];
        PUSH(culler + off::kPlanes);
        PUSH(0x00c47083u);
        FNV_DISPATCH(s, M32(M32(tests[i]) + cu::off::kVWithin));
        const uint32_t lifted = s.eax & 0xff;
        s = keep;
        M32(culler + off::kPlaneMask) = mask;
        char d[160] = "";
        if ((lifted != 0) != (tests[i + 2] != 0))
            snprintf(d, sizeof d, "shape %08x mask %02x: native %u lifted %u", tests[i], tests[i + 1], tests[i + 2], lifted);
        fnvhook::report(g_stat_mb, (lifted != 0) == (tests[i + 2] != 0), d);
    }
}

// ---- slice 3f: ShadowSceneNode::OnVisible 0x00b5f9b0 with a portal graph ------------------------------------------
// The main scene's ShadowSceneNode (a child of the scene root) has a portal graph pg = this+0x1e0 outdoors too. Its
// OnVisible, after PreOnVisible and the accumulator reference (as without one, ssn_on_visible):
//   prefix   a scrap heap (0x00aa42e0 on 0x011f6238); for the pg's "always render" objects (count u16 pg+0x48,
//            array pg+0x40): a byte array from the heap (0x00aa54a0(count, [0x010a2720])), zeroed (memset 0x00ec61c0),
//            holding each object's app-culled bit, then the bit set on each; and set on the extra object pg+0x4c
//   branch A (byte this+0x1dc == 0 and cull mode not 1 or 3): per room group of the list pg+0x30 (next +0, room +8):
//            room->OnVisible, then its lights (list room+0xb4, count +0xbc; entry +8 -> record, object record+0x104)
//            that culler->AddShared 0x00c4f320 accepts: 0x00b5ba80(camera, record), object->OnVisible; then
//            culler+0xc0 = 0. Then Cull on the children from index 4
//   branch B (else): NiNode::OnVisible (all children); a scratch object at [esp+0x24] (0x00c47660 / 0x00c47770)
//            around: per group of pg+0x20 (cull mode 1 or 3) or pg+0x30: its lights (group+0xb4, or pg+0x14 for a
//            null group) that AddShared accepts: object->OnVisible; culler+0xc0 = 0 per group
//   suffix   per always-render object whose saved bit is 0: the bit cleared, then Cull(object); the extra's bit cleared
//            (always); the byte array freed (0x00aa5610)
// Natively here, every guest call with the original's arguments, return address and esp. Its big walks (branch B's
// children, branch A's children from 4, the suffix's Culls) are followed only by instructions that overwrite
// eax/ecx/edx, so each is recorded in parallel and replayed (portal_walk) even inside the serial walk. The suffix's
// record walk sees the objects already restored as unmarked through an overlay (Walker::rd32), and the restores are
// and-mask events (kind 13) in its order. Census (Ultra crowd benchmark, outdoors): all 16,384 calls had a portal graph
// and took branch B, ~51 always-render Culls each.
std::atomic<uint64_t> g_portal_revisits{0};
fnvhook::Stat g_stat_portal{"ShadowSceneNode portal walks 00b5f9b0 (recorded vs the serial walk)"};
constexpr GA kScrapHeapMgr = 0x011f6238u, kGetScrapHeap = 0x00aa42e0u, kScrapAlloc = 0x00aa54a0u, kScrapFree = 0x00aa5610u;
constexpr GA kMemset = 0x00ec61c0u, kScrapAlignment = 0x010a2720u, kAddShared = 0x00c4f320u, kRoomLight = 0x00b5ba80u;
constexpr GA kScratchCtor = 0x00c47660u, kScratchDtor = 0x00c47770u;

// the effects of f() in the serial walk, logged (nested in whatever log is active)
template <class F> void logged(GA culler, uint32_t base, std::vector<uint32_t>& got, F&& f)
{
    EffectLog log;
    EffectLog* const pe = g_effects;
    const GA pc = g_walk_culler;
    const uint32_t pb = g_walk_base;
    const int pq = g_effects_quiet;
    g_effects = &log;
    g_walk_culler = culler;
    g_walk_base = base;
    g_effects_quiet = 0;
    f();
    g_effects = pe;
    g_walk_culler = pc;
    g_walk_base = pb;
    g_effects_quiet = pq;
    got.swap(log.v);
}

// one big walk of the portal branch: serial() as the original, or start(walker, mask, mode) recorded in parallel and
// replayed; check mode: recorded, then serial() for real with its effects compared
template <class Serial, class Start>
void portal_walk(FnvCpu& s, GA culler, GA node, Serial&& serial, Start&& start, std::vector<GA>* un = nullptr)
{
    auto serial_timed = [&] {
        const uint64_t t = now_ns();
        serial();
        g_cs.serial_ns += now_ns() - t;
        ++g_cs.serial_walks;
    };
    if (!parallel_on())
    {
        serial_timed();
        return;
    }
    const uint32_t mask = M32(culler + off::kPlaneMask), mode = M32(culler + off::kCullMode);
    std::vector<uint32_t> ev;
    std::vector<Task> tasks;
    const bool check = fnvhook::check_on();
    const uint32_t base = s.esp;
    std::atomic<bool> revisit{false};
    const uint64_t t0 = now_ns();
    record_walk_from(culler, base, ev, tasks, check, [&](Walker& w) { start(w, mask, mode); }, un, &revisit);
    const uint64_t t1 = now_ns();
    g_cs.record_ns += t1 - t0;
    ++g_cs.walks;
    g_cs.tasks += tasks.size();
    g_cs.events += ev.size() / kEv;
    for (const Task& k : tasks) g_cs.events += k.ev.size() / kEv;
    if (revisit.load())
    {
        ++g_cs.revisits;
        // an always-render object below another one later in the list: culled twice (Walker::cull); serially
        const uint64_t n = ++g_portal_revisits;
        if ((n & (n - 1)) == 0 && n >= 16)
        {
            char line[160];
            snprintf(line, sizeof line, "[fnv-native] ShadowSceneNode portal: always-render walks done serially "
                     "(an object culled twice): %llu\n", (unsigned long long)n);
            fnv_host_log(line);
        }
        serial_timed();
        return;
    }
    if (!check)
    {
        replay(s, culler, ev, tasks);
        g_cs.replay_ns += now_ns() - t1;
        M32(culler + off::kPlaneMask) = mask;
        M32(culler + off::kCullMode) = mode;
        return;
    }
    std::vector<uint32_t> want, got, tests;
    flatten(ev, tasks, want, culler, &tests);
    check_mb_tests(s, culler, tests);
    logged(culler, base, got, serial);
    compare_effects(g_stat_portal, node, want, got);
}

// s.ecx = the node, [s.esp] the return address, [s.esp + 4] the culler; returns with s.esp unchanged (the caller pops)
void ssn_portal_body(FnvCpu& s, GA culler);
void ssn_portal(FnvCpu& s, GA culler)
{
    const uint64_t t = now_ns();
    ssn_portal_body(s, culler);
    g_cs.portal_ns += now_ns() - t;
    ++g_cs.portals;
}
void ssn_portal_body(FnvCpu& s, GA culler)
{
    const GA node = s.ecx;
    const uint32_t e = s.esp;
    const uint32_t seh_prev = M32(s.fs_base);
    M32(e - 4) = 0xffffffffu;                               // the SEH record: try level, handler, previous
    M32(e - 8) = 0x00f27a16u;
    M32(e - 12) = seh_prev;
    const uint32_t cookie = M32(kSecurityCookie) ^ (e - 0xd0);
    M32(e - 0xd4) = cookie;
    M32(s.fs_base) = e - 0x0c;
    s.esp = e - 0xd4;
    const uint32_t sp = s.esp;
    auto loc = [sp](uint32_t o) -> uint32_t& { return M32(sp + o); };
    auto pg = [node] { return (GA)M32(node + 0x1e0); };
    auto always = [&](uint32_t i) { return (GA)M32(M32(pg() + 0x40) + 4 * i); };    // 0x00c5b5a0
    auto count = [&] { return (uint32_t)M16(pg() + 0x48); };                         // 0x00c5b5d0
    guest_call1(s, kShadowScenePreOnVisible, culler, 0x00b5f9ecu);   // ecx = node
    PUSH(0x00b5f9f1u);
    FNV_DISPATCH(s, kGetAccumulator);
    const GA accum = s.eax;
    loc(0x20) = accum;
    const GA inc = M32(kIatInterlockedIncrement);
    if (accum)
    {
        PUSH(accum + 4);
        PUSH(0x00b5fa07u);
        FNV_DISPATCH(s, inc);
    }
    M32(e - 4) = 0;                                         // try level 0
    if (M32(accum + 4) == 1)
    {
        PUSH(accum + 4);
        PUSH(0x00b5fa20u);
        FNV_DISPATCH(s, inc);
    }
    // prefix
    s.ecx = kScrapHeapMgr;
    PUSH(0x00b5fa37u);
    FNV_DISPATCH(s, kGetScrapHeap);
    const GA heap = s.eax;
    loc(0x1c) = heap;
    loc(0x18) = 0;
    GA saved = 0;
    if (count())
    {
        PUSH(M32(kScrapAlignment));
        PUSH(count());
        s.ecx = heap;
        PUSH(0x00b5fa6cu);
        FNV_DISPATCH(s, kScrapAlloc);
        saved = s.eax;
        loc(0x18) = saved;
        PUSH(count());
        PUSH(0);
        PUSH(saved);
        PUSH(0x00b5fa85u);
        FNV_DISPATCH(s, kMemset);
        s.esp += 12;
    }
    for (uint32_t i = 0; i < count(); ++i)
    {
        const GA o = always(i);
        if (!o) continue;
        M8(saved + i) = M8(o + off::kFlags) & 1;
        M32(o + off::kFlags) |= cu::flag::kAppCulled;
    }
    if (const GA x = M32(pg() + 0x4c)) M32(x + off::kFlags) |= cu::flag::kAppCulled;
    // the lights of one list (head, count at +8): those AddShared accepts get OnVisible (branch A: 0x00b5ba80 first)
    auto lights = [&](GA list, bool room, uint32_t at_add, uint32_t at_vis) {
        if (!M32(list + 8)) return;
        GA l = M32(list);
        while (l)
        {
            const GA rec = M32(l + 8);
            l = M32(l);
            if (!rec) continue;
            s.ecx = culler;
            guest_call1(s, kAddShared, M32(rec + 0x104), at_add);
            if (!(s.eax & 0xff)) continue;
            if (room)
            {
                s.ecx = node;
                PUSH(rec);
                PUSH(M32(culler + 0x0c));
                PUSH(0x00b5fb7au);
                FNV_DISPATCH(s, kRoomLight);
            }
            const GA o = M32(rec + 0x104);
            s.ecx = o;
            guest_call1(s, M32(M32(o) + off::kVOnVisible), culler, at_vis);
        }
    };
    const uint32_t mode0 = M32(culler + off::kCullMode);
    if (!M8(node + 0x1dc) && mode0 != 1 && mode0 != 3)
    {
        // branch A: the room groups, then the children from index 4
        ++g_cs.branch_a;
        for (GA it = M32(pg() + 0x30); it; it = loc(0x14))
        {
            loc(0x14) = M32(it);
            const GA room = M32(it + 8);
            if (!room) continue;
            s.ecx = room;
            guest_call1(s, M32(M32(room) + off::kVOnVisible), culler, 0x00b5fb37u);
            lights(room + 0xb4, true, 0x00b5fb6au, 0x00b5fb8bu);   // (count room+0xbc, head room+0xb4)
            M32(culler + off::kCompound) = 0;
        }
        portal_walk(s, culler, node,
            [&] {
                for (uint32_t i = 4; i < M16(node + off::kChildCount); ++i)
                {
                    s.ecx = M32(M32(node + off::kChildren) + 4 * i);
                    if (s.ecx) cull(s, culler, 0x00b5fbd3u);
                }
            },
            [&](Walker& w, uint32_t mask, uint32_t mode) {
                for (uint32_t i = 4; i < M16(node + off::kChildCount); ++i)
                    if (const GA c = M32(M32(node + off::kChildren) + 4 * i)) w.cull(c, mask, mode, 0x00b5fbd3u, 0, w.base);
            });
    }
    else
    {
        // branch B: NiNode::OnVisible on all children, then the lights of each group
        portal_walk(s, culler, node,
            [&] {
                s.ecx = node;
                s.esp -= 8;                                 // push ebx; call NiNode::OnVisible
                node_on_visible(s, culler);
                s.esp += 8;
            },
            [&](Walker& w, uint32_t mask, uint32_t mode) { w.node(node, mask, mode, 0, w.base - 8); });
        const uint32_t mode1 = M32(culler + off::kCullMode);
        GA it = M32(pg() + (mode1 == 1 || mode1 == 3 ? 0x20 : 0x30));
        s.ecx = sp + 0x24;
        PUSH(0x00b5fc13u);
        FNV_DISPATCH(s, kScratchCtor);
        M8(e - 4) = 1;
        for (; it; it = loc(0x14))
        {
            loc(0x14) = M32(it);
            const GA grp = M32(it + 8);
            lights(grp ? grp + 0xb4 : pg() + 0x14, false, 0x00b5fc6au, 0x00b5fc7fu);
            M32(culler + off::kCompound) = 0;
        }
        M8(e - 4) = 0;
        s.ecx = sp + 0x24;
        PUSH(0x00b5fca5u);
        FNV_DISPATCH(s, kScratchDtor);
    }
    // suffix: each always-render object put back and culled, in order
    std::vector<GA> un;
    portal_walk(s, culler, node,
        [&] {
            for (uint32_t i = 0; i < count(); ++i)
            {
                const GA o = always(i);
                if (!o || M8(loc(0x18) + i)) continue;
                M32(o + off::kFlags) &= ~cu::flag::kAppCulled;
                log_effect(13, o + off::kFlags, ~cu::flag::kAppCulled, 0, 0, 0);
                s.ecx = o;
                cull(s, culler, 0x00b5fce5u);
            }
        },
        [&](Walker& w, uint32_t mask, uint32_t mode) {
            un.clear();
            for (uint32_t i = 0; i < count(); ++i)
            {
                const GA o = always(i);
                if (!o || M8(loc(0x18) + i)) continue;
                un.push_back(o);
                w.nun = (uint32_t)un.size();
                w.emit(13, o + off::kFlags, ~cu::flag::kAppCulled, 0, 0, 0);
                w.cull(o, mask, mode, 0x00b5fce5u, 0, w.base);
            }
        },
        &un);
    if (const GA x = M32(pg() + 0x4c)) M32(x + off::kFlags) &= ~cu::flag::kAppCulled;
    s.edx = pg();
    s.eax = loc(0x18);
    s.ecx = loc(0x1c);
    PUSH(loc(0x18));
    PUSH(0x00b5fd13u);
    FNV_DISPATCH(s, kScrapFree);
    // the reference released, as without a portal graph
    M32(e - 4) = 0xffffffffu;
    s.eax = __atomic_sub_fetch((uint32_t*)FNV_G(accum + 4), 1u, __ATOMIC_SEQ_CST);   // the inlined InterlockedDecrement
    if (!s.eax)
    {
        s.edx = M32(accum);
        s.eax = M32(s.edx + 4);
        s.ecx = accum;
        PUSH(0x00b5fd43u);
        FNV_DISPATCH(s, s.eax);                             // DeleteThis
    }
    M32(s.fs_base) = seh_prev;
    s.ecx = cookie;                                         // pop ecx
    s.esp = e;
}

void parallel_cull(FnvCpu& s, GA culler, GA root, uint32_t ret)
{
    if (shadow_scene_root(s, culler, root)) return;
    // a ShadowSceneNode root with a portal graph: its own walks are the parallel ones (ssn_portal), and the root's
    // Process leaves the plane mask as its OnVisible does, so the root itself is not recorded
    if (ssn_native() && M32(M32(root) + off::kVOnVisible) == kShadowSceneOnVisibleFn && M32(root + 0x1e0))
    {
        cull(s, culler, ret);
        return;
    }
    std::vector<uint32_t> ev;
    std::vector<Task> tasks;
    const bool check = fnvhook::check_on();
    record_walk(culler, s.esp, root, ret, ev, tasks, check);
    const uint32_t mask = M32(culler + off::kPlaneMask), mode = M32(culler + off::kCullMode);
    if (check)
    {
        // each native box test against the lifted WithinFrustum on the same planes and mask (a pure function)
        std::vector<uint32_t> want, got, tests;
        flatten(ev, tasks, want, culler, &tests);
        check_mb_tests(s, culler, tests);
        // the serial walk runs for real and its effects are compared with the recorded ones
        EffectLog log;
        g_effects = &log;
        g_walk_culler = culler;
        g_walk_base = s.esp;
        s.ecx = root;
        cull(s, culler, ret);
        g_effects = nullptr;
        g_walk_culler = 0;
        got.swap(log.v);
        compare_effects(g_stat_par, root, want, got);
        return;
    }
    replay(s, culler, ev, tasks);
    M32(culler + off::kPlaneMask) = mask;
    M32(culler + off::kCullMode) = mode;
}

void compare_effects(fnvhook::Stat& st, GA root, std::vector<uint32_t>& want, std::vector<uint32_t>& got)
{
    {
        size_t k = 0;
        while (k < want.size() && k < got.size() && want[k] == got[k]) ++k;
        char d[200] = "";
        if (want != got)
            snprintf(d, sizeof d, "root %08x: %zu recorded effects, %zu serial; first difference at effect %zu (kind %u/%u)",
                     root, want.size() / kEv, got.size() / kEv, k / kEv, k < want.size() ? want[k - k % kEv] : 0,
                     k < got.size() ? got[k - k % kEv] : 0);
        if (want != got && getenv("CULL_DEBUG"))
        {
            static int dumped;
            if (dumped++ < 1)
                for (size_t i = (k / kEv > 3 ? k / kEv - 3 : 0) * kEv; i < want.size() || i < got.size(); i += kEv)
                {
                    if (i > k + 35) break;
                    fprintf(stderr, "  %3zu want %u %08x %08x %08x %08x %08x %08x sp-%x | got %u %08x %08x %08x %08x %08x %08x sp-%x\n",
                            i / kEv, i < want.size() ? want[i] : 0, i < want.size() ? want[i + 1] : 0, i < want.size() ? want[i + 2] : 0,
                            i < want.size() ? want[i + 3] : 0, i < want.size() ? want[i + 4] : 0, i < want.size() ? want[i + 5] : 0,
                            i < want.size() ? want[i + 6] : 0, i < want.size() ? want[i + 7] : 0, i < got.size() ? got[i] : 0, i < got.size() ? got[i + 1] : 0,
                            i < got.size() ? got[i + 2] : 0, i < got.size() ? got[i + 3] : 0, i < got.size() ? got[i + 4] : 0,
                            i < got.size() ? got[i + 5] : 0, i < got.size() ? got[i + 6] : 0, i < got.size() ? got[i + 7] : 0);
                }
        }
        fnvhook::report(st, want == got, d);
    }
}

void f_00a59e00(FnvCpu& s_)
{
    FNV_ENTER(0x00a59e00u);
    FnvCpu& s = s_;
    if (!fnvhook::native_on(fnv_hook_00a59e00)) fo_00a59e00(s);
    else
    {
        const uint32_t ret = M32(s.esp), culler = M32(s.esp + 4);
        if (g_ssn_census_on && g_ssn_active.load(std::memory_order_relaxed))
        {
            ++g_ssn_culls_total;
            if (ret == 0x00b5fbd3u) ++g_ssn_culls_children;
            if (ret == 0x00b5fce5u) ++g_ssn_culls_always;
        }
        static const bool diag = [] { const char* e = fnvhook::env("FNV_CULL_DIAG"); return e && *e == '1'; }();
        if (diag && M32(M32(s.ecx) + off::kVOnVisible) == kShadowSceneOnVisibleFn)
        {
            static std::atomic<int> n{0};
            if (n++ < 40)
            {
                char line[200];
                snprintf(line, sizeof line, "[fnv-native] diag: ShadowSceneNode %08x culled from %08x (culler %08x Process "
                         "%08x) edi %08x portal %08x [ebp+0x10] %08x [ebp-0x14] %08x\n", s.ecx, ret, culler,
                         M32(M32(culler) + off::kVProcess), s.edi, M32(s.ecx + 0x1e0), M32(s.ebp + 0x10), M32(s.ebp - 0x14));
                fnv_host_log(line);
            }
        }
        s.esp += 8;                                         // ret 4: the guest calls below rebuild the frame they need
        // a scene cull with its registers dead: the parallel walk. Two root call sites:
        //   BSCullingProcess::Process(camera, scene, set) 0x00c4f070 (return 0x00c4f176) with a visible set or an
        //   accumulator ([ebp+0x10] / [ebp-0x14]): its epilogue overwrites eax/ecx/edx on every path;
        //   NiCullingProcess::Process(camera, scene, set) 0x00a69570 (return 0x00a695ef, the main scene's) with its
        //   accumulator reference (edi, callee-saved) non-null: then eax/edx are overwritten, ecx always (pop ecx)
        const bool top = g_hook_depth == 0 && fnv_host_is_main_thread();
        const uint64_t t0 = top ? now_ns() : 0;
        ++g_hook_depth;
        if (parallel_on() && ((ret == 0x00c4f176u && (M32(s.ebp + 0x10) || M32(s.ebp - 0x14))) ||
                              (ret == 0x00a695efu && s.edi)))
        {
            g_cs.par_roots += top;
            parallel_cull(s, culler, s.ecx, ret);
        }
        else cull(s, culler, ret);
        --g_hook_depth;
        if (top)
        {
            const uint64_t t1 = now_ns();
            g_cs.top_ns += t1 - t0;
            ++g_cs.top;
            cull_stats_tick(t1);
        }
    }
    FNV_PROF_LEAVE();
}
