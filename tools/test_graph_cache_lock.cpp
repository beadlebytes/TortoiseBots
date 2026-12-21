// Standalone test for the travel-graph cache lock (runtime/GraphCacheLock.h).
// Covers: off a PoolScope, ReadHold/Pause/Breathe do nothing and WriteLock takes the lock; ReadHold nests and holds
// shared; Pause drops and retakes the hold; a nested WriteLock does not deadlock; a pool thread's WriteLock never
// waits on its own hold; a writer waits only while a pool hold lasts, and Breathe lets it in; a new hold waits for a
// waiting writer; the scratch generation moves on each outermost PoolScope and ReadHold; RoutesLock is shared/exclusive
// and counts its waits.
//
// Build and run:
//   cl /std:c++17 /W4 /EHsc tools/test_graph_cache_lock.cpp   (or g++ -std=c++17 -Wall -Wextra -pthread)
//   test_graph_cache_lock

#include "../runtime/GraphCacheLock.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

using namespace TortoiseBots::GraphCache;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

static void SleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

// Asked from another thread: the standard leaves a try_lock by the thread that owns the mutex undefined.
static bool OtherCanLock(bool exclusive)
{
    bool got = false;
    std::thread([&]
    {
        if (exclusive ? Mutex().try_lock() : Mutex().try_lock_shared())
        {
            got = true;
            if (exclusive)
                Mutex().unlock();
            else
                Mutex().unlock_shared();
        }
    }).join();
    return got;
}

static void ResetStats()
{
    Stats& s = GetStats();
    s.writes = 0; s.contended = 0; s.waitUs = 0; s.waitMaxUs = 0; s.poolRefused = 0;
    s.scratchPaths = 0; s.holds = 0; s.holdMaxUs = 0; s.breathes = 0;
    s.routeFills = 0; s.routeContended = 0; s.routeWaitMaxUs = 0;
    s.waitSlow = 0; s.holdWaitMaxUs = 0; s.holdWaitSlow = 0; s.unheldReads = 0;
    s.manageCalls = 0; s.manageMisses = 0;
}

static void TestOffPool()
{
    ResetStats();
    CHECK(!InPool());
    {
        ReadHold hold;
        CHECK(!ReadHeld());
        Pause pause;
        CHECK(!ReadHeld());
        Breathe(1);
    }
    CHECK(GetStats().holds == 0);
    {
        WriteLock lock;
        CHECK(lock.locked());
        CHECK(!OtherCanLock(false));
        {
            WriteLock nested; // reentrant: no deadlock
            CHECK(nested.locked());
        }
        CHECK(!OtherCanLock(false)); // the outer lock is still held
    }
    CHECK(OtherCanLock(true));
    CHECK(GetStats().writes == 1);
    CHECK(GetStats().contended == 0);
}

static void TestPoolHold()
{
    ResetStats();
    std::uint32_t const gen0 = PoolGeneration();
    {
        PoolScope pool;
        CHECK(InPool());
        CHECK(PoolGeneration() != gen0);
        std::uint32_t const gen1 = PoolGeneration();
        {
            PoolScope inner; // nested: same job, same scratch
            CHECK(PoolGeneration() == gen1);
        }
        CHECK(PoolGeneration() == gen1);
        {
            ReadHold hold; // outermost hold: a new scratch (a node may have been freed since the last one)
            CHECK(ReadHeld());
            std::uint32_t const gen2 = PoolGeneration();
            CHECK(gen2 != gen1);
            {
                ReadHold nested; // nested: same scratch
                CHECK(ReadHeld());
                CHECK(PoolGeneration() == gen2);
            }
            CHECK(PoolGeneration() == gen2);
            CHECK(ReadHeld());
            {
                Pause pause;
                CHECK(!ReadHeld());
                CHECK(OtherCanLock(true)); // nothing holds it during the pause
                {
                    Pause nestedPause;
                    CHECK(!ReadHeld());
                }
                CHECK(!ReadHeld());
            }
            CHECK(ReadHeld());
            {
                WriteLock refused; // a pool job's write never waits on its own hold
                CHECK(!refused.locked());
            }
            CHECK(GetStats().poolRefused == 1);
            CHECK(!OtherCanLock(true)); // still held shared
            CHECK(OtherCanLock(false));
        }
        CHECK(!ReadHeld());
        CHECK(OtherCanLock(true));
    }
    CHECK(!InPool());
    CHECK(PoolGeneration() != gen0);
    CHECK(GetStats().holds == 2); // before and after the pause
}

// A pool reader holds for 30 ms; an owner writer starts after 5 ms and has to wait for the end of the hold.
static void TestWriterWaitsForHold()
{
    ResetStats();
    std::atomic<bool> holding{false};
    std::thread reader([&]
    {
        PoolScope pool;
        ReadHold hold;
        holding = true;
        SleepMs(30);
    });
    while (!holding)
        std::this_thread::yield();
    SleepMs(5);
    std::uint64_t const start = NowUs();
    {
        WriteLock lock;
        CHECK(lock.locked());
    }
    std::uint64_t const waited = NowUs() - start;
    reader.join();
    CHECK(GetStats().contended == 1);
    CHECK(waited >= 10000);
    CHECK(GetStats().waitMaxUs >= 10000);
}

// A pool reader loops for 300 ms calling Breathe(1): a writer waits only until the next Breathe, not the whole loop.
static void TestBreatheLetsWriterIn()
{
    ResetStats();
    std::atomic<bool> holding{false};
    std::atomic<bool> stop{false};
    std::thread reader([&]
    {
        PoolScope pool;
        ReadHold hold;
        holding = true;
        std::uint64_t const until = NowUs() + 300000;
        while (!stop && NowUs() < until)
        {
            Breathe(1);
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
    });
    while (!holding)
        std::this_thread::yield();
    SleepMs(5);
    for (int i = 0; i < 20; ++i)
    {
        WriteLock lock;
        CHECK(lock.locked());
    }
    stop = true;
    reader.join();
    CHECK(GetStats().writes == 20);
    CHECK(GetStats().breathes >= 1);
    // Bounded by a Breathe period (0.1 ms sleep + scheduling), far under the 300 ms the hold would last.
    CHECK(GetStats().waitMaxUs < 50000);
}

// While a writer waits, a new pool hold waits for it (writer priority), so readers taking turns cannot starve it.
static void TestNewHoldWaitsForWriter()
{
    ResetStats();
    std::atomic<bool> firstHolding{false};
    std::atomic<bool> writerDone{false};
    std::atomic<bool> secondSawWriterDone{false};
    std::thread first([&]
    {
        PoolScope pool;
        ReadHold hold;
        firstHolding = true;
        SleepMs(20);
    });
    while (!firstHolding)
        std::this_thread::yield();
    std::thread writer([&]
    {
        WriteLock lock;
        writerDone = true;
    });
    while (WritersWaiting().load() == 0 && !writerDone)
        std::this_thread::yield();
    std::thread second([&]
    {
        PoolScope pool;
        ReadHold hold; // starts while the writer waits: must come after it
        secondSawWriterDone = writerDone.load();
    });
    first.join();
    writer.join();
    second.join();
    CHECK(secondSawWriterDone);
    // The writer waited out the first hold (about 20 ms), and the second hold waited out both.
    CHECK(GetStats().waitSlow >= 1);
    CHECK(GetStats().holdWaitSlow >= 1);
    CHECK(GetStats().holdWaitMaxUs > kSlowWaitUs);
}

// NoteRead: counts a pool read with no ReadHold, and nothing else.
static void TestNoteRead()
{
    ResetStats();
    NoteRead(); // off the pool
    CHECK(GetStats().unheldReads == 0);
    {
        PoolScope pool;
        {
            ReadHold hold;
            NoteRead();
            CHECK(GetStats().unheldReads == 0);
        }
        NoteRead(); // in the pool, between holds
        CHECK(GetStats().unheldReads == 1);
    }
    CHECK(GetStats().holdWaitSlow == 0); // an uncontended hold
}

// RoutesLock: shared lets another shared in and keeps an exclusive out; exclusive keeps both out; a wait is counted.
static bool OtherCanRoutes(bool exclusive)
{
    bool got = false;
    std::thread([&]
    {
        if (exclusive ? RoutesMutex().try_lock() : RoutesMutex().try_lock_shared())
        {
            got = true;
            if (exclusive)
                RoutesMutex().unlock();
            else
                RoutesMutex().unlock_shared();
        }
    }).join();
    return got;
}

static void TestRoutesLock()
{
    ResetStats();
    {
        RoutesLock shared(false);
        CHECK(OtherCanRoutes(false));
        CHECK(!OtherCanRoutes(true));
        CHECK(OtherCanLock(true)); // a leaf lock: the cache lock is untouched
    }
    {
        RoutesLock exclusive(true);
        CHECK(!OtherCanRoutes(false));
        CHECK(!OtherCanRoutes(true));
    }
    CHECK(OtherCanRoutes(true));
    CHECK(GetStats().routeContended == 0);
    // A reader waits for a fill that lasts 20 ms.
    std::atomic<bool> filling{false};
    std::thread filler([&]
    {
        RoutesLock exclusive(true);
        filling = true;
        SleepMs(20);
    });
    while (!filling)
        std::this_thread::yield();
    {
        RoutesLock shared(false);
    }
    filler.join();
    CHECK(GetStats().routeContended == 1);
    CHECK(GetStats().routeWaitMaxUs >= 5000);
    // Off a PoolScope it works the same (any thread may fill).
    CHECK(!InPool());
}

// Many readers and writers at once, with a value only writers change: readers never see a torn pair.
static void TestStress()
{
    ResetStats();
    std::uint64_t a = 0, b = 0;
    std::atomic<bool> torn{false};
    std::atomic<bool> stop{false};
    std::thread readers[3];
    for (auto& t : readers)
        t = std::thread([&]
        {
            PoolScope pool;
            while (!stop)
            {
                ReadHold hold;
                for (int i = 0; i < 200; ++i)
                {
                    Breathe(16);
                    if (a != b)
                        torn = true;
                }
                if (a != b)
                    torn = true;
                Pause pause;
            }
        });
    std::thread writers[2];
    for (auto& t : writers)
        t = std::thread([&]
        {
            for (int i = 0; i < 2000; ++i)
            {
                WriteLock lock;
                ++a;
                ++b;
            }
        });
    for (auto& t : writers)
        t.join();
    stop = true;
    for (auto& t : readers)
        t.join();
    CHECK(!torn);
    CHECK(a == 4000 && b == 4000);
    CHECK(GetStats().writes == 4000);
}

int main()
{
    TestOffPool();
    TestPoolHold();
    TestWriterWaitsForHold();
    TestBreatheLetsWriterIn();
    TestNewHoldWaitsForWriter();
    TestNoteRead();
    TestRoutesLock();
    TestStress();
    std::printf("test_graph_cache_lock: %d checks passed\n", checks);
    return 0;
}
