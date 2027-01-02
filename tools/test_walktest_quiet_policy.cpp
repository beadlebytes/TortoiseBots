// Tests for runtime/WalkTestQuietPolicy.h (2027-01-01: the quiet world of the walk test).
//
// Build: cl /EHsc /std:c++17 /Iruntime tools/test_walktest_quiet_policy.cpp

#include "../runtime/WalkTestQuietPolicy.h"

#include <cstdio>
#include <cstdlib>

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

using namespace TortoiseBots::WalkTestQuiet;

int main()
{
    // Off unless asked for; the number of wakes stays within its limits.
    CHECK(!Settings().on && !Clean(0, 4).on && Clean(1, 4).on);
    CHECK(Clean(1, 4).wakesPerTick == 4 && Clean(1, 0).wakesPerTick == 1 && Clean(1, -3).wakesPerTick == 1);
    CHECK(Clean(1, 1000).wakesPerTick == kMaxWakesPerTick);

    // The order of BorrowBot's passes: side and map, side, map, any.
    CHECK(LendRank(true, false) == kBestRank);
    CHECK(LendRank(true, false) < LendRank(false, false));
    CHECK(LendRank(false, false) < LendRank(true, true));
    CHECK(LendRank(true, true) < LendRank(false, true));
    CHECK(LendRank(false, true) < kNoRank);
    CHECK(SideFits(LendRank(true, false)) && SideFits(LendRank(false, false)));
    CHECK(!SideFits(LendRank(true, true)) && !SideFits(LendRank(false, true)) && !SideFits(kNoRank));
    for (bool sameMap : { false, true })
        for (bool wrongSide : { false, true })
            CHECK(BestRankOnMap(sameMap) <= LendRank(sameMap, wrongSide)); // the early test never skips a better bot

    // 10 walks to start at 4 wakes an update: 4, 4, 2.
    Settings const four = Clean(1, 4);
    WakeBudget budget;
    uint32_t left = 10, ticks = 0;
    uint32_t started[4] = {};
    do
    {
        budget.NewTick();
        while (left && budget.Take(four))
        {
            --left;
            ++started[ticks];
        }
        ++ticks;
    } while (budget.Wanted() && ticks < 4);
    CHECK(!left && ticks == 3 && started[0] == 4 && started[1] == 4 && started[2] == 2);
    // Just as many as the budget: nobody is left waiting, so the next look is the normal one.
    budget.NewTick();
    for (int i = 0; i < 4; ++i)
        CHECK(budget.Take(four));
    CHECK(!budget.Wanted());
    CHECK(!budget.Take(four) && budget.Wanted());

    // A run with nobody to walk ends, also over the turn of the clock; one with walkers never does.
    CHECK(!NobodyWalks(0, 1000, 1000 + kNobodyWalksMs - 1));
    CHECK(NobodyWalks(0, 1000, 1000 + kNobodyWalksMs));
    CHECK(!NobodyWalks(1, 1000, 1000 + 10 * kNobodyWalksMs));
    CHECK(!NobodyWalks(0, 0xFFFFFF00u, 100) && NobodyWalks(0, 0xFFFFFF00u, kNobodyWalksMs));

    Counts counts;
    counts.lent = 7;
    counts.wakes = 8;
    counts.missed = 2;
    Moment moment;
    moment.asked = 50;
    moment.walking = 49;
    moment.waiting = 120;
    moment.crowdAwake = 31;
    moment.owed = 1;
    CHECK(Line("end", counts, moment) ==
        "quiet=1 asked=50 walking=49 waiting=120 parkedLent=7 crowdAwake=31 wakes=8 missed=2 owed=1 at=end");

    CHECK(LinesGoOn(1000, 1000, 0) && LinesGoOn(1000, 1000 + kAfterMs - 1, 0) && !LinesGoOn(1000, 1000 + kAfterMs, 0));
    CHECK(LinesGoOn(1000, 1000 + 3 * kAfterMs, 1)); // never silent while a bot is owed

    std::printf("walktest quiet policy: %d checks passed\n", checks);
    return 0;
}
