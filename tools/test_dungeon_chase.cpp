// Standalone regression test for the H5 chase line (runtime/DungeonChasePolicy.h): the reason order, the fire
// conditions at their edges, the pack match (nearest fight row, radius floor, cleared or not, none) and the line's keys.
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra tools/test_dungeon_chase.cpp -o /tmp/test_dungeon_chase
//   /tmp/test_dungeon_chase
//   (or cl /std:c++17 /EHsc /W4 tools\test_dungeon_chase.cpp)

#include "../runtime/DungeonChasePolicy.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

using namespace TortoiseBots::DungeonChase;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

static bool Has(std::string const& line, char const* part)
{
    return line.find(part) != std::string::npos;
}

static void TestClassify()
{
    // RTI wins over everything, even inside a run order.
    CHECK(Classify("attack rti target", true, true, true, true) == Reason::SkullRti);
    CHECK(Classify("attack my target", true, false, false, false) == Reason::PlanPull);
    CHECK(Classify("attack my target", true, true, false, false) == Reason::FightForward);
    CHECK(Classify("attack my target", false, true, true, true) == Reason::MastersTarget);
    CHECK(Classify("dps assist", false, false, true, true) == Reason::OwnAttacker);
    CHECK(Classify("attack anything", false, false, false, true) == Reason::GroupAssist);
    CHECK(Classify("dps assist", false, false, false, false) == Reason::GroupAssist);
    CHECK(Classify("tank assist", false, false, false, false) == Reason::GroupAssist);
    CHECK(Classify("attack anything", false, false, false, false) == Reason::Other);
    CHECK(std::strcmp(ReasonName(Reason::SkullRti), "skull/RTI") == 0);
    CHECK(std::strcmp(ReasonName(Reason::MastersTarget), "master's target") == 0);
}

static void TestFire()
{
    CHECK(!ShouldFire(25.0f, 25.0f, 8.0f, true));   // all at the edge: quiet
    CHECK(!ShouldFire(10.0f, -1.0f, -8.0f, true));  // no anchor
    CHECK(ShouldFire(25.1f, -1.0f, 0.0f, true));
    CHECK(ShouldFire(0.0f, 25.1f, 0.0f, true));
    CHECK(ShouldFire(0.0f, -1.0f, 8.1f, true));
    CHECK(ShouldFire(0.0f, -1.0f, -8.1f, true));
    CHECK(ShouldFire(0.0f, -1.0f, 0.0f, false));    // new aggro alone fires
}

static void TestPack()
{
    std::vector<Step> steps;
    CHECK(std::strcmp(PackCleared(steps, 0, 0, 0), "none") == 0);
    Step move; // a move row right on the target never matches
    move.x = 0; move.y = 0; move.z = 0;
    steps.push_back(move);
    CHECK(std::strcmp(PackCleared(steps, 0, 0, 0), "none") == 0);
    Step a; a.fight = true; a.x = 10; a.y = 0; a.z = 0; a.radius = 5; a.cleared = true;  // 10 yd: in by the 15 yd floor
    Step b; b.fight = true; b.x = 0; b.y = 4; b.z = 0; b.radius = 0; b.cleared = false;  // 4 yd: nearer
    steps.push_back(a);
    CHECK(std::strcmp(PackCleared(steps, 0, 0, 0), "1") == 0);
    steps.push_back(b);
    CHECK(std::strcmp(PackCleared(steps, 0, 0, 0), "0") == 0);
    CHECK(std::strcmp(PackCleared(steps, 0, 0, 16), "none") == 0);
    Step wide; wide.fight = true; wide.x = 40; wide.y = 0; wide.z = 0; wide.radius = 30; wide.cleared = true;
    std::vector<Step> one{wide};
    CHECK(std::strcmp(PackCleared(one, 15, 0, 0), "1") == 0);  // 25 yd, inside its own 30 yd radius
    CHECK(std::strcmp(PackCleared(one, 5, 0, 0), "none") == 0); // 35 yd
}

static void TestFormat()
{
    Line l;
    l.bot = "Tankbot"; l.role = "tank"; l.led = "run"; l.hire = true;
    l.entry = 4291; l.guidLow = 12345; l.packCleared = "0";
    l.leaderYd = 31.26f; l.anchorYd = -1.0f; l.dz = -9.04f; l.pathYd = 44.6f;
    l.tgtCombat = "none"; l.reason = Reason::GroupAssist; l.action = "dps assist";
    std::string const s = Format(l);
    CHECK(s.rfind("chase: bot=Tankbot ", 0) == 0);
    CHECK(Has(s, "role=tank hire=1 led=run target=4291/12345 packcleared=0"));
    CHECK(Has(s, "d_leader=31.3 d_anchor=-1.0 dz=-9.0 path=45"));
    CHECK(Has(s, "tgtcombat=none reason=group-assist"));
    CHECK(!Has(s, "(dps assist)"));
    l.reason = Reason::Other; l.action = "attack anything";
    CHECK(Has(Format(l), "reason=other(attack anything)"));
}

int main()
{
    TestClassify();
    TestFire();
    TestPack();
    TestFormat();
    std::printf("test_dungeon_chase: %d checks passed\n", checks);
    return 0;
}
