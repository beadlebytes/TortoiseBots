// The rules of the bots that help at timed events (runtime/EventHelpPolicy.h).
// Build and run: cl /std:c++20 /EHsc /W4 tools\test_event_help_policy.cpp && test_event_help_policy.exe

#include "../runtime/EventEnemies.h"
#include "../runtime/EventHelpPolicy.h"

#include <cstdio>
#include <map>

using namespace TortoiseBots::EventHelp;

namespace
{
int g_checks = 0, g_fail = 0;
#define CHECK(x) do { ++g_checks; if (!(x)) { ++g_fail; std::printf("line %d: %s\n", __LINE__, #x); } } while (0)

Request Asked()
{
    Request r;
    r.name = "world-events:stitches";
    r.number = 3;
    r.map = 0;
    r.zone = 10;
    r.side = Side::Alliance;
    r.levelFrom = 33;
    r.levelTo = 38;
    r.wanted = 5;
    r.atLeast = 3;
    r.start = 1240;
    r.end = 2400;
    return r;
}

Candidate Bot(uint32_t guid, Side side, uint32_t level, float order, bool tank = false, bool heal = false, bool parked = false)
{
    Candidate c;
    c.guid = guid;
    c.side = side;
    c.level = level;
    c.order = order;
    c.tank = tank;
    c.heal = heal;
    c.parked = parked;
    return c;
}

Facts Free()
{
    Facts f;
    f.present = f.inZone = f.travels = true;
    f.yards = 100.0f;
    return f;
}

void Switch()
{
    std::map<std::string, std::string> conf;
    auto const get = [&conf](char const* name) { return conf[name]; };
    Settings s = ReadSettings(get);
    CHECK(!s.on && s.max == 10 && s.landMinYards == 100 && s.landMaxYards == 300 && s.fightYards == 150);
    // Alone, with every OpenGroup switch at 0 or not set.
    conf["AiPlayerbot.EventHelpers"] = "1";
    conf["AiPlayerbot.OpenGroupQuest"] = "0";
    s = ReadSettings(get);
    CHECK(s.on);
    CHECK(SettingsText(s) == "AiPlayerbot.EventHelpers: 1 (max=10 landMinYards=100 landMaxYards=300 fightYards=150)");
    conf["AiPlayerbot.EventHelpersMax"] = conf["AiPlayerbot.EventHelperFightYards"] = "999";
    conf["AiPlayerbot.EventHelperLandMinYards"] = "400";
    s = ReadSettings(get);
    CHECK(s.max == 50 && s.fightYards == 300 && s.landMinYards == 400 && s.landMaxYards == 400);
    conf["AiPlayerbot.EventHelpers"] = "yes";
    CHECK(!ReadSettings(get).on);
}

void Who()
{
    Request r = Asked();
    CHECK(Fits(r, Side::Alliance, 33) && Fits(r, Side::Alliance, 38));
    CHECK(!Fits(r, Side::Alliance, 32) && !Fits(r, Side::Alliance, 39));
    CHECK(!Fits(r, Side::Horde, 35) && !Fits(r, Side::None, 35));
    r.side = Side::Horde;
    CHECK(Fits(r, Side::Horde, 35) && !Fits(r, Side::Alliance, 35));
    r.side = Side::None;
    CHECK(!Fits(r, Side::None, 35));

    CHECK(SkipOf(Free(), 300.0f) == Skip::None);
    Facts f = Free();
    f.present = false;
    CHECK(SkipOf(f, 300.0f) == Skip::Gone);
    f = Free();
    f.inZone = false;
    CHECK(SkipOf(f, 300.0f) == Skip::Elsewhere);
    f = Free();
    f.yards = 301.0f;
    CHECK(SkipOf(f, 300.0f) == Skip::Far);
    f.parked = true; // where it waits on paper does not matter
    f.inZone = false;
    CHECK(SkipOf(f, 300.0f) == Skip::None);
    std::pair<bool Facts::*, Skip> const bars[] = { { &Facts::grouped, Skip::Grouped }, { &Facts::owned, Skip::Owned },
        { &Facts::fighting, Skip::Fighting }, { &Facts::trip, Skip::Trip }, { &Facts::errand, Skip::Errand } };
    for (bool const parked : { false, true })
        for (auto const& bar : bars)
        {
            f = Free();
            f.parked = parked;
            f.*bar.first = true;
            CHECK(SkipOf(f, 300.0f) == bar.second);
        }
    f = Free();
    f.travels = false;
    CHECK(SkipOf(f, 300.0f) == Skip::NoTravel);
}

void Walk()
{
    Request r = Asked();
    CHECK(WalkLimitYards(r, 1000) == 960.0f); // 240 s left
    CHECK(WalkLimitYards(r, 1230) == 300.0f); // soon: the near ones
    CHECK(WalkLimitYards(r, 1500) == 300.0f);
    r.start = 100000;
    CHECK(WalkLimitYards(r, 1000) == 2400.0f);
    r.running = true;
    CHECK(WalkLimitYards(r, 1000) == 300.0f);
}

void Many()
{
    Settings s;
    Request r = Asked();
    CHECK(Missing(r, 0, 0, s) == 5 && Missing(r, 4, 4, s) == 1 && Missing(r, 5, 5, s) == 0);
    r.wanted = 9; // never more than a party
    CHECK(Missing(r, 0, 0, s) == 5);
    // Two requests share the cap of 10; a third gets nobody.
    r = Asked();
    CHECK(Missing(r, 0, 5, s) == 5 && Missing(r, 0, 7, s) == 3 && Missing(r, 0, 10, s) == 0 && Missing(r, 0, 12, s) == 0);
    CHECK(RefuseOf(r, 0, 0, 1000, 20, s) == Refuse::None);
    CHECK(RefuseOf(r, 0, 10, 1000, 20, s) == Refuse::Full);
    CHECK(RefuseOf(r, 0, 8, 1000, 20, s) == Refuse::TooFew);
    CHECK(RefuseOf(r, 0, 7, 1000, 20, s) == Refuse::None);
    CHECK(RefuseOf(r, 2, 9, 1000, 20, s) == Refuse::None);
    CHECK(RefuseOf(r, 0, 0, 1000, 45, s) == Refuse::None);
    CHECK(RefuseOf(r, 0, 0, 1000, 46, s) == Refuse::Busy);
    CHECK(RefuseOf(r, 0, 0, 2220, 20, s) == Refuse::None);
    CHECK(RefuseOf(r, 0, 0, 2221, 20, s) == Refuse::Late);
    s.max = 0;
    CHECK(RefuseOf(r, 0, 0, 1000, 20, s) == Refuse::Full);
}

void Picking()
{
    Request const r = Asked();
    std::vector<Candidate> bots = {
        Bot(1, Side::Alliance, 35, 10.0f), Bot(2, Side::Alliance, 35, 20.0f), Bot(3, Side::Alliance, 35, 30.0f),
        Bot(4, Side::Alliance, 35, 40.0f), Bot(5, Side::Alliance, 35, 50.0f), Bot(6, Side::Alliance, 34, 900.0f, true),
        Bot(7, Side::Alliance, 36, 800.0f, false, true), Bot(8, Side::Alliance, 36, 5.0f, false, true) };
    auto picked = Pick(bots, r, {}, 5);
    CHECK(picked.size() == 5);
    CHECK(bots[picked[0].at].guid == 6 && picked[0].role == Role::Tank); // tank and healer first, however far
    CHECK(bots[picked[1].at].guid == 8 && picked[1].role == Role::Heal);
    CHECK(bots[picked[2].at].guid == 1 && bots[picked[3].at].guid == 2 && bots[picked[4].at].guid == 3);
    CHECK(picked[4].role == Role::Damage);

    Have have;
    have.count = 4;
    have.tank = have.heal = true;
    picked = Pick(bots, r, have, 1);
    CHECK(picked.size() == 1 && bots[picked[0].at].guid == 1 && picked[0].role == Role::Damage);

    // The other side is never picked, in either order, even when there is nobody else.
    for (Side const side : { Side::Alliance, Side::Horde })
    {
        Request mine = r;
        mine.side = side;
        Side const other = side == Side::Alliance ? Side::Horde : Side::Alliance;
        std::vector<Candidate> mixed = { Bot(1, other, 35, 1.0f, true), Bot(2, side, 35, 100.0f), Bot(3, other, 35, 2.0f, false, true),
            Bot(4, side, 35, 90.0f, true), Bot(5, side, 35, 80.0f), Bot(6, other, 35, 3.0f) };
        for (int turn = 0; turn < 2; ++turn)
        {
            auto const some = Pick(mixed, mine, {}, 5);
            CHECK(some.size() == 3);
            for (Picked const& p : some)
                CHECK(mixed[p.at].side == side);
            std::reverse(mixed.begin(), mixed.end());
        }
        CHECK(Pick({ Bot(1, other, 35, 1.0f), Bot(2, other, 35, 1.0f), Bot(3, other, 35, 1.0f) }, mine, {}, 5).empty());
    }
    // Wrong levels neither.
    CHECK(Pick({ Bot(1, Side::Alliance, 32, 1.0f), Bot(2, Side::Alliance, 39, 1.0f), Bot(3, Side::Alliance, 60, 1.0f) }, r, {}, 5).empty());
    // Awake before parked.
    bots = { Bot(1, Side::Alliance, 35, 0.0f, false, false, true), Bot(2, Side::Alliance, 35, 900.0f), Bot(3, Side::Alliance, 35, 1.0f, false, false, true) };
    picked = Pick(bots, r, {}, 3);
    CHECK(picked.size() == 3 && picked[0].at == 1 && picked[1].at == 0 && picked[2].at == 2);
    // No tank and no healer: damage dealers take the places. Fewer than the event needs: nobody.
    CHECK(picked[0].role == Role::Damage);
    bots.pop_back();
    CHECK(Pick(bots, r, {}, 5).empty());
    have = {};
    have.count = 1;
    CHECK(Pick(bots, r, have, 4).size() == 2);
    // Only healers: one heals, the others do damage.
    bots = { Bot(1, Side::Alliance, 35, 1.0f, false, true), Bot(2, Side::Alliance, 35, 2.0f, false, true), Bot(3, Side::Alliance, 35, 3.0f, false, true) };
    picked = Pick(bots, r, {}, 5);
    CHECK(picked.size() == 3 && picked[0].role == Role::Heal && picked[1].role == Role::Damage && picked[2].role == Role::Damage);
}

void Life()
{
    Request r = Asked();
    CHECK(IsOpen(r, 2399) && !IsOpen(r, 2400)); // an old entry is no request
    CHECK(EndOf(true, &r, 2399) == End::None && EndOf(true, &r, 2400) == End::TimeUp);
    CHECK(EndOf(true, nullptr, 1000) == End::Over && EndOf(false, &r, 1000) == End::SwitchedOff);
    r.number = 0;
    CHECK(!IsOpen(r, 1000));

    CHECK(IsThere(true, 60.0f, 900.0f) && IsThere(true, 900.0f, 60.0f) && !IsThere(true, 61.0f, 61.0f) && !IsThere(false, 1.0f, 1.0f));

    HelperFacts f;
    CHECK(LostOf(f) == Lost::None);
    f.goneMs = 30 * 1000;
    CHECK(LostOf(f) == Lost::Offline);
    f.between = true; // two maps: it comes back
    CHECK(LostOf(f) == Lost::None);
    f.goneMs = 5 * 60 * 1000;
    CHECK(LostOf(f) == Lost::Offline);
    f.between = false;
    {
        std::vector<Mate> crew(2);
        crew[0].claimed = crew[1].claimed = crew[1].between = true;
        CHECK(WaitsForMate(crew, 0, true) && !WaitsForMate(crew, 0, false)); // out of the party there is nothing to wait for
        CHECK(!WaitsForMate(crew, 1, true));                                 // nobody else is away
        crew[1].goneMs = 5 * 60 * 1000;
        CHECK(!WaitsForMate(crew, 0, true));
        crew[1].goneMs = 0;
        crew[1].claimed = false; // still on paper
        CHECK(!WaitsForMate(crew, 0, true));
        crew[1].claimed = true;
        crew[0].claimed = false;
        CHECK(!WaitsForMate(crew, 0, true));
    }
    f.found = true;
    CHECK(LostOf(f) == Lost::Taken);
    f.ours = true;
    CHECK(LostOf(f) == Lost::None);
    f = {};
    f.parked = f.ours = true;
    f.goneMs = 1000 * 1000; // on paper it is never in the world
    CHECK(LostOf(f) == Lost::None);
    f.landMs = kNoLandMs - 1;
    CHECK(LostOf(f) == Lost::None);
    f.landMs = kNoLandMs;
    CHECK(LostOf(f) == Lost::NoLanding);
    f.ours = false;
    CHECK(LostOf(f) == Lost::Taken);
}

void Away()
{
    HelperFacts f;
    f.found = f.ours = true;
    // Two helpers 600 yd apart on their way in: nobody is too far away, however long it takes.
    uint32_t a = 0, b = 0;
    for (int second = 0; second < 600; ++second)
    {
        a = FarMs(a, 1000, false, 300.0f, true);
        b = FarMs(b, 1000, false, 300.0f, true);
        f.farMs = std::max(a, b);
        CHECK(LostOf(f) == Lost::None);
    }
    // Once it has been there: 60 s too far away.
    CHECK(FarMs(0, 1000, true, 150.0f, true) == 0 && FarMs(5000, 1000, true, 151.0f, true) == 6000);
    CHECK(FarMs(5000, 1000, true, 151.0f, false) == 5000); // dead or fighting
    CHECK(FarMs(5000, 1000, true, 100.0f, true) == 0);
    f.farMs = 59 * 1000;
    CHECK(LostOf(f) == Lost::None);
    f.farMs = 60 * 1000;
    CHECK(LostOf(f) == Lost::Strayed);
    // Ten minutes of waiting at the place end nothing.
    uint32_t farMs = 0;
    Request r = Asked();
    r.end = 100000;
    for (int64_t second = 0; second < 600; ++second)
    {
        farMs = FarMs(farMs, 1000, true, 5.0f, true);
        f.farMs = farMs;
        CHECK(LostOf(f) == Lost::None && EndOf(true, &r, r.start + second) == End::None);
    }
}

void Steps()
{
    StepFacts f;
    f.free = f.rested = true;
    f.yards = 200.0f;
    f.arriveYards = ArriveYards(0);
    CHECK(StepOf(f) == Step::Walk);
    f.walking = true;
    CHECK(StepOf(f) == Step::None); // the travel code walks
    f.free = false;
    CHECK(StepOf(f) == Step::None);
    f.free = true;
    f.yards = f.arriveYards;
    CHECK(StepOf(f) == Step::Arrive);
    f.walking = false; // the trip was lost on the last step
    CHECK(StepOf(f) == Step::Arrive);
    f.arrived = true;
    CHECK(StepOf(f) == Step::Hold);
    f.rested = false;
    CHECK(StepOf(f) == Step::None); // eats, drinks, heals
    f.rested = true;
    f.yards = f.arriveYards + kStrayYards;
    CHECK(StepOf(f) == Step::Hold);
    f.yards += 1.0f;
    CHECK(StepOf(f) == Step::Walk);
    f.walking = true; // on the way back: up to the place itself again
    f.yards = f.arriveYards + 5.0f;
    CHECK(StepOf(f) == Step::None);
    f.yards = f.arriveYards;
    CHECK(StepOf(f) == Step::Arrive);
    // Nobody stops on another, and all are well inside what counts as there.
    for (size_t i = 1; i < kMaxCrew; ++i)
        CHECK(ArriveYards(i) >= ArriveYards(i - 1) + 2.0f && ArriveYards(i) + kStrayYards < kThereYards);
}

void Starting()
{
    Request r = Asked();
    CHECK(!MayFight(r, true));
    r.running = true;
    r.enemies = { 7 };
    CHECK(!MayFight(r, true)); // never without a player near
    r.playerNear = true;
    CHECK(MayFight(r, true));
    CHECK(!MayFight(r, false)); // the boss still walks, far from the helpers
    r.running = false;
    CHECK(!MayFight(r, true));
    Settings const s;
    CHECK(IsHere(150.0f, false, s) && !IsHere(151.0f, false, s) && IsHere(1200.0f, true, s));
}

void Fighting()
{
    CHECK(IsFighting(false, true, false) && !IsFighting(false, false, true)); // an attack on the way is not the event's fight
    CHECK(IsFighting(true, false, true) && !IsFighting(true, false, false));  // the player is gone: they finish it
    Enemy const boss{ 1, true, false, true }, add{ 2, true, false, true }, onHealer{ 3, true, true, true }, dead{ 4, false, false, false };
    CHECK(TargetOf({}, Role::Tank) == -1 && TargetOf({ dead }, Role::Damage) == -1);
    CHECK(TargetOf({ boss, add }, Role::Tank) == 0 && TargetOf({ boss, add }, Role::Damage) == 0);
    CHECK(TargetOf({ boss, add, onHealer }, Role::Damage) == 2 && TargetOf({ boss, add, onHealer }, Role::Tank) == 0);
    CHECK(TargetOf({ dead, add, onHealer }, Role::Tank) == 2 && TargetOf({ dead, add }, Role::Damage) == 1);
    // Nobody goes to one that is not here, the healer neither.
    Enemy const farBoss{ 1, true, false, true, false }, farOnHealer{ 3, true, true, true, false };
    for (Role const role : { Role::Tank, Role::Heal, Role::Damage })
        CHECK(TargetOf({ farBoss, farOnHealer }, role) == -1 && TargetOf({ farBoss, add }, role) == 1);
    CHECK(MayStrike(Role::Tank, true, false) && !MayStrike(Role::Damage, true, false));
    CHECK(MayStrike(Role::Damage, true, true) && MayStrike(Role::Damage, false, false));

    CHECK(!IsWon(false, false, 0, 3) && !IsWon(false, false, 1, 2) && IsWon(false, true, 1, 2)); // the boss is enough
    CHECK(IsWon(false, false, 3, 0) && IsWon(true, false, 0, 0) && !IsWon(true, false, 0, 1));   // a second wave
    CHECK(ResultOf(false, false) == Result::NoFight && ResultOf(true, false) == Result::Lost && ResultOf(true, true) == Result::Won);
    CHECK(StillFinishes(true, 0) && !StillFinishes(true, kFinishMs) && !StillFinishes(false, 0));

    Request const r = Asked();
    CHECK(MayRunBack(r, r.end - kWorthSeconds) && !MayRunBack(r, r.end - kWorthSeconds + 1));
    HelperFacts f;
    f.found = f.ours = true;
    CHECK(LostOf(f) == Lost::None);
    f.gaveUp = true;
    CHECK(LostOf(f) == Lost::Dead);
}

// What the elite rules and the loot rule ask.
void Enemies()
{
    using TortoiseBots::EventEnemies;
    using Touch = EventEnemies::Touch;
    EventEnemies e;
    CHECK(e.Of(5, 100) == Touch::None && !e.NoLoot(5, 100));
    e.Set(5, 1, { 100, 101 }, false);
    CHECK(e.Of(5, 100) == Touch::Waiting && e.Of(5, 101) == Touch::Waiting);
    CHECK(e.Of(5, 999) == Touch::None && !e.NoLoot(5, 999)); // another elite near stays forbidden
    CHECK(e.Of(6, 100) == Touch::None);                      // and this one for every other bot
    e.Set(5, 1, { 100 }, true);
    CHECK(e.Of(5, 100) == Touch::Fighting && e.Of(5, 999) == Touch::None);
    CHECK(e.NoLoot(5, 101)); // dead and off the list: still not its loot
    e.LetGo(5, 1000);
    CHECK(e.Of(5, 100) == Touch::None && e.NoLoot(5, 100));
    e.DropOld(1000 + EventEnemies::kNoLootSeconds - 1);
    CHECK(e.NoLoot(5, 100));
    e.DropOld(1000 + EventEnemies::kNoLootSeconds);
    CHECK(!e.NoLoot(5, 100));
    e.Set(5, 1, { 100 }, true);
    e.LetGo(5, 1000);
    e.Set(5, 2, { 200 }, false); // it helps again soon: no fight with the old ones, and still not its loot
    CHECK(e.Of(5, 200) == Touch::Waiting && e.Of(5, 100) == Touch::None && e.NoLoot(5, 100));
    e.DropOld(1000 + EventEnemies::kNoLootSeconds - 1);
    CHECK(e.NoLoot(5, 100));
    e.DropOld(1000 + EventEnemies::kNoLootSeconds);
    CHECK(!e.NoLoot(5, 100) && e.NoLoot(5, 200));
    e.DropOld(1000000);
    CHECK(e.Of(5, 200) == Touch::Waiting); // it still helps
}

void Leading()
{
    Member const away{}, tankAway{ false, true, false }, here{ true, false, false }, tankHere{ true, true, false };
    CHECK(LeaderOf({}, true) == -1 && LeaderOf({ here }, true) == -1 && LeaderOf({ here, away }, true) == -1);
    CHECK(LeaderOf({ here, here }, false) == 0);
    CHECK(LeaderOf({ here, here, tankAway }, false) == -1); // waits for its tank ...
    CHECK(LeaderOf({ here, here, tankAway }, true) == 0);   // ... until shortly before the start
    CHECK(LeaderOf({ here, tankHere, here }, false) == 1);
    Member const leads{ true, false, true }, leadsAway{ false, false, true };
    CHECK(LeaderOf({ here, leads, tankAway }, true) == 1); // stays the leader
    CHECK(LeaderOf({ here, leadsAway, here }, true) == 1);
    CHECK(LeaderOf({ here, leads, tankHere }, true) == 2); // the tank takes over when it comes
    Request r = Asked(); // starts at 1240
    CHECK(!IsSoon(r, 1209) && IsSoon(r, 1210));
    r.running = true;
    CHECK(IsSoon(r, 0));
}

void Lines()
{
    RowFacts row;
    row.event = "world-events:stitches";
    row.bot = "Anna";
    row.number = 3;
    row.level = 35;
    row.cls = 1;
    row.side = Side::Alliance;
    row.role = Role::Tank;
    row.parked = true;
    CHECK(RowText(row) == "event=world-events:stitches number=3 bot=Anna level=35 side=alliance class=1 role=tank from=parked "
        "seconds=-1 deaths=0 end=-");
    CHECK(RequestText(Asked()) == "event=world-events:stitches number=3 side=alliance levels=33-38 wanted=5 atLeast=3");
    LookCount look;
    look.skipped[0] = 4;
    look.canTank = 1;
    CHECK(LookText(look) == "free=4 gone=0 elsewhere=0 far=0 grouped=0 busy=0 fighting=0 trip=0 noTravel=0 errand=0 canTank=1 canHeal=0");
}
}

int main()
{
    Switch();
    Who();
    Walk();
    Many();
    Picking();
    Life();
    Away();
    Steps();
    Starting();
    Fighting();
    Enemies();
    Leading();
    Lines();
    std::printf("%s: %d checks, %d failed\n", g_fail ? "FAILED" : "passed", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
