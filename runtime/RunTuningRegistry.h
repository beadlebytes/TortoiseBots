#pragma once

// RunTuningRegistry: each bot's run tuning (runtime/RunTuning.h) for the bot-level fields (the B fields: seal balance,
// judgement and blessing owners, AvoidAoe, DpsTargetValue, the fight-start hold), read by the bot's own AI.
//
// A bot is in the map while its party runs a genome (`.bot run ... start <plan> tune=<id>`); every other bot is not, and
// reads the global config as before (ai/playerbot/RunTuningConfig.h RunTuningFor). The map is copy-on-write: the run
// leader builds a whole new one on the world thread (Commander.cpp SyncRunTuningRegistry, at a genome run's start and
// whenever the set of bots changes) and swaps it in with std::atomic_store; a reader takes it with std::atomic_load and
// keeps its own reference, so a swap never frees a map a think thread still reads. No locks on the read path; with no
// genome run on the server the read is one relaxed atomic load (the count) and nothing else.
// Pure (no core): tools/test_run_tuning.cpp.

#include "RunTuning.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <unordered_map>

namespace TortoiseBots
{
namespace RunTuningRegistry
{

using Map = std::unordered_map<std::uint64_t, std::shared_ptr<const RunTuning>>;

inline std::shared_ptr<const Map>& Current()
{
    static std::shared_ptr<const Map> map;
    return map;
}

inline std::atomic<std::size_t>& Count()
{
    static std::atomic<std::size_t> count{0};
    return count;
}

// The map now (never null).
inline std::shared_ptr<const Map> Snapshot()
{
    if (Count().load(std::memory_order_acquire) == 0)
        return std::make_shared<const Map>();
    std::shared_ptr<const Map> map = std::atomic_load(&Current());
    return map ? map : std::make_shared<const Map>();
}

// World thread only: `next` becomes the map (an empty one unbinds every bot).
inline void Replace(std::shared_ptr<const Map> next)
{
    std::size_t const count = next ? next->size() : 0;
    std::atomic_store(&Current(), std::move(next));
    Count().store(count, std::memory_order_release);
}

// The tuning of the genome run `botRaw` is bound to, or null when it is not bound to one. Any thread.
inline std::shared_ptr<const RunTuning> Find(std::uint64_t botRaw)
{
    if (Count().load(std::memory_order_acquire) == 0)
        return nullptr;
    std::shared_ptr<const Map> const map = std::atomic_load(&Current());
    if (!map)
        return nullptr;
    auto const it = map->find(botRaw);
    return it == map->end() ? nullptr : it->second;
}

// The tuning for `botRaw`: its run's while bound, else `global` (the config's, RunTuningFor). Any thread.
inline RunTuning For(std::uint64_t botRaw, const RunTuning& global)
{
    std::shared_ptr<const RunTuning> const bound = Find(botRaw);
    return bound ? *bound : global;
}

// Two maps bind the same bots to the same tunings (pointer equality: one run's bots share its tuning object).
inline bool Same(const Map& a, const Map& b)
{
    if (a.size() != b.size())
        return false;
    for (auto const& entry : a)
    {
        auto const it = b.find(entry.first);
        if (it == b.end() || it->second != entry.second)
            return false;
    }
    return true;
}

} // namespace RunTuningRegistry
} // namespace TortoiseBots
