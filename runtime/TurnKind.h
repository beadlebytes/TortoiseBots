#pragma once
// Capacity rank 7's measure (planner, 2026-12-18; on the BOTPERF host switch): what the pool's turns are spent on, so
// the turn cadence for bots with nothing to do can be sized before any behaviour changes. Each due turn is classed at
// the pass's scan; "BOTPERF kinds" (every ~30 s, after BOTPERF) gives the served turns by kind and the idle share.
#include <cstdint>
#include <string>

namespace TortoiseBots {
namespace TurnKinds {

enum Kind : uint8_t
{
    Combat,  // TurnSituation::Combat
    Passive, // TurnSituation::Passive (the passive sleep's minimal turns)
    Run,     // held by a dungeon run (RunReleaseHold::HeldByRun), out of combat
    Travel,  // moving or on a taxi, out of combat, no run
    Ordered, // a master (a player's companion), standing, out of combat
    Idle,    // none of those: alive, in the world, standing, no run, no master: nothing to do
    Other,   // dead, teleporting, a battleground, not in the world
    Count
};

struct Facts
{
    bool combat = false, passive = false, other = false; // from the turn's situation
    bool heldByRun = false, moving = false, taxi = false, hasMaster = false;
};

inline Kind KindOf(Facts const& f)
{
    if (f.combat)
        return Combat;
    if (f.other)
        return Other;
    if (f.passive)
        return Passive;
    if (f.heldByRun)
        return Run;
    if (f.moving || f.taxi)
        return Travel;
    if (f.hasMaster)
        return Ordered;
    return Idle;
}

inline char const* KindName(Kind kind)
{
    static char const* const names[Count] = { "combat", "passive", "run", "travel", "ordered", "idle", "other" };
    return kind < Count ? names[kind] : "?";
}

struct Window
{
    uint32_t turns[Count] = {};
    uint32_t unclassed = 0;   // served turns with no class (a bot scanned before the switch, none expected)
    uint32_t parkHolds = 0;   // bot-passes a park held (no turn)

    void Add(Kind kind) { ++turns[kind < Count ? kind : Other]; }
    void Reset() { *this = Window(); }

    // "BOTPERF kinds turns= idlePct= combat= passive= run= travel= ordered= idle= other= unclassed= parkedBots= parkHolds="
    std::string Line(uint32_t parkedBots) const
    {
        uint32_t total = unclassed;
        for (int i = 0; i < Count; ++i)
            total += turns[i];
        std::string line = "BOTPERF kinds turns=" + std::to_string(total) + " idlePct=" +
            std::to_string(total ? turns[Idle] * 100 / total : 0u);
        for (int i = 0; i < Count; ++i)
            line += std::string(" ") + KindName(static_cast<Kind>(i)) + "=" + std::to_string(turns[i]);
        line += " unclassed=" + std::to_string(unclassed) + " parkedBots=" + std::to_string(parkedBots) +
            " parkHolds=" + std::to_string(parkHolds);
        return line;
    }
};

} // namespace TurnKinds
} // namespace TortoiseBots
