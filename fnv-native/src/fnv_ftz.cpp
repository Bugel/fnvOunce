// src/fnv_ftz.cpp — thread-local FTZ flag storage for the Havok denormal-flush model.
// See include/fnv/fnv_ftz.h and the FP POLICY in loop/STATE.md.
//
// engine-port wires this in:
//   - call fnv::SetThreadFtz(true) at the aarch64 Havok worker-thread entry (the port's analogue of
//     the exe's hkWorkerThreadFunc setting MXCSR FTZ), and SetThreadFtz(false) / ScopedFtz on exit.
//   - the rewriter wraps FTZ-sensitive op results with fnv::FtzFlush(expr, _ftz) when it generates a
//     candidate for a function in the FTZ-blocked set; the dual-mode oracle validates both modes.
#include "fnv/fnv_ftz.h"

namespace fnv {

static thread_local bool g_threadFtz = false;

bool GetThreadFtz() noexcept { return g_threadFtz; }
void SetThreadFtz(bool on) noexcept { g_threadFtz = on; }

}  // namespace fnv
