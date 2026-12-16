// Think pool (runtime/ThinkPool.h, AiPlayerbot.ThinkThreads): worker threads
// for bot think work. Checks: off refuses and leaves the job with the caller,
// results come back through futures, a full queue refuses, Stop drops the
// queued jobs (broken_promise) but lets running ones finish, a pool restarts,
// an unread future does not block when destroyed, many producer threads, a
// throwing job does not end its worker, and the stats. Build with
// -fsanitize=thread to check the locking.
#include "../runtime/ThinkPool.h"

#include <atomic>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <cstdio>
#include <future>
#include <algorithm>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace TortoiseBots;
using namespace std::chrono_literals;

namespace
{

// A gate a job waits on, so a test can hold the workers busy.
struct Gate
{
    std::mutex mutex;
    std::condition_variable cv;
    bool open = false;

    void Wait()
    {
        std::unique_lock<std::mutex> lock(mutex);
        cv.wait(lock, [this] { return open; });
    }
    void Open()
    {
        {
            std::lock_guard<std::mutex> lock(mutex);
            open = true;
        }
        cv.notify_all();
    }
};

void WaitUntil(std::function<bool()> const& done)
{
    auto const deadline = std::chrono::steady_clock::now() + 10s;
    while (!done())
    {
        assert(std::chrono::steady_clock::now() < deadline);
        std::this_thread::sleep_for(1ms);
    }
}

} // namespace

int main()
{
    // Off: refused, the job is left with the caller (not moved from) and can
    // still be run the old way.
    {
        ThinkPool pool;
        assert(!pool.Running());
        assert(!pool.TerrainSafe());
        std::vector<int> payload{ 1, 2, 3 };
        auto job = [payload]() { return static_cast<int>(payload.size()); };
        std::future<int> f = pool.TryLaunch(job);
        assert(!f.valid());
        assert(job() == 3);
        pool.Start(0, 8, true); // 0 threads stays off
        assert(!pool.Running());
        assert(!pool.TryLaunch(job).valid());
    }

    // OnWorkerThread: false here, true inside a job.
    {
        ThinkPool pool;
        pool.Start(1, 4, false);
        assert(!ThinkPool::OnWorkerThread());
        auto probe = []() { return ThinkPool::OnWorkerThread(); };
        std::future<bool> f = pool.TryLaunch(probe);
        assert(f.valid() && f.get());
        assert(!ThinkPool::OnWorkerThread());
        pool.Stop();
    }

    // On: every result comes back through its future; snapshot captured by value.
    {
        ThinkPool pool;
        pool.Start(2, 256, false);
        assert(pool.Running());
        assert(pool.Threads() == 2);
        assert(!pool.TerrainSafe()); // the core did not preload terrain
        std::vector<std::future<int>> futures;
        for (int i = 0; i < 100; ++i)
        {
            auto job = [i]() { return i * i; };
            futures.push_back(pool.TryLaunch(job));
            assert(futures.back().valid());
        }
        for (int i = 0; i < 100; ++i)
            assert(futures[i].get() == i * i);
        ThinkPool::Stats const stats = pool.TakeStats();
        assert(stats.launched == 100);
        assert(stats.refused == 0);
        pool.Stop();
        assert(!pool.Running());
    }

    // TerrainSafe follows Start and goes away with Stop.
    {
        ThinkPool pool;
        pool.Start(1, 4, true);
        assert(pool.TerrainSafe());
        pool.Stop();
        assert(!pool.TerrainSafe());
    }

    // Full queue: one worker held busy, one job queued, the next is refused and
    // left with the caller. When the worker is let go both queued jobs finish.
    {
        ThinkPool pool;
        pool.Start(1, 1, false);
        Gate gate;
        std::atomic<bool> started{ false };
        auto blocker = [&]() { started = true; gate.Wait(); return 1; };
        std::future<int> busy = pool.TryLaunch(blocker);
        assert(busy.valid());
        WaitUntil([&] { return started.load(); }); // the worker took it: queue empty
        auto second = []() { return 2; };
        std::future<int> queued = pool.TryLaunch(second);
        assert(queued.valid());
        assert(pool.QueuedNow() == 1);
        std::string kept = "still here";
        auto third = [kept]() { return static_cast<int>(kept.size()); };
        std::future<int> refused = pool.TryLaunch(third);
        assert(!refused.valid());
        assert(third() == static_cast<int>(kept.size())); // not moved from
        gate.Open();
        assert(busy.get() == 1);
        assert(queued.get() == 2);
        ThinkPool::Stats const stats = pool.TakeStats();
        assert(stats.launched == 2);
        assert(stats.refused == 1);
        assert(stats.queuedMax == 1);
        pool.Stop();
    }

    // Stop: the running job finishes and delivers, the queued ones are dropped
    // (their futures report broken_promise, never hang), later launches are
    // refused. Stop twice is harmless. Start again works.
    {
        ThinkPool pool;
        pool.Start(1, 8, false);
        Gate gate;
        std::atomic<bool> started{ false };
        auto blocker = [&]() { started = true; gate.Wait(); return 7; };
        std::future<int> running = pool.TryLaunch(blocker);
        WaitUntil([&] { return started.load(); });
        std::vector<std::future<int>> queued;
        for (int i = 0; i < 3; ++i)
        {
            auto job = [i]() { return i; };
            queued.push_back(pool.TryLaunch(job));
        }
        std::thread stopper([&] { pool.Stop(); });
        // Stop waits for the running job; let it finish.
        std::this_thread::sleep_for(20ms);
        gate.Open();
        stopper.join();
        assert(running.get() == 7);
        for (std::future<int>& f : queued)
        {
            bool broken = false;
            try
            {
                f.get();
            }
            catch (std::future_error const& e)
            {
                broken = e.code() == std::future_errc::broken_promise;
            }
            assert(broken);
        }
        assert(pool.TakeStats().dropped == 3);
        auto late = []() { return 0; };
        assert(!pool.TryLaunch(late).valid());
        pool.Stop();

        pool.Start(2, 8, false);
        auto again = []() { return 42; };
        std::future<int> f = pool.TryLaunch(again);
        assert(f.valid() && f.get() == 42);
        pool.Stop();
    }

    // An unread future of an unfinished job is destroyed at once (no wait), the
    // way a bot logging out drops its pending search. The job still runs out.
    {
        ThinkPool pool;
        pool.Start(1, 4, false);
        Gate gate;
        std::atomic<bool> finished{ false };
        {
            auto slow = [&]() { gate.Wait(); finished = true; return 0; };
            std::future<int> f = pool.TryLaunch(slow);
            auto const before = std::chrono::steady_clock::now();
            f = std::future<int>(); // drop it unread
            assert(std::chrono::steady_clock::now() - before < 100ms);
        }
        gate.Open();
        WaitUntil([&] { return finished.load(); });
        pool.Stop();
    }

    // A job that throws hands the exception to its future and the worker lives on.
    {
        ThinkPool pool;
        pool.Start(1, 4, false);
        auto bad = []() -> int { throw std::runtime_error("bad snapshot"); };
        std::future<int> f = pool.TryLaunch(bad);
        bool threw = false;
        try
        {
            f.get();
        }
        catch (std::runtime_error const&)
        {
            threw = true;
        }
        assert(threw);
        auto good = []() { return 5; };
        std::future<int> g = pool.TryLaunch(good);
        assert(g.get() == 5);
        pool.Stop();
    }

    // Many producers at once (TryLaunch from any thread), results all correct,
    // stats add up: launched + refused = asked, ran = launched.
    {
        ThinkPool pool;
        pool.Start(3, 64, false);
        constexpr int kProducers = 6;
        constexpr int kEach = 500;
        std::atomic<int> accepted{ 0 };
        std::atomic<int> refusedCount{ 0 };
        std::atomic<long long> sum{ 0 };
        std::vector<std::thread> producers;
        for (int p = 0; p < kProducers; ++p)
        {
            producers.emplace_back([&, p] {
                std::vector<std::future<int>> mine;
                for (int i = 0; i < kEach; ++i)
                {
                    int const value = p * kEach + i;
                    auto job = [value]() { return value; };
                    std::future<int> f = pool.TryLaunch(job);
                    if (f.valid())
                    {
                        ++accepted;
                        mine.push_back(std::move(f));
                    }
                    else
                    {
                        ++refusedCount;
                        sum += job(); // the caller's own fallback
                    }
                }
                for (std::future<int>& f : mine)
                    sum += f.get();
            });
        }
        for (std::thread& t : producers)
            t.join();
        long long const n = kProducers * kEach;
        assert(sum.load() == n * (n - 1) / 2);
        // A future is ready a moment before its worker books the run.
        ThinkPool::Stats stats;
        WaitUntil([&] {
            ThinkPool::Stats const s = pool.TakeStats();
            stats.launched += s.launched;
            stats.refused += s.refused;
            stats.ran += s.ran;
            stats.queuedMax = std::max(stats.queuedMax, s.queuedMax);
            return stats.ran == static_cast<uint64_t>(accepted.load());
        });
        assert(stats.launched == static_cast<uint64_t>(accepted.load()));
        assert(stats.refused == static_cast<uint64_t>(refusedCount.load()));
        assert(stats.queuedMax <= 64);
        pool.Stop();
    }

    // Stats: wait and run time are measured, TakeStats resets them.
    {
        ThinkPool pool;
        pool.Start(1, 4, false);
        auto sleeper = []() { std::this_thread::sleep_for(5ms); return 0; };
        std::future<int> f = pool.TryLaunch(sleeper);
        f.get();
        WaitUntil([&] {
            ThinkPool::Stats s = pool.TakeStats();
            if (s.ran == 0)
                return false;
            assert(s.runUsMax >= 4000);
            assert(s.runUsSum >= s.runUsMax);
            return true;
        });
        ThinkPool::Stats const empty = pool.TakeStats();
        assert(empty.ran == 0 && empty.launched == 0 && empty.runUsMax == 0);
        pool.Stop();
    }

    std::puts("test_think_pool: all checks passed");
    return 0;
}
