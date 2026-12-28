#pragma once

// AiPlayerbot.LandWalkFloor and what it is judged by: which walk brought a bot to rest above the floor.
//
// The core puts every path point half a yard above the walking map. DispatchMovement sets its points on the floor
// (PutPathOnFloor, MovementActions.cpp); LaunchLandWalk does so only with this setting at 1.
// The point movement under both walks asks the core for a path of its own when the bot's speed changes, and that path is
// half a yard up again, whatever the setting says: those stops are counted apart ("again").
// Mark is one bot's, touched only in its own turn. The counters are atomics. Tested in tools/test_land_walk_floor.cpp.

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>

namespace ai
{
namespace LandWalkFloor
{
    constexpr float kHighYd = 0.4f;       // at rest this far above the floor counts as high
    constexpr float kNoFloorYd = 4.0f;    // a floor farther down than this is a missed lookup (kMaxWaypointDrop)
    constexpr float kSameEndYd = 1.0f;    // another path that ends this near the walk's end is the same walk again
    constexpr std::uint32_t kLineMs = 60000; // one "stopped above the floor" line per bot in this time

    inline std::atomic<std::uint32_t>& On()
    {
        static std::atomic<std::uint32_t> on{0}; // T4: locked (atomic)
        return on;
    }

    // AiPlayerbot.LandWalkFloorLines: a line for every stop on land, for short tests.
    inline std::atomic<std::uint32_t>& Lines()
    {
        static std::atomic<std::uint32_t> lines{0}; // T4: locked (atomic)
        return lines;
    }

    enum Kind : std::uint32_t { kNone = 0, kMain, kLand };

    // Which walk a stop came from. Other: any other movement, and a walk that was stopped on its way.
    enum Stop : std::uint32_t { kStopMain = 0, kStopMainAgain, kStopLand, kStopLandAgain, kStopOther, kStops };

    inline char const* Name(Stop stop)
    {
        static char const* const names[kStops] = { "main", "main again", "short", "short again", "other" };
        return stop < kStops ? names[stop] : "?";
    }

    // The core keeps a player 2 yd under the surface wherever there is water over the ground; in water less deep than that
    // the height it answers lies under the ground. The short walk takes the ground there, as on dry land. A floor over
    // kNoFloorYd down is a missed lookup, the stairs rule's case.
    inline float OutOfTheGround(float z, float mapZ, float groundZ)
    {
        return z < groundZ && mapZ - groundZ <= kNoFloorYd ? groundZ : z;
    }

    constexpr float kSunkYd = 0.3f;       // this far under the ground counts as under it
    constexpr float kSwimYd = 2.0f;       // where the core keeps a player: this far under the surface

    enum Under : std::uint32_t { kNotUnder = 0, kUnderShallow, kUnderFloor };

    // Is z the core's answer for water (2 yd under the surface) and does that lie under the ground? UnderFloor: the ground
    // is above the surface, a bridge or a dock over water.
    inline Under UnderTheGround(float z, float coreZ, float mapZ, float groundZ)
    {
        if (groundZ - z <= kSunkYd || mapZ - groundZ > kNoFloorYd || coreZ >= groundZ)
            return kNotUnder;
        return coreZ + kSwimYd > groundZ ? kUnderShallow : kUnderFloor;
    }

    // Cheap test before the ground lookup: a point set lower by no more than this is on dry ground or close to it.
    constexpr float kLookYd = 0.5f + kSunkYd;

    // The last walk the module started and the last stop it looked at.
    struct Mark
    {
        std::uint32_t kind = kNone;
        std::uint32_t spline = 0; // 0 = the core refused the walk's own path
        float x = 0.0f, y = 0.0f, z = 0.0f; // the end of the walk's own path
        std::uint32_t seen = 0;   // spline of the last stop looked at
        std::uint32_t lineMs = 0; // 0 = no line yet

        // before and after: the spline ids around the launch of the walk's own path.
        void Walk(Kind walk, std::uint32_t before, std::uint32_t after, float endX, float endY, float endZ = 0.0f)
        {
            kind = walk;
            spline = after != before ? after : 0;
            x = endX;
            y = endY;
            z = endZ;
        }

        // True once for each path that has ended.
        bool NewStop(std::uint32_t id, bool ended)
        {
            if (!ended || !id || id == seen)
                return false;
            seen = id;
            return true;
        }

        Stop From(std::uint32_t id, float endX, float endY) const
        {
            if (kind == kNone)
                return kStopOther;
            if (spline && id == spline)
                return kind == kMain ? kStopMain : kStopLand;
            float const dx = endX - x, dy = endY - y;
            if (dx * dx + dy * dy <= kSameEndYd * kSameEndYd)
                return kind == kMain ? kStopMainAgain : kStopLandAgain;
            return kStopOther;
        }

        bool LineDue(std::uint32_t nowMs)
        {
            if (lineMs && nowMs - lineMs < kLineMs)
                return false;
            lineMs = nowMs ? nowMs : 1;
            return true;
        }
    };

    // What PutPathOnFloor did to one path.
    struct Points
    {
        std::uint32_t all = 0, lowered = 0, tooBig = 0, overMagma = 0, shallow = 0;
        std::uint32_t underShallow = 0, underFloor = 0; // main walk only, at any setting
    };

    struct Stats
    {
        std::atomic<std::uint32_t> walks{0}, points{0}, lowered{0}, tooBig{0}, overMagma{0}, shallow{0}, asBefore{0}, noFloor{0};
        std::atomic<std::uint32_t> stops[kStops]{}, high[kStops]{};
        // Under the ground: main walk points, and stops in water.
        std::atomic<std::uint32_t> pointsShallow{0}, pointsFloor{0}, restShallow{0}, restFloor{0}, restWater{0};
    };

    inline Stats& Counters()
    {
        static Stats stats; // T4: locked (atomics)
        return stats;
    }

    inline void Add(std::atomic<std::uint32_t>& n, std::uint32_t by = 1) { n.fetch_add(by, std::memory_order_relaxed); }

    inline void CountPath(Stats& s, Points const& p)
    {
        Add(s.points, p.all);
        Add(s.lowered, p.lowered);
        Add(s.tooBig, p.tooBig);
        Add(s.overMagma, p.overMagma);
        Add(s.shallow, p.shallow);
    }

    inline void CountUnder(Stats& s, Points const& p)
    {
        if (p.underShallow)
            Add(s.pointsShallow, p.underShallow);
        if (p.underFloor)
            Add(s.pointsFloor, p.underFloor);
    }

    // A stop in water less than 2 yd deep, or under a floor over water. True: the bot is under the ground.
    inline bool CountWaterStop(Stats& s, float z, float coreZ, float groundZ)
    {
        if (coreZ >= groundZ || z - groundZ > kNoFloorYd)
            return false;
        Add(s.restWater);
        Under const under = UnderTheGround(z, coreZ, z, groundZ);
        if (under != kNotUnder)
            Add(under == kUnderShallow ? s.restShallow : s.restFloor);
        return under != kNotUnder;
    }

    // The core looks for the ground from 2 yd above the height it is asked for. A bot that sank off a dock is 2 yd under the
    // surface, so the dock is out of that look: ask once more from here. It reaches floors up to 1.6 yd over the surface;
    // off higher ones the stairs rule keeps the bot from sinking. Not for a bot that stands on the bottom in shallow water:
    // a floor over that one is a bridge it wades under.
    constexpr float kLookAgainYd = 1.6f;
    inline bool LookAgain(float z, float coreZ, float groundZ) { return coreZ >= groundZ || groundZ - z > kSunkYd; }

    // over: yards above the module's own floor lookup. True: the bot stands high.
    inline bool CountStop(Stats& s, Stop stop, float over)
    {
        if (stop >= kStops)
            return false;
        if (over > kNoFloorYd)
        {
            Add(s.noFloor);
            return false;
        }
        Add(s.stops[stop]);
        if (over < kHighYd)
            return false;
        Add(s.high[stop]);
        return true;
    }

    // The five-minute line; takes (clears) every counter.
    inline std::string TakeLine(Stats& s, std::uint32_t seconds, std::uint32_t on)
    {
        auto const take = [](std::atomic<std::uint32_t>& n) { return n.exchange(0, std::memory_order_relaxed); };
        std::uint32_t const walks = take(s.walks), points = take(s.points), lowered = take(s.lowered);
        std::uint32_t const tooBig = take(s.tooBig), magma = take(s.overMagma), shallow = take(s.shallow), asBefore = take(s.asBefore);
        char buf[256];
        std::snprintf(buf, sizeof(buf),
            "walks on the floor (%u s, LandWalkFloor %u): short walks %u, points %u, lowered %u, too far down %u, over magma %u, "
            "in shallow water %u, as before %u; high of stops:", seconds, on, walks, points, lowered, tooBig, magma, shallow, asBefore);
        std::string line = buf;
        for (std::uint32_t i = 0; i < kStops; ++i)
        {
            std::uint32_t const high = take(s.high[i]), stops = take(s.stops[i]);
            std::snprintf(buf, sizeof(buf), "%s %s %u of %u", i ? "," : "", Name(static_cast<Stop>(i)), high, stops);
            line += buf;
        }
        std::uint32_t const noFloor = take(s.noFloor), pointsShallow = take(s.pointsShallow), pointsFloor = take(s.pointsFloor);
        std::uint32_t const restShallow = take(s.restShallow), restFloor = take(s.restFloor), restWater = take(s.restWater);
        std::snprintf(buf, sizeof(buf), ", no floor %u; under the ground: main points %u in shallow water, %u under a floor over water, "
            "stops %u and %u of %u", noFloor, pointsShallow, pointsFloor, restShallow, restFloor, restWater);
        return line + buf;
    }
}
}
