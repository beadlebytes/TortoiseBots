// The "trips out of time" line: what counts as running out, and that roads and others stay apart.
//   cl /EHsc /std:c++17 /I. tools\test_trip_clock_policy.cpp
#include "../ai/playerbot/policy/travel/TripClockPolicy.h"

#include <cstdio>

static int fails = 0, checks = 0;
#define CHECK(c) do { ++checks; if (!(c)) { ++fails; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

using namespace ai::TripClock;

int main()
{
    CHECK(Shortens(1000, 60000));    // dropped on purpose
    CHECK(!Shortens(63000, 60000));  // a wait for a group member adds time
    CHECK(!Shortens(60000, 60000));
    CHECK(!Shortens(1000, -5));      // it had run out already
    CHECK(!Shortens(3600000, 60000));

    Stats stats;
    Count(stats, true, kOutOfTime);
    Count(stats, true, kArrived);
    Count(stats, true, kArrived);
    Count(stats, false, kOutOfTime);
    Count(stats, false, kOutOfTime);
    Count(stats, false, kOutOfTime);
    Count(stats, false, kCutShort);
    CHECK(TakeLine(stats, 300) ==
        "trips out of time (300 s): over a road 1, arrived 2, cut short 0; others 3, arrived 0, cut short 1");
    CHECK(TakeLine(stats, 301) ==
        "trips out of time (301 s): over a road 0, arrived 0, cut short 0; others 0, arrived 0, cut short 0");

    std::printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
