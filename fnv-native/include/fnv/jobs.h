// Job system for the native engine (docs/PORT_PLAN.md §4). Skeleton: a fixed pool of worker threads, one bounded
// lock-free queue, completion counters, a helping wait and parallel_for.
//
// Rules every engine job follows (they are what keeps a parallel engine bit-exact against the serial original):
//   1. A job writes only memory no other job of the same batch reads or writes (its own output slice).
//   2. Anything with an order (lists the game walks, calls back into recompiled code, allocation from the game's heaps)
//      happens after the batch, on the submitting thread, in the original order.
//   3. A thread that waits helps: Scheduler::wait() runs queued jobs until its counter reaches zero, so the main
//      thread is never idle while its own work is queued, and nested parallelism (a job that waits) cannot deadlock.
//
// Threads come from a platform hook (Config::spawn): std::thread by default, fnv_host_spawn inside the recomp (so the
// Switch build gets libnx threads with the recomp's stack size and core affinity).
#pragma once

#include <stdint.h>

#include <atomic>
#include <type_traits>
#include <utility>

namespace fnv::jobs {

using JobFn = void (*)(void* ctx, uint32_t begin, uint32_t end);
using SpawnFn = void (*)(void (*entry)(void*), void* arg);

// The number of jobs of a batch still to finish. A batch is done when pending is 0.
struct Counter
{
    std::atomic<uint32_t> pending{0};
    bool done() const { return pending.load(std::memory_order_acquire) == 0; }
};

struct Job
{
    JobFn fn = nullptr;
    void* ctx = nullptr;
    uint32_t begin = 0, end = 0;
    Counter* counter = nullptr;
};

struct Config
{
    int workers = -1;          // -1: hardware threads - 1 (the submitting thread is the last one); 0: run everything inline
    SpawnFn spawn = nullptr;   // nullptr: std::thread, detached
    uint32_t spin = 4000;      // empty-queue polls before a worker sleeps
};

struct Stats
{
    uint64_t submitted, run_by_workers, run_by_waiters, run_inline;
};

class Scheduler
{
public:
    explicit Scheduler(const Config& cfg = Config());
    ~Scheduler();                                   // stops the workers and waits until they have left
    Scheduler(const Scheduler&) = delete;
    Scheduler& operator=(const Scheduler&) = delete;

    int workers() const { return nworkers_; }

    // Queues a job and counts it on job.counter. A full queue runs the job here, before submit returns.
    void submit(const Job& job);
    // Runs queued jobs (any batch) until c is done.
    void wait(Counter& c);
    // Runs one queued job if there is one.
    bool help();

    // f(begin, end) over [0, n) in chunks of at least `grain`; returns when all chunks are done. Chunks run on the
    // workers and on this thread; with no workers, or one chunk, it is one call f(0, n) on this thread.
    template <class F> void parallel_for(uint32_t n, uint32_t grain, F&& f);

    Stats stats() const;

    struct Impl;

private:
    Impl* impl_;
    int nworkers_ = 0;
};

// The engine's scheduler. Created on first use with `cfg` (later calls ignore cfg); lives until exit.
Scheduler& global(const Config& cfg = Config());

// --------------------------------------------------------------------------------------------------------------------
template <class F> void Scheduler::parallel_for(uint32_t n, uint32_t grain, F&& f)
{
    if (n == 0) return;
    if (grain == 0) grain = 1;
    const uint32_t max_chunks = (uint32_t)(nworkers_ + 1) * 4;
    uint32_t chunks = (n + grain - 1) / grain;
    if (chunks > max_chunks) chunks = max_chunks;
    if (nworkers_ == 0 || chunks <= 1)
    {
        f(0u, n);
        return;
    }
    using Fn = std::remove_reference_t<F>;
    Counter c;
    const JobFn tramp = [](void* ctx, uint32_t b, uint32_t e) { (*(Fn*)ctx)(b, e); };
    const uint32_t step = (n + chunks - 1) / chunks;
    uint32_t b = step;                              // chunk 0 runs here, after the others are queued
    for (; b < n; b += step)
    {
        Job j;
        j.fn = tramp;
        j.ctx = (void*)&f;
        j.begin = b;
        j.end = b + step < n ? b + step : n;
        j.counter = &c;
        submit(j);
    }
    f(0u, step < n ? step : n);
    wait(c);
}

}  // namespace fnv::jobs
