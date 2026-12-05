// Lifted-code oracle for slice 3a: the native culling walk (hook/hook_cull.cpp, include/fnvg/cull.h) against the
// recompiled originals: NiAVObject::Cull 0x00a59e00, BSCullingProcess::Process 0x00c4ee90, DoCulling 0x00a694e0,
// NiNode::OnVisible 0x00a5dbe0, GetWorldBound 0x0043d450, NiBound::WhichSide 0x004b6100 (its lifted original; the
// game runs the recomp's native one) and NiGeometry::OnVisible 0x00a7fd90, extracted from the shards at build time.
//
// Each case builds a random scene tree and culler in guest memory. Node kinds:
//   - NiNode;
//   - geometry (its OnVisible tail-jumps to the culler's Append, recorded here);
//   - "other" nodes, whose OnVisible is recorded here and then recurses like a NiNode through the lifted code, as
//     fade, tree and multibound nodes do;
//   - app-culled, always-visible and force-visit/hidden flags;
//   - missing bounds and zero/NaN radii.
// The culler varies: cull modes 0-3, plane masks, an unused compound frustum, sometimes another Process (recorded).
// Then one Cull of the root runs natively and once fully lifted (fnvhook::set_native), on the same state. Every byte of
// the arena (except the dead stack below the final esp), every register a caller can see (eax/ecx/edx/ebx/esp/ebp/
// esi/edi, x87 depth and c0/c2/c3) and the sequence of recorded calls with their arguments and plane masks must be
// identical.
#include "fnv_recomp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <chrono>
#include <vector>

#include "fnv_hook.h"
#include "fnvg/cull.h"
#include "lifted_harness.h"

void f_00a59e00(FnvCpu& s);
void f_00c4ee90(FnvCpu& s);
void f_00a5dbe0(FnvCpu& s);
void f_00a7fd90(FnvCpu& s);
void f_00a694e0(FnvCpu& s);
void f_00b4e490(FnvCpu& s);
void f_00b4df80(FnvCpu& s);
void f_00c46f60(FnvCpu& s);
void f_00c387f0(FnvCpu& s);
void f_00b5f9b0(FnvCpu& s);
void f_00b5e870(FnvCpu& s);
void f_00b4f5c0(FnvCpu& s);
void f_00aa42e0(FnvCpu& s);
void f_00aa54a0(FnvCpu& s);
void f_00ec61c0(FnvCpu& s);
void f_00aa5610(FnvCpu& s);
void f_00c4f320(FnvCpu& s);
void f_00b5ba80(FnvCpu& s);
void f_00c47660(FnvCpu& s);
void f_00c47770(FnvCpu& s);

namespace cu = fnvg::cull;
namespace off = fnvg::cull::off;

namespace {

constexpr uint32_t kLo = 0x00f00000u, kSize = 0x00600000u;   // from 0x00f00000: .rdata constants, the import table
constexpr uint32_t kHeap = 0x01200000u, kHeapEnd = 0x013d0000u;
constexpr uint32_t kStackLo = 0x013f0000u, kStackTop = 0x014ff000u;
constexpr uint32_t kFnAppend = 0x00fff100u, kFnOtherOnVisible = 0x00fff110u, kFnOtherProcess = 0x00fff120u;
constexpr uint32_t kFnMaxAlpha = 0x00fff130u, kFnOtherShape = 0x00fff140u, kFnDeleteThis = 0x00fff150u;
constexpr uint32_t kTeb = 0x013e8000u, kFnInterlockedInc = 0x00fff160u, kFnInterlockedDec = 0x00fff170u;
constexpr uint32_t kFnLightOnVisible = 0x00fff180u;
constexpr uint32_t kScrap = 0x013d0000u, kScrapEnd = 0x013e0000u;   // the scrap heap's blocks (reset for each run)

std::vector<uint8_t> g_arena(kSize + 64);
uint8_t* arena() { return (uint8_t*)(((uintptr_t)g_arena.data() + 63) & ~(uintptr_t)63); }

struct Rng
{
    uint64_t s = 0x6a09e667f3bcc909ull;
    uint32_t next() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return (uint32_t)(s >> 16); }
    uint32_t below(uint32_t n) { return next() % n; }
    float uni(float lo, float hi) { return lo + (hi - lo) * (float)(next() >> 8) * (1.0f / 16777216.0f); }
};

uint32_t g_heap;
uint32_t alloc(uint32_t n)
{
    const uint32_t a = g_heap;
    g_heap += (n + 15) & ~15u;
    if (g_heap > kHeapEnd) { fprintf(stderr, "harness heap full\n"); abort(); }
    return a;
}

std::vector<uint32_t>* g_log;
bool g_counting;                                              // the lifted run: count what the cases reach
uint64_t g_portal_calls, g_room_calls;
void record(uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    if (g_log) g_log->insert(g_log->end(), {a, b, c, d});
}

// culler->Append(geometry): thiscall, ret 4
void stub_append(FnvCpu& s)
{
    const uint32_t geom = M32(s.esp + 4);
    record(1, s.ecx, geom, M32(s.ecx + off::kPlaneMask));
    M32(geom + 0x40) += 1;                                     // a visible side effect
    s.eax = geom ^ 0x55u;
    s.edx = s.esp ^ 0x00a5a000u;                               // a stack address in a register (as /GS code leaves one):
    s.esp += 8;                                                // every frame size of the serial walk shows
}
// another node kind's OnVisible(culler): record, then recurse like a NiNode through the lifted code
void stub_other_on_visible(FnvCpu& s)
{
    record(2, s.ecx, M32(s.esp + 4), M32(M32(s.esp + 4) + off::kPlaneMask));
    g_room_calls += g_counting && M32(s.esp) == 0x00b5fb37u;
    M32(s.ecx + 0x44) += 1;
    f_00a5dbe0(s);                                            // same frame: [ret][culler], ecx = node; it pops
}
// another culler type's Process(object): record only
void stub_other_process(FnvCpu& s)
{
    record(3, s.ecx, M32(s.esp + 4), 0);
    s.eax = 7;
    s.esp += 8;
}

// a custom max-alpha function (*(fn*)0x011f9134, cdecl, one argument: the node; result in st0)
void stub_max_alpha(FnvCpu& s)
{
    const uint32_t node = M32(s.esp + 4);
    static const float v[] = {1.0f, 0.5f, 0.0f, 0.999f, 1.5f};
    s.st[s.depth++] = (double)v[M32(node + 0x50) % 5];
    s.eax = node;
    s.esp += 4;
}

// another multibound shape's WithinFrustum(planes): thiscall, ret 4, al; recorded
void stub_other_shape(FnvCpu& s)
{
    record(8, s.ecx, M32(M32(s.esp + 4) + 0x60), 0);
    s.eax = (M32(s.ecx + 0x40) & 1) ? 1u : 0u;
    s.esp += 8;
}

uint32_t g_accum;                                             // the accumulator GetAccumulator returns
uint32_t g_scrap_top;
// InterlockedIncrement / InterlockedDecrement (the import table's entries 0x00fdf1c0 / 0x00fdf1c4): stdcall
void stub_interlocked_inc(FnvCpu& s) { s.eax = ++M32(M32(s.esp + 4)); s.esp += 8; }
void stub_interlocked_dec(FnvCpu& s) { s.eax = --M32(M32(s.esp + 4)); s.esp += 8; }
// the accumulator's DeleteThis (vtable +4): thiscall, recorded
void stub_delete_this(FnvCpu& s)
{
    record(10, s.ecx, M32(s.ecx + 4), 0);
    s.esp += 4;
}

}  // namespace

// ShadowSceneNode::PreOnVisible(culler): thiscall, ret 4. Recorded; it also changes the culler's plane mask (bit 5)
// for some cullers, so the walk must start from the state it leaves
void f_00b5e870(FnvCpu& s)
{
    const uint32_t culler = M32(s.esp + 4);
    record(9, s.ecx, culler, M32(culler + 0x8c));
    // only for a root marked so (+0x1f0): the root path runs PreOnVisible before deciding anything; the real
    // PreOnVisible writes nothing the culling decisions read (docs/PORT_PLAN.md, slice 3e), as below the root
    if (M32(s.ecx + 0x1f0) == 1 && (M32(culler + 0x30) & 1)) M32(culler + 0x8c) ^= 0x20;
    s.eax = 0x5e870u;
    s.esp += 8;
}
// BSShaderManager::GetAccumulator: no arguments, eax
void f_00b4f5c0(FnvCpu& s)
{
    s.eax = g_accum;
    s.esp += 4;
}

// the fade node's helpers, called both by the lifted BSFadeNode::OnVisible (directly) and by the hook (dispatch)
// RecursiveSetPropertyFadeAlpha(node, alpha): cdecl
void f_00b6bb30(FnvCpu& s)
{
    record(4, M32(s.esp + 4), M32(s.esp + 8), 0);
    M32(M32(s.esp + 4) + 0x48) = M32(s.esp + 8);
    s.eax = M32(s.esp + 4) + 1;
    s.ecx = M32(s.esp + 8) ^ 0x1234u;
    s.edx = 0x5150u;
    s.esp += 4;
}
// IsKindOf(rtti, object): cdecl, al
void f_0043b300(FnvCpu& s)
{
    record(5, M32(s.esp + 4), M32(s.esp + 8), 0);
    s.eax = (M32(s.esp + 8) & 0x10) ? 0x0100u | 1u : 0x0100u;
    s.ecx = 0x0043b300u;
    s.esp += 4;
}
// the accumulator's RenderBound(bound, 1): thiscall, ret 8
void f_00b63500(FnvCpu& s)
{
    record(6, s.ecx, M32(s.esp + 4), M32(s.esp + 8));
    s.eax = 0x00b63500u;
    s.edx = s.ecx;
    s.esp += 12;
}
// the accumulator's DispatchBatchRenderer: thiscall
void f_00b63090(FnvCpu& s)
{
    record(7, s.ecx, 0, 0);
    s.eax = 0x00b63090u;
    s.ecx = 0x1111u;
    s.edx = 0x2222u;
    s.esp += 4;
}

// ---- the portal branch's helpers (slice 3f) ----
// the scrap heap 0x00aa42e0 (thiscall on 0x011f6238): a fixed address, recorded
void f_00aa42e0(FnvCpu& s)
{
    record(11, s.ecx, 0, 0);
    g_portal_calls += g_counting;
    s.eax = kScrap - 0x100;
    s.ecx = 0x00aa42e0u;
    s.edx = s.esp;
    s.esp += 4;
}
// its Allocate(size, alignment): thiscall, ret 8; the block is left dirty (the caller zeroes it)
void f_00aa54a0(FnvCpu& s)
{
    const uint32_t n = M32(s.esp + 4);
    record(12, s.ecx, n, M32(s.esp + 8));
    s.eax = g_scrap_top;
    for (uint32_t i = 0; i < n; ++i) M8(g_scrap_top + i) = (uint8_t)(0xc5 + i);
    g_scrap_top += (n + 15) & ~15u;
    if (g_scrap_top > kScrapEnd) { fprintf(stderr, "scrap heap full\n"); abort(); }
    s.edx = n * 3;
    s.esp += 12;
}
// memset(dst, value, n): cdecl
void f_00ec61c0(FnvCpu& s)
{
    const uint32_t d = M32(s.esp + 4), v = M32(s.esp + 8), n = M32(s.esp + 12);
    record(13, d, v, n);
    for (uint32_t i = 0; i < n; ++i) M8(d + i) = (uint8_t)v;
    s.eax = d;
    s.ecx = n;
    s.esp += 4;
}
// the scrap heap's Free(block): thiscall, ret 4; the registers it leaves depend on edx (the caller's pg)
void f_00aa5610(FnvCpu& s)
{
    record(14, s.ecx, M32(s.esp + 4), s.edx);
    s.eax = M32(s.esp + 4) ^ 0x5610u;
    s.edx ^= 0x00770077u;
    s.esp += 8;
}
// culler->AddShared(object): thiscall, ret 4, al; a second add of the same object fails (its +0x40 bit 4)
void f_00c4f320(FnvCpu& s)
{
    const uint32_t o = M32(s.esp + 4);
    record(15, s.ecx, o, M32(s.ecx + off::kCompound));
    const bool fresh = !(M32(o + 0x40) & 0x10);
    M32(o + 0x40) |= 0x10;
    s.eax = 0x0c4f3200u | (fresh ? 1u : 0u);
    s.edx = o;
    s.esp += 8;
}
// ShadowSceneNode 0x00b5ba80(camera, light record): thiscall, ret 8
void f_00b5ba80(FnvCpu& s)
{
    record(16, s.ecx, M32(s.esp + 4), M32(s.esp + 8));
    M32(M32(s.esp + 8) + 0x10) += 1;
    s.eax = 0x00b5ba80u;
    s.esp += 12;
}
// the scratch object's constructor / destructor (thiscall, on the caller's stack): it registers itself
uint32_t g_scratch_now;
void f_00c47660(FnvCpu& s)
{
    record(17, s.ecx, g_scratch_now, 0);
    g_scratch_now = s.ecx;
    M32(s.ecx) = 0x00c47660u;
    s.eax = s.ecx;
    s.esp += 4;
}
void f_00c47770(FnvCpu& s)
{
    record(18, s.ecx, M32(s.ecx), 0);
    g_scratch_now = 0;
    s.eax = 0;
    s.esp += 4;
}
// culler+0xc0 (the compound frustum) as a light's OnVisible sees it: the groups' loop zeroes it after each group
void stub_light_on_visible(FnvCpu& s)
{
    const uint32_t culler = M32(s.esp + 4);
    record(19, s.ecx, culler, M32(culler + off::kCompound));
    if (M32(s.ecx + 0x48) & 1) M32(culler + off::kCompound) = M32(s.ecx + 0x4c);   // some set a compound frustum
    s.esp += 8;
}

// the compound-frustum path (BSCompoundFrustum) is never taken in these cases
void f_00c49050(FnvCpu&) { fprintf(stderr, "compound frustum reached\n"); abort(); }
void f_00c49100(FnvCpu&) { fprintf(stderr, "compound frustum reached\n"); abort(); }
void f_00c491a0(FnvCpu&) { fprintf(stderr, "compound frustum reached\n"); abort(); }

FnvFn harness_lookup(uint32_t addr)
{
    switch (addr)
    {
    case 0x00c4ee90u: return f_00c4ee90;
    case 0x00a5dbe0u: return f_00a5dbe0;
    case 0x00a7fd90u: return f_00a7fd90;
    case 0x00a694e0u: return f_00a694e0;
    case kFnAppend: return stub_append;
    case kFnOtherOnVisible: return stub_other_on_visible;
    case kFnOtherProcess: return stub_other_process;
    case kFnMaxAlpha: return stub_max_alpha;
    case kFnOtherShape: return stub_other_shape;
    case kFnDeleteThis: return stub_delete_this;
    case kFnInterlockedInc: return stub_interlocked_inc;
    case kFnInterlockedDec: return stub_interlocked_dec;
    case kFnLightOnVisible: return stub_light_on_visible;
    case 0x00aa42e0u: return f_00aa42e0;
    case 0x00aa54a0u: return f_00aa54a0;
    case 0x00ec61c0u: return f_00ec61c0;
    case 0x00aa5610u: return f_00aa5610;
    case 0x00c4f320u: return f_00c4f320;
    case 0x00b5ba80u: return f_00b5ba80;
    case 0x00c47660u: return f_00c47660;
    case 0x00c47770u: return f_00c47770;
    case 0x00b5e870u: return f_00b5e870;
    case 0x00b4f5c0u: return f_00b4f5c0;
    case 0x00b5f9b0u: return f_00b5f9b0;
    case 0x00c46f60u: return f_00c46f60;
    case 0x00c387f0u: return f_00c387f0;
    case 0x00b4e490u: return f_00b4e490;
    case 0x00b4df80u: return f_00b4df80;
    case 0x00b6bb30u: return f_00b6bb30;
    case 0x0043b300u: return f_0043b300;
    case 0x00b63500u: return f_00b63500;
    case 0x00b63090u: return f_00b63090;
    }
    return nullptr;
}

namespace {

uint32_t g_vt_node, g_vt_geom, g_vt_other, g_vt_fade, g_vt_mb, g_vt_aabb, g_vt_shape2, g_vt_ssn, g_vt_light;
std::vector<uint32_t> g_shapes;
bool g_axis_planes;

uint32_t make_vtable(uint32_t on_visible)
{
    const uint32_t vt = alloc(0x400);
    for (uint32_t i = 0; i < 0x400; i += 4) M32(vt + i) = 0x0badc0deu;
    M32(vt + off::kVOnVisible) = on_visible;
    return vt;
}

float special(Rng& r, float normal)
{
    switch (r.below(60))
    {
    case 0: return __builtin_nanf("");
    case 1: return 0.0f;
    case 2: return -0.0f;
    default: return normal;
    }
}

uint32_t make_leaf(Rng& r, uint32_t parent_bound, uint32_t& count);
uint32_t make_object(Rng& r, int depth, uint32_t& count, uint32_t parent_bound);
void make_portal_graph(Rng& r, uint32_t node, int depth, uint32_t& count, uint32_t bound);
void fade_fields(Rng& r, uint32_t n);
void multibound_fields(Rng& r, uint32_t n);
uint32_t g_culler;                                      // made first: objects are placed against its planes

// a bound near `near` (a parent's), sometimes exactly at a plane's distance +-radius, where the last rounding bit of
// the plane test decides
void place_bound(Rng& r, uint32_t b, uint32_t near, int depth)
{
    const float spread = depth == 0 ? 900.0f : 250.0f;
    for (int k = 0; k < 3; ++k) MF(b + 4 * k) = special(r, (near ? MF(near + 4 * k) : 0.0f) + r.uni(-spread, spread));
    MF(b + 12) = special(r, r.uni(0.0f, r.below(4) == 0 ? 600.0f : 120.0f));
    if (r.below(5) == 0 && g_culler)
    {
        const uint32_t pl = g_culler + off::kPlanes + 16 * r.below(6);
        const float rad = MF(b + 12), side = r.below(2) ? rad : -rad;
        // center = n * (c + side) + a tangent offset: dot(n, center) - c lands on +-radius up to rounding
        const float k = MF(pl + 12) + side;
        for (int i = 0; i < 3; ++i) MF(b + 4 * i) = MF(pl + 4 * i) * k;
        uint32_t u;
        const int i = (int)r.below(3);
        memcpy(&u, (void*)FNV_G(b + 4 * i), 4);
        u += (int)r.below(5) - 2;                           // +-2 ulp
        memcpy((void*)FNV_G(b + 4 * i), &u, 4);
    }
}

uint32_t make_object(Rng& r, int depth, uint32_t& count, uint32_t parent_bound)
{
    ++count;
    const uint32_t kind = depth >= 5 || count > 500 ? 5 : r.below(10);   // 0-2 node, 3-4 fade, 5-7 geometry, 8-9 other
    const bool ssn = (depth == 1 || depth == 2) && r.below(25) == 0;   // a ShadowSceneNode (outdoors) below the root
    const uint32_t obj = alloc(depth == 0 || ssn ? 0x200 : 0xd0);   // a ShadowSceneNode has fields up to +0x1e0
    M32(obj) = kind < 2 ? g_vt_node : kind < 3 ? g_vt_mb : kind < 5 ? g_vt_fade : kind < 8 ? g_vt_geom : g_vt_other;
    uint32_t f = r.next() & 0x0040e0f0u;                      // unrelated bits
    if (r.below(12) == 0) f |= cu::flag::kAppCulled;
    if (r.below(6) == 0) f |= cu::flag::kAlwaysVisible;
    if (r.below(12) == 0) f |= cu::flag::kForceVisit | (r.below(3) == 0 ? cu::flag::kForceHidden : 0);
    M32(obj + off::kFlags) = f;
    uint32_t b = 0;
    if (r.below(15))
    {
        b = alloc(16);
        place_bound(r, b, parent_bound, depth);
        M32(obj + off::kWorldBound) = b;
    }
    if (ssn)
    {
        M32(obj) = g_vt_ssn;
        M32(obj + 0x1e0) = 0;
        M32(obj + 0x1f0) = 0;
    }
    if (M32(obj) == g_vt_fade) fade_fields(r, obj);
    if (M32(obj) == g_vt_mb) multibound_fields(r, obj);
    if (M32(obj) != g_vt_geom)
    {
        // now and then a wide node (more than 255 children: the count is 16 bits)
        const uint32_t n = depth == 1 && r.below(40) == 0 ? 256 + r.below(40) : ssn ? r.below(9) : r.below(7);
        const uint32_t arr = alloc(4 * (n + 1));
        M32(obj + off::kChildren) = arr;
        M16(obj + off::kChildCount) = (uint16_t)n;
        for (uint32_t i = 0; i < n; ++i)
            M32(arr + 4 * i) = r.below(8) == 0 ? 0 : n > 255 ? make_leaf(r, b, count) : make_object(r, depth + 1, count, b);
    }
    if (ssn && r.below(3)) make_portal_graph(r, obj, depth, count, b);
    return obj;
}

// a light list (head, count at +8): entries (next +0, record +8) whose record+0x104 is a light object; the same light
// sometimes twice (AddShared refuses it the second time)
void light_list(Rng& r, uint32_t list, std::vector<uint32_t>& lights)
{
    const uint32_t n = r.below(4);
    uint32_t prev = 0;
    for (uint32_t i = 0; i < n; ++i)
    {
        const uint32_t e = alloc(0x10);
        if (prev) M32(prev) = e;
        else M32(list) = e;
        prev = e;
        if (r.below(6) == 0) continue;                       // an entry without a record
        const uint32_t rec = alloc(0x110);
        uint32_t o;
        if (!lights.empty() && r.below(4) == 0) o = lights[r.below((uint32_t)lights.size())];
        else
        {
            o = alloc(0x60);
            M32(o) = g_vt_light;
            M32(o + 0x40) = r.below(5) == 0 ? 0x10 : 0;        // already shared this frame
            M32(o + 0x48) = r.below(4) == 0;
            if (M32(o + 0x48))
            {
                const uint32_t ctrl = alloc(0x40);           // a compound frustum not in use
                M32(o + 0x4c) = ctrl;
            }
            lights.push_back(o);
        }
        M32(rec + 0x104) = o;
        M32(e + 8) = rec;
    }
    M32(list + 8) = r.below(6) == 0 ? 0 : n;                  // a count of 0 skips the list
}

// a room/group list (next +0, group +8): groups are "other" nodes (OnVisible recorded, then their children culled)
// with a light list at +0xb4; a null group means pg's own lights (pg+0x14) in branch B
uint32_t group_list(Rng& r, int depth, uint32_t& count, uint32_t bound, std::vector<uint32_t>& lights)
{
    const uint32_t n = r.below(4);
    uint32_t head = 0, prev = 0;
    for (uint32_t i = 0; i < n; ++i)
    {
        const uint32_t e = alloc(0x10);
        if (prev) M32(prev) = e;
        else head = e;
        prev = e;
        if (r.below(5) == 0) continue;
        const uint32_t g = alloc(0xd0);
        M32(g) = g_vt_other;
        const uint32_t k = r.below(3);
        const uint32_t arr = alloc(4 * (k + 1));
        M32(g + off::kChildren) = arr;
        M16(g + off::kChildCount) = (uint16_t)k;
        for (uint32_t j = 0; j < k; ++j) M32(arr + 4 * j) = make_object(r, depth + 2, count, bound);
        if (r.below(4))
        {
            const uint32_t b = alloc(16);
            place_bound(r, b, bound, depth + 1);
            M32(g + off::kWorldBound) = b;
        }
        light_list(r, g + 0xb4, lights);
        M32(e + 8) = g;
    }
    return head;
}

// a ShadowSceneNode's portal graph (this+0x1e0): always-render objects (some its children, some elsewhere, some
// nested in others, some twice, some already app-culled), the extra object, room/group lists and lights
void make_portal_graph(Rng& r, uint32_t node, int depth, uint32_t& count, uint32_t bound)
{
    const uint32_t pg = alloc(0x60);
    M32(node + 0x1e0) = pg;
    M8(node + 0x1dc) = r.below(2);
    std::vector<uint32_t> pool;
    for (uint32_t i = 0; i < M16(node + off::kChildCount); ++i)
        if (const uint32_t c = M32(M32(node + off::kChildren) + 4 * i)) pool.push_back(c);
    for (uint32_t i = 0, k = r.below(4); i < k; ++i)
    {
        const uint32_t o = make_object(r, depth + 1, count, bound);
        pool.push_back(o);
        if (M32(o) != g_vt_geom)
            for (uint32_t j = 0; j < M16(o + off::kChildCount); ++j)
                if (const uint32_t c = M32(M32(o + off::kChildren) + 4 * j)) pool.push_back(c);
    }
    const uint32_t n = pool.empty() || r.below(8) == 0 ? 0 : 1 + r.below(7);
    const uint32_t arr = alloc(4 * (n + 1));
    for (uint32_t i = 0; i < n; ++i)
        M32(arr + 4 * i) = r.below(9) == 0 ? 0 : pool[r.below((uint32_t)pool.size())];
    M32(pg + 0x40) = arr;
    M16(pg + 0x48) = (uint16_t)n;
    M32(pg + 0x4c) = pool.empty() || r.below(3) == 0 ? 0 : pool[r.below((uint32_t)pool.size())];
    std::vector<uint32_t> lights;
    M32(pg + 0x30) = group_list(r, depth, count, bound, lights);
    M32(pg + 0x20) = group_list(r, depth, count, bound, lights);
    light_list(r, pg + 0x14, lights);
}

// the fade globals (exe addresses; the values are this harness's)
void fade_globals(Rng& r)
{
    M8(0x011ad7b4u) = r.below(10) != 0;                     // fading enabled
    for (int i = 0; i < 11; ++i) MF(0x011ad7b8u + 4 * i) = r.below(8) == 0 ? (r.below(2) ? 0.0f : -1.0f) : r.uni(0.2f, 3.0f);
    MF(0x011ad7e4u) = r.uni(0.2f, 2.0f);                     // fade-in time
    MF(0x011ad7e8u) = r.uni(0.2f, 2.0f);                     // fade-out time
    MF(0x011ad7ecu) = r.uni(0.0f, 0.3f);                     // fade-in threshold
    MF(0x011ad7f0u) = r.uni(0.0f, 0.3f);                     // fade-out threshold
    MF(0x011ad7f4u) = r.uni(0.5f, 2.0f);                     // distance scale
    MF(0x011ad7f8u) = r.uni(0.01f, 0.5f);                    // largest step per frame
    MF(0x011f63a0u) = r.uni(0.0f, 0.1f);                     // frame time
    M32(0x011f9138u) = 1000 + r.below(100);                  // frame counter
    MF(0x0101df44u) = 0.2f;
    MF(0x0101786cu) = 600.0f;
    M32(0x00fdf1c0u) = kFnInterlockedInc;
    M32(0x00fdf1c4u) = kFnInterlockedDec;
    const double zero = 0.0;
    memcpy((void*)FNV_G(0x01012060u), &zero, 8);
    for (int a = 0; a < 3; ++a)
        for (int i = 0; i < 3; ++i) MF(0x011a946cu + 12 * a + 4 * i) = a == i ? 1.0f : 0.0f;
    M32(0x011f9134u) = r.below(3) == 0 ? kFnMaxAlpha : 0;    // custom max alpha
    const uint32_t mgr = alloc(0x20), accum = alloc(0x20);
    M32(0x011f4748u) = mgr;
    M32(mgr + 8) = accum;
}

void multibound_fields(Rng& r, uint32_t n)
{
    M16(n + 0xa8) = r.below(10) != 0;                        // enabled
    static const uint32_t modes[] = {0, 0, 0, 1, 2, 3, 4};
    M32(n + 0xb0) = modes[r.below(7)];                        // the cull mode for the children
    if (r.below(10) == 0) { M32(n + 0xac) = 0; return; }       // no multibound
    uint32_t shape;
    if (!g_shapes.empty() && r.below(4) == 0) shape = g_shapes[r.below((uint32_t)g_shapes.size())];   // shared
    else
    {
        shape = alloc(0x50);
        M32(shape) = r.below(6) == 0 ? g_vt_shape2 : g_vt_aabb;
        static const uint32_t states[] = {0, 0, 0, 1, 2, 3};
        M32(shape + 8) = states[r.below(6)];
        for (int k = 0; k < 3; ++k) MF(shape + 0x0c + 4 * k) = r.uni(-1500.0f, 1500.0f);
        for (int k = 0; k < 3; ++k) MF(shape + 0x18 + 4 * k) = r.uni(20.0f, 900.0f);
        if (r.below(5) == 0) MF(shape + 0x20) = 0.0f;          // flat
        if (g_axis_planes && g_culler && r.below(2))
        {
            // a corner on plane i, up to the rounding of center +- extent: d = n . p + c with n = +-axis
            const int i = (int)r.below(6), a = i >> 1;
            const float c = MF(g_culler + off::kPlanes + 16 * i + 12), ex = MF(shape + 0x18 + 4 * a);
            const float n = i & 1 ? -1.0f : 1.0f;
            // the plane test is d = n . p - c: the face at center + n * ex lies on the plane when center = n * (c - ex)
            // (up to the rounding of the corner sums: exactly where one rounding bit decides)
            MF(shape + 0x0c + 4 * a) = n * (c - ex);
        }
        M32(shape + 0x40) = r.next();
        g_shapes.push_back(shape);
    }
    const uint32_t mb = alloc(0x20);
    M32(mb + 0x0c) = shape;
    M32(n + 0xac) = mb;
}

void fade_fields(Rng& r, uint32_t n)
{
    static const uint32_t mults[] = {0, 1, 2, 3, 4, 5, 6, 6, 7, 8, 9, 10, 10};
    M32(n + 0xc4) = mults[r.below(13)];
    uint32_t f = M32(n + 0x30) & ~(1u << 14 | 1u << 15 | 1u << 28);
    if (r.below(2)) f |= 1u << 14;                          // faded in
    if (r.below(12) == 0) f |= 1u << 15;                    // skip fading
    if (r.below(3) == 0) f |= 1u << 28;
    M32(n + 0x30) = f;
    static const float fades[] = {0.0f, 1.0f, 0.5f, 0.05f, 0.95f, 0.25f};
    MF(n + 0xb8) = r.below(30) == 0 ? __builtin_nanf("") : r.below(8) == 0 ? r.uni(0.0f, 1.0f) : fades[r.below(6)];
    MF(n + 0xb4) = MF(n + 0xb8);
    MF(n + 0xbc) = r.uni(400.0f, 800.0f);                    // fade delta (against 600)
    M32(n + 0xc8) = M32(0x011f9138u) - r.below(40);          // frame stamp: within 20 frames or not
    MF(n + 0xac) = r.uni(100.0f, 2000.0f);                   // near (scaled)
    MF(n + 0xb0) = MF(n + 0xac) + r.uni(-50.0f, 3000.0f);    // far
    for (int k = 0; k < 3; ++k) MF(n + 0x8c + 4 * k) = r.uni(-2500.0f, 2500.0f);
    M32(n + 0x50) = r.next();
}

uint32_t make_culler(Rng& r)
{
    const uint32_t vt = alloc(0x100);
    for (uint32_t i = 0; i < 0x100; i += 4) M32(vt + i) = 0x0badc0deu;
    M32(vt + off::kVProcess) = r.below(20) == 0 ? kFnOtherProcess : cu::kProcessFn;
    M32(vt + 0x4c) = kFnAppend;
    const uint32_t c = alloc(0x100);
    M32(c) = vt;
    const uint32_t cam = alloc(0x120);                       // the camera: distance factor, world position
    MF(cam + 0x110) = r.uni(0.5f, 2.0f);
    for (int k = 0; k < 3; ++k) MF(cam + 0x8c + 4 * k) = r.uni(-300.0f, 300.0f);
    M32(c + 0x0c) = cam;
    for (int i = 0; i < 6; ++i)                                // planes: a tilted box around the origin, normals in
    {
        float n[3] = {r.uni(-0.3f, 0.3f), r.uni(-0.3f, 0.3f), r.uni(-0.3f, 0.3f)};
        n[i >> 1] = i & 1 ? -1.0f : 1.0f;
        const float len = __builtin_sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        for (int k = 0; k < 3; ++k) MF(c + off::kPlanes + 16 * i + 4 * k) = n[k] / len;
        MF(c + off::kPlanes + 16 * i + 12) = -r.uni(400.0f, 1600.0f);
    }
    g_axis_planes = r.below(3) == 0;                          // exact axis planes: boxes can touch them exactly
    if (g_axis_planes)
        for (int i = 0; i < 6; ++i)
            for (int k = 0; k < 3; ++k) MF(c + off::kPlanes + 16 * i + 4 * k) = k == (i >> 1) ? (i & 1 ? -1.0f : 1.0f) : 0.0f;
    static const uint32_t masks[] = {0x3f, 0x3f, 0x3f, 0x1f, 0x2a, 0x01, 0};
    M32(c + off::kPlaneMask) = masks[r.below(7)];
    static const uint32_t modes[] = {0, 0, 0, 0, 0, 1, 2, 3, 4};
    M32(c + off::kCullMode) = modes[r.below(9)];
    if (r.below(3) == 0)
    {
        const uint32_t ctrl = alloc(0x40);
        // a compound frustum in use only with cull mode 3 (where Process ignores it): the compound path itself is
        // left to the original by the hook and needs functions this harness does not extract
        M32(ctrl + off::kCompoundCount) = M32(c + off::kCullMode) == 3 ? 1 + r.below(3) : 0;
        M32(c + off::kCompound) = ctrl;
    }
    return c;
}

uint32_t make_leaf(Rng& r, uint32_t parent_bound, uint32_t& count)
{
    ++count;
    const uint32_t obj = alloc(0x50);
    M32(obj) = g_vt_geom;
    M32(obj + off::kFlags) = r.below(6) == 0 ? cu::flag::kAlwaysVisible : 0;
    const uint32_t b = alloc(16);
    place_bound(r, b, parent_bound, 3);
    M32(obj + off::kWorldBound) = b;
    return obj;
}

FnvCpu* g_a = new FnvCpu();
FnvCpu* g_b = new FnvCpu();
int g_bad = 0;
uint32_t g_parallel_cases = 0;
uint64_t g_objects = 0, g_events = 0;

void run_case(Rng& r, uint32_t idx, bool check)
{
    memset(arena(), 0, kSize);
    g_heap = kHeap;
    for (int k = 0; k < 4; ++k) MF(cu::kDefaultBound + 4 * k) = r.uni(-50.0f, 50.0f);
    g_vt_node = make_vtable(cu::kNodeOnVisibleFn);
    g_vt_geom = make_vtable(0x00a7fd90u);
    g_vt_other = make_vtable(kFnOtherOnVisible);
    g_vt_fade = make_vtable(0x00b4e490u);
    g_vt_ssn = make_vtable(0x00b5f9b0u);
    g_vt_light = make_vtable(kFnLightOnVisible);
    g_vt_mb = make_vtable(0x00c46f60u);
    g_vt_aabb = make_vtable(0);
    M32(g_vt_aabb + 0x9c) = 0x00c387f0u;
    g_vt_shape2 = make_vtable(0);
    M32(g_vt_shape2 + 0x9c) = kFnOtherShape;
    g_shapes.clear();
    fade_globals(r);
    g_culler = 0;
    const uint32_t culler = make_culler(r);
    g_culler = culler;
    uint32_t count = 0;
    const uint32_t root = make_object(r, 0, count, 0);
    g_objects += count;
    {
        const uint32_t avt = alloc(0x10);                      // the accumulator GetAccumulator hands out
        M32(avt + 4) = kFnDeleteThis;
        g_accum = alloc(0x10);
        M32(g_accum) = avt;
        M32(g_accum + 4) = r.below(3);                        // refcount 0, 1 or 2
    }
    if (M32(root) != g_vt_geom && r.below(2))                // the main scene's root: a ShadowSceneNode outdoors
    {
        M32(root) = g_vt_ssn;
        M32(root + 0x1e0) = 0;                                  // no portal graph
        M32(root + 0x1f0) = 1;
        M32(culler + 0x30) = r.next();
        if (r.below(2)) make_portal_graph(r, root, 0, count, M32(root + off::kWorldBound));   // (slice 3f)
    }
    FnvCpu& a = *g_a;
    memset(&a, 0, sizeof a);
    a.eax = r.next(); a.ecx = root; a.edx = r.next(); a.ebx = r.next(); a.ebp = r.next(); a.esi = r.next();
    a.edi = r.next(); a.c0 = r.below(2); a.c2 = 0; a.c3 = r.below(2); a.depth = r.below(3);
    a.esp = kStackTop - 0x200;
    a.fs_base = kTeb;                                          // the TEB: fs:[0] is the SEH chain head
    M32(a.esp) = 0x00c4f176u;
    M32(a.esp + 4) = culler;
    // the caller's frame (BSCullingProcess::Process(camera, scene, set) 0x00c4f070): with a visible set or an
    // accumulator the hook walks in parallel (registers dead, not compared); without, serially
    // or (half the time) NiCullingProcess::Process 0x00a69570's site (return 0x00a695ef): parallel when its
    // accumulator reference (edi) is non-null
    const bool par = r.below(2);
    a.ebp = a.esp + 0x40;
    const bool base_site = r.below(2);
    if (base_site)
    {
        M32(a.esp) = 0x00a695efu;
        a.edi = par ? 0x01234580u : 0;
        M32(a.ebp + 0x10) = M32(a.ebp - 0x14) = 0;
    }
    else
    {
        M32(a.ebp + 0x10) = par && r.below(2) ? 0x01234560u : 0;
        M32(a.ebp - 0x14) = par && !M32(a.ebp + 0x10) ? 0x01234570u : 0;
    }
    g_parallel_cases += par;
    *g_b = a;
    std::vector<uint8_t> before(arena(), arena() + kSize);
    std::vector<uint32_t> la, lb;
    fnvhook::set_native(cu::kCullFn, true);
    g_log = &la;
    g_scrap_top = kScrap;
    g_scratch_now = 0;
    f_00a59e00(a);
    std::vector<uint8_t> native(arena(), arena() + kSize);
    memcpy(arena(), before.data(), kSize);
    fnvhook::set_native(cu::kCullFn, false);
    g_log = &lb;
    g_scrap_top = kScrap;
    g_scratch_now = 0;
    g_counting = true;
    const uint64_t portal0 = g_portal_calls;
    f_00a59e00(*g_b);
    g_counting = false;
    // a ShadowSceneNode with a portal graph ran: its walks are replayed (registers dead after each: the instructions
    // after them overwrite eax/ecx/edx), so the x87 condition codes at the exit are the replay's. No code reads them
    // across a call or return (tools/x87_status_scan.py), so here they are not compared
    const bool portal = g_portal_calls != portal0;
    g_log = nullptr;
    const FnvCpu& b = *g_b;
    g_events += lb.size() / 4;
    if (check)                                                // the fade check's lifted runs repeat the
    {                                                         // property-alpha (4) and IsKindOf (5) calls
        auto drop4 = [](std::vector<uint32_t>& v) {
            std::vector<uint32_t> o;
            for (size_t i = 0; i + 3 < v.size(); i += 4)
                if (v[i] != 4 && v[i] != 5) o.insert(o.end(), v.begin() + i, v.begin() + i + 4);
            v.swap(o);
        };
        drop4(la);
        drop4(lb);
    }
    const uint32_t dead_lo = kStackLo - kLo, dead_hi = b.esp - kLo;
    uint32_t first = ~0u;
    for (uint32_t i = 0; i < kSize; ++i)
        if (native[i] != arena()[i] && !(i >= dead_lo && i < dead_hi) && !(check && i >= 0x013e0000u - kLo && i < kStackLo - kLo))
        { first = i; break; }
    const bool dead = par;                                    // the parallel path: eax/ecx/edx/c0c2c3 dead
    const bool regs = (dead || (a.eax == b.eax && a.ecx == b.ecx && a.edx == b.edx &&
                                (portal || (a.c0 == b.c0 && a.c2 == b.c2 && a.c3 == b.c3)))) &&
                      a.ebx == b.ebx && a.esp == b.esp && a.ebp == b.ebp && a.esi == b.esi && a.edi == b.edi &&
                      a.depth == b.depth;
    if (first != ~0u || !regs || la != lb)
    {
        if (getenv("CULL_DEBUG") && (getenv("CULL_SHOW") ? idx == (uint32_t)atoi(getenv("CULL_SHOW")) : g_bad < 3))
        {
            int ka[8] = {}, kb[8] = {};
            for (size_t i = 0; i < la.size(); i += 4) ka[la[i] & 7]++;
            for (size_t i = 0; i < lb.size(); i += 4) kb[lb[i] & 7]++;
            for (int k = 0; k < 8; ++k) if (ka[k] != kb[k]) fprintf(stderr, "  kind %d: %d native, %d lifted\n", k, ka[k], kb[k]);
            if (getenv("CULL_SSN"))
            {
                for (int w = 0; w < 2; ++w)
                {
                    const std::vector<uint32_t>& v = w ? lb : la;
                    fprintf(stderr, "  %s:", w ? "lifted" : "native");
                    for (size_t i = 0; i + 3 < v.size(); i += 4)
                        if (v[i] == 9 || v[i] == 17 || v[i] == 2 || v[i] == 3) fprintf(stderr, " %u:%08x/%08x", v[i], v[i + 1], v[i + 2]);
                    fprintf(stderr, "\n");
                }
            }
            size_t k = 0;
            while (k < la.size() && k < lb.size() && la[k] == lb[k]) ++k;
            for (size_t i = (k / 4 > 4 ? k / 4 - 4 : 0) * 4; i < k + 24 && (i < la.size() || i < lb.size()); i += 4)
                fprintf(stderr, "  %3zu native %2u %08x %08x %08x | lifted %2u %08x %08x %08x\n", i / 4,
                        i < la.size() ? la[i] : 0, i < la.size() ? la[i + 1] : 0, i < la.size() ? la[i + 2] : 0,
                        i < la.size() ? la[i + 3] : 0, i < lb.size() ? lb[i] : 0, i < lb.size() ? lb[i + 1] : 0,
                        i < lb.size() ? lb[i + 2] : 0, i < lb.size() ? lb[i + 3] : 0);
        }
        if (++g_bad <= 10)
            fprintf(stderr, "MISMATCH case %u (%u objects, mode %u, mask %02x): memory %s%08x; events %zu/%zu%s; "
                    "eax %08x/%08x ecx %08x/%08x edx %08x/%08x esp %08x/%08x c0c2c3 %d%d%d/%d%d%d\n", idx, count,
                    M32(culler + off::kCullMode), M32(culler + off::kPlaneMask), first == ~0u ? "equal " : "differs at ",
                    first == ~0u ? 0 : kLo + first, la.size() / 4, lb.size() / 4, la == lb ? " (same)" : " (differ)",
                    a.eax, b.eax, a.ecx, b.ecx, a.edx, b.edx, a.esp, b.esp, a.c0, a.c2, a.c3, b.c0, b.c2, b.c3);
    }
}

double bench(bool native)
{
    Rng r;
    double us = 0;
    for (int k = 0; k < 300; ++k)
    {
        memset(arena(), 0, kSize);
        g_heap = kHeap;
        g_vt_node = make_vtable(cu::kNodeOnVisibleFn);
        g_vt_geom = make_vtable(0x00a7fd90u);
        g_vt_other = make_vtable(cu::kNodeOnVisibleFn);       // no recorder in the timing
        g_vt_fade = make_vtable(0x00b4e490u);
        g_vt_ssn = make_vtable(0x00b5f9b0u);
        g_vt_light = make_vtable(kFnLightOnVisible);
        g_vt_mb = make_vtable(0x00c46f60u);
        g_vt_aabb = make_vtable(0);
        M32(g_vt_aabb + 0x9c) = 0x00c387f0u;
        g_vt_shape2 = make_vtable(0);
        M32(g_vt_shape2 + 0x9c) = kFnOtherShape;
        g_shapes.clear();
        fade_globals(r);
        g_culler = 0;
        const uint32_t culler = make_culler(r);
        g_culler = culler;
        uint32_t count = 0;
        const uint32_t root = make_object(r, 0, count, 0);
        M32(M32(culler) + off::kVProcess) = cu::kProcessFn;
        FnvCpu& s = *g_a;
        memset(&s, 0, sizeof s);
        s.ecx = root;
        s.esp = kStackTop - 0x200;
        M32(s.esp + 4) = culler;
        fnvhook::set_native(cu::kCullFn, native);
        const auto t0 = std::chrono::steady_clock::now();
        f_00a59e00(s);
        us += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
    }
    return us / 300;
}

}  // namespace

int main(int argc, char** argv)
{
    fnv_gb = (uintptr_t)arena() - kLo;
    if (argc > 1 && !strcmp(argv[1], "--bench"))
    {
        const double tl = bench(false), tn = bench(true);
        printf("bench: culling walk (random trees up to ~400 objects): lifted %.1f us, native %.1f us per walk (%.1fx)\n",
               tl, tn, tl / tn);
        return 0;
    }
    const bool check = getenv("FNV_NATIVE_CHECK") && *getenv("FNV_NATIVE_CHECK") == '1';
    Rng r;
    const uint32_t n = 3000;
    for (uint32_t i = 0; i < n; ++i) run_case(r, i, check);
    printf("cull lifted oracle%s: %u walks (%u parallel, %llu objects, %llu recorded calls; %llu portal-graph "
           "ShadowSceneNodes, %llu rooms in branch A), %d differ; hook check-mode mismatches %d\n",
           check ? " (FNV_NATIVE_CHECK=1)" : "", n, g_parallel_cases, (unsigned long long)g_objects,
           (unsigned long long)g_events, (unsigned long long)g_portal_calls, (unsigned long long)g_room_calls, g_bad,
           g_log_mismatches.load());
    return g_bad || g_log_mismatches.load() ? 1 : 0;
}
