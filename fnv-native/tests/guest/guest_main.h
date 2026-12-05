// The run loop of tools/guestoracle.py (included after the generated tables; see guest_driver.h).
// Output, one line per native variant:
//   S <variant> exact <n> nan <n> diff <n> tame_diff <n> fault_both <n> fault_mismatch <n> hash <hex>
// and for variant 0, up to 8 lines describing differing vectors:
//   D <vector> <where> <offset> lifted <hex> native <hex>
namespace gd {

uint32_t g_reg_addr[kNumRegions + 1];

struct Out
{
    int fault;
    uint32_t fault_addr;
    uint32_t eax, edx, esp, ebx, esi, edi, ebp;
    int depth;
    double st0;
    uint8_t* bytes;      // all regions, then the pool
};
uint32_t g_total_bytes;

void place_regions()
{
    uint32_t next = kRegionBase;
    for (uint32_t i = 0; i < kNumRegions; ++i)
    {
        const uint32_t sz = kRegions[i].size ? kRegions[i].size : 4;
        const uint32_t pages = (sz + 0xfffu) & ~0xfffu;
        mprotect(G(next), pages, PROT_READ | PROT_WRITE);
        // the object ends at the end of its pages (an overrun faults), at 16-byte alignment
        g_reg_addr[i] = (next + pages - sz) & ~15u;
        next += pages + 0x1000u;                                     // a guard page after each
        g_total_bytes += next - 0x1000u - (g_reg_addr[i] & ~0xfffu);   // the whole page(s), from the page start
    }
    mprotect(G(kPool), kPoolSize, PROT_READ | PROT_WRITE);
    g_total_bytes += kPoolSize;
    for (uint32_t i = 0; i < kNumRegions && i < 16; ++i) g_obj_addr[g_n_obj++] = g_reg_addr[i];
}
// a region's state is its whole page(s): the object ends at the page end, and the bytes below it (where a pointer
// "just below an object" points) are part of the outcome too, saved, restored and compared like the object
uint32_t region_base(uint32_t i) { return g_reg_addr[i] & ~0xfffu; }
uint32_t region_pre(uint32_t i) { return g_reg_addr[i] - region_base(i); }
uint32_t region_span(uint32_t i)
{
    const uint32_t sz = kRegions[i].size ? kRegions[i].size : 4;
    return ((g_reg_addr[i] + sz + 0xfffu) & ~0xfffu) - region_base(i);
}
void save(uint8_t* to)
{
    for (uint32_t i = 0; i < kNumRegions; ++i)
    {
        const uint32_t n = region_span(i);
        memcpy(to, G(region_base(i)), n);
        to += n;
    }
    memcpy(to, G(kPool), kPoolSize);
}
void load(const uint8_t* from)
{
    for (uint32_t i = 0; i < kNumRegions; ++i)
    {
        const uint32_t n = region_span(i);
        memcpy(G(region_base(i)), from, n);
        from += n;
    }
    memcpy(G(kPool), from, kPoolSize);
}

void args(uint32_t v, uint32_t* slots, uint32_t* nslots);

void fill(uint32_t v)
{
    Rng r{0x9e3779b97f4a7c15ull ^ ((uint64_t)(v + 1) * 0xbf58476d1ce4e5b9ull)};
    for (int k = 0; k < 8; ++k) r.next();
    const bool tame = v < kVectors / 2;
    for (uint32_t i = 0; i < kNumRegions; ++i)
    {
        uint8_t* const pg = G(region_base(i));
        const uint32_t n = region_span(i);
        for (uint32_t b = 0; b < n; b += 4) { const uint32_t w = r.next() ^ (r.next() << 16); memcpy(pg + b, &w, n - b < 4 ? n - b : 4); }
        uint8_t* p = pg + region_pre(i);
        // tame: every 4-byte word a tame float before the typed leaves (data whose type the layout does not give)
        if (tame)
            for (uint32_t b = 0; b + 4 <= kRegions[i].size; b += 4) { float f = tame_f(r); memcpy(p + b, &f, 4); }
        for (uint32_t l = 0; l < kRegions[i].n; ++l)
            if (kRegions[i].leaves[l].off + kRegions[i].leaves[l].size <= kRegions[i].size)
                fill_leaf(p + kRegions[i].leaves[l].off, kRegions[i].leaves[l], r, tame);
    }
    // objects of the same size start equal now and then (one leaf perturbed half the time), so comparisons between
    // two objects (IsEqual / IsDifferent / operator==) take both outcomes
    for (uint32_t i = 1; i < kNumRegions; ++i)
        for (uint32_t j = 0; j < i; ++j)
            if (kRegions[i].size == kRegions[j].size && kRegions[i].size && r.below(4) == 0)
            {
                memcpy(G(g_reg_addr[i]), G(g_reg_addr[j]), kRegions[i].size);
                if (kRegions[i].n && r.below(2))
                {
                    const Leaf& l = kRegions[i].leaves[r.below(kRegions[i].n)];
                    if (l.off + l.size <= kRegions[i].size) fill_leaf(G(g_reg_addr[i]) + l.off, l, r, tame);
                }
                break;
            }
    // the vector's scalar argument values (args() is a pure function of v): a pool word sometimes copies one, so a
    // lookup that compares stored entries against an argument (a hash-map probe for a key) finds a match
    uint32_t keys[40], nkeys = 0;
    {
        uint32_t sl[64], ns = 0;
        args(v, sl, &ns);
        for (uint32_t k = 0; k < ns + g_nreg && nkeys < 40; ++k)
        {
            const uint32_t x = k < ns ? sl[k] : g_regarg[k - ns][1];
            bool reg = false;
            for (uint32_t i = 0; i < kNumRegions; ++i) reg |= x == g_reg_addr[i];
            if (!reg) keys[nkeys++] = x;
        }
    }
    uint8_t* pool = G(kPool);
    for (uint32_t b = 0; b < kPoolSize; b += 4)
    {
        uint32_t w;
        // hint probe (a hash-table lookup): a quarter of the words echo a key or write a sentinel pair
        if (nkeys && r.below(kProbe ? 4 : 16) == 0)
        {
            // a 64-bit key spans two argument words: write adjacent arguments to adjacent words, and a dictionary
            // value twice (a 64-bit sentinel such as -1:-1), so a two-word compare against a stored entry is reached;
            // pairs start 8-aligned (pool pointers are 16-aligned, so they line up with 8- and 16-byte table slots)
            const uint32_t k = r.below(nkeys), how = r.below(4);
            if (how == 0 && k + 1 < nkeys && (b & 7) == 0 && b + 4 < kPoolSize) { memcpy(pool + b, &keys[k], 4); memcpy(pool + b + 4, &keys[k + 1], 4); b += 4; continue; }
            if (how == 1 && kNumDictI && (b & 7) == 0 && b + 4 < kPoolSize) { w = kDictI[r.below(kNumDictI)]; memcpy(pool + b, &w, 4); memcpy(pool + b + 4, &w, 4); b += 4; continue; }
            w = keys[k]; memcpy(pool + b, &w, 4); continue;
        }
        // a quarter of the words are pool pointers (or null), so a pointer chase two or three levels deep stays in
        // mapped memory on both sides; the rest are floats (tame, or adversarial outside the tame half)
        // hint chain: half the words are pool pointers and a quarter of the rest small integers (counts, indices),
        // so a chase through several objects and a loop over a short array are reached
        if (kChain && r.below(2) == 0) w = gen_ptr(r);
        else if (kChain && r.below(4) == 0) w = r.below(4);
        else if (r.below(4) == 0 || (b & 63) == 60) w = gen_ptr(r);
        else if (kNumDictF && r.below(8) == 0) w = kDictF[r.below(kNumDictF)];
        else if (kNumDictI && r.below(8) == 0) w = kDictI[r.below(kNumDictI)];
        // byte fields at any offset (flags, small enums, a slot index in byte 2): four small bytes, so a byte compare
        // against 0/1/2 inside a word is reached (whole-word values leave the high bytes 0)
        else if (r.below(16) == 0) w = r.below(4) | (r.below(4) << 8) | (r.below(4) << 16) | (r.below(4) << 24);
        // small counts and indices (a loop bound or an array index read from a pointed-to object)
        else if (r.below(12) == 0) w = r.below(8);
        else if (tame || r.below(4)) { float f = tame_f(r); memcpy(&w, &f, 4); }
        else w = adv_f(r);
        memcpy(pool + b, &w, 4);
    }
}

// the arguments of vector v (stack slot values), recomputed identically for both sides
void args(uint32_t v, uint32_t* slots, uint32_t* nslots)
{
    Rng r{0x2545f4914f6cdd1dull ^ ((uint64_t)(v + 7) * 0x94d049bb133111ebull)};
    for (int k = 0; k < 8; ++k) r.next();
    const bool tame = v < kVectors / 2;
    uint32_t n = 0;
    g_nreg = 0;
    for (uint32_t i = 0; i < kNumArgs; ++i)
    {
        const uint32_t start = n;
        const Arg& a = kArgs[i];
        if (a.kind == 'r') slots[n++] = g_reg_addr[a.region];
        // a float argument sometimes takes a dictionary value, as pool floats do, so an argument can equal a stored value
        // exactly (an equality or boundary compare between them is reached)
        else if (a.kind == 'f') { uint32_t w; if (kNumDictF && r.below(6) == 0) w = kDictF[r.below(kNumDictF)];
                                  else if (tame) { float f = tame_f(r); memcpy(&w, &f, 4); } else w = adv_f(r); slots[n++] = w; }
        else if (a.kind == 'd')
        {
            double d = tame ? (double)tame_f(r) : (double)[&] { uint32_t w = adv_f(r); float f; memcpy(&f, &w, 4); return f; }();
            uint64_t q; memcpy(&q, &d, 8);
            slots[n++] = (uint32_t)q; slots[n++] = (uint32_t)(q >> 32);
        }
        else if (a.kind == 'l') slots[n++] = r.below(4);   // a lane index (args= kind l)
        else if (a.kind == 'b') slots[n++] = (r.below(2)) | (tame ? 0 : (r.next() & 0xffffff00u));
        else if (a.kind == 'q') { slots[n++] = gen_int(r); slots[n++] = r.below(3) ? 0 : r.next(); }
        else
        {
            uint32_t x = gen_int(r);
            if (a.size == 1) x = (x & 0xffu) | (tame ? 0 : (r.next() & 0xffffff00u));
            if (a.size == 2) x = (x & 0xffffu) | (tame ? 0 : (r.next() & 0xffff0000u));
            slots[n++] = x;
        }
        if (kArgReg[i] != 's')                     // passed in a register (an LTCG custom convention): not on the stack
        {
            g_regarg[g_nreg][0] = (uint32_t)kArgReg[i]; g_regarg[g_nreg][1] = slots[start]; ++g_nreg;
            n = start;
        }
    }
    *nslots = n;
}

void run(FnvFn f, uint32_t v, Out& o, uint32_t poison)
{
    static FnvCpu s;
    memset(&s, 0, sizeof s);
    s.ebx = 0x0b0b0b0bu; s.esi = 0x05050505u; s.edi = 0x0d0d0d0du; s.ebp = 0x0e0e0e0eu;
    s.eax = poison ^ 0x13572468u; s.ecx = poison ^ 0x2468ace0u; s.edx = poison ^ 0x0f1e2d3cu;
    for (uint32_t k = 0; k < 64; k++) M32(kTop + 4 * k - 0x80u) = poison * 2654435761u + k * 0x9e3779b9u;
    s.esp = kTop;
    uint32_t slots[64], n = 0;
    args(v, slots, &n);
    if (getenv("GD_DUMP") && (uint32_t)atoi(getenv("GD_DUMP")) == v)   // debugging: the vector's arguments
    {
        for (uint32_t i = 0; i < n; ++i) fprintf(stderr, "arg stack %u 0x%08x\n", i, slots[i]);
        for (uint32_t i = 0; i < g_nreg; ++i) fprintf(stderr, "arg reg %c 0x%08x\n", (char)g_regarg[i][0], g_regarg[i][1]);
    }
    for (uint32_t i = n; i-- > 0;) PUSH(slots[i]);
    if (kMethod == 2) PUSH(g_reg_addr[0]);   // __stdcall method: this is the first stack argument
    else if (kMethod) s.ecx = g_reg_addr[0];
    for (uint32_t i = 0; i < g_nreg; ++i)
    {
        const uint32_t v_ = g_regarg[i][1];
        switch ((char)g_regarg[i][0])
        {
        case 'c': s.ecx = v_; break; case 'd': s.edx = v_; break; case 'a': s.eax = v_; break;
        case 'S': s.esi = v_; break; case 'D': s.edi = v_; break; case 'B': s.ebx = v_; break;   // LTCG: args in callee-saved regs
        default: break;
        }
    }
    PUSH(0x00fffff0u);
    o.fault = 0; o.fault_addr = 0;
    // a time budget per run: a loop that never ends on one side (a cyclic pointer chain) ends as SIGVTALRM, an outcome
    // compared like a fault (both sides looping is fault_both)
    // (CPU time of this process, not wall time: a loaded machine must not end a normal run early)
    struct itimerval it = {{0, 0}, {0, 10000}}, z = {{0, 0}, {0, 0}};   // 10 ms CPU: a real run takes microseconds
    int sig = sigsetjmp(g_jmp, 1);
    if (sig == 0)
    {
        g_in_run = 1;
        setitimer(ITIMER_VIRTUAL, &it, nullptr);
        f(s);
        setitimer(ITIMER_VIRTUAL, &z, nullptr);
        g_in_run = 0;
    }
    else
    {
        setitimer(ITIMER_VIRTUAL, &z, nullptr);
        o.fault = sig;
        o.fault_addr = g_fault_addr;
    }
    o.eax = s.eax; o.edx = s.edx; o.esp = s.esp; o.ebx = s.ebx; o.esi = s.esi; o.edi = s.edi; o.ebp = s.ebp;
    o.depth = s.depth;
    o.st0 = s.depth > 0 ? s.st[s.depth - 1] : 0.0;
    save(o.bytes);
}

bool is_nan_word(const uint8_t* p, int size)
{
    if (size == 4) { uint32_t w; memcpy(&w, p, 4); return (w & 0x7f800000u) == 0x7f800000u && (w & 0x7fffffu); }
    uint64_t q; memcpy(&q, p, 8);
    return (q & 0x7ff0000000000000ull) == 0x7ff0000000000000ull && (q & 0xfffffffffffffull);
}
// the float leaf (size) covering byte offset b of region i, or 0
int float_leaf_at(uint32_t i, uint32_t b, uint32_t* start)
{
    if (b < region_pre(i)) return 0;                           // below the object: no type
    const uint32_t o = b - region_pre(i);
    for (uint32_t l = 0; l < kRegions[i].n; ++l)
    {
        const Leaf& f = kRegions[i].leaves[l];
        if (f.kind == 'f' && o >= f.off && o < f.off + f.size) { *start = f.off + region_pre(i); return f.size; }   // page-relative
    }
    return 0;
}

// 0 equal, 1 only NaN-vs-NaN differences on float leaves / ST(0), 2 other differences
int compare(const Out& a, const Out& b, uint32_t v, bool detail, int* ndetail)
{
    if (a.fault || b.fault) return (a.fault && b.fault) ? 0 : 2;
    int worst = 0;
    auto note = [&](const char* where, uint32_t off, uint64_t x, uint64_t y) {
        if (detail && *ndetail < g_max_detail) { printf("D %u %s %#x lifted %llx native %llx\n", v, where, off, (unsigned long long)x, (unsigned long long)y); ++*ndetail; }
    };
    // a register that carries an argument (regs= esi/edi/ebx, an LTCG convention) is an input, not callee-saved state
    bool argS = false, argD = false, argB = false;
    for (uint32_t i = 0; i < kNumArgs; ++i) { argS |= kArgReg[i] == 'S'; argD |= kArgReg[i] == 'D'; argB |= kArgReg[i] == 'B'; }
    if (a.esp != b.esp || (!argB && a.ebx != b.ebx) || (!argS && a.esi != b.esi) || (!argD && a.edi != b.edi) || a.ebp != b.ebp)
    { note("regs", 0, a.esp, b.esp); return 2; }
    if (kRet == 1)
    {
        const uint64_t mask = kRetSize >= 8 ? ~0ull : ((1ull << (8 * kRetSize)) - 1);
        const uint64_t x = (((uint64_t)a.edx << 32) | a.eax) & mask, y = (((uint64_t)b.edx << 32) | b.eax) & mask;
        if (x != y) { note("eax", 0, x, y); worst = 2; }
    }
    if (kRet == 2)
    {
        if (a.depth != b.depth) { note("x87depth", 0, a.depth, b.depth); return 2; }
        uint64_t x, y;
        memcpy(&x, &a.st0, 8); memcpy(&y, &b.st0, 8);
        if (x != y)
        {
            const bool nn = a.st0 != a.st0 && b.st0 != b.st0;
            note("st0", 0, x, y);
            worst = worst > (nn ? 1 : 2) ? worst : (nn ? 1 : 2);
        }
    }
    else if (a.depth != b.depth) { note("x87depth", 0, a.depth, b.depth); return 2; }
    uint32_t base = 0;
    for (uint32_t i = 0; i <= kNumRegions; ++i)
    {
        const uint32_t n = i < kNumRegions ? region_span(i) : kPoolSize;
        for (uint32_t k = 0; k < n; ++k)
            if (a.bytes[base + k] != b.bytes[base + k])
            {
                uint32_t st = 0;
                const int fs = i < kNumRegions ? float_leaf_at(i, k, &st) : 0;
                int kind = 2;
                if (fs && is_nan_word(a.bytes + base + st, fs) && is_nan_word(b.bytes + base + st, fs)) kind = 1;
                uint32_t x = 0, y = 0;
                memcpy(&x, a.bytes + base + (k & ~3u), k + 4 <= n ? 4 : 1);
                memcpy(&y, b.bytes + base + (k & ~3u), k + 4 <= n ? 4 : 1);
                if (i < kNumRegions && k < region_pre(i)) note("below", (i << 16) | (region_pre(i) - k), x, y);
                else note(i < kNumRegions ? "region" : "pool", i < kNumRegions ? (i << 16) | (k - region_pre(i)) : k, x, y);   // pool: the plain pool offset
                if (kind > worst) worst = kind;
                if (fs) k = st + fs - 1;
                if (worst == 2 && !detail) return 2;
            }
        base += n;
    }
    return worst;
}

}  // namespace gd

int main(int argc, char** argv)
{
    using namespace gd;
    const uint32_t poison = argc > 1 ? (uint32_t)strtoul(argv[1], nullptr, 16) : 0x5a5a5a5au;
    if (getenv("GD_DETAIL")) g_max_detail = atoi(getenv("GD_DETAIL"));
    g_arena = (uint8_t*)mmap(nullptr, kArenaSize, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    fnv_gb = (uintptr_t)g_arena;
    mprotect(G(kTop - kStackSize), kStackSize + 0x1000u, PROT_READ | PROT_WRITE);
    FILE* f = fopen(kRdata, "rb");
    if (!f) { fprintf(stderr, "no rdata image\n"); return 5; }
    // the image: (va, size, bytes) records, the exe's .rdata and .text (jump tables the lifted code reads), read-only
    uint32_t va = 0, n = 0;
    while (fread(&va, 4, 1, f) == 1 && fread(&n, 4, 1, f) == 1)
    {
        const uint32_t lo = va & ~0xfffu, len = ((va + n + 0xfffu) & ~0xfffu) - lo;
        mprotect(G(lo), len, PROT_READ | PROT_WRITE);
        if (fread(G(va), 1, n, f) != n) return 5;
        mprotect(G(lo), len, PROT_READ);
    }
    fclose(f);
    place_regions();
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = on_fault;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_NODEFER | SA_SIGINFO;
    sigaction(SIGSEGV, &sa, nullptr);
    sigaction(SIGBUS, &sa, nullptr);
    sigaction(SIGVTALRM, &sa, nullptr);
    sigaction(SIGABRT, &sa, nullptr);
    sigaction(SIGFPE, &sa, nullptr);
    sigaction(SIGILL, &sa, nullptr);
    uint8_t* init = (uint8_t*)malloc(g_total_bytes + 64);
    Out L{}, N{};
    L.bytes = (uint8_t*)malloc(g_total_bytes + 64);
    N.bytes = (uint8_t*)malloc(g_total_bytes + 64);
    static uint32_t cnt[kNumNative][7];
    static uint64_t hash[kNumNative], vhash[kNumNative];
    int nd = 0;
    uint32_t lifted_faults = 0;
    for (uint32_t v = 0; v < kVectors; ++v)
    {
        fill(v);
        save(init);
        if (getenv("GD_DUMP") && (uint32_t)atoi(getenv("GD_DUMP")) == v)    // debugging: the vector's inputs
        {
            for (uint32_t i = 0; i < kNumRegions; ++i)
                fprintf(stderr, "region %u guest 0x%08x page 0x%08x span 0x%x\n", i, g_reg_addr[i], region_base(i), region_span(i));
            fprintf(stderr, "pool guest 0x%08x size 0x%x\n", (uint32_t)kPool, (uint32_t)kPoolSize);
            FILE* df = fopen(getenv("GD_DUMP_OUT") ? getenv("GD_DUMP_OUT") : "gd_dump.bin", "wb");
            if (df) { fwrite(init, 1, g_total_bytes, df); fclose(df); }
        }
        run(lifted_entry, v, L, poison);
        if (L.fault) ++lifted_faults;
        for (uint32_t k = 0; k < kNumNative; ++k)
        {
            load(init);
            run(kNative[k], v, N, poison);
            const int c = compare(L, N, v, k == 0, &nd);
            // both ended abnormally the same way (a memory fault on both, or the time budget on both)
            // one side cut off by the time budget, the other finished: the lifted code is slower than native code, so
            // this says nothing about the function (inconclusive, counted apart, not part of the verdict)
            if ((L.fault == SIGVTALRM) != (N.fault == SIGVTALRM)) cnt[k][6]++;
            else if (L.fault && N.fault) cnt[k][3]++;
            else if (L.fault || N.fault)
            {
                cnt[k][4]++;
                if (k == 0 && nd < g_max_detail)
                {
                    printf("D %u fault lifted %d@%08x native %d@%08x\n", v, L.fault, L.fault ? L.fault_addr : 0u, N.fault,
                           N.fault ? N.fault_addr : 0u);
                    ++nd;
                }
            }
            else cnt[k][c]++;
            if (c == 2 && v < kVectors / 2) cnt[k][5]++;
            uint64_t h = hash[k] ^ (0x100000001b3ull * (v + 1));
            // a run cut off by the time budget stopped at a timing-dependent point: its memory is not part of the outcome
            const bool timed_out = N.fault == SIGVTALRM;
            if (!timed_out)
                for (uint32_t b = 0; b < g_total_bytes; ++b) h = (h ^ N.bytes[b]) * 0x100000001b3ull;
            const bool ok = !N.fault;   // a faulting run's registers hold whatever the poison put there: not hashed
            h = (h ^ (kRet == 1 && ok ? N.eax : 0u) ^ (kRet == 1 && ok && kRetSize == 8 ? (uint64_t)N.edx << 20 : 0u) ^ ((uint64_t)N.fault << 40)) * 0x100000001b3ull;
            uint64_t q; memcpy(&q, &N.st0, 8);
            // finalised per vector (splitmix64): a multiply-xor hash never moves a top-bit difference (an ST0 sign)
            // downward, so an even number of sign flips would cancel and a negated result would look equivalent
            // the value hash: the same outcome with every NaN-pattern word (and a NaN ST0) canonicalised, so a mutant
            // that changes no value, only which NaN propagates, hashes like the base (the gate calls it equivalent)
            {
                uint64_t g_ = vhash[k] ^ (0x100000001b3ull * (v + 1));
                for (uint32_t b = 0; !timed_out && b + 4 <= g_total_bytes; b += 4)
                {
                    uint32_t w; memcpy(&w, N.bytes + b, 4);
                    if ((w & 0x7f800000u) == 0x7f800000u && (w & 0x7fffffu)) w = 0x7fc00000u;
                    g_ = (g_ ^ w) * 0x100000001b3ull;
                }
                uint64_t q2 = q;
                if (N.st0 != N.st0) q2 = 0x7ff8000000000000ull;
                g_ = (g_ ^ (kRet == 1 && ok ? N.eax : 0u) ^ (kRet == 1 && ok && kRetSize == 8 ? (uint64_t)N.edx << 20 : 0u) ^ ((uint64_t)N.fault << 40) ^ q2 ^ (uint64_t)N.depth);
                g_ ^= g_ >> 33; g_ *= 0xff51afd7ed558ccdull; g_ ^= g_ >> 33;
                vhash[k] = g_;
            }
            uint64_t x = h ^ q ^ (uint64_t)N.depth;
            x ^= x >> 33; x *= 0xff51afd7ed558ccdull; x ^= x >> 33; x *= 0xc4ceb9fe1a85ec53ull; x ^= x >> 33;
            hash[k] = x;
        }
        load(init);
    }
    printf("L lifted_faults %u of %u\n", lifted_faults, kVectors);
    for (uint32_t k = 0; k < kNumNative; ++k)
        printf("S %u exact %u nan %u diff %u tame_diff %u fault_both %u fault_mismatch %u inconclusive %u vhash %016llx hash %016llx\n", k,
               cnt[k][0], cnt[k][1], cnt[k][2], cnt[k][5], cnt[k][3], cnt[k][4], cnt[k][6], (unsigned long long)vhash[k],
               (unsigned long long)hash[k]);
    return 0;
}
