// Tests for runtime/WalkTestStopPolicy.h (2026-12-30: when a walk of the walk test counts as stuck).
//
// Build: cl /EHsc /std:c++17 /Iruntime tools/test_walktest_stop_policy.cpp
// With a file of recorded walks (tab separated: walk, second, x, y, goal x, goal y, second of its first hop or -1) the old
// rules are run over all of them too, beside the code they were taken from.

#include "../runtime/WalkTestStopPolicy.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

using namespace TortoiseBots::WalkTestStop;

struct Spot { uint32_t s; float x, y; };

// ---- The old rules against the code they were taken from ----

// commands/WalkTest.cpp at bf012bbe7, UpdateTest, word for word but for the bot's own calls.
struct Before
{
    float markX = 0, markY = 0;
    uint32_t markMs = 0;
    float bestLeft = 0;
    uint32_t bestMs = 0;

    Rule Look(float botX, float botY, float leftNow, uint32_t now, uint32_t noProgressMs)
    {
        if (!bestMs || leftNow < bestLeft - 10.0f)
        {
            bestLeft = leftNow;
            bestMs = now;
        }
        bool const noProgress = now - bestMs >= noProgressMs;
        float const mx = botX - markX, my = botY - markY;
        if (!noProgress && mx * mx + my * my >= 3.0f * 3.0f)
        {
            markX = botX;
            markY = botY;
            markMs = now;
            return Rule::None;
        }
        if (!noProgress && now - markMs < 20000)
            return Rule::None;
        return noProgress ? Rule::NoNearer : Rule::Still;
    }
};

struct Walk { std::vector<Spot> spots; float bx = 0, by = 0; int hop = -1; };
struct Mark { uint32_t s; Rule rule; };

// Looks once a second at the last place known; every mark restarts both, as a hop does. The first mark comes back.
static Mark Compare(Walk const& w, uint32_t noNearerMs, uint32_t skipEvery, int& marks)
{
    uint32_t const base = 5000; // the server's clock is never 0
    Before before;
    OldClocks after;
    float x = w.spots[0].x, y = w.spots[0].y;
    before.markX = x;
    before.markY = y;
    before.markMs = base;
    after.Restart(x, y, base);
    Mark first{ 0, Rule::None };
    size_t i = 0;
    for (uint32_t s = 1; s <= w.spots.back().s; ++s)
    {
        while (i + 1 < w.spots.size() && w.spots[i + 1].s <= s)
            ++i;
        x = w.spots[i].x;
        y = w.spots[i].y;
        uint32_t const now = base + s * 1000;
        if (skipEvery && s % skipEvery == 0) // a second the bot was not served
        {
            before.markMs += 700;
            if (before.bestMs)
                before.bestMs += 700;
            after.Skip(700);
        }
        float const left = Flat(x - w.bx, y - w.by);
        Rule const a = before.Look(x, y, left, now, noNearerMs), b = after.Look(x, y, left, now, noNearerMs);
        CHECK(a == b);
        CHECK(before.bestLeft == after.bestLeft && before.markMs == after.markMs && before.bestMs == after.bestMs);
        if (a == Rule::None)
            continue;
        ++marks;
        if (first.rule == Rule::None)
            first = { s, a };
        before.markMs = now;
        before.bestMs = 0;
        before.markX = x;
        before.markY = y;
        after.Restart(x, y, now);
    }
    return first;
}

// Two walks of Dec 29, 2026 (3 times the speed): one stood on a slope, one waited for the Great Lift.
static Spot const kStoodStill[] = {
    { 0, 513.8f, -324.7f }, { 2, 535.3f, -317.3f }, { 3, 555.0f, -320.4f }, { 4, 571.4f, -323.6f },
    { 5, 597.4f, -326.0f }, { 6, 618.7f, -328.6f }, { 7, 638.0f, -336.1f }, { 8, 661.5f, -336.2f },
    { 9, 676.2f, -335.6f }, { 10, 697.1f, -333.9f }, { 11, 718.0f, -332.5f }, { 12, 745.6f, -330.5f },
    { 13, 766.7f, -327.6f }, { 14, 784.7f, -323.8f }, { 15, 797.6f, -325.1f }, { 16, 812.5f, -316.3f },
    { 18, 809.6f, -320.2f }, { 20, 809.6f, -320.2f }, { 22, 809.6f, -320.2f }, { 24, 809.6f, -320.2f },
    { 27, 809.6f, -320.2f }, { 29, 809.6f, -320.2f }, { 32, 809.6f, -320.2f }, { 34, 809.6f, -320.2f },
    { 36, 809.6f, -320.2f }, { 38, 809.6f, -320.2f }, { 39, 809.6f, -320.2f }, { 40, 872.0f, -319.3f },
    { 41, 885.0f, -319.2f }, { 43, 906.4f, -319.2f }, { 44, 917.5f, -319.2f }, { 45, 931.5f, -320.7f },
    { 46, 943.1f, -320.5f }, { 48, 959.1f, -319.3f }, { 49, 973.6f, -318.8f },
};
static Spot const kAtTheLift[] = {
    { 0, -4484.7f, -1736.7f }, { 2, -4499.5f, -1754.6f }, { 3, -4510.5f, -1765.7f }, { 4, -4525.2f, -1780.4f },
    { 5, -4540.4f, -1790.5f }, { 6, -4556.9f, -1801.2f }, { 7, -4576.1f, -1814.7f }, { 8, -4594.8f, -1828.0f },
    { 9, -4615.2f, -1837.9f }, { 10, -4639.8f, -1834.5f }, { 11, -4660.9f, -1828.5f }, { 14, -4660.9f, -1828.5f },
    { 16, -4660.9f, -1828.5f }, { 18, -4660.9f, -1828.5f }, { 20, -4660.9f, -1828.5f }, { 22, -4660.9f, -1828.5f },
    { 24, -4660.9f, -1828.5f }, { 26, -4660.9f, -1828.5f }, { 29, -4660.9f, -1828.5f }, { 31, -4660.9f, -1828.5f },
    { 32, -4660.9f, -1828.5f }, { 33, -4657.8f, -1830.4f }, { 35, -4660.9f, -1828.5f }, { 37, -4660.9f, -1828.5f },
    { 39, -4632.1f, -1844.1f }, { 40, -4655.8f, -1831.7f }, { 42, -4660.9f, -1828.5f },
};

template <size_t N>
static Walk Recorded(Spot const (&spots)[N], float bx, float by)
{
    Walk w;
    w.spots.assign(spots, spots + N);
    w.bx = bx;
    w.by = by;
    return w;
}

static void TestOldRules()
{
    int marks = 0;
    Mark const slope = Compare(Recorded(kStoodStill, 1141.3f, -314.4f), 60000, 0, marks);
    CHECK(slope.rule == Rule::Still && slope.s >= 36 && slope.s <= 40);  // hopped at second 39
    Mark const lift = Compare(Recorded(kAtTheLift, -4642.0f, -1778.0f), 60000, 0, marks);
    CHECK(lift.rule == Rule::Still && lift.s >= 29 && lift.s <= 33);     // hopped at second 32
    Compare(Recorded(kAtTheLift, -4642.0f, -1778.0f), 60000, 4, marks);

    // To and fro over 100 yd: no nearer after 60 s.
    Walk fro;
    fro.bx = 1000.0f;
    for (uint32_t s = 0; s <= 200; ++s)
        fro.spots.push_back({ s, 100.0f * std::fabs(std::sin(s / 5.0f)), 0.0f });
    CHECK(Compare(fro, 60000, 0, marks).rule == Rule::NoNearer);
    CHECK(marks >= 5);

    CHECK(!OutOfTime(101000, 1000, 70000, 30000));
    CHECK(OutOfTime(101001, 1000, 70000, 30000));
}

static void TestRecordedFile(char const* name)
{
    std::map<int, Walk> walks;
    std::ifstream in(name);
    std::string line;
    while (std::getline(in, line))
    {
        std::istringstream row(line);
        int id = 0, hop = 0;
        Spot spot{};
        float bx = 0, by = 0;
        CHECK(static_cast<bool>(row >> id >> spot.s >> spot.x >> spot.y >> bx >> by >> hop));
        Walk& w = walks[id];
        w.spots.push_back(spot);
        w.bx = bx;
        w.by = by;
        w.hop = hop;
    }
    CHECK(!walks.empty());
    int marks = 0, hopped = 0, same = 0;
    for (auto const& [id, w] : walks)
    {
        Mark const first = Compare(w, 60000, 0, marks);
        Compare(w, 90000, 3, marks);
        if (w.hop < 0)
            continue;
        ++hopped;
        if (first.rule != Rule::None && std::abs(static_cast<int>(first.s) - w.hop) <= 5)
            ++same;
    }
    std::printf("recorded walks %zu, marks %d, all the same as before; first mark within 5 s of the hop on record: %d of %d\n",
        walks.size(), marks, same, hopped);
}

// ---- The new rules ----

static Settings const kSet = [] { Settings s; s.plan = true; return s; }();

struct Stop { uint32_t s; Rule rule; };

// Looks once a second for `most` seconds; see(s) gives the sight of second s.
template <class See>
static Stop Run(See see, uint32_t most, PlanClocks* out = nullptr, Settings const& set = kSet)
{
    PlanClocks clocks;
    Sight const start = see(0u);
    clocks.Start(start.x, start.y, 5000);
    Stop stop{ 0, Rule::None };
    for (uint32_t s = 1; s <= most && stop.rule == Rule::None; ++s)
    {
        Sight sight = see(s);
        sight.now = 5000 + s * 1000;
        stop = { s, clocks.Look(sight, set) };
    }
    if (out)
        *out = clocks;
    return stop;
}

static Sight At(float x, float straight, bool hasPlan, float planLeft, float step = 21.0f)
{
    Sight s;
    s.x = x;
    s.straight = straight;
    s.hasPlan = hasPlan;
    s.planLeft = planLeft;
    s.step = step;
    return s;
}

static void TestPlanted()
{
    static int const lift = 0;
    // 1. No plan at all: stands.
    Stop stop = Run([](uint32_t) { return At(0, 500, false, 0, 0); }, 1000);
    CHECK(stop.rule == Rule::Still && stop.s == 20);
    // 2. Blocked in place, with a plan.
    stop = Run([](uint32_t s) { return At(s % 2 ? 1.0f : 0.0f, 500, true, 700, 1); }, 1000);
    CHECK(stop.rule == Rule::Still && stop.s <= 21);
    // 3. Waits at a lift that never comes: one round trip and 30 s.
    PlanClocks clocks;
    stop = Run([](uint32_t) { Sight s = At(0, 500, true, 40, 0); s.lift = &lift; s.liftRoundMs = 30000; return s; }, 1000, &clocks);
    CHECK(stop.rule == Rule::Lift && stop.s == 60);
    CHECK(clocks.LiftMs() == 60000);
    // ... and stepping away from it for a moment buys no new wait.
    stop = Run([](uint32_t s) { Sight a = At(s % 10 ? 0.0f : 5.0f, 500, true, 40, 5);
        if (s % 10) { a.lift = &lift; a.liftRoundMs = 30000; } return a; }, 1000);
    CHECK(stop.rule == Rule::Lift && stop.s < 75);
    // 4. Runs to and fro on its plan.
    stop = Run([](uint32_t s) { float const x = 100.0f * std::fabs(std::sin(s / 5.0f)); return At(x, 1000 - x, true, 1500 - x); }, 1000);
    CHECK(stop.rule == Rule::NoNearer && stop.s <= 75);
    // ... and without one.
    stop = Run([](uint32_t s) { float const x = 100.0f * std::fabs(std::sin(s / 5.0f)); return At(x, 1000 - x, false, 0); }, 1000);
    CHECK(stop.rule == Rule::NoNearer && stop.s <= 75);
    // 5. A new, longer plan every 10 s, without end: three may start the clock again.
    stop = Run([](uint32_t s) { return At(s % 2 * 20.0f, 1000, true, 500.0f + 100.0f * (s / 10)); }, 1000, &clocks);
    CHECK(stop.rule == Rule::NoNearer && stop.s <= 91);
    CHECK(clocks.Restarts() == 3);
    CHECK(clocks.LongestPlan() == 800.0f);
    // ... one every 59 s is the longest that can last: four windows.
    stop = Run([](uint32_t s) { return At(s % 2 * 20.0f, 1000, true, 500.0f + 100.0f * (s / 59)); }, 2000);
    CHECK(stop.rule == Rule::NoNearer && stop.s <= 4 * 60);
    // ... two plans in turn, short and long.
    stop = Run([](uint32_t s) { return At(s % 2 * 20.0f, 1000, true, s / 5 % 2 ? 900.0f : 400.0f); }, 2000);
    CHECK(stop.rule == Rule::NoNearer && stop.s <= 120);
}

static void TestLeftAlone()
{
    static int const lift = 0;
    // A long way round: away from the goal for 100 s, nearer along the plan all the time. The old rules stop it.
    auto const round = [](uint32_t s) { return At(21.0f * s, 300.0f + 21.0f * std::min<float>(static_cast<float>(s), 200.0f - s), true, 4200.0f - 21.0f * s); };
    CHECK(Run(round, 199).rule == Rule::None);
    OldClocks old;
    old.Restart(0, 0, 5000);
    Rule rule = Rule::None;
    for (uint32_t s = 1; s < 199 && rule == Rule::None; ++s)
        rule = old.Look(round(s).x, 0, round(s).straight, 5000 + s * 1000, 60000);
    CHECK(rule == Rule::NoNearer);
    // Waits 30 s for a lift, rides 15 s, and walks on with a longer plan.
    PlanClocks clocks;
    Stop const ride = Run([](uint32_t s)
    {
        if (s < 10)
            return At(21.0f * s, 900, true, 210.0f - 21.0f * s);
        if (s < 55)
        {
            Sight a = At(210, 900, s < 40, 1, 0);
            a.lift = &lift;
            a.liftRoundMs = 30000;
            return a;
        }
        return At(210 + 21.0f * (s - 54), 900 - 21.0f * (s - 54), true, 900 - 21.0f * (s - 54));
    }, 90, &clocks);
    CHECK(ride.rule == Rule::None);
    CHECK(clocks.Restarts() == 1);
    CHECK(clocks.LiftMs() == 45000);
    CHECK(clocks.LongestPlan() > 850.0f);
    // The same wait beside a lift the plan doesn't take: 20 s.
    CHECK(Run([](uint32_t) { return At(0, 900, true, 900, 0); }, 100).s == 20);
    // In the air or on a ship the plan stands still: no stop there, but a full count after it.
    auto const flight = [](uint32_t s) { Sight a = At(32.0f * std::min(s, 200u), 9000, true, 4000, s < 200 ? 32.0f : 0.0f); a.carried = s < 200; return a; };
    Stop const landed = Run(flight, 1000);
    CHECK(landed.rule == Rule::Still && landed.s >= 219 && landed.s <= 221);
    // A leg that walks on sees the last leg's plan first: the real one costs no restart, a later one does.
    Settings none = kSet;
    none.restarts = 0;
    auto const second = [](uint32_t s) { return At(10.0f * s, 1000, true, s < 3 ? 1000.0f : 2600.0f - 10.0f * s, 10); };
    CHECK(Run(second, 200, &clocks, none).rule == Rule::None);
    CHECK(clocks.Restarts() == 0 && clocks.LongestPlan() > 2500.0f);
    auto const late = [](uint32_t s) { return At(10.0f * s, 1000, true, s < 15 ? 1000.0f : 2600.0f - 10.0f * s, 10); };
    CHECK(Run(late, 200, nullptr, none).rule == Rule::NoNearer);
    // Swims without a plan, straight on.
    CHECK(Run([](uint32_t s) { return At(5.0f * s, 900 - 5.0f * s, false, 0, 5); }, 170).rule == Rule::None);
    // A second not served doesn't count.
    clocks.Start(0, 0, 5000);
    clocks.Skip(15000);
    Sight sight = At(0, 900, true, 900, 0);
    sight.now = 5000 + 34000;
    CHECK(clocks.Look(sight, kSet) == Rule::None);
    sight.now = 5000 + 35000;
    CHECK(clocks.Look(sight, kSet) == Rule::Still);
    // A hop starts every clock again, the lift's too, but not the count of longer plans.
    clocks.Hopped(0, 0, 100000);
    sight.now = 101000;
    CHECK(clocks.Look(sight, kSet) == Rule::None);
}

static void TestPlanMeter()
{
    PlanMeter none(0, 0, 0);
    CHECK(none.Empty() && none.Left() == 0.0f);
    PlanMeter one(0, 0, 0);
    one.Add(30, 40, 0, false);
    CHECK(!one.Empty() && std::fabs(one.Left() - 50.0f) < 0.01f);
    // Halfway along the first of two stretches, 3 yd beside it.
    PlanMeter two(50, 3, 0);
    two.Add(0, 0, 0, false);
    two.Add(100, 0, 0, true);
    two.Add(100, 100, 0, true);
    CHECK(std::fabs(two.Left() - 153.0f) < 0.01f);
    // The way comes back past the bot: the first pass counts.
    PlanMeter loop(0, 1, 0);
    loop.Add(0, 0, 0, false);
    loop.Add(200, 0, 0, true);
    loop.Add(200, 1, 0, true);
    loop.Add(0, 1, 0, true);
    CHECK(loop.Left() > 400.0f);
    // A portal: the leap has no length.
    PlanMeter portal(0, 0, 0);
    portal.Add(0, 0, 0, false);
    portal.Add(10, 0, 0, true);
    portal.Add(5000, 0, 0, false);
    portal.Add(5020, 0, 0, true);
    CHECK(std::fabs(portal.Left() - 30.0f) < 0.01f);
    // Two equal points.
    PlanMeter twice(0, 0, 0);
    twice.Add(10, 0, 0, false);
    twice.Add(10, 0, 0, true);
    CHECK(std::fabs(twice.Left() - 10.0f) < 0.01f);
}

static void TestTimeAndWords()
{
    Settings s;
    CHECK(PlanAllowedMs(80000, 50000, 0, s) == 80000);           // never less than the old rules
    CHECK(PlanAllowedMs(80000, 500000, 0, s) == 500000);
    CHECK(PlanAllowedMs(80000, 5000000, 0, s) == 1800000);       // 30 min at most
    CHECK(PlanAllowedMs(2000000, 5000000, 0, s) == 2000000);     // unless the old rules allow more
    CHECK(PlanAllowedMs(80000, 500000, 45000, s) == 545000);

    OldMark mark;
    CHECK(mark.Open());
    CHECK(std::string(OldWord("arrived", mark)) == "arrived");
    CHECK(LineEnd("arrived", 0, mark) == " new=arrived oldstuck=-");
    mark.rule = Rule::Still;
    mark.second = 84;
    CHECK(!mark.Open());
    CHECK(std::string(OldWord("arrived", mark)) == "arrived-with-hops");
    CHECK(LineEnd("arrived", 0, mark) == " new=arrived oldstuck=still@84");
    CHECK(LineEnd("arrived-with-hops", 2, mark) == " new=hops oldstuck=still@84");
    CHECK(LineEnd("failed", 5, mark) == " new=failed oldstuck=still@84");
    CHECK(LineEnd("island", 5, mark) == " new=failed oldstuck=still@84");
    CHECK(std::string(OldWord("failed", mark)) == "failed");
    CHECK(std::string(OldWord("island", mark)) == "island");
    mark.rule = Rule::Time;
    CHECK(std::string(OldWord("arrived", mark)) == "failed");
    CHECK(std::string(OldWhy("arrived", mark, "")) == "out of time by the old rules, arrived later");
    CHECK(std::string(OldWhy("arrived-with-hops", mark, "")) == "out of time by the old rules, arrived later");
    CHECK(std::string(OldWhy("failed", mark, "died")) == "died");
    mark.rule = Rule::Still;
    CHECK(std::string(OldWhy("arrived", mark, "")).empty());
    OldMark hopped;
    hopped.closed = true;
    CHECK(!hopped.Open());
    CHECK(LineEnd("arrived-with-hops", 1, hopped) == " new=hops oldstuck=-");
}

static void TestOptions()
{
    Settings s;
    bool limit = false;
    CHECK(!s.plan);
    CHECK(ReadOption("arathi", s, limit) == Option::NotMine);
    CHECK(ReadOption("perzone=5", s, limit) == Option::NotMine);
    CHECK(ReadOption("stoprules=plan", s, limit) == Option::Taken && s.plan && !limit);
    CHECK(ReadOption("stoprules=old", s, limit) == Option::Taken && !s.plan);
    CHECK(ReadOption("stoprules=", s, limit) == Option::Bad);
    CHECK(ReadOption("stoprules=1", s, limit) == Option::Bad);
    CHECK(ReadOption("liftextra=45", s, limit) == Option::Taken && s.liftExtraMs == 45000 && limit);
    CHECK(ReadOption("nonearer=90", s, limit) == Option::Taken && s.noNearerMs == 90000);
    CHECK(ReadOption("restarts=0", s, limit) == Option::Taken && s.restarts == 0);
    CHECK(ReadOption("plantimes=4", s, limit) == Option::Taken && s.planTimes == 4);
    CHECK(ReadOption("mosttime=20", s, limit) == Option::Taken && s.mostMs == 1200000);
    for (char const* bad : { "nonearer=", "nonearer=0", "nonearer=-5", "nonearer=6x", "nonearer=999999999999", "plantimes=0", "mosttime=121" })
        CHECK(ReadOption(bad, s, limit) == Option::Bad);
}

int main(int argc, char** argv)
{
    TestOldRules();
    TestPlanted();
    TestLeftAlone();
    TestPlanMeter();
    TestTimeAndWords();
    TestOptions();
    if (argc > 1)
        TestRecordedFile(argv[1]);
    std::printf("test_walktest_stop_policy: %d checks passed\n", checks);
    return 0;
}
