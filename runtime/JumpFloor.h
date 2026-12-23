#pragma once

// The switch and the counters of the jump landing rule (policy/movement/JumpFloorPolicy.h). Bot turns read and add, on any
// thread; the world thread sets the switch and prints and clears the counters once a minute (BotManager::UpdateBots).

#include <atomic>
#include <cstdint>

namespace TortoiseBots::JumpFloor
{
    struct Counters
    {
        std::atomic<std::uint32_t> landings{0};  // every jump, knockback and teleport fall that ended
        std::atomic<std::uint32_t> noPolygon{0}; // of those, no walkable polygon within 2 yd of the landing point
        std::atomic<std::uint32_t> noTile{0};    // of those, no navmesh tile there: not known
        std::atomic<std::uint32_t> toFloor{0};   // guard: landings moved to the floor under the end of the arc
        std::atomic<std::uint32_t> back{0};      // guard: bots put back where the jump began
        std::atomic<std::uint32_t> notStarted{0}; // guard: jumps that did not start
    };

    inline Counters& Count()
    {
        static Counters counters; // atomics only
        return counters;
    }

    // AiPlayerbot.JumpFloorGuard
    inline std::atomic<bool>& Guard()
    {
        static std::atomic<bool> guard{false}; // atomic only
        return guard;
    }
}
