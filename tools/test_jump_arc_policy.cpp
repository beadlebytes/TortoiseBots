// Standalone test for landing a shown jump where the client has the bot (runtime/policy/movement/JumpArcPolicy.h).
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra tools/test_jump_arc_policy.cpp -o test_jump_arc_policy
//   ./test_jump_arc_policy

#include "../runtime/policy/movement/JumpArcPolicy.h"

#include <cstdio>
#include <cstdlib>

using namespace ai::JumpArcPolicy;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

static bool Near(float a, float b, float by) { return std::fabs(a - b) <= by; }

static Arc Jump(float speed)
{
    Arc a;
    a.on = true;
    a.from = {100.0f, 50.0f, 20.0f};
    a.cosA = 0.6f;
    a.sinA = 0.8f;
    a.hSpeed = speed;
    a.vSpeed = 7.96f;
    a.takeoffMs = 1000;
    return a;
}

int main()
{
    auto const flat = [](Point const& p) { return std::max(p.z, 20.0f); };
    Arc a = Jump(7.0f);

    // Flat ground: 2 v / g = 825 ms, 5.8 yd on foot and 11.6 on a fast mount.
    a.airMs = LandMs(a, flat);
    CHECK(a.airMs >= 824 && a.airMs <= 827);
    CHECK(Near(ReachYd(a, a.airMs), 5.78f, 0.03f));
    Arc m = Jump(14.0f);
    CHECK(LandMs(m, flat) == a.airMs);
    CHECK(Near(ReachYd(m, a.airMs), 11.55f, 0.05f));

    // Uphill is sooner, downhill later, no floor is never.
    CHECK(LandMs(a, [](Point const& p) { return std::max(p.z, 21.0f); }) < a.airMs - 50);
    CHECK(LandMs(a, [](Point const& p) { return std::max(p.z, 18.0f); }) > a.airMs + 100);
    CHECK(LandMs(a, [](Point const& p) { return p.z; }) == 0);

    // What the plan gives on open ground is no wall, a landing at the bot's own feet is one.
    CHECK(!Blocked(5.78f, 5.55f, 20.0f, 20.0f));
    CHECK(!Blocked(11.55f, 13.1f, 20.0f, 20.0f));
    CHECK(Blocked(5.78f, 0.0f, 20.0f, 20.0f));
    CHECK(Blocked(5.78f, 4.7f, 20.0f, 20.0f));
    CHECK(!Blocked(5.78f, 6.2f, 18.5f, 20.0f));

    // At walking speed the plan (4.3 yd) crosses a hole from 1.5 to 4 yd, 8 deep, and the arc comes down in it. Running, it crosses.
    auto const hole = [](Point const& p)
    {
        float const d = std::hypot(p.x - 100.0f, p.y - 50.0f);
        return std::max(p.z, d > 1.5f && d < 4.0f ? 12.0f : 20.0f);
    };
    Arc w = Jump(2.5f);
    w.airMs = LandMs(w, hole);
    CHECK(w.airMs > 1000 && ReachYd(w, w.airMs) < 4.0f);
    CHECK(Blocked(ReachYd(w, w.airMs), 4.3f, 12.0f, 20.0f));
    CHECK(LandMs(a, hole) == a.airMs);

    // On time: the planned spot. Late: where the client is, on foot and mounted.
    auto const open = [](Point const&, Point&) { return true; };
    for (float speed : {7.0f, 14.0f})
    {
        Arc b = Jump(speed);
        b.airMs = LandMs(b, flat);
        b.land = At(b, b.airMs);
        b.land.z = 20.0f;
        CHECK(PullYd(b, b.airMs, Carry(b, b.airMs, open)) < 0.01f);
        for (std::uint32_t late : {1u, 60u, 200u, 600u})
        {
            Point const at = Carry(b, b.airMs + late, open);
            CHECK(PullYd(b, b.airMs + late, at) < 0.02f);
            CHECK(at.z == 20.0f);
            CHECK(Near(PullYd(b, b.airMs + late, b.land), speed * late / 1000.0f, 0.02f)); // the old way is caught
        }
        // Very late: no further than the limit.
        Point const far1 = Carry(b, b.airMs + 5000, open);
        CHECK(Near(std::hypot(far1.x - b.land.x, far1.y - b.land.y), kCarryMaxYd, 0.02f));
    }

    // A wall or a ledge after the landing: up to it, not beyond.
    a.land = At(a, a.airMs);
    a.land.z = 20.0f;
    int steps = 0;
    Point const wall = Carry(a, a.airMs + 600, [&](Point const&, Point&) { return ++steps <= 2; });
    CHECK(Near(std::hypot(wall.x - a.land.x, wall.y - a.land.y), 2.0f, 0.01f));
    Point const ledge = Carry(a, a.airMs + 600, [](Point const&, Point& to) { to.z -= 5.0f; return true; });
    CHECK(ledge.x == a.land.x && ledge.z == 20.0f);
    Point const slope = Carry(a, a.airMs + 400, [](Point const&, Point& to) { to.z += 0.5f; return true; });
    CHECK(Near(slope.z, 21.5f, 0.01f));

    // The line.
    Stats s;
    std::string const empty = "JUMPLAND foot 0 (late p50/p95/max 0/0/0 ms, pull-back p50/p95/max 0.00/0.00/0.00 yd, cut short 0) |"
        " mounted 0 (late p50/p95/max 0/0/0 ms, pull-back p50/p95/max 0.00/0.00/0.00 yd, cut short 0) |"
        " blocked 0, plan kept 0, replaced 0, far up 0 (at most 0.00 yd)";
    CHECK(TakeLine(s) == empty);
    Landed(s, a, a.airMs + 200, Carry(a, a.airMs + 200, open));
    a.mounted = true;
    Landed(s, a, a.airMs + 200, a.land);
    Count(s.blocked);
    CHECK(OverYd(224.0f, 122.5f, 122.0f) < 101.6f && OverYd(224.0f, 122.5f, 122.0f) > 101.4f && OverYd(224.0f, 122.0f, 122.5f) > 101.4f);
    CHECK(OverYd(100.0f, 60.0f, 100.0f) == 0.0f); // at an edge: planned to the ground below, lands on the ledge
    CHECK(OverYd(60.0f, 60.0f, 100.0f) < 0.0f);
    CHECK(kFarUpYd == 4.0f);
    CHECK(NoteFarUp(s, 5.0f, 70000));        // the first gets the line,
    CHECK(!NoteFarUp(s, 101.5f, 129999));    // then none for a minute
    CHECK(NoteFarUp(s, 60.0f, 130000));
    std::string const line = TakeLine(s);
    CHECK(line.find("foot 1 (late p50/p95/max 210/210/200 ms, pull-back p50/p95/max 0.10/0.10/0.00 yd, cut short 0)") != std::string::npos);
    CHECK(line.find("mounted 1 (late p50/p95/max 210/210/200 ms, pull-back p50/p95/max 1.4") != std::string::npos ||
        line.find("mounted 1 (late p50/p95/max 210/210/200 ms, pull-back p50/p95/max 1.5") != std::string::npos);
    CHECK(line.find("yd, cut short 1) | blocked 1, plan kept 0, replaced 0, far up 3 (at most 101.50 yd)") != std::string::npos);
    CHECK(TakeLine(s) == empty);

    std::printf("passed: %d checks\n", checks);
    return 0;
}
