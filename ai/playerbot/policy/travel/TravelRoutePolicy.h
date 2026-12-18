#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ai
{
    // This is deliberately a route preference, not the spline's physical
    // speed. The original Tortoise implementation and current upstream
    // playerbots both divide taxi-path length by (450 * 8): long-distance bots
    // should strongly prefer an available taxi over walking or ocean swimming.
    constexpr float PLAYERBOT_TAXI_ROUTE_DIVISOR = 450.0f * 8.0f;

    inline float GetTaxiRouteCost(float pathDistance)
    {
        return pathDistance > 0.0f ? pathDistance / PLAYERBOT_TAXI_ROUTE_DIVISOR : 0.0f;
    }

    inline float GetWalkTravelTime(float runDistance, float swimDistance,
        float runSpeed, float swimSpeed)
    {
        float const runTime = runDistance > 0.0f && runSpeed > 0.0f
            ? runDistance / runSpeed : 0.0f;
        if (swimDistance <= 0.0f || swimSpeed <= 0.0f)
            return runTime;

        // Short river crossings remain ordinary travel. Sustained swimming is
        // unsafe and highly impractical compared with roads, taxis and boats,
        // but remains available when the graph has no alternative.
        constexpr float SAFE_SWIM_DISTANCE = 120.0f;
        constexpr float LONG_SWIM_COST_MULTIPLIER = 4.0f;
        float const safeSwimDistance = std::min(swimDistance, SAFE_SWIM_DISTANCE);
        float const longSwimDistance = std::max(0.0f, swimDistance - SAFE_SWIM_DISTANCE);
        float const swimTime = safeSwimDistance / swimSpeed +
            longSwimDistance / swimSpeed * LONG_SWIM_COST_MULTIPLIER;
        return runTime + swimTime;
    }

    // Cost multiplier a walking edge gets from the creatures along it: 10% per
    // level a mob exceeds the bot's level by more than 10, 30% per level for
    // the opposite faction's creatures. The three levels are the edge's
    // TravelNodePath::maxLevelCreature entries, in order: [0] creatures hostile
    // to both factions, [1] creatures friendly to Alliance only, [2] creatures
    // friendly to Horde only. An Alliance bot is therefore costed by slot [2]
    // (Horde creatures) and a Horde bot by slot [1] (Alliance creatures).
    inline float GetCreatureLevelRouteModifier(std::uint32_t botLevel, bool botIsAlliance,
        std::uint32_t maxMobLevel, std::uint32_t maxAllianceCreatureLevel, std::uint32_t maxHordeCreatureLevel)
    {
        float modifier = 1.0f;

        int const mobAnnoyance = (static_cast<int>(maxMobLevel) - static_cast<int>(botLevel)) - 10;
        int const factionAnnoyance = botIsAlliance
            ? (static_cast<int>(maxHordeCreatureLevel) - static_cast<int>(botLevel)) - 10
            : (static_cast<int>(maxAllianceCreatureLevel) - static_cast<int>(botLevel)) - 10;

        if (mobAnnoyance > 0)
            modifier += 0.1 * mobAnnoyance;
        if (factionAnnoyance > 0)
            modifier += 0.3 * factionAnnoyance;

        return modifier;
    }

    inline std::uint32_t MixTravelRouteSeed(std::uint32_t value)
    {
        value ^= value >> 16;
        value *= 0x7feb352du;
        value ^= value >> 15;
        value *= 0x846ca68bu;
        value ^= value >> 16;
        return value;
    }

    inline std::uint32_t GetStableTravelSelectionSeed(std::uint32_t partySeed,
        std::uint32_t purpose, std::uint32_t mapId, float x, float y)
    {
        auto quantize = [](float coordinate)
        {
            return static_cast<std::uint32_t>(
                static_cast<std::int32_t>(std::floor(coordinate / 50.0f)));
        };

        std::uint32_t seed = MixTravelRouteSeed(partySeed);
        seed ^= MixTravelRouteSeed(purpose + 0x9e3779b9u);
        seed ^= MixTravelRouteSeed(mapId + 0x85ebca6bu);
        seed ^= MixTravelRouteSeed(quantize(x) + 0xc2b2ae35u);
        seed ^= MixTravelRouteSeed(quantize(y) + 0x27d4eb2fu);
        return MixTravelRouteSeed(seed);
    }

    // Give independent parties different preferences between otherwise
    // comparable graph edges. A 25% ceiling keeps clearly inferior routes out
    // while allowing alternate roads and hubs to win for some parties instead
    // of converging the entire random-bot population on one corridor.
    inline float GetStableRouteCostMultiplier(std::uint32_t partySeed,
        std::uint32_t fromMap, float fromX, float fromY,
        std::uint32_t toMap, float toX, float toY)
    {
        auto quantize = [](float coordinate)
        {
            return static_cast<std::uint32_t>(
                static_cast<std::int32_t>(std::floor(coordinate)));
        };

        std::uint32_t seed = MixTravelRouteSeed(partySeed);
        seed ^= MixTravelRouteSeed(fromMap + 0x9e3779b9u);
        seed ^= MixTravelRouteSeed(quantize(fromX) + 0x85ebca6bu);
        seed ^= MixTravelRouteSeed(quantize(fromY) + 0xc2b2ae35u);
        seed ^= MixTravelRouteSeed(toMap + 0x27d4eb2fu);
        seed ^= MixTravelRouteSeed(quantize(toX) + 0x165667b1u);
        seed ^= MixTravelRouteSeed(quantize(toY) + 0xd3a2646cu);

        return 1.0f + 0.25f * static_cast<float>(seed % 1024u) / 1023.0f;
    }

    // T4c 2 (route-end spikes, AiPlayerbot.RouteEndInAirSkip): a route to a target that hangs in the air of a dungeon
    // can never end. Each end walk asks the navmesh for a path from a node to the target and needs its last point
    // within 2 yd of the target's height (WorldPosition::isPathTo), so with the floor under the target more than a few
    // yards down all five end walks fail, at 35-55 ms each (R119: "formation station" turns of 200-255 ms in
    // Deadmines, a slot 248 yd above Rhahk'Zor's floor). Such a route is refused before the walks. The floor is
    // Map::GetHeight's: with vmap.enableHeight it searches down without limit (GridMap.cpp, "far above floor"), so a
    // target high in the air gets the real floor and a gap, not INVALID_HEIGHT; no floor at all refuses too.
    // kRouteEndInAirGapYd stays well over the 2 yd the walk needs, clear of ledges and jump-downs.
    // Only for a walker (not flying, not on a transport, pathfinding on: those paths are not navmesh walks) and a
    // target out of water (the end walk's water-surface fallback can still reach one in water).
    constexpr float kRouteEndInAirGapYd = 10.0f;

    inline bool RouteEndHangsInAir(bool dungeonMap, bool walker, bool targetInWater, float targetZ, float groundZ,
        float invalidHeight, float gapYd = kRouteEndInAirGapYd)
    {
        if (!dungeonMap || !walker || targetInWater)
            return false;
        return groundZ <= invalidHeight || targetZ - groundZ > gapYd;
    }
}
