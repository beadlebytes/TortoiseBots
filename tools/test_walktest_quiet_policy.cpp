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

    // Who walks: bots of the two sides, free and parked; one parked bot is woken at a time, by the budget. Every walk that
    // avoids the Alliance gets a Horde bot for as long as one is left, free or parked, however the wakes fall.
    for (int wakesPerTick : { 1, 4 })
        for (Avoid avoid : { Avoid::Alliance, Avoid::Horde, Avoid::Nobody })
        {
            Settings const s = Clean(1, wakesPerTick);
            int freeBots[2] = { 2, 3 }, parked[2] = { 5, 6 }; // [0] Alliance, [1] Horde
            int const wrong = avoid == Avoid::Alliance ? 0 : 1, right = 1 - wrong;
            Empties empties;
            WakeBudget wakes;
            int walkers = 0, updates = 0;
            bool parkedBeforeFree = false;
            while (walkers < 16 && ++updates < 100)
            {
                wakes.NewTick(); // never a new look: what was found empty stays so
                for (;;)
                {
                    int const fitBefore = freeBots[right] + parked[right], freeBefore = freeBots[0] + freeBots[1];
                    int from = -1; // the side taken
                    bool woken = false;
                    bool const found = FindWalker(empties, avoid, wakes, [&](Source source)
                    {
                        bool const fits = source == Source::FreeFits || source == Source::ParkedFits;
                        woken = source == Source::ParkedFits || source == Source::ParkedAny;
                        int* const bots = woken ? parked : freeBots;
                        if (woken && !wakes.Take(s))
                            return false;
                        from = bots[right] ? right : !fits && bots[wrong] ? wrong : -1;
                        if (from >= 0)
                            --bots[from];
                        else if (woken)
                            wakes.Untake();
                        return from >= 0;
                    });
                    if (!found)
                        break;
                    ++walkers;
                    if (avoid != Avoid::Nobody)
                        CHECK(from == right || !fitBefore);
                    else
                        parkedBeforeFree = parkedBeforeFree || (woken && freeBefore);
                }
                CHECK(walkers == 16 || wakes.Wanted()); // it stopped for the wakes of this update, for nothing else
            }
            CHECK(walkers == 16 && !parkedBeforeFree);
            CHECK(!freeBots[0] && !freeBots[1] && !parked[0] && !parked[1]);
        }
    // Nobody left for one side says nothing about the other, and a new look asks again.
    Empties none;
    none.Set(Source::ParkedFits, Avoid::Alliance);
    CHECK(none.Is(Source::ParkedFits, Avoid::Alliance) && !none.Is(Source::ParkedFits, Avoid::Horde));
    CHECK(!none.Is(Source::FreeFits, Avoid::Alliance) && !none.Is(Source::ParkedAny, Avoid::Alliance));
    none.Set(Source::FreeAny, Avoid::Horde);
    CHECK(none.Is(Source::FreeAny, Avoid::Alliance) && none.Is(Source::FreeAny, Avoid::Nobody));
    none = {};
    CHECK(!none.Is(Source::ParkedFits, Avoid::Alliance) && !none.Is(Source::FreeAny, Avoid::Horde));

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
