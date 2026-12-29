#pragma once

// AiPlayerbot.LongSearchNodes: a second try for a way that the usual path search gives up on. The core's search has room for
// 2048 nodes; a long way through hills needs more, and the bot gets only part of it. Above 2048 a walk that asks for the
// whole way (WorldPosition::getPathFromPath, 40 steps) and does not arrive is planned once more, with that many nodes, more
// corners looked ahead, and the nearer of two parts kept. Only a second try that arrives counts; otherwise the first answer
// stands. A walk that arrives at the first try costs nothing more. 0 = no second try; the walks are counted all the same.
// Bots only, on maps 0 and 1, not for links of the travel graph (KeepPart::GraphLinkScope).
// Shared by all bots: settings and counters are atomics, the open try is thread-local. Tested in tools/test_long_search.cpp.

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>

namespace ai
{
namespace LongSearch
{
    constexpr std::uint32_t kCoreNodes = 2048;   // the core's own search (MoveMap.cpp)
    constexpr std::uint32_t kMostNodes = 16384;
    constexpr std::uint32_t kWholeWaySteps = 40; // getPathFromPath's default: a walk with fewer steps is a check or a stretch
    constexpr float kFarYd = 300.0f;             // the line's "300 yd or more"

    struct Settings
    {
        std::atomic<std::uint32_t> nodes{0}, corners{16}, minLeftYd{5}, maxMs{40};
    };
    inline Settings& Conf()
    {
        static Settings settings; // T4: locked (atomics)
        return settings;
    }

    // No more than the core has = no second try.
    inline std::uint32_t ClampNodes(std::uint32_t nodes) { return nodes <= kCoreNodes ? 0 : std::min(nodes, kMostNodes); }
    inline std::uint32_t ClampCorners(std::uint32_t corners) { return std::clamp<std::uint32_t>(corners, 3, 32); }
    inline std::uint32_t ClampMinLeftYd(std::uint32_t yd) { return std::clamp<std::uint32_t>(yd, 1, 100); }
    inline std::uint32_t ClampMaxMs(std::uint32_t ms) { return std::clamp<std::uint32_t>(ms, 1, 1000); }

    // Is this walk one that may get a second try (and is counted)?
    inline bool WholeWay(std::uint32_t mapId, std::uint32_t steps, bool forGraph)
    {
        return mapId <= 1 && steps >= kWholeWaySteps && !forGraph;
    }

    // While one lives, the paths this thread asks for belong to a second try.
    struct Try
    {
        std::uint32_t const nodes, corners;
        Try const* const before;
        Try(std::uint32_t n, std::uint32_t c) : nodes(n), corners(c), before(Current()) { Current() = this; }
        ~Try() { Current() = before; }
        Try(Try const&) = delete;
        Try& operator=(Try const&) = delete;
        static Try const*& Current()
        {
            static thread_local Try const* current = nullptr; // T4: thread-local
            return current;
        }
    };

    struct Stats
    {
        std::atomic<std::uint32_t> walks{0}, notThere{0}, notThereFar{0}, tries{0}, won{0}, outOfTime{0};
        std::atomic<std::uint64_t> tryUs{0}, tryMaxUs{0}, bothMaxUs{0};
    };
    inline Stats& Counters()
    {
        static Stats stats; // T4: locked (atomics)
        return stats;
    }

    inline void RaiseMax(std::atomic<std::uint64_t>& maximum, std::uint64_t value)
    {
        std::uint64_t seen = maximum.load(std::memory_order_relaxed);
        while (value > seen && !maximum.compare_exchange_weak(seen, value, std::memory_order_relaxed))
            ;
    }

    // Counts a walk; true = it did not arrive. leftYd: from its end to the goal, wayYd: from its start.
    inline bool NoteWalk(Stats& s, float leftYd, float wayYd, std::uint32_t minLeftYd)
    {
        auto const relaxed = std::memory_order_relaxed;
        s.walks.fetch_add(1, relaxed);
        if (leftYd < static_cast<float>(minLeftYd))
            return false;
        s.notThere.fetch_add(1, relaxed);
        if (wayYd >= kFarYd)
            s.notThereFar.fetch_add(1, relaxed);
        return true;
    }

    // Counts a second try. bothUs: the first walk and this one.
    inline void NoteTry(Stats& s, bool won, bool outOfTime, std::uint64_t tryUs, std::uint64_t bothUs)
    {
        auto const relaxed = std::memory_order_relaxed;
        s.tries.fetch_add(1, relaxed);
        if (won)
            s.won.fetch_add(1, relaxed);
        else if (outOfTime)
            s.outOfTime.fetch_add(1, relaxed);
        s.tryUs.fetch_add(tryUs, relaxed);
        RaiseMax(s.tryMaxUs, tryUs);
        RaiseMax(s.bothMaxUs, bothUs);
    }

    // The five-minute line; takes (clears) every counter.
    inline std::string TakeLine(Stats& s, std::uint32_t seconds, std::uint32_t nodes)
    {
        auto take = [](auto& value) { return static_cast<unsigned long long>(value.exchange(0, std::memory_order_relaxed)); };
        unsigned long long const walks = take(s.walks), notThere = take(s.notThere), far = take(s.notThereFar);
        unsigned long long const tries = take(s.tries), won = take(s.won), outOfTime = take(s.outOfTime);
        unsigned long long const us = take(s.tryUs), maxUs = take(s.tryMaxUs), bothUs = take(s.bothMaxUs);
        char buf[320];
        std::snprintf(buf, sizeof(buf), "whole-way searches (%u s, LongSearchNodes %u): searches %llu, not there %llu (300 yd or "
            "more %llu), second tries %llu, won %llu, out of time %llu, second tries ms total %.1f longest %.1f, both tries "
            "longest %.1f", seconds, nodes, walks, notThere, far, tries, won, outOfTime, us / 1000.0, maxUs / 1000.0, bothUs / 1000.0);
        return buf;
    }
}
}
