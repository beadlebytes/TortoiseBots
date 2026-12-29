#pragma once

// AiPlayerbot.KeepPartOverNoPath: which of a path step's two answers counts (WorldPosition::getPathStepFrom). Steep ground is
// out of the first search. When that one gets only part of the way, a second search may take steep ground. If the second
// fails (no path, or more points than the core's path holds), the core hands back a straight line of two points, typed as no
// path; the check for steep climbs lets a line on level ground pass, so it took the place of the good part and the route
// ended there. 1 = an answer that is no mesh path never replaces a part. 0 = as before; the cases are counted at both.
// Links of the travel graph that the bots work out keep the old rule (GraphLinkScope): with longer parts from both ends more
// unfinished links would be joined over the gap between them (MergeBackPath, TravelNode.cpp). `.bot repathlink` joins
// nothing and follows the setting.
// Shared by all bots: the setting and the counters are atomics. Tested in tools/test_keep_part.cpp.

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>

namespace ai
{
namespace KeepPart
{
    // The core's PathType bits (PathFinder.h); pinned by static_asserts in WorldPosition.cpp.
    constexpr std::uint32_t kNormal = 0x0001;
    constexpr std::uint32_t kIncomplete = 0x0004;

    inline std::atomic<std::uint32_t>& On()
    {
        static std::atomic<std::uint32_t> on{0}; // T4: locked (atomic)
        return on;
    }

    // What an answer kept for later was found under: the count of navmesh swaps and this setting. It is dropped, or not
    // kept, when this is no longer the same.
    inline std::uint32_t WalkRule(std::uint32_t meshSwaps)
    {
        return meshSwaps * 2 + (On().load(std::memory_order_relaxed) ? 1 : 0);
    }

    // The first answer is a part of the way and the second no mesh path. A mesh path has one of the two bare types; in the
    // core's no-movement areas a failed search comes back as NORMAL | NOT_USING_PATH, still a straight line.
    inline bool SecondIsNoPath(std::uint32_t firstType, std::uint32_t secondType)
    {
        return firstType == kIncomplete && secondType != kNormal && secondType != kIncomplete;
    }

    // While one lives, path steps on this thread keep the old rule.
    inline bool& InGraphLink()
    {
        static thread_local bool in = false; // T4: thread-local
        return in;
    }
    struct GraphLinkScope
    {
        bool const before = InGraphLink();
        GraphLinkScope() { InGraphLink() = true; }
        ~GraphLinkScope() { InGraphLink() = before; }
        GraphLinkScope(GraphLinkScope const&) = delete;
        GraphLinkScope& operator=(GraphLinkScope const&) = delete;
    };
    inline bool OnHere()
    {
        return On().load(std::memory_order_relaxed) != 0 && !InGraphLink();
    }

    struct Stats
    {
        std::atomic<std::uint32_t> second{0}, noPath{0}, kept{0};
    };

    inline Stats& Counters()
    {
        static Stats stats; // T4: locked (atomics)
        return stats;
    }

    // Does the second answer count? walkable: a player could climb it (PermissivePathWalkable).
    inline bool TakeSecond(Stats& s, bool on, std::uint32_t firstType, std::uint32_t secondType, bool walkable)
    {
        auto const relaxed = std::memory_order_relaxed;
        s.second.fetch_add(1, relaxed);
        if (!walkable || !SecondIsNoPath(firstType, secondType))
            return walkable;
        s.noPath.fetch_add(1, relaxed);
        if (on)
            s.kept.fetch_add(1, relaxed);
        return !on;
    }

    // The five-minute line; takes (clears) every counter.
    inline std::string TakeLine(Stats& s, std::uint32_t seconds, std::uint32_t on)
    {
        auto const relaxed = std::memory_order_relaxed;
        std::uint32_t const second = s.second.exchange(0, relaxed), noPath = s.noPath.exchange(0, relaxed);
        std::uint32_t const kept = s.kept.exchange(0, relaxed);
        char buf[160];
        std::snprintf(buf, sizeof(buf), "second path searches (%u s, KeepPartOverNoPath %u): searches %u, no path after a part %u, "
            "part kept %u", seconds, on, second, noPath, kept);
        return buf;
    }
}
}
