// Unit test for runtime/NearStayPolicy.h and the store in runtime/NearStay.h (LivingNearStay).
// Standalone: cl /std:c++17 /EHsc /I. tools\test_near_stay_policy.cpp
#include "runtime/NearStay.h"

#include <cstdio>
#include <iterator>
#include <utility>

namespace N = TortoiseBots::NearStay;
using TortoiseBots::BotActivity;

static int g_fail = 0;
#define CHECKF(cond, ...) do { if (!(cond)) { ++g_fail; std::printf("FAIL %s:%d ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

// A bot on a stay as the director sees it, every kCheckMs: when its goal clock was last refreshed.
struct Look
{
    N::GoalClock clock;
    uint32_t start, now, goalMs, workMs;
    explicit Look(uint32_t at) : start(at), now(at), goalMs(at), workMs(at) {}
    bool See(N::GoalPhase phase, float x, float leftYd, char const* kind = "GatherFishing")
    {
        N::GoalSeen seen;
        seen.phase = phase;
        seen.x = x;
        seen.leftYd = leftYd;
        seen.kind = kind;
        now += N::kCheckMs;
        bool const busy = N::GoalBusy(clock, seen, now);
        if (busy)
            goalMs = now;
        return busy;
    }
    uint32_t Sec() const { return (now - start) / 1000; }
    bool Idle() const
    {
        N::EndFacts facts;
        facts.noGoalMs = N::SinceMs(goalMs, now);
        facts.noWorkMs = N::SinceMs(workMs, now);
        return N::EndReason(facts) == N::End::Idle;
    }
};

int main()
{
    // Distances are from the centre, and another map is never near.
    N::Centre const centre{0, 100.0f, 200.0f};
    CHECKF(N::Allowed(centre, 250.0f, 0, 350.0f, 200.0f), "on the edge");
    CHECKF(!N::Allowed(centre, 250.0f, 0, 350.5f, 200.0f), "past the edge");
    CHECKF(!N::Allowed(centre, 250.0f, 1, 100.0f, 200.0f), "another map");
    CHECKF(N::SearchYd(5000.0f, 250.0f) == 500.0f && N::SearchYd(300.0f, 250.0f) == 300.0f, "search cap");

    // Who gets a mark.
    N::MarkFacts trip;
    CHECKF(!N::MayMark(trip), "not a trip to a player");
    trip.toPlayer = true;
    CHECKF(N::MayMark(trip), "a free bot sent to a player");
    // Who took it, most telling first. An order and the auction seller's lease keep a bot from a stay, but take none.
    struct { bool N::MarkFacts::* bound; N::End end; } const owners[] = {
        {&N::MarkFacts::battleground, N::End::Battleground}, {&N::MarkFacts::lft, N::End::Lft},
        {&N::MarkFacts::instance, N::End::Instance}, {&N::MarkFacts::owned, N::End::Owner},
        {&N::MarkFacts::run, N::End::Run}, {&N::MarkFacts::group, N::End::Group},
        {&N::MarkFacts::invite, N::End::Invite}, {&N::MarkFacts::order, N::End::None},
        {&N::MarkFacts::trading, N::End::None},
    };
    CHECKF(N::TakenBy(trip) == N::End::None, "nobody took it");
    for (auto const& owner : owners)
    {
        N::MarkFacts facts = trip;
        facts.*owner.bound = true;
        CHECKF(!N::MayMark(facts), "a bot that belongs to something");
        CHECKF(N::TakenBy(facts) == owner.end, "taken by %s", N::EndName(owner.end));
    }
    N::MarkFacts all = trip;
    for (size_t i = std::size(owners); i-- > 0;)
    {
        all.*owners[i].bound = true;
        CHECKF(N::TakenBy(all) == owners[i].end, "order: %s", N::EndName(owners[i].end));
    }
    struct { BotActivity lease; N::End end; bool mayMark; } const leases[] = {
        {BotActivity::Idle, N::End::None, true}, {BotActivity::Grinding, N::End::None, true},
        {BotActivity::Trading, N::End::None, false}, {BotActivity::LftQueued, N::End::Lft, false},
        {BotActivity::BgQueued, N::End::Battleground, false}, {BotActivity::PlayerMaster, N::End::Owner, false},
        {BotActivity::Dungeon, N::End::Run, false}, {BotActivity::Parked, N::End::Run, false},
        {BotActivity::Duel, N::End::Run, false}, {BotActivity::OpenGroup, N::End::None, false},
    };
    for (auto const& row : leases)
    {
        N::MarkFacts facts = trip;
        N::AddLease(facts, row.lease);
        CHECKF(N::TakenBy(facts) == row.end && N::MayMark(facts) == row.mayMark, "lease %s",
            TortoiseBots::BotActivityName(row.lease));
    }

    // One of an open-world pair keeps the stay it has: its party is ours. Anybody else who takes it ends the stay.
    N::MarkFacts pair = trip;
    pair.ownPair = pair.group = pair.invite = true;
    CHECKF(N::TakenBy(pair) == N::End::None && !N::MayMark(pair), "a pair on a stay");
    pair.owned = true;
    CHECKF(N::TakenBy(pair) == N::End::Owner, "a claimed pair");

    // Leaving the zone: never on a stay, as set without one.
    CHECKF(!N::MayLeaveZone(true, true) && !N::MayLeaveZone(true, false), "on a stay");
    CHECKF(N::MayLeaveZone(false, true) && !N::MayLeaveZone(false, false), "no stay: as set");

    // What counts as work, and how long ago it was.
    for (char const* event : {"LootMoney", "SellAction", "XpGainAction", "QuestRewarded", "TrainerAction", "NearbyService"})
        CHECKF(N::IsWork(event), "%s", event);
    for (char const* event : {"TravelSearchEmpty", "TravelMoveFailed", "EmptyPickWander", "QuestDropped", "TravelTarget", ""})
        CHECKF(!N::IsWork(event), "%s", event);
    CHECKF(N::SinceMs(1000, 4000) == 3000 && N::SinceMs(4000, 1000) == 0 && N::SinceMs(0xfffffff0u, 0x10) == 0x20,
        "since, a later note, the clock wrapping");

    // How long.
    CHECKF(N::StayMs(10, 20, 0.0f) == 600000 && N::StayMs(10, 20, 1.0f) == 1200000, "10 to 20 min");
    CHECKF(N::StayMs(10, 20, 0.5f) == 900000 && N::StayMs(20, 10, 0.0f) == 600000, "middle, swapped");
    CHECKF(N::StayMs(10, 20, 7.0f) == 1200000 && N::StayMs(10, 20, -1.0f) == 600000, "roll out of range");

    // Why it ends, in order.
    N::EndFacts facts;
    CHECKF(N::EndReason(facts) == N::End::None, "goes on");
    facts.noGoalMs = N::kIdleMs - 1;
    facts.noWorkMs = N::kIdleMs;
    facts.viewerYd = N::kMovedYd;
    facts.botYd = N::kAwayYd - 1.0f;
    CHECKF(N::EndReason(facts) == N::End::None, "both just inside");
    facts.noGoalMs = N::kIdleMs;
    facts.noWorkMs = 30 * 1000;
    CHECKF(N::EndReason(facts) == N::End::None, "no goal, work 30 s ago");
    facts.noWorkMs = N::kIdleMs;
    CHECKF(N::EndReason(facts) == N::End::Idle, "idle: neither for 90 s");
    facts.viewerYd = N::kMovedYd + 1.0f;
    CHECKF(N::EndReason(facts) == N::End::Moved, "moved");
    facts.timeUp = true;
    CHECKF(N::EndReason(facts) == N::End::Time, "time");
    facts.botYd = N::kAwayYd + 1.0f;
    CHECKF(N::EndReason(facts) == N::End::Away, "sent away on the same map");
    facts.sameMap = false;
    CHECKF(N::EndReason(facts) == N::End::Gone, "another map");
    facts.asked = N::End::Need;
    CHECKF(N::EndReason(facts) == N::End::Need, "asked");
    facts.taken = N::End::Battleground;
    CHECKF(N::EndReason(facts) == N::End::Battleground, "taken");
    facts.inWorld = false;
    CHECKF(N::EndReason(facts) == N::End::Gone, "offline");
    facts.parked = true;
    CHECKF(N::EndReason(facts) == N::End::Parked, "parked");
    facts.on = false;
    CHECKF(N::EndReason(facts) == N::End::Off, "off");

    // Busy is getting nearer, whatever the kind of goal. Starts near the wrap of the clock too.
    using P = N::GoalPhase;
    for (uint32_t const at : {uint32_t(1000), uint32_t(0) - 100000u})
    {
        for (char const* kind : {"GatherFishing", "GatherMining", "Grind", "QuestObjective1"})
        {
            Look walk(at);
            for (int i = 0; i < 40; ++i)
                CHECKF(walk.See(P::Travel, 1.0f, 250.0f - 6.0f * i, kind) && !walk.Idle(), "%s: nearer at every look", kind);
            CHECKF(walk.clock.progressed && !walk.clock.worked && walk.clock.kind == kind && walk.clock.leftYd == 16.0f, "%s: noted", kind);
        }
        Look slow(at);
        for (int i = 0; i < 100; ++i)
        {
            slow.See(P::Travel, 1.0f, 250.0f - 2.0f * i);
            CHECKF(!slow.Idle(), "2 yd at a time adds up");
        }

        Look still(at);
        still.See(P::Travel, 1.0f, 200.0f);
        uint32_t const from = still.Sec();
        while (!still.Idle() && still.Sec() < 1000)
            still.See(P::Travel, 1.0f, 200.0f);
        CHECKF(still.Sec() - from == 90, "standing still: idle after 90 s, not %u", still.Sec() - from);

        Look toAndFro(at);
        toAndFro.See(P::Travel, 1.0f, 200.0f);
        toAndFro.See(P::Travel, 1.0f, 170.0f);
        uint32_t const best = toAndFro.Sec();
        for (int i = 0; !toAndFro.Idle() && i < 200; ++i)
            toAndFro.See(P::Travel, 1.0f, i % 2 ? 170.0f : 230.0f);
        CHECKF(toAndFro.Sec() - best == 90, "to and fro: idle 90 s after the best, not %u", toAndFro.Sec() - best);

        // Three goals it can't get to, 60 s each: only the first starts the clock.
        Look chain(at);
        chain.See(P::Travel, 1.0f, 200.0f);
        uint32_t const first = chain.Sec();
        for (int i = 1; !chain.Idle() && i < 36; ++i)
            chain.See(P::Travel, 1.0f + i / 12, 200.0f + i / 12);
        CHECKF(chain.Sec() - first == 90, "three in a row: idle after 90 s, not %u", chain.Sec() - first);
        // The same with a wait before each walk.
        Look waits(at);
        waits.See(P::Travel, 1.0f, 200.0f);
        for (int i = 1; i < 18; ++i)
            CHECKF(!waits.See(i % 6 ? P::Other : P::Travel, 1.0f + i / 6, 200.0f), "a wait doesn't make the next one count");

        // One that made progress, or was reached, lets the next start the clock.
        Look good(at);
        CHECKF(good.See(P::Travel, 1.0f, 200.0f) && good.See(P::Travel, 1.0f, 190.0f) && good.See(P::Travel, 2.0f, 300.0f) &&
            !good.See(P::Travel, 2.0f, 299.0f) && !good.See(P::Travel, 3.0f, 100.0f), "after progress: once");
        CHECKF(good.See(P::Work, 3.0f, 2.0f) && good.See(P::Travel, 4.0f, 80.0f), "after one it reached");

        // Working: 5 minutes of it, then only work rows count.
        Look work(at);
        work.See(P::Work, 1.0f, 2.0f);
        uint32_t const begun = work.now;
        while (work.now - begun < 295000)
            CHECKF(work.See(P::Work, 1.0f, 2.0f), "at work, %u s", (work.now - begun) / 1000);
        N::GoalClock last = work.clock;
        N::GoalSeen water;
        water.phase = P::Work;
        water.x = 1.0f;
        water.leftYd = 2.0f;
        CHECKF(N::GoalBusy(last, water, begun + 299000) && !N::GoalBusy(last, water, begun + 300000), "4:59 and 5:00");
        uint32_t const spent = work.goalMs;
        while (!work.Idle() && work.now - begun < 1000000)
            CHECKF(!work.See(P::Work, 1.0f, 2.0f), "5 minutes are up");
        CHECKF(work.now - spent == 90000 && work.clock.worked, "idle 90 s after them");
        work.workMs = work.now;
        CHECKF(!work.Idle(), "a work row: busy again");
        // Taking the same water again gives no new 5 minutes; other water does.
        CHECKF(!work.See(P::None, 0.0f, 0.0f) && !work.See(P::Work, 1.0f, 2.0f) && work.See(P::Work, 2.0f, 2.0f), "per place");

        // At a city spot it is always busy, on the way there only while it gets nearer.
        Look spot(at);
        CHECKF(spot.See(P::Travel, 1.0f, 60.0f, "spot") && !spot.See(P::Travel, 1.0f, 60.0f, "spot"), "stuck on the way");
        for (int i = 0; i < 100; ++i)
            CHECKF(spot.See(P::There, 1.0f, 1.0f, "spot"), "at the spot");
        CHECKF(spot.clock.worked && spot.See(P::Travel, 2.0f, 60.0f, "spot"), "and on to the next");

        // Waiting never counts, and the walk is measured from where it began.
        Look ready(at);
        for (int i = 0; i < 18; ++i)
            CHECKF(!ready.See(P::Other, 1.0f, 200.0f - 10.0f * i), "ready or on cooldown");
        CHECKF(ready.Idle(), "idle while it waits");
        CHECKF(ready.See(P::Travel, 1.0f, 240.0f) && ready.See(P::Travel, 1.0f, 235.0f), "then it walks");
        CHECKF(!ready.See(P::Travel, 1.0f, FLT_MAX) && ready.clock.bestYd == 235.0f, "on another map it is no nearer");
    }
    {
        // What the end line tells: the last goal, also after it was dropped.
        N::GoalClock clock;
        N::GoalSeen seen;
        CHECKF(!N::GoalBusy(clock, seen, 1000) && !clock.any, "no goal yet");
        seen.phase = P::Travel;
        seen.map = 1;
        seen.leftYd = 60.0f;
        seen.kind = "Grind";
        seen.status = "travel";
        CHECKF(N::GoalBusy(clock, seen, 5000) && clock.any && clock.pickMs == 5000, "picked");
        N::GoalSeen none;
        none.status = "expired";
        CHECKF(!N::GoalBusy(clock, none, 9000) && clock.kind == "Grind" && clock.status == "expired" && clock.leftYd == 60.0f &&
            clock.pickMs == 5000, "dropped, but known");
        seen.map = 0;
        CHECKF(!N::GoalBusy(clock, seen, 12000) && clock.pickMs == 12000, "the same x, y on another map is another goal");
    }

    // A search the stay emptied, and one that was empty anyway.
    CHECKF(N::MissedByStay(true, "nearstay=3,toofar=1", false, false), "rejected by the stay");
    CHECKF(N::MissedByStay(true, "nearstayempty=2", false, false), "rejected for what it found empty on the stay");
    CHECKF(!N::MissedByStay(true, "toofar=1", false, true), "rejected for something else");
    CHECKF(N::MissedByStay(true, "", true, true), "nothing in the capped search");
    CHECKF(!N::MissedByStay(true, "", true, false), "nothing in a full search");
    CHECKF(N::MissedByStay(false, "nearstay=3", false, true), "the stay ended during the pick");
    CHECKF(!N::MissedByStay(false, "toofar=1", false, true) && !N::MissedByStay(false, "", true, true), "no stay");
    CHECKF(N::BlockSec(true, false, 600) == 60 && N::BlockSec(true, false, 60) == 60, "a stay miss: a minute");
    CHECKF(N::BlockSec(true, true, 600) == 600, "a finished quest keeps its ten minutes");
    CHECKF(N::BlockSec(false, false, 600) == 600 && N::BlockSec(false, true, 600) == 600 && N::BlockSec(false, false, 60) == 60,
        "no stay: as ever");

    N::EndDetail detail;
    detail.ms = 95500;
    detail.goals = 3;
    detail.farYd = 212.4f;
    CHECKF(N::EndLine("Bob", 12, 40, N::End::Idle, detail) ==
        "near stay end bot=Bob level=12 zone=40 end=idle sec=95 goals=3 farYd=212 lastWork=- lastGoal=- spots=0 spotFails=0 "
        "goalKind=- goalStatus=- goalSec=-1 goalLeftYd=-1 goalWorked=0 "
        "pos=0,0,0 movedYd=0 bestYd=-1 skips=0 empties=0 node=- quiet=- outside=-", "end line");
    detail.farYd = FLT_MAX;
    detail.work = "SellAction";
    detail.workMs = 41900;
    detail.goal = "trainer class:empty";
    detail.lease = "dungeon";
    detail.spots = 4;
    detail.spotFails = 1;
    detail.seen.any = true;
    detail.seen.kind = "Gather Fishing";
    detail.seen.status = "work";
    detail.seen.leftYd = 12.4f;
    detail.seen.worked = true;
    detail.seenMs = 65900;
    detail.seen.bestYd = 7.6f;
    detail.skips = 4;
    detail.empties = 2;
    detail.node = "Ironforge innkeeper";
    detail.quiet.Add(N::Quiet::Moving);
    detail.quiet.Add(N::Quiet::Outside);
    detail.quiet.Add(N::Quiet::Outside);
    detail.outside = N::OutsideAct::Wander;
    detail.moves.Add({1000, 0, 0.0f, 0.0f, 0.0f});
    detail.moves.Add({11000, 0, 30.0f, 40.0f, 500.0f});
    detail.moves.Add({21000, 0, 30.0f, 52.0f, 501.6f});
    CHECKF(N::EndLine("Bob", 12, 40, N::End::Run, detail) == "near stay end bot=Bob level=12 zone=40 end=run sec=95 goals=3 "
        "farYd=-1 lastWork=SellAction:41 lastGoal=trainer_class:empty spots=4 spotFails=1 "
        "goalKind=Gather_Fishing goalStatus=work goalSec=65 goalLeftYd=12 goalWorked=1 "
        "pos=30,52,502 movedYd=62 bestYd=8 skips=4 empties=2 node=Ironforge_innkeeper "
        "quiet=outside:2,moving:1 outside=wander:-1 lease=dungeon", "all of it");

    // The last kIdleMs of its way: older checks go, a change of map counts nothing.
    {
        N::Moves moves;
        CHECKF(moves.Yd() == 0.0f, "none yet");
        for (uint32_t i = 0; i <= 2 * N::kIdleMs / N::kCheckMs; ++i)
            moves.Add({i * N::kCheckMs, 0, i * 10.0f, 0.0f, 0.0f});
        CHECKF(moves.Yd() == N::kIdleMs / N::kCheckMs * 10.0f && moves.steps.size() == N::kIdleMs / N::kCheckMs + 1, "%f, %u",
            moves.Yd(), unsigned(moves.steps.size()));
        float const before = moves.Yd();
        moves.Add({2 * N::kIdleMs + N::kCheckMs, 1, 9000.0f, 0.0f, 0.0f});
        CHECKF(moves.Yd() == before - 10.0f, "another map: %f", moves.Yd());
        N::Moves wraps;
        wraps.Add({0xFFFFFFF0u, 0, 0.0f, 0.0f, 0.0f});
        wraps.Add({0xFFFFFFF8u, 0, 1.0f, 0.0f, 0.0f});
        wraps.Add({8u, 0, 2.0f, 0.0f, 0.0f});
        CHECKF(wraps.Yd() == 2.0f, "the clock wraps");
    }

    // A place with nothing for it.
    {
        std::vector<N::Place> places;
        N::AddPlace(places, 0, 100.0f, 200.0f);
        N::AddPlace(places, 0, 100.5f, 200.0f);
        CHECKF(places.size() == 1, "the same place once");
        CHECKF(N::HasPlace(places, 0, 101.0f, 200.0f), "the same place");
        CHECKF(!N::HasPlace(places, 0, 102.0f, 200.0f) && !N::HasPlace(places, 1, 100.0f, 200.0f), "another one");
        for (size_t i = 0; i < N::kPlaces; ++i)
            N::AddPlace(places, 0, 0.0f, i * 10.0f);
        CHECKF(places.size() == N::kPlaces && !N::HasPlace(places, 0, 100.0f, 200.0f), "full: the oldest goes");
        CHECKF(N::MaySkip(0, 5) && !N::MaySkip(1000, 1000 + N::kSkipMs - 1) && N::MaySkip(1000, 1000 + N::kSkipMs), "one skip in a while");
    }

    // The city routine.
    std::vector<N::Spot> const listed = {{1, 100, "auctioneer", 0, 110.0f, 200.0f}, {2, 101, "banker", 0, 100.0f, 300.0f},
        {3, 102, "mailbox", 0, 900.0f, 200.0f}, {4, 103, "innkeeper", 1, 100.0f, 200.0f}, {5, 104, "quest", 0, 0.0f, 200.0f}};
    std::vector<N::Spot> const inReach = N::SpotsNear(listed, centre, 250.0f);
    CHECKF(inReach.size() == 3 && inReach[0].id == 1 && inReach[1].id == 2 && inReach[2].id == 5, "spots in reach, on this map");
    for (uint32_t roll = 0; roll < 60; ++roll)
    {
        N::Spot const* pick = N::PickSpot(inReach, 1, {}, {}, roll);
        CHECKF(pick && pick->id != 1, "never the last");
        pick = N::PickSpot(inReach, 0, {2}, {}, roll);
        CHECKF(pick && pick->id != 2, "never a failed one");
        pick = N::PickSpot(inReach, 0, {}, {{5, N::kSpotBots}, {1, N::kSpotBots - 1}}, roll);
        CHECKF(pick && pick->id != 5, "never a fourth bot");
        CHECKF(!N::PickSpot(inReach, 1, {2}, {{5, N::kSpotBots}}, roll) && !N::PickSpot({}, 0, {}, {}, roll), "none left");
    }
    CHECKF(N::PickSpot(inReach, 0, {}, {}, 0)->id == 1 && N::PickSpot(inReach, 0, {}, {}, 1)->id == 2 &&
        N::PickSpot(inReach, 0, {}, {}, 2)->id == 5 && N::PickSpot(inReach, 0, {}, {{1, 2}}, 0)->id == 1, "any of them, a third bot too");
    CHECKF(N::SpotMs(0.0f, 0.0f) == 120000 && N::SpotMs(0.0f, 1.0f) == 240000 && N::SpotMs(70.0f, 0.0f) == 130000, "spot time");
    // LivingNearStaySpotBots, ...MinSec and ...MaxSec.
    {
        N::SpotRules const none, asked = N::ReadSpotRules(3, 120, 240);
        CHECKF(none.bots == 3 && none.minMs == 120000 && none.maxMs == 240000, "no setting: 3 bots, 2 to 4 minutes");
        CHECKF(asked.bots == none.bots && asked.minMs == none.minMs && asked.maxMs == none.maxMs, "the defaults, asked for");
        N::SpotRules const same = N::ReadSpotRules(1, 300, 60);
        CHECKF(same.bots == 1 && same.minMs == 300000 && same.maxMs == 300000, "a max below the min is the min");
        CHECKF(N::SpotMs(0.0f, 0.0f, same) == 300000 && N::SpotMs(0.0f, 1.0f, same) == 300000, "always the same time");
        N::SpotRules const quick = N::ReadSpotRules(3, 30, 60);
        CHECKF(N::SpotMs(70.0f, 0.0f, quick) == 40000 && N::SpotMs(70.0f, 1.0f, quick) == 70000, "the walk comes on top");
        CHECKF(N::PickSpot(inReach, 0, {}, {{1, 3}}, 0)->id == 2 && N::PickSpot(inReach, 0, {}, {{1, 3}}, 0, 4)->id == 1 &&
            N::PickSpot(inReach, 0, {}, {{1, 4}}, 0, 4)->id == 2 && N::PickSpot(inReach, 0, {}, {{1, 1}}, 0, 1)->id == 2, "bots at a spot");
    }
    CHECKF(N::OnSpot(1, 1000, 999) && !N::OnSpot(1, 1000, 1000) && !N::OnSpot(1, 1000, 1001) && !N::OnSpot(0, 1000, 1) &&
        !N::OnSpot(1, 0, 5000) && N::OnSpot(1, 50, 0xffffff00u), "on a spot until its time is over");
    CHECKF(N::LegProgress(300.0f, 100.0f) && !N::LegProgress(300.0f, 297.0f) && !N::LegProgress(300.0f, 320.0f), "a leg gets nearer");
    CHECKF(N::MayFish(false, true) && N::MayFish(false, false) && N::MayFish(true, false) && !N::MayFish(true, true),
        "no fishing on a stay in a capital; without a stay as before");

    // The store.
    N::Service& stays = N::Service::Instance();
    N::Mark mark, got;
    CHECKF(!stays.FindLimit(7, got) && !stays.Take(7, got) && !stays.Size(), "empty");
    stays.NoteGoal(7, 0, 0.0f, 0.0f);
    stays.NoteEvent(7, "LootMoney", 5);
    stays.NoteSearch(7, "quest", "empty");
    N::Spot spot;
    CHECKF(!stays.TakeSpot(7, 0, spot) && !stays.AtSpot(7, 0), "no spot without a mark");
    stays.SpotStart(7, 0.0f, 0.0f, 0.0f, 1.0f, 1, 700);
    stays.SpotFailed(7, 1);
    CHECKF(!stays.Size() && !stays.Has(7), "a note on no mark makes none");
    mark.name = "Bob";
    mark.centre = centre;
    mark.radiusYd = 250.0f;
    stays.Set(7, mark);
    CHECKF(stays.FindLimit(7, got) && got.Allows(0, 100.0f, 200.0f) && !got.Allows(0, 900.0f, 200.0f), "limits");
    CHECKF(!stays.FindLimit(8, got) && stays.Has(7) && !stays.Has(8), "another bot");
    stays.NoteEvent(7, "LootMoney", 40);
    stays.NoteEvent(7, "TravelSearchEmpty", 50);
    stays.NoteEvent(8, "SellAction", 60);
    stays.NoteSearch(7, "quest", "empty");
    stays.NoteSearch(7, "vendor", "picked");
    CHECKF(stays.Find(7, got) && got.lastWork == "LootMoney" && got.lastWorkMs == 40 && got.lastGoal == "vendor:picked", "notes");
    stays.NoteGoal(7, 0, 130.0f, 240.0f);
    stays.NoteGoal(7, 0, 103.0f, 204.0f);
    stays.NoteBlock(7, "a");
    stays.NoteBlock(7, "a");
    N::GoalSeen seen;
    seen.phase = N::GoalPhase::Travel;
    seen.leftYd = 50.0f;
    CHECKF(stays.LookAtGoal(7, seen, 41) && !stays.LookAtGoal(7, seen, 42) && !stays.LookAtGoal(8, seen, 42), "a look");
    CHECKF(stays.Find(7, got) && got.goal.pickMs == 41 && got.lastGoalMs == 0, "kept with the mark; the director sets the clock");
    stays.SawGoal(7, 42);
    stays.Ask(7, N::End::Order);
    stays.Ask(7, N::End::Need);
    CHECKF(!stays.FindLimit(7, got) && stays.Has(7), "free to go once it has asked, but still marked");
    CHECKF(stays.Find(7, got) && got.asked == N::End::Order, "the first reason stands");
    CHECKF(stays.Snapshot().size() == 1 && stays.Size() == 1, "one mark");
    CHECKF(stays.Take(7, got) && got.goals == 2 && got.farYd == 50.0f && got.blocks.size() == 1 && got.lastGoalMs == 42 &&
        got.name == "Bob" && !stays.Size(), "taken whole");

    // The store's spots.
    N::Mark city;
    city.centre = centre;
    city.radiusYd = 250.0f;
    stays.Set(20, city);
    CHECKF(!stays.TakeSpot(20, 0, spot), "a mark with no list has no spot");
    stays.Take(20, got);
    city.spots = std::make_shared<std::vector<N::Spot> const>(inReach);
    for (uint32_t guid = 20; guid < 24; ++guid)
        stays.Set(guid, city);
    for (uint32_t guid = 20; guid < 23; ++guid)
        CHECKF(stays.TakeSpot(guid, 0, spot) && spot.id == 1, "three at one spot");
    CHECKF(stays.TakeSpot(23, 0, spot) && spot.id == 2, "the fourth goes elsewhere");
    stays.SetRules(N::ReadSpotRules(4, 30, 60));
    CHECKF(stays.Rules().bots == 4 && stays.Rules().minMs == 30000 && stays.Rules().maxMs == 60000, "the rules in use");
    stays.Set(23, city);
    CHECKF(stays.TakeSpot(23, 0, spot) && spot.id == 1, "four at one spot, when asked");
    stays.SetRules(N::SpotRules());
    stays.Set(23, city);
    CHECKF(stays.TakeSpot(23, 0, spot) && spot.id == 2, "and three again");
    stays.SpotStart(20, 1.0f, 2.0f, 3.0f, 60.0f, 5000, 700);
    CHECKF(stays.Find(20, got) && got.lastSpot == 1 && got.standY == 2.0f && got.leftYd == 60.0f && got.legMs == 700 && got.spotUntilMs == 5000 &&
        !got.atSpot, "set out");
    stays.SpotLeg(20, 30.0f, 900);
    CHECKF(!stays.AtSpot(20, 2) && stays.AtSpot(20, 1) && !stays.AtSpot(20, 1), "there, once");
    CHECKF(stays.Find(20, got) && got.leftYd == 30.0f && got.legMs == 900 && got.atSpot && got.spotsSeen == 1, "seen one");
    CHECKF(stays.TakeSpot(20, 0, spot) && spot.id == 2 && stays.Find(20, got) && !got.atSpot && got.spotUntilMs == 0,
        "the next is not the last one");
    stays.SpotFailed(20, 2);
    CHECKF(stays.Find(20, got) && got.spot.id == 0 && got.failedSpots.count(2) && got.lastSpot == 1, "failed: given back");
    CHECKF(stays.TakeSpot(20, 0, spot) && spot.id == 5, "neither the last nor the failed one");
    stays.SpotFailed(20, 5);
    CHECKF(!stays.TakeSpot(20, 0, spot), "none left");
    CHECKF(stays.TakeSpot(23, 0, spot) && spot.id == 1, "one to walk to");
    stays.SpotNoPath(23, 1);
    CHECKF(stays.Find(23, got) && got.spot.id == 0 && got.failedSpots.empty(), "no path from here: given back, not given up");
    CHECKF(stays.TakeSpot(23, 0, spot) && spot.id == 1, "tried again");
    stays.SpotNoPath(23, 1);
    CHECKF(stays.Find(23, got) && got.spot.id == 0 && got.failedSpots.count(1) && got.failedSpots.size() == 1, "twice: given up");
    CHECKF(stays.TakeSpot(23, 0, spot) && spot.id != 1, "another");
    stays.SpotNoPath(23, spot.id);
    CHECKF(stays.Find(23, got) && got.failedSpots.size() == 1, "each spot has its own two");
    got.failedSpots.clear();
    got.nopathSpots.clear();
    stays.Set(23, got);
    CHECKF(stays.TakeSpot(23, 0, spot) && spot.id == 1, "the place it left is free");
    // Idle stands: 3 yd from the others, and never remembered as a spot that does not work.
    {
        stays.SpotStart(23, 50.0f, 50.0f, 0.0f, 10.0f, 5000, 700);
        N::Spot idle;
        idle.id = N::kIdleSpotId;
        idle.map = spot.map;
        idle.x = 52.0f;
        idle.y = 50.0f;
        CHECKF(!stays.TakeIdle(22, idle) && stays.Find(22, got) && !got.spot.id, "too near to another's stand");
        idle.x = 53.5f;
        CHECKF(stays.TakeIdle(22, idle) && stays.Find(22, got) && got.spot.id == N::kIdleSpotId && got.standX == 53.5f,
            "far enough");
        stays.SpotFailed(22, N::kIdleSpotId);
        CHECKF(stays.Find(22, got) && !got.spot.id && !got.failedSpots.count(N::kIdleSpotId), "failed: not remembered");
        for (int i = 0; i < 2; ++i)
        {
            CHECKF(stays.TakeIdle(22, idle), "free again");
            stays.SpotNoPath(22, N::kIdleSpotId);
        }
        CHECKF(stays.Find(22, got) && !got.failedSpots.count(N::kIdleSpotId) && !got.nopathSpots.count(N::kIdleSpotId),
            "no path: not remembered");
        CHECKF(stays.TakeIdle(22, idle), "taken");
        stays.SpotStart(22, idle.x, idle.y, idle.z, 40.0f, 9000, 700);
        CHECKF(stays.Find(22, got) && got.lastSpot == N::kIdleSpotId && got.spotUntilMs == 9000, "the last one was idle");
        stays.SpotUntil(22, 1, 7000);
        CHECKF(stays.Find(22, got) && got.spotUntilMs == 9000, "not this spot");
        stays.SpotUntil(22, N::kIdleSpotId, 7000);
        CHECKF(stays.Find(22, got) && got.spotUntilMs == 7000, "counted from the arrival");
        CHECKF(stays.TakeSpot(22, 0, spot) && spot.id != N::kIdleSpotId, "a spot from the list again");
        N::IdleRefusals refused;
        refused.road = 3;
        refused.path = 1;
        CHECKF(refused.Text() == "snap=0 dist=0 water=0 indoors=0 road=3 crowd=0 tight=0 guards=0 path=1 busy=0", "why");
    }
    stays.NoteGoal(21, 0, 100.0f, 200.0f);
    CHECKF(stays.Find(21, got) && got.spot.id == 0, "a goal gives the spot back");
    for (uint32_t guid = 20; guid < 24; ++guid)
        stays.Take(guid, got);
    CHECKF(!stays.Size(), "all gone");

    // LivingNearStayKeepBusy: the store remembers only with it on, and forgets with the stay.
    N::Mark busy;
    stays.Set(30, busy);
    stays.NoteNothingHere(30, 0, 5.0f, 5.0f);
    CHECKF(stays.Find(30, got) && !got.HadNothing(0, 5.0f, 5.0f) && !stays.SkipCooldown(30, 1000), "switched off");
    busy.keepBusy = 1;
    stays.Set(30, busy);
    stays.NoteNothingHere(30, 0, 5.0f, 5.0f);
    CHECKF(stays.Find(30, got) && got.HadNothing(0, 5.0f, 5.0f) && !got.HadNothing(0, 50.0f, 5.0f), "remembered");
    CHECKF(stays.SkipCooldown(30, 1000) && !stays.SkipCooldown(30, 1000 + N::kSkipMs - 1) &&
        stays.SkipCooldown(30, 1000 + N::kSkipMs), "one skip in a while");
    stays.Moved(30, {1000, 0, 1.0f, 2.0f, 3.0f});
    CHECKF(stays.Find(30, got) && got.moves.steps.size() == 1 && got.skips == 2, "moved");
    stays.Take(30, got);
    stays.NoteNothingHere(30, 0, 5.0f, 5.0f);
    CHECKF(!stays.Has(30) && !stays.SkipCooldown(30, 99000), "no stay, nothing kept");
    stays.Set(30, busy);
    CHECKF(stays.Find(30, got) && !got.HadNothing(0, 5.0f, 5.0f), "the next stay starts afresh");
    stays.Take(30, got);

    // LivingNearStayKeepBusy 2: a spot without a path is given up at once, with 1 the second time.
    for (int keep = 1; keep <= 2; ++keep)
    {
        N::Mark mark;
        mark.keepBusy = keep;
        mark.spots = std::make_shared<std::vector<N::Spot> const>(std::vector<N::Spot>{{1, 11, "banker"}, {2, 12, "mailbox"}});
        stays.Set(40, mark);
        N::Spot spot;
        CHECKF(stays.TakeSpot(40, 0, spot) && spot.id == 1, "keep %d", keep);
        stays.SpotNoPath(40, 1);
        CHECKF(stays.TakeSpot(40, 0, spot) && spot.id == (keep == 2 ? 2u : 1u), "keep %d: got %u", keep, spot.id);
        // A failed spot is free for another bot.
        stays.SpotNoPath(40, spot.id);
        CHECKF(stays.Find(40, got) && !got.spot.id, "keep %d: released", keep);
        stays.Take(40, got);
    }

    // The director's word to step in is taken once, and goes with the stay.
    CHECKF(!stays.TakeStepIn(41), "nobody");
    stays.StepIn(41);
    CHECKF(!stays.TakeStepIn(41), "no stay");
    stays.Set(41, busy);
    stays.Set(42, busy);
    stays.StepIn(41);
    stays.StepIn(41);
    CHECKF(!stays.TakeStepIn(42) && stays.TakeStepIn(41) && !stays.TakeStepIn(41), "once, for its own");
    stays.StepIn(41);
    stays.Set(41, busy);
    CHECKF(!stays.TakeStepIn(41), "a new stay");
    stays.StepIn(41);
    stays.Take(41, got);
    stays.StepIn(42);
    CHECKF(!stays.TakeStepIn(41) && stays.TakeStepIn(42), "gone with the stay");
    stays.Take(42, got);

    // When it may.
    N::StepInFacts idle;
    idle.keepBusy = 2;
    idle.idleMs = N::kStepInMs;
    CHECKF(N::MayStepIn(idle), "idle 20 s without a goal");
    // Why it may not: a reason exactly when it has been idle for long enough, may not step in and is at no spot.
    CHECKF(N::StepInQuiet(idle) == N::Quiet::None, "it may");
    int quietWrong = 0;
    for (int bits = 0; bits < 512; ++bits)
    {
        N::StepInFacts f;
        f.keepBusy = bits & 1 ? 2 : 1;
        f.idleMs = bits & 2 ? N::kStepInMs : N::kStepInMs - 1;
        f.phase = bits & 4 ? N::GoalPhase::None : N::GoalPhase::Travel;
        f.cooldown = bits & 8;
        f.alive = bits & 16;
        f.combat = bits & 32;
        f.moving = bits & 64;
        f.trading = bits & 128;
        f.atSpot = bits & 256;
        bool const due = f.idleMs >= N::kStepInMs && !f.atSpot;
        quietWrong += (N::StepInQuiet(f) != N::Quiet::None) != (due && !N::MayStepIn(f));
        quietWrong += N::StepInQuiet(f) == N::Quiet::Other;
    }
    CHECKF(!quietWrong, "%d of 512 cases without the right reason", quietWrong);
    auto const quiet = [&idle](auto change) { N::StepInFacts f = idle; change(f); return N::StepInQuiet(f); };
    CHECKF(quiet([](auto& f) { f.keepBusy = 1; }) == N::Quiet::Off, "off");
    CHECKF(quiet([](auto& f) { f.phase = N::GoalPhase::Travel; }) == N::Quiet::Goal, "a goal");
    CHECKF(quiet([](auto& f) { f.trading = true; }) == N::Quiet::Busy, "trading");
    CHECKF(quiet([](auto& f) { f.moving = true; }) == N::Quiet::Moving, "moving");
    N::QuietCount count;
    CHECKF(count.Text() == "-", "nothing yet");
    count.Add(N::Quiet::None);
    CHECKF(count.Text() == "-", "none is no reason");
    count.Add(N::Quiet::Moving);
    count.Add(N::Quiet::NoTurn);
    count.Add(N::Quiet::NoTurn);
    CHECKF(count.Text() == "noturn:2,moving:1", "the most frequent first: %s", count.Text().c_str());
    CHECKF(std::string(N::QuietName(N::Quiet::Other)) == "other" && std::string(N::QuietName(N::Quiet::Outside)) == "outside",
        "names in order");

    // Outside the capital (LivingNearStayStranded): without it only a bot on its way to a spot goes on, as before.
    for (int bits = 0; bits < 16; ++bits)
    {
        bool const inCity = bits & 1, held = bits & 2, noWayIn = bits & 4;
        int const keepBusy = bits & 8 ? 2 : 0;
        CHECKF(N::MayRunRoutine(inCity, held, keepBusy, false, noWayIn) == (inCity || (keepBusy && held)), "switch 0, %d", bits);
        CHECKF(N::MaySeekSpot(inCity, false, noWayIn) == inCity, "switch 0, a new spot, %d", bits);
    }
    CHECKF(N::MayRunRoutine(false, false, 2, true, false) && N::MaySeekSpot(false, true, false), "it walks in");
    CHECKF(!N::MayRunRoutine(false, false, 2, true, true) && !N::MaySeekSpot(false, true, true), "no way in: one search only");
    CHECKF(N::MaySeekSpot(true, true, true), "back in the city it works again");
    {
        N::Service out;
        N::Mark got;
        out.Set(50, N::Mark());
        out.Quieted(50, N::Quiet::Outside);
        out.InCity(50, 900);
        CHECKF(out.Find(50, got) && got.outside == N::OutsideAct::None && got.citySec == -1 && !got.noWayIn, "never outside");
        CHECKF(got.quiet.Text() == "outside:1", "counted");
        out.SawGoal(50, 1000);
        CHECKF(out.Find(50, got) && got.quiet.Text() == "-", "busy again: from the start");
        out.Outside(50, N::OutsideAct::WalkIn, 1000);
        out.Outside(50, N::OutsideAct::Wander, 5000);
        CHECKF(out.Find(50, got) && got.outside == N::OutsideAct::Wander && got.noWayIn && got.outsideMs == 1000, "wanders");
        out.InCity(50, 31000);
        out.InCity(50, 99000);
        CHECKF(out.Find(50, got) && got.citySec == 30, "in the city 30 s after the first: %d", got.citySec);
    }
    N::PointRefusals refused;
    refused.snap = 5;
    refused.sight = 3;
    CHECKF(refused.Text() == "snap=5 water=0 dist=0 sight=3 guards=0", "%s", refused.Text().c_str());
    auto const may = [&idle](auto change) { N::StepInFacts f = idle; change(f); return N::MayStepIn(f); };
    CHECKF(!may([](auto& f) { f.keepBusy = 1; }) && !may([](auto& f) { f.keepBusy = 0; }), "round 2 behaviour");
    CHECKF(!may([](auto& f) { f.idleMs = N::kStepInMs - 1; }), "too soon");
    CHECKF(!may([](auto& f) { f.moving = true; }) && !may([](auto& f) { f.combat = true; }) &&
        !may([](auto& f) { f.alive = false; }) && !may([](auto& f) { f.trading = true; }) &&
        !may([](auto& f) { f.atSpot = true; }), "it is doing something");
    CHECKF(!may([](auto& f) { f.phase = N::GoalPhase::Travel; }) && !may([](auto& f) { f.phase = N::GoalPhase::Work; }) &&
        !may([](auto& f) { f.phase = N::GoalPhase::Other; }), "it has a goal");
    CHECKF(may([](auto& f) { f.phase = N::GoalPhase::Other; f.cooldown = true; }), "a goal that is over");

    // Where to look: at an NPC itself, in front of a mailbox and on the bot's side of it.
    float lookX = 0.0f, lookY = 0.0f;
    N::Spot const box{1, 1, "mailbox", 0, 100.0f, 50.0f, 0.0f, 0.0f}, banker{2, 1, "banker", 0, 100.0f, 50.0f, 0.0f, 0.0f};
    N::LookAt(banker, 105.0f, 50.0f, lookX, lookY);
    CHECKF(lookX == 100.0f && lookY == 50.0f, "npc");
    N::LookAt(box, 105.0f, 50.0f, lookX, lookY);
    CHECKF(std::fabs(lookX - 101.5f) < 0.01f && lookY == 50.0f, "mailbox %.2f", lookX);
    N::LookAt(box, 100.0f, 46.0f, lookX, lookY);
    CHECKF(lookX == 100.0f && std::fabs(lookY - 48.5f) < 0.01f, "from the south %.2f", lookY);
    N::LookAt(box, 101.0f, 50.0f, lookX, lookY);
    CHECKF(lookX == 100.0f, "inside it");

    // --- a bot with no path out of its place (LivingNearStayStranded) ---
    {
        // The player rule. A viewer: how far off, and what the sight check says.
        auto const unseen = [](std::vector<float> const& yds, N::Sight sight)
        { return N::UnseenAt(yds, N::kViewerSightYd, [sight](size_t) { return sight; }); };
        CHECKF(unseen({}, N::Sight::Seen) == N::Unseen::Ok, "nobody on the map");
        CHECKF(unseen({24.0f}, N::Sight::Hidden) == N::Unseen::Close, "24 yd without sight refuses");
        CHECKF(unseen({26.0f}, N::Sight::Hidden) == N::Unseen::Ok, "26 yd without sight allows");
        CHECKF(unseen({100.0f}, N::Sight::Seen) == N::Unseen::Seen, "100 yd with sight refuses");
        CHECKF(unseen({100.0f}, N::Sight::Unknown) == N::Unseen::Seen, "a check that can't be made refuses");
        CHECKF(unseen({151.0f}, N::Sight::Seen) == N::Unseen::Ok, "151 yd is out of range");
        CHECKF(N::UnseenAt({200.0f}, 250.0f, [](size_t) { return N::Sight::Seen; }) == N::Unseen::Seen, "the server shows further");
        CHECKF(unseen({std::nanf("")}, N::Sight::Hidden) == N::Unseen::Close, "no distance refuses");
        CHECKF(N::UnseenAt({30.0f, 40.0f}, 150.0f, [](size_t i) { return i ? N::Sight::Seen : N::Sight::Hidden; }) ==
            N::Unseen::Seen, "one viewer of two is enough");
        CHECKF(N::UnseenBoth(N::Unseen::Ok, N::Unseen::Ok) == N::Unseen::Ok, "both ends good");
        CHECKF(N::UnseenBoth(N::Unseen::Seen, N::Unseen::Ok) == N::Unseen::Seen, "the start is seen");
        CHECKF(N::UnseenBoth(N::Unseen::Ok, N::Unseen::Close) == N::Unseen::Close, "the end is close");
        CHECKF(std::string(N::UnseenName(N::Unseen::Close)) == "near" && std::string(N::UnseenName(N::Unseen::Seen)) == "seen",
            "the names in the log");
    }
    {
        // What counts as stuck: three different spots from one place. The streak itself is travelrepick::NoPathTrapStreak.
        N::Stuck s;
        CHECKF(s.NoPath(0, 100.0f, 100.0f, 10.0f, 1) && !s.NoPath(0, 101.0f, 100.0f, 10.0f, 1) &&
            !s.NoPath(0, 100.0f, 100.0f, 10.0f, 1), "the same spot counts once");
        CHECKF(s.NoPath(0, 103.0f, 100.0f, 10.0f, 2) && s.NoPath(0, 107.0f, 100.0f, 10.0f, 3) && s.spots.size() == 3, "three");
        s.Begin();
        CHECKF(s.On() && s.Working() && s.At(0, 107.5f, 100.0f, 10.0f), "within 8 yd is the same place");
        CHECKF(!s.At(0, 108.5f, 100.0f, 10.0f) && !s.At(1, 100.0f, 100.0f, 10.0f) && !s.At(0, 100.0f, 100.0f, 21.0f),
            "8 yd, another map or another floor is not");
        CHECKF(s.NoPath(0, 109.0f, 100.0f, 10.0f, 1) && s.spots.size() == 1 && !s.On(), "moved: from the start");
    }
    {
        // The ring.
        float x, y;
        N::RingXY(0, 10.0f, 20.0f, x, y);
        CHECKF(std::fabs(x - 14.0f) < 0.01f && std::fabs(y - 20.0f) < 0.01f, "the first is 4 yd off");
        N::RingXY(N::kRingPoints - 1, 0.0f, 0.0f, x, y);
        CHECKF(std::fabs(std::hypot(x, y) - 20.0f) < 0.01f, "the last is 20 yd off");
        N::Stuck s;
        s.PlaceAt(0, 0.0f, 0.0f, 0.0f);
        CHECKF(!N::MayTakePoint(s, {0.5f, 0.0f, 0.0f}) && N::MayTakePoint(s, {24.0f, 0.0f, 8.0f}) &&
            !N::MayTakePoint(s, {25.0f, 0.0f, 0.0f}) && !N::MayTakePoint(s, {10.0f, 0.0f, 9.0f}), "1 to 24 yd, 8 yd up or down");
        s.points.push_back({10.0f, 0.0f, 0.0f});
        CHECKF(!N::MayTakePoint(s, {10.5f, 0.0f, 0.0f}) && N::MayTakePoint(s, {11.5f, 0.0f, 0.0f}), "1 yd apart");
    }
    {
        // The spot a ring point must have a path to: the failed ones in turn, not the one near by.
        std::vector<int> const failed = {11, 12, 13}, others = {21, 22, 23, 24};
        auto const any = [](int) { return true; };
        auto const is = [](int const* target, int id) { return target && *target == id; };
        CHECKF(is(N::HopTarget(failed, others, 0, any), 11) && is(N::HopTarget(failed, others, 1, any), 12) &&
            is(N::HopTarget(failed, others, 2, any), 13) && is(N::HopTarget(failed, others, 3, any), 11), "in turn");
        auto const not12 = [](int id) { return id != 12; };
        CHECKF(is(N::HopTarget(failed, others, 1, not12), 13) && is(N::HopTarget(failed, others, 2, not12), 13),
            "no place to stand: the next failed one, not another spot");
        CHECKF(is(N::HopTarget(failed, others, 1, [](int id) { return id > 21; }), 22), "none of them has one: another spot");
        int asked = 0;
        auto const nobody = [&](int) { ++asked; return false; };
        CHECKF(!N::HopTarget(failed, others, 7, nobody) && asked == 6, "three of each are asked, then none: %d", asked);
        std::vector<int> const empty;
        CHECKF(is(N::HopTarget(empty, others, 5, any), 21) && !N::HopTarget(empty, empty, 5, any), "nothing failed, nothing there");
        std::vector<int> const five = {1, 2, 3, 4, 5};
        asked = 0;
        CHECKF(!N::HopTarget(five, empty, 4, nobody) && asked == 3, "five failed: still three");

        // The finding on 11a684904: the near points reach only the spot on the same cut-off ground (21). Not a way out.
        N::Stuck s;
        s.NoPath(0, 0.0f, 0.0f, 0.0f, 11);
        s.Begin();
        auto const flat = [](uint32_t i, N::RingPoint& p) { N::RingXY(i, 0.0f, 0.0f, p.x, p.y); return true; };
        auto const ok = [](N::RingPoint const&) { return N::Unseen::Ok; };
        auto const path = [&](N::RingPoint const& p)
        {
            int const* target = N::HopTarget(failed, others, s.searches, any);
            bool const outside = std::hypot(p.x, p.y) > 10.0f;
            return target && (*target == 21 || (outside && *target != 12)); // 12 is out of reach from everywhere
        };
        for (int turn = 0; s.step == N::StuckStep::Search && turn < 100; ++turn)
            N::SearchRing(s, 1000, flat, ok, path, [] { return false; });
        CHECKF(s.step == N::StuckStep::Hop && std::fabs(std::hypot(s.hop.x, s.hop.y) - 12.0f) < 0.01f && s.searches <= 26,
            "off the cut-off ground: %.1f yd after %u", std::hypot(s.hop.x, s.hop.y), s.searches);
    }
    {
        // The search. A flat floor; the rule and the path are the case's own.
        auto const flat = [](uint32_t i, N::RingPoint& p) { N::RingXY(i, 0.0f, 0.0f, p.x, p.y); return true; };
        auto const never = [] { return false; };
        auto const yd = [](N::RingPoint const& p) { return std::hypot(p.x, p.y); };
        auto const begin = []
        {
            N::Stuck s;
            s.NoPath(0, 0.0f, 0.0f, 0.0f, 1);
            s.Begin();
            return s;
        };
        auto const all = [](N::RingPoint const&) { return true; };
        auto const none = [](N::RingPoint const&) { return false; };
        auto const ok = [](N::RingPoint const&) { return N::Unseen::Ok; };
        auto const seen = [](N::RingPoint const&) { return N::Unseen::Seen; };

        N::Stuck s = begin();
        N::SearchRing(s, 1000, flat, ok, all, never);
        CHECKF(s.step == N::StuckStep::Hop && s.searches == 1 && std::fabs(yd(s.hop) - 4.0f) < 0.01f, "the nearest at once");

        s = begin();
        N::SearchRing(s, 1000, flat, [&](N::RingPoint const& p) { return yd(p) < 5.0f ? N::Unseen::Seen : N::Unseen::Ok; }, all, never);
        CHECKF(s.step == N::StuckStep::Hop && std::fabs(yd(s.hop) - 8.0f) < 0.01f && s.searches == 1,
            "the nearest are seen, the next are not: %.1f after %u", yd(s.hop), s.searches);

        // No path anywhere: four searches a turn, 60 in all, then the rescue.
        s = begin();
        uint32_t turns = 0, before = 0;
        while (s.step == N::StuckStep::Search && turns < 100)
        {
            N::SearchRing(s, 1000 + turns, flat, ok, none, never);
            CHECKF(s.searches - before <= N::kRingTurnSearches, "%u in one turn", s.searches - before);
            before = s.searches;
            ++turns;
        }
        CHECKF(s.step == N::StuckStep::Rescue && s.searches == 60 && turns == 16, "%u searches, %u turns", s.searches, turns);

        // Time is up at once, every turn: one point a turn, and it still ends.
        s = begin();
        for (turns = 0; s.step == N::StuckStep::Search && turns < 1000; ++turns)
            N::SearchRing(s, 1000, flat, ok, none, [] { return true; });
        CHECKF(s.step == N::StuckStep::Rescue && turns == 61, "slow turns %u", turns);

        // No floor: not one search.
        s = begin();
        for (turns = 0; s.step == N::StuckStep::Search && turns < 1000; ++turns)
            N::SearchRing(s, 1000, [](uint32_t, N::RingPoint&) { return false; }, ok, all, never);
        CHECKF(s.step == N::StuckStep::Rescue && !s.searches, "no floor");

        // Everything is seen: it keeps points with a path and waits, then hops without a search once the viewer is gone.
        s = begin();
        for (turns = 0; s.step == N::StuckStep::Search && turns < 1000; ++turns)
            N::SearchRing(s, 1000, flat, seen, all, never);
        CHECKF(s.step == N::StuckStep::Wait && s.kept.size() == N::kRingKept && s.searches == N::kRingKept && s.why == N::Unseen::Seen,
            "waits with %u points", unsigned(s.kept.size()));
        CHECKF(!s.Working() && !s.Due(10999) && s.Due(11000), "asked again every 10 s");
        N::PickKept(s, 11000, seen);
        CHECKF(s.step == N::StuckStep::Wait && !s.Due(20999) && s.Due(21000), "still there");
        N::PickKept(s, 21000, ok);
        CHECKF(s.step == N::StuckStep::Hop && s.searches == N::kRingKept && std::fabs(yd(s.hop) - 4.0f) < 0.01f, "gone: the nearest");

        // Seen everywhere and no path anywhere: that is no point, not a viewer in the way.
        s = begin();
        for (turns = 0; s.step == N::StuckStep::Search && turns < 1000; ++turns)
            N::SearchRing(s, 1000, flat, seen, none, never);
        CHECKF(s.step == N::StuckStep::Rescue && s.searches == 60, "none has a path");

        // A viewer comes between the pick and the teleport.
        s = begin();
        N::SearchRing(s, 1000, flat, ok, all, never);
        N::HopRefused(s, N::Unseen::Close, 1100);
        CHECKF(s.step == N::StuckStep::Search && s.kept.size() == 1 && s.why == N::Unseen::Close, "refused: the ring goes on");
        N::SearchRing(s, 1200, flat, ok, all, never);
        CHECKF(s.step == N::StuckStep::Hop && s.searches == 2 && s.ringMs == 1000, "the next point, the same ring search");
        s.cursor = N::kRingPoints;
        N::HopRefused(s, N::Unseen::Seen, 1300);
        N::HopRefused(s, N::Unseen::Seen, 1300);
        CHECKF(s.step == N::StuckStep::Wait && s.kept.size() == 2 && !s.Due(1301), "kept once, then it waits");

        // One ring search a minute, at another place too.
        s.PlaceAt(0, 50.0f, 0.0f, 0.0f);
        s.Begin();
        CHECKF(!s.Due(60999) && s.Due(61000), "60 s from the first ring");
        N::SearchRing(s, 61000, flat, ok, none, never);
        CHECKF(s.ringMs == 61000 && s.Due(61001), "begun, it goes on");
        CHECKF(N::StuckText(s, 8.0f, -1.0f, "-", "Undercity").find("50.0,0.0,0.0 spots=0 yd=8 viewer=-1 searches=") == 0, "%s",
            N::StuckText(s, 8.0f, -1.0f, "-", "Undercity").c_str());
    }
    {
        // The store.
        N::Service st;
        N::Mark mark, got;
        mark.startMs = 100;
        mark.keepBusy = 2;
        std::vector<N::Spot> three(3);
        for (uint32_t i = 0; i < 3; ++i)
            three[i].id = i + 1;
        mark.spots = std::make_shared<std::vector<N::Spot> const>(three);
        st.Set(60, mark);
        CHECKF(!st.StuckNoPath(60, 0, 1.0f, 1.0f, 1.0f, 1) && st.Find(60, got) && !got.stuck.placed, "switch 0: nothing");
        mark.stranded = true;
        st.Set(60, mark);
        for (uint32_t id = 1; id < 4; ++id)
        {
            CHECKF(st.StuckNoPath(60, 0, 1.0f, 1.0f, 1.0f, id) && !st.StuckNoPath(60, 0, 1.0f, 1.0f, 1.0f, id), "spot %u", id);
            st.SpotNoPath(60, id);
        }
        N::Spot spot;
        CHECKF(!st.TakeSpot(60, 0, spot) && !st.StuckDue(60, 200), "all failed, not begun");
        st.StuckBegin(60);
        CHECKF(st.StuckDue(60, 200) && !st.StuckDue(61, 200), "this bot only");
        CHECKF(st.TakeSpot(60, 0, spot) && spot.id, "the spots are given back");
        CHECKF(st.Find(60, got) && got.failedSpots.empty() && got.stuck.On(), "none failed");
        got.stuck.Clear();
        got.stuck.hopped = true;
        got.stuck.hopMs = 1000;
        st.StuckPut(60, 99, got.stuck);
        CHECKF(st.StuckDue(60, 200), "another stay's copy is dropped");
        st.StuckPut(60, 100, got.stuck);
        CHECKF(!st.StuckDue(60, 200), "hopped: no more to do");
        CHECKF(st.HopResult(60, 6500) == 5 && st.HopResult(60, 7000) == -1, "the result once");
        st.StuckBegin(60);
        st.Set(60, mark);
        CHECKF(!st.StuckDue(60, 200), "a new stay is not stuck");
        st.StuckBegin(60);
        CHECKF(st.Take(60, got) && got.stuck.On() && !st.StuckDue(60, 200), "gone with the stay");
    }

    std::printf(g_fail ? "test_near_stay_policy: FAILED %d\n" : "test_near_stay_policy: passed\n", g_fail);
    return g_fail ? 1 : 0;
}
