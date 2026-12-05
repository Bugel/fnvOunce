// Default transcendental backend: the platform libm.
#include <cmath>

#include "fnv/NiMath.h"

namespace fnv {
// The recomp lifts the exe's fsincos as host libm DOUBLE sin/cos of the x87 value (fnv-web-recomp
// tools/lift_stubs.py), rounded where the exe stores the float: so double, then round. libm-dependent: this matches
// the recomp per platform (both call that platform's libm), not bit-for-bit across platforms.
float NiSinf(float f) { return (float)std::sin((double)f); }
float NiCosf(float f) { return (float)std::cos((double)f); }
double NiAcosD(double d) { return std::acos(d); }
double NiAsinD(double d) { return std::asin(d); }
}  // namespace fnv
