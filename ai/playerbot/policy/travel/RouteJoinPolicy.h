#pragma once

// AiPlayerbot.RouteKeepOnBadJoin: what happens to a route when the bot can't get to the point where it should join it.
// Every move, TravelPath::makeShortCut looks for the point of the held route to go on from. A later point may win when it is
// close in a straight line (ReactDistance, 150 yd) but far along the route. When that "far join" lies behind a wall there is
// no path to it, and the whole route was thrown away and planned again: on the stairs of the Stormwind cathedral the route
// passes 130 yd off outside, 4,200 yd later, and bots ran up and down for minutes (2027-01-01).
// 1 = the route is then taken up at its nearest point instead, by the same rules: within 5 yd go on, else it needs a path,
// else it is dropped. 0 = as before. The cases are counted at both.
// The setting and the counters are atomics, the places sit behind a lock taken only by a bad join. Tested in
// tools/test_route_join.cpp.

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <map>
#include <mutex>
#include <string>
#include <tuple>
#include <vector>

namespace ai
{
namespace RouteJoin
{
    constexpr float kBesideYd = 5.0f;            // "beside the route" in the count, whatever TooCloseDistance
    constexpr float kPlaceYd = 60.0f;            // places are counted in squares of this size
    constexpr std::size_t kMaxPlaces = 2000;     // more squares than this in an hour are only summed up
    constexpr std::size_t kTopPlaces = 5;
    constexpr std::uint32_t kPlacesMs = 3600000; // one line of places in this time
    constexpr std::uint32_t kBotLineMs = 60000;  // one line per bot in this time

    inline std::atomic<std::uint32_t>& On()
    {
        static std::atomic<std::uint32_t> on{0}; // T4: locked (atomic)
        return on;
    }

    enum Bad : std::uint32_t
    {
        kNone = 0,
        kFar,        // no path to a join point that is not the route's nearest
        kNearest,    // no path to the route's nearest point
        kOutOfReach, // no point of the route on the bot's map within ReactDistance
        kBads
    };
    inline char const* BadName(Bad bad)
    {
        switch (bad)
        {
            case kFar:        return "no path to a far join";
            case kNearest:    return "no path to its nearest point";
            case kOutOfReach: return "out of reach";
            default:          return "-";
        }
    }

    // What makeShortCut met, for the count and the line.
    struct Result
    {
        Bad bad = kNone;
        bool kept = false;       // taken up at its nearest point
        float straightYd = -1.0f; // the bot to the join point (out of reach: the nearest tried), -1 = none on its map
        float alongYd = -1.0f;   // along the route from its nearest point to a far join
        float nearestYd = -1.0f; // the bot to the route's nearest point
        float joinX = 0.0f, joinY = 0.0f, joinZ = 0.0f;
    };

    // The point of a route nearest to the bot; of two as near the later one. usable(i): on its map and walked to.
    // count when there is none.
    template <class Usable, class DistSq>
    inline std::size_t Nearest(std::size_t count, Usable const& usable, DistSq const& distSq)
    {
        std::size_t best = count;
        float bestSq = 0.0f;
        for (std::size_t i = 0; i < count; ++i)
        {
            if (!usable(i))
                continue;
            float const sq = distSq(i);
            if (best == count || sq <= bestSq)
            {
                best = i;
                bestSq = sq;
            }
        }
        return best;
    }

    struct Stats
    {
        std::array<std::atomic<std::uint32_t>, kBads> dropped{};
        std::atomic<std::uint32_t> farBeside{0}; // far joins without a path, dropped or kept, with the bot beside its route
        std::atomic<std::uint32_t> kept{0};
    };
    inline Stats& Counters()
    {
        static Stats stats; // T4: locked (atomics)
        return stats;
    }

    // Where it happens. Kept routes count too, so that the places can be compared between 0 and 1.
    class Places
    {
    public:
        void Add(std::uint32_t map, float x, float y, float z, bool isFar)
        {
            auto const cell = [](float v) { return static_cast<std::int32_t>(std::floor(v / kPlaceYd)); };
            std::lock_guard<std::mutex> const hold(m_lock);
            auto const key = std::make_tuple(map, cell(x), cell(y));
            auto found = m_places.find(key);
            if (found == m_places.end())
            {
                if (m_places.size() >= kMaxPlaces)
                {
                    ++m_others;
                    return;
                }
                found = m_places.emplace(key, Place{ map, x, y, z, 0, 0 }).first;
            }
            ++found->second.all;
            found->second.fars += isFar ? 1 : 0;
        }
        // The line of places; forgets them.
        std::string TakeLine(std::uint32_t seconds, std::uint32_t on)
        {
            std::vector<Place> top;
            std::uint32_t others = 0;
            {
                std::lock_guard<std::mutex> const hold(m_lock);
                for (auto const& entry : m_places)
                    top.push_back(entry.second);
                others = m_others;
                m_places.clear();
                m_others = 0;
            }
            std::size_t const places = top.size();
            std::size_t const shown = std::min(places, kTopPlaces);
            std::partial_sort(top.begin(), top.begin() + shown, top.end(), [](Place const& a, Place const& b)
            {
                return std::tie(b.all, a.map, a.x, a.y) < std::tie(a.all, b.map, b.x, b.y);
            });
            char text[160];
            std::snprintf(text, sizeof(text), "places of routes with a bad join (%u s, RouteKeepOnBadJoin %u): %u places, beyond the limit %u, top",
                seconds, on, static_cast<std::uint32_t>(places), others);
            std::string line = text;
            for (std::size_t i = 0; i < shown; ++i)
            {
                std::snprintf(text, sizeof(text), "%s map %u %.0f %.0f %.0f x%u (far %u)", i ? "," : "", top[i].map, top[i].x, top[i].y, top[i].z,
                    top[i].all, top[i].fars);
                line += text;
            }
            return shown ? line : line + " -";
        }

    private:
        struct Place
        {
            std::uint32_t map;
            float x, y, z; // the first bot there
            std::uint32_t all, fars;
        };
        std::mutex m_lock;
        std::map<std::tuple<std::uint32_t, std::int32_t, std::int32_t>, Place> m_places; // under m_lock
        std::uint32_t m_others = 0; // under m_lock
    };
    inline Places& BadPlaces()
    {
        static Places places; // T4: locked (its own lock)
        return places;
    }

    inline void Count(Stats& s, Result const& result)
    {
        if (result.bad == kNone)
            return;
        auto const relaxed = std::memory_order_relaxed;
        if (result.kept)
            s.kept.fetch_add(1, relaxed);
        else
            s.dropped[result.bad].fetch_add(1, relaxed);
        if (result.bad == kFar && result.nearestYd < kBesideYd)
            s.farBeside.fetch_add(1, relaxed);
    }

    // May this bot write its line now? lineMs: when it wrote the last one, 0 = never.
    inline bool LineDue(std::uint32_t& lineMs, std::uint32_t nowMs)
    {
        if (lineMs && nowMs - lineMs < kBotLineMs)
            return false;
        lineMs = nowMs ? nowMs : 1;
        return true;
    }

    // The bot's line, behind its name and place.
    inline std::string Detail(Result const& r)
    {
        char text[224];
        std::snprintf(text, sizeof(text), "%s, join %.0f %.0f %.0f, straight %.0f yd, along the route %.0f yd, nearest point %.1f yd, %s",
            BadName(r.bad), r.joinX, r.joinY, r.joinZ, r.straightYd, r.alongYd, r.nearestYd, r.kept ? "kept" : "dropped");
        return text;
    }

    // The five-minute line; takes (clears) every counter.
    inline std::string TakeLine(Stats& s, std::uint32_t seconds, std::uint32_t on)
    {
        auto const take = [](std::atomic<std::uint32_t>& n) { return n.exchange(0, std::memory_order_relaxed); };
        std::uint32_t const fars = take(s.dropped[kFar]), nearest = take(s.dropped[kNearest]), out = take(s.dropped[kOutOfReach]);
        std::uint32_t const kept = take(s.kept), beside = take(s.farBeside);
        char line[256];
        std::snprintf(line, sizeof(line), "routes with a bad join (%u s, RouteKeepOnBadJoin %u): dropped, no path to a far join %u, no path to the nearest point %u, "
            "out of reach %u, kept %u, far joins with the bot beside its route %u", seconds, on, fars, nearest, out, kept, beside);
        return line;
    }
}
}
