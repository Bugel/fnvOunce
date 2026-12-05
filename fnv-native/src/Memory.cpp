#include "fnv/Memory.h"

#include <cstdlib>

namespace fnv {

void* NiMalloc(size_t uiSize) { return std::malloc(uiSize ? uiSize : 1); }
void* NiRealloc(void* p, size_t uiSize) { return std::realloc(p, uiSize ? uiSize : 1); }
void NiFree(void* p) { std::free(p); }

}  // namespace fnv
