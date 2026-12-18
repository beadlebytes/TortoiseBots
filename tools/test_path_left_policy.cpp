// Tests for runtime/PathLeftPolicy.h (planner R7a 2026-12-18: the run's stuck test measures the way left on the lead
// bot's walk path, not the straight distance).
//
// Build: cl /EHsc /std:c++17 /Iruntime tools/test_path_left_policy.cpp

#include "../runtime/PathLeftPolicy.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

using namespace TortoiseBots::PathLeft;

static bool Near(float a, float b) { return std::fabs(a - b) < 0.05f; }

// The lab_tunnel detour: from the step 16 spot north, east, south, then west to step 17 (65 yd against 32 straight).
static std::vector<Pt> LabTunnel()
{
    return {{-98.3f, -383.2f, 59.3f}, {-84.0f, -372.0f, 57.0f}, {-70.0f, -378.0f, 56.5f}, {-65.0f, -397.0f, 56.3f},
        {-73.0f, -404.0f, 56.3f}};
}

static void TestDetourShrinksWhileStraightGrows()
{
    std::vector<Pt> const path = LabTunnel();
    Pt const target{-73.0f, -404.0f, 56.3f};
    float start = 0, mid = 0, late = 0;
    CHECK(Remaining(path, path[0], target, start));
    CHECK(start > 55.0f && start < 70.0f && Dist(path[0], target) < 35.0f);
    // On the first leg north: the straight distance grows, the way left shrinks.
    Pt const north{-86.0f, -373.6f, 57.3f};
    CHECK(Remaining(path, north, target, mid));
    CHECK(Dist(north, target) > Dist(path[0], target));
    CHECK(mid < start - kProgressYd);
    // Past the corner east.
    CHECK(Remaining(path, path[2], target, late));
    CHECK(late < mid);
    float end = 1;
    CHECK(Remaining(path, target, target, end) && Near(end, 0.0f));
}

static void TestStraightPath()
{
    std::vector<Pt> const path{{0, 0, 0}, {10, 0, 0}, {20, 0, 0}};
    Pt const target{20, 0, 0};
    float yd = 0;
    CHECK(Remaining(path, Pt{5, 0, 0}, target, yd) && Near(yd, 15.0f));
    // Off to the side: the offset counts.
    CHECK(Remaining(path, Pt{5, 3, 0}, target, yd) && Near(yd, 18.0f));
    // A path ending a little short of the point: the rest is straight.
    std::vector<Pt> const shortPath{{0, 0, 0}, {16, 0, 0}};
    CHECK(Remaining(shortPath, Pt{0, 0, 0}, target, yd) && Near(yd, 20.0f));
}

static void TestNoMeasure()
{
    Pt const target{20, 0, 0};
    float yd = 7;
    CHECK(!Remaining({}, Pt{0, 0, 0}, target, yd));
    CHECK(!Remaining({{0, 0, 0}}, Pt{0, 0, 0}, target, yd));
    // A path of another move (it ends far from the walk's point).
    CHECK(!Remaining({{0, 0, 0}, {9, 0, 0}}, Pt{0, 0, 0}, target, yd));
    // A lead bot far off the path (a path it left behind).
    CHECK(!Remaining({{0, 0, 0}, {20, 0, 0}}, Pt{10, 9, 0}, target, yd));
    CHECK(yd == 7); // untouched
    // Just inside both limits.
    CHECK(Remaining({{0, 0, 0}, {10.5f, 0, 0}}, Pt{0, 7.9f, 0}, target, yd));
}

// A path that comes back past the same spot: measured from the later pass.
static void TestDoublingBack()
{
    std::vector<Pt> const path{{0, 0, 0}, {10, 0, 0}, {10, 10, 0}, {0, 10, 0}, {0, 0.5f, 0}, {-10, 0.5f, 0}};
    Pt const target{-10, 0.5f, 0};
    float yd = 0;
    CHECK(Remaining(path, Pt{0, 0.25f, 0}, target, yd));
    CHECK(yd < 12.0f);
}

int main()
{
    TestDetourShrinksWhileStraightGrows();
    TestStraightPath();
    TestNoMeasure();
    TestDoublingBack();
    std::printf("test_path_left_policy: %d checks passed\n", checks);
    return 0;
}
