// Standalone test for `.bot make` (runtime/BotOrderPolicy.h): the grammar and the draw.
//
// Build and run (from the repo root):
//   g++ -std=c++17 -Wall -Wextra tools/test_bot_order_policy.cpp -o /tmp/test_bot_order_policy
//   /tmp/test_bot_order_policy

#include "../runtime/BotOrderPolicy.h"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>

using namespace TortoiseBots;
using namespace TortoiseBots::BotOrder;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

// Vanilla combos plus Turtle's goblin and high elf (playercreateinfo, abridged to what the tests need).
static bool Valid(uint8_t race, uint8_t cls)
{
    static std::set<std::pair<int, int>> const combos = {
        {1, 1}, {1, 2}, {1, 4}, {1, 5}, {1, 8}, {1, 9},
        {2, 1}, {2, 3}, {2, 4}, {2, 7}, {2, 9},
        {3, 1}, {3, 2}, {3, 3}, {3, 4}, {3, 5},
        {4, 1}, {4, 3}, {4, 4}, {4, 5}, {4, 11},
        {5, 1}, {5, 4}, {5, 5}, {5, 8}, {5, 9},
        {6, 1}, {6, 3}, {6, 7}, {6, 11},
        {7, 1}, {7, 4}, {7, 8}, {7, 9},
        {8, 1}, {8, 3}, {8, 4}, {8, 5}, {8, 7}, {8, 8},
        {9, 1}, {9, 3}, {9, 4}, {9, 8}, {9, 9},
        {10, 2}, {10, 3}, {10, 4}, {10, 5}, {10, 8},
    };
    return combos.count({race, cls}) != 0;
}

static void TestParse()
{
    Request q;
    CHECK(Parse("10 faction=horde class=mage spec=frost level=18-24 ilvl=30 zone=17 names=rp create seed=42", q).empty());
    CHECK(q.count == 10 && q.faction == Faction::Horde && q.cls == kHireClassMage && q.spec == "frost");
    CHECK(q.levelMin == 18 && q.levelMax == 24 && q.gear == Gear::Ilvl && q.gearValue == 30);
    CHECK(q.place == Place::Zone && q.zone == 17 && q.names == Names::Rp && !q.login && q.seedSet && q.seed == 42);

    Request b;
    CHECK(Parse("5 warrior tank alliance level=20 gear=blue at=0,-9466.5,21,56 dry", b).empty());
    CHECK(b.cls == kHireClassWarrior && b.role == kHireRoleTank && b.faction == Faction::Alliance);
    CHECK(b.levelMin == 20 && b.levelMax == 20 && b.gear == Gear::Quality && b.gearValue == 3);
    CHECK(b.place == Place::At && b.map == 0 && b.x == -9466.5f && b.z == 56.0f && b.dry && b.login);

    Request n;
    CHECK(Parse("3 near=Jeffhero", n).empty() && n.place == Place::Near && n.nearName == "Jeffhero");

    Request e;
    CHECK(!Parse("", e).empty());                         // no count
    CHECK(!Parse("0", e).empty());                        // count range
    CHECK(!Parse("201", e).empty());
    CHECK(!Parse("5 spec=frost", e).empty());             // spec needs a class
    CHECK(!Parse("5 level=30-20", e).empty());            // low to high
    CHECK(!Parse("5 level=61", e).empty());
    CHECK(!Parse("5 race=orc faction=alliance", e).empty());
    CHECK(!Parse("5 zone=12 near=Bob", e).empty());       // one place only
    CHECK(!Parse("5 at=0,1,2", e).empty());
    CHECK(!Parse("5 level=20 spread", e).empty());        // spread needs a range
    CHECK(!Parse("5 bogus=1", e).empty());
    CHECK(!Parse("5 wizard", e).empty());
}

static void TestDrawRespectsSwitches()
{
    Request q;
    CHECK(Parse("200 faction=horde role=healer level=18-24", q).empty());
    std::mt19937 rng(7);
    std::vector<Pick> picks;
    CHECK(Draw(q, Valid, false, rng, picks).empty());
    CHECK(picks.size() == 200);
    std::set<int> classes;
    for (Pick const& p : picks)
    {
        CHECK(IsHordeRace(p.race) && Valid(p.race, p.cls));
        CHECK(p.role == kHireRoleHealer);
        CHECK(p.level >= 18 && p.level <= 24);
        CHECK(p.gender <= 1);
        classes.insert(p.cls);
    }
    // Horde healers: priest, shaman, druid (no paladin).
    CHECK(classes == std::set<int>({kHireClassPriest, kHireClassShaman, kHireClassDruid}));
}

static void TestSpecAndShamanTank()
{
    Request q;
    CHECK(Parse("20 class=mage spec=frost", q).empty());
    std::mt19937 rng(1);
    std::vector<Pick> picks;
    CHECK(Draw(q, Valid, false, rng, picks).empty());
    for (Pick const& p : picks)
        CHECK(p.cls == kHireClassMage && p.specIndex == 0 && p.role == kHireRoleDps);

    // Shaman tanks only with the switch on.
    Request t;
    CHECK(Parse("5 class=shaman role=tank", t).empty());
    CHECK(!Draw(t, Valid, false, rng, picks).empty());
    CHECK(Draw(t, Valid, true, rng, picks).empty());
    for (Pick const& p : picks)
        CHECK(p.specIndex == 3 && p.role == kHireRoleTank);

    // A spec word the class has not.
    Request w;
    CHECK(Parse("5 class=mage spec=holy", w).empty());
    CHECK(!Draw(w, Valid, false, rng, picks).empty());
    // A race the class cannot be.
    Request r;
    CHECK(Parse("5 race=tauren class=mage", r).empty());
    CHECK(!Draw(r, Valid, false, rng, picks).empty());
}

static void TestSpreadAndSeed()
{
    Request q;
    CHECK(Parse("5 level=10-60 spread", q).empty());
    std::mt19937 rng(3);
    std::vector<Pick> picks;
    CHECK(Draw(q, Valid, false, rng, picks).empty());
    CHECK(picks[0].level == 10 && picks[1].level == 23 && picks[2].level == 35 && picks[3].level == 48 && picks[4].level == 60);

    // The same seed draws the same bots; another seed does not.
    Request s;
    CHECK(Parse("30", s).empty());
    std::mt19937 a(99), b(99), c(100);
    std::vector<Pick> pa, pb, pc;
    Draw(s, Valid, false, a, pa);
    Draw(s, Valid, false, b, pb);
    Draw(s, Valid, false, c, pc);
    bool same = true, differ = false;
    for (size_t i = 0; i < pa.size(); ++i)
    {
        same = same && pa[i].race == pb[i].race && pa[i].cls == pb[i].cls && pa[i].level == pb[i].level &&
            pa[i].gender == pb[i].gender && pa[i].specIndex == pb[i].specIndex;
        differ = differ || pa[i].cls != pc[i].cls || pa[i].level != pc[i].level;
    }
    CHECK(same && differ);
}

static void TestClassesDrawnEvenly()
{
    // Warriors fit 9 races, druids 2: with the class drawn first both come up about equally.
    Request q;
    CHECK(Parse("200", q).empty());
    std::mt19937 rng(5);
    std::vector<Pick> picks;
    std::map<int, int> perClass;
    for (int round = 0; round < 20; ++round)
    {
        CHECK(Draw(q, Valid, false, rng, picks).empty());
        for (Pick const& p : picks)
            ++perClass[p.cls];
    }
    CHECK(perClass.size() == 9);
    for (auto const& [cls, n] : perClass)
        CHECK(n > 4000 / 9 * 0.8 && n < 4000 / 9 * 1.2);
}

static void TestDescribe()
{
    Pick p;
    p.level = 22;
    p.gender = kGenderFemale;
    p.race = kRaceTroll;
    p.cls = kHireClassMage;
    p.specIndex = 0;
    CHECK(Describe(p) == "level 22 female troll mage, Frost (DPS)");
}

// R113: `park` (or park=1) asks for parked bots; login only.
static void TestParkOption()
{
    Request a;
    CHECK(Parse("5 park at=0,-10500,1000,40", a).empty() && a.park && a.login);
    Request b;
    CHECK(Parse("5 park=1", b).empty() && b.park);
    Request c;
    CHECK(Parse("5 park=0", c).empty() && !c.park);
    Request d;
    CHECK(Parse("5", d).empty() && !d.park);
    Request e;
    CHECK(Parse("5 park create", e) == "park needs login (a created bot logs out)");
    Request f;
    CHECK(Parse("5 park=maybe", f) == "park is 1 or 0");
}

// T7: `.bot make login <names> [park]`.
static void TestLoginList()
{
    std::vector<std::string> names;
    bool park = true;
    CHECK(ParseLoginList("Aldric,Brena", names, park).empty() && names.size() == 2 && names[0] == "Aldric" &&
        names[1] == "Brena" && !park);
    CHECK(ParseLoginList("Aldric, Brena  Cyra park", names, park).empty() && names.size() == 3 && park);
    CHECK(ParseLoginList("park=1 Aldric,Aldric", names, park).empty() && names.size() == 1 && park);
    CHECK(ParseLoginList("Aldric park=0", names, park).empty() && !park);
    CHECK(ParseLoginList("", names, park) == "give one or more names, for example .bot make login Aldric,Brena park");
    CHECK(ParseLoginList("park", names, park) ==
        "give one or more names, for example .bot make login Aldric,Brena park");
    CHECK(ParseLoginList("Aldric park=maybe", names, park) == "park is 1 or 0");
    CHECK(ParseLoginList("Aldric level=5", names, park) ==
        "unknown switch \"level=5\" (login takes names and park)");
}

int main()
{
    TestLoginList();
    TestParkOption();
    TestParse();
    TestDrawRespectsSwitches();
    TestSpecAndShamanTank();
    TestSpreadAndSeed();
    TestClassesDrawnEvenly();
    TestDescribe();
    std::printf("test_bot_order_policy: ok (%d checks)\n", checks);
    return 0;
}
