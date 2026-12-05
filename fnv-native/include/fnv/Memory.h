// Allocator entry points. The decomp calls these through exe-bound names (FormHeap_Allocate 0x00401000,
// FormHeap_Free 0x00401030, _NiMalloc 0x00aa1070, MemoryManager::Allocate, _Reallocate 0x0042f5d0); a port routes them
// to one heap. Sizes are size_t: the decomp passes `unsigned int` byte counts computed as count * 0x18 etc.
#pragma once

#include <cstddef>

namespace fnv {

void* NiMalloc(size_t uiSize);
void* NiRealloc(void* p, size_t uiSize);
void NiFree(void* p);

}  // namespace fnv
