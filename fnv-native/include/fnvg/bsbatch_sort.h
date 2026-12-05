// BSBatchRenderer::SortAlphaPasses (0x00b99a10) in guest layout: the first native slice of the render-submission
// subsystem (docs/PORT_PLAN.md §6). The exe sorts the two alpha-pass lists of a batch renderer back to front with a
// bottom-up merge sort on the linked list (0x00b99630) and a comparator (0x00b98b20) that recomputes both depths on every
// comparison. The port computes each pass's depth once (in parallel for long lists), runs the same merge on an array of
// indices, and relinks the nodes: the same comparisons in the same order, so the same result for every input,
// including NaN depths, for which the comparator is not a consistent order.
//
// What the exe does, from the lifted code (the decomp's names in brackets are partly wrong):
//   - depth(pass) = dot(bound center, camera dir) [- bound radius if "closest point"], where bound = the pass's
//     geometry's world bound (geometry+0x20, or the default bound at 0x011f4288 if null) and camera dir = column 0 of
//     the camera's world rotation (camera+0x68/0x74/0x80; the decomp calls it GetWorldTranslation, it is not).
//     Rounding: products and sums in double ((x*x' + y*y') + z*z'), stored as float; minus the radius in double,
//     stored as float.
//   - cmp(a, b) = 0 if depth a == depth b, 1 if a < b, else -1 (NaN: -1 both ways). Merge takes the left node when
//     cmp(left, right) <= 0: farthest first, stable.
#pragma once

#include <stdint.h>

#include <vector>

#include "fnvg/guest.h"

namespace fnv::jobs { class Scheduler; }

namespace fnvg::bsbatch {

// Guest layout (32-bit exe offsets)
namespace off {
constexpr uint32_t kRendererAlphaGroup0 = 0x70;   // BSBatchRenderer: two pass groups whose list at +0xc is sorted
constexpr uint32_t kRendererAlphaGroup1 = 0x74;
constexpr uint32_t kGroupList = 0x0c;
constexpr uint32_t kListHead = 0x04;              // persistent pass list: head, tail, cached free nodes
constexpr uint32_t kListTail = 0x08;
constexpr uint32_t kListCache = 0x0c;
constexpr uint32_t kNodeNext = 0x00;              // list node: next, prev, element (a render pass)
constexpr uint32_t kNodePrev = 0x04;
constexpr uint32_t kNodeElem = 0x08;
constexpr uint32_t kPassGeometry = 0x00;          // render pass: its geometry
constexpr uint32_t kGeomWorldBound = 0x20;        // NiAVObject: world bound pointer (NiBound: center xyz, radius)
constexpr uint32_t kBoundRadius = 0x0c;
constexpr uint32_t kCamDirX = 0x68;               // NiAVObject world rotation, column 0
constexpr uint32_t kCamDirY = 0x74;
constexpr uint32_t kCamDirZ = 0x80;
}  // namespace off

// Exe globals the sort uses
constexpr gaddr kDefaultBound = 0x011f4288u;     // used when a geometry has no world bound
constexpr gaddr kSortCamera = 0x011ffe38u;       // SortAlphaPasses stores its arguments here for the comparator
constexpr gaddr kSortClosest = 0x011ffe35u;

struct Camera
{
    float dx, dy, dz;
};
inline Camera read_camera(Mem m, gaddr cam)
{
    return {m.f32(cam + off::kCamDirX), m.f32(cam + off::kCamDirY), m.f32(cam + off::kCamDirZ)};
}

// The depth the comparator 0x00b98b20 computes for one pass (node element), as the exe rounds it.
inline float depth_key(Mem m, gaddr pass, const Camera& c, bool closest)
{
    const gaddr geom = m.ptr(pass + off::kPassGeometry);
    gaddr b = m.ptr(geom + off::kGeomWorldBound);
    if (!b) b = kDefaultBound;
    double d = (double)m.f32(b) * (double)c.dx;
    d = d + (double)m.f32(b + 4) * (double)c.dy;
    d = d + (double)m.f32(b + 8) * (double)c.dz;
    const float dot = rf(d);
    if (!closest) return dot;
    return rf((double)dot - (double)m.f32(b + off::kBoundRadius));
}

// The comparator's decision on two depths.
inline int compare_depths(float a, float b)
{
    if (a == b) return 0;
    if (a < b) return 1;
    return -1;
}

// What the exe's 0x00b99630 leaves in registers, for the hook (the merge sort's last state)
struct SortResult
{
    uint32_t count = 0;      // nodes in the list
    gaddr tail = 0;          // ecx after a non-empty sort: the last node
    uint32_t run = 0;        // edx after a non-empty sort: the run length after the last pass (2^passes)
};

struct Scratch
{
    std::vector<gaddr> nodes;
    std::vector<float> keys;
    std::vector<uint32_t> a, b;
};

// Lists longer than this are left to the original code (a cycle would make the exe loop forever).
constexpr uint32_t kMaxNodes = 1u << 20;

// Sorts the pass list at `list` (the +0xc list of a pass group) as 0x00b99630 does with the comparator 0x00b98b20,
// without 0x00b99630's first step (0x00b63e90, returning cached nodes to the shared pool), which the caller makes.
// js: depths of long lists are computed in parallel (nullptr: on this thread). false: the list is longer than
// kMaxNodes and nothing was changed.
bool sort_pass_list(Mem m, gaddr list, const Camera& cam, bool closest, Scratch& sc, SortResult& out,
                    fnv::jobs::Scheduler* js = nullptr);

}  // namespace fnvg::bsbatch
