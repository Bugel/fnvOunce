// Measuring hook (not shipped; tools/build_hooked.py --extra hook/census/ssn_census.cpp): what ShadowSceneNode::OnVisible
// 0x00b5f9b0 does with a portal graph. Per call: which branch (A: rooms, then children from 4; B: all children, then
// lights), how many room groups (portal graph +0x30 list) and always-render objects (+0x08 array?), the child count,
// and how many objects the culling hook sees from the children loop (return 0x00b5fbd3), the always-render loop
// (0x00b5fce5) and in total during the call. The original runs unchanged.
#include "fnv_hook.h"

#include <stdio.h>

#include <atomic>

void fo_00b5f9b0(FnvCpu& s);

FNV_HOOK(00b5f9b0, "census: ShadowSceneNode::OnVisible");

std::atomic<uint64_t> g_ssn_culls_children, g_ssn_culls_always, g_ssn_culls_total;
std::atomic<int> g_ssn_active;
namespace {
std::atomic<uint64_t> g_calls, g_branch_a, g_groups, g_children, g_portal;
}

void f_00b5f9b0(FnvCpu& s_)
{
    FNV_ENTER(0x00b5f9b0u);
    FnvCpu& s = s_;
    const uint32_t node = s.ecx, culler = M32(s.esp + 4), pg = M32(node + 0x1e0);
    if (pg)
    {
        ++g_portal;
        const uint32_t mode = M32(culler + 0x90);
        const bool a = !M8(node + 0x1dc) && mode != 1 && mode != 3;
        g_branch_a += a;
        uint32_t groups = 0;
        for (uint32_t p = M32(pg + 0x30); p && groups < 100000; p = M32(p)) ++groups;
        g_groups += groups;
        g_children += M16(node + 0xa6);
    }
    const uint64_t before_c = g_ssn_culls_children, before_a = g_ssn_culls_always, before_t = g_ssn_culls_total;
    (void)before_c; (void)before_a; (void)before_t;
    ++g_ssn_active;
    fo_00b5f9b0(s);
    --g_ssn_active;
    const uint64_t n = ++g_calls;
    if ((n & (n - 1)) == 0 && n >= 256)
    {
        char line[400];
        snprintf(line, sizeof line, "[census] ShadowSceneNode::OnVisible %llu calls, %llu with a portal graph, branch A %llu; "
                 "avg %.1f room groups, %.1f children; culls from the children loop %llu, always-render loop %llu, "
                 "all during the call %llu\n", (unsigned long long)n, (unsigned long long)g_portal.load(),
                 (unsigned long long)g_branch_a.load(), g_portal ? (double)g_groups / g_portal : 0.0,
                 g_portal ? (double)g_children / g_portal : 0.0, (unsigned long long)g_ssn_culls_children.load(),
                 (unsigned long long)g_ssn_culls_always.load(), (unsigned long long)g_ssn_culls_total.load());
        fnv_host_log(line);
    }
    FNV_PROF_LEAVE();
}
