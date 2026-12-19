#pragma once

// T4.2, the parallel bot phase (planner, "Bot module - T4 parallel bot turns", option B). A small fixed pool for
// BotManager::UpdateBots at AiPlayerbot.ParallelInstanceTurns = 2: the world thread hands it a count of batches (one
// dungeon copy's due turns each) and runs batches itself while the pool threads do; Run returns when every batch
// that was started has finished. Runners take batch indices from one atomic counter (R119: 1.6 turns a batch, so
// one posted task per batch would cost more than the work). Before taking an index a runner asks keepGoing() (the
// pass's wall-time budget): false starts no new batch, and the batches not run stay due for the next pass.
//
// Plain C++ (tools/test_t4_worker_pool.cpp); no core includes. Runner slot 0 is the calling thread, 1..N the pool.
//
// A job that throws (S-b, from WOW Desktop's concurrency lens): its runner stops, no runner starts a new batch, the
// batches already started finish, every runner joins, and Run rethrows the first exception on the calling thread (the
// world thread), so it still ends where an exception there always did (std::terminate and the crash dump). Before,
// one on slot 0 unwound Run while the pool threads still used its job, and one on a pool thread ended that thread with
// std::terminate while the others ran. Not swallowed: a half-run turn leaves state no one can trust.

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace TortoiseBots
{
namespace T4
{

class WorkerPool
{
public:
    using Job = std::function<void(unsigned slot, std::size_t index)>;
    using KeepGoing = std::function<bool()>;

    // `threads` pool threads besides the caller. `onStart(slot)` runs first on each pool thread (its name, for a dump).
    explicit WorkerPool(unsigned threads, std::function<void(unsigned)> onStart = nullptr)
    {
        m_threads.reserve(threads);
        for (unsigned i = 0; i < threads; ++i)
            m_threads.emplace_back([this, i, onStart] {
                if (onStart)
                    onStart(i + 1);
                Loop(i + 1);
            });
    }

    ~WorkerPool()
    {
        {
            std::lock_guard<std::mutex> lock(m_lock);
            m_stop = true;
            ++m_generation;
        }
        m_wake.notify_all();
        for (std::thread& thread : m_threads)
            thread.join();
    }

    WorkerPool(WorkerPool const&) = delete;
    WorkerPool& operator=(WorkerPool const&) = delete;

    // Runners: the pool threads and the caller.
    unsigned Runners() const { return static_cast<unsigned>(m_threads.size()) + 1; }

    // Runs job(slot, index) once for each index in [0, count) that is started before keepGoing() turns false, on
    // the pool and the caller. Returns the number run. Not reentrant: one Run at a time, from one thread.
    std::size_t Run(std::size_t count, Job const& job, KeepGoing const& keepGoing)
    {
        if (!count)
            return 0;
        {
            std::lock_guard<std::mutex> lock(m_lock);
            m_job = &job;
            m_keepGoing = &keepGoing;
            m_count = count;
            m_next.store(0, std::memory_order_relaxed);
            m_ran.store(0, std::memory_order_relaxed);
            m_failed.store(false, std::memory_order_relaxed);
            m_error = nullptr;
            m_busy = static_cast<unsigned>(m_threads.size());
            ++m_generation;
        }
        m_wake.notify_all();
        Work(0);
        std::unique_lock<std::mutex> lock(m_lock);
        m_idle.wait(lock, [this] { return m_busy == 0; });
        m_job = nullptr;
        m_keepGoing = nullptr;
        if (m_error)
        {
            std::exception_ptr const error = m_error;
            m_error = nullptr;
            lock.unlock();
            std::rethrow_exception(error);
        }
        return m_ran.load(std::memory_order_relaxed);
    }

private:
    void Loop(unsigned slot)
    {
        std::uint64_t seen = 0;
        std::unique_lock<std::mutex> lock(m_lock);
        for (;;)
        {
            m_wake.wait(lock, [this, seen] { return m_generation != seen; });
            seen = m_generation;
            if (m_stop)
                return;
            lock.unlock();
            Work(slot);
            lock.lock();
            if (--m_busy == 0)
                m_idle.notify_all();
        }
    }

    void Work(unsigned slot)
    {
        for (;;)
        {
            if (m_failed.load(std::memory_order_relaxed) || !(*m_keepGoing)())
                return;
            std::size_t const index = m_next.fetch_add(1, std::memory_order_relaxed);
            if (index >= m_count)
                return;
            try
            {
                (*m_job)(slot, index);
            }
            catch (...)
            {
                std::lock_guard<std::mutex> lock(m_lock);
                if (!m_error)
                    m_error = std::current_exception();
                m_failed.store(true, std::memory_order_relaxed);
                return;
            }
            m_ran.fetch_add(1, std::memory_order_relaxed);
        }
    }

    std::vector<std::thread> m_threads;
    std::mutex m_lock;
    std::condition_variable m_wake;
    std::condition_variable m_idle;
    std::uint64_t m_generation = 0;
    bool m_stop = false;
    unsigned m_busy = 0;
    Job const* m_job = nullptr;
    KeepGoing const* m_keepGoing = nullptr;
    std::size_t m_count = 0;
    std::atomic<std::size_t> m_next{0};
    std::atomic<std::size_t> m_ran{0};
    std::atomic<bool> m_failed{false};
    std::exception_ptr m_error; // the first job's exception, under m_lock
};

} // namespace T4
} // namespace TortoiseBots
