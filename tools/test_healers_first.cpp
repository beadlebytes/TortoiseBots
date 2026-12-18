// The pack focus's classes (DungeonRunPolicy.h PickPackFocus): a healing mob, then any other caster, then the rest
// (Jeff 2026-12-17: "Casters out in the open especially healing mobs should be targeted").
#include "../runtime/DungeonRunPolicy.h"

#include <cstdlib>
#include <iostream>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using namespace TortoiseBots::DungeonRun;
using ai::DungeonPlan;
using ai::PlanStep;
using ai::PlanStepKind;

static UnitFact Engaged(std::uint64_t guid, std::uint32_t entry, float dist, bool caster, bool healer)
{
    UnitFact u;
    u.guid = guid;
    u.entry = entry;
    u.distLead = dist;
    u.hostile = true;
    u.engaged = true;
    u.caster = caster;
    u.healer = healer;
    return u;
}

static void TestHealerBeforeCasterBeforeMelee()
{
    DungeonPlan plan;
    PlanStep s;
    s.kind = PlanStepKind::Pull;
    s.entries = {598, 1729, 1732};
    ai::NormalizePlanStep(s);
    plan.steps = {s};
    Run r = Start(&plan);
    Facts f;
    f.engagedUnits = {Engaged(1, 598, 3, false, false), Engaged(2, 1729, 12, true, false), Engaged(3, 1732, 14, true, true)};
    CHECK(PickPackFocus(r, f)->guid == 3); // the healer, though farthest (within kKillFirstMaxYd)
    f.engagedUnits.pop_back();
    CHECK(PickPackFocus(r, f)->guid == 2); // then the caster
    f.engagedUnits.pop_back();
    CHECK(PickPackFocus(r, f)->guid == 1); // then the rest
    // A held caster gives way to a healer (a better class), not to a nearer caster.
    f.engagedUnits = {Engaged(2, 1729, 12, true, false), Engaged(4, 1729, 5, true, false)};
    r.focusGuid = 2;
    CHECK(PickPackFocus(r, f)->guid == 2);
    f.engagedUnits.push_back(Engaged(3, 1732, 14, true, true));
    CHECK(PickPackFocus(r, f)->guid == 3);
}

int main()
{
    TestHealerBeforeCasterBeforeMelee();
    std::cout << "test_healers_first: ok\n";
    return 0;
}
