// Standalone test for the time limit of a short move's legs
// (ai/playerbot/policy/travel/MoveLegPolicy.h, AiPlayerbot.MoveLegBudgetMs).
// Covers: 0 = never stops; the first leg is always finished; a leg that arrives is not "stopped early"; a walk with
// no Scope open (a reach check) never stops and is not counted; the log line prints all fields also when 0.
//
// Build and run:
//   cl /std:c++17 /W4 /EHsc tools/test_move_leg.cpp   (or g++ -std=c++17 -Wall -Wextra)
//   test_move_leg

#include "../ai/playerbot/policy/travel/MoveLegPolicy.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

using namespace ai::moveleg;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

static bool Has(std::string const& line, char const* text) { return line.find(text) != std::string::npos; }

static void TestStopAfterLeg()
{
    CHECK(!StopAfterLeg(0, 1000000, 5));     // no limit
    CHECK(!StopAfterLeg(8000, 1000000, 0));  // no leg yet: the first is never cut
    CHECK(StopAfterLeg(8000, 9000, 1));      // the first leg used it all: stop after it, not before
    CHECK(!StopAfterLeg(8000, 7999, 3));
    CHECK(StopAfterLeg(8000, 8000, 3));
}

// Walks up to 40 legs of legUs each on a made-up clock; returns the legs done.
static uint32_t Walk(uint64_t legUs, uint32_t legsToGoal)
{
    Scope scope;
    uint64_t now = NowUs();
    for (uint32_t leg = 1; leg <= 40; ++leg)
    {
        now += legUs;
        bool const arrived = leg == legsToGoal;
        if (scope.OnLeg(now, arrived) || arrived)
            return leg;
    }
    return 40;
}

static void TestWalks()
{
    TakeLine();
    BudgetMs().store(0);
    CHECK(Walk(5000, 100) == 40);            // off: all legs, as before
    CHECK(Has(TakeLine(), "budgetMs=0 walks=1 "));

    BudgetMs().store(8);
    CHECK(Walk(50000, 100) == 1);            // one very slow leg is still finished
    CHECK(Walk(3000, 100) == 3);             // 3, 6, 9 ms: stops after the third
    std::string line = TakeLine();
    CHECK(Has(line, "budgetMs=8 walks=2 "));
    CHECK(Has(line, "legsMax=3 "));
    CHECK(Has(line, "stoppedEarly=2"));

    CHECK(Walk(50000, 1) == 1);              // arrived past the limit: nothing was cut
    CHECK(Has(TakeLine(), "stoppedEarly=0"));
    BudgetMs().store(0);
}

static void TestNoScope()
{
    BudgetMs().store(1);
    CHECK(!Scope::LegDone(false));           // a reach check: no Scope, never stops
    {
        Scope outer;
        {
            Scope inner;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
        CHECK(Scope::LegDone(false));        // the outer walk is current again
    }
    CHECK(!Scope::LegDone(false));
    BudgetMs().store(0);
}

static void TestLineAtZero()
{
    TakeLine();
    CHECK(TakeLine() == "BOTPERF moveLegs: budgetMs=0 walks=0 legMaxMs=0.0 legsMax=0 walkMaxMs=0.0 stoppedEarly=0");
}

int main()
{
    TestStopAfterLeg();
    TestWalks();
    TestNoScope();
    TestLineAtZero();
    std::printf("move leg: %d checks passed\n", checks);
    return 0;
}
