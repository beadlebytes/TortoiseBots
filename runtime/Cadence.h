#pragma once
// R-cad (roadmap "## R-cad", Jeff's reaction-time idea): how often a bot thinks.
// C-0, the measure: each wake-up that cuts a bot's wait (ResetAIInternalUpdateDelay) by reason, and the average
// next-think delay a turn leaves, per cadence bucket (TurnKinds::State c/r/i/b/o). On the BOTPERF host line:
// "wake=combat:n,groupfight:n,rest:n,damage:n,aggro:n,targetdied:n,command:n delayAvg c/r/i/b/o=<ms>/<ms>/...".
// The new wake-ups (damage, aggro, targetdied, command) are counted whenever they happen to a waiting bot; they
// only cut the wait with the bot's cadence tuning on (any C-1 field nonzero), so the defaults change nothing.
// C-1, the tier table: RunTuning cadCombatMs, cadRunMs, cadTravelMs, cadIdleMs (0: today's rule) and cadJitterPct.
// A nonzero value is the floor of the next-think delay in that state, plus a random 0..jitter% of it.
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
    WakeCount
};

inline char const* WakeName(Wake w)
{
    static char const* const names[WakeCount] = {
        "combat", "groupfight", "rest", "damage", "aggro", "targetdied", "command" };
    return w < WakeCount ? names[w] : "?";
}

// The tier table, from the bot's RunTuning.
struct Tiers
{
    uint32_t combatMs = 0, runMs = 0, travelMs = 0, idleMs = 0, jitterPct = 0;
    bool On() const { return combatMs || runMs || travelMs || idleMs; }
};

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

inline void NoteDelay(TurnKinds::Kind kind, uint32_t delayMs)
{
    TurnKinds::State const s = TurnKinds::StateOf(kind);
    TheStats().delayMsSum[s].fetch_add(delayMs, std::memory_order_relaxed);
    TheStats().delayTurns[s].fetch_add(1, std::memory_order_relaxed);
}

// "wake=combat:n,... delayAvg c/r/i/b/o=a/b/c/d/e"; resets the window.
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
    return line;
}

} // namespace Cadence
} // namespace TortoiseBots
