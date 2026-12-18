// Blessing coverage: one blessing slot per member PER PALADIN (core: one
// SPELL_BLESSING per target per caster). A paladin never overwrites its own
// live blessing (that cast evicts it — the round-2 churn); where it holds
// nothing, it picks the highest role-priority blessing no caster provides
// (same family from anyone blocks that family only — other casters' other
// families stack, so each member ends with one blessing from EACH paladin).
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra tools/test_blessing_coverage_policy.cpp -o /tmp/test_blessing_coverage
//   /tmp/test_blessing_coverage

#include "../ai/playerbot/policy/heal/BlessingCoveragePolicy.h"

#include <cstdio>
#include <cstdlib>
#include <string>

using namespace ai;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

static void Set(bool* arr, BlessingFamily f) { arr[static_cast<std::size_t>(f)] = true; }

// Live scene (5-man: ret knows Kings, holy knows Wisdom/Might): a member
// holding the OTHER paladin's blessing still gets this bot's pick —
// different casters stack. Own live blessing always stands.
static void TestCrossCasterStacks()
{
    BlessingMember priest;
    priest.id = 7;
    priest.classId = 5; // priest
    priest.healer = true;

    // Ret (Kings only) visits a priest holding the holy paladin's Wisdom:
    // Kings lands alongside it.
    bool retKnows[7] = {};
    Set(retKnows, BlessingFamily::Kings);
    bool holdsWisdom[7] = {};
    Set(holdsWisdom, BlessingFamily::Wisdom);
    bool mineNone[7] = {};
    CHECK(BlessingForMember(priest, retKnows, holdsWisdom, mineNone) == BlessingFamily::Kings);
    CHECK(MemberNeedsBlessingVisit(retKnows, holdsWisdom, mineNone));

    // Holy (Wisdom first) visits a priest holding the ret's Kings: Wisdom
    // lands alongside it (healer priority: Wisdom before Kings).
    bool holyKnows[7] = {};
    Set(holyKnows, BlessingFamily::Wisdom);
    Set(holyKnows, BlessingFamily::Might);
    bool holdsKings[7] = {};
    Set(holdsKings, BlessingFamily::Kings);
    CHECK(BlessingForMember(priest, holyKnows, holdsKings, mineNone) == BlessingFamily::Wisdom);
    CHECK(MemberNeedsBlessingVisit(holyKnows, holdsKings, mineNone));
}

// Own live blessing stands: never a second, different pick on top of it
// (the eviction churn — each such cast destroyed the bot's own aura).
static void TestOwnBlessingStands()
{
    BlessingMember pal;
    pal.classId = 2; // paladin

    bool retKnows[7] = {};
    Set(retKnows, BlessingFamily::Kings);
    Set(retKnows, BlessingFamily::Light);
    bool holdsNothing[7] = {};
    bool mineLight[7] = {};
    Set(mineLight, BlessingFamily::Light);
    // Ret's own Light on the member blocks Kings: no overwrite.
    CHECK(BlessingForMember(pal, retKnows, holdsNothing, mineLight) == BlessingFamily::None);
    CHECK(!MemberNeedsBlessingVisit(retKnows, holdsNothing, mineLight));

    BlessingMember priest;
    priest.classId = 5;
    priest.healer = true;
    bool holyKnows[7] = {};
    Set(holyKnows, BlessingFamily::Wisdom);
    Set(holyKnows, BlessingFamily::Might);
    bool mineMight[7] = {};
    Set(mineMight, BlessingFamily::Might);
    // Holy's own Might blocks Wisdom: no overwrite.
    CHECK(BlessingForMember(priest, holyKnows, holdsNothing, mineMight) == BlessingFamily::None);
    CHECK(!MemberNeedsBlessingVisit(holyKnows, holdsNothing, mineMight));
}

// Same family from ANY caster covers the member: skip it, pick the next
// uncovered priority entry.
static void TestSameFamilyCoverSkipsFamily()
{
    BlessingMember dps;
    dps.classId = 4; // rogue
    bool knows[7] = {};
    Set(knows, BlessingFamily::Might);
    Set(knows, BlessingFamily::Kings);
    // Another caster's Might covers Might: bot picks Kings.
    bool holdsMight[7] = {};
    Set(holdsMight, BlessingFamily::Might);
    bool mineNone[7] = {};
    CHECK(BlessingForMember(dps, knows, holdsMight, mineNone) == BlessingFamily::Kings);
    CHECK(MemberNeedsBlessingVisit(knows, holdsMight, mineNone));
    // Both covered: nothing left.
    Set(holdsMight, BlessingFamily::Kings);
    CHECK(BlessingForMember(dps, knows, holdsMight, mineNone) == BlessingFamily::None);
    CHECK(!MemberNeedsBlessingVisit(knows, holdsMight, mineNone));
}

// Bare member gets the role priority pick; a bot knowing nothing visits nobody.
static void TestBareMemberGetsPriorityPick()
{
    BlessingMember healer;
    healer.classId = 5;
    healer.healer = true;

    bool none[7] = {};
    bool knowsWisdomKings[7] = {};
    Set(knowsWisdomKings, BlessingFamily::Wisdom);
    Set(knowsWisdomKings, BlessingFamily::Kings);
    CHECK(BlessingForMember(healer, knowsWisdomKings, none, none) == BlessingFamily::Wisdom);
    CHECK(MemberNeedsBlessingVisit(knowsWisdomKings, none, none));

    bool knowsKingsOnly[7] = {};
    Set(knowsKingsOnly, BlessingFamily::Kings);
    CHECK(BlessingForMember(healer, knowsKingsOnly, none, none) == BlessingFamily::Kings);

    bool knowsNone[7] = {};
    CHECK(BlessingForMember(healer, knowsNone, none, none) == BlessingFamily::None);
    CHECK(!MemberNeedsBlessingVisit(knowsNone, none, none));
}

// Greater buckets: one cast per class; role splits only where it matters.
static void TestBuckets()
{
    BlessingMember warriorA, warriorB, priest;
    warriorA.classId = 1;
    warriorB.classId = 1;
    priest.classId = 5;
    priest.healer = true;
    CHECK(SameBlessingBucket(warriorA, warriorB));
    CHECK(!SameBlessingBucket(warriorA, priest));

    BlessingMember tankW, dpsW;
    tankW.classId = 1;
    tankW.tank = true;
    dpsW.classId = 1;
    CHECK(!SameBlessingBucket(tankW, dpsW)); // warriors split by role

    BlessingMember mageA, mageB;
    mageA.classId = 8;
    mageB.classId = 8;
    mageB.healer = true; // mages never heal: flag ignored, same bucket
    CHECK(SameBlessingBucket(mageA, mageB));
}

// The blessing owners (PaladinBlessingOwners): the strongest paladin gives each family, unique knowers first,
// Sanctuary from the prot paladin on tanks, a stronger rank replaces a weaker held one, another caster's family stays.
static BlessingPaladin Pal(std::uint64_t id, bool tank = false)
{
    BlessingPaladin p;
    p.id = id;
    p.tank = tank;
    return p;
}

static void TestBlessingOwners()
{
    int const M = int(BlessingFamily::Might), W = int(BlessingFamily::Wisdom), K = int(BlessingFamily::Kings),
        S = int(BlessingFamily::Sanctuary);
    bool none[7] = {};
    std::vector<BlessingFamily> melee = { BlessingFamily::Might, BlessingFamily::Kings, BlessingFamily::Light,
        BlessingFamily::Wisdom, BlessingFamily::Sanctuary };
    // Two paladins, A stronger at both: A gives Might, B Wisdom (no slot wasted).
    BlessingPaladin two[2] = { Pal(1), Pal(2) };
    two[0].strength[M] = BlessingStrength(60, 0);
    two[0].strength[W] = BlessingStrength(60, 0);
    two[1].strength[M] = BlessingStrength(30, 0);
    two[1].strength[W] = BlessingStrength(30, 0);
    CHECK(AssignedBlessing(1, melee, two, 2, none) == BlessingFamily::Might);
    CHECK(AssignedBlessing(2, melee, two, 2, none) == BlessingFamily::Wisdom);
    // Kings only the ret knows goes to it first, though it is the strongest at Might too.
    BlessingPaladin rh[2] = { Pal(1), Pal(2) };
    rh[0].strength[K] = BlessingStrength(20, 0);
    rh[0].strength[M] = BlessingStrength(60, 0);
    rh[1].strength[M] = BlessingStrength(40, 0);
    CHECK(AssignedBlessing(1, melee, rh, 2, none) == BlessingFamily::Kings);
    CHECK(AssignedBlessing(2, melee, rh, 2, none) == BlessingFamily::Might);
    // A tank: Sanctuary moves up behind Kings; the prot paladin gives it, not Might.
    std::vector<BlessingFamily> tank = BlessingPriorityWithSanctuary({ BlessingFamily::Kings, BlessingFamily::Might,
        BlessingFamily::Sanctuary, BlessingFamily::Light, BlessingFamily::Wisdom }, true, true);
    CHECK(tank[1] == BlessingFamily::Sanctuary);
    BlessingPaladin pr[3] = { Pal(1, true), Pal(2), Pal(3) };
    pr[0].strength[M] = BlessingStrength(40, 0);
    pr[0].strength[S] = BlessingStrength(40, 4);
    pr[1].strength[K] = BlessingStrength(20, 0);
    pr[1].strength[M] = BlessingStrength(40, 0);
    pr[2].strength[M] = BlessingStrength(40, 0);
    pr[2].strength[S] = BlessingStrength(40, 0);
    CHECK(AssignedBlessing(1, tank, pr, 3, none) == BlessingFamily::Sanctuary); // the tank's prot talent wins the tie
    CHECK(AssignedBlessing(2, tank, pr, 3, none) == BlessingFamily::Kings);
    CHECK(AssignedBlessing(3, tank, pr, 3, none) == BlessingFamily::Might);
    // A stronger rank replaces a weaker held one; the old holder gives nothing until its blessing is gone.
    BlessingPaladin held[2] = { Pal(1), Pal(2) };
    held[0].strength[M] = BlessingStrength(60, 0);
    held[1].strength[M] = BlessingStrength(10, 0);
    held[1].holds = BlessingFamily::Might;
    CHECK(AssignedBlessing(1, melee, held, 2, none) == BlessingFamily::Might);
    CHECK(AssignedBlessing(2, melee, held, 2, none) == BlessingFamily::None);
    // A held one at the same rank stays its holder's.
    held[1].strength[M] = BlessingStrength(60, 0);
    CHECK(AssignedBlessing(2, melee, held, 2, none) == BlessingFamily::Might);
    CHECK(AssignedBlessing(1, melee, held, 2, none) == BlessingFamily::None);
    // A player paladin's Might stays: nobody gives Might.
    bool playerMight[7] = {};
    playerMight[M] = true;
    CHECK(AssignedBlessing(1, melee, two, 2, playerMight) == BlessingFamily::Wisdom);
    CHECK(AssignedBlessing(2, melee, two, 2, playerMight) == BlessingFamily::None);
    // A holder of a family the member no longer wants (Salvation on a tank) is free: it gives a wanted family.
    BlessingPaladin salv[1] = { Pal(1) };
    salv[0].strength[M] = BlessingStrength(40, 0);
    salv[0].strength[int(BlessingFamily::Salvation)] = BlessingStrength(26, 0);
    salv[0].holds = BlessingFamily::Salvation;
    std::vector<BlessingFamily> tankList = { BlessingFamily::Might, BlessingFamily::Kings, BlessingFamily::Sanctuary };
    CHECK(AssignedBlessing(1, tankList, salv, 1, none) == BlessingFamily::Might);
}

int main()
{
    TestBlessingOwners();
    TestCrossCasterStacks();
    TestOwnBlessingStands();
    TestSameFamilyCoverSkipsFamily();
    TestBareMemberGetsPriorityPick();
    TestBuckets();
    std::printf("test_blessing_coverage_policy: %d checks passed\n", checks);
    return 0;
}
