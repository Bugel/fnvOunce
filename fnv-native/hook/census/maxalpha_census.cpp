// Measuring hook (not shipped; tools/build_hooked.py --extra hook/census/maxalpha_census.cpp): the virtual targets
// MaxAlphaCallback 0x0086a050 reaches. It is BSFadeNode::GetMaxAlpha's custom function (installed at 0x011f9134):
// ref = node->user data (0x009ad610); if ref and ref->vfunc[0x100]() then ref->vfunc[0x420]() else 1.0. Counts per
// (QUserData result kind, +0x100 target, +0x420 target), logged at powers of two; the original runs unchanged.
#include "fnv_hook.h"

#include <stdio.h>

#include <algorithm>
#include <mutex>
#include <unordered_map>
#include <vector>

void fo_0086a050(FnvCpu& s);

FNV_HOOK(0086a050, "census: MaxAlphaCallback");

namespace {
std::mutex g_m;
std::unordered_map<uint64_t, uint64_t> g_counts;
uint64_t g_total;
}  // namespace

void f_0086a050(FnvCpu& s_)
{
    FNV_ENTER(0x0086a050u);
    FnvCpu& s = s_;
    const uint32_t node = M32(s.esp + 4);
    fo_0086a050(s);
    // the user data the callback looked at: 0x009ad610 (a getter, thiscall) again, on a scratch copy of the state and
    // a stack area well below the live one
    FnvCpu t = s;
    t.ecx = node;
    t.esp = s.esp - 64;
    M32(t.esp) = 0x0086a05cu;
    FNV_DISPATCH(t, 0x009ad610u);
    const uint32_t ref = t.eax;
    uint64_t key = 0;
    if (ref) key = (uint64_t)M32(M32(ref) + 0x100) << 32 | M32(M32(ref) + 0x420);
    std::lock_guard<std::mutex> lk(g_m);
    ++g_counts[key];
    if ((++g_total & (g_total - 1)) == 0 && g_total >= (1u << 14))
    {
        std::vector<std::pair<uint64_t, uint64_t>> v(g_counts.begin(), g_counts.end());
        std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.second > b.second; });
        char line[160];
        snprintf(line, sizeof line, "[census] MaxAlphaCallback %llu calls, %zu target pairs\n", (unsigned long long)g_total, v.size());
        fnv_host_log(line);
        for (size_t i = 0; i < v.size() && i < 12; ++i)
        {
            snprintf(line, sizeof line, "[census]   +0x100 %08x +0x420 %08x: %5.2f%%%s\n", (uint32_t)(v[i].first >> 32),
                     (uint32_t)v[i].first, 100.0 * v[i].second / g_total, v[i].first ? "" : " (no user data)");
            fnv_host_log(line);
        }
    }
    FNV_PROF_LEAVE();
}
