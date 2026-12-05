// Test vectors for the batch renderer's alpha-pass sort (include/fnvg/bsbatch_sort.h), shared by the 32-bit decomp
// oracle (tests/oracle/oracle_bsbatch.cpp: the decomp's 0x00b99630 and 0x00b98b20 compiled for i686) and the port
// (tests/port_bsbatch.cpp). Freestanding: no libc.
//
// Adapter A:
//   static void Reset(const float* cam_dir3, const float* default_bound4);
//   static unsigned Bound(const float* b4);                    // center xyz, radius -> handle
//   static unsigned Pass(unsigned bound);                       // kNoBound: the geometry has no world bound
//   static int Compare(unsigned pass_a, unsigned pass_b, bool closest);
//   static bool Sort(const unsigned* passes, unsigned n, bool closest, unsigned* order);   // false: broken prev links
#pragma once

#include "vectors.h"

constexpr unsigned kNoBound = 0xffffffffu;
constexpr unsigned kMaxBsbatchItems = 4096;

namespace bsv {

inline float bits_f(unsigned u) { float f; __builtin_memcpy(&f, &u, 4); return f; }

// Inputs are made without rounding: an integer times a power of two is exact in float, so the oracle (built with
// -ffp-eval-method=double) and the port see the same bits. (Rng::uniform rounds, and differently under that flag.)
inline float exact(Rng& r, int lo, int hi, float pow2_step)
{
    return (float)(lo + (int)(r.next() % (unsigned)(hi - lo + 1))) * pow2_step;
}
inline unsigned f_bits(float f) { unsigned u; __builtin_memcpy(&u, &f, 4); return u; }

inline float special(Rng& r, float normal)
{
    switch (r.next() % 40)
    {
    case 0: return __builtin_nanf("");
    case 1: return __builtin_inff();
    case 2: return -__builtin_inff();
    case 3: return 0.0f;
    case 4: return -0.0f;
    case 5: return 1e-40f;
    default: return normal;
    }
}
inline float nudge(Rng& r, float f)
{
    unsigned u = f_bits(f);
    if ((u & 0x7f800000u) == 0x7f800000u) return f;
    return bits_f(u + (int)(r.next() % 7) - 3);
}

template <class A> struct Scene
{
    unsigned passes[kMaxBsbatchItems];
    float bounds[kMaxBsbatchItems][4];
    unsigned nb = 0, np = 0;

    void bound_like(Rng& r, float* b)
    {
        const unsigned k = r.next() % 4;
        if (nb && k == 0)                                       // a near twin: depths a few ulp apart
        {
            const float* s = bounds[r.next() % nb];
            for (int i = 0; i < 4; i++) b[i] = s[i];
            const unsigned i0 = r.next() % 4, i1 = r.next() % 4;
            b[i0] = nudge(r, b[i0]);
            b[i1] = nudge(r, b[i1]);
            return;
        }
        const bool far = r.next() % 4 == 0;                    // +-1e6 in 1/16 steps, or +-1000 in 1/1024 steps
        for (int i = 0; i < 3; i++)
            b[i] = special(r, far ? exact(r, -16000000, 16000000, 0.0625f) : exact(r, -1024000, 1024000, 1.0f / 1024));
        b[3] = special(r, exact(r, 0, 60 * 1024, 1.0f / 1024));
    }
    void build(Rng& r, unsigned n)
    {
        const float u = 1.0f / (1 << 22);
        float cam[3] = {exact(r, -(1 << 22), 1 << 22, u), exact(r, -(1 << 22), 1 << 22, u), exact(r, -(1 << 22), 1 << 22, u)};
        if (r.next() % 30 == 0) cam[r.next() % 3] = __builtin_nanf("");
        const float v = 1.0f / 1024;
        float def[4] = {exact(r, -102400, 102400, v), exact(r, -102400, 102400, v), exact(r, -102400, 102400, v),
                        exact(r, 0, 10240, v)};
        A::Reset(cam, def);
        nb = np = 0;
        unsigned handles[kMaxBsbatchItems];
        for (unsigned i = 0; i < n; i++)
        {
            unsigned h = kNoBound;
            if (r.next() % 10 != 0)
            {
                if (nb && r.next() % 8 == 0) h = handles[r.next() % nb];      // shared bound: equal depths
                else
                {
                    bound_like(r, bounds[nb]);
                    h = handles[nb] = A::Bound(bounds[nb]);
                    nb++;
                }
            }
            passes[np++] = A::Pass(h);
        }
    }
};

}  // namespace bsv

template <class A, class Sink> void RunBsbatchVectors(Sink& sink)
{
    Out<Sink> o{sink, {}};
    Rng r;
    static bsv::Scene<A> sc;
    // the comparator on pairs (many near twins: rounding decides)
    for (unsigned i = 0; i < 60; i++)
    {
        sc.build(r, 200);
        for (unsigned k = 0; k < 100; k++)
        {
            const unsigned a = sc.passes[r.next() % sc.np], b = sc.passes[r.next() % sc.np];
            const bool closest = r.next() & 1;
            o.begin("bcmp", i * 100 + k);
            o.hex((unsigned)A::Compare(a, b, closest));
            o.hex((unsigned)A::Compare(b, a, closest));
            o.end();
        }
    }
    // whole sorts: output the resulting order (pass index per position)
    static const unsigned sizes[] = {0, 1, 2, 3, 4, 5, 7, 8, 9, 15, 16, 17, 31, 32, 33, 100, 255, 256, 257, 600};
    unsigned order[kMaxBsbatchItems];
    for (unsigned i = 0; i < 400; i++)
    {
        const unsigned n = i < 40 ? sizes[i % 20] : (r.next() % 4 == 0 ? r.next() % 1000 : r.next() % 50);
        sc.build(r, n);
        const bool closest = r.next() & 1;
        const bool links = A::Sort(sc.passes, n, closest, order);
        o.begin("bsort", i);
        o.hex(n);
        o.hex(closest);
        o.hex(links);
        // the order as positions in the input, compressed to a hash to keep lines short, plus the first 8 entries
        unsigned h = 2166136261u;
        for (unsigned k = 0; k < n; k++) h = (h ^ order[k]) * 16777619u;
        o.hex(h);
        for (unsigned k = 0; k < n && k < 8; k++) o.hex(order[k]);
        o.end();
    }
}
