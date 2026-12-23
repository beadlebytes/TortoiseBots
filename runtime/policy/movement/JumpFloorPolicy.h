#pragma once

// Pure policy for a jump or knockback that ends far below where it began (no core types, so
// tools/test_jump_floor_policy.cpp builds it standalone).
//
// Stormwind's streets are a WMO deck about 37 yd over the terrain. Where the collision test or the map's floor lookup
// misses the deck, the landing is the terrain under the city: no walkable polygon there, and no way back up. A landing more
// than kMinDropYd below the start is therefore judged, in this order:
//   1. a walkable floor at or just under the point where the jump ended: land on it;
//   2. a walkable polygon right over or under that point, at about the height the jump began at: the jump went through a
//      floor, and the bot belongs back where it began (never up onto that polygon: a wrong hit then costs one jump);
//   3. a walkable polygon at the low landing point: a hill or a ledge, allowed;
//   4. water there: allowed;
//   5. anything else: refused, back where the jump began.
// Rule 2 comes before rule 3 because there are walkable pockets under the city.
// Without a navmesh tile nothing can be judged, and the landing stays as it was.

#include <cstdint>

namespace ai::JumpFloorPolicy
{
    // Up to this far below the start a landing is never judged.
    inline constexpr float kMinDropYd = 5.0f;
    // A landing further below its start than this gets a log line.
    inline constexpr float kLogDropYd = 8.0f;
    // A drop between two updates that no landing explains gets a log line from here.
    inline constexpr float kOtherDropYd = 15.0f;

    // "A polygon at the landing point": this far around it, both ways.
    inline constexpr float kPolygonRangeYd = 2.0f;

    // The floor under a level landing (the arc back at its start height): a box from 2 yd over the start height to 4 yd
    // under it. Narrower than the fall's feet probe, so a jump down an ordinary slope keeps its landing.
    inline constexpr float kLevelProbeDepth = 1.0f;  // the box's centre, below the start height
    inline constexpr float kLevelProbeHeight = 3.0f; // half the box's height
    inline constexpr float kLevelProbeRange = 2.0f;

    // "A floor was passed": its polygon is at most this far from the height the jump began at, up or down, and at most this
    // far to the side. Real falls had it 0.16 to 2.33 yd up and straight above; the lowest deck over a walkway in Stormwind
    // is about 5 yd up. 2 yd to the side would also catch a jump off a ledge.
    inline constexpr float kPassedFloorHeightYd = 4.0f;
    inline constexpr float kPassedFloorSideYd = 0.5f;

    // Water counts from this far under the landing: the surface itself does not read as "in water".
    inline constexpr float kWaterProbeDepth = 1.0f;

    inline constexpr float kGravity = 19.2911f;

    enum class Verdict : std::uint8_t
    {
        Untouched, // not far enough below the start
        NoTile,    // no navmesh here: today's landing
        Floor,     // rule 1
        Through,   // rule 2
        Polygon,   // rule 3
        Water,     // rule 4
        Refuse     // rule 5
    };

    inline char const* Name(Verdict verdict)
    {
        switch (verdict)
        {
            case Verdict::Untouched: return "untouched";
            case Verdict::NoTile: return "notile";
            case Verdict::Floor: return "floor";
            case Verdict::Through: return "through";
            case Verdict::Polygon: return "polygon";
            case Verdict::Water: return "water";
            case Verdict::Refuse: return "refuse";
        }
        return "?";
    }

    struct Facts
    {
        float startZ = 0.0f;
        float landZ = 0.0f;
        bool tile = false;
        bool feetFloor = false;   // a walkable floor at or just under the point where the jump ended
        bool landPolygon = false; // a walkable polygon at the landing point
        bool landWater = false;
        // The walkable polygon found nearest to the point where the jump ended, looked for at the start height.
        bool overFound = false;
        float overZ = 0.0f;
        float overSide = 0.0f; // yards to the side of that point
    };

    inline bool IsJudged(float startZ, float landZ) { return startZ - landZ > kMinDropYd; }

    // The polygon search picks polygons by their bounding box, so it can answer with a point outside the box it was given.
    inline bool FloorPassed(float startZ, float polygonZ, float sideYd)
    {
        float const up = polygonZ - startZ;
        return up <= kPassedFloorHeightYd && up >= -kPassedFloorHeightYd && sideYd <= kPassedFloorSideYd;
    }

    inline Verdict Judge(Facts const& facts)
    {
        if (!IsJudged(facts.startZ, facts.landZ))
            return Verdict::Untouched;
        if (!facts.tile)
            return Verdict::NoTile;
        if (facts.feetFloor)
            return Verdict::Floor;
        if (facts.overFound && FloorPassed(facts.startZ, facts.overZ, facts.overSide))
            return Verdict::Through;
        if (facts.landPolygon)
            return Verdict::Polygon;
        if (facts.landWater)
            return Verdict::Water;
        return Verdict::Refuse;
    }

    // What AiPlayerbot.JumpFloorGuard does with a verdict. Off, every landing stays as it was.
    enum class Act : std::uint8_t
    {
        Keep,
        ToFloor, // land on the floor under the end of the arc
        GoBack   // back to where the jump began, or do not jump at all
    };

    inline char const* Name(Act act)
    {
        switch (act)
        {
            case Act::Keep: return "keep";
            case Act::ToFloor: return "floor";
            case Act::GoBack: return "back";
        }
        return "?";
    }

    // fall: the bot falls from the point where its jump hit something. Its landing already is the floor of rule 1.
    inline Act Decide(bool guard, Verdict verdict, bool fall)
    {
        if (!guard)
            return Act::Keep;
        if (verdict == Verdict::Refuse || verdict == Verdict::Through)
            return Act::GoBack;
        return verdict == Verdict::Floor && !fall ? Act::ToFloor : Act::Keep;
    }

    // Seconds until an arc is back at the height it began at.
    inline float LevelSeconds(float vSpeed) { return vSpeed > 0.0f ? 2.0f * vSpeed / kGravity : 0.0f; }

    // A drop between two updates that no landing explains. Steeper than 45 degrees, so a bot updated seldom that walked down a
    // hill in between does not count.
    inline bool IsSuddenDrop(float lastZ, float nowZ, float movedYd)
    {
        float const drop = lastZ - nowZ;
        return drop > kOtherDropYd && drop > movedYd;
    }
}
