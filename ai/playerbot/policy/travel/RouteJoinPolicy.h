#pragma once

// AiPlayerbot.RouteKeepOnBadJoin: what happens to a route when the bot can't get to the point where it should join it.
// Every move, TravelPath::makeShortCut looks for the point of the held route to go on from. A later point may win when it is
// close in a straight line (ReactDistance, 150 yd) but far along the route. When that "far join" lies behind a wall there is
// no path to it, and the whole route was thrown away and planned again: on the stairs of the Stormwind cathedral the route
// passes 130 yd off outside, 4,200 yd later, and bots ran up and down for minutes (2027-01-01).
// 1 = the route is then taken up where the bot is on it: within 5 yd of a point or of the step it is on, go on; else it needs
// a path to the nearest point, or to the next one when the bot is past that; else it is dropped. 0 = as before. The cases are
// counted at both.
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
        kFar,        // no path to a join point farther off than the route's point the bot is at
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
        bool kept = false;        // the route was taken up where the bot is on it
        bool beside = false;      // the bot is on its route: 1 keeps it without a path search
        float straightYd = -1.0f; // the bot to the join point (out of reach: the nearest tried), -1 = none on its map
        float alongYd = -1.0f;   // along the route from the point the bot is at to a far join
        float nearestYd = -1.0f; // the bot to the route's point it is at
        float joinX = 0.0f, joinY = 0.0f, joinZ = 0.0f;
    };

    // Where a bot takes up a route again when it can't get to its join point.
    struct TakeUp
    {
        std::size_t held = 0;  // the point of the route the bot is at: the last one within closeSq, else the nearest (of two as near the later one)
        std::size_t at = 0;    // the first point of the route it goes on with: held, or the next one when the bot is past held
        bool beside = false;   // on its route: it goes on without a path search
    };

    // usable(i): on the bot's map and walked to; there is at least one. distSq(i): the bot to the point.
    // project(i): where the bot is on the step from i to i + 1, 0 to 1 on it. offStepSq(i, t): the bot to that place of the step.
    // A bot past a point never goes back to it: on a long step that would send it to and fro between the two.
    template <class Usable, class DistSq, class Project, class OffStepSq>
    inline TakeUp FindTakeUp(std::size_t count, float closeSq, Usable const& usable, DistSq const& distSq, Project const& project, OffStepSq const& offStepSq)
    {
        TakeUp up;
        bool any = false, isClose = false;
        float bestSq = 0.0f;
        for (std::size_t i = 0; i < count; ++i)
        {
            if (!usable(i))
                continue;
            float const sq = distSq(i);
            if (sq < closeSq || (!isClose && (!any || sq <= bestSq)))
            {
                up.held = i;
                bestSq = sq;
                any = true;
                isClose = isClose || sq < closeSq;
            }
        }
        up.at = up.held;
        up.beside = isClose;
        if (isClose || up.held + 1 >= count || !usable(up.held + 1))
            return up;
        float const t = project(up.held);
        if (t <= 0.0f || t >= 1.0f)
            return up;
        up.beside = offStepSq(up.held, t) < closeSq;
        up.at = up.beside ? up.held : up.held + 1;
        return up;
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

    // Where it happens, by what came of it.
    class Places
    {
    public:
        void Add(std::uint32_t map, float x, float y, float z, Result const& result)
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
                found = m_places.emplace(key, Place{ map, x, y, z, 0, 0, 0 }).first;
            }
            ++found->second.all;
            found->second.fars += result.bad == kFar && !result.kept ? 1 : 0;
            found->second.kept += result.kept ? 1 : 0;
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
                std::snprintf(text, sizeof(text), "%s map %u %.0f %.0f %.0f x%u (dropped far %u, kept %u)", i ? "," : "", top[i].map, top[i].x, top[i].y, top[i].z,
                    top[i].all, top[i].fars, top[i].kept);
                line += text;
            }
            return shown ? line : line + " -";
        }

    private:
        struct Place
        {
            std::uint32_t map;
            float x, y, z; // the first bot there
            std::uint32_t all, fars, kept;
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
        if (result.bad == kFar && result.beside)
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
