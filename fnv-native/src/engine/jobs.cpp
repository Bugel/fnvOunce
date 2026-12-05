// Job system skeleton (include/fnv/jobs.h). One bounded multi-producer/multi-consumer queue (Vyukov's ring: one
// sequence number per cell, no locks on the hot path), workers that spin briefly and then sleep on a condition
// variable, and waits that help. Later stages (docs/PORT_PLAN.md §4) replace the single queue with per-worker deques
// and add frame-phase graphs; the interface stays.
#include "fnv/jobs.h"

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace fnv::jobs {

namespace {

constexpr uint32_t kQueueSize = 4096;               // a power of two

inline void cpu_relax()
{
#if defined(__x86_64__) || defined(__i386__)
    __builtin_ia32_pause();
#elif defined(__aarch64__)
    __asm__ __volatile__("yield");
#endif
}

void spawn_std(void (*entry)(void*), void* arg) { std::thread(entry, arg).detach(); }

}  // namespace

struct Scheduler::Impl
{
    struct Cell
    {
        std::atomic<uint32_t> seq;
        Job job;
    };
    alignas(64) Cell cells[kQueueSize];
    alignas(64) std::atomic<uint32_t> head{0};       // next cell to fill
    alignas(64) std::atomic<uint32_t> tail{0};       // next cell to take
    alignas(64) std::atomic<int> sleepers{0};
    std::atomic<bool> stop{false};
    std::atomic<int> alive{0};
    std::mutex m;
    std::condition_variable cv;
    uint32_t spin = 4000;
    std::atomic<uint64_t> submitted{0}, by_workers{0}, by_waiters{0}, inline_runs{0};

    Impl()
    {
        for (uint32_t i = 0; i < kQueueSize; ++i) cells[i].seq.store(i, std::memory_order_relaxed);
    }

    bool push(const Job& j)
    {
        uint32_t pos = head.load(std::memory_order_relaxed);
        for (;;)
        {
            Cell& c = cells[pos & (kQueueSize - 1)];
            const uint32_t seq = c.seq.load(std::memory_order_acquire);
            const int32_t d = (int32_t)(seq - pos);
            if (d == 0)
            {
                if (head.compare_exchange_weak(pos, pos + 1, std::memory_order_relaxed))
                {
                    c.job = j;
                    c.seq.store(pos + 1, std::memory_order_release);
                    return true;
                }
            }
            else if (d < 0)
                return false;                       // full
            else
                pos = head.load(std::memory_order_relaxed);
        }
    }

    bool pop(Job& out)
    {
        uint32_t pos = tail.load(std::memory_order_relaxed);
        for (;;)
        {
            Cell& c = cells[pos & (kQueueSize - 1)];
            const uint32_t seq = c.seq.load(std::memory_order_acquire);
            const int32_t d = (int32_t)(seq - (pos + 1));
            if (d == 0)
            {
                if (tail.compare_exchange_weak(pos, pos + 1, std::memory_order_relaxed))
                {
                    out = c.job;
                    c.seq.store(pos + kQueueSize, std::memory_order_release);
                    return true;
                }
            }
            else if (d < 0)
                return false;                       // empty
            else
                pos = tail.load(std::memory_order_relaxed);
        }
    }

    bool maybe_nonempty() const
    {
        return head.load(std::memory_order_seq_cst) != tail.load(std::memory_order_seq_cst);
    }

    static void run(const Job& j)
    {
        j.fn(j.ctx, j.begin, j.end);
        if (j.counter) j.counter->pending.fetch_sub(1, std::memory_order_acq_rel);
    }

    static void worker_main(void* arg)
    {
        Impl& q = *(Impl*)arg;
        Job j;
        while (!q.stop.load(std::memory_order_acquire))
        {
            if (q.pop(j))
            {
                run(j);
                q.by_workers.fetch_add(1, std::memory_order_relaxed);
                continue;
            }
            bool got = false;
            for (uint32_t i = 0; i < q.spin && !got; ++i)
            {
                cpu_relax();
                got = q.maybe_nonempty() || q.stop.load(std::memory_order_relaxed);
            }
            if (got) continue;
            // sleep: the sleeper count is raised before the queue is looked at again, and submit() pushes before it
            // reads the count (both seq_cst), so a job queued meanwhile is either seen here or wakes this thread
            std::unique_lock<std::mutex> lk(q.m);
            q.sleepers.fetch_add(1, std::memory_order_seq_cst);
            q.cv.wait_for(lk, std::chrono::milliseconds(20),
                          [&] { return q.maybe_nonempty() || q.stop.load(std::memory_order_relaxed); });
            q.sleepers.fetch_sub(1, std::memory_order_seq_cst);
        }
        q.alive.fetch_sub(1, std::memory_order_acq_rel);
    }
};

Scheduler::Scheduler(const Config& cfg) : impl_(new Impl)
{
    impl_->spin = cfg.spin;
    int n = cfg.workers;
    if (n < 0)
    {
        const unsigned hw = std::thread::hardware_concurrency();
        n = hw > 1 ? (int)hw - 1 : 0;
    }
    if (n > 64) n = 64;
    const SpawnFn spawn = cfg.spawn ? cfg.spawn : spawn_std;
    for (int i = 0; i < n; ++i)
    {
        impl_->alive.fetch_add(1, std::memory_order_acq_rel);
        spawn(&Impl::worker_main, impl_);
    }
    nworkers_ = n;
}

Scheduler::~Scheduler()
{
    impl_->stop.store(true, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lk(impl_->m);
        impl_->cv.notify_all();
    }
    while (impl_->alive.load(std::memory_order_acquire) > 0) std::this_thread::yield();
    Job j;
    while (impl_->pop(j)) Impl::run(j);             // nothing is dropped
    delete impl_;
}

void Scheduler::submit(const Job& j)
{
    if (j.counter) j.counter->pending.fetch_add(1, std::memory_order_acq_rel);
    impl_->submitted.fetch_add(1, std::memory_order_relaxed);
    if (nworkers_ == 0 || !impl_->push(j))
    {
        Impl::run(j);
        impl_->inline_runs.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    if (impl_->sleepers.load(std::memory_order_seq_cst) > 0)
    {
        std::lock_guard<std::mutex> lk(impl_->m);
        impl_->cv.notify_one();
    }
}

bool Scheduler::help()
{
    Job j;
    if (!impl_->pop(j)) return false;
    Impl::run(j);
    impl_->by_waiters.fetch_add(1, std::memory_order_relaxed);
    return true;
}

void Scheduler::wait(Counter& c)
{
    while (!c.done())
        if (!help()) cpu_relax();
}

Stats Scheduler::stats() const
{
    return {impl_->submitted.load(), impl_->by_workers.load(), impl_->by_waiters.load(), impl_->inline_runs.load()};
}

Scheduler& global(const Config& cfg)
{
    static Scheduler* s = new Scheduler(cfg);       // never destroyed: workers may outlive static destructors
    return *s;
}

}  // namespace fnv::jobs
