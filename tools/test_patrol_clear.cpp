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

// R9c patrol mode 2 (patrol first), a step-74-style pair (Overseer 634 + Evoker 1729 in one formation): near the pack it
// waits; once its live spot is the assist radius + the margin (10 + 2 yd) from every pack and in the tank's shot and
// sight, the patrol itself is pulled (a hop pull, no pull of the step), then the pack's own pull goes once it is gone.
// No window: the rest lines, the budget, a patrol that never came, and the wait cap's fallback to mode 1, after which
// that patrol (never clear of its packs) is mode 1 at once.
static void TestPatrolFirst()
{
    DungeonPlan plan;
    plan.steps = {PullStep(30, {598})};
    auto pair = [](float x, float y)
    {
        std::vector<UnitFact> p = {Patrol(79188, 1729, x, y, 79188), Patrol(79151, 634, x + 1, y + 1, 79188)};
        for (UnitFact& u : p)
            u.losLead = true;
        return p;
    };
    Facts f = Party();
    f.patrolMode = 2;
    f.leadShotYd = 36;
    f.units = {Miner()};
    f.patrolPackSpots = {StandHostile{30.0f, 0.0f, 0.0f, 598}};
    Run r = Start(&plan);
    f.standPatrols = pair(25, 5); // 7 yd from the miner: inside its assist reach
    CHECK(Tick(r, f).empty());
    CHECK(r.note.find("; patrol first: 7.1 yd from a pack, needs 12.0") != std::string::npos);
    CHECK(r.patrolModeLines.size() == 1 && r.patrolModeLines[0].find("patrol mode 2: wait patrol 1729 ") == 0);
    CHECK(r.patrolModeLines[0].find("; refused") == std::string::npos); // no counts on "wait"
    CHECK(r.patrolRefusedDist == 1);
    {
        // A wider margin (the genome's patrolPullMarginYd) or assist radius moves the line.
        Run m = Start(&plan);
        Facts g = f;
        g.standPatrols = pair(10, 15); // 25 yd from the miner
        g.patrolPullMarginYd = 8;
        g.assistRadiusYd = 20;
        CHECK(Tick(m, g).empty() && m.note.find("25.0 yd from a pack, needs 28.0") != std::string::npos);
        g.assistRadiusYd = 10;
        CHECK(Tick(m, g) == "pullback 79188");
    }
    f.standPatrols = pair(-12, 22); // 25 yd from the party, 48 yd from the miner
    CHECK(Tick(r, f) == "pullback 79188");
    CHECK(r.pulls == 0 && r.pullHop && r.note.find("patrol first: pulling the patrol 1729 ") == 0);
    CHECK(r.joinerPack.count(79188) && r.joinerPack.count(79151)); // the Overseer walks with it: no joiner
    CHECK(r.patrolModeLines.size() == 2 && r.patrolModeLines[1].find("patrol mode 2: pull-patrol patrol 1729 ") == 0);
    CHECK(r.patrolModeLines[1].find(" yd from nearest pack) for 598 ") != std::string::npos);
    CHECK(r.patrolModeLines[1].find("; refused sight=0 (no shot 0, past shot 0, out of sight 0; sightFrom=lead 0.0 0.0 0.0, "
                                    "shot 36.0 yd) dist=1 budget=0, best pack clearance 30.0 yd") != std::string::npos);

    // ... the pair is dead (gone from the read): the pack's pull goes.
    Run after = Start(&plan);
    f.standPatrols.clear();
    CHECK(Tick(after, f) == "pullback 79144");

    // No window: out of sight, the party under its rest lines, a formation over the budget, a patrol that never came.
    Run w = Start(&plan);
    f.standPatrols = pair(-12, 22);
    for (UnitFact& u : f.standPatrols)
        u.losLead = false;
    CHECK(Tick(w, f).empty() && w.note.find("patrol first: out of the tank's sight") != std::string::npos);
    f.standPatrols = pair(-12, 22);
    f.minHealthPct = 70;
    CHECK(Tick(w, f).empty() && w.note.find("patrol first: the party is not at its rest lines") != std::string::npos);
    f.minHealthPct = 100;
    w.pullBudget = 1;
    CHECK(Tick(w, f).empty() && w.note.find("patrol first: 2 bodies, over the pull budget of 1") != std::string::npos);
    w.pullBudget = 0;
    w.neverCame.insert(79188);
    CHECK(Tick(w, f).empty() && w.note.find("patrol first: it cannot be pulled") != std::string::npos);

    CHECK(w.patrolRefusedSight == 1 && w.patrolRefusedBudget == 1);

    // The wait cap (patrolWaitCapMs) with no window: mode 1 for the step, one fallback line.
    Run fb = Start(&plan);
    f.standPatrols = pair(25, 5);
    std::string order;
    int ticks = 0;
    while ((order = Tick(fb, f)).empty() && fb.patrolClearMs <= f.patrolWaitCapMs && ticks < 1000)
        ++ticks;
    CHECK(order.empty() && fb.note.find("patrol first: no window in 60 s, waiting it out") != std::string::npos);
    CHECK(fb.patrolModeLines.size() == 2 && fb.patrolModeLines[1].find("patrol mode 2: fallback-wait patrol 1729 ") == 0);
    CHECK(PatrolRemembers(fb, 79188, kPatrolNeverClear)); // never 12 yd clear of the miner in the whole cap
    f.standPatrols = pair(-12, 22); // a window now: too late, the step waits it out as mode 1
    CHECK(Tick(fb, f).empty() && fb.patrolModeLines.size() == 2);
    // The step again (a resume): that patrol is mode 1 at once, no window asked even when one is open.
    ResetStep(fb);
    f.standPatrols = pair(10, 15);
    CHECK(Tick(fb, f).empty() && fb.note.find("patrol first: this patrol never got 12.0 yd clear") != std::string::npos);
    CHECK(fb.patrolModeLines.back().find("patrol mode 2: mode1-never-clear patrol 1729 ") == 0);

    // A patrol that got clear once (but out of sight then) is not marked: its next step asks the window again.
    Run seen = Start(&plan);
    f.standPatrols = pair(10, 15);
    for (UnitFact& u : f.standPatrols)
        u.losLead = false;
    ticks = 0;
    while ((order = Tick(seen, f)).empty() && seen.patrolClearMs <= f.patrolWaitCapMs && ticks < 1000)
        ++ticks;
    CHECK(seen.patrolRefusedSight > 0 && !PatrolRemembers(seen, 79188, kPatrolNeverClear));
}

// R122: with the pull stand and the stand discipline off, Facts::leadShotYd is never read, and every mode-2 window
// failed on "sight" (59 of 59). Mode 2 reads its own pull range (Facts::patrolShotYd); none read, past it, and out of
// sight are told apart on the mode line.
static void TestPatrolFirstShotRange()
{
    DungeonPlan plan;
    plan.steps = {PullStep(30, {598})};
    auto pair = [](float x, float y, bool sight)
    {
        std::vector<UnitFact> p = {Patrol(79188, 1729, x, y, 79188), Patrol(79151, 634, x + 1, y + 1, 79188)};
        for (UnitFact& u : p)
            u.losLead = sight;
        return p;
    };
    Facts f = Party();
    f.patrolMode = 2;
    f.units = {Miner()};
    f.patrolPackSpots = {StandHostile{30.0f, 0.0f, 0.0f, 598}};
    f.standPatrols = pair(-12, 22, true); // 25 yd off, 48 yd from the miner: a window, given a shot
    {
        Run r = Start(&plan); // nothing read: the R122 case
        CHECK(Tick(r, f).empty() && r.note.find("patrol first: no pull range read for the tank") != std::string::npos);
        CHECK(r.patrolRefusedSight == 1 && r.patrolRefusedNoShot == 1 && r.patrolRefusedRange == 0);
    }
    {
        Run r = Start(&plan);
        f.patrolShotYd = 36; // mode 2's own read (a 30 yd shot less its margin falls short of 25.1 yd)
        CHECK(Tick(r, f) == "pullback 79188");
        CHECK(r.patrolModeLines.back().find("patrol mode 2: pull-patrol patrol 1729 ") == 0);
        CHECK(r.patrolModeLines.back().find("shot 36.0 yd)") != std::string::npos);
    }
    {
        Run r = Start(&plan);
        f.patrolShotYd = 20; // in sight, past the shot
        CHECK(Tick(r, f).empty() && r.note.find("yd off, past the tank's shot") != std::string::npos);
        CHECK(r.patrolRefusedSight == 1 && r.patrolRefusedRange == 1 && r.patrolRefusedNoShot == 0);
        f.standPatrols = pair(-12, 22, false);
        f.patrolShotYd = 36;
        CHECK(Tick(r, f).empty() && r.note.find("out of the tank's sight") != std::string::npos);
        CHECK(r.patrolRefusedSight == 2 && r.patrolRefusedRange == 1 && r.patrolRefusedNoShot == 0);
    }
    {
        Run r = Start(&plan);
        f.standPatrols = pair(-12, 22, true);
        f.patrolShotYd = 20;
        f.leadShotYd = 36; // the pull stand's read goes first: no "past the shot" from the 20
        CHECK(Tick(r, f) == "pullback 79188");
    }
}

// Telemetry register row 7: a patrol mode decision logs once per step, even when two patrols take turns holding the
// pull or the step is entered again; a new step logs it again.
static void TestPatrolLineOncePerStep()
{
    DungeonPlan plan;
    plan.steps = {PullStep(30, {598}), PullStep(30, {598})};
    Run r = Start(&plan);
    Facts f = Party();
    UnitFact const a = Patrol(1, 1729, 10, 15, 1);
    UnitFact const b = Patrol(2, 634, 10, 15, 2);
    UnitFact const pick = Miner();
    NotePatrolMode(r, f, "wait", a, 20, pick);
    NotePatrolMode(r, f, "wait", b, 20, pick);
    NotePatrolMode(r, f, "wait", a, 20, pick); // a again: logged already this step
    CHECK(r.patrolModeLines.size() == 2);
    ResetStep(r);                              // the step entered again
    NotePatrolMode(r, f, "wait", a, 20, pick);
    CHECK(r.patrolModeLines.size() == 2);
    NotePatrolMode(r, f, "pull-at-once", a, 20, pick); // a new decision
    CHECK(r.patrolModeLines.size() == 3);
    r.step = 1;                                // the next step logs it again
    NotePatrolMode(r, f, "wait", a, 20, pick);
    CHECK(r.patrolModeLines.size() == 4);
}

// AiPlayerbot.DungeonRunPatrolHoldOnce (Mr. Smite step 218: two patrollers loop through the step, never both away, and
// the 90 s hold restarted on every re-pull): a patrol's hold runs its full wait once per step; a re-pull of the step
// pulls at once with that patrol near, one "patrol hold spent" line. The same patrol on another step, and another
// patrol, still get their hold. Off: as before.
static void TestHoldOncePerRun()
{
    DungeonPlan plan;
    plan.steps = {PullStep(30, {598}), PullStep(30, {598})};
    Run r = Start(&plan);
    Facts f = Party();
    f.patrolHoldOnce = true;
    f.units = {Miner()};
    f.standPatrols = {Patrol(79188, 1729, 42, -2, 79188)};
    std::string order;
    int ticks = 0;
    while ((order = Tick(r, f)).empty() && ticks < 1000)
        ++ticks;
    CHECK(order == "pullback 79144" && r.patrolClearMs >= kPatrolClearWaitMs);
    CHECK(PatrolRemembers(r, 79188, kPatrolHoldSpent) && !PatrolRemembers(r, 79188, kPatrolNeverClear));
    CHECK(r.patrolModeLines.size() == 3 && r.patrolModeLines[2] == "patrol hold spent: 0x0000000000013554 step 1");
    // The re-pull (the step again): no second hold, the pull goes at once; no second line.
    ResetStep(r);
    r.patrolModeLines.clear();
    CHECK(Tick(r, f) == "pullback 79144");
    CHECK(r.note.find("patrol clear: the patrol 1729 held a pull its full 90 s earlier on this step, pulling at once") !=
        std::string::npos);
    for (std::string const& line : r.patrolModeLines)
        CHECK(line.find("patrol hold spent") == std::string::npos);
    // The same patrol holding another step (another room, other packs): its hold runs again there.
    NextStep(r, "pack cleared");
    CHECK(r.step == 1 && !PatrolRemembers(r, 79188, kPatrolHoldSpent));
    CHECK(Tick(r, f).empty() && r.note.find("waiting for the patrol 1729 to walk past") == 0);
    // Another patrol still holds its first pull.
    ResetStep(r);
    f.standPatrols = {Patrol(79200, 1730, 42, -2, 79200)};
    CHECK(Tick(r, f).empty() && r.note.find("waiting for the patrol 1730 to walk past") == 0);
    // Off: the re-pull waits again (the memory is not read).
    Run off = Start(&plan);
    Facts g = Party();
    g.units = {Miner()};
    g.standPatrols = {Patrol(79188, 1729, 42, -2, 79188)};
    ticks = 0;
    while ((order = Tick(off, g)).empty() && ticks < 1000)
        ++ticks;
    CHECK(order == "pullback 79144" && !PatrolRemembers(off, 79188, kPatrolHoldSpent));
    ResetStep(off);
    CHECK(Tick(off, g).empty() && off.note.find("waiting for the patrol 1729 to walk past") == 0);
}

// The hold near the pull (AiPlayerbot.DungeonRunPatrolHoldNearPull; mine_a step 2, R124c/R132): an Evoker 31 yd from
// the miner on its far side is past the way's 30 yd and holds nothing with the key off; with it on, it holds within
// its aggro reach + 5 yd of the pick ("pull") or of the fight spot, the way back's anchor ("fight").
static void TestHoldNearPull()
{
    DungeonPlan plan;
    plan.steps = {PullStep(30, {598})};
    Facts f = Party();
    f.patrolClearYd = kPatrolClearYd;
    f.units = {Miner()};
    float yd = 0.0f;
    const char* src = nullptr;
    Run r = Start(&plan);
    r.anchorX = 0.0f;
    r.anchorY = 0.0f;
    UnitFact evoker = Patrol(79139, 1729, 52, 22, 79139);
    evoker.aggroYd = 28.0f; // reach 33
    f.standPatrols = {evoker};
    CHECK(!PatrolClearHolder(r, f, f.units[0], yd, kPatrolClearYd, nullptr, nullptr, &src));
    f.patrolHoldNearPull = true;
    CHECK(PatrolClearHolder(r, f, f.units[0], yd, kPatrolClearYd, nullptr, nullptr, &src));
    CHECK(std::string(src) == "pull" && yd > 30.5f && yd < 31.5f);
    // A reach not read holds by the way only.
    f.standPatrols[0].aggroYd = -1.0f;
    CHECK(!PatrolClearHolder(r, f, f.units[0], yd, kPatrolClearYd, nullptr, nullptr, &src));
    // Out of its reach of both: nothing.
    f.standPatrols[0].aggroYd = 20.0f; // reach 25
    CHECK(!PatrolClearHolder(r, f, f.units[0], yd, kPatrolClearYd, nullptr, nullptr, &src));
    // ... but once the step has waited, the release margin widens the reach as it does the way's (40 - 30 = 10).
    CHECK(PatrolClearHolder(r, f, f.units[0], yd, kPatrolClearReleaseYd, nullptr, nullptr, &src));
    // The fight spot: a pullback fights at the anchor, 40 yd west of the party; a patrol 31 yd north of it.
    r.anchorX = -40.0f;
    UnitFact west = Patrol(79140, 1729, -40, 31, 79140);
    west.aggroYd = 28.0f;
    f.standPatrols = {west};
    CHECK(PatrolClearHolder(r, f, f.units[0], yd, kPatrolClearYd, nullptr, nullptr, &src));
    CHECK(std::string(src) == "fight" && yd > 30.5f && yd < 31.5f);
    // The way still wins where it holds, and says so.
    f.standPatrols = {Patrol(1, 1729, 15, 20, 1)};
    CHECK(PatrolClearHolder(r, f, f.units[0], yd, kPatrolClearYd, nullptr, nullptr, &src) && std::string(src) == "way");
}

// The "none held" line: once per (step, pick) on a pull the patrol clear let go, key off too, with the nearest
// patrol's distances; the hold's own lines carry src=.
static void TestNoneHeldLine()
{
    DungeonPlan plan;
    plan.steps = {PullStep(30, {598})};
    Facts f = Party();
    f.patrolClearYd = kPatrolClearYd;
    f.units = {Miner()};
    Run r = Start(&plan);
    UnitFact evoker = Patrol(79139, 1729, 52, 22, 79139);
    evoker.aggroYd = 28.0f;
    f.standPatrols = {evoker};
    std::string const order = Tick(r, f);
    CHECK(order == "pullback 79144");
    std::size_t none = 0;
    for (std::string const& line : r.patrolModeLines)
        if (line.find("patrol clear: none held for 598 " + GuidArg(79144) + ": nearest patrol 1729 " + GuidArg(79139) + " ") == 0)
        {
            ++none;
            CHECK(line.find(" yd of the pull, ") != std::string::npos && line.find("reach 33.0") != std::string::npos);
            CHECK(line.find("near pull off)") != std::string::npos);
        }
    CHECK(none == 1);
    // With the key on, the same Evoker holds, and the wait line names the rule.
    Run held = Start(&plan);
    f.patrolHoldNearPull = true;
    CHECK(Tick(held, f).empty());
    CHECK(held.note.find("waiting for the patrol 1729 to walk past (") == 0 && held.note.find("src=pull") != std::string::npos);
    CHECK(held.patrolModeLines.size() == 1 && held.patrolModeLines[0].find(" src=pull") != std::string::npos);
}

int main()
{
    TestPatrolLineOncePerStep();
    TestReleaseMargin();
    TestWaitsForThePatrolToWalkOff();
    TestWhatHolds();
    TestWaitIsBounded();
    TestPatrolFirst();
    TestPatrolFirstShotRange();
    TestHoldOncePerRun();
    TestHoldNearPull();
    TestNoneHeldLine();
    std::cout << "test_patrol_clear: ok\n";
    return 0;
}
