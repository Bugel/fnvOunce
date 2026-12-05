// Measuring hook (not shipped: tools/build_hooked.py --extra hook/census/cull_census.cpp): which virtual targets the
// scene culling walk reaches. NiAVObject::Cull 0x00a59e00 is the entry for every object the walk visits; it calls
// the culler's Process (culler vtable +0x44), which calls the object's OnVisible (object vtable +0xd4). Counts per
// (Process target, OnVisible target) are logged at powers of two; the original runs unchanged.
#include "fnv_hook.h"

#include <stdio.h>

#include <algorithm>
#include <mutex>
#include <unordered_map>
#include <vector>

void fo_00a59e00(FnvCpu& s);

FNV_HOOK(00a59e00, "census: NiAVObject::Cull");

namespace {
std::mutex g_m;
std::unordered_map<uint64_t, uint64_t> g_counts;
uint64_t g_total;
}  // namespace

void f_00a59e00(FnvCpu& s_)
{
    FNV_ENTER(0x00a59e00u);
    FnvCpu& s = s_;
    const uint32_t obj = s.ecx, culler = M32(s.esp + 4);
    if (!(M8(obj + 0x30) & 1))
    {
        const uint64_t key = (uint64_t)M32(M32(culler) + 0x4c) << 32 | M32(M32(obj) + 0xd4);   // culler Append, OnVisible
        std::lock_guard<std::mutex> lk(g_m);
        ++g_counts[key];
        if ((++g_total & (g_total - 1)) == 0 && g_total >= (1u << 16))
        {
            std::vector<std::pair<uint64_t, uint64_t>> v(g_counts.begin(), g_counts.end());
            std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.second > b.second; });
            char line[160];
            snprintf(line, sizeof line, "[census] %llu culled objects, %zu (Process, OnVisible) pairs\n",
                     (unsigned long long)g_total, v.size());
            fnv_host_log(line);
            for (size_t i = 0; i < v.size() && i < 16; ++i)
            {
                snprintf(line, sizeof line, "[census]   Append %08x OnVisible %08x: %5.2f%%\n", (uint32_t)(v[i].first >> 32),
                         (uint32_t)v[i].first, 100.0 * v[i].second / g_total);
                fnv_host_log(line);
            }
        }
    }
    fo_00a59e00(s);
    FNV_PROF_LEAVE();
}
