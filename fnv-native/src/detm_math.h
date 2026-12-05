// Deterministic sin/cos/asin/acos built only from IEEE + - * / and sqrt, so the same source gives the same bits on
// i686 (SSE2), x86_64 and aarch64 when compiled with -ffp-contract=off. Used by the 32-bit oracle (which has no libm)
// and by the native test build, so differences in the comparison come from the ported code, not from libm.
#pragma once

namespace detm {

constexpr double PIO2_HI = 1.57079632673412561417e+00;
constexpr double PIO2_LO = 6.07710050650619224932e-11;
constexpr double TWO_OVER_PI = 6.36619772367581382433e-01;
constexpr double PI_2 = 1.57079632679489661923;

inline double sin_poly(double x)
{
    double x2 = x * x;
    return x * (1.0 + x2 * (-1.0 / 6 + x2 * (1.0 / 120 + x2 * (-1.0 / 5040 + x2 * (1.0 / 362880 + x2 * (-1.0 / 39916800 + x2 * (1.0 / 6227020800.0)))))));
}
inline double cos_poly(double x)
{
    double x2 = x * x;
    return 1.0 + x2 * (-0.5 + x2 * (1.0 / 24 + x2 * (-1.0 / 720 + x2 * (1.0 / 40320 + x2 * (-1.0 / 3628800 + x2 * (1.0 / 479001600.0))))));
}
inline void sincos(double x, double& s, double& c)
{
    double t = x * TWO_OVER_PI;
    long long k = static_cast<long long>(t >= 0 ? t + 0.5 : t - 0.5);
    double r = (x - static_cast<double>(k) * PIO2_HI) - static_cast<double>(k) * PIO2_LO;
    double sr = sin_poly(r), cr = cos_poly(r);
    switch (static_cast<int>(k & 3))
    {
    case 0: s = sr; c = cr; break;
    case 1: s = cr; c = -sr; break;
    case 2: s = -sr; c = -cr; break;
    default: s = -cr; c = sr; break;
    }
}
inline float sinf(float x) { double s, c; sincos(x, s, c); return static_cast<float>(s); }
inline float cosf(float x) { double s, c; sincos(x, s, c); return static_cast<float>(c); }

inline double asin_series(double x)  // |x| <= 0.5
{
    double x2 = x * x, term = x, sum = x;
    for (int n = 1; n < 40; n++)
    {
        term *= x2 * (2.0 * n - 1) * (2.0 * n - 1) / ((2.0 * n) * (2.0 * n + 1));
        sum += term;
    }
    return sum;
}
inline double asin(double x)
{
    double a = x < 0 ? -x : x;
    double r = a <= 0.5 ? asin_series(a) : PI_2 - 2.0 * asin_series(__builtin_sqrt((1.0 - a) * 0.5));
    return x < 0 ? -r : r;
}
inline double acos(double x) { return PI_2 - asin(x); }

}  // namespace detm
