// The scene culling walk in guest layout: slice 3 of docs/PORT_PLAN.md §6 (culling subsystem).
//
// Gamebryo culls a scene graph through virtual calls:
//   NiAVObject::Cull 0x00a59e00(culler)            not app-culled -> culler->Process(object)       (culler vt +0x44)
//   BSCullingProcess::Process 0x00c4ee90(object)   cull mode, flags, compound frustum -> DoCulling or OnVisible
//   NiCullingProcess::DoCulling 0x00a694e0(object) the six frustum planes still active (mask at culler+0x8c):
//                                                  wholly behind one -> culled; wholly in front -> plane off for the
//                                                  subtree; then object->OnVisible(culler) (object vt +0xd4); mask back
//   NiNode::OnVisible 0x00a5dbe0(culler)           bound radius != 0 -> Cull on each child
// Census on the Ultra crowd benchmark (hook/census/cull_census.cpp, 67 M objects): one culler type
// (BSCullingProcess); OnVisible targets BSFadeNode 0x00b4e490 53.6%, NiGeometry 0x00a7fd90 17.1% (culler->Append),
// NiNode 15.7%, BSMultiBoundNode 0x00c46f60 6.9%, BSTreeNode 0x0066bf50 5.8%, the rest < 1%.
//
// This header has the layout and the pure decisions (no side effects), shared by the native walk in
// hook/hook_cull.cpp and by its in-game check, which asks the lifted original the same questions.
#pragma once

#include <stdint.h>

#include "fnvg/guest.h"

namespace fnvg::cull {

constexpr gaddr kCullFn = 0x00a59e00u, kProcessFn = 0x00c4ee90u, kDoCullingFn = 0x00a694e0u;
constexpr gaddr kNodeOnVisibleFn = 0x00a5dbe0u;
constexpr gaddr kDefaultBound = 0x011f4288u;   // NiAVObject::GetWorldBound's answer for an object without one

namespace off {
// NiAVObject
constexpr uint32_t kWorldBound = 0x20, kFlags = 0x30, kVOnVisible = 0xd4;
// NiNode
constexpr uint32_t kChildren = 0xa0, kChildCount = 0xa6;
// NiBound
constexpr uint32_t kRadius = 0x0c;
// NiCullingProcess / BSCullingProcess
constexpr uint32_t kVProcess = 0x44, kPlanes = 0x2c, kPlaneMask = 0x8c, kCullMode = 0x90, kCompound = 0xc0;
constexpr uint32_t kCompoundCount = 0x28;      // BSCompoundFrustum: non-zero = in use
}  // namespace off

namespace flag {
constexpr uint32_t kAppCulled = 0x1, kAlwaysVisible = 0x800, kForceVisit = 0x1000, kForceHidden = 0x100000;
}

// x87 compare state as the recomp keeps it (c0/c2/c3), and the three scratch registers a caller may see
struct Regs
{
    uint32_t eax, ecx, edx;
    int c0, c2, c3;
};

inline void fcom(Regs& r, double a, double b)          // fnv_lift_ops.h FCOM
{
    if (a != a || b != b) r.c3 = r.c2 = r.c0 = 1;
    else { r.c3 = a == b; r.c2 = 0; r.c0 = a < b; }
}

// NiBound::WhichSide 0x004b6100 (bound, plane): 2 = wholly behind (d <= -r), 1 = wholly in front (d >= r), 0 = both
// or NaN. d = float(float(plane.n . center) - plane.c), products and sums in double. Registers as the original leaves
// them: eax = side, ecx = edx = bound, and the last compare's c0/c2/c3 (the recomp's native 0x004b6100, checked
// against the lifted original in game, does the same).
inline uint32_t which_side(Mem m, gaddr b, gaddr pl, Regs& r)
{
    double x = (double)m.f32(pl) * (double)m.f32(b);
    x = x + (double)m.f32(pl + 4) * (double)m.f32(b + 4);
    x = x + (double)m.f32(pl + 8) * (double)m.f32(b + 8);
    const double d = (double)rf((double)rf(x) - (double)m.f32(pl + 12));
    const double rad = (double)m.f32(b + off::kRadius);
    const bool nan = d != d || rad != rad;
    fcom(r, d, -rad);
    uint32_t side;
    if (!(d > -rad) && !nan) side = 2;
    else
    {
        fcom(r, rad, d);
        side = !(rad > d) && !nan ? 1 : 0;
    }
    r.eax = side;
    r.ecx = b;
    r.edx = b;
    return side;
}

// What BSCullingProcess::Process decides for one object, before any OnVisible (mask: the culler's active planes,
// mode: its cull mode; both as they are at that point of the walk)
enum class Path
{
    kNone,          // nothing happens (app-culled object, cull mode 2, or force-hidden)
    kOnVisible,     // OnVisible right away, the plane mask as it is
    kPlanes,        // DoCulling: the plane test decides
    kCompound,      // the compound-frustum path: left to the original
};

inline Path process_path(Mem m, gaddr culler, gaddr obj, uint32_t mask, uint32_t mode)
{
    if (mode == 2) return Path::kNone;
    if (mode == 1) return Path::kOnVisible;
    const uint32_t f = m.u32(obj + off::kFlags);
    if (f & flag::kForceVisit) return (f & flag::kForceHidden) ? Path::kNone : Path::kOnVisible;
    const gaddr ctrl = m.ptr(culler + off::kCompound);
    if (ctrl && m.u32(ctrl + off::kCompoundCount) && mode != 3) return Path::kCompound;
    if ((f & flag::kAlwaysVisible) || !mask) return Path::kOnVisible;
    return Path::kPlanes;
}

// DoCulling's plane loop on `mask` (the culler's active planes): false = culled. Planes the bound is wholly in front of
// are cleared from mask. r gets the registers and compare state of the last WhichSide (unchanged if none ran).
inline bool planes_visible(Mem m, gaddr culler, gaddr obj, uint32_t& mask, Regs& r)
{
    uint32_t bit = 1;
    gaddr pl = culler + off::kPlanes;
    for (uint32_t i = 0; i < 6; ++i, pl += 16, bit = bit << 1 | bit >> 31)
    {
        if (!(mask & bit)) continue;
        gaddr b = m.ptr(obj + off::kWorldBound);       // GetWorldBound 0x0043d450
        if (b) r.edx = b;
        else b = kDefaultBound;
        const uint32_t side = which_side(m, b, pl, r);
        if (side == 2) return false;
        if (side == 1)
        {
            r.edx = ~bit;
            mask &= ~bit;
        }
    }
    return true;
}

// DoCulling's / NiNode::OnVisible's early test: no world bound, or a radius of exactly 0 (fldz; fcomp; jnp)
inline bool zero_bound(Mem m, gaddr obj, Regs& r)
{
    const gaddr b = m.ptr(obj + off::kWorldBound);
    r.eax = b;
    if (!b) return true;
    fcom(r, 0.0, (double)m.f32(b + off::kRadius));
    return r.c3 && !r.c2;
}

// ---- BSMultiBoundNode (slice 3d) ----------------------------------------------------------------------------------
// BSMultiBoundNode::OnVisible 0x00c46f60: if enabled (u16 +0xa8) and the cull mode is not 3 or 1, its multibound
// (+0xac) shape (+0xc) decides: the shape caches its answer for the frame at shape+8 (0 = not tested yet, 1 = in,
// 2 = out); with cull mode 4 it is always tested. The test is the shape's WithinFrustum (vtable +0x9c) on the culler's
// planes (culler+0x2c, active mask at +0x60 = culler+0x8c). If it passes, the children are culled with the cull mode
// set to the node's (+0xb0) unless the mode was 3, and the mode put back after.
constexpr gaddr kMultiBoundOnVisibleFn = 0x00c46f60u;
constexpr gaddr kAabbWithinFn = 0x00c387f0u;          // BSMultiBoundAABB::WithinFrustum
constexpr gaddr kObbWithinFn = 0x00c36f20u, kSphereWithinFn = 0x00c50210u, kCapsuleWithinFn = 0x00c61230u;
constexpr gaddr kZeroD = 0x01012060u;                 // the double 0.0 the exe compares with
constexpr gaddr kUnitX = 0x011a946cu, kUnitY = 0x011a9478u, kUnitZ = 0x011a9484u;
namespace off {
constexpr uint32_t kMbEnabled = 0xa8, kMbBound = 0xac, kMbChildMode = 0xb0, kMbShape = 0x0c, kMbState = 0x08;
constexpr uint32_t kVWithin = 0x9c, kAabbCenter = 0x0c, kAabbExtent = 0x18;
}  // namespace off

// NiCamera::ClassifyPoint-style plane test 0x0049da80 == 2 ("below"): d = float(dot (unrounded) - constant) < 0.0
inline bool point_below(Mem m, gaddr pl, const float p[3])
{
    double x = (double)m.f32(pl) * (double)p[0];
    x = x + (double)m.f32(pl + 4) * (double)p[1];
    x = x + (double)m.f32(pl + 8) * (double)p[2];
    const double d = (double)rf(x - (double)m.f32(pl + 12));
    return d < m.f64(kZeroD);
}

// BSMultiBoundAABB::WithinFrustum 0x00c387f0 on the culler's planes with active mask `mask`. The corners are
// GetVertices 0x00c39270's: k = unit * extent per axis (0x0045bb20), corner j = ((center +- kX) +- kY) +- kZ
// (0x00439e90 / 0x00439ef0; bit 2 of j flips X, bit 1 Y, bit 0 Z), each operation rounded to float. A flat box (z
// extent == 0.0) tests only the odd corners. False if some active plane has every tested corner below it.
inline bool aabb_within(Mem m, gaddr shape, gaddr culler, uint32_t mask)
{
    float k[3][3];
    const gaddr units[3] = {kUnitX, kUnitY, kUnitZ};
    for (int a = 0; a < 3; ++a)
        for (int i = 0; i < 3; ++i)
            k[a][i] = rf((double)m.f32(shape + off::kAabbExtent + 4 * a) * (double)m.f32(units[a] + 4 * i));
    const bool flat = (double)m.f32(shape + 0x20) == m.f64(kZeroD);
    float v[8][3];
    for (int j = 0; j < 8; ++j)
        for (int i = 0; i < 3; ++i)
        {
            const double c = (double)m.f32(shape + off::kAabbCenter + 4 * i);
            const float x = rf((j & 4) ? c - (double)k[0][i] : c + (double)k[0][i]);
            const float y = rf((j & 2) ? (double)x - (double)k[1][i] : (double)x + (double)k[1][i]);
            v[j][i] = rf((j & 1) ? (double)y - (double)k[2][i] : (double)y + (double)k[2][i]);
        }
    for (int pi = 0; pi < 6; ++pi)
    {
        if (!(mask & (1u << pi))) continue;
        bool all_out = true;
        for (int j = 0; j < 8; ++j)
        {
            if (flat && (j % 2) == 0) continue;
            if (!point_below(m, culler + off::kPlanes + 16 * pi, v[j])) all_out = false;
        }
        if (all_out) return false;
    }
    return true;
}

}  // namespace fnvg::cull
