// See guest_heap.h.
#include "guest_heap.h"

#include "fnv_recomp_host.h"

#include <stdio.h>
#include <string.h>

#include <map>
#include <mutex>

namespace {
const uint32_t kPage = 65536;
const uint32_t kSlab = 256u << 10;
const uint32_t kHeader = 16;          // [u32 class or 0xffffffff][u32 usable size][u32 magic][u32 pad]
const uint32_t kMagic = 0x48504147;   // "GAPH"
const uint32_t kLarge = 0xffffffffu;

// ---- pages ---------------------------------------------------------------------------------------------------------
std::mutex g_pmx;
std::map<uint32_t, uint32_t> g_free;  // start -> size (64 KB multiples), coalesced
uint64_t g_pages_used;

uint32_t round_page(uint32_t n) { return n > 0xffffffffu - (kPage - 1) ? 0 : (n + kPage - 1) & ~(kPage - 1); }

uint32_t take(std::map<uint32_t, uint32_t>::iterator it, uint32_t at, uint32_t size)
{
    uint32_t start = it->first, len = it->second;
    g_free.erase(it);
    if (at > start) g_free[start] = at - start;
    if (at + size < start + len) g_free[at + size] = start + len - (at + size);
    g_pages_used += size;
    return at;
}

void give(uint32_t p, uint32_t size)
{
    g_pages_used -= size;
    auto next = g_free.lower_bound(p);
    if (next != g_free.end() && p + size == next->first) { size += next->second; next = g_free.erase(next); }
    if (next != g_free.begin())
    {
        auto prev = std::prev(next);
        if (prev->first + prev->second == p) { prev->second += size; return; }
    }
    g_free[p] = size;
}

// ---- blocks --------------------------------------------------------------------------------------------------------
// classes: 16..1024 in steps of 16 (64 classes), then four per doubling up to 128 KB (4 * 7 = 28 classes)
const int kClasses = 64 + 28;
uint32_t g_class_size[kClasses];
std::mutex g_bmx;
uint32_t g_free_list[kClasses];       // guest address of the first free block's header; next is at header + 12
uint32_t g_bump[kClasses], g_bump_end[kClasses];
uint64_t g_blocks_used;

int class_of(uint32_t size)
{
    if (size <= 1024) return size ? (int)((size + 15) / 16) - 1 : 0;
    for (int c = 64; c < kClasses; ++c)
        if (size <= g_class_size[c]) return c;
    return -1;
}
} // namespace

void gheap_init(uint32_t lo, uint32_t hi)
{
    for (int c = 0; c < 64; ++c) g_class_size[c] = 16u * (c + 1);
    for (int i = 0, c = 64; i < 7; ++i)
        for (int q = 4; q < 8; ++q) g_class_size[c++] = (1024u << i) / 4 * (q + 1);   // 1280, 1536, ... 131072
    std::lock_guard<std::mutex> lk(g_pmx);
    g_free.clear();
    g_free[lo] = hi - lo;
}

void gheap_add(uint32_t lo, uint32_t hi)
{
    std::lock_guard<std::mutex> lk(g_pmx);
    g_pages_used += hi - lo;           // give() counts it back out
    give(lo, hi - lo);
}

uint32_t gheap_pages(uint32_t size, uint32_t at)
{
    size = round_page(size);
    if (!size) return 0;
    std::lock_guard<std::mutex> lk(g_pmx);
    if (at)
    {
        if (at & (kPage - 1)) return 0;
        auto it = g_free.upper_bound(at);
        if (it == g_free.begin()) return 0;
        --it;
        if ((uint64_t)it->first + it->second < (uint64_t)at + size) return 0;
        return take(it, at, size);
    }
    for (auto it = g_free.begin(); it != g_free.end(); ++it)
        if (it->second >= size) return take(it, it->first, size);
    return 0;
}

void gheap_pages_free(uint32_t p, uint32_t size)
{
    size = round_page(size);
    if (!p || !size) return;
    gheap_host_discard(p, size);       // the next owner gets zero pages, and the memory goes back to the system
    std::lock_guard<std::mutex> lk(g_pmx);
    give(p, size);
}

uint32_t gheap_alloc(uint32_t size, bool zero)
{
    int c = class_of(size);
    if (c < 0)
    {                                  // large: whole pages, fresh (zero) from the page level
        if (size > 0xffffffffu - kHeader - kPage) return 0;
        uint32_t p = gheap_pages(size + kHeader);
        if (!p) return 0;
        M32(p) = kLarge; M32(p + 4) = round_page(size + kHeader) - kHeader; M32(p + 8) = kMagic;
        return p + kHeader;
    }
    uint32_t h;
    {
        std::lock_guard<std::mutex> lk(g_bmx);
        if ((h = g_free_list[c])) g_free_list[c] = M32(h + 12);
        else
        {
            uint32_t need = g_class_size[c] + kHeader;
            if (g_bump[c] + need > g_bump_end[c] || !g_bump[c])
            {
                uint32_t slab_size = need > kSlab / 4 ? round_page(need * 4) : kSlab;
                uint32_t slab = gheap_pages(slab_size);
                if (!slab) return 0;
                g_bump[c] = slab;
                g_bump_end[c] = slab + slab_size;
            }
            h = g_bump[c];
            g_bump[c] += need;
            zero = false;              // fresh slab memory is zero already
        }
        ++g_blocks_used;
    }
    M32(h) = (uint32_t)c; M32(h + 4) = g_class_size[c]; M32(h + 8) = kMagic; M32(h + 12) = 0;
    if (zero) memset(gptr(h + kHeader), 0, g_class_size[c]);
    return h + kHeader;
}

void gheap_free(uint32_t p)
{
    if (!p) return;
    uint32_t h = p - kHeader;
    if (M32(h + 8) != kMagic)
    {
        char buf[96];
        snprintf(buf, sizeof buf, "[gheap] free of %08x, which is not a block\n", p);
        fnv_host_log(buf);
        return;
    }
    uint32_t c = M32(h);
    if (c == kLarge) { uint32_t size = M32(h + 4) + kHeader; M32(h + 8) = 0; gheap_pages_free(h, size); return; }
    std::lock_guard<std::mutex> lk(g_bmx);
    M32(h + 12) = g_free_list[c];
    g_free_list[c] = h;
    --g_blocks_used;
}

uint32_t gheap_size(uint32_t p) { return p ? M32(p - kHeader + 4) : 0; }

GheapStats gheap_stats()
{
    GheapStats st{};
    {
        std::lock_guard<std::mutex> lk(g_pmx);
        st.pages_used = g_pages_used;
        for (auto& f : g_free) { st.pages_free += f.second; if (f.second > st.largest_free) st.largest_free = f.second; }
    }
    std::lock_guard<std::mutex> lk(g_bmx);
    st.blocks_used = g_blocks_used;
    return st;
}
