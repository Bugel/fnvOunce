// Run-time side of the hook point (hook/fnv_hook.h).
#include "fnv_hook.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__SWITCH__)
extern "C" int setenv(const char* name, const char* value, int overwrite);   // newlib's (hidden under strict -std)
#endif

namespace fnvhook {

const char* env(const char* name)
{
    static const bool loaded = [] {
#if defined(__SWITCH__)
        if (FILE* f = fopen("sdmc:/switch/fnv/fnv_native.ini", "r"))
        {
            char line[256], msg[320];
            int n = 0;
            while (fgets(line, sizeof line, f))
            {
                char* k = line;
                while (*k == ' ' || *k == '\t') ++k;
                char* eq = strchr(k, '=');
                if (*k == '#' || !eq) continue;
                char* ke = eq;
                while (ke > k && (ke[-1] == ' ' || ke[-1] == '\t')) --ke;
                *ke = 0;
                char* v = eq + 1;
                while (*v == ' ' || *v == '\t') ++v;
                v[strcspn(v, " \t\r\n#")] = 0;
                if (strncmp(k, "FNV_", 4)) continue;
                setenv(k, v, 1);
                snprintf(msg, sizeof msg, "[fnv-native] fnv_native.ini: %s=%s\n", k, v);
                fnv_host_log(msg);
                ++n;
            }
            fclose(f);
            snprintf(line, sizeof line, "[fnv-native] fnv_native.ini: %d settings\n", n);
            fnv_host_log(line);
        }
        else fnv_host_log("[fnv-native] no sdmc:/switch/fnv/fnv_native.ini: defaults\n");
#endif
        return true;
    }();
    (void)loaded;
    return getenv(name);
}

namespace {

Hook* g_hooks;

bool listed_off(uint32_t addr)
{
    const char* e = env("FNV_NATIVE_OFF");
    if (!e || !*e) return false;
    if (!strcmp(e, "all") || !strcmp(e, "1")) return true;
    static const uint32_t guards[] = {0x00a5d2c0u, 0x005771f0u, 0x00b99390u, 0x00853130u};  // the crash guards
    if (strstr(e, "allbutguards"))   // diagnostic: ONLY the crash guards native; every other hook (incl. cull/texstage) off
    {
        for (uint32_t k : guards) if (k == addr) return false;
        return true;
    }
    if (strstr(e, "hand"))   // diagnostic: turn off every hand port, keep the subsystem hooks + crash guards on
    {
        static const uint32_t keep[] = {0x00a59e00u, 0x00e89410u, 0x00b99a10u,   // cull, texstage, alpha sort
                                        0x00a5d2c0u, 0x005771f0u, 0x00b99390u, 0x00853130u};  // crash guards
        for (uint32_t k : keep) if (k == addr) return false;
        return true;
    }
    char want[16];
    snprintf(want, sizeof want, "%08x", addr);
    for (const char* p = e; *p;)
    {
        while (*p == ',' || *p == ' ') ++p;
        const char* q = p;
        while (*q && *q != ',' && *q != ' ') ++q;
        const char* t = p;
        if (q - t > 2 && t[0] == '0' && (t[1] == 'x' || t[1] == 'X')) t += 2;
        bool same = q - t == 8;
        for (int i = 0; same && i < 8; ++i) same = (t[i] | 0x20) == want[i];     // hex digits, any case
        if (same) return true;
        p = q;
    }
    return false;
}

void spawn_host(void (*entry)(void*), void* arg) { fnv_host_spawn(entry, arg); }

}  // namespace

Hook::Hook(uint32_t a, const char* n) : addr(a), name(n), next(g_hooks) { g_hooks = this; }

bool native_on(Hook& h)
{
    int st = h.state.load(std::memory_order_relaxed);
    if (st >= 0) return st != 0;
    st = listed_off(h.addr) ? 0 : 1;
    h.state.store(st, std::memory_order_relaxed);
    char line[192];
    snprintf(line, sizeof line, "[fnv-native] %08x %s: %s%s\n", h.addr, h.name, st ? "native" : "original (FNV_NATIVE_OFF)",
             st && check_on() ? ", checked against the original (FNV_NATIVE_CHECK)" : "");
    fnv_host_log(line);
    return st != 0;
}

bool set_native(uint32_t addr, bool on)
{
    for (Hook* h = g_hooks; h; h = h->next)
        if (h->addr == addr)
        {
            h->state.store(on ? 1 : 0, std::memory_order_relaxed);
            return true;
        }
    return false;
}

bool check_on()
{
    static const bool on = [] { const char* e = env("FNV_NATIVE_CHECK"); return e && *e && *e != '0'; }();
    return on;
}

void report(Stat& st, bool ok, const char* detail)
{
    const uint64_t n = ++st.n;
    if (!ok)
    {
        const uint64_t b = ++st.bad;
        if (b <= 8 || (b & (b - 1)) == 0)
        {
            char line[640];
            snprintf(line, sizeof line, "[fnv-native] MISMATCH %s (%llu of %llu): %s\n", st.name, (unsigned long long)b,
                     (unsigned long long)n, detail);
            fnv_host_log(line);
        }
    }
    if ((n & (n - 1)) == 0 && n >= 1024)
    {
        char line[256];
        snprintf(line, sizeof line, "[fnv-native] %s: %llu checked, %llu mismatches\n", st.name, (unsigned long long)n,
                 (unsigned long long)st.bad.load());
        fnv_host_log(line);
    }
}

fnv::jobs::Scheduler& jobs()
{
    static fnv::jobs::Scheduler* s = [] {
        fnv::jobs::Config c;
        const char* e = env("FNV_JOB_WORKERS");
        c.workers = e && *e ? atoi(e) : 3;
        if (c.workers < 0) c.workers = 0;
#if defined(__EMSCRIPTEN__)
        c.workers = 0;
#endif
        c.spawn = spawn_host;
        auto* sch = new fnv::jobs::Scheduler(c);
        char line[96];
        snprintf(line, sizeof line, "[fnv-native] job system: %d worker threads\n", sch->workers());
        fnv_host_log(line);
        return sch;
    }();
    return *s;
}

}  // namespace fnvhook
