// Standalone test for the jump search and its limit (AiPlayerbot.JumpSearchSpots).
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra tools/test_jump_search_policy.cpp -o test_jump_search_policy
//   ./test_jump_search_policy

#include "../runtime/policy/movement/JumpSearchPolicy.h"

#include <cstdio>
#include <cstdlib>

using namespace ai::JumpSearchPolicy;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

// The random search's loop as JumpAction runs it, every point usable or none, no spot good.
static void RandomPart(Search& s, bool usable, unsigned& points, unsigned& spots)
{
    points = spots = 0;
    unsigned attempts = 0;
    for (unsigned tries = 1; s.PointAllowed(tries); ++tries)
    {
        ++points;
        if (!usable)
            continue;
        if (!s.SpotAllowed(++attempts))
            break;
        ++spots;
        ++s.tests;
    }
}

// The walk path's loop: up to two jump tests a point.
static unsigned PathPart(Search& s, unsigned pathPoints)
{
    unsigned const before = s.tests;
    for (unsigned i = 0; i < pathPoints; ++i)
        for (int speed = 0; speed < 2; ++speed)
        {
            if (!s.PathTestAllowed(before))
                return s.tests - before;
            ++s.tests;
        }
    return s.tests - before;
}

static void TestSetting()
{
    CHECK(Spots().load() == 0); // the old search by default
    CHECK(ParseSpots("0") == 0 && ParseSpots("") == 0 && ParseSpots("x") == 0 && ParseSpots("-3") == 0);
    CHECK(ParseSpots("1") == 1 && ParseSpots("10") == 10 && ParseSpots("99") == 99);
    CHECK(ParseSpots("100") == 99 && ParseSpots("2000000000") == 99);
}

static void TestWalkRule()
{
    CHECK(!ShortWalk(false, 0.0f)); // no walk: search
    CHECK(ShortWalk(true, 19.0f));
    CHECK(ShortWalk(true, 20.0f));
    CHECK(!ShortWalk(true, 21.0f));
    CHECK(!Limited(0, false)); // off: the walk is not asked first
    CHECK(Limited(10, false));
    CHECK(!Limited(10, true)); // a player's command
}

static void TestLimits()
{
    unsigned points, spots;
    // off, and `tome` with the setting on: 99 spots, 499 points, the whole walk path
    for (Limits const& old : {LimitsFor(0, false), LimitsFor(0, true), LimitsFor(10, true)})
    {
        Search s{old};
        RandomPart(s, true, points, spots);
        CHECK(spots == 99 && points == 100 && s.stoppedByLimit); // the 100th point ended the old loop too
        Search none{old};
        RandomPart(none, false, points, spots);
        CHECK(spots == 0 && points == 499 && none.stoppedByLimit);
        Search path{old};
        CHECK(PathPart(path, 300) == 600 && !path.stoppedByLimit);
    }
    // on
    Search s{LimitsFor(10, false)};
    RandomPart(s, true, points, spots);
    CHECK(spots == 10 && points == 11 && s.stoppedByLimit);
    CHECK(PathPart(s, 300) == 10 && s.tests == 20); // its own limit, whatever the first part used
    Search none{LimitsFor(10, false)};
    RandomPart(none, false, points, spots);
    CHECK(spots == 0 && points == 50 && none.stoppedByLimit);
    Search brief{LimitsFor(10, false)};
    CHECK(PathPart(brief, 5) == 10 && !brief.stoppedByLimit); // ran to its end
    CHECK(PathPart(brief, 3) == 6 && !brief.stoppedByLimit);
}

static void TestLine()
{
    Stats st;
    Search full, cut;
    full.tests = 4;
    cut.tests = 14;
    cut.stoppedByLimit = true;
    Note(st, End::ShortWalk, Search(), 20);
    Note(st, End::ShortWalk, Search(), 30);
    Note(st, End::NoSpot, full, 2000);
    Note(st, End::NoSpot, cut, 8000);
    Note(st, End::NoSpot, cut, 7000);
    Note(st, End::WalkingFaster, cut, 3000);
    Note(st, End::Went, cut, 1000);
    Note(st, End::Went, full, 1000);
    Note(st, End::Went, full, 1000);
    Note(st, End::MoveRefused, full, 950);
    // tries 10 = 2 + 3 + 1 + 3 + 1; a limit reached before a spot was found elsewhere is no "stopped"
    CHECK(TakeLine(st, 300, 10) == "jump searches (300 s, JumpSearchSpots 10): tries 10, short walk 2, no spot 3 "
        "(stopped by the limit 2), walking faster 1, went 3, move refused 1, jump tests 72, 24 ms in all, longest 8 ms");
    // taken: written with zeros all the same
    CHECK(TakeLine(st, 301, 0) == "jump searches (301 s, JumpSearchSpots 0): tries 0, short walk 0, no spot 0 "
        "(stopped by the limit 0), walking faster 0, went 0, move refused 0, jump tests 0, 0 ms in all, longest 0 ms");
    // not cut short by the buffer
    for (auto& n : st.ends)
        n.store(4000000000u);
    st.noSpotByLimit.store(4000000000u);
    st.tests.store(4000000000u);
    st.totalUs.store(4000000000000ull);
    st.longestUs.store(4000000000000ull);
    std::string const line = TakeLine(st, 4000000000u, 4000000000u);
    std::string const tail = "longest 4000000000 ms";
    CHECK(line.size() > tail.size() && line.substr(line.size() - tail.size()) == tail);
}

int main()
{
    TestSetting();
    TestWalkRule();
    TestLimits();
    TestLine();
    std::printf("test_jump_search_policy: %d checks passed\n", checks);
    return 0;
}
