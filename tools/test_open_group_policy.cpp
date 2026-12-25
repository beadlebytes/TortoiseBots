// Quest pairs near a player (AiPlayerbot.OpenGroupQuest): the settings' limits, one side per pair, both caps, what ends a
// pair, and the rows of bot_events.csv (a test's judge reads them, so their form is fixed here).
//
// Build and run from the repo root:
//   cl /std:c++17 /EHsc /I. tools\test_open_group_policy.cpp
//   test_open_group_policy.exe

#include "../runtime/OpenGroupPolicy.h"

#include <cstdio>
#include <map>

using namespace TortoiseBots::OpenGroup;

static int g_checks = 0;
static int g_fail = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #cond); } } while (0)

static Settings Read(std::map<std::string, std::string> const& set)
{
    return ReadSettings([&set](char const* name)
    {
        auto const it = set.find(name);
        return it == set.end() ? std::string() : it->second;
    });
}

static void Numbers()
{
    Settings const none = Read({});
    CHECK(none.mode == Mode::Off && none.maxNear == 2 && none.nearPct == 33 && none.maxBots == 24 && none.levels == 3);
    CHECK(none.partnerYards == 100 && none.targetYards == 500 && none.minutes == 20 && none.loseYards == 150);
    CHECK(none.loseSeconds == 60 && none.deadMinutes == 5 && none.stallMinutes == 5 && none.controlPct == 0);
    CHECK(none.townYards == 150 && none.playerYards == 200);
    CHECK(Read({ { "AiPlayerbot.OpenGroupQuest", "1" } }).mode == Mode::Count);
    CHECK(Read({ { "AiPlayerbot.OpenGroupQuest", "2" } }).mode == Mode::Form);
    CHECK(Read({ { "AiPlayerbot.OpenGroupQuest", "9" } }).mode == Mode::Form);
    CHECK(Read({ { "AiPlayerbot.OpenGroupQuest", "-1" } }).mode == Mode::Off);
    CHECK(Read({ { "AiPlayerbot.OpenGroupQuest", "x" } }).mode == Mode::Off);
    Settings const set = Read({ { "AiPlayerbot.OpenGroupControlPct", "500" }, { "AiPlayerbot.LivingNearRadiusYd", "120" },
        { "AiPlayerbot.OpenGroupTargetYards", "300" } });
    CHECK(set.controlPct == 100 && set.playerYards == 120 && set.targetYards == 300);
    CHECK(SettingsText(none).find("AiPlayerbot.OpenGroupQuest: 0 (maxNear=2 nearPct=33 ") == 0);
    CHECK(SettingsText(none) != SettingsText(set));

    Settings s;
    s.mode = Mode::Count;
    CHECK(OnlyWatched(s, 99) && OnlyWatched(s, 0)); // counting forms nothing
    s.mode = Mode::Form;
    CHECK(!OnlyWatched(s, 0) && !OnlyWatched(s, 99));
    s.controlPct = 50;
    CHECK(OnlyWatched(s, 49) && !OnlyWatched(s, 50));
    s.controlPct = 100;
    CHECK(OnlyWatched(s, 99));
}

static Facts Free()
{
    Facts f;
    f.present = f.travels = f.quest = true;
    return f;
}

static void Picking()
{
    CHECK(SkipOf(Free()) == Skip::None);
    Facts f = Free(); f.present = false; CHECK(SkipOf(f) == Skip::Gone && !IsThere(SkipOf(f)));
    f = Free(); f.grouped = true; CHECK(SkipOf(f) == Skip::Grouped && !IsThere(SkipOf(f)));
    f = Free(); f.owned = true; CHECK(SkipOf(f) == Skip::Owned && !IsThere(SkipOf(f)));
    f = Free(); f.town = true; f.fighting = true; CHECK(SkipOf(f) == Skip::Town && !IsThere(SkipOf(f)));
    f = Free(); f.fighting = true; CHECK(SkipOf(f) == Skip::Fighting && IsThere(SkipOf(f)));
    f = Free(); f.trip = true; CHECK(SkipOf(f) == Skip::Trip && IsThere(SkipOf(f)));
    f = Free(); f.travels = false; CHECK(SkipOf(f) == Skip::NoTravel && IsThere(SkipOf(f)));
    f = Free(); f.errand = true; CHECK(SkipOf(f) == Skip::Errand && IsThere(SkipOf(f)));
    f = Free(); f.rested = false; CHECK(SkipOf(f) == Skip::Rested && IsThere(SkipOf(f)));
    f = Free(); f.quest = false; CHECK(SkipOf(f) == Skip::NoQuest && IsThere(SkipOf(f)));
    CHECK(std::string(SkipName(Skip::None)) == "free" && std::string(SkipName(Skip::NoQuest)) == "noQuest");
}

static void Caps()
{
    Settings const s;
    // Pairs that fit one after the other among so many bots.
    auto const fit = [&s](uint32_t there, uint32_t onServer = 0)
    {
        Crowd c;
        c.there = there;
        while (MayAddPair(c, onServer + c.paired, s))
        {
            ++c.pairs;
            c.paired += 2;
        }
        return c.pairs;
    };
    CHECK(Share(4, 33) == 1 && Share(5, 33) == 2 && Share(12, 33) == 4 && Share(15, 33) == 5);
    CHECK(fit(0) == 0 && fit(4) == 0 && fit(5) == 1 && fit(12) == 2 && fit(15) == 2);
    CHECK(fit(100) == 2); // the other cap: two pairs around one player
    CHECK(fit(100, 22) == 1 && fit(100, 23) == 0 && fit(100, 24) == 0); // the server's
}

static Candidate Bot(uint32_t guid, Side side, std::vector<uint32_t> needs = { ObjectiveKey(100, 0) })
{
    Candidate c;
    c.guid = guid;
    c.side = side;
    c.level = 12;
    c.needs = std::move(needs);
    return c;
}

static void Pairing()
{
    Settings const s;
    CHECK(QuestOf(ObjectiveKey(80388, 3)) == 80388 && ObjectiveOf(ObjectiveKey(80388, 3)) == 3);
    // One side per pair, in either order, whatever else fits.
    CHECK(Matches({ Bot(1, Side::Alliance), Bot(2, Side::Horde) }, s).empty());
    CHECK(Matches({ Bot(1, Side::Horde), Bot(2, Side::Alliance) }, s).empty());
    CHECK(Matches({ Bot(1, Side::None), Bot(2, Side::None) }, s).empty());
    CHECK(Matches({ Bot(1, Side::Alliance), Bot(2, Side::Alliance) }, s).size() == 1);
    CHECK(Matches({ Bot(1, Side::Horde), Bot(2, Side::Horde) }, s).size() == 1);
    CHECK(SameSide(Side::Horde, Side::Horde) && !SameSide(Side::Horde, Side::Alliance) && !SameSide(Side::Alliance, Side::Horde));
    CHECK(!SameSide(Side::None, Side::None));
    std::vector<Candidate> crowd;
    for (uint32_t i = 0; i < 12; ++i)
        crowd.push_back(Bot(i + 1, i % 3 ? Side::Horde : Side::Alliance));
    auto const all = Matches(crowd, s);
    CHECK(all.size() == 4 * 3 / 2 + 8 * 7 / 2);
    for (Match const& m : all)
        CHECK(crowd[m.a].side == crowd[m.b].side);

    Candidate a = Bot(1, Side::Horde), b = Bot(2, Side::Horde);
    b.level = 15; CHECK(Matches({ a, b }, s).size() == 1);
    b.level = 16; CHECK(Matches({ a, b }, s).empty());
    b.level = 9; CHECK(Matches({ a, b }, s).size() == 1);
    b.level = 8; CHECK(Matches({ a, b }, s).empty());
    b.level = 12; b.x = 100.0f; CHECK(Matches({ a, b }, s).size() == 1);
    b.x = 101.0f; CHECK(Matches({ a, b }, s).empty());
    b.x = 0.0f; b.map = 1; CHECK(Matches({ a, b }, s).empty());
    b.map = 0;
    // The same quest, but not the same open objective.
    b.needs = { ObjectiveKey(100, 1) }; CHECK(Matches({ a, b }, s).empty());
    a.needs = { ObjectiveKey(90, 2), ObjectiveKey(100, 0), ObjectiveKey(100, 1) };
    b.needs = { ObjectiveKey(100, 1), ObjectiveKey(200, 0) };
    auto const one = Matches({ a, b }, s);
    CHECK(one.size() == 1 && one[0].shared == std::vector<uint32_t>{ ObjectiveKey(100, 1) });

    // Two roles first, though farther; then the nearest.
    Candidate p = Bot(1, Side::Horde), q = Bot(2, Side::Horde), r = Bot(3, Side::Horde);
    q.x = 5.0f;
    r.x = 50.0f;
    r.role = Role::Heal;
    auto const best = Matches({ p, q, r }, s);
    CHECK(best.size() == 3 && best[0].rolesDiffer && best[0].a == 1 && best[0].b == 2 && best[1].a == 0 && best[1].b == 2);
    CHECK(!best[2].rolesDiffer && best[2].a == 0 && best[2].b == 1);
}

static void Ends()
{
    Settings const s;
    EndFacts const going;
    CHECK(EndOf(going, s) == End::None);
    auto const with = [&s](auto change, bool real = true)
    {
        EndFacts f;
        f.real = real;
        change(f);
        return EndOf(f, s);
    };
    CHECK(with([](EndFacts& f) { f.off = true; }) == End::Off);
    CHECK(with([](EndFacts& f) { f.offline = true; }) == End::Offline);
    CHECK(with([](EndFacts& f) { f.goneMs = 29999; }) == End::None);
    CHECK(with([](EndFacts& f) { f.goneMs = 30000; }) == End::Gone);
    CHECK(with([](EndFacts& f) { f.taken = true; }) == End::Taken);
    CHECK(with([](EndFacts& f) { f.done = true; }) == End::Done);
    CHECK(with([](EndFacts& f) { f.ageMs = 20 * 60000 - 1; }) == End::None);
    CHECK(with([](EndFacts& f) { f.ageMs = 20 * 60000; }) == End::Time);
    CHECK(with([](EndFacts& f) { f.errand = true; }) == End::Errand);
    CHECK(with([](EndFacts& f) { f.deadMs = 5 * 60000 - 1; }) == End::None);
    CHECK(with([](EndFacts& f) { f.deadMs = 5 * 60000; }) == End::Dead);
    CHECK(with([](EndFacts& f) { f.lostMs = 59999; }) == End::None);
    CHECK(with([](EndFacts& f) { f.lostMs = 60000; }) == End::Lost);
    CHECK(with([](EndFacts& f) { f.noTarget = true; }) == End::NoTarget);
    CHECK(with([](EndFacts& f) { f.goalSets = kMaxGoalSets; }) == End::None);
    CHECK(with([](EndFacts& f) { f.goalSets = kMaxGoalSets + 1; }) == End::GoalLost);
    CHECK(with([](EndFacts& f) { f.idleMs = 5 * 60000 - 1; }) == End::None);
    CHECK(with([](EndFacts& f) { f.idleMs = 5 * 60000; }) == End::NotArrived);
    CHECK(with([](EndFacts& f) { f.idleMs = 5 * 60000; f.arrived = true; }) == End::Stall);
    CHECK(with([](EndFacts& f) { f.idleMs = 5 * 60000 - 1; f.arrived = true; }) == End::None);
    // Only watched: nothing it does on its own ends it early.
    CHECK(with([](EndFacts& f) { f.errand = f.noTarget = true; f.deadMs = f.lostMs = f.idleMs = 10 * 60000; f.goalSets = 99; },
        false) == End::None);
    CHECK(with([](EndFacts& f) { f.done = true; }, false) == End::Done);
    CHECK(with([](EndFacts& f) { f.ageMs = 20 * 60000; }, false) == End::Time);
    CHECK(with([](EndFacts& f) { f.taken = true; }, false) == End::Taken);

    // Apart: a chase of 60 yd is not lost; 150 yd is the edge; a fight holds the clock, coming back clears it.
    CHECK(LostMs(5000, 1000, 60.0f, true, s) == 0 && LostMs(5000, 1000, 150.0f, true, s) == 0);
    CHECK(LostMs(5000, 1000, 151.0f, true, s) == 6000 && LostMs(5000, 1000, 151.0f, false, s) == 5000);
}

// Groups that are not ours: a raid of 40, a player's group and a dungeon crew beside two pairs.
static void Others()
{
    Settings const s;
    Crowd crowd;
    crowd.there = 12;
    crowd.pairs = 1;
    crowd.paired = 2;
    Crowd const before = crowd;
    for (int i = 0; i < 40 + 5 + 5; ++i)
    {
        Facts f;
        f.present = f.travels = f.quest = true;
        f.grouped = true;
        f.owned = i >= 45; // the crew has a claim too
        CHECK(SkipOf(f) == Skip::Grouped);
        crowd.there += IsThere(SkipOf(f));
    }
    CHECK(crowd.there == before.there && MayAddPair(crowd, 2, s) && MayAddPair(before, 2, s));

    CHECK(LeavesParty(7, 7, false));  // our own
    CHECK(!LeavesParty(7, 9, false)); // it is in a raid now
    CHECK(!LeavesParty(7, 0, false)); // in none
    CHECK(!LeavesParty(0, 0, false) && !LeavesParty(0, 9, false)); // the join failed
    CHECK(!LeavesParty(7, 7, true));  // a real player came in, or a commander bound it: theirs
    EndFacts f;
    f.player = f.taken = true;
    CHECK(EndOf(f, s) == End::Player);

    CHECK(GivesWay(true, false, true, false));
    CHECK(!GivesWay(false, false, true, false)); // the other side
    CHECK(!GivesWay(true, true, true, false));   // the core refuses these
    CHECK(!GivesWay(true, false, false, false));
    CHECK(!GivesWay(true, false, true, true));
}

static void Elites()
{
    // partnerFought, onThemBefore, onThemNow
    CHECK(BeganOf(false, false, false) == Began::Pair); // the one case a test counts against us
    CHECK(BeganOf(false, false, true) == Began::Unclear);
    CHECK(BeganOf(false, true, true) == Began::Elite && BeganOf(false, true, false) == Began::Elite);
    CHECK(BeganOf(true, false, false) == Began::Helps && BeganOf(true, true, true) == Began::Helps);
    BotText bot;
    bot.name = "Anna";
    bot.level = 12;
    CHECK(EliteText(7, true, bot, 448, 11, Began::Unclear) == "id=7 kind=real bot=Anna level=12 elite=448 eliteLevel=11 "
        "began=unclear");
}

static void Lines()
{
    PairText p;
    p.id = 7;
    p.quest = 12;
    p.target = 589;
    p.playerYards = 85;
    p.bot[0].name = "Anna"; p.bot[0].level = 12; p.bot[0].side = Side::Alliance;
    p.bot[1].name = "Bert"; p.bot[1].level = 14; p.bot[1].side = Side::Alliance;
    std::string const head = "id=7 kind=real reason=quest quest=12 objective=1 target=589 a=Anna aLevel=12 aSide=alliance b=Bert "
        "bLevel=14 bSide=alliance playerYards=85";
    CHECK(HeadText(p) == head);
    CHECK(MatchedText(p, 40, 210) == head + " yards=40 targetYards=210");
    Life l;
    CHECK(EndedText(p, End::Stall, l) == head + " end=stall seconds=0 arrivedSec=-1 firstKillSec=-1 kills=0 deaths=0 "
        "togetherPct=-1 inSightPct=-1 points=0 deadMaxSec=0 aKills=0 aDeaths=0 aQuest=0/0/0 aEliteFights=0 aEliteKills=0 bKills=0 bDeaths=0 "
        "bQuest=0/0/0 bEliteFights=0 bEliteKills=0 strategies=-");
    p.real = false;
    p.bot[0].kills = 5; p.bot[1].kills = 3; p.bot[1].deaths = 1;
    p.bot[0].progressFrom = 2; p.bot[0].progressTo = 8; p.bot[0].progressNeed = 8;
    l.atTarget = 100; l.together = 71; l.looks = 300; l.inSight = 200; l.arrivedSec = 60; l.firstKillSec = 12; l.seconds = 300;
    std::string const text = EndedText(p, End::Done, l);
    CHECK(text.find("kind=watched") != std::string::npos && text.find(" end=done seconds=300 arrivedSec=60 firstKillSec=12 "
        "kills=8 deaths=1 togetherPct=71 inSightPct=67 ") != std::string::npos);
    CHECK(text.find(" aQuest=2/8/8 ") != std::string::npos && text.find(" bDeaths=1 ") != std::string::npos);
    CHECK(text.find(',') == std::string::npos && text.find('"') == std::string::npos); // it goes into a csv field

    Minute m;
    m.matched = 2;
    m.ended[static_cast<size_t>(End::Done)] = 1;
    m.skipped[0] = 4;
    CHECK(MinuteLine(Mode::Form, 1, 2, 30, m) == "TortoiseBots: open groups mode=2 real=1 watched=2 oldestSec=30 matched=2 formed=0 "
        "joinFailed=0 mixedRefused=0 noGoal=0 capped=0 busy=0 | ended off=0 offline=0 gone=0 player=0 taken=0 done=1 time=0 errand=0 dead=0 "
        "lost=0 noTarget=0 goalLost=0 notArrived=0 stall=0 invited=0 | near players free=4 gone=0 grouped=0 busy=0 town=0 fighting=0 trip=0 noTravel=0 "
        "errand=0 rested=0 noQuest=0");
}

int main()
{
    Numbers();
    Picking();
    Caps();
    Pairing();
    Ends();
    Others();
    Elites();
    Lines();
    std::printf("%s: %d checks, %d failed\n", g_fail ? "FAILED" : "passed", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
