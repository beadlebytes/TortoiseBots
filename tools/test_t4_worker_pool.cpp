// Tests for runtime/T4WorkerPool.h (T4.2: the parallel bot phase's pool).
//
// Build: cl /EHsc /std:c++17 tools/test_t4_worker_pool.cpp

#include "../runtime/T4WorkerPool.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

using TortoiseBots::T4::WorkerPool;

// Every index runs exactly once, across runners, for many passes in a row (the pool is reused every tick).
static void TestEachIndexOnce()
{
    WorkerPool pool(3);
    CHECK(pool.Runners() == 4);
    for (int pass = 0; pass < 200; ++pass)
    {
        std::size_t const count = static_cast<std::size_t>(pass % 37);
        std::vector<std::atomic<int>> hits(count);
        for (auto& h : hits)
            h.store(0);
        std::size_t const ran = pool.Run(count,
            [&](unsigned slot, std::size_t index)
            {
                CHECK(slot < 4);
                hits[index].fetch_add(1);
            },
            [] { return true; });
        CHECK(ran == count);
        for (auto& h : hits)
            CHECK(h.load() == 1);
    }
}

// Several runners work at once: a job that waits for a second one to start only finishes if two run together.
static void TestRunsInParallel()
{
    WorkerPool pool(3);
    std::atomic<int> inside{0};
    std::atomic<int> maxInside{0};
    std::set<unsigned> slots;
    std::mutex slotsLock;
    pool.Run(8,
        [&](unsigned slot, std::size_t)
        {
            int const now = inside.fetch_add(1) + 1;
            int seen = maxInside.load();
            while (now > seen && !maxInside.compare_exchange_weak(seen, now)) {}
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            inside.fetch_sub(1);
            std::lock_guard<std::mutex> guard(slotsLock);
            slots.insert(slot);
        },
        [] { return true; });
    CHECK(maxInside.load() >= 2);
    CHECK(slots.size() >= 2);
}

// keepGoing false starts nothing; a budget that runs out stops new batches and Run reports how many ran.
static void TestKeepGoing()
{
    WorkerPool pool(3);
    std::atomic<int> runs{0};
    CHECK(pool.Run(10, [&](unsigned, std::size_t) { runs.fetch_add(1); }, [] { return false; }) == 0);
    CHECK(runs.load() == 0);

    std::atomic<int> budget{5};
    std::size_t const ran = pool.Run(100,
        [&](unsigned, std::size_t) { runs.fetch_add(1); },
        [&] { return budget.fetch_sub(1) > 0; });
    CHECK(ran == static_cast<std::size_t>(runs.load()));
    CHECK(ran >= 1 && ran <= 5);
}

// A pool with no threads runs everything on the caller, in order.
static void TestCallerOnly()
{
    WorkerPool pool(0);
    CHECK(pool.Runners() == 1);
    std::vector<std::size_t> order;
    pool.Run(5, [&](unsigned slot, std::size_t index) { CHECK(slot == 0); order.push_back(index); }, [] { return true; });
    CHECK(order == (std::vector<std::size_t>{0, 1, 2, 3, 4}));
    CHECK(pool.Run(0, [&](unsigned, std::size_t) { CHECK(false); }, [] { return true; }) == 0);
}

// A job that throws (on a pool thread or on the caller): Run finishes the batches already started, starts no new one,
// joins every runner, then rethrows the first exception on the caller; the pool runs the next Run normally.
static void TestJobThrows()
{
    for (int thrower = 0; thrower < 2; ++thrower)
    {
        WorkerPool pool(3);
        std::atomic<int> started{0}, finished{0};
        bool caught = false;
        try
        {
            pool.Run(200, [&](unsigned slot, std::size_t index)
            {
                ++started;
                // thrower 0: the caller's first job throws; thrower 1: the first job on a pool thread does.
                bool const throwHere = thrower == 0 ? slot == 0 : (slot != 0 && index < 50);
                if (throwHere)
                    throw std::runtime_error("job failed");
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                ++finished;
            }, [] { return true; });
        }
        catch (std::runtime_error const& e)
        {
            caught = std::string(e.what()) == "job failed";
        }
        CHECK(caught);
        // Every job that started either finished or threw, and the throw stopped the rest well short of 200.
        CHECK(finished.load() < started.load());
        CHECK(started.load() < 200);
        // Reusable: the next Run on the same pool runs every index.
        std::atomic<int> runs{0};
        CHECK(pool.Run(20, [&](unsigned, std::size_t) { ++runs; }, [] { return true; }) == 20);
        CHECK(runs.load() == 20);
    }
}

int main()
{
    TestEachIndexOnce();
    TestRunsInParallel();
    TestKeepGoing();
    TestCallerOnly();
    TestJobThrows();
    // The pool's destructor stops and joins its threads (every test above ends with one).
    std::printf("ok %d checks\n", checks);
    return 0;
}
