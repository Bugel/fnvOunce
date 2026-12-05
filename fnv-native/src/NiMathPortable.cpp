// Deterministic transcendental backend (same bits on every target). Linked by the test build instead of
// NiMathLibm.cpp; a shipping build could use it too where cross-platform determinism matters.
#include "detm_math.h"
#include "fnv/NiMath.h"

namespace fnv {
float NiSinf(float f) { return detm::sinf(f); }
float NiCosf(float f) { return detm::cosf(f); }
double NiAcosD(double d) { return detm::acos(d); }
double NiAsinD(double d) { return detm::asin(d); }
}  // namespace fnv
