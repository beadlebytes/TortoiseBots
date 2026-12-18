// Standalone test for the PeelReaction measurement (runtime/PeelReactionPolicy.h).
//
// Build and run (from the repo root):
//   g++ -std=c++17 -Wall -Wextra tools/test_peel_reaction_policy.cpp -o /tmp/test_peel_reaction_policy
//   /tmp/test_peel_reaction_policy

#include "../runtime/PeelReactionPolicy.h"

#include <cstdio>
#include <cstdlib>

using namespace TortoiseBots::PeelReaction;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

static Sample On(std::uint64_t mob, const char* victim, bool healer, bool cloth, bool tank, float hp)
{
    Sample s;
    s.mob = mob;
    s.entry = 641;
    s.victim = victim;
    s.onHealer = healer;
    s.onCloth = cloth;
    s.onTank = tank;
    s.victimHpPct = hp;
    return s;
}

static void TestTakenOffHealer()
{
    Tracker t;
    std::vector<Event> out;
    Update(t, {On(1, "Whiteward", true, false, false, 90.0f)}, 500, out);
    CHECK(out.empty());
    CHECK(t.open.size() == 1);
    Update(t, {On(1, "Whiteward", true, false, false, 70.0f)}, 500, out);
    Update(t, {On(1, "Whiteward", true, false, false, 55.0f)}, 500, out);
    CHECK(out.empty());
    Update(t, {On(1, "Nightfury", false, false, true, 80.0f)}, 500, out);
    CHECK(out.size() == 1);
    CHECK(out[0].outcome == Outcome::Taken);
    CHECK(out[0].ms == 1500);
    CHECK(out[0].healer);
    CHECK(out[0].victim == "Whiteward");
    CHECK(out[0].hpStart == 90.0f);
    CHECK(out[0].hpLow == 55.0f); // the tank's own health never counts
    CHECK(Subject(out[0]) == "641 on Whiteward (healer)");
    CHECK(t.open.empty());
}

static void TestEndedWhenGone()
{
    Tracker t;
    std::vector<Event> out;
    Update(t, {On(2, "Kaela", false, true, false, 100.0f)}, 400, out);
    Update(t, {On(2, "Kaela", false, true, false, 30.0f)}, 400, out);
    Update(t, {}, 400, out); // the mob died, or Kaela did
    CHECK(out.size() == 1);
    CHECK(out[0].outcome == Outcome::Ended);
    CHECK(!out[0].healer);
    CHECK(out[0].ms == 800);
    CHECK(out[0].hpLow == 30.0f);
    CHECK(Subject(out[0]) == "641 on Kaela (cloth)");
    CHECK(std::string(OutcomeName(out[0].outcome)) == "ended");
}

static void TestOnlyHealerAndClothOpen()
{
    Tracker t;
    std::vector<Event> out;
    // A mob on the tank, and one on a rogue: neither opens a span.
    Update(t, {On(3, "Nightfury", false, false, true, 90.0f), On(4, "Silentrunner", false, false, false, 90.0f)},
        500, out);
    CHECK(t.open.empty());
    CHECK(out.empty());
}

static void TestSwitchKeepsFirstVictim()
{
    Tracker t;
    std::vector<Event> out;
    Update(t, {On(5, "Whiteward", true, false, false, 80.0f)}, 500, out);
    // It moves on to the mage: the span stays the healer's, still counting, the mage's health not mixed in.
    Update(t, {On(5, "Sorayahh", false, true, false, 20.0f)}, 500, out);
    // ... and to a rogue (not the tank): still open.
    Update(t, {On(5, "Silentrunner", false, false, false, 50.0f)}, 500, out);
    CHECK(out.empty());
    Update(t, {On(5, "Nightfury", false, false, true, 90.0f)}, 500, out);
    CHECK(out.size() == 1);
    CHECK(out[0].ms == 1500);
    CHECK(out[0].victim == "Whiteward");
    CHECK(out[0].hpLow == 80.0f);
}

static void TestReopensAfterTaken()
{
    Tracker t;
    std::vector<Event> out;
    Update(t, {On(6, "Whiteward", true, false, false, 90.0f)}, 500, out);
    Update(t, {On(6, "Nightfury", false, false, true, 90.0f)}, 500, out);
    CHECK(out.size() == 1);
    Update(t, {On(6, "Whiteward", true, false, false, 85.0f)}, 500, out);
    CHECK(t.open.size() == 1);
    CHECK(t.open.at(6).ms == 0);
    CHECK(t.open.at(6).hpStart == 85.0f);
}

static void TestFlushAndOrder()
{
    Tracker t;
    std::vector<Event> out;
    Update(t, {On(9, "Whiteward", true, false, false, 90.0f), On(7, "Kaela", false, true, false, 60.0f),
        On(8, "Sorayahh", false, true, false, 70.0f)}, 500, out);
    CHECK(t.open.size() == 3);
    Flush(t, out);
    CHECK(out.size() == 3);
    CHECK(out[0].victim == "Kaela");
    CHECK(out[1].victim == "Sorayahh");
    CHECK(out[2].victim == "Whiteward");
    CHECK(t.open.empty());
    // A repeat sample of one mob in a tick counts once.
    Update(t, {On(10, "Whiteward", true, false, false, 90.0f), On(10, "Whiteward", true, false, false, 10.0f)}, 500, out);
    CHECK(t.open.at(10).hpLow == 90.0f);
}

static void TestPct()
{
    CHECK(Pct(54.6f) == "55");
    CHECK(Pct(-3.0f) == "0");
    CHECK(Pct(100.4f) == "100");
}

int main()
{
    TestTakenOffHealer();
    TestEndedWhenGone();
    TestOnlyHealerAndClothOpen();
    TestSwitchKeepsFirstVictim();
    TestReopensAfterTaken();
    TestFlushAndOrder();
    TestPct();
    std::printf("test_peel_reaction_policy: %d checks passed\n", checks);
    return 0;
}
