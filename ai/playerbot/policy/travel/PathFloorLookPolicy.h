#pragma once

// AiPlayerbot.PathFloorLookUpYd: how far above a path point the search for its floor starts (PutPathOnFloor,
// MovementActions.cpp). The core starts 2 yd above it. A path point lies half a yard over the walking map, so a floor of
// the next storey less than about 2.5 yd over the ground was taken for the floor: the bot walked on the ceiling's planks.
// From 2 on the core's answer stands as it is. Below 2 the core is still asked first; only where it took a floor above the
// lower start is there one more search, by the core's own rule: a building surface under the open ground wins over it.
// GridMap knows no holes in the ground (cave and mine mouths), so ground over the point is no floor while a surface lies under it.
// AiPlayerbot.PathFloorMaxUpYd: the floor found may lie at most this far above the point. Under a wall set into a hill there
// is no building floor, and the core answers the hill's surface, up to 100 yd higher: the bot climbed into the air. Over
// the limit the point keeps its height, the counterpart of the stairs rule for a floor too far down, but only where the
// walking map has a floor at the point. A point on a straight line through an open hill has none and is lifted as before.
// In dungeons it is only counted (the caller's rule).
// Shared by all bots: the settings and the counters are atomics. Tested in tools/test_path_floor_look.cpp.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

namespace ai
{
namespace PathFloorLook
{
    constexpr float kCoreUpYd = 2.0f;    // TerrainInfo::GetHeightStatic starts here
    constexpr float kLeastUpYd = 0.5f;   // lower would miss the floor where the walking map lies under it
    constexpr float kSearchYd = 10000.0f; // down to any depth, as the core's second search
    constexpr float kDownYd = 4.0f;      // a floor farther down is a missed lookup (kMaxWaypointDrop)
    constexpr float kNoHeight = -100000.0f; // at or below: no height (core INVALID_HEIGHT)
    constexpr float kOtherYd = 0.01f;    // answers this near each other are the same

    constexpr float kFarUpYd = 4.0f;     // counted as far up while PathFloorMaxUpYd is 0
    constexpr float kLeastMaxUpYd = 2.5f; // the core looks from 2 yd up: a floor within that is an ordinary answer
    constexpr float kOnMapSideYd = 2.0f; // the walking map's floor lies this near the point, sideways ...
    constexpr float kOnMapUpYd = 2.0f;   // ... and up or down; a path point itself lies half a yard over it
    constexpr std::uint64_t kFarUpLineMs = 60000; // one line with a place in this time, for all bots together

    // Unset, not a number, 0 or less: the core's own height.
    inline float ClampUpYd(float yd)
    {
        if (!(yd > 0.0f))
            return kCoreUpYd;
        return std::min(std::max(yd, kLeastUpYd), kCoreUpYd);
    }

    inline std::atomic<float>& UpYd()
    {
        static std::atomic<float> yd{kCoreUpYd}; // T4: locked (atomic)
        return yd;
    }

    // Unset, not a number, 0 or less: 0, no limit.
    inline float ClampMaxUpYd(float yd)
    {
        return yd > 0.0f ? std::max(yd, kLeastMaxUpYd) : 0.0f;
    }

    inline std::atomic<float>& MaxUpYd()
    {
        static std::atomic<float> yd{0.0f}; // T4: locked (atomic)
        return yd;
    }

    // Does the floor lie too far above the point to be its floor? With no limit set it is only counted.
    inline bool FarUp(float z, float floorZ, float maxUp)
    {
        return floorZ - z > (maxUp > 0.0f ? maxUp : kFarUpYd);
    }

    // Is the walking map's nearest place (this far off the point) a floor of the point? Detour finds places outside its
    // search box too, so the distance is checked here.
    inline bool OnMap(float dx, float dy, float dz)
    {
        return dx * dx + dy * dy <= kOnMapSideYd * kOnMapSideYd && std::fabs(dz) <= kOnMapUpYd;
    }

    // Does a far-up point keep its height?
    inline bool KeepDown(bool onMap, float maxUp, bool dungeon)
    {
        return onMap && maxUp > 0.0f && !dungeon;
    }

    // True for the first caller, then for one caller each kFarUpLineMs. nowMs is a steady clock.
    inline bool TakeFarUpLine(std::atomic<std::uint64_t>& nextMs, std::uint64_t nowMs)
    {
        std::uint64_t next = nextMs.load(std::memory_order_relaxed);
        return nowMs >= next && nextMs.compare_exchange_strong(next, nowMs + kFarUpLineMs, std::memory_order_relaxed);
    }

    inline bool TakeFarUpLine()
    {
        static std::atomic<std::uint64_t> nextMs{0}; // T4: locked (atomic)
        return TakeFarUpLine(nextMs, static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count()));
    }

    struct Answer
    {
        float z = 0.0f;       // where the point goes
        float ground = 0.0f;  // the floor under it, also where water keeps the point off it
        float maxZ = 0.0f;    // the floor, or in water 2 yd under the surface
        bool again = false;   // searched once more
        bool other = false;   // not the core's answer
        float byYd = 0.0f;    // how far from it
    };

    // WorldObject::UpdateAllowedPositionZ for a player.
    inline float Allowed(float z, float maxZ, float ground)
    {
        if (maxZ <= kNoHeight)
            return z;
        return z > maxZ ? maxZ : z < ground ? ground : z;
    }

    // Can a start `up` over the point change the core's floor? Only if it took one over that height.
    inline bool CanDiffer(float z, float up, float coreGround)
    {
        return up < kCoreUpYd && coreGround > z + up;
    }

    // TerrainInfo::GetHeightStatic with a lower start: surface = the highest building surface from there down, mapZ = the
    // open ground, holes not known. kNoHeight or less: none.
    inline float Floor(float z, float up, float surface, float mapZ)
    {
        if (surface > kNoHeight && (mapZ <= kNoHeight || z < mapZ || surface > mapZ))
            return surface;
        return mapZ <= z + up ? mapZ : kNoHeight;
    }

    // coreMaxZ and coreGround: the core's GetWaterOrGroundLevel. openGround(): the open ground alone.
    // surfaceBelow(startZ, dist): the highest building surface from startZ down, kNoHeight or less for none.
    // waterOver(floorZ): 2 yd under the surface if there is water over that floor, else floorZ.
    template <class OpenGround, class SurfaceBelow, class WaterOver>
    Answer Look(float z, float up, float coreMaxZ, float coreGround, OpenGround&& openGround,
        SurfaceBelow&& surfaceBelow, WaterOver&& waterOver)
    {
        Answer a;
        a.z = Allowed(z, coreMaxZ, coreGround);
        a.ground = coreGround;
        a.maxZ = coreMaxZ;
        if (!CanDiffer(z, up, coreGround))
            return a;
        a.again = true;
        float const coreZ = z - a.z > kDownYd ? z : a.z; // as the stairs rule leaves it
        float const floorZ = Floor(z, up, surfaceBelow(z + up, kSearchYd), openGround());
        if (floorZ > kNoHeight) // no floor in reach: the core's stands, or the point would hang under the only floor
        {
            float const maxZ = waterOver(floorZ); // before the reach is judged: deep water keeps the point near its surface
            if (z - maxZ <= kDownYd)
            {
                a.ground = floorZ;
                a.maxZ = maxZ;
                a.z = Allowed(z, maxZ, floorZ);
            }
        }
        a.byYd = std::fabs(a.z - coreZ);
        a.other = a.byYd > kOtherYd;
        return a;
    }

    struct Stats
    {
        std::atomic<std::uint32_t> points{0}, again{0}, other{0}, mostCm{0};
        std::atomic<std::uint32_t> farUp{0}, farUpOnMap{0}, farUpKept{0}, farUpMostCm{0};
        std::atomic<std::uint64_t> ns{0};
    };

    inline Stats& Counters()
    {
        static Stats stats; // T4: locked (atomics)
        return stats;
    }

    inline void Raise(std::atomic<std::uint32_t>& mostCm, float yd)
    {
        std::uint32_t const cm = static_cast<std::uint32_t>(yd * 100.0f + 0.5f);
        std::uint32_t most = mostCm.load(std::memory_order_relaxed);
        while (cm > most && !mostCm.compare_exchange_weak(most, cm, std::memory_order_relaxed)) {}
    }

    // One path's counts; written once, when the path is done. The time covers all of PutPathOnFloor.
    struct PathCount
    {
        Stats& stats;
        std::chrono::steady_clock::time_point const start = std::chrono::steady_clock::now();
        std::uint32_t points = 0, again = 0, other = 0, farUp = 0, farUpOnMap = 0, farUpKept = 0;
        float mostYd = 0.0f, farUpMostYd = 0.0f;

        explicit PathCount(Stats& s) : stats(s) {}
        PathCount(PathCount const&) = delete;
        PathCount& operator=(PathCount const&) = delete;

        void Note(Answer const& a)
        {
            again += a.again;
            other += a.other;
            if (a.other)
                mostYd = std::max(mostYd, a.byYd);
        }

        void NoteFarUp(float byYd, bool onMap, bool kept)
        {
            ++farUp;
            farUpOnMap += onMap;
            farUpKept += kept;
            farUpMostYd = std::max(farUpMostYd, byYd);
        }

        ~PathCount()
        {
            auto const relaxed = std::memory_order_relaxed;
            stats.points.fetch_add(points, relaxed);
            stats.ns.fetch_add(static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - start).count()), relaxed);
            if (again)
                stats.again.fetch_add(again, relaxed);
            if (farUp)
            {
                stats.farUp.fetch_add(farUp, relaxed);
                stats.farUpOnMap.fetch_add(farUpOnMap, relaxed);
                stats.farUpKept.fetch_add(farUpKept, relaxed);
                Raise(stats.farUpMostCm, farUpMostYd);
            }
            if (!other)
                return;
            stats.other.fetch_add(other, relaxed);
            Raise(stats.mostCm, mostYd);
        }
    };

    // The five-minute line; takes (clears) every counter.
    inline std::string TakeLine(Stats& s, std::uint32_t seconds, float up, float maxUp)
    {
        auto const relaxed = std::memory_order_relaxed;
        std::uint32_t const points = s.points.exchange(0, relaxed), again = s.again.exchange(0, relaxed);
        std::uint32_t const other = s.other.exchange(0, relaxed), mostCm = s.mostCm.exchange(0, relaxed);
        std::uint32_t const farUp = s.farUp.exchange(0, relaxed), farUpKept = s.farUpKept.exchange(0, relaxed);
        std::uint32_t const farUpOnMap = s.farUpOnMap.exchange(0, relaxed);
        std::uint32_t const farUpMostCm = s.farUpMostCm.exchange(0, relaxed);
        std::uint64_t const ns = s.ns.exchange(0, relaxed);
        char buf[512];
        std::snprintf(buf, sizeof(buf), "path floor lookups (%u s, PathFloorLookUpYd %.2f): points %u, searched again %u, "
            "other floor %u, at most %.2f yd; %.0f us per 1000 points; far up (PathFloorMaxUpYd %.2f) %u, at most %.2f yd, kept down %u, "
            "on the walking map %u, off it %u", seconds, up, points, again, other, mostCm / 100.0,
            points ? static_cast<double>(ns) / points : 0.0, maxUp, farUp, farUpMostCm / 100.0, farUpKept,
            farUpOnMap, farUp - std::min(farUp, farUpOnMap));
        return buf;
    }
}
}
