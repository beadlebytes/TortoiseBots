// AiPlayerbot.CasterMoveStuckLog: when a caster counts as stuck moving, which walk is named, the totals, the lines.
//   cl /EHsc /std:c++17 /I. tools\test_caster_move_stuck.cpp
#include "../ai/playerbot/policy/combat/CasterMoveStuckPolicy.h"

#include <cstdio>
#include <string>

static int fails = 0, checks = 0;
#define CHECK(c) do { ++checks; if (!(c)) { ++fails; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

using namespace ai::CasterMoveStuck;
constexpr std::uint32_t kMin = 5000, kEvery = 10000;
static int genA, genB; // two generators, by address

static Turn Chasing(std::uint32_t ms, End end = End::None)
{
    Turn t;
    t.nowMs = ms;
    t.end = end;
    t.hostile = true;
    t.target = 7;
    t.x = ms / 1000.0f * 7.0f; // 7 yards a second
    t.spline = true;
    t.flags = 1;
    t.move = "chase";
    t.chase = true;
    t.generator = &genA;
    t.splineId = ms; // a chase starts a new spline all the time
    t.manaPct = 95;
    t.targetYd = 3.0f;
    t.action = "jump";
    return t;
}

int main()
{
    Stretch s;
    // Jeff's case: a chase begun before the fight that nobody stops, ended by a cast.
    {
        Bot b;
        Totals t;
        b.NoteChase(1000, &genA, "reach spell");
        for (std::uint32_t ms = 2000; ms <= 14000; ms += 1000)
            CHECK(!b.Step(Chasing(ms), t, kMin, kEvery, s));
        b.NoteRefused(t);
        b.NoteRefused(t);
        CHECK(t.stretches == 0); // counted at its end
        CHECK(b.NoteCast(14500, 585, 2500, 0, t, kMin, kEvery, s));
        CHECK(s.ms == 12500 && s.turns == 13 && s.walks == 1 && s.refused == 2 && s.end == End::Cast);
        CHECK(s.yards > 83.9f && s.yards < 84.1f);
        CHECK(s.walkAction == "reach spell" && s.walkAgeMs == 13000 && s.lastAction == "jump");
        CHECK(s.jumpAgoMs == -1 && s.knockAgoMs == -1);
        CHECK(t.fights == 1 && t.fightMs == 12000 && t.targetMs == 12000 && t.stuckMs == 12500);
        CHECK(t.stretches == 1 && t.longOnes == 1 && t.casts == 1 && t.instants == 0 && t.refused == 2);
        std::string const line = StretchLine(s, "Wildseeker", 4711, "priest", 6);
        CHECK(line == "caster stuck moving: bot=Wildseeker id=4711 class=priest lvl=6 secs=12.5 turns=13 yards=84.0 spline=1 move=chase "
            "flags=1 att_d=3.0 mana=95 lastmove=reach_spell moveage_ms=13000 walks=1 lastjump_ms=-1 lastknock_ms=-1 refused=2 "
            "newest=jump end=cast");
    }
    // Shorter than the limit: nothing. Exactly the limit: counted, not long.
    {
        Bot b;
        Totals t;
        b.Step(Chasing(1000), t, kMin, kEvery, s);
        b.Step(Chasing(5999), t, kMin, kEvery, s);
        CHECK(!b.Step(Chasing(6500, End::Stopped), t, kMin, kEvery, s) && t.stretches == 0);
        b.Step(Chasing(7000), t, kMin, kEvery, s);
        b.Step(Chasing(12000), t, kMin, kEvery, s);
        CHECK(b.Step(Chasing(12500, End::Stopped), t, kMin, kEvery, s));
        CHECK(s.ms == 5000 && s.end == End::Stopped && t.stretches == 1 && t.longOnes == 0);
        CHECK(t.fights == 1 && t.fightMs == 11500);
    }
    // An instant while running ends the stretch; the next turn begins a new one.
    {
        Bot b;
        Totals t;
        b.Step(Chasing(0), t, kMin, kEvery, s);
        b.Step(Chasing(6000), t, kMin, kEvery, s);
        CHECK(b.NoteCast(6100, 589, 0, 0, t, kMin, kEvery, s) && s.end == End::InstantCast && t.instants == 1);
        b.Step(Chasing(6200), t, kMin, kEvery, s);
        b.Step(Chasing(12000), t, kMin, kEvery, s);
        // Second line within 10 s of the first: held back, but counted.
        CHECK(!b.Step(Chasing(12200, End::OutOfRange), t, kMin, kEvery, s));
        CHECK(t.stretches == 2 && t.heldBack == 1 && t.stuckMs == 6100 + 5800);
    }
    // 0 = every line.
    {
        Bot b;
        Totals t;
        for (int i = 0; i < 3; ++i)
        {
            std::uint32_t const at = i * 7000;
            b.Step(Chasing(at), t, kMin, 0, s);
            b.Step(Chasing(at + 5000), t, kMin, 0, s);
            CHECK(b.Step(Chasing(at + 5100, End::NoSight), t, kMin, 0, s));
        }
        CHECK(t.stretches == 3 && t.heldBack == 0);
    }
    // Another target ends it, and the same turn begins the next.
    {
        Bot b;
        Totals t;
        b.Step(Chasing(0), t, kMin, kEvery, s);
        b.Step(Chasing(6000), t, kMin, kEvery, s);
        CHECK(b.StuckTarget() == 7);
        Turn other = Chasing(6500);
        other.target = 8;
        CHECK(b.Step(other, t, kMin, kEvery, s) && s.end == End::TargetChanged && s.last.target == 7);
        CHECK(b.StuckTarget() == 8);
    }
    // No turn for long: what lay between is not counted, neither as stuck nor as fight.
    {
        Bot b;
        Totals t;
        b.Step(Chasing(0), t, kMin, kEvery, s);
        b.Step(Chasing(7000), t, kMin, kEvery, s);
        CHECK(b.Step(Chasing(14001), t, kMin, kEvery, s) && s.end == End::NoTurn && s.ms == 7000);
        CHECK(t.fights == 2 && t.noTurn == 1 && t.fightMs == 7000);
    }
    // The fight's end, a death, a druid's form.
    {
        Bot b;
        Totals t;
        CHECK(!b.Step(Chasing(0, End::CombatOver), t, kMin, kEvery, s) && t.fights == 0 && !b.InFight());
        b.Step(Chasing(100), t, kMin, kEvery, s);
        CHECK(b.InFight());
        b.Step(Chasing(200, End::Died), t, kMin, kEvery, s);
        CHECK(t.deaths == 1 && !b.InFight());
        b.Step(Chasing(300, End::Died), t, kMin, kEvery, s);
        CHECK(t.deaths == 1); // once
        b.Step(Chasing(400), t, kMin, kEvery, s);
        b.Step(Chasing(500, End::NotRanged), t, kMin, kEvery, s);
        CHECK(t.fights == 2 && t.deaths == 1 && !b.InFight());
        b.NoteRefused(t);
        b.NoteCast(600, 1, 1500, 0, t, kMin, kEvery, s);
        CHECK(t.refused == 0 && t.casts == 0); // out of the fight
    }
    // Which walk: a new chase, a chase nobody noted, other walks by their launch.
    {
        Bot b;
        Totals t;
        b.Step(Chasing(0), t, kMin, kEvery, s);
        b.Step(Chasing(5000), t, kMin, kEvery, s);
        b.Step(Chasing(6000, End::Stopped), t, kMin, kEvery, s);
        CHECK(s.walkAgeMs == -1 && s.walkAction == "-"); // begun before the setting was on
        b.NoteChase(20000, &genB, "flee");
        CHECK(b.ChaseAgoMs(20500, &genB) == 500 && b.ChaseAgoMs(20500, &genA) == -1 && b.ChaseAgoMs(20500, nullptr) == -1);

        Bot c;
        Turn walk = Chasing(1000);
        walk.chase = false;
        walk.move = "idle";
        walk.splineId = 5;
        walk.action = "avoid aoe";
        c.Step(walk, t, kMin, 0, s);
        walk.nowMs = 4000;
        walk.action = "jump";
        c.Step(walk, t, kMin, 0, s);
        walk.nowMs = 7000;
        c.NoteJump(6000);
        c.NoteKnockback(6500);
        c.Step(walk, t, kMin, 0, s);
        walk.nowMs = 7500;
        walk.end = End::Stopped;
        CHECK(c.Step(walk, t, kMin, 0, s));
        CHECK(s.walkAction == "avoid aoe" && s.walkAgeMs == 6000 && s.walks == 1 && s.jumpAgoMs == 1500 && s.knockAgoMs == 1000);
        walk.end = End::None;
        for (std::uint32_t i = 0; i < 4; ++i)
        {
            walk.nowMs = 8000 + i * 2000;
            walk.splineId = 6 + i;
            c.Step(walk, t, kMin, 0, s);
        }
        walk.nowMs = 14500;
        walk.end = End::TargetDead;
        CHECK(c.Step(walk, t, kMin, 0, s) && s.walks == 4 && s.walkAgeMs == 0); // a new launch each turn
        // The chase that is begun in the turn that ends the stretch is not its walk.
        Bot d;
        d.NoteChase(0, &genA, "reach spell");
        d.Step(Chasing(100), t, kMin, 0, s);
        d.Step(Chasing(5200), t, kMin, 0, s);
        d.NoteChase(5300, &genA, "other"); // the same address again
        CHECK(d.Step(Chasing(5400, End::OutOfRange), t, kMin, 0, s) && s.walkAgeMs == 5200 && s.walkAction == "reach spell");
        // The same for a launch: the ending turn runs another spline, or the target changed with it.
        for (End const end : {End::Flee, End::Stopped, End::None})
        {
            Bot e;
            walk.end = End::None;
            walk.target = 7;
            walk.splineId = 5;
            walk.action = "avoid aoe";
            walk.nowMs = 1000;
            e.Step(walk, t, kMin, 0, s);
            walk.nowMs = 7000;
            e.Step(walk, t, kMin, 0, s);
            walk.nowMs = 7200;
            walk.splineId = 6;
            walk.action = "flee";
            walk.end = end;
            walk.target = end == End::None ? 8 : 7;
            CHECK(e.Step(walk, t, kMin, 0, s) && s.walkAction == "avoid aoe" && s.walkAgeMs == 6000);
            CHECK(s.end == (end == End::None ? End::TargetChanged : end));
        }
    }
    // A cut cast counts once, and only the one that is running.
    {
        Bot b;
        Totals t;
        b.Step(Chasing(0, End::Stopped), t, kMin, kEvery, s);
        b.NoteCast(1000, 585, 2000, 0, t, kMin, kEvery, s);
        b.NoteCut(1500, 999, t);
        b.NoteCut(1500, 0, t);
        CHECK(t.cut == 0);
        b.NoteCut(1500, 585, t);
        b.NoteCut(1500, 585, t);
        CHECK(t.cut == 1);
        b.NoteCast(3000, 585, 2000, 0, t, kMin, kEvery, s);
        b.NoteCut(7001, 585, t); // long finished
        CHECK(t.cut == 1);
        b.NoteCast(8000, 589, 0, 0, t, kMin, kEvery, s);
        b.NoteCut(8000, 589, t);
        CHECK(t.cut == 1 && t.casts == 2 && t.instants == 1);
    }
    // A bar that ended is done: a later refusal of the same spell is no cut. A channel's cut is not counted.
    {
        Bot b;
        Totals t;
        b.Step(Chasing(0, End::Stopped), t, kMin, kEvery, s);
        b.NoteCast(1000, 585, 2000, 0, t, kMin, kEvery, s);
        b.NoteDone(999);
        b.NoteDone(585);
        b.NoteCut(3100, 585, t);
        b.NoteCast(4000, 15407, 0, 3000, t, kMin, kEvery, s);
        b.NoteCut(5000, 15407, t);
        CHECK(t.cut == 0 && t.casts == 2 && t.instants == 0);
    }
    // A long cast or channel gives no turns: one fight, its time counted, a death in it too. Longer than that is a gap.
    {
        Bot b;
        Totals t;
        b.Step(Chasing(0, End::Stopped), t, kMin, kEvery, s);
        b.NoteCast(100, 10, 0, 8000, t, kMin, kEvery, s);
        b.Step(Chasing(101, End::Cast), t, kMin, kEvery, s);
        b.Step(Chasing(8200, End::Stopped), t, kMin, kEvery, s);
        CHECK(t.fights == 1 && t.noTurn == 0 && t.fightMs == 8200);
        b.NoteCast(8300, 10, 10000, 0, t, kMin, kEvery, s);
        b.Step(Chasing(18000, End::Died), t, kMin, kEvery, s);
        CHECK(t.deaths == 1 && t.noTurn == 0);
        b.Step(Chasing(20000, End::Stopped), t, kMin, kEvery, s);
        b.NoteCast(20100, 10, 2000, 0, t, kMin, kEvery, s);
        b.Step(Chasing(29101, End::Stopped), t, kMin, kEvery, s);
        CHECK(t.fights == 3 && t.noTurn == 1);
    }
    // The setting was off, or the bot away: the first cast after it does not count the time between as stuck.
    {
        Bot b;
        Totals t;
        b.Step(Chasing(0), t, kMin, kEvery, s);
        b.Step(Chasing(6000), t, kMin, kEvery, s);
        CHECK(b.NoteCast(600000, 589, 0, 0, t, kMin, kEvery, s) && s.end == End::NoTurn && s.ms == 6000);
        CHECK(t.stuckMs == 6000 && t.noTurn == 1 && !b.InFight());
        b.Step(Chasing(600001), t, kMin, kEvery, s);
        CHECK(t.fights == 2 && t.noTurn == 1 && t.fightMs == 6000);
    }
    {
        Bot b;
        CHECK(b.FleeAgoMs(500) == -1);
        b.NoteFlee(400);
        CHECK(b.FleeAgoMs(500) == 100);
    }
    // Fleeing: a step begun lately, unless a newer chase runs.
    CHECK(!Fleeing(-1, false, -1));
    CHECK(Fleeing(0, false, -1) && Fleeing(8000, false, -1) && !Fleeing(8001, false, -1));
    CHECK(!Fleeing(3000, true, 1000)); // the chase is newer
    CHECK(Fleeing(3000, true, 9000) && Fleeing(3000, true, -1) && Fleeing(3000, false, 1000));
    // The clock's wrap.
    {
        Bot b;
        Totals t;
        std::uint32_t const at = 0xFFFFF000u;
        b.NoteChase(at - 1000, &genA, "reach spell");
        b.Step(Chasing(at), t, kMin, kEvery, s);
        b.Step(Chasing(at + 6000), t, kMin, kEvery, s);
        CHECK(b.Step(Chasing(at + 6100, End::Stopped), t, kMin, kEvery, s) && s.ms == 6000 && s.walkAgeMs == 7000);
    }
    // Names, limits, the totals line.
    CHECK(std::string(Name(End::NoSight)) == "no-sight" && std::string(Name(End::Count)) == "?" && std::string(Name(End::Held)) == "held");
    CHECK(ClampSec(0) == 1 && ClampSec(5) == 5 && ClampSec(99) == 60 && ClampLogEverySec(0) == 0 && ClampLogEverySec(9999) == 3600);
    CHECK(Word("") == "-" && Word("reach party member to heal") == "reach_party_member_to_heal");
    {
        Totals a, b;
        CHECK(TotalsLine(a, 300, false) == "caster stuck totals even ids: last 300 s fights=0 fightsec=0 targetsec=0 fleesec=0 stucksec=0 "
            "stretches=0 over10s=0 casts=0 instants=0 cut=0 deaths=0 refused=0 noturn=0 linesheldback=0");
        b = {1, 2000, 3000, 4000, 5000, 6, 7, 8, 9, 10, 11, 12, 13, 14};
        a.Add(b);
        a.Add(b);
        CHECK(TotalsLine(a, 1, true) == "caster stuck totals odd ids: last 1 s fights=2 fightsec=4 targetsec=6 fleesec=8 stucksec=10 "
            "stretches=12 over10s=14 casts=16 instants=18 cut=20 deaths=22 refused=24 noturn=26 linesheldback=28");
    }
    CHECK(Conf().on.load() == 0 && Conf().sec.load() == 5 && Conf().logEverySec.load() == 10);

    std::printf("test_caster_move_stuck: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
