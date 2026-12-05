// Deterministic test vectors shared by the 32-bit oracle (original decomp code) and the native port. Both programs
// run RunVectors<Adapter>() and print one line per result with every float as its bit pattern; the test passes when
// the two outputs are identical. No libc needed (the oracle is freestanding).
#pragma once

struct Rng
{
    unsigned int s = 0x9e3779b9u;
    unsigned int next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    float uniform(float lo, float hi) { return lo + (hi - lo) * (float)(next() >> 8) * (1.0f / 16777216.0f); }
};

template <class Sink> struct Out
{
    Sink& sink;
    char buf[4096];
    int n = 0;
    void ch(char c) { if (n < 4090) buf[n++] = c; }
    void str(const char* s) { while (*s) ch(*s++); }
    void hex(unsigned int v) { ch(' '); for (int i = 7; i >= 0; i--) ch("0123456789abcdef"[(v >> (i * 4)) & 15]); }
    void f(float x) { unsigned int u; __builtin_memcpy(&u, &x, 4); hex(u); }
    void fs(const float* p, int k) { for (int i = 0; i < k; i++) f(p[i]); }
    void begin(const char* name, unsigned int i) { n = 0; str(name); hex(i); ch(':'); }
    void end() { ch('\n'); buf[n] = 0; sink.put(buf, n); }
};

inline void RandMat(Rng& r, float* m, float lo = -2.0f, float hi = 2.0f) { for (int i = 0; i < 9; i++) m[i] = r.uniform(lo, hi); }

template <class A, class Sink> void RunVectors(Sink& sink)
{
    Out<Sink> o{sink, {}};
    Rng r;
    const unsigned int N = 400;
    for (unsigned int i = 0; i < N; i++)
    {
        float a[9], b[9], c[9], v[3], w[3], t[3];
        RandMat(r, a);
        RandMat(r, b);
        for (int k = 0; k < 3; k++) { v[k] = r.uniform(-10, 10); w[k] = r.uniform(-10, 10); }
        float ang = r.uniform(-7.0f, 7.0f), ang2 = r.uniform(-4.0f, 4.0f), ang3 = r.uniform(-4.0f, 4.0f);

        A::MatMul(a, b, c); o.begin("matmul", i); o.fs(c, 9); o.end();
        A::MatVec(a, v, t); o.begin("matvec", i); o.fs(t, 3); o.end();
        A::Transpose(a, c); o.begin("transpose", i); o.fs(c, 9); o.end();
        A::TransposeTimes(a, b, c); o.begin("transposetimes", i); o.fs(c, 9); o.end();
        bool ok = A::Inverse(a, c); o.begin("inverse", i); o.hex(ok); if (ok) o.fs(c, 9); o.end();
        // a singular matrix every 8th vector
        if (i % 8 == 0) { float s[9] = {1, 2, 3, 2, 4, 6, a[6], a[7], a[8]}; ok = A::Inverse(s, c); o.begin("inverse_sing", i); o.hex(ok); o.end(); }
        o.begin("eq", i); o.hex(A::Eq(a, a)); o.hex(A::Eq(a, b)); o.end();
        A::MakeX(ang, c); o.begin("makex", i); o.fs(c, 9); o.end();
        A::MakeY(ang, c); o.begin("makey", i); o.fs(c, 9); o.end();
        A::MakeZ(ang, c); o.begin("makez", i); o.fs(c, 9); o.end();
        float ax[3] = {v[0], v[1], v[2]};
        float len = __builtin_sqrtf(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]);
        for (float& q : ax) q /= len;
        A::MakeRot(ang, ax, c); o.begin("makerot", i); o.fs(c, 9); o.end();
        A::FromXYZ(ang, ang2, ang3, c); o.begin("fromxyz", i); o.fs(c, 9); o.end();
        float e[3]; ok = A::ToXYZ(c, e); o.begin("toxyz", i); o.hex(ok); o.fs(e, 3); o.end();
        A::FromZXY(ang, ang2, ang3, c); o.begin("fromzxy", i); o.fs(c, 9); o.end();
        A::FromZYX(ang, ang2, ang3, c); o.begin("fromzyx", i); o.fs(c, 9); o.end();
        float aa[4]; A::AngleAxis(c, aa); o.begin("angleaxis", i); o.fs(aa, 4); o.end();
        // 180-degree and identity cases for the degenerate branches
        if (i % 16 == 0) {
            A::MakeRot(3.1415927f, ax, c); A::AngleAxis(c, aa); o.begin("angleaxis_pi", i); o.fs(aa, 4); o.end();
            float id[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1}; A::AngleAxis(id, aa); o.begin("angleaxis_id", i); o.fs(aa, 4); o.end();
            float lock[9]; A::FromXYZ(ang, 1.5707964f, ang3, lock); ok = A::ToXYZ(lock, e); o.begin("toxyz_lock", i); o.hex(ok); o.fs(e, 3); o.end();
        }
        // symmetric matrix for the eigen solver
        float sym[9] = {a[0], a[1], a[2], a[1], a[4], a[5], a[2], a[5], a[8]};
        if (i % 5 == 0) { sym[2] = sym[6] = 0.0f; }  // exercise the non-reflecting Tridiagonal branch
        float ev[3], evec[9]; A::Eigen(sym, ev, evec); o.begin("eigen", i); o.fs(ev, 3); o.fs(evec, 9); o.end();
        float sn[9]; for (int k = 0; k < 9; k++) sn[k] = ((unsigned int)k % 3 == i % 3) ? a[k] * 1e-9f : a[k];
        A::Snap(sn); o.begin("snap", i); o.fs(sn, 9); o.end();
        float in[6] = {v[0], v[1], v[2], w[0], w[1], w[2]}, outv[6];
        A::TransformVertices(a, w, 2, in, outv); o.begin("xformverts", i); o.fs(outv, 6); o.end();

        o.begin("length", i); o.f(A::Length(v)); o.end();
        float u[3] = {v[0], v[1], v[2]};
        if (i % 7 == 0) u[0] = u[1] = u[2] = 1e-8f;
        float l = A::Unitize(u); o.begin("unitize", i); o.f(l); o.fs(u, 3); o.end();
        A::UnitCross(v, i % 9 == 0 ? v : w, t); o.begin("unitcross", i); o.fs(t, 3); o.end();
        float pts[12] = {v[0], v[1], v[2], 0, w[0], w[1], w[2], 0, 0, 0, 0, 0};
        A::UnitizeVectors(pts, 3, 16); o.begin("unitizevecs", i); o.fs(pts, 12); o.end();
        o.begin("atan2", i); o.f(A::FastATan2(v[0], w[0])); o.f(A::FastATan2(0.0f, w[0])); o.f(A::FastATan2(v[0], 0.0f)); o.end();
        o.begin("acos", i); o.f(A::ACos(r.uniform(-1.2f, 1.2f))); o.end();

        float xa[13], xb[13], xc[13];
        for (int k = 0; k < 9; k++) { xa[k] = a[k]; xb[k] = b[k]; }
        for (int k = 0; k < 3; k++) { xa[9 + k] = v[k]; xb[9 + k] = w[k]; }
        xa[12] = r.uniform(0.1f, 3.0f); xb[12] = r.uniform(0.1f, 3.0f);
        A::XfMul(xa, xb, xc); o.begin("xfmul", i); o.fs(xc, 13); o.end();
        A::XfInvert(xa, xc); o.begin("xfinv", i); o.fs(xc, 13); o.end();
        o.begin("xfneq", i); o.hex(A::XfNeq(xa, xa)); o.hex(A::XfNeq(xa, xb)); o.end();
        A::XfIdentity(xc); o.begin("xfid", i); o.fs(xc, 13); o.end();
    }

    unsigned int table[256];
    A::SqrtTable(table); o.begin("sqrttable", 0); for (unsigned int k = 0; k < 256; k++) o.hex(table[k]); o.end();

    // BSSimpleArray<T,1024> growth/shrink policy on capacities the growth path produces
    unsigned int caps[] = {0, 4, 8, 16, 64, 512, 1024, 2048, 3072, 4096, 9216};
    for (unsigned int cap : caps)
        for (unsigned int k = 0; k <= 6; k++)
        {
            unsigned int size = k == 6 ? cap : (cap * k) / 6;
            unsigned int sz2 = size ? size - 1 : 0;
            o.begin("bspolicy", cap);
            o.hex(size); o.hex(A::ShouldGrow(size, cap)); o.hex(A::GrowSize(size, cap));
            o.hex(A::ShouldShrink(sz2, cap)); o.hex(A::ShrinkSize(sz2, cap)); o.end();
        }

    // NiTArray<unsigned int>: random SetAtGrow / Add / SetSize / SetAt, dumping the state after each step
    typename A::TArray* arr = A::NewTArray(4, 3);
    for (unsigned int i = 0; i < 600; i++)
    {
        unsigned int op = r.next() % 4, idx = r.next() % 40, val = (r.next() % 3 == 0) ? 0 : r.next();
        if (op == 0) A::TSetAtGrow(arr, idx, val);
        else if (op == 1) A::TAdd(arr, val);
        else if (op == 2) { if (r.next() % 4 == 0) A::TSetSize(arr, idx); }
        else { unsigned int mx = A::TState(arr, 1); if (mx) A::TSetAt(arr, idx % mx, val); }
        o.begin("tarray", i);
        o.hex(op); o.hex(A::TState(arr, 0)); o.hex(A::TState(arr, 1)); o.hex(A::TState(arr, 2));
        unsigned int sum = 0; for (unsigned int k = 0; k < A::TState(arr, 0); k++) sum = sum * 31 + A::TGet(arr, k);
        o.hex(sum); o.end();
    }

    // NiBound (center xyz, radius) and NiPlane (normal xyz, constant): every 10th vector puts a NaN, an infinity,
    // a signed zero or denormals where the comparisons and products decide
    const float qnan = __builtin_nanf(""), inf = __builtin_inff();
    for (unsigned int i = 0; i < 400; i++)
    {
        float b[4], b2[4], pl[4], xf[13], out[4];
        for (int k = 0; k < 3; k++) b[k] = r.uniform(-50, 50);
        b[3] = r.uniform(0.0f, 20.0f);
        for (int k = 0; k < 3; k++) pl[k] = r.uniform(-1, 1);
        pl[3] = r.uniform(-60, 60);
        for (int k = 0; k < 9; k++) xf[k] = r.uniform(-2, 2);
        for (int k = 0; k < 3; k++) xf[9 + k] = r.uniform(-100, 100);
        xf[12] = r.uniform(0.1f, 4.0f);
        for (int k = 0; k < 4; k++) b2[k] = b[k];
        if (i % 3 == 1) b2[i % 4] = r.uniform(-50, 50);
        if (i % 10 == 0)
        {
            const unsigned int c = (i / 10) % 7;
            if (c == 0) b[3] = qnan;
            if (c == 1) { b[0] = 0.0f; b2[0] = -0.0f; }
            if (c == 2) pl[3] = inf;
            if (c == 3) b[3] = 0.0f;
            if (c == 4) { b2[1] = qnan; b[1] = qnan; }
            if (c == 5) pl[3] = (pl[0] * b[0] + pl[1] * b[1] + pl[2] * b[2]) - b[3];   // on the boundary
            if (c == 6) { b[0] = 1e-40f; b2[0] = 1e-40f; b[3] = 1e-39f; pl[1] = -1e-41f; xf[12] = 1e-38f; }  // denormals
        }
        float rr = r.uniform(-5, 30);
        A::BoundSet(b, out); o.begin("bound_set", i); o.fs(out, 4); o.end();
        A::BoundSetRadius(b, rr, out); o.begin("bound_setr", i); o.fs(out, 4); o.end();
        A::BoundAssign(b, out); o.begin("bound_assign", i); o.fs(out, 4); o.end();
        A::BoundUpdate(b, xf, out); o.begin("bound_update", i); o.fs(out, 4); o.end();
        o.begin("bound_side", i); o.hex(A::BoundWhichSide(b, pl)); o.end();
        o.begin("bound_diff", i); o.hex(A::BoundDiff(b, b2)); o.hex(A::BoundDiff(b, b)); o.end();
    }
}
