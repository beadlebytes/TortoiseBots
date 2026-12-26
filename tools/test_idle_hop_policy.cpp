// Standalone test for the hops of a bot that waits (AiPlayerbot.LivingWaitJumpShare).
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra tools/test_idle_hop_policy.cpp -o test_idle_hop_policy
//   ./test_idle_hop_policy

#include "../runtime/policy/movement/IdleHopPolicy.h"

#include <cstdio>
#include <cstdlib>

using namespace ai::IdleHopPolicy;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

static bool Has(std::string const& line, char const* part)
{
    return line.find(part) != std::string::npos;
}

static void TestSettings()
{
    CHECK(!Cfg().sharePer10k && !Cfg().everyMs && !Cfg().used); // off by default
    CHECK(ParseShare("0") == 0 && ParseShare("1") == 10000 && ParseShare("0.05") == 500);
    CHECK(ParseShare("7") == 10000 && ParseShare("-1") == 0 && ParseShare("") == 0 && ParseShare("x") == 0);
    CHECK(ParseEveryMs("0") == 0 && ParseEveryMs("3") == 3000 && ParseEveryMs("-3") == 0);
    CHECK(ParseEveryMs("999999") == 3600000 && ParseEveryMs("") == 0);
}

static void TestRefusals()
{
    Facts ok;
    ok.shown = ok.playerNear = true;
    CHECK(Refuses(ok) == -1);
    CHECK(Refuses(Facts()) == NotShown);

    struct { bool Facts::* fact; bool bad; int why; } const cases[] = {
        {&Facts::shown, false, NotShown}, {&Facts::playerNear, false, NoPlayer}, {&Facts::combat, true, Combat},
        {&Facts::mounted, true, Mounted}, {&Facts::water, true, Water}, {&Facts::casting, true, Casting},
        {&Facts::seated, true, Seated}, {&Facts::trading, true, Trading}, {&Facts::duel, true, Duel},
        {&Facts::moving, true, Moving}, {&Facts::held, true, Held}};
    CHECK(sizeof(cases) / sizeof(cases[0]) == RefusalCount - 1); // all but the jump's own no
    for (auto const& c : cases)
    {
        Facts f = ok;
        f.*c.fact = c.bad;
        CHECK(Refuses(f) == c.why);
    }
}

static void TestStops()
{
    State s;
    CHECK(!Wants(s, 10000, 1000)); // not at a spot yet
    CHECK(Arrive(s, 500, 1, 4999, 2000, 10000));
    CHECK(!Arrive(s, 500, 1, 0, 0, 10500)); // the same stop is not rolled again
    CHECK(s.rollPer10k == 4999);
    CHECK(Wants(s, 5000, 0) && !Wants(s, 4999, 0) && !Wants(s, 0, 0)); // the share is live
    CHECK(WaitMs(s, 0, 10000) == 2000 && WaitMs(s, 0, 12000) == 0);

    // Refused: it looks again a second later and asks for no turns of its own.
    CHECK(TurnWaitMs(s, 10000, 0, 11000, false, 5000) == 1000);
    Refuse(s, 12000);
    CHECK(WaitMs(s, 0, 12000) == kRetryMs);
    CHECK(TurnWaitMs(s, 10000, 0, 12000, false, 5000) == 5000);

    // Once per stop, or every so often.
    TookOff(s, 13000);
    s.inAir = false;
    CHECK(!s.refused && s.hops == 1);
    CHECK(!Wants(s, 10000, 0));
    CHECK(TurnWaitMs(s, 10000, 0, 13900, false, 5000) == 5000);
    CHECK(Wants(s, 10000, 3000) && WaitMs(s, 3000, 13900) == 2100);
    CHECK(TurnWaitMs(s, 10000, 3000, 13900, false, 5000) == 2100);
    CHECK(TurnWaitMs(s, 10000, 3000, 13900, false, 700) == 700); // never longer
    CHECK(TurnWaitMs(s, 10000, 3000, 17000, false, 5000) == ai::TravelJumpPolicy::kTurnPollMs);

    // The next spot of the stay, and a new stay, are new stops.
    CHECK(Arrive(s, 500, 2, 1, 0, 20000) && s.hops == 0 && Wants(s, 10000, 0));
    CHECK(Arrive(s, 900, 2, 1, 0, 20000));

    // Across the clock's wrap.
    State w;
    Arrive(w, 1, 1, 0, 2000, 0xFFFFFC00u);
    CHECK(WaitMs(w, 0, 0xFFFFFC00u) == 2000 && WaitMs(w, 0, 976) == 0);
}

// Bot turns come when TurnWaitMs asks, lateMs later at worst: the turn is whole and ends facing home.
static void TestHop(std::uint32_t lateMs)
{
    State s;
    Arrive(s, 1, 1, 0, 0, 50000);
    std::uint32_t now = 50000;
    s.spin.homeO = 1.25f;
    s.spin.from = s.spin.land = {10.0f, 20.0f, 30.0f};
    s.spin.vSpeed = 7.96f;
    CHECK(TJ::StartSpin(s.spin, now));
    CHECK(s.spin.airMs > 800 && s.spin.airMs < 850);
    TookOff(s, now);
    CHECK(TurnWaitMs(s, 10000, 0, now, true, 5000) == TJ::kSpinLeadMs); // the landing time is not known yet
    std::uint32_t const landAt = now + s.spin.airMs + 100;
    int steps = 0;
    float lowest = 100.0f, last = 0.0f;
    while (now <= landAt)
    {
        now += TurnWaitMs(s, 10000, 0, now, true, 5000) + lateMs;
        s.landAtMs = landAt;
        if (now > landAt || !TJ::SpinDue(s.spin, now))
            continue;
        TJ::Point const p = TJ::SpinPlace(s.spin, now - s.spin.takeoffMs);
        CHECK(p.x == 10.0f && p.y == 20.0f); // on the spot
        lowest = std::min(lowest, p.z);
        last = TJ::SpinFacing(s.spin, now - s.spin.takeoffMs);
        TJ::SpinStepped(s.spin, now);
        ++steps;
    }
    CHECK(steps >= 4);
    CHECK(s.spin.done && last == 1.25f);
    CHECK(lowest >= 30.0f);
    CHECK(now - landAt <= lateMs + 1); // back right after the landing time
}

static void TestLine()
{
    std::string const empty =
        "IDLEHOP stops 0 (first hops 0) hops 0 (turn unfinished 0, cut 0, landed off 0) | seen by players: hops 0, "
        "without a turn 0, landings 0 | not now: notShown 0, noPlayer 0, combat 0, mounted 0, water 0, casting 0, "
        "seated 0, trading 0, duel 0, moving 0, held 0, refused 0";
    Stats s;
    CHECK(TakeLine(s) == empty);
    s.stops = 1; s.stopsHop = 2; s.hops = 3; s.unfinished = 4; s.cut = 5; s.off = 6;
    s.seenHops = 7; s.seenNoTurn = 8; s.seenLandings = 9;
    for (int i = 0; i < RefusalCount; ++i)
        s.refused[i] = 10 + i;
    CHECK(TakeLine(s) ==
        "IDLEHOP stops 1 (first hops 2) hops 3 (turn unfinished 4, cut 5, landed off 6) | seen by players: hops 7, "
        "without a turn 8, landings 9 | not now: notShown 10, noPlayer 11, combat 12, mounted 13, water 14, casting 15, "
        "seated 16, trading 17, duel 18, moving 19, held 20, refused 21");
    CHECK(TakeLine(s) == empty);
    for (auto* c : {&s.stops, &s.stopsHop, &s.hops, &s.unfinished, &s.cut, &s.off, &s.seenHops, &s.seenNoTurn, &s.seenLandings})
        *c = 4294967295u;
    for (auto& r : s.refused)
        r = 4294967295u;
    CHECK(Has(TakeLine(s), "refused 4294967295")); // nothing cut off
}

int main()
{
    TestSettings();
    TestRefusals();
    TestStops();
    TestHop(0);
    TestHop(50);
    TestLine();
    std::printf("idle hop policy: %d checks passed\n", checks);
    return 0;
}
