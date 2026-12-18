// Tests for runtime/MinimalMoveHopPolicy.h (R106 2026-12-18: a minimal-move hop looped to the bot's own spot).
//
// Build: cl /EHsc /std:c++17 /Iruntime tools/test_minimal_move_hop_policy.cpp

#include "../runtime/MinimalMoveHopPolicy.h"

#include <cstdio>
#include <cstdlib>
#include <vector>

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

using namespace TortoiseBots::MinimalMoveHop;

struct P { float x, y, z; };

static std::size_t First(std::vector<P> const& steps, P bot)
{
    return FirstHopStep(steps.size(), [&](std::size_t i) {
        float const dx = steps[i].x - bot.x, dy = steps[i].y - bot.y, dz = steps[i].z - bot.z;
        return dx * dx + dy * dy + dz * dz;
    });
}

// Emberblade's path: two copies of the spot it stands on. Nothing to hop to.
static void TestRepeatedOwnSpot()
{
    P const bot{-11211.7f, 1652.3f, 28.2f};
    std::vector<P> steps{{-11211.7f, 1652.3f, 28.2f}, {-11211.7f, 1652.3f, 28.2f}};
    CHECK(First(steps, bot) == 2);
    CHECK(CutCount(steps.size(), First(steps, bot)) == 2);
    // A landing snapped a little: still its own spot.
    std::vector<P> snapped{{-11211.9f, 1652.1f, 28.5f}, {-11211.7f, 1652.3f, 28.2f}};
    CHECK(First(snapped, bot) == 2);
}

// The first step is the bot's spot, the second a real step: hop to the second.
static void TestOwnSpotThenWalk()
{
    P const bot{0.0f, 0.0f, 0.0f};
    std::vector<P> steps{{0.2f, 0.0f, 0.1f}, {12.0f, 3.0f, 0.0f}, {24.0f, 5.0f, 1.0f}};
    CHECK(First(steps, bot) == 1);
    // A repeated real step after the own spot is a hop target, not skipped.
    std::vector<P> rep{{0.0f, 0.0f, 0.0f}, {12.0f, 3.0f, 0.0f}, {12.0f, 3.0f, 0.0f}};
    CHECK(First(rep, bot) == 1);
}

// A walk the bot is not on yet: hop to the first step.
static void TestFreshPath()
{
    P const bot{0.0f, 0.0f, 0.0f};
    std::vector<P> steps{{5.0f, 0.0f, 0.0f}, {10.0f, 0.0f, 0.0f}};
    CHECK(First(steps, bot) == 0);
    // Just past the same-spot line (1 yd): a hop.
    std::vector<P> edge{{1.01f, 0.0f, 0.0f}};
    CHECK(First(edge, bot) == 0);
    std::vector<P> inside{{0.99f, 0.0f, 0.0f}};
    CHECK(First(inside, bot) == 1);
    // Height counts: a step 3 yd above the bot is not its spot.
    std::vector<P> above{{0.0f, 0.0f, 3.0f}};
    CHECK(First(above, bot) == 0);
    CHECK(First({}, bot) == 0);
}

// The cut by position: repeated points cannot stop it short (cutTo's find did: it erased nothing).
static void TestCutByPosition()
{
    CHECK(CutCount(2, 1) == 1);
    CHECK(CutCount(2, 0) == 0);
    CHECK(CutCount(2, 2) == 2);
    CHECK(CutCount(2, 7) == 2);
    CHECK(CutCount(0, 0) == 0);
    // Emberblade's loop under the old cut: hop to step 0, keep step 1, a value find of step 1 (== step 0) lands on
    // index 0. By position it erases 1 step, so the next tick sees 1 step and the path ends after it.
    std::vector<P> steps{{1.0f, 1.0f, 1.0f}, {1.0f, 1.0f, 1.0f}};
    steps.erase(steps.begin(), steps.begin() + CutCount(steps.size(), 1));
    CHECK(steps.size() == 1);
}

int main()
{
    TestRepeatedOwnSpot();
    TestOwnSpotThenWalk();
    TestFreshPath();
    TestCutByPosition();
    std::printf("test_minimal_move_hop_policy: %d checks passed\n", checks);
    return 0;
}
