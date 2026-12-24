#pragma once
// R-cad (roadmap "## R-cad", Jeff's reaction-time idea): how often a bot thinks.
// C-0, the measure: each wake-up that cuts a bot's wait (ResetAIInternalUpdateDelay) by reason, and the average
// next-think delay a turn leaves, per cadence bucket (TurnKinds::State c/r/i/b/o). On the BOTPERF host line:
// "wake=combat:n,groupfight:n,rest:n,damage:n,aggro:n,targetdied:n,command:n delayAvg c/r/i/b/o=<ms>/<ms>/...".
// The new wake-ups (damage, aggro, targetdied, command) are counted whenever they happen to a waiting bot; they
// only cut the wait with the bot's cadence tuning on (any C-1 field nonzero), so the defaults change nothing.
// C-1, the tier table: RunTuning cadCombatMs, cadRunMs, cadTravelMs, cadIdleMs (0: today's rule) and cadJitterPct.
// A nonzero value is the floor of the next-think delay in that state, plus a random 0..jitter% of it.
// LOD (planner 2026-12-19, T5 "World north star"): a distance band per pool bot from the nearest real player, set by
// BotManager's pool pass: near (<= the near radius, or any real player in its dungeon copy), mid (<= kMidYd), far.
// cadMidMs / cadFarMs raise the floor of a mid / far bot's travel and idle turns; combat, dungeon runs (Run: training
// groups run with no real player on their map, wow), companions (Ordered) and Other keep their rule. 0 = today. A bot going from mid/far to near is woken (wake "near").
// The conf's tiers are live: read again on `.reload config` (RunTuningConfig.h ReloadCadenceConf), kept here in atomics.
// The wake wait: from the scheduler's scan that first sees a pool bot attacked, called (command, invite, trade, summon)
// or approached (near, with its tiers on) to the turn that answers it. BOTPERF host line, always printed:
// "wakeWait n/avg/max/busy=<turns that thought>/<ms>/<ms>/<wakes ended by a cast, a reaction or a `wait` order>".
// Plain C++ (tools/test_cadence.cpp).

#include "TurnKind.h"

#include <atomic>
#include <cstdint>
#include <string>

namespace TortoiseBots {
namespace Cadence {

enum Wake : uint8_t
{
    WakeCombat,     // combat starts or ends, or an inactive bot in combat is let act (PlayerbotAI::UpdateAI)
    WakeGroupFight, // a resting bot's group starts fighting (#133)
    WakeRest,       // a seated bot stands: its master walks off, or its meal is done
    WakeDamage,     // C-1: the bot lost health while waiting
    WakeAggro,      // C-1: a new attacker on the bot
    WakeTargetDied, // C-1: the bot's target died
    WakeCommand,    // C-1: a queued chat command (group or owner)
    WakeNear,       // LOD: a real player came within the near radius
    WakeCount
};

inline char const* WakeName(Wake w)
{
    static char const* const names[WakeCount] = {
        "combat", "groupfight", "rest", "damage", "aggro", "targetdied", "command", "near" };
    return w < WakeCount ? names[w] : "?";
}

// The tier table, from the bot's RunTuning.
struct Tiers
{
    uint32_t combatMs = 0, runMs = 0, travelMs = 0, idleMs = 0, jitterPct = 0;
    uint32_t midMs = 0, farMs = 0; // LOD
    bool On() const { return combatMs || runMs || travelMs || idleMs || midMs || farMs; }
};

// The conf's tiers. Written by the world thread (load, `.reload config`), read by any bot turn. A turn that reads during
// a reload may mix old and new values; the bot reads them again within 5 s (PlayerbotAI::CadenceEvents).
struct LiveTiers
{
    std::atomic<uint32_t> combatMs, runMs, travelMs, idleMs, jitterPct, midMs, farMs; // static storage: zero
};

inline LiveTiers& TheLiveTiers()
{
    static LiveTiers live;  // T4: locked (atomics only)
    return live;
}

// True when a value changed.
inline bool SetLive(Tiers const& t)
{
    LiveTiers& live = TheLiveTiers();
    bool changed = live.combatMs.exchange(t.combatMs, std::memory_order_relaxed) != t.combatMs;
    changed |= live.runMs.exchange(t.runMs, std::memory_order_relaxed) != t.runMs;
    changed |= live.travelMs.exchange(t.travelMs, std::memory_order_relaxed) != t.travelMs;
    changed |= live.idleMs.exchange(t.idleMs, std::memory_order_relaxed) != t.idleMs;
    changed |= live.jitterPct.exchange(t.jitterPct, std::memory_order_relaxed) != t.jitterPct;
    changed |= live.midMs.exchange(t.midMs, std::memory_order_relaxed) != t.midMs;
    changed |= live.farMs.exchange(t.farMs, std::memory_order_relaxed) != t.farMs;
    return changed;
}

inline Tiers Live()
{
    LiveTiers const& live = TheLiveTiers();
    Tiers t;
    t.combatMs = live.combatMs.load(std::memory_order_relaxed);
    t.runMs = live.runMs.load(std::memory_order_relaxed);
    t.travelMs = live.travelMs.load(std::memory_order_relaxed);
    t.idleMs = live.idleMs.load(std::memory_order_relaxed);
    t.jitterPct = live.jitterPct.load(std::memory_order_relaxed);
    t.midMs = live.midMs.load(std::memory_order_relaxed);
    t.farMs = live.farMs.load(std::memory_order_relaxed);
    return t;
}

// LOD bands. Unknown: not a pool bot, or not scanned yet: today's rule.
enum Band : uint8_t { BandNear, BandMid, BandFar, BandUnknown };
constexpr float kMidYd = 1000.0f;

inline Band BandOf(bool anyPlayerOnMap, bool inInstanceWithPlayer, float nearestSq, float nearSq)
{
    if (inInstanceWithPlayer)
        return BandNear;
    if (!anyPlayerOnMap)
        return BandFar;
    if (nearestSq <= nearSq)
        return BandNear;
    if (nearestSq <= kMidYd * kMidYd)
        return BandMid;
    return BandFar;
}

// The floor for a turn's state (0: today's rule). Ordered and Other keep today's rule.
inline uint32_t FloorMs(Tiers const& t, TurnKinds::Kind kind)
{
    switch (kind)
    {
        case TurnKinds::Combat: return t.combatMs;
        case TurnKinds::Run: return t.runMs;
        case TurnKinds::Travel: return t.travelMs;
        case TurnKinds::Idle:
        case TurnKinds::Passive: return t.idleMs;
        default: return 0;
    }
}

// The band's name for event rows: near, mid, far; "na" for a bot with no band (not a pool bot, not scanned yet).
inline char const* BandName(Band band)
{
    switch (band)
    {
        case BandNear: return "near";
        case BandMid: return "mid";
        case BandFar: return "far";
        default: return "na";
    }
}

// The floor with the LOD band: a mid / far bot's travel and idle turns at least cadMidMs / cadFarMs. Run keeps cadRunMs
// alone (wow: a far training group's positioning and pulls between fights would be slowed, and its genome scored on it).
inline uint32_t BandFloorMs(Tiers const& t, TurnKinds::Kind kind, Band band)
{
    uint32_t const base = FloorMs(t, kind);
    switch (kind)
    {
        case TurnKinds::Travel:
        case TurnKinds::Idle:
        case TurnKinds::Passive:
            break;
        default:
            return base;
    }
    uint32_t const lod = band == BandMid ? t.midMs : band == BandFar ? t.farMs : 0;
    return lod > base ? lod : base;
}

// The next-think delay with the floor: max(delay, floor + floor * jitter% * roll), roll in [0, 1]. A 0 floor leaves
// the delay as it is.
inline uint32_t Apply(uint32_t delayMs, uint32_t floorMs, uint32_t jitterPct, double roll)
{
    if (!floorMs)
        return delayMs;
    if (roll < 0.0)
        roll = 0.0;
    if (roll > 1.0)
        roll = 1.0;
    uint32_t const target = floorMs + static_cast<uint32_t>(floorMs * (jitterPct / 100.0) * roll);
    return delayMs > target ? delayMs : target;
}

// The window's counts (any thread; relaxed atomics).
struct Stats
{
    std::atomic<uint64_t> wakes[WakeCount]; // static storage: zero
    std::atomic<uint64_t> delayMsSum[TurnKinds::StateCount]; // static storage: zero
    std::atomic<uint64_t> delayTurns[TurnKinds::StateCount]; // static storage: zero
    std::atomic<uint64_t> bandTurns[3]; // LOD: turns by band near/mid/far (pool bots); static storage: zero
};

inline Stats& TheStats()
{
    static Stats stats;  // T4: locked (atomics only)
    return stats;
}

inline void NoteWake(Wake w)
{
    if (w < WakeCount)
        TheStats().wakes[w].fetch_add(1, std::memory_order_relaxed);
}

inline void NoteBand(Band band)
{
    if (band < BandUnknown)
        TheStats().bandTurns[band].fetch_add(1, std::memory_order_relaxed);
}

inline void NoteDelay(TurnKinds::Kind kind, uint32_t delayMs)
{
    TurnKinds::State const s = TurnKinds::StateOf(kind);
    TheStats().delayMsSum[s].fetch_add(delayMs, std::memory_order_relaxed);
    TheStats().delayTurns[s].fetch_add(1, std::memory_order_relaxed);
}

// "wake=combat:n,... delayAvg c/r/i/b/o=a/b/c/d/e lod n/m/f=a/b/c"; resets the window.
inline std::string TakeWindow()
{
    Stats& s = TheStats();
    std::string line = "wake=";
    for (int w = 0; w < WakeCount; ++w)
    {
        if (w)
            line += ",";
        line += std::string(WakeName(static_cast<Wake>(w))) + ":" +
            std::to_string(s.wakes[w].exchange(0, std::memory_order_relaxed));
    }
    line += " delayAvg c/r/i/b/o=";
    for (int st = 0; st < TurnKinds::StateCount; ++st)
    {
        uint64_t const sum = s.delayMsSum[st].exchange(0, std::memory_order_relaxed);
        uint64_t const turns = s.delayTurns[st].exchange(0, std::memory_order_relaxed);
        if (st)
            line += "/";
        line += std::to_string(turns ? sum / turns : 0);
    }
    line += " lod n/m/f=";
    for (int b = 0; b < 3; ++b)
        line += (b ? "/" : "") + std::to_string(s.bandTurns[b].exchange(0, std::memory_order_relaxed));
    return line;
}

// What the bot turn now running on this thread came to, for the wake wait. PlayerbotAI::UpdateAI sets it.
enum TurnOutcome : uint8_t
{
    TurnNone,    // still waiting out its delay (or returned before the think gate)
    TurnBusy,    // a cast, a reaction or a `wait` order holds it: not a cadence wait
    TurnThought  // the engine ran
};

inline TurnOutcome& TheTurn()
{
    thread_local TurnOutcome outcome = TurnNone;
    return outcome;
}

struct WakeWaitStats
{
    std::atomic<uint64_t> answered, msSum, msMax, busy; // static storage: zero
};

inline WakeWaitStats& TheWakeWaits()
{
    static WakeWaitStats stats;  // T4: locked (atomics only)
    return stats;
}

// seenMs is the bot's own stamp (BotEntry::wakeSeenMs), 0 = no wake pending; the first wake keeps it.
inline void StampWake(uint32_t& seenMs, uint32_t nowMs)
{
    if (!seenMs)
        seenMs = nowMs ? nowMs : 1;
}

// After a turn that started at turnStartMs: the pending wake is answered, set aside as busy, or goes on waiting.
inline void AnswerWake(uint32_t& seenMs, uint32_t turnStartMs, TurnOutcome outcome)
{
    if (!seenMs || outcome == TurnNone)
        return;
    WakeWaitStats& s = TheWakeWaits();
    if (outcome == TurnBusy)
        s.busy.fetch_add(1, std::memory_order_relaxed);
    else
    {
        int32_t const diff = static_cast<int32_t>(turnStartMs - seenMs); // right across the timer's wrap
        uint64_t const waitMs = diff > 0 ? static_cast<uint64_t>(diff) : 0;
        s.answered.fetch_add(1, std::memory_order_relaxed);
        s.msSum.fetch_add(waitMs, std::memory_order_relaxed);
        uint64_t top = s.msMax.load(std::memory_order_relaxed);
        while (waitMs > top && !s.msMax.compare_exchange_weak(top, waitMs, std::memory_order_relaxed))
        {
        }
    }
    seenMs = 0;
}

// " wakeWait n/avg/max/busy=a/b/c/d" (all 0 when no wake was answered); resets the window.
inline std::string TakeWakeWait()
{
    WakeWaitStats& s = TheWakeWaits();
    uint64_t const n = s.answered.exchange(0, std::memory_order_relaxed);
    uint64_t const sum = s.msSum.exchange(0, std::memory_order_relaxed);
    uint64_t const top = s.msMax.exchange(0, std::memory_order_relaxed);
    uint64_t const busy = s.busy.exchange(0, std::memory_order_relaxed);
    return " wakeWait n/avg/max/busy=" + std::to_string(n) + "/" + std::to_string(n ? sum / n : 0) + "/" +
        std::to_string(top) + "/" + std::to_string(busy);
}

} // namespace Cadence
} // namespace TortoiseBots
