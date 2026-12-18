#pragma once

// Follow-spot ground safety shared by every formation (issue #217 and the
// raid ledge guard). A bot's follow spot is derived from the leader's
// position, which says nothing about the floor below it: on a crypt stair a
// missed floor lookup drags the bot into the terrain under the crypt, and at
// a ledge the spot can hang over a drop the leader already walked off.
//
// NearFormation carried three guards for this (stair headroom, a maximum
// ground drop, a line-of-sight check against terrain). The raid formation
// work needs them for every formation, so the decision lives here and the
// callers stay testable in tools/test_raid_follow_formation_policy.cpp.
//
// No core includes.

namespace ai
{
    // A follow spot whose ground is farther than this below the leader is a
    // ledge, a missed floor or a fall, never a step: refuse the spot and let
    // the follow fall back to the leader's own path. Four yards covers the
    // crypt stair's rise between two follower stations and refuses the 8+ yd
    // drops seen at the Jeklik stair and the Arlokk rock.
    constexpr float kFollowSpotMaxGroundDropYd = 4.0f;

    // Map::GetHeight casts its ray downward from z + 2. A spot behind a
    // leader walking downhill sits above the leader's own elevation, so the
    // search must start with headroom or it starts underneath the steps and
    // misses the floor structure.
    constexpr float kFollowSpotStairHeadroomYd = 4.0f;

    // Pure decision: is the ground below the spot a drop the leader is not
    // standing on? `leadZ` is the leader's (or formation center's) elevation,
    // `groundZ` the floor found below the spot. INVALID_HEIGHT and NaN never
    // count as a drop: a missed lookup is handled by the headroom and the
    // vertical clamp, not by refusing the spot.
    inline bool FollowSpotGroundRejected(float leadZ, float groundZ)
    {
        if (groundZ != groundZ || leadZ != leadZ)
            return false;
        if (groundZ <= -100000.0f)
            return false;
        return groundZ < leadZ - kFollowSpotMaxGroundDropYd;
    }

    // T4c 2b (AiPlayerbot.FormationSlotFloorCheck): a dungeon formation slot far above or below its leader. Without the
    // raid wedge (the live conf) the chaos formation takes the slot's height from UpdateAllowedPositionZ; a slot point
    // outside the cave walls has no vmap floor under it, and the core then falls back to the terrain height map, the
    // outdoor land above the instance (R119 Deadmines: a slot at z 302 over Rhahk'Zor's floor at 54, so formation
    // station walked five failed route ends of 35-55 ms each). The decision:
    //   Keep:   the slot is within the window of the leader's height (every normal slot; no floor read is needed);
    //   Snap:   the floor read under the slot from the leader's height is within the window: the slot goes there;
    //   Leader: neither: the slot is the leader's own spot.
    // `groundZ` is Map::GetHeight at the slot's x, y from leadZ + kFollowSpotStairHeadroomYd; with vmap.enableHeight it
    // searches without limit, so it may return a floor far away, which the window refuses. NaN keeps the slot.
    constexpr float kFollowSlotFloorWindowYd = 10.0f;

    enum class FollowSlotFloor
    {
        Keep,
        Snap,
        Leader,
    };

    inline bool FollowSlotFarFromLeader(float leadZ, float slotZ, float windowYd = kFollowSlotFloorWindowYd)
    {
        if (leadZ != leadZ || slotZ != slotZ)
            return false;
        float const gap = slotZ > leadZ ? slotZ - leadZ : leadZ - slotZ;
        return gap > windowYd;
    }

    inline FollowSlotFloor PlanFollowSlotFloor(float leadZ, float slotZ, float groundZ,
        float windowYd = kFollowSlotFloorWindowYd)
    {
        if (!FollowSlotFarFromLeader(leadZ, slotZ, windowYd))
            return FollowSlotFloor::Keep;
        if (groundZ == groundZ && groundZ > -100000.0f)
        {
            float const gap = groundZ > leadZ ? groundZ - leadZ : leadZ - groundZ;
            if (gap <= windowYd)
                return FollowSlotFloor::Snap;
        }
        return FollowSlotFloor::Leader;
    }
}
