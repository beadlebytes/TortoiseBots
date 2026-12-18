// test_bot_park_policy: runtime/BotParkPolicy.h (`.bot make ... park`, R113).
#include "BotParkPolicy.h"

#include <cstdio>
#include <cstdlib>
#include <string>

using namespace TortoiseBots;
using namespace TortoiseBots::BotPark;

static int g_checks = 0;
#define CHECK(cond) do { \
    ++g_checks; \
    if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); std::exit(1); } \
} while (0)

// Idle or passive and unbound: held. A fight, a death or a teleport: its turn.
static void TestHoldsUntilBound()
{
    CHECK(Decide(false, false, 0, TurnSituation::Normal) == Verdict::Hold);
    CHECK(Decide(false, false, 30000, TurnSituation::Passive) == Verdict::Hold);
    CHECK(Decide(false, false, 1000, TurnSituation::Combat) == Verdict::RunTurn);
    CHECK(Decide(false, false, 1000, TurnSituation::Dead) == Verdict::RunTurn);
    CHECK(Decide(false, false, 1000, TurnSituation::Teleport) == Verdict::RunTurn);
}

// The bind (a group) or a run ends it, a fight or not; so does the time cap.
static void TestEnds()
{
    CHECK(Decide(true, false, 1000, TurnSituation::Normal) == Verdict::Bound);
    CHECK(Decide(false, true, 1000, TurnSituation::Normal) == Verdict::Bound);
    CHECK(Decide(true, false, 1000, TurnSituation::Combat) == Verdict::Bound);
    CHECK(Decide(false, false, kParkMaxMs - 1, TurnSituation::Normal) == Verdict::Hold);
    CHECK(Decide(false, false, kParkMaxMs, TurnSituation::Normal) == Verdict::TimedOut);
    CHECK(Decide(false, false, kParkMaxMs, TurnSituation::Combat) == Verdict::TimedOut);
    CHECK(Decide(true, false, kParkMaxMs, TurnSituation::Normal) == Verdict::Bound); // bound wins
    CHECK(std::string(ReleaseWhy(Verdict::Bound)) == "bound");
    CHECK(std::string(ReleaseWhy(Verdict::TimedOut)) == "timed out");
}

int main()
{
    TestHoldsUntilBound();
    TestEnds();
    std::printf("test_bot_park_policy: %d checks passed\n", g_checks);
    return 0;
}
