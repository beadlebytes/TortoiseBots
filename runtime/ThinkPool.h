#pragma once

// Think pool: a fixed set of worker threads for bot "think" work that does not
// have to run on the world thread (AiPlayerbot.ThinkThreads, 0 = off).
//
// Why: a bot turn runs inside the world tick, and the per-tick budget
// (AdaptiveBudget.h, BotTurnScheduler.h) can only stop *between* turns. In
// the turn profiles of 2026-12-14/15 (300 pool bots), 78% of the 30 s windows
// had at least one bot pass longer than a whole 50 ms tick, from single calls
// of 50-560 ms: route planning, travel and rpg target choice. Work like that
// can only leave the tick by running somewhere else. Design and measurements:
// vault note "Bot module - think vs act threads".
//
// The rule that keeps this safe: a job gets a plain-data snapshot by value and
// returns a plain-data result. It never touches a Player, Unit, Map or
// PlayerbotAI, and it never loads terrain (see TerrainSafe below). The world
// thread reads the result later and checks it is still wanted before acting.
//
// What it does:
// - TryLaunch(fn): queue fn for a worker and return a std::future of its
//   result. Refused (invalid future, fn left untouched so the caller can run
//   it its own way) when the pool is off, stopping or the queue is full.
//   A refusal is never an error: the caller falls back to what it did before.
// - The futures come from std::packaged_task, so destroying one that is not
//   ready does not wait (a std::async future would block the world thread in
//   its destructor until the job finishes).
// - Stop(): drops the jobs no worker has started (their futures report
//   broken_promise), waits for the running ones, joins. Start() may follow.
// - Stats: jobs run and refused, queue wait and run time (avg and max) since
//   the last TakeStats(), for the BOTTHINK line.
//
// Plain standard library, so tools/test_think_pool.cpp exercises it on its
// own. Start/Stop/TakeStats belong to the world thread; TryLaunch may be
// called from any thread.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace TortoiseBots
{

class ThinkPool
{
public:
    struct Stats
    {
        uint64_t launched = 0;   // accepted by TryLaunch
        uint64_t refused = 0;    // refused because the queue was full
        uint64_t ran = 0;        // finished on a worker
        uint64_t dropped = 0;    // queued but never started (Stop)
        uint64_t waitUsSum = 0;  // queue wait of the jobs that ran
        uint64_t waitUsMax = 0;
        uint64_t runUsSum = 0;   // run time of the jobs that ran
        uint64_t runUsMax = 0;
        uint32_t queuedMax = 0;  // deepest the queue got
    };

    ThinkPool() = default;
    ThinkPool(ThinkPool const&) = delete;
    ThinkPool& operator=(ThinkPool const&) = delete;
    ~ThinkPool() { Stop(); }

    // Module-wide pool. Started by BotManager when AiPlayerbot.ThinkThreads > 0.
    static ThinkPool& Instance()
    {
        static ThinkPool pool;
        return pool;
    }

    // World thread. threads == 0 leaves the pool off. maxQueued caps the jobs
    // waiting for a worker (0 is taken as 1). terrainSafe records whether the
    // core preloaded all terrain at startup (see TerrainSafe). A running pool
    // is stopped first.
    void Start(unsigned threads, size_t maxQueued, bool terrainSafe)
    {
        Stop();
        if (threads == 0)
            return;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_maxQueued = std::max<size_t>(maxQueued, 1);
            m_stopping = false;
        }
        m_terrainSafe.store(terrainSafe, std::memory_order_relaxed);
        m_workers.reserve(threads);
        for (unsigned i = 0; i < threads; ++i)
            m_workers.emplace_back([this] { WorkerLoop(); });
        m_running.store(true, std::memory_order_release);
    }

    // World thread. Safe to call when off or already stopped.
    void Stop()
    {
        if (m_workers.empty())
            return;
        m_running.store(false, std::memory_order_release);
        std::deque<Job> dropped;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_stopping = true;
            dropped.swap(m_queue);
            m_stats.dropped += dropped.size();
        }
        m_wake.notify_all();
        for (std::thread& worker : m_workers)
            worker.join();
        m_workers.clear();
        // Destroying the never-started tasks breaks their promises outside the
        // lock: a future's owner sees broken_promise, not a hang.
        dropped.clear();
        m_terrainSafe.store(false, std::memory_order_relaxed);
    }

    bool Running() const { return m_running.load(std::memory_order_acquire); }

    // True on a pool worker thread (any pool). Lets shared code that limits
    // its own concurrency (TravelMgr::GetPartitionsLock) skip that limit for
    // pool jobs: the pool's thread count already bounds them, and a world
    // thread fallback must never queue behind them.
    static bool OnWorkerThread() { return WorkerFlag(); }
    unsigned Threads() const { return static_cast<unsigned>(m_workers.size()); }

    // True when the core loaded all continent and instance terrain (map, vmap
    // and mmap tiles) at startup, so no tile is ever loaded while the server
    // runs (GridUnload = 0 keeps them) and reading terrain from a worker
    // cannot race a tile load. Jobs that read terrain (area lookups, height,
    // line of sight, navmesh queries) may only be launched when this is true;
    // a job that reads no terrain at all does not need it.
    bool TerrainSafe() const { return Running() && m_terrainSafe.load(std::memory_order_relaxed); }

    // Any thread. Queues fn() for a worker and returns the future of its
    // result. Returns an invalid future (valid() == false) and leaves fn as it
    // was when the pool is off, stopping or full.
    template <class F>
    auto TryLaunch(F& fn) -> std::future<std::invoke_result_t<F&>>
    {
        using Result = std::invoke_result_t<F&>;
        if (!Running())
            return {};
        std::unique_lock<std::mutex> lock(m_mutex);
        if (m_stopping)
            return {};
        if (m_queue.size() >= m_maxQueued)
        {
            ++m_stats.refused;
            return {};
        }
        auto task = std::make_shared<std::packaged_task<Result()>>(std::move(fn));
        std::future<Result> future = task->get_future();
        m_queue.push_back(Job{ [task]() { (*task)(); }, std::chrono::steady_clock::now() });
        ++m_stats.launched;
        m_stats.queuedMax = std::max<uint32_t>(m_stats.queuedMax, static_cast<uint32_t>(m_queue.size()));
        lock.unlock();
        m_wake.notify_one();
        return future;
    }

    // World thread: the counters since the last call; they start again.
    Stats TakeStats()
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        Stats taken = m_stats;
        m_stats = Stats();
        return taken;
    }

    // Jobs waiting for a worker right now.
    size_t QueuedNow() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_queue.size();
    }

private:
    struct Job
    {
        std::function<void()> run;
        std::chrono::steady_clock::time_point queuedAt;
    };

    static uint64_t MicrosBetween(std::chrono::steady_clock::time_point from, std::chrono::steady_clock::time_point to)
    {
        return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(to - from).count());
    }

    static bool& WorkerFlag()
    {
        static thread_local bool onWorker = false;
        return onWorker;
    }

    void WorkerLoop()
    {
        WorkerFlag() = true;
        for (;;)
        {
            Job job;
            {
                std::unique_lock<std::mutex> lock(m_mutex);
                m_wake.wait(lock, [this] { return m_stopping || !m_queue.empty(); });
                if (m_stopping)
                    return;
                job = std::move(m_queue.front());
                m_queue.pop_front();
            }
            auto const started = std::chrono::steady_clock::now();
            // packaged_task stores an exception in the future instead of
            // throwing it here, so a failing job cannot end the worker.
            job.run();
            auto const finished = std::chrono::steady_clock::now();
            uint64_t const waitUs = MicrosBetween(job.queuedAt, started);
            uint64_t const runUs = MicrosBetween(started, finished);
            std::lock_guard<std::mutex> lock(m_mutex);
            ++m_stats.ran;
            m_stats.waitUsSum += waitUs;
            m_stats.waitUsMax = std::max(m_stats.waitUsMax, waitUs);
            m_stats.runUsSum += runUs;
            m_stats.runUsMax = std::max(m_stats.runUsMax, runUs);
        }
    }

    mutable std::mutex m_mutex;
    std::condition_variable m_wake;
    std::deque<Job> m_queue;
    size_t m_maxQueued = 1;
    bool m_stopping = false;
    Stats m_stats;
    std::vector<std::thread> m_workers;
    std::atomic<bool> m_running{ false };
    std::atomic<bool> m_terrainSafe{ false };
};

} // namespace TortoiseBots
