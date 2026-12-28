#pragma once

#include <algorithm>
#include <cstdint>

// Which kept routes are dropped after squares of the navmesh were replaced while the server runs (core command
// "mmaps reload", Maps/NavMeshSwap.h). A kept route is a row of points, no polygon references, so it is never unsafe;
// but it may still lead where the old walking map led. Pure: tools/test_nav_swap_route.cpp.
namespace ai::navswap
{
    // A route this close to the square is dropped too: the links over its border are new.
    constexpr float kBorderYd = 5.0f;

    struct Box
    {
        std::uint32_t mapId = 0;
        float minX = 0.0f, maxX = 0.0f, minY = 0.0f, maxY = 0.0f;
    };

    // Whether the step a-b may touch the box, by the step's own box: a long slanted step can be dropped for nothing
    // (one plan more), one that crosses is never missed. A step that changes map counts by its end on the box's map.
    inline bool StepTouches(Box const& box, std::uint32_t mapA, float ax, float ay, std::uint32_t mapB, float bx, float by)
    {
        if (mapA != box.mapId && mapB != box.mapId)
            return false;
        if (mapA != box.mapId)
        {
            ax = bx;
            ay = by;
        }
        else if (mapB != box.mapId)
        {
            bx = ax;
            by = ay;
        }
        return std::min(ax, bx) <= box.maxX + kBorderYd && std::max(ax, bx) >= box.minX - kBorderYd &&
            std::min(ay, by) <= box.maxY + kBorderYd && std::max(ay, by) >= box.minY - kBorderYd;
    }

    // done: how many swaps there were; seen: how many this bot has looked at; kept: how many the list still holds.
    // True: some it never saw have left the list, so nothing can be compared and every route goes.
    inline bool MissedSome(std::uint32_t done, std::uint32_t seen, std::uint32_t kept)
    {
        return done - seen > kept;
    }
}
