// Which kept routes are dropped after a navmesh square was replaced (NavSwapRoutePolicy.h).
//   cl /EHsc /std:c++17 tools/test_nav_swap_route.cpp
#include "../ai/playerbot/policy/travel/NavSwapRoutePolicy.h"

#include <cstdio>

using namespace ai::navswap;

static int g_fail = 0, g_checks = 0;
#define CHECK(x) do { ++g_checks; if (!(x)) { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)

int main()
{
    Box const box{ 1, 1066.67f, 1600.0f, -4800.0f, -4266.67f };

    CHECK(StepTouches(box, 1, 1200, -4500, 1, 1210, -4510));    // inside
    CHECK(StepTouches(box, 1, 900, -4500, 1, 1800, -4500));     // right through, both ends outside
    CHECK(StepTouches(box, 1, 1800, -4500, 1, 900, -4500));     // the other way round
    CHECK(StepTouches(box, 1, 1603, -4500, 1, 1700, -4500));    // starts 3 yd over the border
    CHECK(!StepTouches(box, 1, 1610, -4500, 1, 1700, -4500));   // 10 yd over it
    CHECK(!StepTouches(box, 1, 1200, -4200, 1, 1210, -4100));   // beside it
    CHECK(!StepTouches(box, 0, 1200, -4500, 0, 1210, -4510));   // the same place on another map
    CHECK(StepTouches(box, 0, 5, 5, 1, 1200, -4500));           // arrives in it from another map
    CHECK(!StepTouches(box, 0, 1200, -4500, 1, 5000, 5000));    // only the other map's end has such numbers
    CHECK(StepTouches(box, 1, 1200, -4500, 1, 1200, -4500));    // a route of one point

    CHECK(!MissedSome(0, 0, 0));
    CHECK(!MissedSome(1, 0, 1));
    CHECK(!MissedSome(100, 36, 64));
    CHECK(MissedSome(100, 35, 64));
    CHECK(MissedSome(100, 0, 64));                              // a bot made after 100 swaps (its route is empty)

    std::printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
