// Portable replacements for the scalar helpers the decomp binds to exe addresses or writes in x87 assembly.
//
// Decomp origin                                   -> here
//   NiSinCos_004169a0 / fnv_SinCos (__asm fsincos)  -> NiSinCos (libm double sin/cos, rounded: matches the recomp's
//                                                     fsincos per platform; NiMathPortable.cpp is the decomp-proxy test build)
//   NiSqrt_004579e0 -> sqrt_004019b0               -> NiSqrt
//   NiAbs_00408820 (returns double)                -> NiAbs
//   AcosClamped 0x00a58510 + g_fA58510Pi           -> NiACos
//   S_00a592c0_ASin + DAT_011a9444                 -> NiASin
//   NiFastATan2 0x00a811f0 + DAT_011ab3f8          -> NiFastATan2
//   DAT_01017cf8 (double 1e-6f), DAT_0109afc4      -> NI_EPSILON_D, NI_SNAP_EPSILON_D
#pragma once

namespace fnv {

constexpr float NI_PI = 3.1415927f;        // g_fA58510Pi (0x0109afc0) holds this value
constexpr float NI_HALF_PI = 1.5707964f;   // DAT_011a9444, DAT_011ab3f8
// The exe stores these as doubles converted from float literals; comparisons are done in double.
constexpr double NI_EPSILON_D = static_cast<double>(1e-6f);       // DAT_01017cf8
constexpr double NI_SNAP_EPSILON_D = static_cast<double>(1e-8f);  // DAT_0109afc4

// Transcendentals go through these so a build can swap the implementation (libm, or the deterministic one the tests
// use to compare bit-for-bit with the 32-bit oracle).
float NiSinf(float);
float NiCosf(float);
double NiAcosD(double);
double NiAsinD(double);

inline void NiSinCos(float fRadians, float& fSin, float& fCos)
{
    fSin = NiSinf(fRadians);
    fCos = NiCosf(fRadians);
}

inline float NiSqrt(float f) { return __builtin_sqrtf(f); }
inline double NiAbs(float f) { return __builtin_fabs(static_cast<double>(f)); }
inline float NiAbsF(float f) { return __builtin_fabsf(f); }

// 0x00a58510: acos clamped to [-1, 1].
inline float NiACos(float fValue)
{
    if (-1.0 < fValue)
        return fValue < 1.0f ? static_cast<float>(NiAcosD(fValue)) : 0.0f;
    return NI_PI;
}

// inline asin used by ToEulerAnglesXYZ (0x00a592c0).
inline float NiASin(float fValue)
{
    if ((-(double)(1.0f)) < fValue)
        return fValue < 1.0f ? static_cast<float>(NiAsinD(fValue)) : NI_HALF_PI;
    return (float)(-(double)(NI_HALF_PI));
}

float NiFastATan2(float fY, float fX);

// NiPoint3 sqrt lookup (0x00a59b50 InitSqrtTable): 256 mantissa entries, used by the fast vector normaliser.
const unsigned int* NiGetSqrtTable();

}  // namespace fnv
