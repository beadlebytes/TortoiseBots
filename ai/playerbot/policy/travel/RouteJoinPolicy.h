#pragma once

// AiPlayerbot.RouteKeepOnBadJoin: what happens to a route when the bot can't get to the point where it should join it.
// Every move, TravelPath::makeShortCut looks for the point of the held route to go on from. A later point may win when it is
// close in a straight line (ReactDistance, 150 yd) but far along the route. When that "far join" lies behind a wall there is
// no path to it, and the whole route was thrown away and planned again: on the stairs of the Stormwind cathedral the route
// passes 130 yd off outside, 4,200 yd later, and bots ran up and down for minutes (2027-01-01).
// 1 = the route is then taken up where the bot is on it: within 5 yd of a point or of a step between two, go on; else it needs
// a path to the nearest point, or to the next one when the bot is past that; else it is dropped. Also dropped when the move
// would have nothing but the join point that has no path (MoveHasAnotherPoint). 0 = as before. The cases are
// counted at both.
// Within 5 yd there can still be a wall: three bots behind a house in Stormwind, 3 to 5 yd from their route, went through it
// (2027-01-02). So a bot beside its route must see the place where it takes it up, or a path must get there (PlaceOnStep).
// AiPlayerbot.RouteKeepMaxYd: a route is kept only when its point the bot is at is no farther off than this.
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
    constexpr float kAheadYd = 1.0f;             // a route kept on a step goes on from a point this far ahead on it
    constexpr float kSameStepYd = 1.0f;          // two steps are as close to a bot when they differ by less
    constexpr float kDefaultMaxYd = 15.0f;       // RouteKeepMaxYd: room for a bot in the middle of a saved step of about 28 yd, up to 5 yd beside it
    constexpr float kPlaceReachedYd = 1.0f;      // beside its route: a path that ends this close to the place has got there. Less than
    constexpr float kPlaceReachedUpYd = 2.0f;    // for a join point, or a path that ends at the near side of a wall would count
    constexpr float kSamePlaceYd = 3.0f;         // a path that ends this close to a point has got to it (isPathTo)
    constexpr std::uint32_t kPlacesMs = 3600000; // one line of places in this time
    constexpr std::uint32_t kBotLineMs = 60000;  // one line per bot in this time for far joins, and one for the rest

    inline std::atomic<std::uint32_t>& On()
    {
        static std::atomic<std::uint32_t> on{0}; // T4: locked (atomic)
        return on;
    }

    // AiPlayerbot.RouteKeepMaxYd, 0 = no limit.
    inline std::atomic<float>& MaxYd()
    {
        static std::atomic<float> yd{kDefaultMaxYd}; // T4: locked (atomic)
        return yd;
    }
    inline float ClampMaxYd(float yd)
    {
        return yd > 0.0f ? std::min(yd, 1000.0f) : 0.0f; // not a number counts as 0
    }
    inline bool IsNearEnough(float nearestYd, float maxYd)
    {
        return maxYd <= 0.0f || nearestYd <= maxYd;
    }

    enum Bad : std::uint32_t
    {
        kNone = 0,
        kFar,        // no path to a join point farther off than another point of the route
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
        float pathYd = -1.0f;     // kept: the path that led to the route; -1 = none, the bot was beside it and saw the place
        bool beside = false;      // the bot is on its route: 1 keeps it when it sees the place or a path gets there
        float straightYd = -1.0f; // the bot to the join point (out of reach: the nearest tried), -1 = none on its map
        float alongYd = -1.0f;   // along the route from the point the bot is at to a far join
        float nearestYd = -1.0f; // the bot to the route's point it is at
        float joinX = 0.0f, joinY = 0.0f, joinZ = 0.0f;
    };

    // Where a bot takes up a route again when it can't get to its join point.
    struct TakeUp
    {
        std::size_t held = 0;    // the point of the route the bot is at
        std::size_t at = 0;      // the first point of the route it goes on with: held, or the next one when the bot is past held or on a step
        bool beside = false;     // on its route: it goes on without a path search when it sees the place (PlaceOnStep)
        bool onStep = false;     // on the step that ends at at: the route goes on from the bot's own place to that end
        float nearestSq = 0.0f;  // the bot to the nearest of all points
    };

    // usable(i): on the bot's map and walked to; there is at least one. distSq(i): the bot to the point.
    // project(i): where the bot is on the step from i to i + 1, 0 to 1 on it. offStepSq(i, t): the bot to that place of the step.
    // 1. The last point within closeSq; when the bot is at it or past it, the step behind it. 2. Else the step the bot is on, of those that pass within closeSq (less kAheadYd): the closest, or the last
    // that is less than kSameStepYd farther off (out and back on one road). The bot's own place and one just ahead on
    // the step go in front then (AheadOnStep): the move picks its start again, from all points, and could leave out the step's end.
    // 3. Else the nearest point, of two as near the later one, or the one behind it when the bot is past it: a bot sent back to a
    // point it has passed goes to and fro.
    // The step counts, not the step behind the nearest point: of two points on one spot before a long step the first can be nearest.
    template <class Usable, class DistSq, class Project, class OffStepSq>
    inline TakeUp FindTakeUp(std::size_t count, float closeSq, Usable const& usable, DistSq const& distSq, Project const& project, OffStepSq const& offStepSq)
    {
        TakeUp up;
        bool any = false, isClose = false, wasUsable = false;
        float bestSq = 0.0f, lastSq = 0.0f, stepYd = 0.0f;
        std::size_t step = 0, stepHeld = 0;
        float const stepSq = closeSq - kAheadYd * kAheadYd; // the point ahead lies within closeSq too, or the next move may go back to it
        for (std::size_t i = 0; i < count; ++i)
        {
            bool const isUsable = usable(i);
            float const sq = isUsable ? distSq(i) : 0.0f;
            if (isUsable && (!any || sq < up.nearestSq))
                up.nearestSq = sq;
            if (isUsable && (sq < closeSq || (!isClose && (!any || sq <= bestSq))))
            {
                up.held = i;
                bestSq = sq;
                any = true;
                isClose = isClose || sq < closeSq;
            }
            if (isUsable && wasUsable && !isClose)
            {
                float const t = project(i - 1);
                float const offSq = t > 0.0f && t < 1.0f ? offStepSq(i - 1, t) : stepSq;
                if (offSq < stepSq && (!up.onStep || std::sqrt(offSq) < stepYd + kSameStepYd))
                {
                    stepYd = up.onStep ? std::min(stepYd, std::sqrt(offSq)) : std::sqrt(offSq);
                    step = i;
                    stepHeld = lastSq < sq ? i - 1 : i;
                    up.onStep = true;
                }
            }
            wasUsable = isUsable;
            lastSq = sq;
        }
        up.onStep = up.onStep && !isClose;
        up.beside = isClose || up.onStep;
        if (up.onStep)
        {
            up.held = stepHeld;
            up.at = step;
            return up;
        }
        up.at = up.held;
        if (up.held + 1 < count && usable(up.held + 1))
        {
            float const t = project(up.held);
            if ((t > 0.0f && t < 1.0f) || distSq(up.held) == 0.0f)
            {
                ++up.at;
                up.onStep = up.beside;
            }
        }
        return up;
    }

    // Does the move have a point to go for away from the join point without a path? It ends with the route, at a point that is not
    // walked to and at a long step. Without one the same search would fail again and the bot go straight to the join: such a route
    // is dropped as at 0. By place, not by number: route points can lie on one spot.
    // Before a point (not onStep) the move's first point is at itself: the map is not asked for that one, and the step behind it never
    // ends a move (ClipPath), so the look begins one later. On a step the place just ahead is the first point.
    // usable(i): on the bot's map and walked to. stepSq(i): from i to i + 1. toJoinSq(i): from i to the join point.
    template <class Usable, class StepSq, class ToJoinSq>
    inline bool MoveHasAnotherPoint(std::size_t count, TakeUp const& up, float longStepSq, Usable const& usable, StepSq const& stepSq, ToJoinSq const& toJoinSq)
    {
        std::size_t const first = !up.onStep && up.at + 1 < count && usable(up.at + 1) ? up.at + 1 : up.at;
        for (std::size_t i = first; toJoinSq(i) <= kSamePlaceYd * kSamePlaceYd; ++i)
            if (i + 1 >= count || !usable(i + 1) || stepSq(i) > longStepSq)
                return false;
        return true;
    }

    // The place on a step where the route goes on: kAheadYd ahead of t, 0 to 1, or half the way to the end when that is nearer, so
    // that a move always starts on the step.
    inline float AheadOnStep(float t, float stepYd)
    {
        return stepYd > 0.0f ? t + std::min(kAheadYd / stepYd, (1.0f - t) * 0.5f) : 1.0f;
    }

    // Where a bot beside its route takes it up: this far (0 to 1) along the step that ends at up.at; 1 = that point itself. Near a
    // point it has passed its own place on the step behind counts, not the point.
    // t: where the bot is on that step, used only when up.onStep.
    inline float PlaceOnStep(TakeUp const& up, float t, float stepYd)
    {
        return up.onStep ? AheadOnStep(std::max(0.0f, std::min(1.0f, t)), stepYd) : 1.0f;
    }

    // A found path gets one more point on its first stretch, this share of it along. getNextPoint starts at the path's first
    // point, the bot's own place, and leaves the next one out when the bot is beside the step behind it: without the point more
    // that was the corner of a way round a wall, and on a road nothing asks the map again.
    inline float LeadShare(float firstYd)
    {
        return firstYd > 0.0f ? std::min(0.5f, kAheadYd / firstYd) : 0.0f;
    }

    struct Stats
    {
        std::array<std::atomic<std::uint32_t>, kBads> dropped{};
        std::atomic<std::uint32_t> beside{0}; // dropped or kept, with the bot beside its route
        std::atomic<std::uint32_t> kept{0}, keptNearest{0}; // far joins, and where the nearest point itself had no path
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
                found = m_places.emplace(key, Place{ map, x, y, z, 0, 0, 0, 0 }).first;
            }
            ++found->second.all;
            found->second.fars += result.bad == kFar && !result.kept ? 1 : 0;
            found->second.kept += result.bad == kFar && result.kept ? 1 : 0;
            found->second.keptNearest += result.bad == kNearest && result.kept ? 1 : 0;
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
                std::snprintf(text, sizeof(text), "%s map %u %.0f %.0f %.0f x%u (dropped far %u, kept far %u, kept nearest %u)", i ? "," : "", top[i].map, top[i].x, top[i].y, top[i].z,
                    top[i].all, top[i].fars, top[i].kept, top[i].keptNearest);
                line += text;
            }
            return shown ? line : line + " -";
        }

    private:
        struct Place
        {
            std::uint32_t map;
            float x, y, z; // the first bot there
            std::uint32_t all, fars, kept, keptNearest;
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
            (result.bad == kFar ? s.kept : s.keptNearest).fetch_add(1, relaxed);
        else
            s.dropped[result.bad].fetch_add(1, relaxed);
        if (result.beside)
            s.beside.fetch_add(1, relaxed);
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
        std::snprintf(text, sizeof(text), "%s, join %.0f %.0f %.0f, straight %.0f yd, along the route %.0f yd, the point it is at %.1f yd, %s",
            BadName(r.bad), r.joinX, r.joinY, r.joinZ, r.straightYd, r.alongYd, r.nearestYd, r.kept && r.pathYd < 0.0f ? "on a step, " : "");
        std::string line = text;
        if (r.kept && r.pathYd >= 0.0f)
        {
            std::snprintf(text, sizeof(text), "by a path of %.0f yd, ", r.pathYd);
            line += text;
        }
        return line + (r.kept ? "kept" : "dropped");
    }

    // The five-minute line; takes (clears) every counter.
    inline std::string TakeLine(Stats& s, std::uint32_t seconds, std::uint32_t on)
    {
        auto const take = [](std::atomic<std::uint32_t>& n) { return n.exchange(0, std::memory_order_relaxed); };
        std::uint32_t const fars = take(s.dropped[kFar]), nearest = take(s.dropped[kNearest]), out = take(s.dropped[kOutOfReach]);
        std::uint32_t const kept = take(s.kept), keptNearest = take(s.keptNearest), beside = take(s.beside);
        char line[288];
        std::snprintf(line, sizeof(line), "routes with a bad join (%u s, RouteKeepOnBadJoin %u): dropped, no path to a far join %u, no path to the nearest point %u, "
            "out of reach %u, kept, far join %u, nearest point %u, with the bot beside its route %u", seconds, on, fars, nearest, out, kept, keptNearest, beside);
        return line;
    }
}
}
