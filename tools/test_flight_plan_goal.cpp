// Standalone test for the flight plan that counts only for its own trip (AiPlayerbot.FlightPlanGoalYd).
// Build: cl /std:c++17 /EHsc /I. tools/test_flight_plan_goal.cpp
#include "../ai/playerbot/policy/travel/FlightPlanGoalPolicy.h"

#include <iostream>

using namespace ai::FlightPlanGoal;

static int s_checks = 0, s_failed = 0;
#define CHECK(x) do { ++s_checks; if (!(x)) { ++s_failed; std::cerr << "FAILED line " << __LINE__ << ": " #x "\n"; } } while (0)

int main()
{
    Goal const plan{true, 1, 1000.0f, -2000.0f, 50.0f};
    Goal const same = plan;
    Goal const near100{true, 1, 1060.0f, -2080.0f, 50.0f};
    Goal const far2000{true, 1, 1000.0f, -4000.0f, 50.0f};
    Goal const otherMap{true, 0, 1000.0f, -2000.0f, 50.0f};
    Goal const none;

    // 500: the same goal and a new point 100 yd off keep the plan, the rest drop it.
    CHECK(Counts(500, plan, same));
    CHECK(Counts(500, plan, near100));
    CHECK(!Counts(500, plan, far2000));
    CHECK(!Counts(500, plan, otherMap));
    CHECK(!Counts(500, none, same));
    CHECK(!Counts(500, plan, none));
    // The edge, and the height counts too.
    CHECK(Counts(100, plan, near100) && !Counts(99, plan, near100));
    CHECK(!Counts(100, plan, Goal{true, 1, 1000.0f, -2000.0f, 151.0f}));
    CHECK(YardsBetween(plan, near100) == 100.0f && YardsBetween(plan, otherMap) == -1.0f && YardsBetween(none, same) == -1.0f);

    // 0: every plan counts, as before.
    for (Goal const* now : {&same, &near100, &far2000, &otherMap, &none})
        CHECK(Counts(0, plan, *now) && Counts(0, none, *now));

    // Who set the trip: a command wins over the destination.
    CHECK(WhoSet("go", true) == By::Go && WhoSet("go", false) == By::Go);
    CHECK(WhoSet("world-buff", false) == By::WorldBuff && WhoSet("walk-test", true) == By::WalkTest);
    CHECK(WhoSet("", true) == By::NewPoint && WhoSet("put-back", true) == By::NewPoint);
    CHECK(WhoSet("", false) == By::Other && WhoSet("choose", false) == By::Other);

    // The line, and that it clears the counters.
    Stats s;
    s.made = 12;
    s.boarded = 7;
    Dropped(s, By::Go);
    Dropped(s, By::WalkTest);
    Dropped(s, By::WalkTest);
    Dropped(s, By::Other);
    CHECK(TakeLine(s, 300, 500) == "flight plans (300 s, FlightPlanGoalYd 500): made 12, boarded 7, dropped 4 (go 1, world buff 0, walk test 2, new point 0, other 1)");
    CHECK(TakeLine(s, 301, 0) == "flight plans (301 s, FlightPlanGoalYd 0): made 0, boarded 0, dropped 0 (go 0, world buff 0, walk test 0, new point 0, other 0)");

    std::cout << "test_flight_plan_goal: " << (s_failed ? "FAILED" : std::to_string(s_checks) + " checks passed") << "\n";
    return s_failed ? 1 : 0;
}
