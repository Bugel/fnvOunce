// BSBatchRenderer alpha-pass sort in guest layout (include/fnvg/bsbatch_sort.h).
#include "fnvg/bsbatch_sort.h"

#include "fnv/jobs.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#elif defined(__GNUC__)
#pragma GCC optimize("fp-contract=off")
#endif

namespace fnvg::bsbatch {

bool sort_pass_list(Mem m, gaddr list, const Camera& cam, bool closest, Scratch& sc, SortResult& out,
                    fnv::jobs::Scheduler* js)
{
    out = SortResult();
    sc.nodes.clear();
    for (gaddr n = m.ptr(list + off::kListHead); n; n = m.ptr(n + off::kNodeNext))
    {
        if (sc.nodes.size() >= kMaxNodes) return false;
        sc.nodes.push_back(n);
    }
    const uint32_t count = (uint32_t)sc.nodes.size();
    out.count = count;
    if (!count) return true;

    // depths: one per pass; each reads only its own pass, geometry and bound
    sc.keys.resize(count);
    const gaddr* nodes = sc.nodes.data();
    float* keys = sc.keys.data();
    auto depths = [&](uint32_t b, uint32_t e) {
        for (uint32_t i = b; i < e; ++i) keys[i] = depth_key(m, m.ptr(nodes[i] + off::kNodeElem), cam, closest);
    };
    if (js && count >= 512) js->parallel_for(count, 256, depths);
    else depths(0, count);

    // 0x00b99630's bottom-up merge: runs of `run` nodes from the front, pairwise; the left node wins ties
    sc.a.resize(count);
    sc.b.resize(count);
    uint32_t* src = sc.a.data();
    uint32_t* dst = sc.b.data();
    for (uint32_t i = 0; i < count; ++i) src[i] = i;
    uint32_t run = 1, merges;
    do
    {
        merges = 0;
        uint32_t o = 0;
        for (uint32_t p = 0; p < count;)
        {
            ++merges;
            const uint32_t lend = p + run < count ? p + run : count;
            const uint32_t rend = lend + run < count ? lend + run : count;
            uint32_t l = p, r = lend;
            while (l < lend || r < rend)
            {
                if (l < lend && (r == rend || compare_depths(keys[src[l]], keys[src[r]]) <= 0)) dst[o++] = src[l++];
                else dst[o++] = src[r++];
            }
            p = rend;
        }
        uint32_t* t = src;
        src = dst;
        dst = t;
        run *= 2;
    } while (merges != 1);

    // relink in the new order: what the list merge leaves in every node
    gaddr prev = 0;
    for (uint32_t i = 0; i < count; ++i)
    {
        const gaddr n = nodes[src[i]];
        if (prev) m.st<uint32_t>(prev + off::kNodeNext, n);
        else m.st<uint32_t>(list + off::kListHead, n);
        m.st<uint32_t>(n + off::kNodePrev, prev);
        prev = n;
    }
    m.st<uint32_t>(prev + off::kNodeNext, 0);
    m.st<uint32_t>(list + off::kListTail, prev);
    out.tail = prev;
    out.run = run;
    return true;
}

}  // namespace fnvg::bsbatch
