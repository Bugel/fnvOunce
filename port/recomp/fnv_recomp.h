// Machine state and calling convention for the whole-game recompiler (tools/recomp.py, docs/RECOMP.md).
// Every original function 0xXXXXXXXX becomes `void f_XXXXXXXX(FnvCpu& s)`. Guest memory is host memory at the
// original addresses (native: the process address space; wasm32: linear memory from 0), guest stacks included, so a
// guest pointer is used directly. The same generated code builds for native x86 (clang-cl) and for Emscripten.
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

struct FnvCpu
{
    uint32_t eax, ecx, edx, ebx, esp, ebp, esi, edi;
    int zf, sf, cf, of, pf, df;
    int c0, c2, c3;                  // x87 condition codes from the last compare
    double st[8];
    int depth;                       // x87 stack depth (st[depth-1] is ST(0))
    alignas(16) uint8_t xmm[8][16];
    uint8_t mm[8][8];
    uint32_t fs_base;                // guest address of this thread's TEB block (fs:[0] = SEH chain head)
    void* host;                     // the host's per-thread data (fnv_recomp_rt.cpp)
    uint32_t host_index;             // the host function being dispatched (fnv_host_current: generic stubs read it)
    uint32_t tid;                    // the Win32 thread id once asked for (pal_kernel.cpp: no thread-local lookup)
    // Win32 TLS slots (pal_kernel.cpp TlsAlloc/TlsGetValue): one FnvCpu per host thread, so the slots live here and the
    // lifted code reads them inline (fnv_tls_get). A slot's value counts only while its generation matches
    // fnv_tls_gen (TlsFree bumps it, so a reused slot reads 0 until this thread sets it again).
    uint32_t tls[1088];
    uint32_t tls_gen[1088];
#ifdef FNV_PROFILE_STACK
    uint32_t prof_depth;             // FNV_PROFILE_STACK: the recompiled functions in progress (a shadow call stack)
    uint32_t prof_stack[1024];       // [0, prof_depth) outermost first; index wraps at 1024 (deep recursion only)
#endif
};

typedef void (*FnvFn)(FnvCpu&);

#define FNV_TLS_SLOTS 1088u
extern "C" uint32_t fnv_tls_gen[FNV_TLS_SLOTS];
inline uint32_t fnv_tls_get(const FnvCpu& c, uint32_t i)
{
    return i < FNV_TLS_SLOTS && c.tls_gen[i] == __atomic_load_n(&fnv_tls_gen[i], __ATOMIC_RELAXED) ? c.tls[i] : 0;
}

extern "C" {
void fnv_dispatch(FnvCpu& s, uint32_t addr);                  // indirect call/jump to a guest address
void fnv_rtrap(FnvCpu& s, uint32_t addr, const char* what);   // unrecoverable: report and stop the guest
void fnv_rtrap_soft(uint32_t addr, const char* what);         // report once, continue
void fnv_register_functions(const uint32_t* addrs, const FnvFn* fns, uint32_t n);   // one table per shard
}

// Call trace (compile with -DFNV_CALL_TRACE): every recompiled function records its address on entry, so two builds
// (native and wasm) can be compared until they diverge (fnv_recomp_rt.cpp writes the main thread's sequence).
#ifdef FNV_CALL_TRACE
extern "C" void fnv_trace_enter(uint32_t addr);
#define FNV_ENTER(a) FNV_GB_LOCAL; fnv_trace_enter(a)
#elif defined(FNV_PROFILE_STACK)
// Sampling profiler (host_posix.cpp profiler()): each recompiled function puts its address on its thread's shadow call
// stack at entry and puts the depth back when it returns or tail-jumps (RETURN, RJMP, TAILCALL), so a sampling thread
// reads which functions are running (innermost = self time, all = inclusive time). A frame skipped by an unwind is
// corrected when the function that caught it returns. Costs two stores per call and one per return.
#define FNV_PROF_MASK 1023u
static inline __attribute__((always_inline)) uint32_t fnv_prof_enter(FnvCpu& c, uint32_t a)
{
    uint32_t d = c.prof_depth;
    c.prof_stack[d & FNV_PROF_MASK] = a;
    c.prof_depth = d + 1;
    return d;
}
#define FNV_ENTER(a) FNV_GB_LOCAL; const uint32_t fnv_pd__ = fnv_prof_enter(s_, (a))
#define FNV_PROF_LEAVE() (fnv_c(s).prof_depth = fnv_pd__)
#else
#define FNV_ENTER(a) FNV_GB_LOCAL
#endif
#ifndef FNV_PROF_LEAVE
#define FNV_PROF_LEAVE() ((void)0)
#endif

// Guest address -> host address. 32-bit hosts (Win32 x86, wasm32) keep the guest at its own addresses. A 64-bit host
// builds with FNV_GUEST_BASE, the host address of a 4 GB window that holds the whole guest address space; a constant
// base makes each access one add (x86-64: [base + reg], aarch64: [xbase, wreg, uxtw]).
// A host whose window address is only known at run time (Switch 2: ASLR) builds with FNV_GUEST_BASE_RUNTIME: the base is
// the global fnv_gb, set once before any guest code runs, and every recompiled function copies it into a local const
// at entry (FNV_ENTER), so it stays in a register however much guest memory the function writes.
#if defined(FNV_GUEST_BASE_RUNTIME)
extern "C" uintptr_t fnv_gb;
#define FNV_GUEST_BASE fnv_gb
#define FNV_GB_LOCAL const uintptr_t fnv_gb = ::fnv_gb; (void)fnv_gb
#define FNV_G(a) ((uintptr_t)(FNV_GUEST_BASE) + (uintptr_t)(uint32_t)(a))
#elif defined(FNV_GUEST_BASE)
#define FNV_G(a) ((uintptr_t)(FNV_GUEST_BASE) + (uintptr_t)(uint32_t)(a))
#else
#define FNV_GUEST_BASE 0
#define FNV_G(a) ((uintptr_t)(uint32_t)(a))
#endif
#ifndef FNV_GB_LOCAL
#define FNV_GB_LOCAL (void)0
#endif
#if defined(FNV_TSO_STORES)
// x86 store order on a weakly ordered host (Switch 2, aarch64). On x86 every store becomes visible to other cores in
// program order, and the game relies on it: its spinlocks are taken with InterlockedCompareExchange but released with
// a plain `mov [lock], 0` (e.g. the list-node pool, 0x00a638f5). As plain C stores, the release could be seen before
// the writes made under the lock, and another thread then took the same pool node. Here every guest store is a
// release store (stlr): it is ordered after all earlier loads and stores of this thread, as on x86. Loads stay plain;
// the side taking a lock does so through a seq_cst Interlocked call. A store stlr can't do (unaligned) is fenced.
// FnvGRef is what M8..MD give: a read converts, a write goes through fnv_st_rel. It can't be copied, so it can't slip
// into printf-style varargs or a reference by mistake (those fail to compile).
template <class T> struct FnvStU;
template <> struct FnvStU<uint8_t> { typedef uint8_t U; };
template <> struct FnvStU<uint16_t> { typedef uint16_t U; };
template <> struct FnvStU<uint32_t> { typedef uint32_t U; };
template <> struct FnvStU<uint64_t> { typedef uint64_t U; };
template <> struct FnvStU<float> { typedef uint32_t U; };
template <> struct FnvStU<double> { typedef uint64_t U; };
// stlr needs an aligned address; the rare unaligned store is a fence and a plain store, inline (a call here makes every
// store site save registers: tried, +4 million stores and a 160 MB NRO).
template <class T>
static inline __attribute__((always_inline)) void fnv_st_rel(uintptr_t p, T v)
{
    typedef typename FnvStU<T>::U U;
    U u;
    memcpy(&u, &v, sizeof u);
    if (sizeof(U) == 1 || __builtin_expect((p & (sizeof(U) - 1)) == 0, 1))
        __atomic_store_n((U*)p, u, __ATOMIC_RELEASE);
    else
    {
        __atomic_thread_fence(__ATOMIC_RELEASE);
        memcpy((void*)p, &u, sizeof u);
    }
}
template <class T>
struct FnvGRef
{
    uintptr_t p;
    FnvGRef(const FnvGRef&) = delete;
    inline __attribute__((always_inline)) operator T() const { return *(const T*)p; }
    inline __attribute__((always_inline)) const FnvGRef& operator=(T v) const { fnv_st_rel<T>(p, v); return *this; }
    inline __attribute__((always_inline)) const FnvGRef& operator=(const FnvGRef& o) const { return *this = (T)o; }
    inline const FnvGRef& operator+=(T v) const { return *this = (T)((T)*this + v); }
    inline const FnvGRef& operator-=(T v) const { return *this = (T)((T)*this - v); }
    inline const FnvGRef& operator*=(T v) const { return *this = (T)((T)*this * v); }
    inline const FnvGRef& operator/=(T v) const { return *this = (T)((T)*this / v); }
};
#define FNV_GREF(T, a) (FnvGRef<T>{FNV_G(a)})
#define M8(a) FNV_GREF(uint8_t, a)
#define M16(a) FNV_GREF(uint16_t, a)
#define M32(a) FNV_GREF(uint32_t, a)
#define M64(a) FNV_GREF(uint64_t, a)
#define MF(a) FNV_GREF(float, a)
#define MD(a) FNV_GREF(double, a)
#else
#define M8(a) (*(uint8_t*)FNV_G(a))
#define M16(a) (*(uint16_t*)FNV_G(a))
#define M32(a) (*(uint32_t*)FNV_G(a))
#define M64(a) (*(uint64_t*)FNV_G(a))
#define MF(a) (*(float*)FNV_G(a))
#define MD(a) (*(double*)FNV_G(a))
#endif
// The thread's own stack (tools/stack_stores.py marks these accesses): always plain, even with FNV_TSO_STORES, since
// no other thread reads it.
#define MS8(a) (*(uint8_t*)FNV_G(a))
#define MS16(a) (*(uint16_t*)FNV_G(a))
#define MS32(a) (*(uint32_t*)FNV_G(a))
#define MS64(a) (*(uint64_t*)FNV_G(a))
#define MSF(a) (*(float*)FNV_G(a))
#define MSD(a) (*(double*)FNV_G(a))
#define X(i) (s.xmm[i])

// tools/stack_slots.py: frame slots promoted to locals keep their raw bits (uint32_t / uint64_t); float and double
// accesses go through these views, the same bits as the guest memory would hold
struct FnvSlotF
{
    uint32_t& u;
    inline operator float() const { float f; memcpy(&f, &u, 4); return f; }
    inline FnvSlotF& operator=(float f) { memcpy(&u, &f, 4); return *this; }
};
struct FnvSlotD
{
    uint64_t& u;
    inline operator double() const { double d; memcpy(&d, &u, 8); return d; }
    inline FnvSlotD& operator=(double d) { memcpy(&u, &d, 8); return *this; }
};
#define FNV_SF(x) (FnvSlotF{x})
#define FNV_SD(x) (FnvSlotD{x})
// FNV_SL(local, guest address, function, offset): a promoted slot. FNV_SLA / FNV_SLL load an argument / local slot from
// the stack once the frame is set up (a read before any write sees what the original would). Under FNV_SLOT_CHECK
// every slot also lives in guest memory and a read that finds memory different from the local reports the function
// and offset (fnv_slot_mismatch)
#ifndef FNV_SLOT_CHECK
#define FNV_SL(n, a, fn, off) n
#define FNV_SLF(n, a, fn, off) FNV_SF(n)
#define FNV_SLD(n, a, fn, off) FNV_SD(n)
#define FNV_SLA(n, a) memcpy(&(n), (const void*)FNV_G(a), sizeof(n))
#define FNV_SLL(n, a) memcpy(&(n), (const void*)FNV_G(a), sizeof(n))
#else
extern "C" void fnv_slot_mismatch(uint32_t fn, int off, uint64_t local, uint64_t mem);
extern "C" uint32_t fnv_slot_lo, fnv_slot_hi;      // FNV_SLOT_WT=lo-hi (hex): only these functions write through
template <class T, class V>
struct FnvSlotChk
{
    T& v; void* p; uint32_t fn; int off;
    inline bool on() const { return fn >= fnv_slot_lo && fn < fnv_slot_hi; }
    inline operator V() const
    {
        if (on())
        {
            T m; memcpy(&m, p, sizeof(T));
            if (m != v) { fnv_slot_mismatch(fn, off, (uint64_t)v, (uint64_t)m); v = m; }
        }
        V r; memcpy(&r, &v, sizeof(V)); return r;
    }
    inline FnvSlotChk& operator=(V x) { memcpy(&v, &x, sizeof(V)); if (on()) memcpy(p, &v, sizeof(T)); return *this; }
    inline FnvSlotChk& operator=(const FnvSlotChk& o) { return *this = (V)o; }
};
#define FNV_SL(n, a, fn, off) (FnvSlotChk<decltype(n), decltype(n)>{n, (void*)FNV_G(a), fn, off})
#define FNV_SLF(n, a, fn, off) (FnvSlotChk<uint32_t, float>{n, (void*)FNV_G(a), fn, off})
#define FNV_SLD(n, a, fn, off) (FnvSlotChk<uint64_t, double>{n, (void*)FNV_G(a), fn, off})
#define FNV_SLA(n, a) memcpy(&(n), (const void*)FNV_G(a), sizeof(n))
#define FNV_SLL(n, a) memcpy(&(n), (const void*)FNV_G(a), sizeof(n))
#endif
#define MMX(i) (s.mm[i])
#define PUSH(v) do { uint32_t v__ = (uint32_t)(v); s.esp -= 4; MS32(s.esp) = v__; } while (0)   // own stack: plain
#define POP() (s.esp += 4, MS32(s.esp - 4))
#define ST(i) (s.st[s.depth - 1 - (i)])
#define FPUSH(v) do { double v__ = (v); s.st[s.depth++] = v__; } while (0)
#define FPOP() (s.depth--)

// tools/x87_static.py: functions whose x87 stack depth is fixed keep the slots in locals (x87_0..x87_7, x87_base =
// the depth on entry). After a call the real depth must be the one the analysis worked out; a mismatch is a bug in
// the analysis, reported with the call's return address instead of letting arithmetic go wrong.
extern "C" void fnv_x87_mismatch(FnvCpu& s, uint32_t ret, int want);
#define X87_CHECK(n, ret) do { if (s.depth != x87_base + (n)) fnv_x87_mismatch(fnv_c(s), (ret), x87_base + (n)); } while (0)
#define FSW_AT(r) ((uint32_t)((s.c0 << 8) | (s.c2 << 10) | (((8 - (s.depth + (r))) & 7) << 11) | (s.c3 << 14)))

#include "../runtime/fnv_lift_ops.h"

// x86 intrinsics the lifted code uses (rdtsc 908x, cpuid 6x, MXCSR 8x), under fnv_* names so they never clash with a
// compiler's builtins: native on 32-bit x86, emulated on every other host (x86-64 included: the game must see the
// guest CPU, SSE2 and no newer, not the host's)
#if defined(__i386__) || defined(_M_IX86)
#include <intrin.h>
#include <xmmintrin.h>
inline uint64_t fnv_rdtsc(void) { return __rdtsc(); }
inline void fnv_cpuidex(int out[4], int leaf, int sub) { __cpuidex(out, leaf, sub); }
inline uint32_t fnv_getcsr(void) { return _mm_getcsr(); }
inline void fnv_setcsr(uint32_t v) { _mm_setcsr(v); }
#else
uint64_t fnv_host_rdtsc(void);                          // host clock in "cycles"
void fnv_host_cpuid(int out[4], int leaf, int sub);     // the CPU the game should see (SSE2, no newer)
inline uint64_t fnv_rdtsc(void) { return fnv_host_rdtsc(); }
inline void fnv_cpuidex(int out[4], int leaf, int sub) { fnv_host_cpuid(out, leaf, sub); }
inline uint32_t& fnv_mxcsr() { static thread_local uint32_t v = 0x1f80u; return v; }
inline uint32_t fnv_getcsr(void) { return fnv_mxcsr(); }
inline void fnv_setcsr(uint32_t v) { fnv_mxcsr() = v; }
#endif

// Registers in locals. A recompiled function body names its machine state `s`, which is an FnvLocal over the
// thread's FnvCpu (`s_`): the integer registers and the flags the body uses are plain locals, so the compiler keeps
// them in registers. Through the FnvCpu they would be reloaded after every guest store, since guest memory may alias
// anything (the build has no strict aliasing). The locals go back to the FnvCpu before anything else can see it (a
// call, a return, a tail jump, a trap) and are reloaded after a call returns. M (tools/recomp.py) says which fields
// the body uses: bit 0-7 eax..edi, bit 8 zf/sf/cf/of/pf, bit 9 df. A field outside M is never touched, so the
// FnvCpu's value passes through unchanged. x87, SSE, MMX and fs_base stay in the FnvCpu (references).
template <unsigned M>
struct FnvLocal
{
    FnvCpu& c;
    uint32_t eax, ecx, edx, ebx, esp, ebp, esi, edi;
    int zf, sf, cf, of, pf, df;
    int &c0, &c2, &c3;
    double (&st)[8];
    int& depth;
    uint8_t (&xmm)[8][16];
    uint8_t (&mm)[8][8];
    uint32_t& fs_base;
    explicit FnvLocal(FnvCpu& c_)
        : c(c_), c0(c_.c0), c2(c_.c2), c3(c_.c3), st(c_.st), depth(c_.depth), xmm(c_.xmm), mm(c_.mm), fs_base(c_.fs_base)
    {
        in();
    }
    inline __attribute__((always_inline)) void in()
    {
        if (M & 1) eax = c.eax;
        if (M & 2) ecx = c.ecx;
        if (M & 4) edx = c.edx;
        if (M & 8) ebx = c.ebx;
        if (M & 16) esp = c.esp;
        if (M & 32) ebp = c.ebp;
        if (M & 64) esi = c.esi;
        if (M & 128) edi = c.edi;
        if (M & 256) { zf = c.zf; sf = c.sf; cf = c.cf; of = c.of; pf = c.pf; }
        if (M & 512) df = c.df;
    }
    inline __attribute__((always_inline)) void out()
    {
        if (M & 1) c.eax = eax;
        if (M & 2) c.ecx = ecx;
        if (M & 4) c.edx = edx;
        if (M & 8) c.ebx = ebx;
        if (M & 16) c.esp = esp;
        if (M & 32) c.ebp = ebp;
        if (M & 64) c.esi = esi;
        if (M & 128) c.edi = edi;
        if (M & 256) { c.zf = zf; c.sf = sf; c.cf = cf; c.of = of; c.pf = pf; }
        if (M & 512) c.df = df;
    }
    // out() for a call or a return: compiled code never reads the arithmetic flags across one (tools/flags_scan.py
    // checks the whole exe), so they stay behind. Storing them would keep every flag computation before a call alive.
    inline __attribute__((always_inline)) void out_call()
    {
        if (M & 1) c.eax = eax;
        if (M & 2) c.ecx = ecx;
        if (M & 4) c.edx = edx;
        if (M & 8) c.ebx = ebx;
        if (M & 16) c.esp = esp;
        if (M & 32) c.ebp = ebp;
        if (M & 64) c.esi = esi;
        if (M & 128) c.edi = edi;
        if (M & 512) c.df = df;
    }
};
inline FnvCpu& fnv_c(FnvCpu& s) { return s; }
inline void fnv_out(FnvCpu&) {}
inline void fnv_in(FnvCpu&) {}
template <unsigned M> inline FnvCpu& fnv_c(FnvLocal<M>& s) { return s.c; }
template <unsigned M> inline __attribute__((always_inline)) void fnv_out(FnvLocal<M>& s) { s.out(); }
template <unsigned M> inline __attribute__((always_inline)) void fnv_in(FnvLocal<M>& s) { s.in(); }
inline void fnv_out_call(FnvCpu&) {}
template <unsigned M> inline __attribute__((always_inline)) void fnv_out_call(FnvLocal<M>& s) { s.out_call(); }

// tools/callee_saved.py: around a call to a function that keeps ebx/esi/edi/ebp for its caller (the x86 convention,
// proven for direct callees, assumed for calls through a pointer), those registers stay in host registers: NS = the
// ones not stored before the call (the callee does not read them), NR = the ones not reloaded after it (it keeps
// them). Bits as in FnvLocal's M (ebx 8, ebp 32, esi 64, edi 128). Under FNV_CALLEE_CHECK everything is stored and
// a register the callee changed after all is reported (fnv_callee_mismatch) and taken from the FnvCpu.
template <unsigned NS, unsigned M> inline __attribute__((always_inline)) void fnv_out_call_k(FnvLocal<M>& s)
{
    constexpr unsigned K = M & ~NS;
    if (K & 1) s.c.eax = s.eax;
    if (K & 2) s.c.ecx = s.ecx;
    if (K & 4) s.c.edx = s.edx;
    if (K & 8) s.c.ebx = s.ebx;
    if (K & 16) s.c.esp = s.esp;
    if (K & 32) s.c.ebp = s.ebp;
    if (K & 64) s.c.esi = s.esi;
    if (K & 128) s.c.edi = s.edi;
    if (K & 512) s.c.df = s.df;
}
template <unsigned NR, unsigned M> inline __attribute__((always_inline)) void fnv_in_k(FnvLocal<M>& s)
{
    constexpr unsigned K = M & ~NR;
    if (K & 1) s.eax = s.c.eax;
    if (K & 2) s.ecx = s.c.ecx;
    if (K & 4) s.edx = s.c.edx;
    if (K & 8) s.ebx = s.c.ebx;
    if (K & 16) s.esp = s.c.esp;
    if (K & 32) s.ebp = s.c.ebp;
    if (K & 64) s.esi = s.c.esi;
    if (K & 128) s.edi = s.c.edi;
    if (K & 256) { s.zf = s.c.zf; s.sf = s.c.sf; s.cf = s.c.cf; s.of = s.c.of; s.pf = s.c.pf; }
    if (K & 512) s.df = s.c.df;
}
#ifdef FNV_CALLEE_CHECK
extern "C" void fnv_callee_mismatch(uint32_t ret, int reg, uint32_t mine, uint32_t now);
template <unsigned NR, unsigned M> inline void fnv_callee_verify(FnvLocal<M>& s, uint32_t ret)
{
    constexpr unsigned K = M & NR;
    if ((K & 8) && s.c.ebx != s.ebx) { fnv_callee_mismatch(ret, 3, s.ebx, s.c.ebx); s.ebx = s.c.ebx; }
    if ((K & 32) && s.c.ebp != s.ebp) { fnv_callee_mismatch(ret, 5, s.ebp, s.c.ebp); s.ebp = s.c.ebp; }
    if ((K & 64) && s.c.esi != s.esi) { fnv_callee_mismatch(ret, 6, s.esi, s.c.esi); s.esi = s.c.esi; }
    if ((K & 128) && s.c.edi != s.edi) { fnv_callee_mismatch(ret, 7, s.edi, s.c.edi); s.edi = s.c.edi; }
}
#define RCALLK(fn, ret, NS, NR) do { PUSH(ret); fnv_out_call(s); fn(fnv_c(s)); fnv_in_k<NR>(s); fnv_callee_verify<NR>(s, (ret)); } while (0)
#define RCALLIK(target, ret, NS, NR) do { uint32_t t__ = (uint32_t)(target); PUSH(ret); fnv_out_call(s); FNV_DISPATCH(fnv_c(s), t__); fnv_in_k<NR>(s); fnv_callee_verify<NR>(s, (ret)); } while (0)
#else
#define RCALLK(fn, ret, NS, NR) do { PUSH(ret); fnv_out_call_k<NS>(s); fn(fnv_c(s)); fnv_in_k<NR>(s); } while (0)
#define RCALLIK(target, ret, NS, NR) do { uint32_t t__ = (uint32_t)(target); PUSH(ret); fnv_out_call_k<NS>(s); FNV_DISPATCH(fnv_c(s), t__); fnv_in_k<NR>(s); } while (0)
#endif

// FNV_IC: indirect calls and jumps check a per-site cache of the last target (fnv_dispatch_ic fills it) before the
// function table's hash; virtual call sites nearly always see the same target
extern FnvFn* fnv_fn_vals;
extern "C" void fnv_dispatch_ic(FnvCpu& s, uint32_t addr, uint64_t* ic);
#if !defined(FNV_IC) && !defined(FNV_NO_IC)        // on by default (+3.4% on PC under load); -DFNV_NO_IC turns it off
#define FNV_IC
#endif
#ifdef FNV_IC_STATS                                 // a measuring build: how many indirect targets are trivial
extern "C" void fnv_ic_stat(uint32_t addr);
#define FNV_IC_STAT(a_) fnv_ic_stat(a_)
#else
#define FNV_IC_STAT(a_) ((void)0)
#endif
#ifdef FNV_IC
#define FNV_DISPATCH(c_, a_) do { static uint64_t ic__; const uint32_t ia__ = (a_); FNV_IC_STAT(ia__); \
    const uint64_t iv__ = __atomic_load_n(&ic__, __ATOMIC_RELAXED); \
    if ((uint32_t)(iv__ >> 32) == ia__ && iv__) fnv_fn_vals[(uint32_t)iv__](c_); else fnv_dispatch_ic((c_), ia__, &ic__); } while (0)
#else
#define FNV_DISPATCH(c_, a_) fnv_dispatch((c_), (a_))
#endif

// call: the original return address goes on the guest stack, then the callee's host function runs; its `ret N`
// pops that address and N argument bytes. Direct calls name the function; indirect ones dispatch on the address.
#define RCALL(fn, ret) do { PUSH(ret); fnv_out_call(s); fn(fnv_c(s)); fnv_in(s); } while (0)
#define RCALLI(target, ret) do { uint32_t t__ = (uint32_t)(target); PUSH(ret); fnv_out_call(s); FNV_DISPATCH(fnv_c(s), t__); fnv_in(s); } while (0)
// tail jump: the target's ret returns for both
#define RJMP(fn) do { fnv_out(s); FNV_PROF_LEAVE(); fn(fnv_c(s)); return; } while (0)
#define TAILCALL(target) do { uint32_t t__ = (uint32_t)(uintptr_t)(target); fnv_out(s); FNV_PROF_LEAVE(); FNV_DISPATCH(fnv_c(s), t__); return; } while (0)
#define RETURN(nbytes) do { s.esp += 4u + (uint32_t)(nbytes); fnv_out_call(s); FNV_PROF_LEAVE(); return; } while (0)

// traps emitted by the Phase 1 code paths the recompiler reuses
#define fnv_trap(a, w) (fnv_out(s), fnv_rtrap(fnv_c(s), (a), (w)))
#define fnv_trap_soft(a, w) fnv_rtrap_soft((a), (w))
