// The native alpha-pass sort (fnvg::bsbatch, guest layout) behind the adapter of tests/vectors_bsbatch.h; prints the
// same lines as the 32-bit decomp oracle. The guest window is a host arena: guest addresses are the exe's, the host
// is LP64 (or ILP32), so this also shows the guest-layout code is independent of the host's pointer size.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "fnv/jobs.h"
#include "fnvg/bsbatch_sort.h"
#include "vectors_bsbatch.h"

namespace bs = fnvg::bsbatch;
using fnvg::gaddr;

namespace {

constexpr gaddr kLo = 0x01100000u, kSize = 0x00400000u;
constexpr gaddr kBounds = 0x01200000u, kGeoms = 0x01280000u, kPasses = 0x01300000u, kNodes = 0x01380000u;
constexpr gaddr kList = 0x013f0000u, kCamera = 0x013f1000u;

std::vector<uint8_t> g_arena(kSize);
fnvg::Mem g_m{(uintptr_t)g_arena.data() - kLo};
unsigned g_nb, g_np;
bs::Scratch g_sc;
fnv::jobs::Scheduler* g_js;

}  // namespace

struct Port
{
    static void Reset(const float* c, const float* d)
    {
        g_m.st<float>(kCamera + bs::off::kCamDirX, c[0]);
        g_m.st<float>(kCamera + bs::off::kCamDirY, c[1]);
        g_m.st<float>(kCamera + bs::off::kCamDirZ, c[2]);
        for (int i = 0; i < 4; i++) g_m.st<float>(bs::kDefaultBound + 4 * i, d[i]);
        g_nb = g_np = 0;
    }
    static unsigned Bound(const float* b)
    {
        for (int i = 0; i < 4; i++) g_m.st<float>(kBounds + 16 * g_nb + 4 * i, b[i]);
        return g_nb++;
    }
    static unsigned Pass(unsigned bound)
    {
        const gaddr geom = kGeoms + 0x30 * g_np, pass = kPasses + 8 * g_np;
        g_m.st<uint32_t>(geom + bs::off::kGeomWorldBound, bound == kNoBound ? 0 : kBounds + 16 * bound);
        g_m.st<uint32_t>(pass + bs::off::kPassGeometry, geom);
        return g_np++;
    }
    static int Compare(unsigned a, unsigned b, bool closest)
    {
        const bs::Camera c = bs::read_camera(g_m, kCamera);
        return bs::compare_depths(bs::depth_key(g_m, kPasses + 8 * a, c, closest),
                                  bs::depth_key(g_m, kPasses + 8 * b, c, closest));
    }
    static bool Sort(const unsigned* passes, unsigned n, bool closest, unsigned* order)
    {
        for (unsigned i = 0; i < n; i++)
        {
            const gaddr node = kNodes + 12 * i;
            g_m.st<uint32_t>(node + bs::off::kNodeElem, kPasses + 8 * passes[i]);
            g_m.st<uint32_t>(node + bs::off::kNodePrev, i ? node - 12 : 0);
            g_m.st<uint32_t>(node + bs::off::kNodeNext, i + 1 < n ? node + 12 : 0);
        }
        g_m.st<uint32_t>(kList + bs::off::kListHead, n ? kNodes : 0);
        g_m.st<uint32_t>(kList + bs::off::kListTail, n ? kNodes + 12 * (n - 1) : 0);
        bs::SortResult res;
        if (!bs::sort_pass_list(g_m, kList, bs::read_camera(g_m, kCamera), closest, g_sc, res, g_js)) return false;
        bool ok = true;
        unsigned k = 0;
        gaddr prev = 0;
        for (gaddr p = g_m.ptr(kList + bs::off::kListHead); p && k < n; p = g_m.ptr(p + bs::off::kNodeNext))
        {
            ok = ok && g_m.ptr(p + bs::off::kNodePrev) == prev;
            order[k++] = (g_m.ptr(p + bs::off::kNodeElem) - kPasses) / 8;
            prev = p;
        }
        return ok && k == n && g_m.ptr(kList + bs::off::kListTail) == prev;
    }
};

struct Sink { void put(const char* b, int n) { fwrite(b, 1, (size_t)n, stdout); } };

int main(int argc, char** argv)
{
    // --jobs N: compute depths on the job system (the output must not change)
    fnv::jobs::Config cfg;
    cfg.workers = argc > 2 && !strcmp(argv[1], "--jobs") ? atoi(argv[2]) : 0;
    fnv::jobs::Scheduler js(cfg);
    g_js = &js;
    Sink s;
    RunBsbatchVectors<Port>(s);
    return 0;
}
