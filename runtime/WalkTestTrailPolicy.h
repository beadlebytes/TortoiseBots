#pragma once

// The walk test's finer trail and settable arrival distance (2026-12-27, doorway test: a farmhouse room is about
// 11 yd deep and a walk counted as arrived 12 yd before its goal, with a trail line every 2 s at most).
// AiPlayerbot.TravelWalkTestNearTrailMs / NearTrailYd / ArriveYd / Wake / CleanStart, read at each ".bot walktest start".
//
// Pure: no core includes. Test: tools/test_walktest_trail_policy.cpp.

#include <cstdint>

namespace TortoiseBots
{
namespace WalkTestTrail
{

constexpr float kDefaultArriveYd = 12.0f;
constexpr float kDefaultArriveHeightYd = 10.0f;

struct Settings
{
    uint32_t nearMs = 0;    // 0: no finer trail
    float nearYd = 15.0f;
    float arriveYd = kDefaultArriveYd;
    bool wake = false;      // a bot that has landed at its start takes its next turn at once
    bool cleanStart = false; // each walk begins without the old trip's flight plan, at full health and mana
};

// Values out of range are pulled to the nearest sensible one. A trail step under 50 ms is finer than the server's own
// steps; an arrival distance under 1 yd is nearer than bots stop.
inline Settings Clean(int nearMs, float nearYd, float arriveYd)
{
    Settings s;
    s.nearMs = nearMs <= 0 ? 0u : nearMs < 50 ? 50u : nearMs > 2000 ? 2000u : static_cast<uint32_t>(nearMs);
    s.nearYd = nearYd >= 0.0f ? (nearYd > 100.0f ? 100.0f : nearYd) : 0.0f;
    s.arriveYd = arriveYd >= 1.0f ? (arriveYd > 50.0f ? 50.0f : arriveYd) : arriveYd < 1.0f ? 1.0f : kDefaultArriveYd;
    return s;
}

// A finer trail line is due: near the walk's start or its goal (flat yards) and the last line is nearMs old.
inline bool NearLineDue(Settings const& s, uint32_t sinceLastMs, float fromStartYd, float toGoalYd)
{
    return s.nearMs && sinceLastMs >= s.nearMs && (fromStartYd <= s.nearYd || toGoalYd <= s.nearYd);
}

// Below the default the distance is measured from the bot's centre, so 2 means 2; from the default up it is measured
// from the edge of its body, as it always was.
inline bool FromCentre(Settings const& s) { return s.arriveYd < kDefaultArriveYd; }

// How far above or below the goal still counts: never more than the arrival distance itself.
inline float ArriveHeight(Settings const& s)
{
    return s.arriveYd < kDefaultArriveHeightYd ? s.arriveYd : kDefaultArriveHeightYd;
}

// How far beside the goal the travel action may aim (TravelDestination's radiusMin, 5 yd as a rule, a fixed spot per
// bot and goal). Below the default arrival distance: half of it, so a bot that reaches its own spot is there.
inline float AimRadius(Settings const& s, float standardYd)
{
    return FromCentre(s) && s.arriveYd * 0.5f < standardYd ? s.arriveYd * 0.5f : standardYd;
}

// The height to put a bot at for a listed start. groundFrom(z) is the core's height lookup, which itself starts 2 yd above
// z. At the default arrival distance: the highest ground up to 5.5 yd over the listed z, as it always was. Below it (small
// rooms) that is the floor or beam above the room, so ground more than 1 yd over the listed z is passed over and the
// lookup goes on from lower down. Nothing there: the old rule, for a list that lies under the ground. No ground that fits:
// the listed z. Not covered: a list more than 1 yd under open ground with a cave or cellar below, which finds the cellar.
template <class GroundFrom>
inline float StartHeight(Settings const& s, float listedZ, GroundFrom groundFrom)
{
    if (FromCentre(s))
        for (float const from : { 1.0f, 0.0f, -1.0f })
        {
            float const ground = groundFrom(listedZ + from);
            if (ground > listedZ - 15.0f && ground <= listedZ + 1.0f)
                return ground + 0.5f;
        }
    float const ground = groundFrom(listedZ + 5.0f);
    return ground > listedZ - 15.0f && ground < listedZ + 5.5f ? ground + 0.5f : listedZ;
}

// The age in whole seconds of an answer that can only be asked "are you at least n seconds old?"; kMaxAgeSec or more reads
// kMaxAgeSec.
constexpr uint32_t kMaxAgeSec = 86400;
template <class AtLeast>
inline uint32_t AgeSec(AtLeast atLeast)
{
    uint32_t low = 0, high = kMaxAgeSec;
    while (low < high)
    {
        uint32_t const mid = low + (high - low + 1) / 2;
        if (atLeast(mid))
            low = mid;
        else
            high = mid - 1;
    }
    return low;
}

// The spot a walk aimed at is logged only when a setting differs from the default: the old log stays as it was.
inline bool LogAim(Settings const& s) { return s.nearMs || s.arriveYd != kDefaultArriveYd; }

} // namespace WalkTestTrail
} // namespace TortoiseBots
