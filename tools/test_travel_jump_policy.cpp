// Standalone test for the R7 travel-jump policy.
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra tools/test_travel_jump_policy.cpp -o test_travel_jump_policy
//   ./test_travel_jump_policy

#include "../runtime/policy/movement/TravelJumpPolicy.h"
#include "../runtime/policy/movement/JumpRunPolicy.h"

#include <cstdio>
#include <cstdlib>
#include <utility>
#include <vector>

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

static bool Close(float a, float b, float by)
{
    return std::fabs(a - b) <= by;
}

// A level running jump: 7 yd/s forward (along +y), 7.96 up, so 0.825 s and 5.8 yd.
static Spin LevelSpin(float dir)
{
    Spin s;
    s.homeO = 1.5707963f;
    s.dir = dir;
    s.from = Point{100.0f, 200.0f, 50.0f};
    s.cosA = 0.0f;
    s.sinA = 1.0f;
    s.hSpeed = 7.0f;
    s.vSpeed = 7.96f;
    s.land = Point{100.0f, 200.0f + 7.0f * 0.8253f, 50.0f};
    return s;
}

static void TestSpin()
{
    // time in the air: by distance, or by height alone for a jump on the spot
    CHECK(AirMs(5.777f, 7.0f, 7.96f) == 825);
    CHECK(AirMs(0.0f, 0.0f, 7.96f) == 825);
    CHECK(AirMs(0.0f, 7.0f, 7.96f) == 0);
    CHECK(AirMs(5.0f, 0.0f, 0.0f) == 0);
    CHECK(AirMs(100.0f, 7.0f, 7.96f) == kSpinMaxAirMs);

    // too short a jump gets no turn
    Spin tiny = LevelSpin(1.0f);
    tiny.land.y = 201.0f;
    CHECK(!StartSpin(tiny, 1000));
    CHECK(!tiny.on);

    Spin s = LevelSpin(1.0f);
    CHECK(StartSpin(s, 1000));
    CHECK(s.airMs >= 824 && s.airMs <= 826);
    CHECK(s.nextAtMs == 1000 + kSpinLeadMs);

    // facing: home at both ends, half way round in the middle, always 0..2 pi
    std::uint32_t const mid = (kSpinLeadMs + s.airMs - kSpinTailMs) / 2;
    Spin r = LevelSpin(-1.0f);
    StartSpin(r, 1000);
    CHECK(SpinFacing(s, 0) == s.homeO);
    CHECK(SpinFacing(s, s.airMs - kSpinTailMs) == s.homeO);
    CHECK(SpinFacing(s, s.airMs + 5000) == s.homeO);
    CHECK(Close(SpinFacing(s, mid), s.homeO + 3.14159f, 0.02f));
    CHECK(Close(SpinFacing(r, mid), s.homeO + 3.14159f, 0.02f));
    CHECK(SpinFacing(s, 200) > s.homeO); // left
    CHECK(SpinFacing(r, 200) < s.homeO); // right
    bool inRange = true;
    for (std::uint32_t t = 0; t < 1000; ++t)
        for (Spin const* p : {&s, &r})
            inRange = inRange && SpinFacing(*p, t) >= 0.0f && SpinFacing(*p, t) < kFullTurn + 0.001f;
    CHECK(inRange);

    // place: take-off, the top, the landing, and nowhere past it
    CHECK(Close(SpinPlace(s, 0).z, 50.0f, 0.001f));
    CHECK(Close(SpinPlace(s, 413).z, 50.0f + 1.642f, 0.01f));
    CHECK(Close(SpinPlace(s, 413).y, 200.0f + 2.891f, 0.01f));
    CHECK(Close(SpinPlace(s, 413).x, 100.0f, 0.001f));
    CHECK(Close(SpinPlace(s, 5000).y, s.land.y, 0.02f));
    CHECK(Close(SpinPlace(s, 5000).z, s.land.z, 0.05f));
    // landing on a step up: never below the step on the way down
    Spin up = s;
    up.land.z = 51.0f;
    CHECK(SpinPlace(up, 800).z == 51.0f);
    CHECK(SpinPlace(up, 50).z < 51.0f);

    // steps: a bot that is back every step sends one per 100 ms and ends at home
    std::uint32_t now = 1000, steps = 0;
    for (; now < 1000 + s.airMs; ++now)
        if (SpinDue(s, now))
        {
            SpinStepped(s, now);
            ++steps;
        }
    CHECK(s.done);
    CHECK(steps == 8); // 100, 200 ... 700 and the last one at 725
    CHECK(!SpinDue(s, now));

    // one late turn skips steps but still finishes; a turn after the arc does not
    StartSpin(s, 1000);
    CHECK(!SpinDue(s, 1099));
    CHECK(SpinDue(s, 1760));
    SpinStepped(s, 1760);
    CHECK(s.done);
    StartSpin(s, 1000);
    CHECK(!SpinDue(s, 1000 + s.airMs));
    CHECK(!s.done);

    // across the clock's wrap
    StartSpin(s, 0xFFFFFFF0u);
    CHECK(!SpinDue(s, 0xFFFFFFF8u));
    CHECK(SpinDue(s, 0xFFFFFFF0u + 150u));
    SpinStepped(s, 0xFFFFFFF0u + 150u);
    CHECK(!s.done);
    CHECK(s.nextAtMs == 0xFFFFFFF0u + 250u);

    // the wait until the bot's next turn: the next step, then the landing
    BurstState b;
    StartBurst(b, 1000, false, 4000);
    b.spin = LevelSpin(1.0f);
    StartSpin(b.spin, 1000);
    CHECK(TurnWaitMs(b, 1000, true, 4000) == 100);
    b.landAtMs = 1900;
    CHECK(TurnWaitMs(b, 1050, true, 3950) == 50);
    CHECK(TurnWaitMs(b, 1100, true, 3900) == kTurnPollMs);
    b.spin.done = true;
    CHECK(TurnWaitMs(b, 1800, true, 3200) == 101);
    // never finished, but the arc is over: only the landing is left
    b.spin.done = false;
    CHECK(TurnWaitMs(b, 1850, true, 3150) == 51);
    // the take-off is still ahead (ShowJumpLeadMs): back for the first step, and no step before it
    b.spin = LevelSpin(1.0f);
    CHECK(StartSpin(b.spin, 2100));
    b.landAtMs = 3000;
    CHECK(TurnWaitMs(b, 2000, true, 3000) == Until(2000, b.spin.nextAtMs) && b.spin.nextAtMs == 2100 + kSpinLeadMs);
    CHECK(!SpinDue(b.spin, 2000) && !SpinDue(b.spin, 2100) && SpinDue(b.spin, b.spin.nextAtMs));
    // a new burst and an ended one carry no turn over
    StartBurst(b, 2000, false, 4000);
    CHECK(!b.spin.on);
    b.spin.on = true;
    EndBurst(b, 3000);
    CHECK(!b.spin.on);

    // the setting: off by default, clamped, and apart from the jumpy share
    Config c;
    CHECK(c.turnSharePer10k.load() == 0);
    CHECK(ApplyKey(c, "TurnShare", "0.3"));
    CHECK(c.turnSharePer10k.load() == 3000);
    CHECK(c.sharePer10k.load() == 2500);
    CHECK(ApplyKey(c, "TurnShare", "7"));
    CHECK(c.turnSharePer10k.load() == 10000);
    CHECK(ApplyKey(c, "TurnShare", "0"));
    CHECK(c.turnSharePer10k.load() == 0);
}

// Bot turns come when a step is due, lateMs later at worst.
static void TestSmallTurns()
{
    for (std::uint32_t lateMs : {0u, 20u, 50u})
        for (float hSpeed : {7.0f, 14.0f})
            for (float length : {3.6f, 4.2f, 5.8f, 8.0f}) // 514 ms in the air and more on foot
                for (float part : {0.0f, 0.5f, 1.0f})
                    for (float dir : {1.0f, -1.0f})
                    {
                        Spin s = LevelSpin(dir);
                        s.hSpeed = hSpeed;
                        s.land = {s.from.x + s.cosA * length * hSpeed / 7.0f, s.from.y + s.sinA * length * hSpeed / 7.0f, s.from.z};
                        CHECK(StartSpin(s, 1000));
                        MakeSmall(s, part, 60.0f, 400.0f);
                        float const peak = s.knots[1].rad / kDeg;
                        CHECK(peak >= 9.99f && peak <= 60.01f);
                        if (part == 0.0f)
                            CHECK(Close(peak, 10.0f, 0.01f));
                        if (part == 1.0f && s.airMs > 700)
                            CHECK(Close(peak, 60.0f, 0.01f));
                        std::vector<std::pair<std::uint32_t, float>> sent{{0u, 0.0f}};
                        while (!s.done && s.nextAtMs + lateMs < 1000 + s.airMs)
                        {
                            std::uint32_t const now = s.nextAtMs + lateMs;
                            CHECK(SpinDue(s, now) && now - 1000 > sent.back().first);
                            float const off = std::remainder(SpinFacing(s, now - 1000) - s.homeO, kFullTurn) * dir / kDeg;
                            CHECK(off > -0.01f); // never to the other side
                            sent.push_back({now - 1000, off});
                            SpinStepped(s, now);
                        }
                        CHECK(s.done && Close(sent.back().second, 0.0f, 0.01f)); // home before it lands
                        float most = 0.0f;
                        for (std::size_t i = 1; i < sent.size(); ++i)
                        {
                            most = std::max(most, sent[i].second);
                            CHECK(sent[i].first - sent[i - 1].first <= (i == 1 ? 200u : 100u) + lateMs);
                            // a late step may be a larger one, but never faster than the top speed
                            CHECK(std::fabs(sent[i].second - sent[i - 1].second) <=
                                (lateMs ? 0.4f * static_cast<float>(sent[i].first - sent[i - 1].first) : 30.0f) + 0.5f);
                            for (std::size_t k = 0; k < i; ++k) // as jump-turn-mix.py measures it
                                if (sent[i].first - sent[k].first >= 200)
                                {
                                    CHECK(std::fabs(sent[i].second - sent[k].second) * 1000.0f / (sent[i].first - sent[k].first) <= 400.5f);
                                    break;
                                }
                        }
                        CHECK(Close(most, peak, 0.01f)); // the largest swing was shown
                    }

    // a full turn after a small one is a full turn again
    Spin s = LevelSpin(1.0f);
    StartSpin(s, 1000);
    MakeSmall(s, 0.5f, 60.0f, 400.0f);
    StartSpin(s, 5000);
    CHECK(!s.knotCount && s.nextAtMs == 5000 + kSpinLeadMs);

    CHECK(NextDir(1.0f, 7000, 6999) == -1.0f && NextDir(1.0f, 7000, 7000) == 1.0f && NextDir(-1.0f, 7000, 0) == 1.0f);
}

// One jump that lands turned and the run after it, with bot turns lateMs late at worst and the landing landLateMs late, as
// jump-turn-mix.py measures it.
static void TestBigTurn(bool twirl, std::uint32_t airMs, std::uint32_t lateMs, std::uint32_t landLateMs, float part, float offPart, float dir, float bendDeg)
{
    namespace JR = ai::JumpRunPolicy;
    Spin s = LevelSpin(dir);
    s.land = {s.from.x, s.from.y + 7.0f * (airMs + 0.5f) / 1000.0f, s.from.z};
    CHECK(StartSpin(s, 1000) && s.airMs >= airMs - 1 && s.airMs <= airMs + 1);
    float const bend = bendDeg * kDeg;
    float off = (kLandMinDeg + (kLandMaxDeg - kLandMinDeg) * offPart) * kDeg;
    CHECK(twirl ? MakeTwirl(s, part, off, bend, 400.0f) : MakeBack(s, part, off, bend, 400.0f));
    CHECK(s.turned && off >= 39.9f * kDeg && off <= 70.1f * kDeg);
    if (!twirl)
        CHECK(s.knots[1].rad >= 149.9f * kDeg && s.knots[1].rad <= 180.1f * kDeg && s.knots[2].ms >= s.knots[1].ms + kLateMs);
    for (int i = 1; i < s.knotCount; ++i)
        CHECK(s.knots[i].ms > s.knots[i - 1].ms);
    CHECK(s.knots[s.knotCount - 1].ms == s.airMs);

    struct Sent
    {
        std::uint32_t ms;
        float deg; // added up step by step
        float o;
    };
    std::vector<Sent> sent{{0u, 0.0f, s.homeO}};
    auto const send = [&](std::uint32_t ms, float o)
    {
        sent.push_back({ms, sent.back().deg + std::remainder(o - sent.back().o, kFullTurn) / kDeg, o});
    };
    while (s.nextAtMs + lateMs < 1000 + s.airMs)
    {
        std::uint32_t const now = s.nextAtMs + lateMs;
        CHECK(SpinDue(s, now) && now - 1000 > sent.back().ms);
        CHECK(now - 1000 - sent.back().ms <= 150 + lateMs);
        send(now - 1000, SpinFacing(s, now - 1000));
        SpinStepped(s, now);
    }
    CHECK(Whole(s));
    float peak = 0.0f, backMs = 0.0f;
    for (std::size_t i = 1; i < sent.size(); ++i)
        peak = std::max(peak, std::fabs(sent[i].deg));

    // the landing, further along the flight when it is late
    std::uint32_t const landMs = s.airMs + landLateMs;
    float const lateYd = 7.0f * landLateMs / 1000.0f;
    float const heading = s.homeO + bend, side = twirl ? -dir : dir;
    Point const join{s.land.x + kJoinYd * std::cos(heading), s.land.y + kJoinYd * std::sin(heading), s.land.z + 0.5f};
    std::vector<Point> const plan = Curve(s.land, join, heading, side * off);
    CHECK(plan.size() == static_cast<std::size_t>(kCurvePoints) && Close(plan.back().x, join.x, 0.001f) && Close(plan.back().y, join.y, 0.001f));
    std::vector<Point> way{s.land};
    way.insert(way.end(), plan.begin(), plan.end());
    way.push_back({join.x + 20.0f * std::cos(heading), join.y + 20.0f * std::sin(heading), join.z});
    Point const at{s.land.x + lateYd * std::cos(s.homeO), s.land.y + lateYd * std::sin(s.homeO), s.land.z};
    std::vector<Point> curve;
    CHECK(LandOnCurve(way, heading, side * off, at, curve) && curve.size() == way.size() - 1);
    CHECK(Close(curve[kCurvePoints - 1].x, join.x, 0.001f) && Close(curve[kCurvePoints - 1].y, join.y, 0.001f));
    std::vector<Point> route{at};
    route.insert(route.end(), curve.begin(), curve.end());
    float lateral = 0.0f;
    for (Point const& p : curve)
        lateral = std::max(lateral, std::fabs((p.x - s.land.x) * std::sin(heading) - (p.y - s.land.y) * std::cos(heading)));
    CHECK(lateral <= (landLateMs ? 1.1f : 1.0f) && lateral > 0.3f); // a late one can land beside the route already
    JR::Place p = JR::Along(route, 0.0f);
    // it lands the way the turn ends, so nothing jumps
    CHECK(std::fabs(std::remainder(p.facing - SpinFacing(s, s.airMs), kFullTurn)) < 0.2f * kDeg);
    send(landMs, p.facing);
    CHECK(std::fabs(std::remainder(p.facing - s.homeO, kFullTurn)) <= 75.1f * kDeg);
    peak = std::max(peak, std::fabs(sent.back().deg));
    CHECK(twirl ? peak > 280.0f && peak < 326.0f : peak >= 149.0f && peak <= 181.0f);
    for (std::size_t i = 1; i < sent.size(); ++i)
        for (int k = 0; k < 10; ++k)
        {
            float const at = std::fabs(sent[i - 1].deg + (sent[i].deg - sent[i - 1].deg) * (k + 0.5f) / 10.0f);
            if (at > 120.0f && at < 240.0f)
                backMs += static_cast<float>(sent[i].ms - sent[i - 1].ms) / 10.0f;
        }
    if (!twirl)
        CHECK(backMs >= 100.0f);

    // and runs on: a place at each bend, each up to lateMs late, straight on in between
    std::uint32_t ms = 0, home = 0;
    while (!home && ms < 1000)
    {
        ms += JR::NextPlaceMs(route, p, 7.0f, 500) + lateMs;
        p = JR::Along(route, 7.0f * ms / 1000.0f);
        send(landMs + ms, p.facing);
        if (std::fabs(std::remainder(p.facing - s.homeO, kFullTurn)) <= 20.0f * kDeg)
            home = ms;
    }
    CHECK(home && home <= 400);
    for (std::size_t i = 0; i < sent.size(); ++i)
        for (std::size_t k = i + 1; k < sent.size(); ++k)
            if (sent[k].ms - sent[i].ms >= 200)
            {
                CHECK(std::fabs(sent[k].deg - sent[i].deg) * 1000.0f / (sent[k].ms - sent[i].ms) <= 440.0f);
                break;
            }
}

static void TestBigTurns()
{
    for (bool twirl : {false, true})
        for (std::uint32_t airMs : {785u, 825u, 900u, 1100u})
            for (std::uint32_t lateMs : {0u, 20u, 50u})
                for (float part : {0.0f, 0.5f, 1.0f})
                    for (float offPart : {0.0f, 0.5f, 1.0f})
                      for (std::uint32_t landLateMs : {0u, 40u, 100u, 165u})
                        for (float dir : {1.0f, -1.0f})
                            for (float bend : {-5.0f, 0.0f, 5.0f})
                            {
                                if (airMs == 785 && ((twirl && bend * dir > 0.0f) || (!twirl && bend * dir < 0.0f)))
                                    continue; // may not fit, see below
                                TestBigTurn(twirl, airMs, lateMs, landLateMs, part, offPart, dir, bend);
                            }

    // too short in the air, or too slow: refused, and still good for a small turn
    Spin s = LevelSpin(1.0f);
    float off = 50.0f * kDeg;
    s.land.y = s.from.y + 7.0f * 0.7f;
    StartSpin(s, 1000);
    CHECK(!MakeBack(s, 0.5f, off, 0.0f, 400.0f) && !MakeTwirl(s, 0.5f, off, 0.0f, 400.0f) && !s.turned);
    s = LevelSpin(1.0f);
    StartSpin(s, 1000);
    CHECK(!MakeBack(s, 0.5f, off, 0.0f, 200.0f) && !MakeTwirl(s, 0.5f, off, 0.0f, 200.0f) && !s.turned);
    MakeSmall(s, 0.5f, 60.0f, 400.0f);
    CHECK(s.knotCount == 3 && !Whole(s));
    // the bot's turns came too late to show the turn: not whole
    StartSpin(s, 1000);
    CHECK(MakeTwirl(s, 0.5f, off, 0.0f, 400.0f) && !Whole(s));
    SpinStepped(s, 1300);
    CHECK(!Whole(s));
    StartSpin(s, 5000);
    CHECK(!s.turned);

    // a landing too late, too early or beside the plan gets no curve, and the way stays as it was
    std::vector<Point> way{{0, 0, 10}};
    for (Point const& p : Curve({0, 0, 10}, {5, 0, 10}, 0.0f, 1.0f))
        way.push_back(p);
    way[4].z = 10.5f; // a step the walking map found there
    way.push_back({9, 0, 10});
    std::vector<Point> out{{1, 2, 3}};
    CHECK(!LandOnCurve(way, 0.0f, 1.0f, {7.0f * 0.3f, 0, 10}, out) && !LandOnCurve(way, 0.0f, 1.0f, {-0.3f, 0, 10}, out));
    CHECK(!LandOnCurve(way, 0.0f, 1.0f, {0.3f, 0.3f, 10}, out) && !LandOnCurve({{0, 0, 0}}, 0.0f, 1.0f, {0, 0, 0}, out));
    CHECK(out.size() == 1 && out[0].z == 3.0f);
    CHECK(LandOnCurve(way, 0.0f, 1.0f, way[0], out) && out.size() == 9);
    for (std::size_t i = 0; i < out.size(); ++i) // on time: the plan
        CHECK(Close(out[i].x, way[i + 1].x, 0.001f) && Close(out[i].y, way[i + 1].y, 0.001f) && Close(out[i].z, way[i + 1].z, 0.01f));
    CHECK(LandOnCurve(way, 0.0f, 1.0f, {7.0f * 0.1f, 0, 10}, out) && out.back().x == 9.0f);
    float top = 0.0f;
    for (Point const& p : out)
        top = std::max(top, p.z);
    CHECK(top > 10.2f && top <= 10.5f); // the step is still there

    // the route after the landing
    float heading = 9.0f, bend = 9.0f;
    std::vector<Point> route{{0, 0, 0}, {2, 0.1f, 0}, {4, -0.1f, 0}, {30, 0, 0}};
    CHECK(CurveRoute({0, 0, 0}, route, 3, {5, 0, 0}, 0.05f, heading, bend) && Close(heading, 0.0f, 0.001f) && Close(bend, -0.05f, 0.001f));
    CHECK(!CurveRoute({0, 0, 0}, route, 3, {5, 0, 0}, 0.2f, heading, bend));  // leads off the jump
    CHECK(!CurveRoute({0, 0, 0}, route, 3, {3, 0, 0}, 0.0f, heading, bend));  // over too soon
    route[1].y = 0.5f;
    CHECK(!CurveRoute({0, 0, 0}, route, 3, {5, 0, 0}, 0.0f, heading, bend));  // not straight
}

static void TestMix()
{
    Config c;
    CHECK(c.turnStyle.load() == 0);
    int n[TurnKinds] = {};
    for (std::uint32_t r = 0; r < 8000; ++r)
        ++n[PickTurn(c, r)];
    CHECK(n[TurnNone] == 3000 && n[TurnSmall] == 5000 && n[TurnBack] == 0);
    CHECK(PickTurn(c, 8000) == TurnBack && PickTurn(c, 9000) == TurnTwirl && PickTurn(c, 10000) == TurnNone);
    CHECK(ApplyKey(c, "TurnBackShare", "0") && PickTurn(c, 8000) == TurnTwirl && PickTurn(c, 9000) == TurnNone); // scaled
    CHECK(ApplyKey(c, "TurnTwirlShare", "0") && PickTurn(c, 7999) == TurnSmall && PickTurn(c, 8000) == TurnNone);
    CHECK(ApplyKey(c, "TurnNoneShare", "0") && PickTurn(c, 0) == TurnSmall);
    CHECK(ApplyKey(c, "TurnSmallShare", "0") && PickTurn(c, 123) == TurnNone);
    CHECK(ApplyKey(c, "TurnStyle", "5") && c.turnStyle.load() == 1);
    CHECK(ApplyKey(c, "TurnStyle", "0") && c.turnStyle.load() == 0);
    CHECK(ApplyKey(c, "TurnSmallMaxDeg", "500") && c.smallMaxDeg.load() == 120);
    CHECK(ApplyKey(c, "TurnMaxDegPerSec", "0") && c.maxDegPerSec.load() == 100);
    CHECK(ApplyKey(c, "TurnOtherWayShare", "0.25") && c.otherWayPer10k.load() == 2500);
    CHECK(c.turnSharePer10k.load() == 0 && c.sharePer10k.load() == 2500);
}

static void TestLandingAndRepaths()
{
    // on the landing the bot stands still: that alone does not end the burst
    GateFacts f;
    f.moving = false;
    CHECK(GateStop(f) == StopNotMoving);
    CHECK(LandingStop(f) == -1);
    f.playerNear = false;
    CHECK(LandingStop(f) == StopNoPlayer);
    f.water = true;
    CHECK(LandingStop(f) == StopWater);
    f.combat = true;
    CHECK(LandingStop(f) == StopCombat);
    f.alive = false;
    CHECK(LandingStop(f) == StopOther);

    // route searches: in the burst, up to 10 s after it, and later (not counted)
    Stats st;
    BurstState b;
    NoteRepath(st, b, 500); // never had a burst
    StartBurst(b, 1000, false, 4000);
    NoteRepath(st, b, 2000);
    CHECK(st.repaths.load() == 1 && st.repathsAfter.load() == 0);
    EndBurst(b, 5000);
    NoteRepath(st, b, 5001);
    NoteRepath(st, b, 14999);
    NoteRepath(st, b, 15000);
    CHECK(st.repaths.load() == 1 && st.repathsAfter.load() == 2);
    Count(st.resumesFailed);
    std::string const line = TakeLine(st);
    CHECK(line.find("ms, failed 1, repaths 1 (after the burst 2) | air turns 0 (") != std::string::npos);
    CHECK(TakeLine(st).find("ms, failed 0, repaths 0 (after the burst 0) | ") != std::string::npos);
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
    Count(s.fightJumps);
    Count(s.fightJumps);
    Count(s.turns);
    Count(s.turnSteps);
    Count(s.turnSteps);
    Count(s.turnsCut);
    Count(s.kinds[TurnSmall]);
    Count(s.kinds[TurnTwirl]);
    Count(s.drops[DropBend]);
    Count(s.curvesLost);
    std::string const line = TakeLine(s);
    CHECK(line.find("TRAVELJUMP bursts 2 (foot 1, mounted 1) jumps 1") == 0);
    CHECK(line.find("water 1,") != std::string::npos);
    CHECK(line.find("| idleJumps 1, fightJumps 2 |") != std::string::npos);
    CHECK(line.find("p50/p95/max 50/50/900 ms (mounted)") != std::string::npos);
    CHECK(line.find("resume gap p50/p95/max 2010/2010/5000 ms") != std::string::npos);
    CHECK(line.find("| air turns 1 (steps 2, unfinished 0, cut 1, landed off 0) | mix: none 0, small 1, back 0, twirl 1 "
        "(made small: runStyle 0, mounted 0, short 0, bend 1, blocked 0, height 0), curves lost 1") != std::string::npos);
    // not cut short by the buffer, even with every number at its longest
    Stats big;
    for (auto* n : {&big.burstsFoot, &big.burstsMounted, &big.jumps, &big.cornerSkips, &big.idleJumps, &big.fightJumps, &big.resumesFailed, &big.repaths, &big.repathsAfter, &big.turns,
             &big.turnSteps, &big.turnsUnfinished, &big.turnsCut, &big.turnsOff})
        n->store(4000000000u);
    for (auto& n : big.stops)
        n.store(4000000000u);
    for (auto& n : big.kinds)
        n.store(4000000000u);
    for (auto& n : big.drops)
        n.store(4000000000u);
    big.curvesLost = 4000000001u;
    std::string const full = TakeLine(big);
    CHECK(full.find("curves lost 4000000001") + 22 == full.size());
    // taken: the next line is all zeros
    std::string const empty = TakeLine(s);
    CHECK(empty.find("bursts 0 (foot 0, mounted 0) jumps 0") != std::string::npos);
    CHECK(empty.find("| idleJumps 0, fightJumps 0 |") != std::string::npos);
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
    TestSpin();
    TestSmallTurns();
    TestBigTurns();
    TestMix();
    TestLandingAndRepaths();
    TestHistAndLine();
    std::printf("test_travel_jump_policy: %d checks passed\n", checks);
    return 0;
}
