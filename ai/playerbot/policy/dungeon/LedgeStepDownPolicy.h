#pragma once
#include <cmath>
#include <cstdint>
#include <vector>

// Pure policy for stepping a bot off a cut-off platform inside a dungeon.
//
// Dungeon navmeshes have islands: raised daises, ledges and roofs that the
// mesh does not connect to the floor around them (Uldaman's Hall of the
// Keepers has 17 of them, about 4 yd above the floor). A bot that lands on one
// (a summon, a teleport, a jump) gets only a partial path to its target, and
// the partial end lies about a yard from where it stands. The core's chase
// and follow stand still on such a path in sight of the target, the module's
// MoveTo walks the yard and stops, and the bot waited out the whole fight.
// A player simply steps off the edge, so the bot does too: it looks for floor
// a few yards towards its target and a few yards lower that really is walkable
// navmesh (not lava, slime or a hole next to the floor) with a complete path
// to the target, and moves there without the navmesh in two legs: flat out
// over the edge at its own height, then down, so it never cuts through the
// platform it stands on.
//
// The geometry (candidates, height band, the order of the checks) is decided
// here and tested on its own; the map queries are callbacks.

namespace ai
{
    struct LedgePoint
    {
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;
    };

    // How far a selection got, the furthest stage any candidate reached (the
    // safedrop log line's result). The order is the order of the checks, so a
    // larger value is a candidate that got further.
    enum class SafeDropResult
    {
        None = 0, // no floor 2 yd or more below within reach: nothing to log
        TooHigh,  // floor only lower than the drop limit
        LowHp,    // the projected fall damage would leave the bot under 50% HP
        Hazard,   // lava, slime or an AoE hazard at the landing
        Wall,     // no way out over the edge, or the line is blocked
        NoPath,   // no complete navmesh path from the landing to the goal
        NoMesh,   // the path starts off the landing point (snapped elsewhere)
        Longer,   // the drop and the path after it are not shorter than the walk
        Mobs,     // an unpulled hostile within its aggro radius + 5 yd of the landing
        Done      // a drop was chosen
    };

    inline char const* SafeDropResultName(SafeDropResult result)
    {
        switch (result)
        {
            case SafeDropResult::None: return "none";
            case SafeDropResult::TooHigh: return "toohigh";
            case SafeDropResult::LowHp: return "lowhp";
            case SafeDropResult::Hazard: return "hazard";
            case SafeDropResult::Wall: return "wall";
            case SafeDropResult::NoPath: return "nopath";
            case SafeDropResult::NoMesh: return "nomesh";
            case SafeDropResult::Longer: return "longer";
            case SafeDropResult::Mobs: return "mobs";
            case SafeDropResult::Done: return "done";
        }
        return "none";
    }

    struct LedgeStepDownChoice
    {
        bool valid = false;
        LedgePoint point; // the landing point on the floor
        LedgePoint edge;  // out over the edge, at the bot's own height
        // For the safedrop log line: the furthest stage reached and the
        // candidate that reached it (point/edge are that candidate's when not
        // valid; edge is the bot's own spot before the edge was found).
        SafeDropResult result = SafeDropResult::None;
        float dropYd = 0.0f;
        float hpAfterPct = 1.0f;  // projected, 0-1
        float pathAfterYd = 0.0f; // the leg over the edge plus the path from the landing
        uint32_t landingMobs = 0;
        bool los = false;         // both legs had a clear line
    };

    // What the navmesh says about a path from a landing point to the target:
    // whether it is complete (PATHFIND_NORMAL), and the point the path really
    // starts from. The core snaps a start up to 5 yd sideways and 3 yd up to
    // the nearest walkable polygon, so a NORMAL path alone does not prove the
    // landing point is walkable.
    struct LedgePathProbe
    {
        bool normal = false;
        bool hasStart = false;
        LedgePoint start;
        float length = 0.0f; // along the path's points (the safe drop's shortcut test)
    };

    // Candidate floor points lie this far from the bot horizontally: the
    // outer ring clears a dais of Uldaman's size (about 8 x 8 yd) from its
    // middle, the inner ring catches a narrow ledge whose far side is wall.
    static float const kLedgeStepOuterRadius = 8.0f;
    static float const kLedgeStepInnerRadius = 5.0f;
    // A step of less than 2 yd is one the navmesh would have climbed (its
    // WMO step is 1.2 yd) or the same platform; more than 8 yd is a fall that
    // hurts and is no longer "stepping off".
    static float const kLedgeStepMinDrop = 2.0f;
    static float const kLedgeStepMaxDrop = 8.0f;
    // The partial path makes no headway when it ends this close to the bot.
    static float const kLedgeNoHeadwayYards = 2.0f;
    // The landing point is on the navmesh when the path from it starts this
    // close to it (horizontally / vertically).
    static float const kLedgeMeshSnapHorizontal = 1.0f;
    static float const kLedgeMeshSnapVertical = 1.5f;
    // The edge search samples the ground every half yard along the way out and
    // steps half a yard past the first sample that is a drop, to clear the lip.
    static float const kLedgeEdgeSampleStep = 0.5f;
    static float const kLedgeEdgeOvershoot = 0.5f;
    // Ground that rises more than this above the bot on the way out is a wall
    // or a higher step, not an edge.
    static float const kLedgeEdgeMaxRise = 1.0f;

    // Safe drop (H6, Jeff 2026-12-20/21; AiPlayerbot.DungeonSafeDropYd, 0 =
    // off and everything above stays as it was). Players drop off a ship deck
    // or a ledge onto the floor below instead of walking the long way round;
    // with the setting on, a bot does too, downward only:
    // - the drop may be up to the setting (capped at kSafeDropMaxSettingYd)
    //   instead of 8 yd, and the floor is searched 16, 12, 8 and 5 yd out;
    // - a drop over the core's no-damage height (Player::HandleFall: none
    //   under 14.57 yd, then (0.018 x height - 0.2426) x max HP) only when the
    //   bot keeps 50% HP or more after it;
    // - no hostile, alive, not-in-combat creature within its own aggro radius
    //   + 5 yd of the landing (the caller counts them);
    // - besides "stuck on an island", a shortcut trigger: the goal is more than
    //   4 yd lower and the navmesh walk is more than twice the straight line or
    //   more than 40 yd longer than it; the drop is taken only when the leg
    //   over the edge plus the path from the landing is shorter than the walk.
    static float const kSafeDropMaxSettingYd = 40.0f;
    static float const kSafeDropRadii[] = { 16.0f, 12.0f, 8.0f, 5.0f };
    static float const kSafeDropNoDamageYd = 14.57f;
    static float const kSafeDropMinHpAfter = 0.5f;
    static float const kSafeDropGoalBelowYd = 4.0f;
    static float const kSafeDropDetourFactor = 2.0f;
    static float const kSafeDropDetourExtraYd = 40.0f;
    static float const kSafeDropLandingMobMarginYd = 5.0f;
    // With the safe drop on, the low line check runs at chest height (bot z +
    // 1.5) instead of half a yard: a ship rail or a knee wall that a player
    // hops over is not a wall; a wall still blocks at chest and eye height.
    static float const kSafeDropChestRayYd = 1.5f;
    // The landing grid search: aggro radius 18 yd at equal level, +1 yd a
    // level the mob is above the bot, capped at 25 levels, + the 5 yd margin.
    static float const kSafeDropLandingSearchYd = 48.0f;
    // The shortcut probe runs at most this often per action of a bot.
    static uint32_t const kSafeDropProbeIntervalMs = 3000;
    // Failed probes in the log: the first 50, then every 100th (all bots).
    static uint64_t const kSafeDropLogFirst = 50;
    static uint64_t const kSafeDropLogEvery = 100;

    // The limits one selection runs under. Default: today's step-down.
    struct LedgeStepDownLimits
    {
        float maxDrop = kLedgeStepMaxDrop;
        bool safeDrop = false;
    };

    // The limits for the setting: 0 or less is off (today's 8 yd cap); on, the
    // drop limit is the setting, at least 8 yd and at most 40.
    inline LedgeStepDownLimits LedgeLimitsFor(float safeDropSettingYd)
    {
        LedgeStepDownLimits limits;
        if (!(safeDropSettingYd > 0.0f))
            return limits;
        limits.safeDrop = true;
        limits.maxDrop = std::fmin(std::fmax(safeDropSettingYd, kLedgeStepMaxDrop), kSafeDropMaxSettingYd);
        return limits;
    }

    // The fall damage the core would deal for this height, as a share of max
    // HP (Rate.Damage.Fall 1, no Safe Fall or damage-taken auras counted).
    inline float ProjectedFallDamagePct(float dropYd)
    {
        if (dropYd < kSafeDropNoDamageYd)
            return 0.0f;
        float const pct = 0.018f * dropYd - 0.2426f;
        return pct < 0.0f ? 0.0f : pct > 1.0f ? 1.0f : pct;
    }

    // A drop that deals no damage is always fine; one that does, only when the
    // bot keeps 50% HP or more. hpPct: current HP / max HP (0-1).
    inline bool SafeDropHpOk(float hpPct, float dropYd)
    {
        float const damage = ProjectedFallDamagePct(dropYd);
        return damage <= 0.0f || hpPct - damage >= kSafeDropMinHpAfter - 0.0001f;
    }

    // The shortcut trigger: in a dungeon, not being hit, the goal more than
    // 4 yd below the bot, and a complete walk that is a detour (more than
    // twice the straight distance, or more than 40 yd longer than it).
    inline bool UseSafeDropShortcut(bool inDungeon, bool beingHit, float botZ, float goalZ, bool pathComplete,
        float pathYd, float straightYd)
    {
        if (!inDungeon || beingHit || !pathComplete || botZ - goalZ <= kSafeDropGoalBelowYd)
            return false;
        return pathYd > kSafeDropDetourFactor * straightYd || pathYd > straightYd + kSafeDropDetourExtraYd;
    }

    // An unpulled hostile counts when the landing lies within its aggro radius
    // + 5 yd (distance from the creature to the landing point).
    inline bool SafeDropLandingMobCounts(float distanceToLandingYd, float aggroRadiusYd)
    {
        return distanceToLandingYd <= aggroRadiusYd + kSafeDropLandingMobMarginYd;
    }

    inline bool SafeDropFailLogged(uint64_t n)
    {
        return n >= 1 && (n <= kSafeDropLogFirst || n % kSafeDropLogEvery == 0);
    }

    // Probe pacing, per action of a bot (reach and follow each keep a clock):
    // only after the bot has stood within a yard for kLedgeStandStillMs, then
    // at most once per kLedgeProbeIntervalMs. After kLedgeMaxAttempts probes
    // that found no floor, or kLedgeMaxSteps launched steps (something keeps
    // putting the bot back up, e.g. a jump), for one target: nothing for
    // kLedgeGiveUpMs.
    static uint32_t const kLedgeStandStillMs = 2000;
    static uint32_t const kLedgeProbeIntervalMs = 3000;
    static uint32_t const kLedgeMaxAttempts = 3;
    static uint32_t const kLedgeMaxSteps = 3;
    static uint32_t const kLedgeGiveUpMs = 30000;

    inline float LedgeHorizontalDistance(LedgePoint const& a, LedgePoint const& b)
    {
        float const dx = a.x - b.x;
        float const dy = a.y - b.y;
        return std::sqrt(dx * dx + dy * dy);
    }

    // Only inside a dungeon or raid (the owner's choice), only on a partial
    // path that ends within kLedgeNoHeadwayYards of the bot, and never while
    // something is hitting the bot (stepping away would drag the fight).
    inline bool UseLedgeStepDown(bool inDungeon, bool pathIncomplete, float partialEndDistance, bool beingHit)
    {
        return inDungeon && pathIncomplete && !beingHit && partialEndDistance <= kLedgeNoHeadwayYards;
    }

    // The outer search radius under these limits.
    inline float LedgeOuterRadius(LedgeStepDownLimits const& limits)
    {
        return limits.safeDrop ? kSafeDropRadii[0] : kLedgeStepOuterRadius;
    }

    // The point lies in the search ring: within the outer radius horizontally
    // and not under the bot's feet.
    inline bool LedgeInRing(LedgePoint const& bot, LedgePoint const& point, LedgeStepDownLimits const& limits)
    {
        float const horizontal = LedgeHorizontalDistance(bot, point);
        return horizontal >= 1.0f && horizontal <= LedgeOuterRadius(limits) + 0.5f;
    }

    // A floor point the bot may step down to: in the ring, and 2 yd to the
    // drop limit below it.
    inline bool IsLedgeStepDownPoint(LedgePoint const& bot, LedgePoint const& point, LedgeStepDownLimits const& limits)
    {
        if (!LedgeInRing(bot, point, limits))
            return false;

        float const drop = bot.z - point.z;
        return drop >= kLedgeStepMinDrop && drop <= limits.maxDrop;
    }

    // Today's step-down: within 8 yd horizontally, 2-8 yd below.
    inline bool IsLedgeStepDownPoint(LedgePoint const& bot, LedgePoint const& point)
    {
        return IsLedgeStepDownPoint(bot, point, LedgeStepDownLimits());
    }

    // The path from the landing point starts on the point itself, not on a
    // polygon the core snapped to from a lava pool, a slime pool or a hole.
    inline bool LedgeLandingOnMesh(LedgePoint const& landing, LedgePoint const& pathStart)
    {
        return LedgeHorizontalDistance(landing, pathStart) <= kLedgeMeshSnapHorizontal &&
            std::fabs(landing.z - pathStart.z) <= kLedgeMeshSnapVertical;
    }

    // The point out over the edge, at the bot's height, on the way from the
    // bot to `landing`: half a yard past the first ground sample (every half
    // yard) that lies kLedgeStepMinDrop or more below the bot, or straight
    // above the landing point when no sample before it does. False when a
    // sample on the way has no ground or rises over kLedgeEdgeMaxRise above
    // the bot (a wall, a higher step): that way out is not a ledge.
    template <typename GroundFn>
    inline bool LedgeEdgePoint(LedgePoint const& bot, LedgePoint const& landing, GroundFn groundAt, LedgePoint& edge)
    {
        float const horizontal = LedgeHorizontalDistance(bot, landing);
        if (horizontal < 1.0f)
            return false;

        float const ux = (landing.x - bot.x) / horizontal;
        float const uy = (landing.y - bot.y) / horizontal;
        float edgeDistance = horizontal;
        for (float d = kLedgeEdgeSampleStep; d < horizontal; d += kLedgeEdgeSampleStep)
        {
            float groundZ = 0.0f;
            if (!groundAt(bot.x + ux * d, bot.y + uy * d, bot.z, groundZ))
                return false;
            if (groundZ > bot.z + kLedgeEdgeMaxRise)
                return false;
            if (bot.z - groundZ >= kLedgeStepMinDrop)
            {
                edgeDistance = std::fmin(d + kLedgeEdgeOvershoot, horizontal);
                break;
            }
        }

        edge.x = bot.x + ux * edgeDistance;
        edge.y = bot.y + uy * edgeDistance;
        edge.z = bot.z;
        return true;
    }

    // Candidate (x, y) points, best first: straight towards the target, then
    // fanning out 30, 60 and 90 degrees to either side, outer ring before
    // inner ring (8 and 5 yd; with the safe drop on, 16, 12, 8 and 5 yd). z is
    // the bot's own height; the caller replaces it with the ground height
    // found under the point.
    inline std::vector<LedgePoint> LedgeStepDownCandidates(LedgePoint const& bot, LedgePoint const& target,
        LedgeStepDownLimits const& limits)
    {
        float const dx = target.x - bot.x;
        float const dy = target.y - bot.y;
        float const bearing = (dx * dx + dy * dy) > 0.0001f ? std::atan2(dy, dx) : 0.0f;
        float const step = 3.14159265f / 6.0f;
        float const offsets[] = { 0.0f, step, -step, 2.0f * step, -2.0f * step, 3.0f * step, -3.0f * step };
        float const islandRadii[] = { kLedgeStepOuterRadius, kLedgeStepInnerRadius };
        float const* radii = limits.safeDrop ? kSafeDropRadii : islandRadii;
        size_t const radiusCount = limits.safeDrop ? sizeof(kSafeDropRadii) / sizeof(kSafeDropRadii[0]) : 2;

        std::vector<LedgePoint> candidates;
        candidates.reserve(radiusCount * 7);
        for (size_t r = 0; r < radiusCount; ++r)
        {
            for (float const offset : offsets)
            {
                LedgePoint point;
                point.x = bot.x + radii[r] * std::cos(bearing + offset);
                point.y = bot.y + radii[r] * std::sin(bearing + offset);
                point.z = bot.z;
                candidates.push_back(point);
            }
        }
        return candidates;
    }

    inline std::vector<LedgePoint> LedgeStepDownCandidates(LedgePoint const& bot, LedgePoint const& target)
    {
        return LedgeStepDownCandidates(bot, target, LedgeStepDownLimits());
    }

    // What one selection runs under. pathBeforeYd > 0 is the shortcut mode:
    // the bot has a complete walk of that length, and a drop is taken only
    // when the leg over the edge plus the path from the landing is shorter.
    struct LedgeDropInputs
    {
        LedgeStepDownLimits limits;
        float hpPct = 1.0f;       // current HP / max HP (0-1)
        float pathBeforeYd = 0.0f;
    };

    // The first candidate, in LedgeStepDownCandidates order, that passes, in
    // this order (cheapest first, each failure moves on to the next candidate):
    // - ground under it (`groundAt(x, y, z, outZ)`, false = no valid height),
    // - in the ring and 2 yd or more below (else not a drop at all), and no
    //   more than the drop limit below (else toohigh),
    // - the bot keeps 50% HP after the fall (SafeDropHpOk; else lowhp),
    // - a safe landing (`landingSafe(point)`: no lava, slime or hazard),
    // - a way out over the edge (LedgeEdgePoint) and a clear line for both
    //   legs (`clearLine(a, b)`: bot to edge, edge to landing; the caller
    //   checks low enough to catch railings, and at chest height; else wall),
    // - a complete navmesh path from it to the target (else nopath) that
    //   starts on the point itself (else nomesh) (`pathFromLanding(point)` ->
    //   LedgePathProbe, LedgeLandingOnMesh),
    // - shortcut mode: the legs plus that path are shorter than the walk,
    // - safe drop on: `landingMobs(point)` (the count of unpulled hostiles
    //   whose aggro radius + 5 yd reaches the landing) is 0 (else mobs).
    // The result names the furthest stage any candidate reached.
    template <typename GroundFn, typename SafeFn, typename LineFn, typename PathFn, typename MobsFn>
    inline LedgeStepDownChoice SelectLedgeDrop(LedgePoint const& bot, LedgePoint const& target,
        LedgeDropInputs const& inputs, GroundFn groundAt, SafeFn landingSafe, LineFn clearLine,
        PathFn pathFromLanding, MobsFn landingMobs)
    {
        LedgeStepDownChoice best;
        LedgeStepDownLimits const& limits = inputs.limits;
        auto reached = [&](SafeDropResult stage, LedgePoint const& point, LedgePoint const& edge, bool los,
            float pathAfter, uint32_t mobs)
        {
            if (stage <= best.result)
                return;
            float const drop = bot.z - point.z;
            best.result = stage;
            best.point = point;
            best.edge = edge;
            best.dropYd = drop;
            best.hpAfterPct = inputs.hpPct - ProjectedFallDamagePct(drop);
            best.los = los;
            best.pathAfterYd = pathAfter;
            best.landingMobs = mobs;
        };

        for (LedgePoint candidate : LedgeStepDownCandidates(bot, target, limits))
        {
            float groundZ = 0.0f;
            if (!groundAt(candidate.x, candidate.y, candidate.z, groundZ))
                continue;
            candidate.z = groundZ;

            float const drop = bot.z - candidate.z;
            if (!LedgeInRing(bot, candidate, limits) || drop < kLedgeStepMinDrop)
                continue;
            if (drop > limits.maxDrop)
            {
                reached(SafeDropResult::TooHigh, candidate, bot, false, 0.0f, 0);
                continue;
            }
            if (!SafeDropHpOk(inputs.hpPct, drop))
            {
                reached(SafeDropResult::LowHp, candidate, bot, false, 0.0f, 0);
                continue;
            }
            if (!landingSafe(candidate))
            {
                reached(SafeDropResult::Hazard, candidate, bot, false, 0.0f, 0);
                continue;
            }

            LedgePoint edge;
            if (!LedgeEdgePoint(bot, candidate, groundAt, edge))
            {
                reached(SafeDropResult::Wall, candidate, bot, false, 0.0f, 0);
                continue;
            }
            if (!clearLine(bot, edge) || !clearLine(edge, candidate))
            {
                reached(SafeDropResult::Wall, candidate, edge, false, 0.0f, 0);
                continue;
            }

            LedgePathProbe const probe = pathFromLanding(candidate);
            if (!probe.normal)
            {
                reached(SafeDropResult::NoPath, candidate, edge, true, 0.0f, 0);
                continue;
            }
            if (!probe.hasStart || !LedgeLandingOnMesh(candidate, probe.start))
            {
                reached(SafeDropResult::NoMesh, candidate, edge, true, 0.0f, 0);
                continue;
            }

            float const legs = LedgeHorizontalDistance(bot, edge) +
                std::sqrt(LedgeHorizontalDistance(edge, candidate) * LedgeHorizontalDistance(edge, candidate) +
                    (edge.z - candidate.z) * (edge.z - candidate.z));
            float const pathAfter = legs + probe.length;
            if (inputs.pathBeforeYd > 0.0f && pathAfter >= inputs.pathBeforeYd)
            {
                reached(SafeDropResult::Longer, candidate, edge, true, pathAfter, 0);
                continue;
            }

            uint32_t const mobs = limits.safeDrop ? static_cast<uint32_t>(landingMobs(candidate)) : 0;
            if (mobs > 0)
            {
                reached(SafeDropResult::Mobs, candidate, edge, true, pathAfter, mobs);
                continue;
            }

            reached(SafeDropResult::Done, candidate, edge, true, pathAfter, 0);
            best.valid = true;
            return best;
        }
        return best;
    }

    // Today's step-down off an island (8 yd cap, no HP gate, no mob check):
    // SelectLedgeDrop under the default limits.
    template <typename GroundFn, typename SafeFn, typename LineFn, typename PathFn>
    inline LedgeStepDownChoice SelectLedgeStepDownPoint(LedgePoint const& bot, LedgePoint const& target,
        GroundFn groundAt, SafeFn landingSafe, LineFn clearLine, PathFn pathFromLanding)
    {
        return SelectLedgeDrop(bot, target, LedgeDropInputs(), groundAt, landingSafe, clearLine, pathFromLanding,
            [](LedgePoint const&) { return 0u; });
    }

    // Pacing of the shortcut probe for one action of one bot: the first probe
    // kSafeDropProbeIntervalMs after a new goal is seen, then at most once per
    // interval. After kLedgeMaxSteps launched drops for one goal (something
    // keeps putting the bot back up) or kLedgeMaxAttempts probes in a row
    // that found nothing to take: nothing for kLedgeGiveUpMs.
    struct SafeDropClock
    {
        uint64_t target = 0;
        uint32_t lastProbeMs = 0;
        uint32_t fails = 0;
        uint32_t drops = 0;
        uint32_t giveUpSinceMs = 0;
        bool givenUp = false;

        bool Due(uint32_t nowMs, uint64_t targetKey)
        {
            if (targetKey != target)
            {
                *this = SafeDropClock();
                target = targetKey;
                lastProbeMs = nowMs;
                return false;
            }
            if (givenUp)
            {
                if (nowMs - giveUpSinceMs < kLedgeGiveUpMs)
                    return false;
                givenUp = false;
                fails = 0;
                drops = 0;
            }
            return nowMs - lastProbeMs >= kSafeDropProbeIntervalMs;
        }

        // A probe ran: dropped = a drop was launched.
        void Probed(uint32_t nowMs, bool dropped)
        {
            lastProbeMs = nowMs;
            if (dropped)
                fails = 0;
            uint32_t& count = dropped ? drops : fails;
            uint32_t const limit = dropped ? kLedgeMaxSteps : kLedgeMaxAttempts;
            if (++count >= limit)
            {
                givenUp = true;
                giveUpSinceMs = nowMs;
            }
        }

        // The trigger did not fire (no detour, goal not lower): the next
        // failed probe starts a fresh run of fails.
        void NotNeeded(uint32_t nowMs)
        {
            lastProbeMs = nowMs;
            fails = 0;
        }
    };

    // A launched safe drop waiting for its "landed" log line (the HP after the
    // fall shows whether a bot's server-side spline takes fall damage at all:
    // the core's HandleFall runs from client movement packets). Due half a
    // second after the spline's own duration.
    struct SafeDropLanding
    {
        bool pending = false;
        uint32_t launchMs = 0;
        uint32_t durationMs = 0;
        float hpBeforePct = 0.0f; // 0-100
        float dropYd = 0.0f;

        bool Due(uint32_t nowMs) const
        {
            return pending && nowMs - launchMs >= durationMs + 500;
        }
    };

    enum class LedgeProbeResult
    {
        NotStuck, // the path makes headway: nothing to do
        NoFloor,  // stuck, and no candidate passed
        Stepped   // stuck, and a step was launched
    };

    // Pacing of the probe for one action of one bot, so nothing searches on
    // every tick. Times are WorldTimer milliseconds; only differences are
    // compared, so the 49-day wrap of the clock does not matter. The failed
    // and launched counts belong to one circumstance (one spot, one target):
    // the bot walking somewhere resets the caps, not just the stand-still
    // clock, so three looks in Dalaran do not disarm a ledge in Uldaman.
    struct LedgeStepDownClock
    {
        uint64_t target = 0;
        float anchorX = 0.0f;
        float anchorY = 0.0f;
        uint32_t stillSinceMs = 0;
        uint32_t lastProbeMs = 0;
        bool probed = false;
        uint32_t attempts = 0;
        uint32_t steps = 0;
        uint32_t giveUpSinceMs = 0;
        bool givenUp = false;

        // Feeds the bot's position for this target; true when a probe is due.
        bool Due(uint32_t nowMs, float x, float y, uint64_t targetKey)
        {
            if (targetKey != target)
            {
                *this = LedgeStepDownClock();
                target = targetKey;
                anchorX = x;
                anchorY = y;
                stillSinceMs = nowMs;
                return false;
            }

            float const dx = x - anchorX;
            float const dy = y - anchorY;
            if (dx * dx + dy * dy > 1.0f)
            {
                anchorX = x;
                anchorY = y;
                stillSinceMs = nowMs;
                attempts = 0;
                steps = 0;
                givenUp = false;
                return false;
            }

            if (givenUp)
            {
                if (nowMs - giveUpSinceMs < kLedgeGiveUpMs)
                    return false;
                givenUp = false;
                attempts = 0;
                steps = 0;
            }

            if (nowMs - stillSinceMs < kLedgeStandStillMs)
                return false;

            return !probed || nowMs - lastProbeMs >= kLedgeProbeIntervalMs;
        }

        // A probe ran. Only probes that found no floor count towards the
        // give-up; launched steps have their own cap, so a bot that keeps
        // being put back up (a jump strategy) does not step forever.
        void Probed(uint32_t nowMs, LedgeProbeResult result)
        {
            probed = true;
            lastProbeMs = nowMs;
            if (result == LedgeProbeResult::NotStuck)
                return;

            uint32_t& count = result == LedgeProbeResult::NoFloor ? attempts : steps;
            uint32_t const limit = result == LedgeProbeResult::NoFloor ? kLedgeMaxAttempts : kLedgeMaxSteps;
            if (++count >= limit)
            {
                givenUp = true;
                giveUpSinceMs = nowMs;
            }
        }
    };
}
