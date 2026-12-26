// Standalone test for the slow turn line's rules (ai/playerbot/SlowTurnNote.h).
// Covers: no line under kSlowTurnUs; between it and kSlowTurnAlwaysUs only when the
// one-a-second limit allows; at or over kSlowTurnAlwaysUs always; the part timers add
// to the turn's note; a route plan inside a plan counts once; the jump part and its kinds.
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

int main()
{
    TestTurnLineWanted();
    TestLineDue();
    TestPartTimers();
    TestJumpPart();
    std::printf("slow turn note: %d checks passed\n", checks);
    return 0;
}
