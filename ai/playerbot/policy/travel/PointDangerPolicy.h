#pragma once

#include <cstdint>

#include "../pull/PullRegenPolicy.h"

namespace ai
{
    // Whether the travel point itself is safe to stand on (q-points).
    //
    // #418 keeps a quest/grind destination inside the sub-10 grind cap by the
    // spawn entry's own template, but the template says nothing about the
    // point's surroundings: a level-4 pool bot on the item-750 trip (Timber
    // Wolf entry 69, level_max 2, in cap) walks to a Timber Wolf spawn point
    // outside Northshire and dies to the Defias Cutpurse 5 / Forest Spider 6 /
    // Mangy Wolf 6 standing next to it. Live pool 2026-10-03 (fresh level-1
    // pool, server on #418): 211 of 523 deaths since 10:51 UTC are bots level
    // 1-4 killed by mobs 2+ above, most of them on quest/grind trips whose
    // destination entry was itself in cap.
    //
    // Rule: a masterless pool bot walks no quest-objective / quest-loot /
    // grind / gather point whose surroundings (hostile spawns within
    // POINT_DANGER_RADIUS_YD, static spawn data) hold a creature past its
    // grind cap (PullGrindLevelCap, same numbers the order cap uses). When
    // every point of a destination is dangerous the search comes back empty
    // and the caller parks the purpose like any other empty search.
    // Owned/hired bots keep today's behaviour: their player decides.
    //
    // Donor comparison (mod-playerbots, read-only reference): the donor has no
    // such gate - its TravelMgr never looks at neighbouring spawns
    // (getCreaturesNear is only used to build the destination and node tables)
    // - so this is local, measured on the live pool. The decision below is
    // pure (highest neighbouring level in, verdict out); the spawn lookup
    // lives in WorldPosition's static danger-spawn index next to the
    // hostile-town index, so no per-tick world scan and no per-search spawn
    // table walk.

    // Radius around a quest/grind point inside which hostile spawns threaten
    // the bot standing there: aggro range plus wander, in yards.
    constexpr float POINT_DANGER_RADIUS_YD = 40.0f;

    // The gate binds all masterless random pool bots: owned/hired bots follow
    // their player anywhere.
    inline bool PointDangerApplies(std::uint32_t /*botLevel*/, bool masterlessRandom)
    {
        return masterlessRandom;
    }

    // Whether the highest hostile spawn near the point bars a bot of this
    // level: anything past the grind cap the bot's own orders keep.
    inline bool PointDangerous(int highestHostileLevelMax, std::uint32_t botLevel)
    {
        // Floor at level 4: start valleys hold level 3 hostiles next to almost
        // every point, and treating them as danger for a level-1 bot left it
        // with nothing to do (live 2026-10-03: grind picks -40%).
        int const threshold = (int)botLevel + (int)PullGrindLevelCap(botLevel, false) + 1;
        return highestHostileLevelMax >= (threshold < 4 ? 4 : threshold);
    }

    // Elite camps: a rank-1 Turtle custom at the bot's own level deals
    // 2.5-4x a vanilla normal's DPS (fair-fight losses: 31% of fair deaths
    // by rank-1 killers at median 68% killer HP), so the level margin alone
    // never bars the camp. An elite spawn within the danger radius that is
    // less than ELITE_SAFE_LEVELS_BELOW levels below the bot bars the point
    // the way an over-cap normal does. Groups
    // and bots with a real player master keep today's behaviour (their
    // players decide); the callers pass masterlessRandom and in-group down.
    // inGroup covers hired-companion groups: the pool's can-fight-elite
    // value is group-gated the same way.
    inline bool EliteCampDangerApplies(bool masterlessRandom, bool hasRealPlayerMaster, bool inGroup, std::uint32_t botLevel)
    {
        // Floor at level 4 like the normal gate: start-zone points near an
        // elite spawn would otherwise lose every destination for a level-1
        // bot the way pre-floor #418 did.
        return masterlessRandom && !hasRealPlayerMaster && !inGroup && botLevel >= 4;
    }

    // A roaming elite (patrol or wander) that comes this close makes a solo
    // pool bot step away, and no mob this close to it is picked to grind.
    constexpr float ROAMING_ELITE_AVOID_YD = 30.0f;

    // An elite stays a threat until it is this many levels below the bot:
    // a level-60 bot still dies to the level-55-58 dragonkin elites on the
    // Burning Steppes Terror Wing Path.
    constexpr int ELITE_SAFE_LEVELS_BELOW = 10;

    // everyLevel (AiPlayerbot.EliteAvoidEarly): a solo pool bot avoids every elite, however far below it.
    inline bool EliteCampDangerous(bool eliteSpawnNear, int eliteLevelMax, std::uint32_t botLevel, bool everyLevel = false)
    {
        return eliteSpawnNear && (everyLevel || eliteLevelMax > (int)botLevel - ELITE_SAFE_LEVELS_BELOW);
    }

    // Whether the level rule above (PointDangerous) counts elite spawns too. It goes by distance alone, so with
    // EliteAvoidEarly it leaves them to the elite camp rule, where that one applies: same spawns, same range, every
    // level, but they must see the point.
    inline bool LevelRuleCountsElites(bool eliteAvoidEarly, bool eliteCampDangerApplies)
    {
        return !(eliteAvoidEarly && eliteCampDangerApplies);
    }

    // AiPlayerbot.EliteAvoidEarly: an elite spawn bars a point only when a static ray from the spawn (its eyes) reaches
    // the point (a mob's chest). One per query: Bars() for each elite spawn in range that counts at the bot's level.
    constexpr int ELITE_CAMP_MAX_RAYS = 8;
    constexpr float ELITE_CAMP_RAY_FROM_Z = 2.0f;
    constexpr float ELITE_CAMP_RAY_TO_Z = 1.0f;

    class EliteCampRays
    {
    public:
        // rayClear() casts the ray. True: the point is barred, ask no more (past the last ray it always is).
        template <class RayClear>
        bool Bars(std::uint32_t spawnLevel, RayClear rayClear)
        {
            if (cast >= ELITE_CAMP_MAX_RAYS)
                return true;
            ++cast;
            if (rayClear())
                return true;
            if (spawnLevel > hiddenLevel)
                hiddenLevel = spawnLevel;
            return false;
        }

        // Highest level of the spawns behind a wall; 0 = none.
        std::uint32_t HiddenLevel() const { return hiddenLevel; }

    private:
        int cast = 0;
        std::uint32_t hiddenLevel = 0;
    };

    // AiPlayerbot.EliteAvoidEarly: the step away starts this far outside the elite's own aggro radius (never under
    // ROAMING_ELITE_AVOID_YD) and ends this far past the start.
    constexpr float ELITE_AVOID_AGGRO_MARGIN_YD = 10.0f;
    constexpr float ELITE_AVOID_STEP_PAST_YD = 15.0f;

    inline float EliteAvoidStartYd(float aggroYd)
    {
        float const start = aggroYd + ELITE_AVOID_AGGRO_MARGIN_YD;
        return start > ROAMING_ELITE_AVOID_YD ? start : ROAMING_ELITE_AVOID_YD;
    }

    inline float EliteAvoidStepYd(float startYd)
    {
        return startYd + ELITE_AVOID_STEP_PAST_YD;
    }
}
