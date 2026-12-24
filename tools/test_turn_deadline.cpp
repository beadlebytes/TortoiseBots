// Standalone test for the pool-bot turn deadline
// (ai/playerbot/policy/travel/TurnDeadlinePolicy.h, AiPlayerbot.BotTurnDeadlineMs).
// Covers: Over() is false with no deadline, outside a YieldScope, and before
// the deadline; true once passed inside a scope; aborts count once per site per
// turn; the grace turn comes after 3 back-to-back aborts and any clean turn
// resets the streak; no follow-up after an abort or an overrun; TurnScope ends
// the turn on Finish or on scope exit; GraceScope sets and restores the grace flag;
// a grace turn has its own limit (BotTurnGraceMs) and a move search that runs out of it
// sets the target aside instead of asking for it again.
//
// Build and run:
//   cl /std:c++17 /W4 /EHsc tools/test_turn_deadline.cpp   (or g++ -std=c++17 -Wall -Wextra)
//   test_turn_deadline

#include "../ai/playerbot/policy/travel/TurnDeadlinePolicy.h"

#include <cstdio>
#include <cstdlib>

using namespace ai::turndeadline;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

static void TestOffWhenUnset()
{
    // Switch 0: no Begin, or Begin(0): never over, in or out of a scope.
    CHECK(!Over());
    {
        YieldScope scope;
        CHECK(!Over());
    }
    Begin(0);
    {
        YieldScope scope;
        CHECK(!Over());
    }
    CHECK(!End().aborted);
}

static void TestOverOnlyInScope()
{
    Begin(1); // long passed
    CHECK(!Over()); // no scope: group picks, GM commands, tools
    {
        YieldScope off(false);
        CHECK(!Over());
        YieldScope on;
        CHECK(Over());
    }
    CHECK(!Over());
    End();
    CHECK(!Over());

    Begin(NowUs() + 60ull * 1000 * 1000); // a minute ahead
    {
        YieldScope scope;
        CHECK(!Over());
    }
    End();
}

static void TestAbortCountsOncePerSite()
{
    Stats& s = TheStats();
    s.aborts[0] = 0; s.aborts[1] = 0; s.aborts[2] = 0;
    uint32_t const routeBefore = RouteAbortsSoFar();
    Begin(1);
    NoteAbort(AbortSite::Route);
    NoteAbort(AbortSite::Route);
    NoteAbort(AbortSite::Move);
    CHECK(RouteAbortsSoFar() == routeBefore + 2);
    CHECK(s.aborts[0].load() == 1);
    CHECK(s.aborts[1].load() == 0);
    CHECK(s.aborts[2].load() == 1);
    CHECK(End().aborted);
    // The next turn starts clean.
    Begin(1);
    CHECK(!End().aborted);
}

static void TestGraceAfterThree()
{
    uint8_t streak = 0;
    for (int i = 0; i < 3; ++i)
    {
        CHECK(!GraceTurn(streak));
        streak = NextStreak(streak, true, true);
    }
    CHECK(streak == 3);
    CHECK(GraceTurn(streak));
    // The grace turn runs uncapped and resets the streak.
    streak = NextStreak(streak, false, false);
    CHECK(streak == 0);
    CHECK(!GraceTurn(streak));
    // A clean capped turn resets too.
    streak = NextStreak(NextStreak(0, true, true), true, false);
    CHECK(streak == 0);
    // Saturates.
    CHECK(NextStreak(255, true, true) == 255);
}

static void TestFollowUps()
{
    CHECK(FollowUpAllowed(false, false));
    CHECK(!FollowUpAllowed(true, false));
    CHECK(!FollowUpAllowed(false, true));
    CHECK(!Overran(0, 999999999));
    CHECK(!Overran(20, 19999));
    CHECK(Overran(20, 20000));
}

static void TestTakeLineResets()
{
    TheStats().overrunNoFollowUp = 7;
    std::string const line = TakeLine(20);
    CHECK(line.find("overrunNoFollowUp=7") != std::string::npos);
    CHECK(line.find("ms=20") != std::string::npos);
    CHECK(TheStats().overrunNoFollowUp.load() == 0);
}

// RpgTargetYield: past the deadline the scoring stops with one scored target and goes on with none.
static void TestStopScoring()
{
    Begin(1); // long past
    CHECK(StopScoring(true, 1));
    CHECK(!StopScoring(true, 0));
    CHECK(!StopScoring(false, 1));
    CHECK(!InYieldScope()); // open for the check only
    CHECK(!End().aborted);  // not an abort
    Begin(NowUs() + 60000000);
    CHECK(!StopScoring(true, 1)); // in time
    End();
    CHECK(!StopScoring(true, 1)); // a turn without a deadline
    TheStats().rpgStops = 3;
    CHECK(TakeLine(20).find("rpgStops=3") != std::string::npos);
}

static void TestMoveAbortFlag()
{
    CHECK(!TakeMoveAbort());
    SetMoveAbort();
    CHECK(TakeMoveAbort());
    CHECK(!TakeMoveAbort()); // cleared on take
    CHECK(DeadlineMs().load() == 0); // off until the host reads the key (default 20)
    DeadlineMs().store(20);
    CHECK(DeadlineMs().load() == 20);
    DeadlineMs().store(0);
}

static void TestTurnScope()
{
    // No deadline: nothing armed, Finish says not aborted.
    {
        TurnScope turn(0);
        YieldScope scope;
        CHECK(!Over());
        CHECK(!turn.Finish().aborted);
    }
    // Deadline passed: an abort shows in Finish, and the thread is clear after.
    {
        TurnScope turn(1);
        {
            YieldScope scope;
            CHECK(Over());
            NoteAbort(AbortSite::Route);
        }
        CHECK(turn.Finish().aborted);
        CHECK(!turn.Finish().aborted); // second Finish: disarmed
    }
    {
        YieldScope scope;
        CHECK(!Over());
    }
    // Left without Finish (an exception path): the destructor ends the turn.
    {
        TurnScope turn(1);
    }
    {
        YieldScope scope;
        CHECK(!Over());
    }
    TakeLine(1);
}

static void TestGraceScope()
{
    // The slow turn line's grace flag: set for the scope, restored after it (nested too).
    CHECK(!GraceNow());
    {
        GraceScope grace(true);
        CHECK(GraceNow());
        {
            GraceScope inner(false);
            CHECK(!GraceNow());
        }
        CHECK(GraceNow());
    }
    CHECK(!GraceNow());
    {
        GraceScope off(false);
        CHECK(!GraceNow());
    }
    CHECK(!GraceNow());
}

static void TestGraceLimit()
{
    CHECK(GraceMs().load() == 0);                       // off until the adapter reads the key
    CHECK(StopAtUs(1000, 20, 30, true) == 21000);       // capped: the deadline
    CHECK(StopAtUs(1000, 20, 30, false) == 31000);      // grace: its own limit
    CHECK(StopAtUs(1000, 20, 0, false) == 0);           // 0 = a grace turn has no limit, as before
    CHECK(StopAtUs(1000, 0, 30, false) == 0);           // no deadline, so no turn is limited
    CHECK(StopAtUs(1000, 0, 30, true) == 0);

    // A capped turn that ran out: the same target is tried again.
    {
        TurnScope turn(1);                              // long past
        CHECK(!GraceRanOut());
        SetMoveSearchAbort();
        CHECK(TakeMoveAbortKind() == MoveAbort::Retry);
    }
    // A grace turn with no limit, or with time left, never sets a target aside.
    {
        GraceScope grace(true);
        TurnScope turn(0);
        CHECK(!GraceRanOut());
        SetMoveSearchAbort();
        CHECK(TakeMoveAbortKind() == MoveAbort::Retry);
    }
    {
        GraceScope grace(true);
        TurnScope turn(NowUs() + 60000000);
        CHECK(!GraceRanOut());
    }
    // A grace turn that ran out: set aside, once.
    {
        GraceScope grace(true);
        TurnScope turn(1);
        CHECK(GraceRanOut());
        SetMoveSearchAbort();
        CHECK(TakeMoveAbortKind() == MoveAbort::SetAside);
        CHECK(TakeMoveAbortKind() == MoveAbort::None);
        SetMoveAbort();                                 // a plan still on the pool is always tried again
        CHECK(TakeMoveAbortKind() == MoveAbort::Retry);
        SetMoveSearchAbort();
        CHECK(TakeMoveAbort());                         // the plain take sees both kinds
        CHECK(!TakeMoveAbort());
    }
    CHECK(!GraceRanOut());

    TakeLine(20);
    CHECK(TakeLine(20).find(" graceMs=0 graceRanOut=0 setAside=0") != std::string::npos); // printed also when 0
    GraceMs().store(30);
    TheStats().graceRanOut.fetch_add(2);
    NoteSetAside();
    CHECK(TakeLine(20).find(" graceMs=30 graceRanOut=2 setAside=1") != std::string::npos);
    CHECK(TakeLine(20).find(" graceMs=30 graceRanOut=0 setAside=0") != std::string::npos);
    GraceMs().store(0);
}

int main()
{
    TestGraceLimit();
    TestGraceScope();
    TestTurnScope();
    TestStopScoring();
    TestMoveAbortFlag();
    TestOffWhenUnset();
    TestOverOnlyInScope();
    TestAbortCountsOncePerSite();
    TestGraceAfterThree();
    TestFollowUps();
    TestTakeLineResets();
    std::printf("turn deadline: %d checks passed\n", checks);
    return 0;
}
