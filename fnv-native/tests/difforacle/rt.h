// Runtime shared by the generated differential-oracle harnesses (tools/difforacle.py). The same loop runs in the
// i686 program (decomp body, freestanding, Linux int 0x80 syscalls) and in the LP64 program (port, hosted). Each
// vector:
// - fills one guarded page per region from a seeded generator;
// - copies the vector's input bytes into each object (mid-page);
// - calls fnv_tramp(regions);
// - prints the return bytes, every object's bytes and a hash of every whole page.
// Pages sit between PROT_NONE pages, so an access outside a page faults and the run fails. Any write or out-of-object
// read inside a page is captured by the page hash.
#pragma once

#include "difforacle_vectors.inc"   // generated: kRegions, kRegionSize[], kRetSize, kVectors, kIn[]

extern "C" void fnv_tramp(void** a);
#if defined(DORC_FTZ) && !defined(DORC_I686)
extern "C" void fnv_dorc_set_ftz(bool on);                 // generated next to the LP64 trampoline
#endif

namespace dorc {

constexpr unsigned kPage = 4096, kObj = 2048;   // objects start mid-page

inline unsigned long long fnv1a(const unsigned char* p, unsigned n)
{
    unsigned long long h = 1469598103934665603ull;
    for (unsigned i = 0; i < n; i++) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

template <class Sys> struct Runner
{
    char buf[1 << 16];
    unsigned n = 0;
    void flush() { Sys::out(buf, n); n = 0; }
    void ch(char c) { if (n >= sizeof buf) flush(); buf[n++] = c; }
    void str(const char* s) { while (*s) ch(*s++); }
    void hex8(unsigned char v) { ch("0123456789abcdef"[v >> 4]); ch("0123456789abcdef"[v & 15]); }
    void bytes(const unsigned char* p, unsigned k) { ch(' '); if (!k) ch('-'); for (unsigned i = 0; i < k; i++) hex8(p[i]); }
    void u64(unsigned long long v) { ch(' '); for (int i = 7; i >= 0; i--) hex8((unsigned char)(v >> (i * 8))); }

    void run()
    {
#if defined(DORC_FTZ) && defined(DORC_I686)
        // the exe's Havok worker threads (hkWorkerThreadFunc 0x00d2cfb0): MXCSR |= 0x8000 (FTZ), DAZ untouched
        unsigned csr;
        asm volatile("stmxcsr %0" : "=m"(csr));
        csr |= 0x8000u;
        asm volatile("ldmxcsr %0" : : "m"(csr));
#elif defined(DORC_FTZ)
        fnv_dorc_set_ftz(true);                            // the port's thread flag; the hardware stays default
#endif
        unsigned char* page[kRegions + 1];
        void* arg[kRegions + 1];
        for (unsigned r = 0; r <= kRegions; r++)
        {
            unsigned char* base = (unsigned char*)Sys::map(3 * kPage);   // [none][rw][none]
            Sys::protect(base, kPage);
            Sys::protect(base + 2 * kPage, kPage);
            page[r] = base + kPage;
        }
        const unsigned char* in = kIn;
        unsigned seed = 0x2545f491u;
        for (unsigned v = 0; v < kVectors; v++)
        {
            for (unsigned r = 0; r <= kRegions; r++)
            {
                for (unsigned i = 0; i < kPage; i++)
                {
                    seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
                    page[r][i] = (unsigned char)(seed >> 11);
                }
                arg[r] = page[r] + kObj;
            }
            for (unsigned r = 0; r < kRegions; r++)
                for (unsigned i = 0; i < kRegionSize[r]; i++) page[r][kObj + i] = *in++;
            fnv_tramp(arg);                                // region kRegions receives the return value
            ch('v');
            bytes(page[kRegions] + kObj, kRetSize);
            for (unsigned r = 0; r < kRegions; r++) bytes(page[r] + kObj, kRegionSize[r]);
            // the page around each object, the object's own bytes excluded (they are printed above)
            for (unsigned r = 0; r <= kRegions; r++)
            {
                const unsigned osz = r < kRegions ? kRegionSize[r] : kRetSize;
                u64(fnv1a(page[r], kObj) ^ (fnv1a(page[r] + kObj + osz, kPage - kObj - osz) * 31));
            }
            ch('\n');
        }
        flush();
    }
};

}  // namespace dorc

#if defined(DORC_I686)
// freestanding i686
extern "C" void* memcpy(void* d, const void* s, __SIZE_TYPE__ n) { char* a = (char*)d; const char* b = (const char*)s; while (n--) *a++ = *b++; return d; }
extern "C" void* memmove(void* d, const void* s, __SIZE_TYPE__ n)
{
    char* a = (char*)d; const char* b = (const char*)s;
    if (a < b) while (n--) *a++ = *b++;
    else { a += n; b += n; while (n--) *--a = *--b; }
    return d;
}
extern "C" void* memset(void* d, int c, __SIZE_TYPE__ n) { char* a = (char*)d; while (n--) *a++ = (char)c; return d; }
static int sc3(int nr, int a, int b, int c) { int r; asm volatile("int $0x80" : "=a"(r) : "a"(nr), "b"(a), "c"(b), "d"(c) : "memory"); return r; }
struct Sys32
{
    static void out(const char* b, unsigned n)
    {
        while (n) { int w = sc3(4, 1, (int)b, (int)n); if (w <= 0) break; b += w; n -= (unsigned)w; }
    }
    static void* map(unsigned n)
    {
        int r;
        int args[6] = {0, (int)n, 3, 0x22, -1, 0};      // old mmap(struct): PROT_READ|WRITE, MAP_PRIVATE|ANON
        asm volatile("int $0x80" : "=a"(r) : "a"(90), "b"(args) : "memory");
        return (void*)r;
    }
    static void protect(void* p, unsigned n) { sc3(125, (int)p, (int)n, 0); }
};
static dorc::Runner<Sys32> g_runner;
#if defined(DORC_PE)
// the decomp side: a fixed-base PE image (difforacle_image.inc), mapped at its base and entered at fnv_tramp
#include "difforacle_image.inc"
typedef void (*Tramp)(void**);
extern "C" void fnv_tramp(void** a) { ((Tramp)(kImageBase + kImageEntry))(a); }
static void load_image()
{
    int r;
    int args[6] = {(int)kImageBase, (int)kImageSize, 7, 0x32, -1, 0};   // RWX, MAP_PRIVATE|ANON|FIXED
    asm volatile("int $0x80" : "=a"(r) : "a"(90), "b"(args) : "memory");
    if ((unsigned)r != kImageBase) { asm volatile("int $0x80" : : "a"(1), "b"(3)); }
    memcpy((void*)kImageBase, kImage, kImageSize);
}
#else
static void load_image() {}
#endif
extern "C" [[noreturn]] __attribute__((force_align_arg_pointer)) void _start()
{
    load_image();
    g_runner.run();
    asm volatile("int $0x80" : : "a"(1), "b"(0));
    __builtin_unreachable();
}
#elif defined(DORC_SYS_EXTERN)
// the includer defines struct SysExt (map/protect/out) and calls dorc_run() from its own main
static dorc::Runner<SysExt> g_runner;
inline void dorc_run() { g_runner.run(); }
#else
#include <cstdio>
#include <sys/mman.h>
struct SysHost
{
    static void out(const char* b, unsigned n) { fwrite(b, 1, n, stdout); }
    static void* map(unsigned n) { return mmap(nullptr, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); }
    static void protect(void* p, unsigned n) { mprotect(p, n, PROT_NONE); }
};
static dorc::Runner<SysHost> g_runner;
int main()
{
    g_runner.run();
    return 0;
}
#endif
