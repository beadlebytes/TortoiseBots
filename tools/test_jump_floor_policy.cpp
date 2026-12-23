// Standalone test for the jump floor rule: where a jump or knockback that ends far below its start may land.
// g++ -std=c++17 -Wall -Wextra tools/test_jump_floor_policy.cpp -o /tmp/test_jump_floor_policy && /tmp/test_jump_floor_policy

#include "../runtime/policy/movement/JumpFloorPolicy.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iostream>

using namespace ai::JumpFloorPolicy;

#define CHECK(x) \
    do { if (!(x)) { std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; std::exit(1); } } while (false)

static Facts StreetToTerrain()
{
    Facts facts;
    facts.startZ = 97.0f;
    facts.landZ = 59.0f;
    facts.tile = true;
    return facts;
}

// Stormwind: street 97, terrain 59, nothing walkable down there.
static void TestStreetToTerrainIsRefused()
{
    CHECK(Judge(StreetToTerrain()) == Verdict::Refuse);
}

// The same with the street's polygon under the point where the jump ended: it lands on the street, whatever is below.
static void TestFloorUnderTheFeetWins()
{
    Facts facts = StreetToTerrain();
    facts.feetFloor = true;
    CHECK(Judge(facts) == Verdict::Floor);
    facts.landPolygon = true;
    facts.landWater = true;
    CHECK(Judge(facts) == Verdict::Floor);
}

// Down a 30 yd hill onto walkable ground.
static void TestHillIsAllowed()
{
    Facts facts;
    facts.startZ = 130.0f;
    facts.landZ = 100.0f;
    facts.tile = true;
    facts.landPolygon = true;
    CHECK(Judge(facts) == Verdict::Polygon);
}

// Off a street into the canal: no polygon in the water.
static void TestCanalIsAllowed()
{
    Facts facts;
    facts.startZ = 97.0f;
    facts.landZ = 88.0f;
    facts.tile = true;
    facts.landWater = true;
    CHECK(Judge(facts) == Verdict::Water);
}

// Up to 5 yd below the start, and anything above it, is never judged.
static void TestSmallDropIsUntouched()
{
    Facts facts;
    facts.startZ = 97.0f;
    facts.tile = true;
    for (float landZ : {92.0f, 94.0f, 97.0f, 120.0f})
    {
        facts.landZ = landZ;
        CHECK(Judge(facts) == Verdict::Untouched);
    }
    facts.landZ = 91.9f;
    CHECK(Judge(facts) == Verdict::Refuse);
}

// Without a navmesh tile the answers of the probes mean nothing.
static void TestNoTileKeepsTheLanding()
{
    Facts facts = StreetToTerrain();
    facts.tile = false;
    CHECK(Judge(facts) == Verdict::NoTile);
    facts.landWater = true;
    CHECK(Judge(facts) == Verdict::NoTile);
}

static void TestLevelSeconds()
{
    CHECK(std::fabs(LevelSeconds(7.96f) - 0.825f) < 0.001f);
    CHECK(LevelSeconds(0.0f) == 0.0f);
    CHECK(LevelSeconds(-3.0f) == 0.0f);
}

// 37 yd straight down counts; a walk down a hill between two updates, a short drop and a climb do not.
static void TestSuddenDrop()
{
    CHECK(IsSuddenDrop(97.0f, 60.0f, 3.0f));
    CHECK(!IsSuddenDrop(97.0f, 60.0f, 60.0f));
    CHECK(!IsSuddenDrop(97.0f, 82.0f, 0.0f));
    CHECK(!IsSuddenDrop(60.0f, 97.0f, 0.0f));
}

// Guard 0: the old landing, whatever the rule says. Guard 1: only a missed floor changes anything.
static void TestGuard()
{
    for (Verdict verdict : {Verdict::Untouched, Verdict::NoTile, Verdict::Floor, Verdict::Polygon, Verdict::Water, Verdict::Refuse})
        for (bool fall : {false, true})
        {
            CHECK(Decide(false, verdict, fall) == Act::Keep);
            Act const wanted = verdict == Verdict::Refuse ? Act::GoBack : verdict == Verdict::Floor && !fall ? Act::ToFloor : Act::Keep;
            CHECK(Decide(true, verdict, fall) == wanted);
        }
}

static void TestNames()
{
    CHECK(!std::strcmp(Name(Act::GoBack), "back"));
    CHECK(!std::strcmp(Name(Verdict::Refuse), "refuse"));
    CHECK(!std::strcmp(Name(Verdict::Floor), "floor"));
}

int main()
{
    TestStreetToTerrainIsRefused();
    TestFloorUnderTheFeetWins();
    TestHillIsAllowed();
    TestCanalIsAllowed();
    TestSmallDropIsUntouched();
    TestNoTileKeepsTheLanding();
    TestLevelSeconds();
    TestSuddenDrop();
    TestGuard();
    TestNames();
    std::cout << "jump floor policy: all tests passed\n";
    return 0;
}
