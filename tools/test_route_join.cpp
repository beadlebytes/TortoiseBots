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

    // Where the bot takes up its route, on a line of points along x (y and z 0).
    std::vector<float> xs;
    float botX = 0.0f, botY = 0.0f;
    std::size_t unusable = 99;
    auto const take = [&]()
    {
        return FindTakeUp(xs.size(), 25.0f, [&](std::size_t i) { return i != unusable; },
            [&](std::size_t i) { return (xs[i] - botX) * (xs[i] - botX) + botY * botY; },
            [&](std::size_t i) { return xs[i] == xs[i + 1] ? 0.0f : (botX - xs[i]) / (xs[i + 1] - xs[i]); },
            [&](std::size_t, float) { return botY * botY; });
    };
    auto const is = [&](std::size_t held, std::size_t at, bool beside) { TakeUp const u = take(); return u.held == held && u.at == at && u.beside == beside; };
    xs = { 0.0f, 10.0f, 20.0f, 80.0f };
    botX = 10.5f;
    CHECK(is(1, 1, true)); // within 5 yd of a point
    botX = 41.0f;
    CHECK(is(2, 2, true)); // 21 yd behind it, on the line of the long step: goes on, not back
    botY = 8.0f;
    CHECK(is(2, 3, false)); // past it beside the line: a path to the next point, never back
    botX = -20.0f;
    CHECK(is(0, 0, false)); // before the route: a path to its first point
    botX = 95.0f;
    CHECK(is(3, 3, false)); // behind the end
    botX = 41.0f;
    unusable = 3;
    CHECK(is(2, 2, false)); // the next point is a portal or on another map
    unusable = 99;
    botY = 0.0f;
    xs = { 0.0f, 10.0f, 20.0f, 13.0f, 3.0f }; // out and back on the same road
    botX = 10.5f;
    CHECK(is(3, 3, true)); // the last point within 5 yd, not the nearest: no second trip out
    botX = -12.0f;
    xs = { 40.0f, 0.0f, 0.0f, 30.0f };
    CHECK(is(2, 2, false)); // twice the same point: the later one
    unusable = 0;
    xs = { -12.0f, 0.0f };
    CHECK(is(1, 1, false)); // a point that can't be walked to is never the one

    Stats s;
    Result r;
    Count(s, r); // a good join is not counted
    CHECK(TakeLine(s, 300, 0) == "routes with a bad join (300 s, RouteKeepOnBadJoin 0): dropped, no path to a far join 0, no path to the nearest point 0, "
        "out of reach 0, kept 0, far joins with the bot beside its route 0");
    r.bad = kFar;
    r.straightYd = 131.0f;
    r.alongYd = 4232.0f;
    r.nearestYd = 0.6f;
    r.beside = true;
    r.joinX = -8512.7f;
    r.joinY = 959.7f;
    r.joinZ = 96.6f;
    Count(s, r);
    CHECK(Detail(r) == "no path to a far join, join -8513 960 97, straight 131 yd, along the route 4232 yd, nearest point 0.6 yd, dropped");
    r.kept = true;
    Count(s, r);
    CHECK(Detail(r).find(", kept") != std::string::npos);
    r.kept = false;
    r.beside = false; // a far join, but the bot is off its route
    Count(s, r);
    r.bad = kNearest;
    r.beside = true;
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
    Result far1, kept1, other;
    far1.bad = kept1.bad = kFar;
    kept1.kept = true;
    other.bad = kNearest;
    for (int i = 0; i < 7; ++i)
        for (int n = 0; n <= i; ++n)
            p.Add(1, 100.0f * i + 5.0f, -30.0f, 10.0f, n == 0 ? far1 : n < 3 ? kept1 : other);
    p.Add(0, 605.0f, -30.0f, 10.0f, other); // the same square on another map is another place
    std::string const line = p.TakeLine(3600, 1);
    CHECK(line == "places of routes with a bad join (3600 s, RouteKeepOnBadJoin 1): 8 places, beyond the limit 0, top map 1 605 -30 10 x7 (dropped far 1, kept 2), "
        "map 1 505 -30 10 x6 (dropped far 1, kept 2), map 1 405 -30 10 x5 (dropped far 1, kept 2), map 1 305 -30 10 x4 (dropped far 1, kept 2), map 1 205 -30 10 x3 (dropped far 1, kept 2)");
    CHECK(p.TakeLine(3600, 1).find("0 places") != std::string::npos);
    for (std::size_t i = 0; i < kMaxPlaces + 3; ++i)
        p.Add(0, 60.0f * i + 1.0f, 0.0f, 0.0f, far1);
    p.Add(0, 1.0f, 0.0f, 0.0f, far1); // a known square still counts at the limit
    CHECK(p.TakeLine(1, 0).find("2000 places, beyond the limit 3, top map 0 1 0 0 x2 (dropped far 2, kept 0)") != std::string::npos);

    // One line per bot and minute, also over the wrap of the clock.
    std::uint32_t last = 0;
    CHECK(LineDue(last, 0) && last == 1);
    CHECK(!LineDue(last, 60000) && LineDue(last, 60001));
    last = 4294967000u;
    CHECK(!LineDue(last, 100) && LineDue(last, 60000));

    std::cout << "test_route_join: " << (s_failed ? "FAILED" : std::to_string(s_checks) + " checks passed") << "\n";
    return s_failed ? 1 : 0;
}
