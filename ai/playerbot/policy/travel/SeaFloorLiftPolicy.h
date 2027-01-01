#pragma once

// A way lifted off the sea floor: bots swim at the surface. The walking map lies on the floor of the water, so a way over
// deep water dives unless its points are lifted (WorldPosition.cpp LiftSeaFloorRoute gives the rule its water, its swim
// line and its sight).
// AiPlayerbot.LiftWalkIntoWater: the same for a way that begins on dry ground, the walking map's own answer in
// DispatchMovement; and both kinds of way are lifted up to a goal that does not lie under water. Counted at 0 too. Pure header (std only), tested in tools/test_sea_floor_lift_policy.cpp.

#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

class Unit;

namespace ai
{
class WorldPosition;

namespace SeaFloorLift
{
    constexpr float kRouteYd = 120.0f;  // looked at along the way: points come every 4 yd, and the bot plans again long before
    constexpr float kEndYd = 50.0f;     // left alone this near a goal under water: the bot has to dive to it (kSwimDiveMaxPlaneYd)
    constexpr float kMinDepthYd = 3.0f; // less water than this is wading (kSwimSeaLegMinDepthYd)
    constexpr float kUnderYd = 1.0f;    // lifted to this far under the surface: the bot keeps breathing

    struct Water
    {
        bool any = false;    // there is water here
        bool ground = false; // the floor under it is known; not: deeper than the lookup reaches
        float level = 0.0f;
        float floor = 0.0f;
    };

    struct Result
    {
        std::uint32_t deep = 0;   // points in the stretch of deep water
        std::uint32_t lifted = 0; // of these, lifted
        float deepestYd = 0.0f;   // the lowest of them under the surface, before the lift
    };

    // The bot has to dive to it: a goal on dry ground, on a pier or in the shallows is reached from the surface.
    inline bool UnderWater(Water const& water, float z)
    {
        return water.any && water.level - z >= kMinDepthYd;
    }

    // Leading shallows are left as they are and the stretch starts at the first deep point; it ends at the first shallow
    // point after it, within kEndYd of the end, or past kRouteYd. With `toDryGoal` the
    // last kEndYd are left alone only before an end under water. The longest part whose legs are swim lines is kept, and
    // its join to the next point has to be in sight. route[0] is never changed, and a way without deep water is not touched.
    // waterAt(point) -> Water, fits(a, b) -> a swim line, inSight(a, b) -> nothing solid between.
    template <class Point, class WaterAt, class Fits, class InSight>
    Result Lift(std::vector<Point>& route, Point const& end, bool toDryGoal, WaterAt&& waterAt, Fits&& fits, InSight&& inSight)
    {
        Result result;
        std::vector<Point> lifted = route;
        bool const keepEnd = !toDryGoal || UnderWater(waterAt(end), end.getZ());
        std::size_t first = 0, last = 0; // the deep stretch [first, last], lifted in `lifted`
        float along = 0.0f;
        for (std::size_t i = 1; i < lifted.size(); ++i)
        {
            along += route[i - 1].distance(route[i]);
            Point& p = lifted[i];
            if (along > kRouteYd || (keepEnd && std::sqrt(p.sqDistance2d(end)) <= kEndYd))
                break;
            Water const water = waterAt(p);
            if (!water.any || (water.ground && water.level - water.floor < kMinDepthYd))
            {
                if (first)
                    break;
                continue;
            }
            if (!first)
                first = i;
            last = i;
            if (water.level - p.getZ() > result.deepestYd)
                result.deepestYd = water.level - p.getZ();
            if (p.getZ() < water.level - kUnderYd)
                p.setZ(water.level - kUnderYd);
        }
        if (!first)
            return result;
        result.deep = static_cast<std::uint32_t>(last - first + 1);
        std::size_t good = first - 1;
        for (std::size_t k = first; k <= last; ++k)
        {
            if (!fits(lifted[k - 1], lifted[k]))
                break;
            good = k;
        }
        while (good >= first && good + 1 < route.size() && !inSight(lifted[good], route[good + 1]))
            --good;
        if (good < first)
            return result;
        for (std::size_t k = first; k <= good; ++k)
            route[k] = lifted[k];
        result.lifted = static_cast<std::uint32_t>(good - first + 1);
        return result;
    }

    // A walk start from dry ground, mostly one that never meets water: one point in kAskEvery is asked first, so a stretch
    // of deep water shorter than about 12 yd can be missed.
    constexpr std::size_t kAskEvery = 3;

    // isDeep(point): the point lies deep under water. True: the whole rule is worth its price.
    template <class Point, class IsDeep>
    bool MeetsDeepWater(std::vector<Point> const& route, IsDeep&& isDeep)
    {
        float along = 0.0f;
        for (std::size_t i = 1; i < route.size(); ++i)
        {
            along += route[i - 1].distance(route[i]);
            if (along > kRouteYd)
                return false;
            if (i % kAskEvery == 0 && isDeep(route[i]))
                return true;
        }
        return false;
    }

    inline std::atomic<std::uint32_t>& On()
    {
        static std::atomic<std::uint32_t> on{0}; // T4: locked (atomic)
        return on;
    }

    struct Stats
    {
        std::atomic<std::uint32_t> ways{0}, deep{0}, whole{0}, part{0}, none{0};
        std::atomic<std::uint32_t> deepestDm{0}; // tenths of a yard
        std::atomic<std::uint64_t> ns{0};
        std::atomic<std::uint32_t> maxUs{0};
    };

    inline Stats& Counters()
    {
        static Stats stats; // T4: locked (atomics)
        return stats;
    }

    inline void Raise(std::atomic<std::uint32_t>& top, std::uint32_t value)
    {
        std::uint32_t old = top.load(std::memory_order_relaxed);
        while (old < value && !top.compare_exchange_weak(old, value, std::memory_order_relaxed)) {}
    }

    inline void Count(Stats& s, Result const& result, std::uint64_t ns)
    {
        s.ways.fetch_add(1, std::memory_order_relaxed);
        s.ns.fetch_add(ns, std::memory_order_relaxed);
        Raise(s.maxUs, static_cast<std::uint32_t>(ns / 1000));
        if (!result.deep)
            return;
        s.deep.fetch_add(1, std::memory_order_relaxed);
        (result.lifted == result.deep ? s.whole : result.lifted ? s.part : s.none).fetch_add(1, std::memory_order_relaxed);
        if (result.deepestYd > 0.0f)
            Raise(s.deepestDm, static_cast<std::uint32_t>(result.deepestYd * 10.0f));
    }

    // The five-minute line; takes (clears) every counter.
    inline std::string TakeLine(Stats& s, std::uint32_t seconds, std::uint32_t on)
    {
        auto const take = [](auto& n) { return n.exchange(0, std::memory_order_relaxed); };
        std::uint32_t const ways = take(s.ways), deep = take(s.deep), whole = take(s.whole), part = take(s.part), none = take(s.none);
        double const deepest = take(s.deepestDm) / 10.0;
        double const us = static_cast<double>(take(s.ns)) / 1000.0;
        std::uint32_t const maxUs = take(s.maxUs);
        char buf[320];
        std::snprintf(buf, sizeof(buf),
            "ways into deep water (%u s, LiftWalkIntoWater %u): ways from dry ground %u, over deep water %u, %s whole %u, in part %u, "
            "not %u; deepest %.1f yd; %.1f us a way, longest %u us",
            seconds, on, ways, deep, on ? "lifted" : "would be lifted", whole, part, none, deepest, ways ? us / ways : 0.0, maxUs);
        return buf;
    }

    // WorldPosition.cpp. Lifts `route` (route[0]: the bot, on dry ground), or with `change` false only works out what it
    // would do. `end`: the trip's end, not the way's.
    Result LiftWalk(std::vector<WorldPosition>& route, WorldPosition const& end, Unit const* bot, bool change);
}
}
