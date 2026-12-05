// Shared by the lifted-code oracle's runtime (lifted_rt.cpp) and its check programs.
#pragma once

#include "fnv_recomp.h"

#include <atomic>

FnvFn harness_lookup(uint32_t addr);        // indirect-call targets the check program provides
FnvFn harness_host(uint32_t addr);          // functions registered with fnv_host_register (lifted_rt.cpp)
extern std::atomic<int> g_log_mismatches;   // "[fnv-native] MISMATCH" lines logged by hook check mode
