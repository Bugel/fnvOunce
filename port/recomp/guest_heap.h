// Allocator for a 64-bit host's guest window (FNV_GUEST_BASE): every block it hands out is a guest address, so the
// game and the platform layer can both use it. Two levels:
//   pages   64 KB granules from a range of the window, first fit with coalescing (VirtualAlloc, big blocks, slabs)
//   blocks  size classes carved from 256 KB slabs, with per-class free lists threaded through guest memory
// Blocks carry a 16-byte header, so every block is 16-byte aligned. Thread-safe (one lock per level).
#pragma once
#include <stdint.h>

void gheap_init(uint32_t lo, uint32_t hi);                 // the window range it may hand out (64 KB aligned)
void gheap_add(uint32_t lo, uint32_t hi);                  // a further range (after gheap_init)
uint32_t gheap_alloc(uint32_t size, bool zero);            // 0 when out of memory
void gheap_free(uint32_t p);
uint32_t gheap_size(uint32_t p);                           // usable size of a block from gheap_alloc

// page level, for VirtualAlloc: 64 KB aligned, `size` rounded up to 64 KB; returns 0 when out of address space.
// `at` != 0 asks for that exact address (fails if any of it is taken).
uint32_t gheap_pages(uint32_t size, uint32_t at = 0);
void gheap_pages_free(uint32_t p, uint32_t size);
// the host's hook to give pages back to the system (Linux: madvise DONTNEED) and to zero recycled ones
void gheap_host_discard(uint32_t p, uint32_t size);

struct GheapStats { uint64_t pages_used, pages_free, blocks_used, largest_free; };
GheapStats gheap_stats();
