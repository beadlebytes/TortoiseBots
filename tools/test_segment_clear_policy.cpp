// S2 segment training: the spawns and objects of the rows before step X (runtime/SegmentClearPolicy.h).
#include "../runtime/SegmentClearPolicy.h"

#include <cstdlib>
#include <iostream>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using namespace TortoiseBots::SegmentClear;

static ai::PlanStep Row(ai::PlanStepKind kind, float x, float y, float z, float radius = 0.0f,
    std::vector<std::uint32_t> entries = {}, std::uint32_t entry = 0)
{
    ai::PlanStep s;
    s.kind = kind;
    s.x = x;
    s.y = y;
    s.z = z;
    s.radius = radius;
    s.entries = std::move(entries);
    s.entry = entry;
    return s;
}

static Spawn At(std::uint32_t low, std::uint32_t entry, float x, float y, float z, bool hostile = true)
{
    return Spawn{low, entry, x, y, z, hostile};
}

// A Deadmines-like stretch: move, pull 641 at (0,0) r 12, move on to (100,0), boss 642 at (100,40), wait_object 17153.
static std::vector<ai::PlanStep> Plan()
{
    return {
        Row(ai::PlanStepKind::Move, -50, 0, 50),
        Row(ai::PlanStepKind::Pull, 0, 0, 50, 12, {641}),
        Row(ai::PlanStepKind::Move, 100, 0, 50),
        Row(ai::PlanStepKind::Boss, 100, 40, 50, 0, {}, 642),
        Row(ai::PlanStepKind::WaitObject, 100, 60, 50, 0, {}, 17153),
        Row(ai::PlanStepKind::Move, 100, 80, 50),
    };
}

static void TestOwnership()
{
    std::vector<ai::PlanStep> const plan = Plan();
    std::vector<Spawn> const spawns = {
        At(1, 641, 5, 5, 50),      // the pull's (7.1 yd)
        At(2, 641, 12.5f, 0, 50),  // the pull's: 12.5 <= 12 + 1
        At(3, 641, 14, 0, 50),     // past the pull's reach, on the leg (0,0)-(100,0): the route's
        At(4, 642, 100, 65, 50),   // the boss's: 25 yd, a boss reaches 30
        At(5, 999, 50, 15, 50),    // a hostile 15 yd off the leg: the route's
        At(6, 999, 50, 25, 50),    // 25 yd off: nobody's
        At(7, 999, 50, 10, 70),    // 20 yd above the leg: nobody's
        At(8, 999, 50, 5, 50, false), // friendly on the leg: nobody's
        At(9, 643, 100, 40, 50),   // Sneed, a summon no row lists, 40 yd from the leg's end: nobody's
    };
    // Before the boss (step 4, index 3): the pull's units and the route; the boss row itself is not before.
    std::vector<Owned> owned = OwnBefore(plan, 3, spawns);
    CHECK(owned.size() == 4);
    CHECK(owned[0].spawn == 0 && owned[0].owner == Owner::Row && owned[0].row == 1);
    CHECK(owned[1].spawn == 1 && owned[1].owner == Owner::Row);
    CHECK(owned[2].spawn == 2 && owned[2].owner == Owner::Route && owned[2].row == 1);
    CHECK(owned[3].spawn == 4 && owned[3].owner == Owner::Route);
    // Past the boss: his spawn is the boss row's, and the leg to him takes Sneed (ejected on the shredder's spot).
    owned = OwnBefore(plan, 4, spawns);
    CHECK(owned.size() == 6 && owned[3].spawn == 3 && owned[3].owner == Owner::Row && owned[3].row == 3);
    CHECK(owned[5].spawn == 8 && owned[5].owner == Owner::Route && owned[5].row == 2);
    // The leg ends where the rows before X end: from the start nothing is before.
    CHECK(OwnBefore(plan, 0, spawns).empty());
    // A smaller sweep: the 15 yd one is out.
    CHECK(OwnBefore(plan, 3, spawns, 12.0f).size() == 3);
}

static void TestObjectRows()
{
    std::vector<ai::PlanStep> plan = Plan();
    plan.push_back(Row(ai::PlanStepKind::Open, 10, 10, 50, 0, {}, 13965));
    plan.push_back(Row(ai::PlanStepKind::Open, 0, 0, 0, 0, {}, 13965)); // no point: not read
    std::vector<std::size_t> const rows = ObjectRows(plan);
    CHECK(rows.size() == 2 && rows[0] == 4 && rows[1] == 6);
}

static void TestAuditLine()
{
    std::vector<ai::PlanStep> const plan = Plan();
    std::vector<Spawn> const spawns = {At(1, 641, 5, 5, 50), At(3, 641, 14, 0, 50), At(5, 999, 50, 15, 50)};
    std::vector<Owned> const owned = OwnBefore(plan, 3, spawns);
    std::vector<ObjectRead> const objects = {ObjectRead{17153, 26185, 1, 1}, ObjectRead{17153, 26185, 1, 1},
        ObjectRead{13965, 26000, -1, 1}};
    std::string const line = AuditLine(3, 253, "boss", objects, {{1, 0}, {2, 1}}, spawns, owned, {false, true, false});
    CHECK(line == "run audit at 4/253 boss: objects 17153@26185=1 13965@26000=u1; data 1=0 2=1; before: rows 0/1 alive, "
                  "route 1/2 alive (641@3 step 2)");
    std::string const empty = AuditLine(0, 5, "move", {}, {}, {}, {}, {});
    CHECK(empty == "run audit at 1/5 move: objects none; data none; before: rows 0/0 alive, route 0/0 alive");
}

static void TestStageAndDoneLine()
{
    std::vector<ai::PlanStep> plan = Plan();
    CHECK(StagePoint(plan, 0) == -1);
    CHECK(StagePoint(plan, 3) == 2); // the boss row at 3: staged where the move before it stood
    CHECK(StagePoint(plan, 99) == 5);
    plan[2] = Row(ai::PlanStepKind::Move, 0, 0, 0); // no point: the row before it
    CHECK(StagePoint(plan, 3) == 1);

    ClearCounts c;
    c.ms = 4200;
    c.killedRows = 12;
    c.killedRoute = 3;
    c.killedSweep = 1;
    c.absent = 2;
    c.objects = " 13965@26000=1";
    c.staged = 5;
    c.stageRow = 2;
    c.x = 100.0f;
    c.y = 0.04f;
    c.z = 50.0f;
    CHECK(ClearDoneLine(3, c) == "clear: steps 1-3 done in 4200 ms: killed 16 (rows 12, route 3, sweep 1), absent 2; "
                                 "objects 13965@26000=1; doors none; staged 5 bots at 100.0 0.0 50.0 (step 3)");
    c.stageRow = -1;
    c.objects.clear();
    c.doors = " 16397@26185=1 17153@26183=0";
    c.left = {"object 17153@26185 not found"};
    CHECK(ClearDoneLine(3, c) == "clear: steps 1-3 done in 4200 ms: killed 16 (rows 12, route 3, sweep 1), absent 2; "
                                 "objects none; doors 16397@26185=1 17153@26183=0; staged 5 bots at 100.0 0.0 50.0 "
                                 "(where they stood); left: object 17153@26185 not found");
}

static void TestNearRouteAndMaps()
{
    std::vector<ai::PlanStep> const plan = Plan(); // legs (-50,0)-(0,0)-(100,0)-(100,40)-(100,60)-(100,80) at z 50
    CHECK(NearRouteBefore(plan, 3, 50, 15, 50));   // 15 yd off the leg (0,0)-(100,0)
    CHECK(!NearRouteBefore(plan, 3, 50, 25, 50));  // past 20 yd
    CHECK(!NearRouteBefore(plan, 3, 50, 5, 70));   // 20 above
    CHECK(!NearRouteBefore(plan, 3, 110, 30, 50)); // by the leg to the boss row, which starts at step 3: not before it
    CHECK(NearRouteBefore(plan, 4, 110, 30, 50));
    CHECK(!NearRouteBefore(plan, 0, -50, 0, 50));
    CHECK(MapListed("36", 36) && MapListed("36, 349", 349) && MapListed(" 349 36 ", 36));
    CHECK(!MapListed("36", 3) && !MapListed("136", 36) && !MapListed("", 36) && !MapListed("3 6", 36));
}

int main()
{
    TestOwnership();
    TestObjectRows();
    TestAuditLine();
    TestStageAndDoneLine();
    TestNearRouteAndMaps();
    std::cout << "test_segment_clear_policy: ok\n";
    return 0;
}
