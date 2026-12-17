#pragma once

#include <cstdint>

#include "DeathClusterPolicy.h"

// A point nobody can walk to stays out of the pick for a while.
//
// Fishing points sit on the water, so the pick cannot ask the navmesh whether
// they are reachable (TravelMeshSieveApplies). At Iceflow Lake every Dun Morogh
// fishing point lies on the lake: bots walked out onto an ice floe with a boat
// on it, found no path off it and piled up there, 143 bots in a day, each one
// picking the same lake again after its rescue. Algaz Station in Loch Modan
// does the same with its upper terrace and the hand-in NPCs standing on it
// (generic rpg errands): 141 bots in a day.
//
// The first failed walk to a point only notes it; the second, from any bot,
// refuses the point for half an hour and everything within the radius around it,
// so one bot wedged in an unrelated pocket cannot close a lake by itself.
//
// Pure rules over the death-spot slots (DeathClusterPolicy.h): TravelMgr owns
// the two shared lists, the move-failure branch notes, the pick only asks.
namespace ai
{
    // 64 (was 32): quest and grind spawns share the lists with the fishing points now (2026-12-16).
    std::uint32_t const kUnreachablePointSlots = 64;

    std::uint32_t const kUnreachableNotedMs = 10u * 60u * 1000u;

    std::uint32_t const kUnreachableRefusedMs = 30u * 60u * 1000u;

    float const kUnreachableRadiusYd = 15.0f;

    // Whether a travel purpose takes this memory: the purposes with many
    // interchangeable points, where another point is always a fair pick.
    // Quest objectives and grind spots too (2026-12-16, Hatecrest: naga spawned
    // in a cave whose navmesh is a sealed island; bots walked onto the hill
    // above them, again and again). Quest givers and takers are one NPC each
    // and stay out.
    inline bool PurposeRemembersUnreachablePoints(bool fishing, bool genericRpg, bool questObjectiveOrGrind = false)
    {
        return fishing || genericRpg || questObjectiveOrGrind;
    }

    // A navmesh island under or apart from the mesh a bot can walk: the core
    // answers NORMAL but snaps the end onto the nearest reachable poly, so the
    // raw path ends well away from the target in the plane, or well above it
    // (Hatecrest: the last point on the hilltop at the target's x,y, 29 yd up).
    // A last point below the target is not one: a target in mid-water over a
    // floor poly ends there. Judge the raw core path, not a shortened route.
    // One reachable case fits too: a spawn whose DB z is sunk over 5 yd under
    // the floor (the core snaps the end up onto it). Both callers ask only after
    // a failed trip, and refusing such a point then is acceptable (wow review).
    float const kNavIslandGapYd = 10.0f;
    float const kNavIslandRiseYd = 5.0f;
    inline bool PathEndsOffNavIsland(bool normalPath, float lastGap2dYd, float lastAboveTargetYd)
    {
        return normalPath && (lastGap2dYd > kNavIslandGapYd || lastAboveTargetYd > kNavIslandRiseYd);
    }

    // The walk test asks from A, the walkable mesh a test starts from (rerun 2026-12-16: the hops had put
    // the Hatecrest bots on the cave roof over B, an island of its own, so the bot's own path never
    // matched). From A a NORMAL answer is judged as above; an INCOMPLETE one only when its last point gets
    // within 30 yd of B in the plane: a partial path that ran out of search nodes or corridor polys ends
    // somewhere along a long way, far from B, and is no island (wow review).
    float const kNavIslandPartialNearYd = 30.0f;
    inline bool NavIslandFromStart(bool normalPath, bool incompletePath, float lastGap2dYd, float lastAboveTargetYd)
    {
        if (normalPath)
            return PathEndsOffNavIsland(true, lastGap2dYd, lastAboveTargetYd);
        if (incompletePath && lastGap2dYd <= kNavIslandPartialNearYd)
            return PathEndsOffNavIsland(true, lastGap2dYd, lastAboveTargetYd);
        return false;
    }

    // Whether a failed trip notes its point. NOPATH only for fishing and generic
    // rpg: it also comes from a start off the mesh or a smooth path past 256
    // points (0.5-2 km), from wherever the bot stood at the second retry, and a
    // quest objective often has one cluster, which a shared 30 min refusal of
    // 15 yd would close for every bot. Quest objectives and grind spots are
    // noted on the island signature only (wow review).
    inline bool ShouldNoteUnreachablePoint(bool noPath, bool navIsland, bool fishingOrGenericRpg, bool questObjectiveOrGrind)
    {
        if (noPath)
            return fishingOrGenericRpg;
        return navIsland && (fishingOrGenericRpg || questObjectiveOrGrind);
    }

    // Records one failed walk. True when the point is refused from now on.
    inline bool NoteUnreachablePoint(DeathAvoidSpot* noted, DeathAvoidSpot* refused, std::uint32_t mapId,
        float x, float y, std::uint32_t nowMs)
    {
        if (IsDeathPositionAvoided(mapId, x, y, nowMs, refused, kUnreachablePointSlots))
            return true;
        if (IsDeathPositionAvoided(mapId, x, y, nowMs, noted, kUnreachablePointSlots))
        {
            AddDeathAvoidSpot(refused, kUnreachablePointSlots, mapId, x, y, nowMs, kUnreachableRefusedMs, kUnreachableRadiusYd);
            return true;
        }
        AddDeathAvoidSpot(noted, kUnreachablePointSlots, mapId, x, y, nowMs, kUnreachableNotedMs, kUnreachableRadiusYd);
        return false;
    }
}
