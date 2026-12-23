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

// The falls through Stormwind's streets seen on 2026-12-23: the street's polygon is a little over the height the jump began
// at, and some of them have a walkable pocket at the landing.
static void TestFallsThroughTheStreet()
{
    struct Fall { char const* who; float startZ, streetZ, landZ; bool landPolygon; };
    for (Fall const& fall : {
        Fall{"Glitter 3:35:09", 95.6f, 97.93f, 59.9f, true},
        Fall{"Nightelfie 3:58:54", 95.0f, 95.50f, 59.5f, true},
        Fall{"Beastmane 4:02:47", 96.0f, 96.57f, 65.6f, false},
        Fall{"Illeera 4:06:42", 96.1f, 97.00f, 59.5f, false},
        Fall{"Wildcaller 4:09:39", 97.9f, 98.17f, 59.5f, true},
        Fall{"Beastmane 4:22:03", 96.0f, 96.56f, 66.9f, false},
        Fall{"Grimwalker 4:40:24", 94.2f, 94.36f, 59.5f, false}})
    {
        Facts facts;
        facts.startZ = fall.startZ;
        facts.landZ = fall.landZ;
        facts.tile = true;
        facts.landPolygon = fall.landPolygon;
        // Without the street's polygon: the rule of the first round.
        CHECK(Judge(facts) == (fall.landPolygon ? Verdict::Polygon : Verdict::Refuse));
        facts.overFound = true;
        facts.overZ = fall.streetZ;
        CHECK(Judge(facts) == Verdict::Through);
        facts.landWater = true;
        CHECK(Judge(facts) == Verdict::Through);
        // Back to the start, or no jump. Never a landing on the polygon.
        for (bool hitSomething : {false, true})
            CHECK(Decide(true, Judge(facts), hitSomething) == Act::GoBack);
        // A floor under the feet still wins.
        facts.feetFloor = true;
        CHECK(Judge(facts) == Verdict::Floor);
    }
}

// Beastmane 4:10:23 began under the city, off the navmesh: nothing over it at that height.
static void TestStartUnderTheCityIsRefused()
{
    Facts facts;
    facts.startZ = 74.4f;
    facts.landZ = 59.5f;
    facts.tile = true;
    CHECK(Judge(facts) == Verdict::Refuse);
}

// Off a walkway with a deck over the head: the deck is not a floor the bot fell through.
static void TestBridgeOverheadIsNoFloor()
{
    struct Bridge { float startZ, deckZ; };
    for (Bridge const& bridge : {Bridge{74.7f, 81.6f}, Bridge{99.7f, 104.8f}})
    {
        Facts facts;
        facts.startZ = bridge.startZ;
        facts.landZ = bridge.startZ - 10.0f;
        facts.tile = true;
        facts.overFound = true;
        facts.overZ = bridge.deckZ;
        facts.landPolygon = true;
        CHECK(Judge(facts) == Verdict::Polygon);
        facts.landPolygon = false;
        facts.landWater = true;
        CHECK(Judge(facts) == Verdict::Water);
    }
}

// Off a ledge: its polygon is at the start height, but beside the bot, not over it.
static void TestLedgeBesideIsNoFloor()
{
    Facts facts;
    facts.startZ = 97.0f;
    facts.landZ = 85.0f;
    facts.tile = true;
    facts.overFound = true;
    facts.overZ = 97.0f;
    facts.overSide = 1.0f;
    facts.landPolygon = true;
    CHECK(Judge(facts) == Verdict::Polygon);
}

// The limits of "a floor was passed". The polygon search can answer from outside its box, so both are checked here.
static void TestFloorPassed()
{
    CHECK(FloorPassed(97.0f, 97.0f, 0.0f));
    CHECK(FloorPassed(97.0f, 101.0f, 0.5f));
    CHECK(FloorPassed(97.0f, 93.0f, 0.5f));
    CHECK(!FloorPassed(97.0f, 101.1f, 0.0f));
    CHECK(!FloorPassed(97.0f, 92.9f, 0.0f));
    CHECK(!FloorPassed(97.0f, 97.0f, 0.51f));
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
        facts.overFound = false;
        CHECK(Judge(facts) == Verdict::Untouched);
        facts.overFound = true;
        facts.overZ = 97.0f;
        CHECK(Judge(facts) == Verdict::Untouched);
    }
    facts.overFound = false;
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
    facts.overFound = true;
    facts.overZ = facts.startZ;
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
    for (Verdict verdict : {Verdict::Untouched, Verdict::NoTile, Verdict::Floor, Verdict::Through, Verdict::Polygon, Verdict::Water, Verdict::Refuse})
        for (bool fall : {false, true})
        {
            CHECK(Decide(false, verdict, fall) == Act::Keep);
            Act const wanted = verdict == Verdict::Refuse || verdict == Verdict::Through ? Act::GoBack : verdict == Verdict::Floor && !fall ? Act::ToFloor : Act::Keep;
            CHECK(Decide(true, verdict, fall) == wanted);
        }
}

static void TestNames()
{
    CHECK(!std::strcmp(Name(Act::GoBack), "back"));
    CHECK(!std::strcmp(Name(Verdict::Refuse), "refuse"));
    CHECK(!std::strcmp(Name(Verdict::Floor), "floor"));
    CHECK(!std::strcmp(Name(Verdict::Through), "through"));
}

int main()
{
    TestStreetToTerrainIsRefused();
    TestFloorUnderTheFeetWins();
    TestFallsThroughTheStreet();
    TestStartUnderTheCityIsRefused();
    TestBridgeOverheadIsNoFloor();
    TestLedgeBesideIsNoFloor();
    TestFloorPassed();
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
