// Job system tests (include/fnv/jobs.h): parallel_for coverage and determinism, nested waits (a job that waits on
// its own jobs), many concurrent submitters, a full queue, no-worker mode, and shutdown with work queued.
#include <atomic>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

#include "fnv/jobs.h"

using namespace fnv::jobs;

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

static void test_parallel_for(Scheduler& s)
{
    for (uint32_t n : {0u, 1u, 7u, 1000u, 100000u})
        for (uint32_t grain : {1u, 16u, 4096u})
        {
            std::vector<std::atomic<uint32_t>> hit(n);
            s.parallel_for(n, grain, [&](uint32_t b, uint32_t e) {
                for (uint32_t i = b; i < e; ++i) hit[i].fetch_add(1, std::memory_order_relaxed);
            });
            bool once = true;
            for (uint32_t i = 0; i < n; ++i) once = once && hit[i].load() == 1;
            CHECK(once);
        }
    // a float reduction written per element and summed in order afterwards: identical for any worker count
    const uint32_t n = 50000;
    std::vector<float> v(n);
    s.parallel_for(n, 64, [&](uint32_t b, uint32_t e) {
        for (uint32_t i = b; i < e; ++i) v[i] = (float)i * 0.37f + 1.0f / (float)(i + 1);
    });
    float sum = 0;
    for (float f : v) sum += f;
    float ref = 0;
    for (uint32_t i = 0; i < n; ++i) ref += (float)i * 0.37f + 1.0f / (float)(i + 1);
    CHECK(std::memcmp(&sum, &ref, 4) == 0);
}

static void test_nested(Scheduler& s)
{
    std::atomic<uint32_t> leaves{0};
    s.parallel_for(64, 1, [&](uint32_t b, uint32_t e) {
        for (uint32_t i = b; i < e; ++i)
            s.parallel_for(64, 1, [&](uint32_t b2, uint32_t e2) { leaves.fetch_add(e2 - b2); });
    });
    CHECK(leaves.load() == 64u * 64u);
}

struct Add
{
    std::atomic<uint64_t>* sum;
};
static void add_job(void* ctx, uint32_t b, uint32_t e) { ((Add*)ctx)->sum->fetch_add((uint64_t)b * 1000 + e); }

static void test_submitters(Scheduler& s)
{
    std::atomic<uint64_t> sum{0};
    Add a{&sum};
    std::vector<std::thread> ts;
    for (int t = 0; t < 4; ++t)
        ts.emplace_back([&, t] {
            for (int round = 0; round < 50; ++round)
            {
                Counter c;
                for (uint32_t i = 0; i < 200; ++i)
                {
                    Job j;
                    j.fn = add_job;
                    j.ctx = &a;
                    j.begin = i;
                    j.end = (uint32_t)t;
                    j.counter = &c;
                    s.submit(j);
                }
                s.wait(c);
            }
        });
    for (auto& t : ts) t.join();
    uint64_t want = 0;
    for (int t = 0; t < 4; ++t)
        for (uint32_t i = 0; i < 200; ++i) want += 50ull * ((uint64_t)i * 1000 + (uint64_t)t);
    CHECK(sum.load() == want);
}

static void test_full_queue(Scheduler& s)
{
    std::atomic<uint64_t> sum{0};
    Add a{&sum};
    Counter c;
    for (uint32_t i = 0; i < 20000; ++i)            // more than the queue holds: the rest run inline
    {
        Job j;
        j.fn = add_job;
        j.ctx = &a;
        j.begin = 0;
        j.end = 1;
        j.counter = &c;
        s.submit(j);
    }
    s.wait(c);
    CHECK(sum.load() == 20000u);
    CHECK(c.done());
}

int main()
{
    for (int workers : {0, 1, 3, 7})
    {
        Config cfg;
        cfg.workers = workers;
        Scheduler s(cfg);
        CHECK(s.workers() == workers);
        test_parallel_for(s);
        test_nested(s);
        test_submitters(s);
        test_full_queue(s);
        const Stats st = s.stats();
        std::printf("jobs: %d workers: %llu jobs (%llu by workers, %llu by waiters, %llu inline)\n", workers,
                    (unsigned long long)st.submitted, (unsigned long long)st.run_by_workers,
                    (unsigned long long)st.run_by_waiters, (unsigned long long)st.run_inline);
        CHECK(st.submitted == st.run_by_workers + st.run_by_waiters + st.run_inline);
    }
    {
        Config cfg;
        cfg.workers = 2;
        Scheduler* s = new Scheduler(cfg);          // shut down with work still queued: nothing may be lost
        std::atomic<uint64_t> sum{0};
        Add a{&sum};
        for (uint32_t i = 0; i < 1000; ++i)
        {
            Job j;
            j.fn = add_job;
            j.ctx = &a;
            j.begin = 0;
            j.end = 1;
            s->submit(j);
        }
        delete s;
        CHECK(sum.load() == 1000u);
    }
    std::printf(g_fail ? "jobs: %d FAILED\n" : "jobs: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
