// The line-of-sight pull's outcome line (runtime/LosPullOutcome.h).
#include "runtime/LosPullOutcome.h"

#include <cstdlib>
#include <iostream>

using namespace TortoiseBots::LosPullOutcome;

#define CHECK(x) \
    do \
    { \
        if (!(x)) \
        { \
            std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
            std::exit(1); \
        } \
    } while (0)

static std::vector<Caster> Two()
{
    Caster a;
    a.guid = 4417;
    a.entry = 1732;
    Caster b;
    b.guid = 4418;
    b.entry = 1729;
    return {a, b};
}

// One caster comes to the corner, the other dies on the way.
static void TestMeleeAndDead()
{
    Tracker t = Start(4417, 1732, 12, 10.0f, -20.5f, 31.2f, Two());
    CHECK(t.on && !Done(t));
    Observe(t, 0, true, true, true, 27.0f);
    Observe(t, 1, true, true, true, 30.1f);
    Advance(t, 3200);
    Observe(t, 0, true, true, true, 12.0f);
    Observe(t, 1, true, true, true, 14.2f);
    Advance(t, 3200);
    Observe(t, 0, true, true, true, 2.1f); // melee at 6.4 s
    Observe(t, 1, true, true, true, 16.0f);
    CHECK(!Done(t));
    Advance(t, 1600);
    Observe(t, 0, true, true, true, 1.0f); // already ended: unchanged
    Observe(t, 1, true, false, true, 18.0f); // dead at 8.0 s
    CHECK(Done(t));
    CHECK(Line(t) == "step 12 pull 1732 (guid 4417) from the corner 10.0 -20.5 31.2: 1 of 2 casters to melee; "
        "1732 (guid 4417) melee at the corner after 6.4 s (2.1 yd, from 27.0 yd); "
        "1729 (guid 4418) no melee: dead after 8.0 s (closest 14.2 yd, from 30.1 yd)");
}

// The cap, a caster never pulled, a caster gone, and an early stop.
static void TestCapNotPulledGone()
{
    Tracker t = Start(4417, 1732, 3, 0.0f, 0.0f, 0.0f, Two());
    for (int i = 0; i < 7; ++i)
    {
        Observe(t, 0, true, true, i >= 1, 20.0f - i);
        Observe(t, 1, true, true, false, 40.0f);
        Advance(t, 1000);
    }
    CHECK(t.casters[1].end == End::NotPulled && t.casters[1].endMs == 6000);
    CHECK(t.casters[0].end == End::Open && !Done(t));
    while (t.ms < kCapMs)
    {
        Observe(t, 0, true, true, true, 15.0f);
        Advance(t, 1000);
    }
    CHECK(Done(t) && t.casters[0].end == End::Cap && t.casters[0].endMs == 30000);
    CHECK(Line(t) == "step 3 pull 1732 (guid 4417) from the corner 0.0 0.0 0.0: 0 of 2 casters to melee; "
        "1732 (guid 4417) no melee in 30.0 s (closest 14.0 yd, from 20.0 yd); "
        "1729 (guid 4418) no melee: not in combat after 6.0 s (closest 40.0 yd, from 40.0 yd)");

    Tracker g = Start(1, 2, 1, 0.0f, 0.0f, 0.0f, Two());
    Observe(g, 0, false, false, false, 0.0f);
    Advance(g, 500);
    CHECK(g.casters[0].end == End::Gone && !Done(g));
    CHECK(Line(g, "a new pull") == "step 1 pull 2 (guid 1) from the corner 0.0 0.0 0.0: 0 of 2 casters to melee "
        "(a new pull after 0.5 s); 1732 (guid 4417) no melee: gone after 0.0 s (closest 0.0 yd, not seen); "
        "1729 (guid 4418) no melee yet (closest 0.0 yd, not seen)");

    // No caster: nothing is tracked.
    Tracker none = Start(1, 2, 1, 0.0f, 0.0f, 0.0f, {});
    CHECK(!none.on && !Done(none));
}

int main()
{
    TestMeleeAndDead();
    TestCapNotPulledGone();
    std::cout << "test_los_pull_outcome: ok\n";
    return 0;
}
