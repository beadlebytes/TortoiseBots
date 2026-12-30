#pragma once

// AiPlayerbot.LongSearchNodes: a second try for a travel plan whose direct way ends short. The core's search has room for
// 2048 nodes; a long way through hills needs more, and the bot gets only part of it. Above 2048 TravelNodeMap::
// getFullPathPlan plans the direct way once more, before it asks the travel graph: with that many nodes, more corners looked
// ahead, and at each step the nearer of two parts. Only a second try that arrives counts; otherwise the plan goes on as
// before. 0 = no second try; the direct ways are counted all the same.
// AiPlayerbot.LongSearchAreas gives zones and subzones a number of their own (AreaList.h); the smaller one of a way's two
// ends counts. Empty = LongSearchNodes everywhere, and no area is looked up.
// Only for plans made on the think pool (nothing waits for them there), goals under 3,000 yd on maps 0 and 1, one per plan.
// Shared by all bots: settings and counters are atomics or have a lock, the open try is thread-local. Tested in tools/test_long_search.cpp.

#include "AreaList.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <map>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace ai
{
namespace LongSearch
{
    constexpr std::uint32_t kCoreNodes = 2048;   // the core's own search (MoveMap.cpp)
    constexpr std::uint32_t kMostNodes = 16384;
    constexpr float kFarYd = 300.0f;             // the line's "300 yd or more"

    struct Settings
    {
        std::atomic<std::uint32_t> nodes{0}, corners{16}, maxMs{40};
    };
    inline Settings& Conf()
    {
        static Settings settings; // T4: locked (atomics)
        return settings;
    }

    // LongSearchAreas; its numbers are clamped like LongSearchNodes.
    inline AreaList::Shared& Areas()
    {
        static AreaList::Shared areas; // T4: locked (its own lock)
        return areas;
    }

    // No more than the core has = no second try.
    inline std::uint32_t ClampNodes(std::uint32_t nodes) { return nodes <= kCoreNodes ? 0 : std::min(nodes, kMostNodes); }
    inline std::uint32_t ClampCorners(std::uint32_t corners) { return std::clamp<std::uint32_t>(corners, 3, 32); }
    inline std::uint32_t ClampMaxMs(std::uint32_t ms) { return std::clamp<std::uint32_t>(ms, 1, 1000); }

    inline std::uint64_t NowUs()
    {
        return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
    }

    // While one lives, the paths this thread asks for belong to a second try. untilUs: it stops at its next step after that.
    struct Try
    {
        std::uint32_t const nodes, corners;
        std::uint64_t const untilUs;
        bool outOfTime = false;
        Try* const before;
        Try(std::uint32_t n, std::uint32_t c, std::uint64_t until) : nodes(n), corners(c), untilUs(until), before(Current())
        {
            Current() = this;
        }
        ~Try() { Current() = before; }
        Try(Try const&) = delete;
        Try& operator=(Try const&) = delete;
        static Try*& Current()
        {
            static thread_local Try* current = nullptr; // T4: thread-local
            return current;
        }
        // After a step that did not arrive: must this thread's second try stop? False without one.
        static bool MustStop()
        {
            Try* const open = Current();
            return open && (open->outOfTime = NowUs() >= open->untilUs);
        }
    };

    // Ways by the zones of their two ends, counted only while LongSearchAreas has entries.
    class ZoneCounts
    {
    public:
        void Add(std::uint32_t fromZone, std::uint32_t toZone)
        {
            std::lock_guard<std::mutex> lock(m_lock);
            ++m_counts[{fromZone, toZone}];
        }
        // "28 x12, 28>139 x3": most first, 28>139 = from zone 28 to zone 139; "-" = none. Past `most` pairs the rest is summed
        // up. Clears the counts.
        std::string Take(std::size_t most)
        {
            std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> counts;
            {
                std::lock_guard<std::mutex> lock(m_lock);
                counts.swap(m_counts);
            }
            std::vector<std::pair<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t>> sorted(counts.begin(), counts.end());
            std::stable_sort(sorted.begin(), sorted.end(), [](auto const& a, auto const& b) { return a.second > b.second; });
            std::string text;
            std::uint64_t rest = 0;
            for (std::size_t i = 0; i < sorted.size(); ++i)
            {
                auto const& [zones, count] = sorted[i];
                if (i >= most)
                {
                    rest += count;
                    continue;
                }
                text += (text.empty() ? "" : ", ") + std::to_string(zones.first);
                if (zones.second != zones.first)
                    text += ">" + std::to_string(zones.second);
                text += " x" + std::to_string(count);
            }
            if (rest)
                text += ", " + std::to_string(sorted.size() - most) + " more x" + std::to_string(rest);
            return text.empty() ? "-" : text;
        }

    private:
        std::mutex m_lock;
        std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> m_counts; // under m_lock
    };
    constexpr std::size_t kLeftOutShown = 20;

    struct Stats
    {
        std::atomic<std::uint32_t> ways{0}, shortInTurn{0}, shortTravelMove{0}, shortOnPool{0}, shortFar{0}, tries{0}, won{0}, outOfTime{0};
        std::atomic<std::uint64_t> tryUs{0}, tryMaxUs{0}, bothMaxUs{0};
        ZoneCounts triesByZone, leftOutByZone;
    };
    inline Stats& Counters()
    {
        static Stats stats; // T4: locked (atomics, and ZoneCounts has its own lock)
        return stats;
    }

    inline void RaiseMax(std::atomic<std::uint64_t>& maximum, std::uint64_t value)
    {
        std::uint64_t seen = maximum.load(std::memory_order_relaxed);
        while (value > seen && !maximum.compare_exchange_weak(seen, value, std::memory_order_relaxed))
            ;
    }

    // Counts the direct way of a plan. arrived: near enough for the plan; travelMove: made in the
    // turn for a travel move, whose plan usually goes to the pool; wayYd: straight from start to goal.
    inline void NoteWay(Stats& s, bool arrived, bool onPool, bool travelMove, float wayYd)
    {
        auto const relaxed = std::memory_order_relaxed;
        s.ways.fetch_add(1, relaxed);
        if (arrived)
            return;
        (onPool ? s.shortOnPool : s.shortInTurn).fetch_add(1, relaxed);
        if (travelMove && !onPool)
            s.shortTravelMove.fetch_add(1, relaxed);
        if (wayYd >= kFarYd)
            s.shortFar.fetch_add(1, relaxed);
    }

    // Counts a second try. bothUs: the first and this one.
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

    // The first try alone took the whole time: no second one, counted as out of time.
    inline void NoteNoTime(Stats& s) { s.outOfTime.fetch_add(1, std::memory_order_relaxed); }

    // The five-minute line; takes (clears) every counter. areas: how many entries LongSearchAreas has.
    inline std::string TakeLine(Stats& s, std::uint32_t seconds, std::uint32_t nodes, std::size_t areas)
    {
        auto take = [](auto& value) { return static_cast<unsigned long long>(value.exchange(0, std::memory_order_relaxed)); };
        unsigned long long const ways = take(s.ways), inTurn = take(s.shortInTurn), onPool = take(s.shortOnPool);
        unsigned long long const travelMove = take(s.shortTravelMove), farWays = take(s.shortFar);
        unsigned long long const tries = take(s.tries), won = take(s.won), outOfTime = take(s.outOfTime);
        unsigned long long const us = take(s.tryUs), maxUs = take(s.tryMaxUs), bothUs = take(s.bothMaxUs);
        char buf[384];
        std::snprintf(buf, sizeof(buf), "direct ways of travel plans (%u s, LongSearchNodes %u): %llu, ended short in the turn %llu "
            "(travel moves %llu), on the pool %llu (300 yd or more %llu), second tries %llu, won %llu, out of time %llu, second tries ms total %.1f longest "
            "%.1f, both tries longest %.1f", seconds, nodes, ways, inTurn, travelMove, onPool, farWays, tries, won, outOfTime, us / 1000.0,
            maxUs / 1000.0, bothUs / 1000.0);
        return std::string(buf) + ", LongSearchAreas " + std::to_string(areas) + ", tries by area " + s.triesByZone.Take(SIZE_MAX) +
            ", left out by area " + s.leftOutByZone.Take(kLeftOutShown);
    }
}
}
