#pragma once

// Pure policy for a jump or knockback that ends far below where it began (no core types, so
// tools/test_jump_floor_policy.cpp builds it standalone).
//
// Stormwind's streets are a WMO deck about 37 yd over the terrain. Where the collision test or the map's floor lookup
// misses the deck, the landing is the terrain under the city: no walkable polygon there, and no way back up. A landing more
// than kMinDropYd below the start is therefore judged, in this order:
//   1. a walkable floor at or just under the point where the jump ended: land on it;
//   2. a walkable polygon at the low landing point: a hill or a ledge, allowed;
//   3. water there: allowed;
//   4. anything else: refused, the bot belongs back where the jump began.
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

    // Water counts from this far under the landing: the surface itself does not read as "in water".
    inline constexpr float kWaterProbeDepth = 1.0f;

    inline constexpr float kGravity = 19.2911f;

    enum class Verdict : std::uint8_t
    {
        Untouched, // not far enough below the start
        NoTile,    // no navmesh here: today's landing
        Floor,     // rule 1
        Polygon,   // rule 2
        Water,     // rule 3
        Refuse     // rule 4
    };

    inline char const* Name(Verdict verdict)
    {
        switch (verdict)
        {
            case Verdict::Untouched: return "untouched";
            case Verdict::NoTile: return "notile";
            case Verdict::Floor: return "floor";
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
    };

    inline bool IsJudged(float startZ, float landZ) { return startZ - landZ > kMinDropYd; }

    inline Verdict Judge(Facts const& facts)
    {
        if (!IsJudged(facts.startZ, facts.landZ))
            return Verdict::Untouched;
        if (!facts.tile)
            return Verdict::NoTile;
        if (facts.feetFloor)
            return Verdict::Floor;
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
        if (verdict == Verdict::Refuse)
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
