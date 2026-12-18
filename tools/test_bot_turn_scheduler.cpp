// Standalone regression test for the random-pool turn scheduler
// (runtime/BotTurnScheduler.h). Exercises the rules that must not regress:
// a turn is due at the AI's own delay but never later than the situation
// allows, AI combat counts as combat, the due check survives the world
// clock wrapping, due bots are served most overdue relative to their
// tolerance, and in a simulated overloaded pool no bot starves while fights
// stay ahead of idle walking.
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra tools/test_bot_turn_scheduler.cpp -o /tmp/test_bot_turn_scheduler
//   /tmp/test_bot_turn_scheduler

#include "../runtime/BotTurnScheduler.h"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <vector>

using namespace TortoiseBots;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

static void TestNextDueCapsTheAiDelay()
{
    // The AI's own delay wins while it is shorter than the situation's cap.
    CHECK(TurnNextDueMs(1000, 100, TurnSituation::Combat) == 1100);
    CHECK(TurnNextDueMs(1000, 1000, TurnSituation::Normal) == 2000);
    CHECK(TurnNextDueMs(1000, 0, TurnSituation::Normal) == 1000);
    // A long wait (GCD, cast, passive delay) is cut to the cap, so reactions
    // still run in a fight and an idle bot still looks around.
    CHECK(TurnNextDueMs(1000, 1500, TurnSituation::Combat) == 1400);
    CHECK(TurnNextDueMs(1000, 10000, TurnSituation::Normal) == 4000);
    CHECK(TurnNextDueMs(1000, 5000, TurnSituation::Dead) == 2000);
    CHECK(TurnNextDueMs(1000, 5000, TurnSituation::Battleground) == 2000);
    CHECK(TurnNextDueMs(1000, 2000, TurnSituation::Teleport) == 1100);
    // More urgent situations never tolerate a longer wait.
    CHECK(TurnMaxWaitMs(TurnSituation::Teleport) <= TurnMaxWaitMs(TurnSituation::Combat));
    CHECK(TurnMaxWaitMs(TurnSituation::Combat) <= TurnMaxWaitMs(TurnSituation::Dead));
    CHECK(TurnMaxWaitMs(TurnSituation::Dead) <= TurnMaxWaitMs(TurnSituation::Normal));
    CHECK(TurnMaxWaitMs(TurnSituation::Battleground) <= TurnMaxWaitMs(TurnSituation::Normal));
}

static void TestAiCombatCountsAsCombat()
{
    TurnFacts facts;
    CHECK(TurnSituationFrom(facts) == TurnSituation::Normal);
    // The core's flag alone, the AI's combat engine alone (closing on or
    // pulling a target, a moment after the core drops it), or both: combat.
    facts.coreCombat = true;
    CHECK(TurnSituationFrom(facts) == TurnSituation::Combat);
    facts.coreCombat = false;
    facts.aiCombat = true;
    CHECK(TurnSituationFrom(facts) == TurnSituation::Combat);
    facts.coreCombat = true;
    CHECK(TurnSituationFrom(facts) == TurnSituation::Combat);
    // AI combat inside a battleground is still the faster combat class.
    facts.coreCombat = false;
    facts.battleground = true;
    CHECK(TurnSituationFrom(facts) == TurnSituation::Combat);
    facts.aiCombat = false;
    CHECK(TurnSituationFrom(facts) == TurnSituation::Battleground);
    // Teleport and death outrank a stale AI combat state.
    facts.aiCombat = true;
    facts.alive = false;
    CHECK(TurnSituationFrom(facts) == TurnSituation::Dead);
    facts.teleporting = true;
    CHECK(TurnSituationFrom(facts) == TurnSituation::Teleport);
}

static void TestDueSurvivesClockWrap()
{
    CHECK(TurnIsDue(500, 500));
    CHECK(TurnIsDue(501, 500));
    CHECK(!TurnIsDue(499, 500));
    // Due just before the wrap, checked just after it.
    uint32_t const dueMs = 0xFFFFFF00u;
    CHECK(TurnIsDue(0x00000010u, dueMs));
    // Due just after the wrap, checked just before it.
    CHECK(!TurnIsDue(0xFFFFFF00u, TurnNextDueMs(0xFFFFFF00u, 1000, TurnSituation::Normal)));
}

static void TestOrderIsRelativeToTolerance()
{
    uint32_t const now = 10000;
    std::vector<DueTurn> due = {
        {1, now - 1000, TurnSituation::Normal}, // 1000 of 3000 = 0.33
        {2, now - 200, TurnSituation::Combat},  // 200 of 400 = 0.50
        {3, now - 2000, TurnSituation::Normal}, // 2000 of 3000 = 0.67
        {4, now - 100, TurnSituation::Combat},  // 100 of 400 = 0.25
        {5, now, TurnSituation::Normal},        // just due
        {6, now, TurnSituation::Combat},        // just due, more urgent
    };
    OrderDueTurns(due, now);
    std::vector<uint32_t> order;
    for (DueTurn const& t : due)
        order.push_back(t.guidLow);
    CHECK((order == std::vector<uint32_t>{3, 2, 1, 4, 6, 5}));

    // Ordering also holds across the clock wrap.
    uint32_t const wrapNow = 0x00000100u;
    std::vector<DueTurn> wrapped = {
        {7, wrapNow - 50, TurnSituation::Normal},
        {8, wrapNow - 0x200, TurnSituation::Normal}, // due before the wrap
    };
    OrderDueTurns(wrapped, wrapNow);
    CHECK(wrapped[0].guidLow == 8);
}

static void TestPassiveSleepsLongerAndWakesOnChange()
{
    // A passive bot keeps the delay its AI asked for up to 10 s; a normal
    // one is still capped at 3 s.
    CHECK(TurnMaxWaitMs(TurnSituation::Passive) == 10000);
    CHECK(TurnNextDueMs(1000, 10000, TurnSituation::Passive) == 11000);
    CHECK(TurnNextDueMs(1000, 60000, TurnSituation::Passive) == 11000);
    CHECK(TurnNextDueMs(1000, 500, TurnSituation::Passive) == 1500);
    CHECK(TurnNextDueMs(1000, 10000, TurnSituation::Normal) == 4000);

    // Passive is the least urgent fact: anything else overrides it.
    TurnFacts facts;
    facts.passive = true;
    CHECK(TurnSituationFrom(facts) == TurnSituation::Passive);
    facts.battleground = true;
    CHECK(TurnSituationFrom(facts) == TurnSituation::Battleground);
    facts.coreCombat = true;
    CHECK(TurnSituationFrom(facts) == TurnSituation::Combat);
    facts.alive = false;
    CHECK(TurnSituationFrom(facts) == TurnSituation::Dead);
    facts.teleporting = true;
    CHECK(TurnSituationFrom(facts) == TurnSituation::Teleport);

    // A bot on a flight path sleeps like a passive one, and landing (flying
    // -> normal) is a change of situation, so it is due at once.
    TurnFacts flight;
    flight.flying = true;
    CHECK(TurnSituationFrom(flight) == TurnSituation::Passive);
    flight.teleporting = true; // a flight that crosses maps still acks at once
    CHECK(TurnSituationFrom(flight) == TurnSituation::Teleport);
    TurnFacts landed;
    CHECK(TurnSituationChangeMakesDue(TurnSituation::Passive, TurnSituationFrom(landed)));

    // A travel leg: without leave to sleep the wait is the move cap; with it
    // the bot waits for the leg, up to the passive cap; a short leg is never
    // stretched. A cruising bot is scheduled as passive.
    CHECK(TravelLegWaitMs(11000, 3000, false) == 3000);
    CHECK(TravelLegWaitMs(11000, 3000, true) == 10000);
    CHECK(TravelLegWaitMs(7000, 3000, true) == 7000);
    CHECK(TravelLegWaitMs(1200, 3000, true) == 1200);
    CHECK(TravelLegWaitMs(1200, 3000, false) == 1200);
    CHECK(TravelLegWaitMs(30000, 15000, true) == 15000); // a larger configured move cap stands
    TurnFacts cruise;
    cruise.cruising = true;
    CHECK(TurnSituationFrom(cruise) == TurnSituation::Passive);
    cruise.coreCombat = true; // attacked on the road: combat wins, due at once
    CHECK(TurnSituationFrom(cruise) == TurnSituation::Combat);
    CHECK(TurnSituationChangeMakesDue(TurnSituation::Passive, TurnSituation::Combat));

    // Waking: a passive bot pulled into combat, killed, or walked up to by a
    // real player (passive -> normal) is due at once. Going passive never
    // grants a turn, and no change is no wake.
    CHECK(TurnSituationChangeMakesDue(TurnSituation::Passive, TurnSituation::Combat));
    CHECK(TurnSituationChangeMakesDue(TurnSituation::Passive, TurnSituation::Dead));
    CHECK(TurnSituationChangeMakesDue(TurnSituation::Passive, TurnSituation::Normal));
    CHECK(TurnSituationChangeMakesDue(TurnSituation::Combat, TurnSituation::Normal));
    CHECK(!TurnSituationChangeMakesDue(TurnSituation::Normal, TurnSituation::Passive));
    CHECK(!TurnSituationChangeMakesDue(TurnSituation::Combat, TurnSituation::Passive));
    CHECK(!TurnSituationChangeMakesDue(TurnSituation::Passive, TurnSituation::Passive));
    CHECK(!TurnSituationChangeMakesDue(TurnSituation::Normal, TurnSituation::Normal));

    // Under load a passive bot is the most patient: equally overdue in ms,
    // the normal bot runs first, and a passive bot left waiting still climbs.
    std::vector<DueTurn> due;
    due.push_back({1, 1000, TurnSituation::Passive});
    due.push_back({2, 1000, TurnSituation::Normal});
    OrderDueTurns(due, 4000);
    CHECK(due[0].guidLow == 2);
    due.clear();
    due.push_back({1, 1000, TurnSituation::Passive});   // 30 s late: 3x its cap
    due.push_back({2, 28000, TurnSituation::Normal});   // 3 s late: 1x its cap
    OrderDueTurns(due, 31000);
    CHECK(due[0].guidLow == 1);
}

static void TestNearPlayerRunsFirstWithoutStarving()
{
    // Near beats far even when the far bot is later: a just-due near bot
    // runs before a 2 s-late walker. Inside each group today's order
    // holds (most overdue relative to tolerance, then situation, guid).
    uint32_t const now = 50000;
    std::vector<DueTurn> due = {
        {1, now - 2000, TurnSituation::Normal, false}, // 2000/3000 = 0.67
        {2, now - 100, TurnSituation::Combat, false},  // 100/400 = 0.25
        {3, now, TurnSituation::Normal, true},          // just due
        {4, now - 150, TurnSituation::Combat, true},    // 150/400 = 0.375
    };
    OrderDueTurns(due, now);
    CHECK(due[0].nearPlayer);
    CHECK(due[1].nearPlayer);
    CHECK(!due[2].nearPlayer);
    CHECK(!due[3].nearPlayer);
    CHECK(due[0].guidLow == 4);
    CHECK(due[1].guidLow == 3);
    CHECK(due[2].guidLow == 1);
    CHECK(due[3].guidLow == 2);
}

// AiPlayerbot.PoolRunBotsFirst (R100: 1000 pool bots, run leaders' turns
// seconds late behind idle bots): run-bound bots go right after the near-player
// bots; a bot not in a run that has waited kRunFirstStarveMs joins them; off,
// today's order exactly.
static void TestRunBotsFirst()
{
    uint32_t const now = 50000;
    auto make = [&]()
    {
        std::vector<DueTurn> due = {
            {1, now - 3000, TurnSituation::Normal, false}, // idle, very late
            {2, now - 100, TurnSituation::Normal, false},  // run bot, just late
            {3, now - 200, TurnSituation::Combat, true},   // near a player
            {4, now - kRunFirstStarveMs, TurnSituation::Normal, false}, // idle, starved
            {5, now - 50, TurnSituation::Combat, false},   // run bot in combat
        };
        due[1].runBound = true;
        due[4].runBound = true;
        return due;
    };
    std::vector<DueTurn> on = make();
    OrderDueTurns(on, now, true);
    CHECK(on[0].guidLow == 3); // near-player first still
    // Then the run-first class by today's score: 4 (5000/3000), 2 (100/3000), 5 (50/400 ranks above 2).
    CHECK(on[1].guidLow == 4);
    CHECK(on[2].guidLow == 5);
    CHECK(on[3].guidLow == 2);
    CHECK(on[4].guidLow == 1);

    std::vector<DueTurn> off = make();
    std::vector<DueTurn> plain = make();
    OrderDueTurns(off, now, false);
    OrderDueTurns(plain, now);
    for (std::size_t i = 0; i < off.size(); ++i)
        CHECK(off[i].guidLow == plain[i].guidLow);
    CHECK(off[1].guidLow == 4 && off[2].guidLow == 1); // the idle late bot goes before the run bots when off
}

static void TestArrivalMakesDueAtOnce()
{
    // Only the walk-to-WORK edge wakes the bot: failed moves (still en
    // route), drops (nulled to NONE), expiry without work, cooldowns and
    // re-picks never do, so an unreachable target cannot tighten its loop.
    CHECK(TravelArrivalMakesDueAtOnce(true, true));
    CHECK(!TravelArrivalMakesDueAtOnce(true, false));
    CHECK(!TravelArrivalMakesDueAtOnce(false, true));
    CHECK(!TravelArrivalMakesDueAtOnce(false, false));
}

static void TestCompletionMakesDueAtOnce()
{
    // Only WORK-to-EXPIRED on the same target wakes the bot: a drop (NONE),
    // a cooldown, a failure or a re-pick never expires, so none wakes it.
    CHECK(TravelCompletionMakesDueAtOnce(true, true));
    CHECK(!TravelCompletionMakesDueAtOnce(true, false));
    CHECK(!TravelCompletionMakesDueAtOnce(false, true));
    CHECK(!TravelCompletionMakesDueAtOnce(false, false));
}


// A pool the way BotManager drives it: each tick collect the due bots, order
// them, serve as many as the budget allows, and set each served bot's next due
// from its AI delay. Every turn costs one budget unit.
struct SimBot
{
    uint32_t guidLow;
    TurnSituation situation;
    uint32_t aiDelayMs;
    uint32_t dueMs = 0;
    uint32_t lastTurnMs = 0;
    uint32_t turns = 0;
    uint32_t maxGapMs = 0;
    uint64_t gapSumMs = 0;
    bool nearPlayer = false;
};

static void Simulate(std::vector<SimBot>& bots, uint32_t turnsPerTick, uint32_t tickMs, uint32_t ticks)
{
    uint32_t now = 1000;
    for (SimBot& b : bots)
        b.dueMs = b.lastTurnMs = now;
    std::map<uint32_t, SimBot*> byGuid;
    for (SimBot& b : bots)
        byGuid[b.guidLow] = &b;

    for (uint32_t t = 0; t < ticks; ++t, now += tickMs)
    {
        std::vector<DueTurn> due;
        for (SimBot const& b : bots)
            if (TurnIsDue(now, b.dueMs))
                due.push_back({b.guidLow, b.dueMs, b.situation});
        OrderDueTurns(due, now);
        uint32_t served = 0;
        for (DueTurn const& d : due)
        {
            if (served++ == turnsPerTick)
                break;
            SimBot& b = *byGuid[d.guidLow];
            uint32_t const gap = now - b.lastTurnMs;
            if (b.turns)
            {
                b.maxGapMs = std::max(b.maxGapMs, gap);
                b.gapSumMs += gap;
            }
            ++b.turns;
            b.lastTurnMs = now;
            b.dueMs = TurnNextDueMs(now, b.aiDelayMs, b.situation);
        }
    }
}

static void TestOverloadedNearPoolStarvesNobody()
{
    // Near bots first under overload, distant bots still turn: 20 near
    // walkers (1 s) against 170 distant ones, room for 10 per 50 ms tick.
    // First sweep serves every near bot before any distant one; after that
    // the distant backlog climbs the order, so nobody starves.
    std::vector<SimBot> bots;
    for (uint32_t i = 0; i < 20; ++i)
    {
        bots.push_back({i + 1, TurnSituation::Normal, 1000});
        bots.back().nearPlayer = true;
    }
    for (uint32_t i = 0; i < 170; ++i)
        bots.push_back({i + 1000, TurnSituation::Normal, 1000});
    uint32_t now = 1000;
    std::map<uint32_t, SimBot*> byGuid;
    for (SimBot& b : bots)
    {
        b.dueMs = b.lastTurnMs = now;
        byGuid[b.guidLow] = &b;
    }
    for (uint32_t t = 0; t < 2000; ++t, now += 50)
    {
        std::vector<DueTurn> due;
        for (SimBot const& b : bots)
            if (TurnIsDue(now, b.dueMs))
                due.push_back({b.guidLow, b.dueMs, b.situation, b.nearPlayer});
        OrderDueTurns(due, now);
        if (t == 0)
        {
            for (uint32_t s = 0; s < 10; ++s)
                CHECK(byGuid[due[s].guidLow]->nearPlayer);
            for (uint32_t s = 10; s < 20; ++s)
                CHECK(byGuid[due[s].guidLow]->nearPlayer);
        }
        uint32_t served = 0;
        for (DueTurn const& d : due)
        {
            if (served++ == 10)
                break;
            SimBot& b = *byGuid[d.guidLow];
            uint32_t const gap = now - b.lastTurnMs;
            if (b.turns)
            {
                b.maxGapMs = std::max(b.maxGapMs, gap);
                b.gapSumMs += gap;
            }
            ++b.turns;
            b.lastTurnMs = now;
            b.dueMs = TurnNextDueMs(now, b.aiDelayMs, b.situation);
        }
    }
    for (SimBot const& b : bots)
        CHECK(b.turns > 10);
    std::printf("  near-first overload: every near bot served in the first two sweeps, nobody starved\n");
}

static void TestUnderloadedPoolRunsOnTime()
{
    // 10 fighting bots (AI asks every 100 ms) and 40 walking ones (1 s):
    // 100 + 40 = 140 turns/s against 20 per 50 ms tick = 400/s of room.
    std::vector<SimBot> bots;
    for (uint32_t i = 0; i < 10; ++i)
        bots.push_back({i + 1, TurnSituation::Combat, 100});
    for (uint32_t i = 0; i < 40; ++i)
        bots.push_back({i + 100, TurnSituation::Normal, 1000});
    Simulate(bots, 20, 50, 400);
    for (SimBot const& b : bots)
    {
        // Served at the AI's own delay, rounded up to the next tick.
        CHECK(b.maxGapMs <= b.aiDelayMs + 50);
        CHECK(b.turns > 0);
    }
}

static void TestOverloadedPoolStarvesNobody()
{
    // 20 fighting bots (100 ms), 10 dead (1 s) and 170 walking (1 s):
    // 200 + 10 + 170 = 380 turns/s wanted, room for 10 per 50 ms tick = 200/s.
    std::vector<SimBot> bots;
    for (uint32_t i = 0; i < 20; ++i)
        bots.push_back({i + 1, TurnSituation::Combat, 100});
    for (uint32_t i = 0; i < 10; ++i)
        bots.push_back({i + 100, TurnSituation::Dead, 1000});
    for (uint32_t i = 0; i < 170; ++i)
        bots.push_back({i + 1000, TurnSituation::Normal, 1000});
    Simulate(bots, 10, 50, 2000);

    uint32_t combatMax = 0, deadMax = 0, normalMax = 0;
    uint64_t combatSum = 0, combatTurns = 0, normalSum = 0, normalTurns = 0;
    for (SimBot const& b : bots)
    {
        CHECK(b.turns > 10); // nobody starves
        if (b.situation == TurnSituation::Combat)
        {
            combatMax = std::max(combatMax, b.maxGapMs);
            combatSum += b.gapSumMs;
            combatTurns += b.turns - 1;
        }
        else if (b.situation == TurnSituation::Dead)
            deadMax = std::max(deadMax, b.maxGapMs);
        else
        {
            normalMax = std::max(normalMax, b.maxGapMs);
            normalSum += b.gapSumMs;
            normalTurns += b.turns - 1;
        }
    }
    uint64_t const combatMean = combatSum / combatTurns;
    uint64_t const normalMean = normalSum / normalTurns;
    std::printf("  overload: combat mean %llu ms max %u, dead max %u, normal mean %llu ms max %u\n",
        static_cast<unsigned long long>(combatMean), combatMax, deadMax,
        static_cast<unsigned long long>(normalMean), normalMax);
    // Fights stay far ahead of walking, and every wait stays bounded.
    CHECK(combatMean * 3 < normalMean);
    CHECK(combatMax < 1000);
    CHECK(deadMax < normalMax);
    CHECK(normalMax < 5000);
}

// R108: a walking run lead slept 10 s (Passive). PoolRunBotsAwake keeps a run-bound bot at the Normal cap; a taxi
// flight, a bot not in a run, a non-passive verdict or the switch off are unchanged.
static void TestRunBotsStayAwake()
{
    CHECK(RunBotStaysAwake(TurnSituation::Passive, true, false, true));
    CHECK(!RunBotStaysAwake(TurnSituation::Passive, false, false, true)); // switch off
    CHECK(!RunBotStaysAwake(TurnSituation::Passive, true, true, true));   // on a taxi: sleeps
    CHECK(!RunBotStaysAwake(TurnSituation::Passive, true, false, false)); // not in a run
    CHECK(!RunBotStaysAwake(TurnSituation::Normal, true, false, true));   // awake already
    CHECK(!RunBotStaysAwake(TurnSituation::Combat, true, false, true));
    TurnFacts facts;
    facts.passive = true;
    CHECK(TurnSituationFrom(facts) == TurnSituation::Passive);
    facts.passive = false; // what the scan reads again with sleep not allowed
    CHECK(TurnSituationFrom(facts) == TurnSituation::Normal);
    CHECK(TurnMaxWaitMs(TurnSituation::Normal) == 3000);
}

int main()
{
    TestRunBotsStayAwake();
    TestRunBotsFirst();
    TestNextDueCapsTheAiDelay();
    TestAiCombatCountsAsCombat();
    TestDueSurvivesClockWrap();
    TestOrderIsRelativeToTolerance();
    TestPassiveSleepsLongerAndWakesOnChange();
    TestNearPlayerRunsFirstWithoutStarving();
    TestArrivalMakesDueAtOnce();
    TestCompletionMakesDueAtOnce();
    TestUnderloadedPoolRunsOnTime();
    TestOverloadedPoolStarvesNobody();
    TestOverloadedNearPoolStarvesNobody();
    return 0;
}
