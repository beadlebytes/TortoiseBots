// Duel pairs outside the cities (AiPlayerbot.TownDuels): the spot list, the settings' limits, who is picked, what ends a
// pair, and the server log's lines (a test counts them, so their form is fixed here).
//
// Build and run from the repo root:
//   cl /std:c++17 /EHsc /I. tools\test_town_duel_policy.cpp
//   test_town_duel_policy.exe

#include "../runtime/TownDuelPolicy.h"

#include <cstdio>

using namespace TortoiseBots::TownDuel;

static int g_checks = 0;
static int g_fail = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #cond); } } while (0)

static void Spots()
{
    PlaceList const def = ParsePlaces(kDefaultSpots);
    CHECK(def.error.empty() && def.entries.size() == 3);
    if (def.entries.size() != 3)
        return;
    CHECK(def.entries[0].name == "stormwind-gate" && def.entries[0].spot.map == 0 && def.entries[0].spot.x == -9120.0f);
    CHECK(def.entries[1].name == "goldshire" && def.entries[1].spot.y == 89.0f);
    CHECK(def.entries[2].name == "orgrimmar-gate" && def.entries[2].spot.map == 1);
    CHECK(ParsePlaces(" a | 0 1 2 3 ; b|1 4 5 6").entries.size() == 2);
    CHECK(ParsePlaces("").error == "empty");
    CHECK(ParsePlaces("a|0 1 2 3;").error == "entry 2: not name|map x y z");
    CHECK(ParsePlaces("a b|0 1 2 3").error == "entry 1: bad name");
    CHECK(ParsePlaces("a|0 1 2").error == "entry 1: bad spot");
    CHECK(ParsePlaces("a|0 1 2 3;a|0 4 5 6").error == "entry 2: name used twice");
    CHECK(ParsePlaces("a|0 1 2 3;a|0 4 5 6").entries.empty()); // one bad entry: none is used
    std::string many;
    for (uint32_t i = 0; i <= kMaxSpots; ++i)
        many += (i ? ";s" : "s") + std::to_string(i) + "|0 1 2 3";
    CHECK(ParsePlaces(many).error == "17 entries, at most 16");
}

static void Numbers()
{
    Settings const none = ReadSettings("0", "", "", "", "");
    CHECK(!none.on && none.everySec == 300 && none.maxPairs == 1 && none.playerYards == 100 && none.pickYards == 200);
    Settings const set = ReadSettings("1", "60", "2", "450", "300");
    CHECK(set.on && set.everySec == 60 && set.maxPairs == 2 && set.playerYards == 450 && set.pickYards == 300);
    Settings const wild = ReadSettings("1", "0", "99", "-5", "nan");
    CHECK(wild.everySec == 10 && wild.maxPairs == 5 && wild.playerYards == 10 && wild.pickYards == 200);
    CHECK(PauseMs(300, 0.0f) == 150000 && PauseMs(300, 0.5f) == 300000 && PauseMs(300, 1.0f) == 450000);
    TortoiseBots::TestAnchor::Spot spot;
    spot.x = 100.0f;
    for (float turn = 0.0f; turn < 1.0f; turn += 0.13f)
    {
        auto const a = StandPoint(spot, turn, 0), b = StandPoint(spot, turn, 1);
        CHECK(std::fabs(Distance2d(a.x, a.y, b.x, b.y) - kApartYards) < 0.01f);
        CHECK(std::fabs(Distance2d(a.x, a.y, spot.x, spot.y) - kApartYards / 2) < 0.01f);
    }
}

static Facts Free()
{
    Facts f;
    f.present = f.standing = f.duels = true;
    f.level = 12;
    f.healthPct = 100.0f;
    return f;
}

static void Picking()
{
    CHECK(SkipOf(Free(), 10) == Skip::None);
    CHECK(SkipOf(Facts{}, 10) == Skip::Gone);
    Facts f = Free(); f.fighting = true; CHECK(SkipOf(f, 10) == Skip::Fighting);
    f = Free(); f.grouped = true; CHECK(SkipOf(f, 10) == Skip::Grouped);
    f = Free(); f.owned = true; CHECK(SkipOf(f, 10) == Skip::Busy);
    f = Free(); f.trip = Skip::Order; CHECK(SkipOf(f, 10) == Skip::Order);
    f = Free(); f.owned = true; f.trip = Skip::Order; CHECK(SkipOf(f, 10) == Skip::Busy);
    f = Free(); f.duels = false; CHECK(SkipOf(f, 10) == Skip::NoDuel);
    f = Free(); f.level = 9; CHECK(SkipOf(f, 1) == Skip::Level);
    f = Free(); CHECK(SkipOf(f, 13) == Skip::Level);
    f = Free(); f.healthPct = 89.0f; CHECK(SkipOf(f, 10) == Skip::Health);
    f = Free(); f.standing = false; CHECK(SkipOf(f, 10) == Skip::Health);
    f = Free(); f.rested = false; CHECK(SkipOf(f, 10) == Skip::Rested);

    Candidate a, b;
    CHECK(!ChoosePair({}, 5, a, b));
    std::vector<Candidate> const one = { { 1, 12, 1, 5.0f } };
    std::vector<Candidate> const twoSides = { { 1, 12, 1, 5.0f }, { 2, 12, 2, 5.0f } };
    std::vector<Candidate> const fourLevels = { { 1, 12, 1, 5.0f }, { 2, 16, 1, 5.0f } };
    std::vector<Candidate> const threeLevels = { { 1, 12, 1, 5.0f }, { 2, 15, 1, 5.0f } };
    CHECK(!ChoosePair(one, 5, a, b));
    CHECK(!ChoosePair(twoSides, 0, a, b));
    CHECK(!ChoosePair(fourLevels, 0, a, b));
    CHECK(ChoosePair(threeLevels, 0, a, b) && a.guid == 1 && b.guid == 2);
    std::vector<Candidate> const crowd = { { 1, 30, 1, 5.0f }, { 2, 12, 1, 50.0f }, { 3, 13, 1, 90.0f }, { 4, 14, 1, 20.0f } };
    CHECK(ChoosePair(crowd, 0, a, b) && a.guid == 2 && b.guid == 4); // 1 has no partner; of those that fit, the nearest
    CHECK(ChoosePair(crowd, 2, a, b) && a.guid == 3 && b.guid == 4);
}

static void Trips()
{
    Trip t;
    CHECK(SkipOfTrip(t) == Skip::NoTrip);
    t.found = true;
    CHECK(SkipOfTrip(t) == Skip::None);
    // Why the normal choice picked a trip is no reason to stay on it.
    for (char const* const why : { "should travel named::city", "should travel named::quest", "need quest objective::8,0", "should sell" })
    {
        t.conditions = { why };
        CHECK(SkipOfTrip(t) == Skip::None);
    }
    for (char const* const order : { "has guild travel order", "has guild order delivery", "should travel named::order focus",
             "should travel named::guild meeting" })
    {
        t.conditions = { order };
        CHECK(SkipOfTrip(t) == Skip::Order);
        t.conditions = { "should sell", order };
        CHECK(SkipOfTrip(t) == Skip::Order);
    }
    t.conditions = { "should travel named::city" };
    t.choosing = true; CHECK(SkipOfTrip(t) == Skip::Choosing);
    t.forced = true; CHECK(SkipOfTrip(t) == Skip::Forced);
}

static void Cancels()
{
    State s;
    CHECK(CancelOf(s, false) == Cancel::None);
    s.combat = true;
    CHECK(CancelOf(s, false) == Cancel::Combat && CancelOf(s, true) == Cancel::None);
    s.grouped = true; CHECK(CancelOf(s, true) == Cancel::Grouped);
    s.claimed = true; CHECK(CancelOf(s, true) == Cancel::Claimed);
    s.moving = true; CHECK(CancelOf(s, true) == Cancel::Teleported);
    s.alive = false; CHECK(CancelOf(s, true) == Cancel::Died);
    s.found = false; CHECK(CancelOf(s, true) == Cancel::Offline);
    CHECK(std::string(CancelName(Cancel::TooLong)) == "tooLong");
    CHECK(std::string(CancelName(Cancel::Interrupted)) == "interrupted" && std::string(CancelName(Cancel::Count)) == "?");
    CHECK(std::string(SkipName(Skip::Rested)) == "rested" && std::string(KillerName(Killer::Self)) == "self");
    CHECK(std::string(PhaseName(Phase::After)) == "after");
}

static void PetDebuffs()
{
    Debuff d;
    d.byPet = true;
    d.applied = 1000;
    CHECK(IsDuelPetDebuff(d, 1000) && IsDuelPetDebuff(d, 990)); // in the duel's first second, and later
    CHECK(!IsDuelPetDebuff(d, 1001));                           // from before the duel
    CHECK(!IsDuelPetDebuff(d, 0));                              // the duel never started
    Debuff other = d; other.othersPet = true; CHECK(!IsDuelPetDebuff(other, 990));
    Debuff good = d; good.positive = true; CHECK(!IsDuelPetDebuff(good, 990));
    Debuff noPet = d; noPet.byPet = false; CHECK(!IsDuelPetDebuff(noPet, 990));
    CHECK(kSweepMs >= 2000 + 1000 && kSweepMs < kAfterMs); // the core's guard and one look more
}

static void Lines()
{
    CHECK(PickedLine(7, "goldshire", "Anna", 12, "Bert", 14, 80, 35) ==
        "TortoiseBots: town duel picked id=7 spot=goldshire a=Anna b=Bert levels=12/14 yards=80/35");
    CHECK(AskedLine(7, "goldshire", "Anna", "Bert", 21) ==
        "TortoiseBots: town duel asked id=7 spot=goldshire by=Anna to=Bert walkSeconds=21");
    CHECK(StartedLine(7, "goldshire", "Anna", "Bert", 4) ==
        "TortoiseBots: town duel started id=7 spot=goldshire by=Anna to=Bert waitSeconds=4");
    CHECK(EndedLine(7, "goldshire", "Bert", "Anna", false, 38, 2) ==
        "TortoiseBots: town duel ended id=7 spot=goldshire winner=Bert loser=Anna how=won seconds=38 petDebuffs=2");
    CHECK(EndedLine(7, "g", "B", "A", true, 5, 0).find(" how=fled seconds=5 petDebuffs=0") != std::string::npos);
    CHECK(DebuffsLine(7, "goldshire", 1) == "TortoiseBots: town duel debuffs id=7 spot=goldshire petDebuffs=1");
    CHECK(CancelledLine(8, "goldshire", "Cara", "Dirk", Cancel::Combat, "Dirk", Phase::Walk, 12, false) ==
        "TortoiseBots: town duel cancelled id=8 spot=goldshire a=Cara b=Dirk reason=combat who=Dirk phase=walk seconds=12 accepted=0");
    CHECK(CancelledLine(8, "g", "C", "D", Cancel::TooLong, "", Phase::Fight, 180, true).find(" who=- phase=fight seconds=180 accepted=1") !=
        std::string::npos);
    CHECK(DeathLine(7, "goldshire", "Anna", Phase::After, Killer::Creature, "Mangy Wolf") ==
        "TortoiseBots: town duel death id=7 spot=goldshire bot=Anna phase=after killer=creature name=\"Mangy Wolf\"");
    CHECK(DeathLine(7, "g", "A", Phase::Fight, Killer::None, "").find("killer=none name=\"-\"") != std::string::npos);
    AfterFacts f;
    CHECK(AfterLine(7, "g", "A", f) ==
        "TortoiseBots: town duel after id=7 spot=g bot=A state=offline movedYards=- goal=- combat=- duel=- health=-");
    f.found = f.alive = f.goal = true;
    f.movedYards = 143;
    f.healthPct = 100;
    CHECK(AfterLine(7, "goldshire", "Bert", f) ==
        "TortoiseBots: town duel after id=7 spot=goldshire bot=Bert state=alive movedYards=143 goal=1 combat=0 duel=0 health=100");
    uint32_t const skipped[static_cast<size_t>(Skip::Count)] = { 1, 0, 2, 0, 3, 1, 5, 6, 7, 0, 4, 1, 2 };
    CHECK(NoPairLine("goldshire", skipped) == "TortoiseBots: town duel no pair spot=goldshire free=1 gone=0 fighting=2 "
        "grouped=0 busy=3 noTrip=1 forced=5 choosing=6 order=7 noDuel=0 level=4 health=1 rested=2");
}

int main()
{
    Spots();
    Numbers();
    Picking();
    Trips();
    Cancels();
    PetDebuffs();
    Lines();
    std::printf("%s: %d checks, %d failed\n", g_fail ? "FAILED" : "passed", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
