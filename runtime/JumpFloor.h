#pragma once

// Counters of the jump landing diagnosis (policy/movement/JumpFloorPolicy.h). Bot turns add to them, on any thread; the
// world thread prints and clears them once a minute (BotManager::UpdateBots).

#include <atomic>
#include <cstdint>

namespace TortoiseBots::JumpFloor
{
    struct Counters
    {
        std::atomic<std::uint32_t> landings{0};  // every jump, knockback and teleport fall that ended
        std::atomic<std::uint32_t> noPolygon{0}; // of those, no walkable polygon within 2 yd of the landing point
        std::atomic<std::uint32_t> noTile{0};    // of those, no navmesh tile there: not known
    };

    inline Counters& Count()
    {
        static Counters counters; // atomics only
        return counters;
    }
}
