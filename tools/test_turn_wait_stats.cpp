// Standalone regression test for the BOTPERF wait statistics
// (runtime/TurnWaitStats.h). Exercises the rules that must not regress: an
// empty window reports zeros, the average and maximum are exact, a
// percentile is never below the true value and at most one bucket above it,
// the tail past the last bucket reports the maximum, and Reset empties it.
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra tools/test_turn_wait_stats.cpp -o /tmp/test_turn_wait_stats
//   /tmp/test_turn_wait_stats

#include "../runtime/TurnWaitStats.h"

#include <cstdio>
#include <cstdlib>

using namespace TortoiseBots;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

static void TestEmptyWindowIsZero()
{
    TurnWaitStats stats;
    CHECK(stats.Count() == 0);
    CHECK(stats.AvgMs() == 0);
    CHECK(stats.MaxMs() == 0);
    CHECK(stats.PercentileMs(95) == 0);
}

static void TestAverageAndMaxAreExact()
{
    TurnWaitStats stats;
    stats.Add(100);
    stats.Add(300);
    stats.Add(800);
    CHECK(stats.Count() == 3);
    CHECK(stats.AvgMs() == 400);
    CHECK(stats.MaxMs() == 800);
}

static void TestPercentileSeesTheTail()
{
    // 90 turns on time, 10 turns 20 s late: the average says ~2 s, the p95
    // must say what the late bots lived through.
    TurnWaitStats stats;
    for (int i = 0; i < 90; ++i)
        stats.Add(0);
    for (int i = 0; i < 10; ++i)
        stats.Add(20000);
    CHECK(stats.AvgMs() == 2000);
    CHECK(stats.PercentileMs(50) == 0);
    CHECK(stats.PercentileMs(90) == 0);
    // 20000 falls in the (16000, 24000] bucket; capped at the maximum seen.
    CHECK(stats.PercentileMs(95) == 20000);
    CHECK(stats.PercentileMs(100) == 20000);
}

static void TestPercentileIsNeverBelowTheTruth()
{
    // 1..1000 ms, one sample each: true p95 is 950.
    TurnWaitStats stats;
    for (uint32_t ms = 1; ms <= 1000; ++ms)
        stats.Add(ms);
    uint32_t const p95 = stats.PercentileMs(95);
    CHECK(p95 >= 950);
    CHECK(p95 <= 1000); // the bucket holding 950 ends at 1000
    uint32_t const p50 = stats.PercentileMs(50);
    CHECK(p50 >= 500);
    CHECK(p50 <= 600);
}

static void TestTailPastLastBucketReportsMax()
{
    TurnWaitStats stats;
    stats.Add(10);
    stats.Add(90000);
    CHECK(stats.PercentileMs(100) == 90000);
    CHECK(stats.PercentileMs(50) == 50);
}

static void TestSingleSample()
{
    TurnWaitStats stats;
    stats.Add(120);
    // Bucket bound is 200, capped at the maximum seen.
    CHECK(stats.PercentileMs(95) == 120);
    CHECK(stats.PercentileMs(1) == 120);
}

static void TestResetEmpties()
{
    TurnWaitStats stats;
    stats.Add(5000);
    stats.Reset();
    CHECK(stats.Count() == 0);
    CHECK(stats.MaxMs() == 0);
    CHECK(stats.PercentileMs(95) == 0);
}

int main()
{
    TestEmptyWindowIsZero();
    TestAverageAndMaxAreExact();
    TestPercentileSeesTheTail();
    TestPercentileIsNeverBelowTheTruth();
    TestTailPastLastBucketReportsMax();
    TestSingleSample();
    TestResetEmpties();
    std::printf("test_turn_wait_stats: %d checks passed\n", checks);
    return 0;
}
