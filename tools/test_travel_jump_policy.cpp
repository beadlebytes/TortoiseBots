// Standalone test for the R7 travel-jump policy.
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra tools/test_travel_jump_policy.cpp -o test_travel_jump_policy
//   ./test_travel_jump_policy

#include "../runtime/policy/movement/TravelJumpPolicy.h"

#include <cstdio>
#include <cstdlib>

using namespace ai::TravelJumpPolicy;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

static void TestJumpyShare()
{
    unsigned jumpy = 0;
    for (std::uint64_t g = 1; g <= 20000; ++g)
        if (IsJumpy(g, 2500))
            ++jumpy;
    CHECK(jumpy > 4600 && jumpy < 5400); // ~25%
    CHECK(IsJumpy(12345, 2500) == IsJumpy(12345, 2500));
    CHECK(!IsJumpy(7, 0));
    CHECK(IsJumpy(7, 10000));

    unsigned share = 0, both = 0;
    for (std::uint64_t g = 1; g <= 20000; ++g)
    {
        bool in = InRandomJumpShare(g, 0.5f);
        if (in)
            ++share;
        if (in && IsJumpy(g, 2500))
            ++both;
    }
    CHECK(share > 9500 && share < 10500); // ~50%
    CHECK(both > 2200 && both < 2800);    // independent of IsJumpy (~12.5%)
    CHECK(InRandomJumpShare(99, 0.5f) == InRandomJumpShare(99, 0.5f));
    CHECK(!InRandomJumpShare(7, 0.0f));
    CHECK(InRandomJumpShare(7, 1.0f));
}

static void TestPickAndTime()
{
    CHECK(Pick(100, 500, 0) == 100);
    CHECK(Pick(100, 500, 400) == 500);
    CHECK(Pick(100, 500, 401) == 100);
    CHECK(Pick(300, 200, 77) == 300);
    CHECK(Reached(1000, 1000));
    CHECK(!Reached(999, 1000));
    CHECK(Reached(5, 0xFFFFFFF0u));   // wrapped
    CHECK(!Reached(0xFFFFFFF0u, 5));
    CHECK(Until(900, 1000) == 100);
    CHECK(Until(1100, 1000) == 0);
}

static void TestStraightAhead()
{
    // facing east (0 rad)
    CHECK(StraightAhead(0.0f, 20.0f, 0.0f, 8.0f));
    CHECK(!StraightAhead(0.0f, 5.0f, 0.0f, 8.0f));          // too close
    CHECK(StraightAhead(0.0f, 20.0f, 5.0f, 8.0f));          // ~14 deg
    CHECK(!StraightAhead(0.0f, 20.0f, 6.0f, 8.0f));         // ~16.7 deg: corner
    CHECK(!StraightAhead(0.0f, -20.0f, 0.0f, 8.0f));        // behind
    // facing just under +pi, point just over -pi: wraps to a small angle
    CHECK(StraightAhead(3.1f, -20.0f, -0.5f, 8.0f));
    CHECK(MinAheadYd(false, 30.0f) == 8.0f);
    CHECK(MinAheadYd(true, 12.0f) == 15.0f);
    CHECK(MinAheadYd(true, 2.0f) == 8.0f);
}

static void TestGate()
{
    GateFacts f;
    CHECK(GateStop(f) == -1);
    f.moving = false;
    CHECK(GateStop(f) == StopNotMoving);
    f.playerNear = false;
    CHECK(GateStop(f) == StopNoPlayer);
    f.water = true;
    CHECK(GateStop(f) == StopWater);
    f.transport = true;
    CHECK(GateStop(f) == StopTransport);
    f.combat = true;
    CHECK(GateStop(f) == StopCombat);
    f.alive = false;
    CHECK(GateStop(f) == StopOther);
    CHECK(std::string(StopName(StopWater)) == "water");
    CHECK(std::string(StopName(StopOther)) == "other");
}

static void TestClock()
{
    BurstState s;
    s.dueAfterMs = 60000;
    std::uint32_t now = 1000;
    CHECK(!AdvanceClock(s, now, true)); // first sight banks nothing
    for (int i = 0; i < 59; ++i)
    {
        now += 1000;
        CHECK(!AdvanceClock(s, now, true));
    }
    CHECK(s.openMs == 59000);
    // gate closed: nothing banked, and the next open sight starts fresh
    now += 30000;
    CHECK(!AdvanceClock(s, now, false));
    now += 1000;
    CHECK(!AdvanceClock(s, now, true));
    CHECK(s.openMs == 59000);
    now += 1000;
    CHECK(AdvanceClock(s, now, true));
    // a long unwatched gap banks nothing
    BurstState t;
    t.dueAfterMs = 60000;
    CHECK(!AdvanceClock(t, 1000, true));
    CHECK(!AdvanceClock(t, 1000 + kMaxClockStepMs + 1, true));
    CHECK(t.openMs == 0);
    // not picked yet: never due
    BurstState u;
    CHECK(!AdvanceClock(u, 1000, true));
    CHECK(!AdvanceClock(u, 2000, true));

    StartBurst(s, now, true, 4000);
    CHECK(s.inBurst && s.mounted && s.openMs == 0 && s.dueAfterMs == 0);
    CHECK(s.burstEndMs == now + 4000);
    CHECK(s.recentUntilMs == now + 4000 + kRecentAfterBurstMs);
    s.pathSaved = true;
    s.points.push_back({1, 2, 3});
    EndBurst(s, now + 1000);
    CHECK(!s.inBurst && !s.pathSaved && s.points.empty());
    CHECK(s.recentUntilMs == now + 1000 + kRecentAfterBurstMs);
}

static void TestConfig()
{
    Config c;
    CHECK(!c.on.load());
    CHECK(c.sharePer10k.load() == 2500);
    CHECK(ApplyKey(c, "", "1"));
    CHECK(c.on.load());
    CHECK(ApplyKey(c, "MountedChain", "1"));
    CHECK(c.mountedChain.load());
    CHECK(ApplyKey(c, "JumpyShare", "0.4"));
    CHECK(c.sharePer10k.load() == 4000);
    CHECK(ApplyKey(c, "JumpyShare", "3"));
    CHECK(c.sharePer10k.load() == 10000);
    CHECK(ApplyKey(c, "BurstEveryMinSec", "90"));
    CHECK(c.everyMinMs.load() == 90000);
    CHECK(ApplyKey(c, "GapMaxMs", "250"));
    CHECK(c.gapMaxMs.load() == 250);
    CHECK(!ApplyKey(c, "Nope", "1"));
    CHECK(!ApplyKey(c, "GapMinMs", ""));
    CHECK(ApplyKey(c, "", "0"));
    CHECK(!c.on.load());
}

static void TestTurnWait()
{
    BurstState s;
    // no burst: the AI delay stands, in the air or not
    CHECK(TurnWaitMs(s, 1000, false, 3000) == 3000);
    CHECK(TurnWaitMs(s, 1000, true, 3000) == 3000);

    StartBurst(s, 1000, false, 4000);
    // the first jump just left the ground: its landing time is not known yet
    CHECK(TurnWaitMs(s, 1000, true, 4000) == kTurnPollMs);
    // known: back 1 ms after it (the landing step lands once the time is past)
    s.landAtMs = 1900;
    CHECK(TurnWaitMs(s, 1050, true, 3950) == 851);
    CHECK(TurnWaitMs(s, 1900, true, 3100) == 1);
    // past, still in the air (a fall set a new time): look again soon
    CHECK(TurnWaitMs(s, 1950, true, 3050) == kTurnPollMs);

    // running between two jumps: back for the next one, not at the burst's end
    s.landAtMs = 0;
    s.nextJumpAtMs = 2200;
    CHECK(TurnWaitMs(s, 1901, false, 3099) == 299);
    CHECK(TurnWaitMs(s, 2200, false, 2800) == kTurnPollMs);
    // the burst ends before the next jump
    s.nextJumpAtMs = 5300;
    CHECK(TurnWaitMs(s, 4900, false, 1000) == 100);
    // never longer than the AI delay
    CHECK(TurnWaitMs(s, 3000, false, 0) == 0);
    CHECK(TurnWaitMs(s, 3000, false, 70) == 70);

    // across the clock's wrap
    StartBurst(s, 0xFFFFFF00u, false, 4000);
    s.landAtMs = 0x00000100u;
    CHECK(TurnWaitMs(s, 0xFFFFFF00u, true, 4000) == 513);

    // ended: nothing left to wait for
    EndBurst(s, 5000);
    CHECK(s.landAtMs == 0);
    CHECK(TurnWaitMs(s, 5000, true, 700) == 700);
}

static void TestHistAndLine()
{
    Stats s;
    for (int i = 0; i < 95; ++i)
        s.landToNext.Add(40);   // 40-49 ms bucket
    for (int i = 0; i < 5; ++i)
        s.landToNext.Add(900);
    s.resumeGap.Add(5000);      // overflow
    Count(s.burstsFoot);
    Count(s.burstsMounted);
    Count(s.jumps);
    Count(s.stops[StopWater]);
    Count(s.idleJumps);
    std::string const line = TakeLine(s);
    CHECK(line.find("TRAVELJUMP bursts 2 (foot 1, mounted 1) jumps 1") == 0);
    CHECK(line.find("water 1,") != std::string::npos);
    CHECK(line.find("idleJumps 1") != std::string::npos);
    CHECK(line.find("p50/p95/max 50/50/900 ms (mounted)") != std::string::npos);
    CHECK(line.find("resume gap p50/p95/max 2010/2010/5000 ms") != std::string::npos);
    // taken: the next line is all zeros
    std::string const empty = TakeLine(s);
    CHECK(empty.find("bursts 0 (foot 0, mounted 0) jumps 0") != std::string::npos);
    CHECK(empty.find("p50/p95/max 0/0/0 ms (mounted)") != std::string::npos);

    std::uint32_t c[Hist::kBuckets] = {};
    c[0] = 50;
    c[10] = 50;
    CHECK(Hist::Percentile(c, 50) == 10);
    CHECK(Hist::Percentile(c, 95) == 110);
}

int main()
{
    TestJumpyShare();
    TestPickAndTime();
    TestStraightAhead();
    TestGate();
    TestClock();
    TestConfig();
    TestTurnWait();
    TestHistAndLine();
    std::printf("test_travel_jump_policy: %d checks passed\n", checks);
    return 0;
}
