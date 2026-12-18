// The peel and the pull budget (DungeonRunPolicy.h PickPeel, PullBudgetStart, PullBudgetTick; AiPlayerbot.DungeonRunPeel).
// Jeff 2026-12-17: "Don't pull a whole room if you can help it. Pull like 2 especially at these low levels."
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

static PlanStep PullStep(float x, std::vector<std::uint32_t> entries)
{
    PlanStep s;
    s.kind = PlanStepKind::Pull;
    s.x = x;
    s.radius = 20;
    s.entries = entries;
    ai::NormalizePlanStep(s);
    return s;
}

static Facts Party(std::uint32_t level = 20)
{
    Facts f;
    f.total = 5;
    f.alive = 5;
    f.carrier = "Tanky";
    f.seen = true;
    f.peel = true;
    for (const char* n : {"Tanky", "Healy", "Stabby", "Zappy", "Shooty"})
    {
        MemberFact m;
        m.name = n;
        m.level = level;
        f.members.push_back(m);
    }
    return f;
}

// A step unit whose pull brings `joiners` others (the plain estimate: joiners + 1 bodies).
static UnitFact Unit(std::uint64_t guid, std::uint32_t entry, float dist, std::uint32_t joiners, std::uint32_t level = 18)
{
    UnitFact u;
    u.guid = guid;
    u.entry = entry;
    u.distLead = dist;
    u.joiners = joiners;
    u.joinersRead = true;
    u.level = level;
    return u;
}

// The nearest unit drags the room (5 bodies); a farther one comes alone: the peel takes the farther one, and the
// run's budget starts at 2. Off, the nearest goes as before.
static void TestPeelTakesTheSmallestPull()
{
    DungeonPlan plan;
    plan.steps = {PullStep(40, {598, 1729})};
    Run r = Start(&plan);
    Facts f = Party();
    f.units = {Unit(11, 598, 30, 4), Unit(12, 1729, 38, 0), Unit(13, 598, 45, 1)};
    CHECK(Tick(r, f) == "pullback 12");
    CHECK(r.pullBudget == 2);
    CHECK(r.note.find("peel: 1729 brings 1 body (budget 2)") != std::string::npos);
    CHECK(r.note.find("pull budget 0 -> 2: the run starts") != std::string::npos);
    Run off = Start(&plan);
    Facts g = f;
    g.peel = false;
    CHECK(Tick(off, g) == "pullback 11");
    CHECK(off.pullBudget == 0);
}

// Within the budget, the nearest goes first (both 2 bodies); a kill_first unit within it goes before a nearer one.
static void TestWithinTheBudgetTheUsualOrder()
{
    DungeonPlan plan;
    plan.steps = {PullStep(40, {598, 622})};
    Run r = Start(&plan);
    Facts f = Party();
    f.units = {Unit(21, 598, 40, 1), Unit(22, 598, 30, 1)};
    CHECK(Tick(r, f) == "pullback 22");
    DungeonPlan kf;
    kf.steps = {PullStep(40, {598, 622})};
    kf.killFirst = {622};
    Run k = Start(&kf);
    Facts g = Party();
    g.units = {Unit(31, 598, 20, 0), Unit(32, 622, 35, 1), Unit(33, 622, 25, 5)};
    CHECK(Tick(k, g) == "pullback 32"); // the engineer within the budget, not the nearer one that drags the room
}

// Every unit over the budget: the smallest pull, and the note says so.
static void TestAllOverTheBudgetTakesTheSmallest()
{
    DungeonPlan plan;
    plan.steps = {PullStep(40, {598})};
    Run r = Start(&plan);
    Facts f = Party();
    f.units = {Unit(41, 598, 20, 5), Unit(42, 598, 40, 2), Unit(43, 598, 30, 3)};
    CHECK(Tick(r, f) == "pullback 42");
    CHECK(r.note.find("peel: 598 brings 3 bodies, over the budget of 2: the smallest pull here") != std::string::npos);
}

// No unit has an estimate: the old pick (the nearest).
static void TestNoEstimateKeepsTheOldPick()
{
    DungeonPlan plan;
    plan.steps = {PullStep(40, {598})};
    Run r = Start(&plan);
    Facts f = Party();
    f.units = {Unit(51, 598, 40, 0), Unit(52, 598, 30, 0)};
    for (UnitFact& u : f.units)
        u.joinersRead = false;
    CHECK(Tick(r, f) == "pullback 52");
}

// The budget's start and ceiling by level.
static void TestBudgetStartAndCeiling()
{
    DungeonPlan plan;
    plan.steps = {PullStep(40, {598})};
    // Under-levelled (17 against 19): 1.
    Run u = Start(&plan);
    Facts fu = Party(17);
    fu.units = {Unit(61, 598, 30, 0, 19)};
    PullBudgetStart(u, fu);
    CHECK(u.pullBudget == 1 && u.pullBudgetNote.find("under the pack's level 19") != std::string::npos);
    // Level 20 against 18: 2, ceiling 2.
    Facts f20 = Party(20);
    f20.units = {Unit(62, 598, 30, 0, 18)};
    CHECK(PullBudgetCeiling(f20) == kPullBudgetLowCap);
    // Over-levelled (25 against 18) or level 30+: the configured ceiling.
    Facts over = Party(25);
    over.units = {Unit(63, 598, 30, 0, 18)};
    over.pullBudgetMax = 4;
    CHECK(PullBudgetCeiling(over) == 4);
    Facts high = Party(34);
    high.units = {Unit(64, 598, 30, 0, 33)};
    high.pullBudgetMax = 5;
    CHECK(PullBudgetCeiling(high) == 5);
}

// One fight: in combat, then out.
static void Fight(Run& r, Facts f, std::uint32_t dead = 0, bool wipe = false, bool pulled = true)
{
    r.pullBudgetPullSent = pulled;
    f.anyInCombat = true;
    f.dead = wipe ? f.total : dead;
    f.alive = f.total - f.dead;
    f.leadAlive = !wipe;
    PullBudgetTick(r, f);
    f.anyInCombat = false;
    PullBudgetTick(r, f);
}

// Growth after kCleanPullsToGrow clean fights up to the ceiling; a death halves; a wipe sets 1; capped below level 30.
static void TestBudgetGrowsAndShrinks()
{
    Facts f = Party(34);
    f.units = {Unit(71, 598, 30, 0, 33)};
    f.pullBudgetMax = 4;
    Run r;
    PullBudgetStart(r, f);
    CHECK(r.pullBudget == 2);
    Fight(r, f);
    Fight(r, f);
    CHECK(r.pullBudget == 2 && r.cleanPulls == 2);
    Fight(r, f);
    CHECK(r.pullBudget == 3 && r.pullBudgetNote == "pull budget 2 -> 3: 3 clean fights");
    for (int i = 0; i < 6; ++i)
        Fight(r, f);
    CHECK(r.pullBudget == 4); // the ceiling
    for (int i = 0; i < 3; ++i)
        Fight(r, f);
    CHECK(r.pullBudget == 4);
    Fight(r, f, 1);
    CHECK(r.pullBudget == 2 && r.pullBudgetNote == "pull budget 4 -> 2: a death in the fight");
    Fight(r, f, 0, true);
    CHECK(r.pullBudget == 1 && r.pullBudgetNote == "pull budget 2 -> 1: a wipe");
    // Below level 30, not over-levelled: it grows back to 2, never past it.
    Facts low = Party(20);
    low.units = {Unit(72, 598, 30, 0, 18)};
    Run l;
    l.pullBudget = 1;
    for (int i = 0; i < 12; ++i)
        Fight(l, low);
    CHECK(l.pullBudget == 2);
    // A fight no peel pull started (a patrol, a walk attacker): no growth; a death in it still halves.
    Run p;
    p.pullBudget = 1;
    for (int i = 0; i < 6; ++i)
        Fight(p, low, 0, false, false);
    CHECK(p.pullBudget == 1 && p.cleanPulls == 0);
    p.pullBudget = 2;
    Fight(p, low, 1, false, false);
    CHECK(p.pullBudget == 1);
    // The peel off: nothing changes.
    Facts offF = low;
    offF.peel = false;
    Run o;
    o.pullBudget = 2;
    Fight(o, offF, 1);
    CHECK(o.pullBudget == 2);
}

// The pick held while its pull has not gone out: a shifted estimate does not flip it while it stays within the budget.
static void TestHeldPickStays()
{
    DungeonPlan plan;
    plan.steps = {PullStep(40, {598})};
    Run r = Start(&plan);
    r.pullBudget = 2;
    Facts f = Party();
    f.units = {Unit(81, 598, 30, 1), Unit(82, 598, 40, 0)};
    r.peelPick = 81;
    std::string note;
    CHECK(PickPeel(r, f, note)->guid == 81); // 2 bodies, within the budget: kept over the 1-body unit
    f.units[0].joiners = 3;                  // a patrol walked up to it: 4 bodies, over
    CHECK(PickPeel(r, f, note)->guid == 82);
    r.peelPick = 0;
    CHECK(PickPeel(r, f, note)->guid == 82);
}

// A pre-pull crowd control mark is no pull: the pick stays held, no pull counts, no peel note; the pullback for the
// same unit follows on the next tick.
static void TestCcMarkIsNoPull()
{
    DungeonPlan plan;
    plan.steps = {PullStep(40, {1, 100})};
    plan.ccPriority = {100};
    Run r = Start(&plan);
    Facts f = Party();
    f.members[3].polymorph = true; // Zappy
    f.units = {Unit(1, 1, 10, 0), Unit(2, 100, 20, 0)};
    for (UnitFact& u : f.units)
        u.creatureType = kCreatureHumanoid;
    CHECK(Tick(r, f) == "cc moon 2 Zappy");
    CHECK(r.peelPick == 1 && !r.pullBudgetPullSent && r.note.find("peel:") == std::string::npos);
    CHECK(Tick(r, f) == "pullback 1");
    CHECK(r.peelPick == 0 && r.pullBudgetPullSent && r.note.find("peel: 1 brings 1 body") != std::string::npos);
}

int main()
{
    TestCcMarkIsNoPull();
    TestHeldPickStays();
    TestPeelTakesTheSmallestPull();
    TestWithinTheBudgetTheUsualOrder();
    TestAllOverTheBudgetTakesTheSmallest();
    TestNoEstimateKeepsTheOldPick();
    TestBudgetStartAndCeiling();
    TestBudgetGrowsAndShrinks();
    std::cout << "test_peel_pull_budget: ok\n";
    return 0;
}
