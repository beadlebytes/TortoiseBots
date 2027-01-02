// Standalone test for routes whose join point can't be reached (AiPlayerbot.RouteKeepOnBadJoin).
// Build: cl /std:c++17 /EHsc /I. tools/test_route_join.cpp

#include "../ai/playerbot/policy/travel/RouteJoinPolicy.h"

#include <iostream>

using namespace ai::RouteJoin;

static int s_checks = 0, s_failed = 0;
#define CHECK(c) do { ++s_checks; if (!(c)) { ++s_failed; std::cout << "FAILED line " << __LINE__ << ": " #c "\n"; } } while (0)

int main()
{
    CHECK(On().load() == 0);

    // The nearest usable point; of two as near the later one.
    std::vector<float> const sq{ 9.0f, 4.0f, 1.0f, 16.0f, 1.0f, 50.0f };
    auto const at = [&](std::size_t i) { return sq[i]; };
    CHECK(Nearest(sq.size(), [](std::size_t) { return true; }, at) == 4);
    CHECK(Nearest(sq.size(), [](std::size_t i) { return i != 4; }, at) == 2);
    CHECK(Nearest(sq.size(), [](std::size_t) { return false; }, at) == sq.size());
    CHECK(Nearest(0, [](std::size_t) { return true; }, at) == 0);

    Stats s;
    Result r;
    Count(s, r); // a good join is not counted
    CHECK(TakeLine(s, 300, 0) == "routes with a bad join (300 s, RouteKeepOnBadJoin 0): dropped, no path to a far join 0, no path to the nearest point 0, "
        "out of reach 0, kept 0, far joins with the bot beside its route 0");
    r.bad = kFar;
    r.straightYd = 131.0f;
    r.alongYd = 4232.0f;
    r.nearestYd = 0.6f;
    r.joinX = -8512.7f;
    r.joinY = 959.7f;
    r.joinZ = 96.6f;
    Count(s, r);
    CHECK(Detail(r) == "no path to a far join, join -8513 960 97, straight 131 yd, along the route 4232 yd, nearest point 0.6 yd, dropped");
    r.kept = true;
    Count(s, r);
    CHECK(Detail(r).find(", kept") != std::string::npos);
    r.kept = false;
    r.nearestYd = 20.0f; // a far join, but the bot is off its route
    Count(s, r);
    r.bad = kNearest;
    r.nearestYd = 1.0f;
    Count(s, r);
    r.bad = kOutOfReach;
    Count(s, r);
    Count(s, r);
    CHECK(TakeLine(s, 301, 1) == "routes with a bad join (301 s, RouteKeepOnBadJoin 1): dropped, no path to a far join 2, no path to the nearest point 1, "
        "out of reach 2, kept 1, far joins with the bot beside its route 2");
    CHECK(TakeLine(s, 300, 1).find("far join 0, no path to the nearest point 0, out of reach 0, kept 0, far joins with the bot beside its route 0") != std::string::npos);
    for (auto& n : s.dropped)
        n = 4294967295u;
    s.kept = s.farBeside = 4294967295u;
    CHECK(TakeLine(s, 4294967295u, 1).find("beside its route 4294967295") != std::string::npos); // the longest line fits

    // Places: squares of 60 yd, most first, five at most, then forgotten.
    Places p;
    CHECK(p.TakeLine(3600, 0) == "places of routes with a bad join (3600 s, RouteKeepOnBadJoin 0): 0 places, beyond the limit 0, top -");
    for (int i = 0; i < 7; ++i)
        for (int n = 0; n <= i; ++n)
            p.Add(1, 100.0f * i + 5.0f, -30.0f, 10.0f, n == 0);
    p.Add(0, 605.0f, -30.0f, 10.0f, false); // the same square on another map is another place
    std::string const line = p.TakeLine(3600, 1);
    CHECK(line == "places of routes with a bad join (3600 s, RouteKeepOnBadJoin 1): 8 places, beyond the limit 0, top map 1 605 -30 10 x7 (far 1), "
        "map 1 505 -30 10 x6 (far 1), map 1 405 -30 10 x5 (far 1), map 1 305 -30 10 x4 (far 1), map 1 205 -30 10 x3 (far 1)");
    CHECK(p.TakeLine(3600, 1).find("0 places") != std::string::npos);
    for (std::size_t i = 0; i < kMaxPlaces + 3; ++i)
        p.Add(0, 60.0f * i + 1.0f, 0.0f, 0.0f, true);
    p.Add(0, 1.0f, 0.0f, 0.0f, true); // a known square still counts at the limit
    CHECK(p.TakeLine(1, 0).find("2000 places, beyond the limit 3, top map 0 1 0 0 x2 (far 2)") != std::string::npos);

    // One line per bot and minute, also over the wrap of the clock.
    std::uint32_t last = 0;
    CHECK(LineDue(last, 0) && last == 1);
    CHECK(!LineDue(last, 60000) && LineDue(last, 60001));
    last = 4294967000u;
    CHECK(!LineDue(last, 100) && LineDue(last, 60000));

    std::cout << "test_route_join: " << (s_failed ? "FAILED" : std::to_string(s_checks) + " checks passed") << "\n";
    return s_failed ? 1 : 0;
}
