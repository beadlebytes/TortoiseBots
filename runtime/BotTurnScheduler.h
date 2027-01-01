#pragma once

// Turn scheduling for the random-pool AI pass (BotManager::UpdateBots).
//
// One rule instead of special passes. After each AI turn a bot is due again
// when its own AI asked to think next (reaction delay, GCD, cast time, move
// duration), but never later than its situation allows: in combat 400 ms,
// dead or in a battleground 1 s, anything else 3 s - except a passive bot,
// which may sleep 10 s. Passive means the activity gate ran the bot's last
// turn as a minimal one (PlayerbotAI::AllowActivity said no: nobody to see
// it, nothing forcing it active) and no real player is within wake range.
// Such a bot asks for its passive delay itself; capping it at 3 s only made
// it poll three times as often as it wanted. A bot on a flight path is passive too, whoever is near: the
// core flies it, nothing can reach it, and its engine runs stunned-only
// actions until it lands. Landing makes it due at once when it comes down
// as anything but passive (a bot that lands inactive with nobody near just
// sleeps on). So is an active bot walking or riding a long travel leg with
// no real player in wake range: the core walks the leg (one spline of about
// 150 yd), and a turn while it is being walked finds nothing to do for the
// trip, so the bot asks to be woken when the leg is nearly done instead of
// every 3 s (TravelLegWaitMs). A change of situation
// (pulled into combat, died, started a teleport) makes the bot due at once,
// and so does arriving at the travel target (see TravelArrivalMakesDueAtOnce:
// only the walk-to-work edge counts, never a failed move or a re-pick).
//
// Every tick the due bots run most overdue first relative to tolerance. When
// PoolNearPlayerYd is set (off by default), those within that distance of a
// real player on the same map and instance run first as a group; the rest
// keep the same order and run after, never dropped. A bot left over keeps getting later and so climbs the order.
// Under load every bot is equally late relative to its tolerance: a fight
// never waits behind a questing walk, and no bot is skipped for good.
//
// Pure decision logic, no AI or core types: tested on its own in
// tools/test_bot_turn_scheduler.cpp. World-thread only, like BotManager.

#include <algorithm>
#include <cstdint>
#include <vector>

namespace TortoiseBots
{

// Most urgent last, so a larger value never waits longer.
enum class TurnSituation : uint8_t
{
    Passive,
    Normal,
    Battleground,
    Dead,
    Combat,
    Teleport,
};

// What the scan reads about a pool bot. Combat is the core's flag OR the AI's
// own combat engine (mod-playerbots GetReactDelay counts both): a bot closing
// on or pulling a target is fighting before the core says so, and the AI may
// keep fighting a moment after the core drops the flag.
struct TurnFacts
{
    bool teleporting = false;
    bool alive = true;
    bool coreCombat = false;
    bool aiCombat = false;
    bool battleground = false;
    // The bot's last turn ran minimal (activity gate) and no real player is
    // within wake range. Set by the caller only when passive sleep is on.
    bool passive = false;
    // On a taxi flight. Set by the caller only when passive sleep is on.
    bool flying = false;
    // Sleeping through a travel leg (TravelLegWaitMs granted more than the
    // normal move wait) with no real player within wake range.
    bool cruising = false;
};

// Most urgent fact wins: teleport, then dead, then combat, then battleground.
// Passive is the least urgent: any of the above overrides it.
inline TurnSituation TurnSituationFrom(TurnFacts const& facts)
{
    if (facts.teleporting)
        return TurnSituation::Teleport;
    if (!facts.alive)
        return TurnSituation::Dead;
    if (facts.coreCombat || facts.aiCombat)
        return TurnSituation::Combat;
    if (facts.battleground)
        return TurnSituation::Battleground;
    if (facts.passive || facts.flying || facts.cruising)
        return TurnSituation::Passive;
    return TurnSituation::Normal;
}

// The longest a bot in this situation may go without a turn.
inline uint32_t TurnMaxWaitMs(TurnSituation situation)
{
    switch (situation)
    {
        case TurnSituation::Teleport:     return 100;  // ack the transfer promptly
        case TurnSituation::Combat:       return 400;  // reactions run between GCDs and casts
        case TurnSituation::Dead:         return 1000; // release, corpse run, revive steps
        case TurnSituation::Battleground: return 1000; // objectives and flags move fast
        case TurnSituation::Passive:      return 10000; // the AI's own passive delay
        case TurnSituation::Normal:       break;
    }
    return 3000;
}

// How long a bot may wait after dispatching a travel leg that takes legMs to
// walk. Normally the move wait cap (MaxWaitForMove, 3 s): the bot looks
// around while it walks. A pool bot allowed to sleep (no real player within
// wake range, not fighting) waits for the leg itself, up to the passive cap,
// so a mounted 150 yd leg costs one turn instead of four.
inline uint32_t TravelLegWaitMs(uint32_t legMs, uint32_t moveWaitCapMs, bool sleepAllowed)
{
    uint32_t const cap = sleepAllowed
        ? std::max(moveWaitCapMs, TurnMaxWaitMs(TurnSituation::Passive))
        : moveWaitCapMs;
    return std::min(legMs, cap);
}

// AiPlayerbot.PoolRunBotsAwake (default 0). R108: run leads walking in a dungeon waited 10-12 s between turns (104
// late-turn holds in 20 min at Deadmines steps 125-138; "AI turn is 2015 ms late (last ran 12015 ms ago)"). In an
// instance the activity gate counts a bot as always active only while it has no walk path (enableMinimalMove), so a
// walking lead falls to a scaled type, its turn runs minimal, and with no real player in wake range the scan made
// it Passive: the 10 s cap. With the switch on, a bot bound to an active run (`heldByRun`) is never Passive for idling
// or a travel leg; it keeps the Normal cap (3 s). A taxi flight still sleeps (`flying`). Asked only for a Passive
// verdict, so the run lookup is one per would-be sleeper.
inline bool RunBotStaysAwake(TurnSituation situation, bool switchOn, bool flying, bool heldByRun)
{
    return switchOn && situation == TurnSituation::Passive && !flying && heldByRun;
}

// A change of situation makes a bot due at once, so a fight, a death or a
// real player walking up never waits out the old cap. Going passive is the
// one change that does not: it is a reason to wait longer, and the bot's
// due time already set stays in force.
inline bool TurnSituationChangeMakesDue(TurnSituation before, TurnSituation now)
{
    return before != now && now != TurnSituation::Passive;
}

// Wrap-safe: the world clock wraps after ~49 days of uptime.
inline bool TurnIsDue(uint32_t nowMs, uint32_t dueMs)
{
    return static_cast<int32_t>(nowMs - dueMs) >= 0;
}

// When a bot is due after a turn: the delay its AI asked for, capped by the
// situation. An arrival (TravelArrivalMakesDueAtOnce) passes 0 here, so the
// bot is due on the next tick.
inline uint32_t TurnNextDueMs(uint32_t nowMs, uint32_t aiDelayMs, TurnSituation situation)
{
    return nowMs + std::min(aiDelayMs, TurnMaxWaitMs(situation));
}

// A bot that just finished its walk is due at once, like a situation change,
// so a bot next to a player acts on arrival instead of waiting out its
// normal cap. wasEnRoute is whether the travel target was still on the way
// (READY or TRAVEL) before the turn, nowWorking whether it is being worked
// (WORK) after it. Only that edge counts: a failed move, drop, expiry,
// cooldown or re-pick never lands on WORK, so an unreachable target cannot
// re-pick itself in a tight loop.
inline bool TravelArrivalMakesDueAtOnce(bool wasEnRoute, bool nowWorking)
{
    return wasEnRoute && nowWorking;
}

// A bot that just finished its task is due at once too: the quest errand is
// done (its target expired) so the next tick picks the next one instead of
// waiting out the normal cap. wasWorking is whether the travel target was
// being worked (WORK) before the turn, nowExpired whether it expired after
// it. EXPIRED only: a drop nulls to NONE with the purpose parked, a cooldown
// waits, a MoveTo failure leaves the trip TRAVEL-side, an Unstuck reset or
// re-pick never expires - so none of them wakes the bot early.
inline bool TravelCompletionMakesDueAtOnce(bool wasWorking, bool nowExpired)
{
    return wasWorking && nowExpired;
}

struct DueTurn
{
    uint32_t guidLow;
    uint32_t dueMs;
    TurnSituation situation;
    // Within sight of a real player this pass (BotManager's per-pass cache):
    // served ahead of the rest when the budget cuts the pass.
    bool nearPlayer = false;
    // BOTPERF only, never read by the ordering: near a real player by the
    // telemetry radius, which is measured even when PoolNearPlayerYd is off.
    bool nearForStats = false;
    // BOTINST only, never read by the ordering: the dungeon copy the bot is in
    // (map id << 32 | instance id), 0 = not in one or the profile is off.
    uint64_t instanceKey = 0;
    // AiPlayerbot.PoolRunBotsFirst: bound to an active dungeon run (running or
    // paused) this pass. Served right after the near-player bots.
    bool runBound = false;
    // AiPlayerbot.ParallelInstanceTurns (T4.0, T4ParallelAudit.h): the batch of an eligible dungeon turn (map id << 32 |
    // instance id), 0 = not eligible or the switch off. Never read by the ordering.
    uint64_t t4Key = 0;
    // AiPlayerbot.ParallelWorldTurns (T5-W W1, T5Audit.h): a world turn's tier (T5::Tier: 0 not a world turn or off,
    // 1 P1, 2 P2, 3 P3) and its batch (T5::PackKey; 0 for P3). Never read by the ordering.
    uint8_t t5Tier = 0;
    uint64_t t5Key = 0;
    // AiPlayerbot.BotPerfWorld (T5.0, WorldTurnPerf.h): a world bot's (continent, MTCells band) key, 0 = not on a
    // world map or the line off. BOTPERF only, never read by the ordering.
    uint32_t worldKey = 0;
    uint32_t worldInstance = 0; // ... and its Map object's instance id (the core's continent part)
    // AiPlayerbot.BotPerfNear (M-near, NearPerf.h): the real player (guid low) the bot is near, in its zone; 0 = none
    // or off. MNEAR only, never read by the ordering.
    uint32_t mnearPlayer = 0;
    // LOD (Cadence::Band) this pass, for BOTPERF's per-band turn time; 3 = unknown. Never read by the ordering.
    uint8_t lodBand = 3;
    bool lodRun = false; // held by a dungeon run (RunReleaseHold::HeldByRun), out of combat: its turn time is counted on its own
};

// PoolRunBotsFirst's starvation guard: a bot not in a run that has waited this
// long joins the run bots' class, so a run-heavy pass never starves the rest.
constexpr uint32_t kRunFirstStarveMs = 5000;

// The run-first class of a due turn: bound to a run, or starved past the guard.
inline bool RunFirstClass(DueTurn const& turn, uint32_t nowMs)
{
    return turn.runBound || static_cast<uint32_t>(nowMs - turn.dueMs) >= kRunFirstStarveMs;
}

// Order due turns with player-visible bots first, then most overdue relative
// to tolerance: (now - due) / maxWait, compared by cross-multiplication so no
// floats. Ties go to the more urgent situation, then the lower guid
// (deterministic). Distant bots keep today's order inside their group.
// runFirst (AiPlayerbot.PoolRunBotsFirst): after the near-player bots, the
// run-first class (RunFirstClass) goes before the rest; ordering only, no bot
// gets a longer turn. Off: today's order exactly.
inline void OrderDueTurns(std::vector<DueTurn>& due, uint32_t nowMs, bool runFirst = false)
{
    std::sort(due.begin(), due.end(), [nowMs, runFirst](DueTurn const& a, DueTurn const& b)
    {
        if (a.nearPlayer != b.nearPlayer)
            return a.nearPlayer > b.nearPlayer;
        if (runFirst)
        {
            bool const runA = RunFirstClass(a, nowMs);
            bool const runB = RunFirstClass(b, nowMs);
            if (runA != runB)
                return runA;
        }
        uint64_t const lateA = static_cast<uint32_t>(nowMs - a.dueMs);
        uint64_t const lateB = static_cast<uint32_t>(nowMs - b.dueMs);
        uint64_t const scoreA = lateA * TurnMaxWaitMs(b.situation);
        uint64_t const scoreB = lateB * TurnMaxWaitMs(a.situation);
        if (scoreA != scoreB)
            return scoreA > scoreB;
        if (a.situation != b.situation)
            return a.situation > b.situation;
        return a.guidLow < b.guidLow;
    });
}

} // namespace TortoiseBots
