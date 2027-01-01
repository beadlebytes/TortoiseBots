#pragma once
// AiPlayerbot.ShortWalkGuardsFirst (default 0, live on .reload config): a bot that found no trip looks at up to four random
// places for a short walk (WanderOnEmptyPick). 0: the path to the place first, then whether guards close it. 1: the guards
// first, a look in a list instead of a path search, so no path is planned to a place the bot may not stand at.
// Both tests only say no, and the place is drawn before them, so the same place is taken either way. One exception: a path
// search also loads the navmesh squares around it. Without it, a later place in a square not loaded yet finds no ground.
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>

namespace TortoiseBots {
namespace ShortWalk {

inline std::atomic<uint32_t>& GuardsFirst()
{
    static std::atomic<uint32_t> on{0};
    return on;
}

// May the bot walk there? guardsClose() and hasPath() are asked only as far as needed.
template <class GuardsClose, class HasPath>
bool Allowed(bool guardsFirst, GuardsClose&& guardsClose, HasPath&& hasPath)
{
    return guardsFirst ? !guardsClose() && hasPath() : hasPath() && !guardsClose();
}

// Since the last "BOTPERF shortWalk" line, all bots.
struct Counts
{
    std::atomic<uint64_t> places{0};  // places asked about: on the walking map and dry
    std::atomic<uint64_t> paths{0};   // of those, paths planned
    std::atomic<uint64_t> pathUs{0};
    std::atomic<uint64_t> guarded{0}; // places guards close. With 0 only those that had a path
    std::atomic<uint64_t> walks{0};   // walks that began
};

inline Counts& TheCounts()
{
    static Counts counts;
    return counts;
}

// The line's text, and the counts start again.
inline std::string TakeWindow()
{
    Counts& counts = TheCounts();
    char line[224];
    std::snprintf(line, sizeof(line), "BOTPERF shortWalk guardsFirst=%u places=%llu paths=%llu pathUs=%llu guarded=%llu "
        "walks=%llu",
        GuardsFirst().load(std::memory_order_relaxed),
        static_cast<unsigned long long>(counts.places.exchange(0, std::memory_order_relaxed)),
        static_cast<unsigned long long>(counts.paths.exchange(0, std::memory_order_relaxed)),
        static_cast<unsigned long long>(counts.pathUs.exchange(0, std::memory_order_relaxed)),
        static_cast<unsigned long long>(counts.guarded.exchange(0, std::memory_order_relaxed)),
        static_cast<unsigned long long>(counts.walks.exchange(0, std::memory_order_relaxed)));
    return line;
}

} // namespace ShortWalk
} // namespace TortoiseBots
