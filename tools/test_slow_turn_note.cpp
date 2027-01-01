// Standalone test for the slow turn line's rules (ai/playerbot/SlowTurnNote.h).
// Covers: no line under kSlowTurnUs; between it and kSlowTurnAlwaysUs only when the
// one-a-second limit allows; at or over kSlowTurnAlwaysUs always; the part timers add
// to the turn's note; a route plan inside a plan counts once; the jump part and its kinds;
// the town spots and short walk part; the wait part: not known, more run time than turn time, the largest numbers.
//
// Build and run:
//   cl /std:c++17 /W4 /EHsc tools/test_slow_turn_note.cpp   (or g++ -std=c++17 -Wall -Wextra)
//   test_slow_turn_note

#include "../ai/playerbot/SlowTurnNote.h"

#include <cstdio>
#include <cstdlib>

using namespace ai::slowturn;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

static void TestTurnLineWanted()
{
    CHECK(kSlowTurnUs < kSlowTurnAlwaysUs);
    CHECK(!TurnLineWanted(0, true));
    CHECK(!TurnLineWanted(kSlowTurnUs - 1, true));
    CHECK(TurnLineWanted(kSlowTurnUs, true));
    CHECK(!TurnLineWanted(kSlowTurnUs, false));
    CHECK(!TurnLineWanted(kSlowTurnAlwaysUs - 1, false));
    CHECK(TurnLineWanted(kSlowTurnAlwaysUs, false));
    CHECK(TurnLineWanted(kSlowTurnAlwaysUs, true));
    CHECK(TurnLineWanted(10 * kSlowTurnAlwaysUs, false));
}

static void TestLineDue()
{
    std::atomic<std::uint64_t> last{0};
    CHECK(LineDue(last, 5000000));
    CHECK(!LineDue(last, 5000000 + kLineGapUs - 1));
    CHECK(LineDue(last, 5000000 + kLineGapUs));
}

static void TestPartTimers()
{
    TurnNote& note = Current();
    note = TurnNote();
    {
        PartTimer t(note.directTries, note.directUs);
    }
    {
        PartTimer t(note.nodeSearches, note.nodeSearchUs);
    }
    {
        PartTimer t(note.nodeSearches, note.nodeSearchUs);
    }
    CHECK(note.directTries == 1);
    CHECK(note.nodeSearches == 2);
    CHECK(note.startWalks == 0);
    {
        RoutePlanTimer outer;
        CHECK(note.routeDepth == 1);
        {
            RoutePlanTimer inner;
            CHECK(note.routeDepth == 2);
        }
        CHECK(note.routePlans == 0); // the inner plan is part of the outer one
    }
    CHECK(note.routeDepth == 0);
    CHECK(note.routePlans == 1);
    {
        RoutePlanTimer second;
    }
    CHECK(note.routePlans == 2);
    note = TurnNote();
}

static void TestJumpPart()
{
    CHECK(std::string(JumpKind("random", false)) == "random");
    CHECK(std::string(JumpKind("r", false)) == "random");
    CHECK(std::string(JumpKind("chase", false)) == "chase");
    CHECK(std::string(JumpKind("follow", false)) == "follow");
    CHECK(std::string(JumpKind("travel", false)) == "travel");
    CHECK(std::string(JumpKind("hop", false)) == "hop");
    CHECK(std::string(JumpKind("bg objective", true)) == "position");
    CHECK(std::string(JumpKind("", false)) == "plain");

    TurnNote note;
    CHECK(JumpPart(note).empty()); // no jump tried
    JumpTimer::Note(note, "random", 0);
    CHECK(JumpPart(note) == ", jump 1 (0 ms, slowest random 0 ms): sight 0 (0 ms), path checks 0 (0 ms)");
    JumpTimer::Note(note, "chase", 58000);
    JumpTimer::Note(note, "travel", 3000);
    note.jumpSights = 900;
    note.jumpSightUs = 40000;
    note.jumpPaths = 30;
    note.jumpPathUs = 15000;
    CHECK(JumpPart(note) == ", jump 3 (61 ms, slowest chase 58 ms): sight 900 (40 ms), path checks 30 (15 ms)");

    Current() = TurnNote();
    {
        JumpTimer t("follow");
    }
    CHECK(Current().jumps == 1 && std::string(Current().jumpKind) == "follow");
    Current() = TurnNote();
}

static void TestWanderPart()
{
    TurnNote note;
    CHECK(WanderPart(note).empty());
    note.cityRoutines = 1;
    CHECK(WanderPart(note) == ", town spots 0 (0 ms), short walk 0 tries (0 ms)");
    note.citySpots = 3;
    note.cityUs = 12999;
    note.wanders = 1;
    note.wanderTries = 4;
    note.wanderUs = 88000;
    CHECK(WanderPart(note) == ", town spots 3 (12 ms), short walk 4 tries (88 ms)");
}

static void TestWaitPart()
{
    TurnNote note;
    TurnWaits waits;
    CHECK(WaitPart(note, waits) == ", ran ?, waited ?: server log 0 (0 ms), bot log 0 (0 ms), module locks (0 ms), "
        "map square lock 0 (0 ms), map squares read 0 (0 ms)");
    waits.turnUs = 677000;
    waits.ranUs = 7000;
    waits.logs = 2;
    waits.logUs = 630000;
    waits.moduleLockUs = 30000;
    waits.tileLocks = 1;
    waits.tileLockUs = 3000;
    waits.mapLoads = 5;
    waits.mapLoadUs = 6000;
    note.botLogs = 4;
    note.botLogUs = 1000;
    CHECK(WaitPart(note, waits) == ", ran 7 ms, waited 670 ms: server log 2 (630 ms), bot log 4 (1 ms), "
        "module locks (30 ms), map square lock 1 (3 ms), map squares read 5 (6 ms)");
    waits.ranUs = 677500; // the two clocks may differ a little: never a negative wait
    CHECK(WaitPart(note, waits).find("waited 0 ms") != std::string::npos);
    // The largest numbers fit.
    std::uint64_t const big = 4294967295ull * 1000;
    waits = TurnWaits();
    waits.turnUs = big;
    waits.ranUs = 0;
    waits.logs = waits.tileLocks = waits.mapLoads = note.botLogs = 4294967295u;
    waits.logUs = waits.moduleLockUs = waits.tileLockUs = waits.mapLoadUs = note.botLogUs = big;
    CHECK(WaitPart(note, waits).find("map squares read 4294967295 (4294967295 ms)") != std::string::npos);
}

int main()
{
    TestTurnLineWanted();
    TestLineDue();
    TestPartTimers();
    TestJumpPart();
    TestWanderPart();
    TestWaitPart();
    std::printf("slow turn note: %d checks passed\n", checks);
    return 0;
}
