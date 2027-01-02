// Standalone test for the long steps of a move's route (AiPlayerbot.GapCutMinLegYd).
// Build: cl /std:c++17 /EHsc /I. tools/test_gap_cut.cpp

#include "../ai/playerbot/policy/travel/GapCutPolicy.h"

#include <iostream>
#include <limits>
#include <vector>

using namespace ai::GapCut;

static int s_checks = 0, s_failed = 0;
#define CHECK(c) do { ++s_checks; if (!(c)) { ++s_failed; std::cout << "FAILED line " << __LINE__ << ": " #c "\n"; } } while (0)

int main()
{
    CHECK(MinLegYd().load() == 0.0f);
    CHECK(ClampYd(0.0f) == 0.0f && ClampYd(-3.0f) == 0.0f && ClampYd(3.0f) == 3.0f && ClampYd(500.0f) == kMaxYd);
    CHECK(ClampYd(std::numeric_limits<float>::quiet_NaN()) == 0.0f);
    CHECK(ClampYd(std::numeric_limits<float>::infinity()) == kMaxYd);

    // At 0 every long step cuts, also right at the first point.
    CHECK(!GoesOver(0.0f, 0.0f) && !GoesOver(0.8f, 0.0f) && !GoesOver(50.0f, 0.0f));
    // At 3: Booty Bay's 0.8 yd goes on, 3 yd and more is cut.
    CHECK(GoesOver(0.8f, 3.0f) && GoesOver(2.9f, 3.0f) && !GoesOver(3.0f, 3.0f) && !GoesOver(16.0f, 3.0f));

    // Booty Bay: points at 0, 0.8 and 14.6 yd; the long step begins at the second one. The way counts, not the straight line.
    auto const yards = [](float a, float b) { return b > a ? b - a : a - b; };
    std::vector<float> const way{ 0.0f, 0.8f, 14.6f, 10.6f, 30.0f };
    CHECK(Stretch(way.begin(), way.begin(), yards) == 0.0f);
    CHECK(GoesOver(Stretch(way.begin(), way.begin() + 1, yards), 3.0f) && Stretch(way.begin(), way.begin() + 1, yards) == 0.8f);
    float const second = Stretch(way.begin(), way.begin() + 3, yards); // the step gone over counts for the next long one
    CHECK(second > 18.5f && second < 18.7f && !GoesOver(second, 3.0f));

    // Where a move starts: points along x, the bot at x.
    struct P { float x, y; };
    std::vector<P> route{ { 0, 0 }, { 20, 0 }, { 19.5f, 0 }, { 60, 0 }, { 70, 0 } };
    P bot{ 30, 0 };
    float closed = -1.0f;
    auto const dist = [](P a, P b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y)); };
    auto const start = [&](std::size_t nearest, float minLegYd)
    {
        return StartAt(route.begin(), route.begin() + nearest, route.end(), minLegYd, [&](P p) { return p.x != closed; }, [&](P p) { return dist(p, bot); }, dist,
            [&](P a, P b) { float const l = dist(a, b); return l == 0.0f ? 0.0f : ((bot.x - a.x) * (b.x - a.x) + (bot.y - a.y) * (b.y - a.y)) / (l * l); }) - route.begin();
    };
    CHECK(start(1, 0.0f) == 1); // at 0 the nearest point, as before
    CHECK(start(1, 3.0f) == 2); // the second of two points on one spot: the bot is on the long step behind it
    bot = { 30, 4.9f };
    CHECK(start(1, 3.0f) == 2);
    bot = { 30, 5.1f };
    CHECK(start(1, 3.0f) == 1); // not on that step
    bot = { 15, 0 };
    CHECK(start(2, 3.0f) == 2 && start(1, 3.0f) == 1); // before both: the nearest
    bot = { 30, 0 };
    closed = 60.0f;
    CHECK(start(1, 3.0f) == 1); // the step behind it leads to a portal
    closed = 19.5f;
    CHECK(start(1, 3.0f) == 1);
    closed = -1.0f;
    CHECK(start(4, 3.0f) == 4 && start(3, 3.0f) == 3); // the end of the route
    CHECK(start(0, 3.0f) == 0); // a long step right behind the nearest point
    route = { { 0, 0 }, { 20, 0 }, { 19.9f, 0 }, { 19.9f, 0 }, { 19.8f, 0 }, { 60, 0 } };
    CHECK(start(1, 3.0f) == 4); // four points on one spot
    route = { { 0, 0 }, { 20, 0 }, { 18.05f, 0 }, { 60, 0 } };
    CHECK(start(1, 3.0f) == 2); // 1.95 yd along, as 875 > 879
    route[2].x = 16.9f;
    CHECK(start(1, 3.0f) == 1); // 3.1 yd: the move ends before the long step, as before
    route = { { 0, 0 }, { 20, 0 }, { 20.5f, 0 }, { 28, 0 }, { 60, 0 } };
    bot = { 24, 0 };
    CHECK(start(1, 3.0f) == 1); // no long step: no change
    route = { { 20, 20 }, { 20, 0 }, { 21, 0 }, { 61, 40 } };
    bot = { 20, 9 };
    CHECK(start(1, 3.0f) == 1); // 9 yd before a sharp bend with two points: the long step behind it is not the bot's yet
    // Still before a bend: the long step behind it comes back beside the bot.
    route = { { 0, 0 }, { 9, 0 }, { 9, 4 }, { -30, 4 } };
    bot = { 1, 0 };
    CHECK(start(0, 20.0f) == 0);
    route = { { -40, 0 }, { 0, 0 }, { 1.5f, 2.5f }, { -30, 2.5f } };
    bot = { -4, 0 };
    CHECK(start(1, 3.0f) == 1 && start(1, 20.0f) == 1);
    route = { { 0, 0 }, { 0, 2.9f }, { 15, 2.9f } };
    bot = { 0.5f, -1 };
    CHECK(start(0, 3.0f) == 0);
    route = { { 0, 0 }, { 2, 0 }, { 2.5f, 0.5f }, { -15, 0.5f } };
    bot = { 0, 0 };
    CHECK(start(0, 20.0f) == 0);
    route = { { 0, 0 }, { 1, 0 }, { 7, 0 }, { -28, 20 } }; // a route kept on a step: the bot, a point ahead, the step's end
    CHECK(start(0, 20.0f) == 0);
    route = { { -40, 0 }, { 0, 0 }, { 0.1f, 0 }, { -40, 0 } }; // out and back on one line: on, not back to the turn
    bot = { -15, 0 };
    CHECK(start(1, 3.0f) == 2);

    Stats s;
    CHECK(TakeLine(s, 300, 0.0f) == "moves at a long step of their route (300 s, GapCutMinLegYd 0.0): cut 0, of them under 3 yd long 0, gone over 0, begun at the step 0");
    Count(s, 0.8f, false);
    Count(s, 40.0f, false);
    Count(s, 3.0f, false);
    Count(s, 0.8f, true);
    Count(s, 12.0f, true);
    ++s.begun;
    CHECK(TakeLine(s, 301, 3.0f) == "moves at a long step of their route (301 s, GapCutMinLegYd 3.0): cut 3, of them under 3 yd long 1, gone over 2, begun at the step 1");
    CHECK(TakeLine(s, 300, 3.0f) == "moves at a long step of their route (300 s, GapCutMinLegYd 3.0): cut 0, of them under 3 yd long 0, gone over 0, begun at the step 0");
    // The longest line fits.
    s.cut = s.cutShort = s.over = s.begun = 4294967295u;
    CHECK(TakeLine(s, 4294967295u, kMaxYd).find("begun at the step 4294967295") != std::string::npos);

    std::cout << "test_gap_cut: " << (s_failed ? "FAILED" : std::to_string(s_checks) + " checks passed") << "\n";
    return s_failed ? 1 : 0;
}
