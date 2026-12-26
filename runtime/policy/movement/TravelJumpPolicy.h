#pragma once

// R7 J1 travel-jump bursts (AiPlayerbot.TravelJump, default 0): pure policy, no
// core types, so tools/test_travel_jump_policy.cpp builds it standalone.
//
// Some bots (a stable guid hash, TravelJumpJumpyShare) jump while they travel
// near a player, in short bursts: after 60-120 s of running with the gate open,
// a 3-5 s burst of forward jumps with 100-500 ms of running between them. A
// mounted bot under TravelJumpMountedChain jumps again on the landing itself.
// Burst state is per bot (BurstState, held by the bot's own AI value); only the
// config and the minute counters are shared, and those are atomics.

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace ai::TravelJumpPolicy
{
    // ---- who jumps --------------------------------------------------------

    inline std::uint64_t Mix(std::uint64_t x)
    {
        // splitmix64 finaliser: guids are sequential, so hash before the share cut.
        x += 0x9E3779B97F4A7C15ull;
        x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
        x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
        return x ^ (x >> 31);
    }

    // share is per 10000 (2500 = 25%). The same bot every session.
    inline bool IsJumpy(std::uint64_t guid, std::uint32_t sharePer10k)
    {
        if (sharePer10k >= 10000)
            return true;
        return (Mix(guid) % 10000u) < sharePer10k;
    }

    // The old non-combat random-jump roll (JumpNoCombatChance) as a stable per-bot
    // trait: salted so it is independent of IsJumpy, checked live by the trigger.
    inline bool InRandomJumpShare(std::uint64_t guid, float chance)
    {
        if (chance >= 1.0f)
            return true;
        if (chance <= 0.0f)
            return false;
        return (Mix(guid ^ 0x52414E444A554D50ull) % 10000u) < static_cast<std::uint32_t>(chance * 10000.0f);
    }

    // lo..hi inclusive from a random roll; hi < lo gives lo.
    inline std::uint32_t Pick(std::uint32_t lo, std::uint32_t hi, std::uint32_t roll)
    {
        if (hi <= lo)
            return lo;
        return lo + roll % (hi - lo + 1);
    }

    // getMSTime wraps: "at" has come once the signed difference is not negative.
    inline bool Reached(std::uint32_t nowMs, std::uint32_t atMs)
    {
        return static_cast<std::int32_t>(nowMs - atMs) >= 0;
    }

    inline std::uint32_t Until(std::uint32_t nowMs, std::uint32_t atMs)
    {
        return Reached(nowMs, atMs) ? 0u : atMs - nowMs;
    }

    // ---- straight ahead ---------------------------------------------------

    constexpr float kFootMinAheadYd = 8.0f;
    constexpr float kMountedExtraYd = 3.0f;
    constexpr float kMaxAngleDeg = 15.0f;

    // The next path point (dx, dy from the bot) is at least minDist away and
    // within kMaxAngleDeg of the facing. A corner skips that one jump.
    inline bool StraightAhead(float facing, float dx, float dy, float minDist)
    {
        float const dist = std::sqrt(dx * dx + dy * dy);
        if (dist < minDist)
            return false;
        float diff = std::atan2(dy, dx) - facing;
        float const pi = 3.14159265358979f;
        while (diff > pi)
            diff -= 2.0f * pi;
        while (diff < -pi)
            diff += 2.0f * pi;
        return std::fabs(diff) <= kMaxAngleDeg * pi / 180.0f;
    }

    inline float MinAheadYd(bool mounted, float jumpLengthYd)
    {
        return mounted ? std::max(kFootMinAheadYd, jumpLengthYd + kMountedExtraYd) : kFootMinAheadYd;
    }

    // ---- gate -------------------------------------------------------------

    enum Stop : int
    {
        StopWater = 0,
        StopCombat,
        StopNoPlayer,
        StopNotMoving,
        StopTransport,
        StopOther, // dead, out of world, map not allowed, not jumpy any more, walking
        StopCount
    };

    inline char const* StopName(int s)
    {
        static char const* const names[StopCount] = {"water", "combat", "noPlayer", "notMoving", "transport", "other"};
        return s >= 0 && s < StopCount ? names[s] : "?";
    }

    struct GateFacts
    {
        bool alive = true;
        bool jumpy = true;
        bool mapAllowed = true;
        bool walking = false;
        bool combat = false;
        bool water = false;     // swimming or standing in water
        bool transport = false; // on a transport or taxi
        bool playerNear = true;
        bool moving = true;
    };

    // -1 when the gate is open, else the Stop that closes it (first that fails).
    inline int GateStop(GateFacts const& f)
    {
        if (!f.alive || !f.jumpy || !f.mapAllowed || f.walking)
            return StopOther;
        if (f.combat)
            return StopCombat;
        if (f.transport)
            return StopTransport;
        if (f.water)
            return StopWater;
        if (!f.playerNear)
            return StopNoPlayer;
        if (!f.moving)
            return StopNotMoving;
        return -1;
    }

    // The same gate on a landing, where the bot always stands still.
    inline int LandingStop(GateFacts f)
    {
        f.moving = true;
        return GateStop(f);
    }

    // ---- the turn in the air (TravelJumpTurnShare) --------------------------

    struct Point
    {
        float x, y, z;
    };

    // Fall acceleration the jump code uses (JumpAction::CalculateJumpParameters).
    constexpr float kGravityYd = 19.29f;
    constexpr float kFullTurn = 6.2831853f;
    constexpr std::uint32_t kSpinLeadMs = 100;  // straight ahead this long after take-off
    constexpr std::uint32_t kSpinTailMs = 100;  // and again this long before landing
    constexpr std::uint32_t kSpinStepMs = 100;  // one facing update per step
    constexpr std::uint32_t kSpinMinAirMs = 500; // a shorter jump has no room for a turn
    constexpr std::uint32_t kSpinMaxAirMs = 3000;

    // What a jump does in the air with TravelJumpTurnStyle 1.
    enum Turn : int
    {
        TurnNone = 0, // looks ahead
        TurnSmall,    // out to one side and back
        TurnBack,     // round until its back is ahead, and part of the way back again
        TurnTwirl,    // round and round, short of the full circle
        TurnKinds
    };

    // Why a TurnBack or a TurnTwirl became a small turn. They land turned and run back onto the route in a curve.
    enum Drop : int
    {
        DropRunStyle = 0, // the curve needs ShowJumpRunStyle 2
        DropMounted,
        DropShort,        // not enough time in the air at the top speed
        DropBend,         // the route is not straight for long enough after the landing
        DropBlocked,      // the walking map has no free way along the curve
        DropHeight,       // up or down on the curve
        DropCount
    };

    // A turn of style 1 is drawn at take-off as a line through these: this far round, this long after take-off.
    struct Knot
    {
        std::uint32_t ms = 0;
        float rad = 0.0f;
    };

    constexpr float kDeg = kFullTurn / 360.0f;
    constexpr float kSmallMinDeg = 10.0f;
    constexpr float kStepDeg = 30.0f;            // no two steps of a turn much further apart
    constexpr std::uint32_t kSpinMinStepMs = 25;
    constexpr std::uint32_t kLateMs = 50;        // a step can come a server update late
    constexpr std::uint32_t kBigLeadMs = 50;     // a TurnBack or TurnTwirl starts this long after take-off
    constexpr std::uint32_t kBigMinAirMs = 780;
    constexpr float kBackMinDeg = 150.0f, kBackMaxDeg = 180.0f;
    constexpr float kLandMinDeg = 40.0f, kLandMaxDeg = 70.0f; // off the route at the landing

    // One full turn during one jump, or a turn of style 1 (knotCount > 0). The jump itself (its direction, speed and
    // landing) is not changed: only where the bot looks while it is in the air.
    struct Spin
    {
        bool on = false;
        bool done = false;             // the last step (facing home again) was sent
        float homeO = 0.0f;            // facing at take-off
        float dir = 1.0f;              // 1 = left, -1 = right
        Point from{0.0f, 0.0f, 0.0f};  // take-off
        Point land{0.0f, 0.0f, 0.0f};  // planned landing
        float cosA = 1.0f, sinA = 0.0f, hSpeed = 0.0f, vSpeed = 0.0f;
        std::uint32_t takeoffMs = 0;
        std::uint32_t airMs = 0;
        std::uint32_t nextAtMs = 0;
        Knot knots[4];
        int knotCount = 0;             // 0 = the full turn
        std::uint32_t lastMs = 0;      // the last step, after take-off (style 1)
        bool turned = false;           // it lands turned, the landing is its last step
        bool curved = false;           // and it ran on along its curve
    };

    // Time in the air by the arc itself, not by the jump timer (that one waits up to
    // two server updates longer). dist: take-off to landing, flat. 0 = no usable arc.
    inline std::uint32_t AirMs(float dist, float hSpeed, float vSpeed)
    {
        float const sec = hSpeed > 0.1f ? dist / hSpeed : 2.0f * vSpeed / kGravityYd;
        if (!(sec > 0.0f))
            return 0;
        return std::min(static_cast<std::uint32_t>(sec * 1000.0f), kSpinMaxAirMs);
    }

    // Sets up the turn of a jump that just started. False (and off) when the jump is
    // too short. The caller has filled in every field above takeoffMs.
    inline bool StartSpin(Spin& s, std::uint32_t nowMs)
    {
        float const dx = s.land.x - s.from.x, dy = s.land.y - s.from.y;
        s.takeoffMs = nowMs;
        s.airMs = AirMs(std::sqrt(dx * dx + dy * dy), s.hSpeed, s.vSpeed);
        s.nextAtMs = nowMs + kSpinLeadMs;
        s.done = false;
        s.knotCount = 0;
        s.lastMs = 0;
        s.turned = s.curved = false;
        s.on = s.airMs >= kSpinMinAirMs;
        return s.on;
    }

    // How far round a turn of style 1 is by now, without its direction.
    inline float Turned(Spin const& s, std::uint32_t elapsedMs)
    {
        if (elapsedMs <= s.knots[0].ms)
            return s.knots[0].rad;
        for (int i = 1; i < s.knotCount; ++i)
        {
            Knot const& a = s.knots[i - 1];
            Knot const& b = s.knots[i];
            if (elapsedMs < b.ms)
                return a.rad + (b.rad - a.rad) * static_cast<float>(elapsedMs - a.ms) / static_cast<float>(b.ms - a.ms);
        }
        return s.knots[s.knotCount - 1].rad;
    }

    // When the step after this moment is due, after take-off: 100 ms or 30 degrees on, and always at a knot.
    inline std::uint32_t NextStepMs(Spin const& s, std::uint32_t elapsedMs)
    {
        for (int i = 1; i < s.knotCount; ++i)
        {
            Knot const& a = s.knots[i - 1];
            Knot const& b = s.knots[i];
            if (elapsedMs >= b.ms)
                continue;
            float const perMs = std::fabs(b.rad - a.rad) / static_cast<float>(std::max(b.ms - a.ms, 1u));
            std::uint32_t step = kSpinStepMs;
            if (perMs * static_cast<float>(kSpinStepMs) > kStepDeg * kDeg)
                step = std::max(static_cast<std::uint32_t>(kStepDeg * kDeg / perMs), kSpinMinStepMs);
            return std::min(std::max(elapsedMs, a.ms) + step, b.ms);
        }
        return elapsedMs;
    }

    // Turns the started full turn into a small one: out in the first half, back in the second, home again 100 ms before
    // landing. part 0..1 picks the size, from 10 degrees to maxDeg or as far as the top speed allows.
    inline void MakeSmall(Spin& s, float part, float maxDeg, float degPerSec)
    {
        std::uint32_t const end = s.airMs - kSpinTailMs, mid = (kSpinLeadMs + end) / 2;
        // the largest swing can go out a server update late, and the way back must still keep to the speed
        float const cap = degPerSec * static_cast<float>(mid - kSpinLeadMs - kLateMs) / 1000.0f;
        float const most = std::min(maxDeg, cap), least = std::min(kSmallMinDeg, most);
        s.knots[0] = {kSpinLeadMs, 0.0f};
        s.knots[1] = {mid, (least + (most - least) * part) * kDeg};
        s.knots[2] = {end, 0.0f};
        s.knotCount = 3;
        s.nextAtMs = s.takeoffMs + NextStepMs(s, kSpinLeadMs);
    }

    // Turns the started full turn into a TurnBack that lands landRad off the route, on the side it turned to. bendRad: the
    // route after the landing against the facing at take-off. part 0..1 picks how far round. False: no time for it.
    inline bool MakeBack(Spin& s, float part, float landRad, float bendRad, float degPerSec)
    {
        if (s.airMs < kBigMinAirMs)
            return false;
        float const perMs = degPerSec * kDeg / 1000.0f, end = landRad + s.dir * bendRad;
        // a moment with the back ahead, so that a late step there does not have to be made up for
        float const most = std::min(kBackMaxDeg * kDeg, (perMs * static_cast<float>(s.airMs - kBigLeadMs - kLateMs - 2) + end) / 2.0f);
        float const least = kBackMinDeg * kDeg;
        if (most < least)
            return false;
        float const peak = least + (most - least) * part;
        s.knots[0] = {kBigLeadMs, 0.0f};
        s.knots[1] = {kBigLeadMs + static_cast<std::uint32_t>(std::ceil(peak / perMs)), peak};
        s.knots[2] = {s.airMs - static_cast<std::uint32_t>(std::ceil((peak - end) / perMs)), peak};
        s.knots[3] = {s.airMs, end};
        s.knotCount = 4;
        s.turned = true;
        s.nextAtMs = s.takeoffMs + NextStepMs(s, kBigLeadMs);
        return true;
    }

    // The same for a TurnTwirl. It lands short of the full circle, so on the other side; landRad is set to how far.
    inline bool MakeTwirl(Spin& s, float part, float& landRad, float bendRad, float degPerSec)
    {
        if (s.airMs < kBigMinAirMs)
            return false;
        float const round = kFullTurn + s.dir * bendRad;
        float const least = std::max(kLandMinDeg * kDeg, round - degPerSec * kDeg / 1000.0f * static_cast<float>(s.airMs - kBigLeadMs));
        float const most = kLandMaxDeg * kDeg;
        if (least > most)
            return false;
        landRad = least + (most - least) * part;
        s.knots[0] = {kBigLeadMs, 0.0f};
        s.knots[1] = {s.airMs, round - landRad};
        s.knotCount = 2;
        s.turned = true;
        s.nextAtMs = s.takeoffMs + NextStepMs(s, kBigLeadMs);
        return true;
    }

    // Every step that mattered was sent. A turned one ends with the landing itself.
    inline bool Whole(Spin const& s)
    {
        return s.turned ? s.lastMs + kSpinStepMs + kLateMs >= s.airMs : s.done;
    }

    // ---- the curve after a turned landing ---------------------------------

    constexpr float kJoinYd = 5.0f;     // it is back on the route this far on
    constexpr float kAheadYd = 2.0f;    // and bends toward the point this far ahead of the bot
    constexpr int kCurvePoints = 8;
    constexpr float kCurveSideYd = 0.25f; // route points up to here beside the line are straight
    constexpr float kCurveBendDeg = 5.0f; // and the route may lead this far off the jump
    constexpr float kCurveUpYd = 1.0f;
    constexpr float kCurveLateYd = 1.2f;    // a late landing comes down this much further on at most: 170 ms on foot
    constexpr float kCurveOffYd = 0.15f;    // and this far beside the line of the route

    // Whether the route points up to the join lie on the line from the landing to it. heading: where that leads.
    inline bool CurveRoute(Point const& land, std::vector<Point> const& route, std::size_t upTo, Point const& join, float homeO,
        float& heading, float& bendRad)
    {
        float const dx = join.x - land.x, dy = join.y - land.y, yd = std::sqrt(dx * dx + dy * dy);
        if (yd < kJoinYd * 0.9f)
            return false;
        for (std::size_t i = 0; i < upTo && i < route.size(); ++i)
            if (std::fabs((route[i].x - land.x) * dy - (route[i].y - land.y) * dx) / yd > kCurveSideYd)
                return false;
        heading = std::atan2(dy, dx);
        bendRad = std::remainder(heading - homeO, kFullTurn);
        return std::fabs(bendRad) <= kCurveBendDeg * kDeg;
    }

    // The points of the curve after the landing, the join last. Its first piece leads offRad to the left of heading
    // (negative: right), so that is how the bot lands.
    inline std::vector<Point> Curve(Point const& land, Point const& join, float heading, float offRad)
    {
        // toward the point ahead a little steeper than offRad: the first piece already bends back
        float const t1 = 1.0f / kCurvePoints;
        float const share = t1 * t1 * std::hypot(join.x - land.x, join.y - land.y) / (2.0f * t1 * (1.0f - t1) * kAheadYd);
        float const toward = heading + offRad + std::asin(share * std::sin(offRad));
        float const cx = land.x + kAheadYd * std::cos(toward), cy = land.y + kAheadYd * std::sin(toward);
        std::vector<Point> out;
        for (int i = 1; i <= kCurvePoints; ++i)
        {
            float const t = static_cast<float>(i) * t1, a = (1.0f - t) * (1.0f - t), b = 2.0f * t * (1.0f - t), c = t * t;
            out.push_back({a * land.x + b * cx + c * join.x, a * land.y + b * cy + c * join.y, land.z + (join.z - land.z) * t});
        }
        return out;
    }

    // The way on from a turned landing: out gets the curve from where the bot came down to the same point of the route, and
    // the route from there. It leads off the way it was planned to, also after a late landing, which is further along the
    // flight. way: the planned landing, its curve and the route after it. False: too far from the plan for a curve.
    inline bool LandOnCurve(std::vector<Point> const& way, float heading, float offRad, Point const& at, std::vector<Point>& out)
    {
        if (way.size() <= static_cast<std::size_t>(kCurvePoints))
            return false;
        Point const& land = way[0];
        float const c = std::cos(heading), n = std::sin(heading);
        auto const along = [&](Point const& p) { return (p.x - land.x) * c + (p.y - land.y) * n; };
        float const late = along(at), beside = (at.y - land.y) * c - (at.x - land.x) * n;
        if (late < -0.1f || late > kCurveLateYd + 0.01f || std::fabs(beside) > kCurveOffYd)
            return false;
        std::vector<Point> curve = Curve(at, way[kCurvePoints], heading, offRad);
        for (Point& p : curve) // the floor as it was found at take-off
        {
            float const yd = along(p);
            for (int i = 1; i <= kCurvePoints; ++i)
            {
                float const a = along(way[i - 1]), b = along(way[i]);
                if (yd > b && i < kCurvePoints)
                    continue;
                float const part = b - a > 0.01f ? std::min(std::max((yd - a) / (b - a), 0.0f), 1.0f) : 1.0f;
                p.z = way[i - 1].z + (way[i].z - way[i - 1].z) * part;
                break;
            }
        }
        curve.insert(curve.end(), way.begin() + kCurvePoints + 1, way.end());
        out.swap(curve);
        return true;
    }

    // The next turn mostly goes the other way. roll 0..9999.
    inline float NextDir(float last, std::uint32_t otherWayPer10k, std::uint32_t roll)
    {
        return roll < otherWayPer10k ? -last : last;
    }

    // Facing this long after take-off, 0..2 pi. By the clock, not by the step count:
    // a late step catches up, and the turn always ends facing home.
    inline float SpinFacing(Spin const& s, std::uint32_t elapsedMs)
    {
        if (s.knotCount)
        {
            float turned = Turned(s, elapsedMs);
            // the largest swing is always shown, also when its step came late
            if (s.knotCount > 2 && s.lastMs < s.knots[1].ms && s.knots[1].ms <= elapsedMs)
                turned = s.knots[1].rad;
            float o = std::fmod(s.homeO + s.dir * turned, kFullTurn);
            if (o < 0.0f)
                o += kFullTurn;
            return o;
        }
        std::uint32_t const end = s.airMs - kSpinTailMs;
        if (elapsedMs <= kSpinLeadMs || elapsedMs >= end)
            return s.homeO;
        float const part = static_cast<float>(elapsedMs - kSpinLeadMs) / static_cast<float>(end - kSpinLeadMs);
        float o = std::fmod(s.homeO + s.dir * kFullTurn * part, kFullTurn);
        if (o < 0.0f)
            o += kFullTurn;
        return o;
    }

    // Where the jump is this long after take-off: on its arc, never past the landing
    // and, on the way down, never below it.
    inline Point SpinPlace(Spin const& s, std::uint32_t elapsedMs)
    {
        float const t = static_cast<float>(std::min(elapsedMs, s.airMs)) / 1000.0f;
        Point p;
        p.x = s.from.x + s.cosA * s.hSpeed * t;
        p.y = s.from.y + s.sinA * s.hSpeed * t;
        p.z = s.from.z + s.vSpeed * t - 0.5f * kGravityYd * t * t;
        if (t * kGravityYd > s.vSpeed)
            p.z = std::max(p.z, s.land.z);
        return p;
    }

    // A step is due now. Once the arc has ended the landing step is next.
    inline bool SpinDue(Spin const& s, std::uint32_t nowMs)
    {
        return s.on && !s.done && Reached(nowMs, s.nextAtMs) && !Reached(nowMs, s.takeoffMs + s.airMs);
    }

    // After a step was sent: when the next one is due, or done.
    inline void SpinStepped(Spin& s, std::uint32_t nowMs)
    {
        if (s.knotCount)
        {
            std::uint32_t const elapsed = nowMs - s.takeoffMs;
            bool const late = s.lastMs < s.knots[1].ms && s.knots[1].ms < elapsed;
            s.lastMs = elapsed;
            if (elapsed >= s.knots[s.knotCount - 1].ms && !late)
                s.done = true;
            else if (elapsed >= s.knots[s.knotCount - 1].ms) // this one showed the swing, the way home is still to come
                s.nextAtMs = nowMs + kSpinMinStepMs;
            else
                s.nextAtMs = s.takeoffMs + NextStepMs(s, elapsed);
            return;
        }
        std::uint32_t const end = s.takeoffMs + s.airMs - kSpinTailMs;
        if (Reached(nowMs, end))
            s.done = true;
        else
            s.nextAtMs = nowMs + std::min(kSpinStepMs, Until(nowMs, end));
    }

    // ---- per-bot state ----------------------------------------------------

    struct BurstState
    {
        // gate clock (runs only while the gate is seen open)
        std::uint32_t lastOpenMs = 0;  // when the gate was last seen open (0 = never)
        std::uint32_t openMs = 0;      // gate-open time banked toward the next burst
        std::uint32_t dueAfterMs = 0;  // bank needed for the next burst (0 = not picked yet)
        // burst
        bool inBurst = false;
        bool mounted = false;
        std::uint32_t burstEndMs = 0;
        std::uint32_t nextJumpAtMs = 0;
        std::uint32_t landAtMs = 0;    // when the jump in the air lands (0 = not known yet)
        std::uint32_t jumps = 0;
        // the travel path kept across the jump
        bool pathSaved = false;
        std::uint32_t mapId = 0;
        std::vector<Point> points;
        Spin spin; // the turn of the jump in the air
        std::vector<Point> curve; // after a turned one: the planned landing, the curve and the route from there
        float curveO = 0.0f, curveOff = 0.0f; // the way of the route there, and how far off it lands (left positive)
        // route searches after a burst are counted until this (10 s after its end)
        std::uint32_t recentUntilMs = 0;
    };

    // A turn gap longer than this means the gate was not watched: bank nothing.
    constexpr std::uint32_t kMaxClockStepMs = 5000;
    constexpr std::uint32_t kRecentAfterBurstMs = 10000;

    // Banks gate-open time; true when the next burst is due. dueMs is the
    // bank wanted, picked by the caller from BurstEveryMin/MaxSec when 0.
    inline bool AdvanceClock(BurstState& s, std::uint32_t nowMs, bool gateOpen)
    {
        if (!gateOpen)
        {
            s.lastOpenMs = 0;
            return false;
        }
        if (s.lastOpenMs)
        {
            std::uint32_t const step = nowMs - s.lastOpenMs;
            if (step <= kMaxClockStepMs)
                s.openMs += step;
        }
        s.lastOpenMs = nowMs ? nowMs : 1;
        return s.dueAfterMs && s.openMs >= s.dueAfterMs;
    }

    inline void StartBurst(BurstState& s, std::uint32_t nowMs, bool mounted, std::uint32_t burstMs)
    {
        s.inBurst = true;
        s.mounted = mounted;
        s.burstEndMs = nowMs + burstMs;
        s.nextJumpAtMs = nowMs;
        s.landAtMs = 0;
        s.jumps = 0;
        s.spin.on = false;
        s.openMs = 0;
        s.dueAfterMs = 0; // the caller picks the next one
        s.recentUntilMs = s.burstEndMs + kRecentAfterBurstMs;
    }

    inline void EndBurst(BurstState& s, std::uint32_t nowMs)
    {
        s.inBurst = false;
        s.landAtMs = 0;
        s.pathSaved = false;
        s.points.clear();
        s.spin.on = false;
        s.lastOpenMs = 0;
        s.recentUntilMs = nowMs + kRecentAfterBurstMs;
    }

    // How soon the bot looks again when the moment is due now, or not known yet.
    constexpr std::uint32_t kTurnPollMs = 50;

    // The wait until the bot's next turn. The engine is held to the end of the
    // burst through the AI delay (delayMs), but the bot itself must be back for
    // the landing, the next jump and the burst's end: waiting out delayMs left it
    // standing about 2 s after each jump. Only ever shortens delayMs.
    inline std::uint32_t TurnWaitMs(BurstState const& s, std::uint32_t nowMs, bool airborne, std::uint32_t delayMs)
    {
        if (!s.inBurst)
            return delayMs;
        std::uint32_t wait = 0;
        if (airborne)
        {
            // The landing step lands once the jump time is past, not on it.
            if (s.landAtMs)
                wait = Until(nowMs, s.landAtMs + 1);
            // ... and back for each step of the turn in the air.
            // The take-off may still be ahead (ShowJumpLeadMs).
            if (s.spin.on && !s.spin.done && !Reached(nowMs, s.spin.takeoffMs + s.spin.airMs))
            {
                std::uint32_t const step = Until(nowMs, s.spin.nextAtMs);
                wait = s.landAtMs ? std::min(wait, step) : step;
            }
        }
        else
            wait = std::min(Until(nowMs, s.nextJumpAtMs), Until(nowMs, s.burstEndMs));
        return std::min(delayMs, wait ? wait : kTurnPollMs);
    }

    // ---- config (re-read live on `.reload config`) -------------------------

    struct Config
    {
        std::atomic<bool> on{false};
        std::atomic<bool> mountedChain{false};
        std::atomic<std::uint32_t> sharePer10k{2500};
        std::atomic<std::uint32_t> everyMinMs{60000};
        std::atomic<std::uint32_t> everyMaxMs{120000};
        std::atomic<std::uint32_t> burstMinMs{3000};
        std::atomic<std::uint32_t> burstMaxMs{5000};
        std::atomic<std::uint32_t> gapMinMs{100};
        std::atomic<std::uint32_t> gapMaxMs{500};
        std::atomic<std::uint32_t> turnSharePer10k{0};
        std::atomic<std::uint32_t> turnStyle{0};
        std::atomic<std::uint32_t> kindPer10k[TurnKinds]; // the mix of style 1
        std::atomic<std::uint32_t> smallMaxDeg{60};
        std::atomic<std::uint32_t> maxDegPerSec{400};
        std::atomic<std::uint32_t> otherWayPer10k{7000};

        Config()
        {
            kindPer10k[TurnNone].store(3000, std::memory_order_relaxed);
            kindPer10k[TurnSmall].store(5000, std::memory_order_relaxed);
            kindPer10k[TurnBack].store(1000, std::memory_order_relaxed);
            kindPer10k[TurnTwirl].store(1000, std::memory_order_relaxed);
        }
    };

    // The kind of the next turn from a roll. Shares that do not add up to 1 are scaled; all 0 = no turns.
    inline Turn PickTurn(Config const& c, std::uint32_t roll)
    {
        std::uint32_t total = 0;
        for (auto const& k : c.kindPer10k)
            total += k.load(std::memory_order_relaxed);
        if (!total)
            return TurnNone;
        std::uint32_t at = roll % total;
        for (int i = 0; i < TurnKinds; ++i)
        {
            std::uint32_t const k = c.kindPer10k[i].load(std::memory_order_relaxed);
            if (at < k)
                return static_cast<Turn>(i);
            at -= k;
        }
        return TurnNone;
    }

    inline Config& Cfg()
    {
        static Config c;
        return c;
    }

    // One key (name without "AiPlayerbot.TravelJump") from its text. False
    // for an unknown key or an empty value.
    inline bool ApplyKey(Config& c, std::string const& suffix, std::string const& value)
    {
        if (value.empty())
            return false;
        long const n = std::atol(value.c_str());
        std::uint32_t const u = n > 0 ? static_cast<std::uint32_t>(n) : 0u;
        if (suffix.empty())
            c.on.store(n != 0);
        else if (suffix == "MountedChain")
            c.mountedChain.store(n != 0);
        else if (suffix == "TurnStyle")
            c.turnStyle.store(std::min(u, 1u));
        else if (suffix == "TurnSmallMaxDeg")
            c.smallMaxDeg.store(std::min(std::max(u, 10u), 120u));
        else if (suffix == "TurnMaxDegPerSec")
            c.maxDegPerSec.store(std::min(std::max(u, 100u), 1000u));
        else if (suffix == "JumpyShare" || suffix == "TurnShare" || suffix == "TurnNoneShare" || suffix == "TurnSmallShare" ||
            suffix == "TurnBackShare" || suffix == "TurnTwirlShare" || suffix == "TurnOtherWayShare")
        {
            double const share = std::atof(value.c_str());
            double const clamped = share < 0.0 ? 0.0 : share > 1.0 ? 1.0 : share;
            (suffix == "TurnShare" ? c.turnSharePer10k : suffix == "TurnNoneShare" ? c.kindPer10k[TurnNone] :
                suffix == "TurnSmallShare" ? c.kindPer10k[TurnSmall] : suffix == "TurnBackShare" ? c.kindPer10k[TurnBack] :
                suffix == "TurnTwirlShare" ? c.kindPer10k[TurnTwirl] : suffix == "TurnOtherWayShare" ? c.otherWayPer10k : c.sharePer10k)
                .store(static_cast<std::uint32_t>(clamped * 10000.0 + 0.5));
        }
        else if (suffix == "BurstEveryMinSec")
            c.everyMinMs.store(u * 1000u);
        else if (suffix == "BurstEveryMaxSec")
            c.everyMaxMs.store(u * 1000u);
        else if (suffix == "BurstMinMs")
            c.burstMinMs.store(u);
        else if (suffix == "BurstMaxMs")
            c.burstMaxMs.store(u);
        else if (suffix == "GapMinMs")
            c.gapMinMs.store(u);
        else if (suffix == "GapMaxMs")
            c.gapMaxMs.store(u);
        else
            return false;
        return true;
    }

    // ---- minute counters ----------------------------------------------------

    // 10 ms buckets to 2 s, then one overflow bucket, and the real longest value.
    struct Hist
    {
        static constexpr std::uint32_t kStepMs = 10;
        static constexpr std::uint32_t kBuckets = 201;
        std::atomic<std::uint32_t> b[kBuckets];
        std::atomic<std::uint32_t> maxMs{0};

        Hist()
        {
            for (auto& x : b)
                x.store(0, std::memory_order_relaxed);
        }

        void Add(std::uint32_t ms)
        {
            std::uint32_t seen = maxMs.load(std::memory_order_relaxed);
            while (seen < ms && !maxMs.compare_exchange_weak(seen, ms, std::memory_order_relaxed))
            {
            }
            std::uint32_t const i = std::min(ms / kStepMs, kBuckets - 1);
            b[i].fetch_add(1, std::memory_order_relaxed);
        }

        // Takes the counts and clears them (the minute line's window). Returns the
        // longest value added in the window, 0 when there was none.
        std::uint32_t Take(std::uint32_t (&out)[kBuckets])
        {
            for (std::uint32_t i = 0; i < kBuckets; ++i)
                out[i] = b[i].exchange(0, std::memory_order_relaxed);
            return maxMs.exchange(0, std::memory_order_relaxed);
        }

        // The bucket's upper edge at percentile p (0-100); 0 when empty. 2010 means
        // "2 s or more": the line's max says how long it really was.
        static std::uint32_t Percentile(std::uint32_t const (&c)[kBuckets], std::uint32_t p)
        {
            std::uint64_t total = 0;
            for (std::uint32_t v : c)
                total += v;
            if (!total)
                return 0;
            std::uint64_t const want = (total * p + 99) / 100;
            std::uint64_t seen = 0;
            for (std::uint32_t i = 0; i < kBuckets; ++i)
            {
                seen += c[i];
                if (seen >= want && c[i])
                    return (i + 1) * kStepMs;
            }
            return kBuckets * kStepMs;
        }
    };

    struct Stats
    {
        std::atomic<std::uint32_t> burstsFoot{0};
        std::atomic<std::uint32_t> burstsMounted{0};
        std::atomic<std::uint32_t> jumps{0};
        std::atomic<std::uint32_t> stops[StopCount];
        std::atomic<std::uint32_t> cornerSkips{0};
        std::atomic<std::uint32_t> idleJumps{0};    // old jumps of a bot that stands about: should be 0
        std::atomic<std::uint32_t> fightJumps{0};   // the same, but its own state is combat: around a fight
        std::atomic<std::uint32_t> resumesFailed{0}; // landed, but the kept path could not be re-launched
        std::atomic<std::uint32_t> repaths{0};      // route searches while a burst ran
        std::atomic<std::uint32_t> repathsAfter{0}; // and up to 10 s after it (mostly the bot's next trip)
        std::atomic<std::uint32_t> turns{0};         // jumps that started a turn in the air
        std::atomic<std::uint32_t> turnSteps{0};     // facing updates sent for them
        std::atomic<std::uint32_t> turnsUnfinished{0}; // landed before the last step (the bot's turn came late)
        std::atomic<std::uint32_t> turnsCut{0};      // the jump itself was replaced (knockback, teleport)
        std::atomic<std::uint32_t> turnsOff{0};      // landed over 1 yd from the plan, or not facing home
        std::atomic<std::uint32_t> kinds[TurnKinds]; // jumps of style 1 by what they did in the air
        std::atomic<std::uint32_t> drops[DropCount]; // drawn as TurnBack or TurnTwirl, made small
        std::atomic<std::uint32_t> curvesLost{0};    // landed turned, but could not run on along the curve
        Hist landToNext; // mounted chain: landing -> next jump
        Hist resumeGap;  // landing -> travel path re-launched

        Stats()
        {
            for (auto& s : stops)
                s.store(0, std::memory_order_relaxed);
            for (auto& k : kinds)
                k.store(0, std::memory_order_relaxed);
            for (auto& d : drops)
                d.store(0, std::memory_order_relaxed);
        }
    };

    inline Stats& Counters()
    {
        static Stats s;
        return s;
    }

    inline void Count(std::atomic<std::uint32_t>& c)
    {
        c.fetch_add(1, std::memory_order_relaxed);
    }

    // A travel route search that no cache answered: the jumps' own fault only while
    // the burst runs, so the time after it is counted apart.
    inline void NoteRepath(Stats& st, BurstState const& s, std::uint32_t nowMs)
    {
        if (s.inBurst)
            Count(st.repaths);
        else if (s.recentUntilMs && !Reached(nowMs, s.recentUntilMs))
            Count(st.repathsAfter);
    }

    // The minute line; takes (clears) every counter.
    inline std::string TakeLine(Stats& s)
    {
        std::uint32_t const foot = s.burstsFoot.exchange(0, std::memory_order_relaxed);
        std::uint32_t const mounted = s.burstsMounted.exchange(0, std::memory_order_relaxed);
        std::uint32_t const jumps = s.jumps.exchange(0, std::memory_order_relaxed);
        std::uint32_t stops[StopCount];
        for (int i = 0; i < StopCount; ++i)
            stops[i] = s.stops[i].exchange(0, std::memory_order_relaxed);
        std::uint32_t const corners = s.cornerSkips.exchange(0, std::memory_order_relaxed);
        std::uint32_t const idle = s.idleJumps.exchange(0, std::memory_order_relaxed);
        std::uint32_t const fight = s.fightJumps.exchange(0, std::memory_order_relaxed);
        std::uint32_t const failed = s.resumesFailed.exchange(0, std::memory_order_relaxed);
        std::uint32_t const repaths = s.repaths.exchange(0, std::memory_order_relaxed);
        std::uint32_t const after = s.repathsAfter.exchange(0, std::memory_order_relaxed);
        std::uint32_t const turns = s.turns.exchange(0, std::memory_order_relaxed);
        std::uint32_t const turnSteps = s.turnSteps.exchange(0, std::memory_order_relaxed);
        std::uint32_t const unfinished = s.turnsUnfinished.exchange(0, std::memory_order_relaxed);
        std::uint32_t const cut = s.turnsCut.exchange(0, std::memory_order_relaxed);
        std::uint32_t const off = s.turnsOff.exchange(0, std::memory_order_relaxed);
        std::uint32_t land[Hist::kBuckets];
        std::uint32_t gap[Hist::kBuckets];
        std::uint32_t const landMax = s.landToNext.Take(land);
        std::uint32_t const gapMax = s.resumeGap.Take(gap);

        std::uint32_t kinds[TurnKinds];
        for (int i = 0; i < TurnKinds; ++i)
            kinds[i] = s.kinds[i].exchange(0, std::memory_order_relaxed);
        std::uint32_t drops[DropCount];
        for (int i = 0; i < DropCount; ++i)
            drops[i] = s.drops[i].exchange(0, std::memory_order_relaxed);
        std::uint32_t const lost = s.curvesLost.exchange(0, std::memory_order_relaxed);

        char buf[1280];
        std::snprintf(buf, sizeof(buf),
            "TRAVELJUMP bursts %u (foot %u, mounted %u) jumps %u | ended early: water %u, combat %u, noPlayer %u, "
            "notMoving %u, transport %u, other %u | corner skips %u | idleJumps %u, fightJumps %u | landing->next jump p50/p95/max %u/%u/%u ms "
            "(mounted) | resume gap p50/p95/max %u/%u/%u ms, failed %u, repaths %u (after the burst %u) | "
            "air turns %u (steps %u, unfinished %u, cut %u, landed off %u) | mix: none %u, small %u, back %u, twirl %u "
            "(made small: runStyle %u, mounted %u, short %u, bend %u, blocked %u, height %u), curves lost %u",
            foot + mounted, foot, mounted, jumps, stops[StopWater], stops[StopCombat], stops[StopNoPlayer],
            stops[StopNotMoving], stops[StopTransport], stops[StopOther], corners, idle, fight,
            Hist::Percentile(land, 50), Hist::Percentile(land, 95), landMax, Hist::Percentile(gap, 50),
            Hist::Percentile(gap, 95), gapMax, failed, repaths, after, turns, turnSteps, unfinished, cut, off,
            kinds[TurnNone], kinds[TurnSmall], kinds[TurnBack], kinds[TurnTwirl], drops[DropRunStyle], drops[DropMounted],
            drops[DropShort], drops[DropBend], drops[DropBlocked], drops[DropHeight], lost);
        return buf;
    }
}
