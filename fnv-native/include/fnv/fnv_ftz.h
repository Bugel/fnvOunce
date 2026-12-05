// fnv_ftz.h — Havok denormal-flush, per the FP POLICY in loop/STATE.md.
//
// The original exe sets x86 MXCSR FTZ=1 (DAZ=0) ONLY on Havok worker threads (hkWorkerThreadFunc,
// `or ecx, 0x8000`); the main thread and the CRT default keep FTZ=0/DAZ=0. Switch 2's A78C (ARMv8.2,
// no FEAT_AFP) cannot reproduce x86 FTZ-only in hardware (FPCR.FZ = FTZ+DAZ together), so:
//   - FPCR.FZ stays 0 everywhere  -> denormal INPUTS preserved (matches x86 DAZ=0 on every thread).
//   - denormal RESULTS are flushed to +/-0 in SOFTWARE, gated by a thread-local flag that mirrors the
//     exe's per-thread MXCSR. x86 detects tininess AFTER rounding, so a post-op magnitude check matches.
//
// Usage by the rewriter for an FTZ-sensitive function: hoist the flag read once at entry
//   const bool _ftz = fnv::GetThreadFtz();
// then wrap each SSE-equivalent float op result:  fnv::FtzFlush(a + b, _ftz), fnv::FtzFlush(a * b, _ftz).
// On the main thread _ftz is false and FtzFlush is a single predictable-false branch (near-free).
#ifndef FNV_FTZ_H
#define FNV_FTZ_H

#include <cfloat>   // FLT_MIN, DBL_MIN

namespace fnv {

// Thread-local FTZ state. Set true at the aarch64 Havok worker-thread entry (the port's analogue of
// the exe's `or ecx, 0x8000`), false elsewhere. Default false (main thread == x86 FTZ=0). Defined in
// src/fnv_ftz.cpp.
bool GetThreadFtz() noexcept;
void SetThreadFtz(bool on) noexcept;

// Flush a denormal float result to +/-0 when `ftz` is set; pass everything else through unchanged.
// Sign preserved (x86 FTZ flushes to the signed zero). Zero / normal / inf / NaN are untouched.
// Primary form: caller hoists the flag read (hot paths).
inline float FtzFlush(float x, bool ftz) noexcept {
    if (ftz) {
        const float ax = __builtin_fabsf(x);
        if (ax != 0.0f && ax < FLT_MIN) return __builtin_copysignf(0.0f, x);  // 0 < |x| < smallest normal
    }
    return x;
}
inline double FtzFlush(double x, bool ftz) noexcept {
    if (ftz) {
        const double ax = __builtin_fabs(x);
        if (ax != 0.0 && ax < DBL_MIN) return __builtin_copysign(0.0, x);
    }
    return x;
}

// Convenience forms that read the thread-local flag (non-hot paths).
inline float  FtzFlush(float x)  noexcept { return FtzFlush(x, GetThreadFtz()); }
inline double FtzFlush(double x) noexcept { return FtzFlush(x, GetThreadFtz()); }

// RAII setter for a worker-thread region; restores the prior state on exit.
class ScopedFtz {
    bool prev_;
public:
    explicit ScopedFtz(bool on) noexcept : prev_(GetThreadFtz()) { SetThreadFtz(on); }
    ~ScopedFtz() noexcept { SetThreadFtz(prev_); }
    ScopedFtz(const ScopedFtz&) = delete;
    ScopedFtz& operator=(const ScopedFtz&) = delete;
};

}  // namespace fnv

#endif  // FNV_FTZ_H
