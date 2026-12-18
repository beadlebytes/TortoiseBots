// The patrol clear (DungeonRunPolicy.h PatrolClearHolder; AiPlayerbot.DungeonRunPatrolClear): a plain pull row's pull
// waits while another patrol walks near the pulled unit or its way. Deadmines 2026-12-17: the Overseer + Evoker pair
// and a second Evoker walked past group 0's miner and joined its pulls in every group.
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

static PlanStep PullStep(float x, std::vector<std::uint32_t> entries, std::uint32_t flags = 0)
{
    PlanStep s;
    s.kind = PlanStepKind::Pull;
    s.x = x;
    s.radius = 13;
    s.entries = entries;
    s.flags = flags;
    ai::NormalizePlanStep(s);
    return s;
}

static Facts Party()
{
    Facts f;
    f.total = 5;
    f.alive = 5;
    f.carrier = "Tanky";
    f.seen = true;
    f.patrolClear = true;
    return f;
}

// The miner 79144's spot: 30 yd east of the party.
static UnitFact Miner()
{
    UnitFact u;
    u.guid = 79144;
    u.entry = 598;
    u.distLead = 30;
    u.x = 30;
    u.y = 0;
    u.hostile = true;
    u.formation = 79144;
    return u;
}

static UnitFact Patrol(std::uint64_t guid, std::uint32_t entry, float x, float y, std::uint64_t formation)
{
    UnitFact u;
    u.guid = guid;
    u.entry = entry;
    u.x = x;
    u.y = y;
    u.distLead = std::hypot(x, y);
    u.hostile = true;
    u.formation = formation;
    u.patrols = true;
    return u;
}

// The pair at its east turn, 12 yd from the miner: the pull waits; once the pair walked 95 yd west it goes.
static void TestWaitsForThePatrolToWalkOff()
{
    DungeonPlan plan;
    plan.steps = {PullStep(30, {598})};
    Run r = Start(&plan);
    Facts f = Party();
    f.units = {Miner()};
    f.standPatrols = {Patrol(79188, 1729, 42, -2, 79188), Patrol(79151, 634, 44, -1, 79188)};
    CHECK(Tick(r, f).empty());
    CHECK(r.note.find("waiting for the patrol 1729 to walk past (") == 0);
    CHECK(r.patrolClearMs > 0);
    // R9c: one "patrol mode" line for the decision, not one a tick; the nearest pack is named when the read has one.
    CHECK(r.patrolModeLines.size() == 1 && r.patrolModeLines[0].find("patrol mode 1: wait patrol 1729 ") == 0);
    CHECK(r.patrolModeLines[0].find("no pack read) for 598 ") != std::string::npos);
    f.patrolPackSpots = {StandHostile{30.0f, 0.0f, 0.0f, 598}};
    CHECK(Tick(r, f).empty() && r.patrolModeLines.size() == 1);
    f.standPatrols = {Patrol(79188, 1729, -65, -20, 79188), Patrol(79151, 634, -63, -21, 79188)};
    CHECK(Tick(r, f) == "pullback 79144");
}

// Near the way to the party (not the unit) holds too; one on another floor, the pick's own formation, one of the step's
// own units and a passed one do not.
static void TestWhatHolds()
{
    DungeonPlan plan;
    plan.steps = {PullStep(30, {598})};
    Facts f = Party();
    f.units = {Miner()};
    float yd = 0.0f;
    Run r = Start(&plan);
    f.standPatrols = {Patrol(1, 1729, 15, 20, 1)}; // 20 yd off the middle of the way
    CHECK(PatrolClearHolder(r, f, f.units[0], yd) && yd > 19.0f && yd < 21.0f);
    f.standPatrols = {Patrol(1, 1729, 15, 40, 1)}; // 40 yd off: clear
    CHECK(!PatrolClearHolder(r, f, f.units[0], yd));
    UnitFact up = Patrol(1, 1729, 32, 2, 1);
    up.z = 15; // a floor above
    f.standPatrols = {up};
    CHECK(!PatrolClearHolder(r, f, f.units[0], yd));
    f.standPatrols = {Patrol(2, 598, 33, 2, 79144)}; // walks in the miner's own formation: it comes anyway
    CHECK(!PatrolClearHolder(r, f, f.units[0], yd));
    UnitFact stepUnit = Patrol(3, 598, 35, 3, 3);
    stepUnit.patrols = false;
    f.units.push_back(stepUnit); // one of the step's own units that stands still: pulled by the step itself
    f.standPatrols = {stepUnit};
    CHECK(!PatrolClearHolder(r, f, f.units[0], yd));
    // ... but the step's own unit that walks a patrol holds the pull of another unit (Deadmines step 136, the
    // Taskmaster 4417 beside the Engineer 622), unless it is the pick itself or walks in the pick's formation.
    f.units.back().patrols = true;
    f.standPatrols = {f.units.back()};
    CHECK(PatrolClearHolder(r, f, f.units[0], yd));
    CHECK(!PatrolClearHolder(r, f, f.units[1], yd)); // the patroller's own pull: nothing else holds it
    f.units.pop_back();
    f.standPatrols = {Patrol(4, 1729, 33, 2, 4)};
    r.passed.insert(4);
    CHECK(!PatrolClearHolder(r, f, f.units[0], yd));
    r.passed.clear();
    CHECK(PatrolClearHolder(r, f, f.units[0], yd));
}

// A patrol that never leaves: the wait ends at kPatrolClearWaitMs and the pull goes with a note; off, no wait at all;
// a stand-pull row keeps its own rule.
static void TestWaitIsBounded()
{
    DungeonPlan plan;
    plan.steps = {PullStep(30, {598})};
    Run r = Start(&plan);
    Facts f = Party();
    f.units = {Miner()};
    f.standPatrols = {Patrol(79188, 1729, 42, -2, 79188)};
    std::string order;
    int ticks = 0;
    while ((order = Tick(r, f)).empty() && ticks < 1000)
        ++ticks;
    CHECK(order == "pullback 79144" && r.patrolClearMs >= kPatrolClearWaitMs);
    CHECK(r.note.find("patrol clear: waited 90 s, the patrol 1729 is still") != std::string::npos);
    CHECK(r.state == State::Running);
    CHECK(r.patrolModeLines.size() == 2 && r.patrolModeLines[1].find("patrol mode 1: pull-at-once patrol 1729 ") == 0);
    Run off = Start(&plan);
    Facts g = f;
    g.patrolClear = false;
    CHECK(Tick(off, g) == "pullback 79144");
}

// The release margin: a patrol that held the pull at 20 yd and is now 35 yd off (past the 30 yd hold distance, inside
// the 40 yd release) still holds it; at 45 yd the pull goes, and its note says how far off the patrol is. A step that
// never waited keeps the 30 yd rule: 35 yd holds nothing.
static void TestReleaseMargin()
{
    DungeonPlan plan;
    plan.steps = {PullStep(30, {598})};
    Run r = Start(&plan);
    Facts f = Party();
    f.units = {Miner()};
    float yd = 0.0f;
    f.standPatrols = {Patrol(1, 1729, 15, 35, 1)};
    CHECK(!PatrolClearHolder(r, f, f.units[0], yd));
    CHECK(PatrolClearHolder(r, f, f.units[0], yd, kPatrolClearReleaseYd));
    f.standPatrols = {Patrol(1, 1729, 15, 20, 1)};
    CHECK(Tick(r, f).empty());
    CHECK(r.patrolClearMs > 0 && r.note.find("; clear at 40.0 yd)") != std::string::npos);
    f.standPatrols = {Patrol(1, 1729, 15, 35, 1)};
    CHECK(Tick(r, f).empty()); // 35 yd: still held
    CHECK(r.note.find("waiting for the patrol 1729 to walk past (") == 0);
    f.standPatrols = {Patrol(1, 1729, 15, 45, 1)};
    CHECK(Tick(r, f) == "pullback 79144");
    CHECK(r.note.find("the patrol 1729 walked clear, now 45.0 yd from the pull (clear at 40.0 yd)") != std::string::npos);
    Run fresh = Start(&plan);
    f.standPatrols = {Patrol(1, 1729, 15, 35, 1)};
    CHECK(Tick(fresh, f) == "pullback 79144"); // never waited: 35 yd is clear
}

int main()
{
    TestReleaseMargin();
    TestWaitsForThePatrolToWalkOff();
    TestWhatHolds();
    TestWaitIsBounded();
    std::cout << "test_patrol_clear: ok\n";
    return 0;
}
