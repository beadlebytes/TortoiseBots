#pragma once

// Pure rules for the pool-bot flee step in MovementAction::Flee.
//
// Pool bots (no real player master) used to flee with a MoveChase at flee
// range. The core chase generator holds position while a standing target is
// within 1.4x that range ("prevent redundant micro-movement"), so the flee
// reported success every tick without moving and nothing else could run.
// The step below is a checked point move instead (mod-playerbots @ 79bd4281
// MovementAction::MoveAway shape): straight away from the target first, then
// fanned out to either side in 22.5 degree steps up to 90 degrees.
#include <cmath>
#include <cstdint>

namespace ai
{
    constexpr int kPoolFleeHeadingCount = 9;

    // Heading offsets from "straight away from the target", in try order.
    inline int PoolFleeHeadingOffsets(float out[kPoolFleeHeadingCount])
    {
        float const step = 0.3926990817f; // PI/8
        int count = 0;
        out[count++] = 0.0f;
        for (int i = 1; i <= 4; ++i)
        {
            out[count++] = step * i;
            out[count++] = -step * i;
        }
        return count;
    }

    // After a search that found no spot, flee fails at once for this long:
    // the bot fights instead of paying the candidate checks every tick.
    constexpr std::uint32_t kPoolFleeNoSpotBackoffMs = 2000;

    // noSpotMs == 0 means no failed search is remembered.
    inline bool PoolFleeSearchBackedOff(std::uint32_t noSpotMs, std::uint32_t nowMs)
    {
        return noSpotMs != 0 && std::uint32_t(nowMs - noSpotMs) < kPoolFleeNoSpotBackoffMs;
    }

    // AiPlayerbot.FleeStepCap: one flee search spread over turns.
    //
    // A heading whose landing the bot cannot walk to is the dearest answer there is: every pathfinder
    // step floods the navmesh around the bot, up to three times (strict, retry, permissive), and one
    // search can ask nine headings in one turn. With the cap a turn stops asking once it has spent
    // kPoolFleeTurnUs, and the next turn goes on with the heading that was not asked yet. The bot
    // fights in between, exactly as after a search that found no spot.
    constexpr std::uint64_t kPoolFleeTurnUs = 8000;
    // A landing is one flee step away (8-16 yd). One pathfinder step covers far more ground than that;
    // the second is for a first one that ended short.
    constexpr std::uint8_t kPoolFleePathSteps = 2;
    // A stopped search is picked up again for this long; after that the fan starts over.
    constexpr std::uint32_t kPoolFleeResumeMs = 10000;

    // The first path check of a turn always runs, so every turn moves the search on by one heading.
    inline bool PoolFleeMayCheckPath(int checksThisTurn, std::uint64_t spentUs)
    {
        return checksThisTurn == 0 || spentUs < kPoolFleeTurnUs;
    }

    // Two spots closer than this are the same place for a flee search.
    constexpr float kFleeSamePlaceYd = 1.5f;
    // "Away" may turn by less than one heading step (22.5 degrees) before a stopped search is out of date.
    constexpr float kFleeSameAwayRad = 0.3926990817f; // PI/8

    // What a flee search is asked from: the attacker, where the bot stands and the "away" direction.
    struct FleeSearchFrom
    {
        std::uint64_t target = 0;
        std::uint32_t mapId = 0;
        float x = 0.0f, y = 0.0f, z = 0.0f;
        float away = 0.0f; // radians, any range

        bool Same(FleeSearchFrom const& other) const
        {
            float const dx = x - other.x, dy = y - other.y;
            return target == other.target && mapId == other.mapId &&
                dx * dx + dy * dy < kFleeSamePlaceYd * kFleeSamePlaceYd && std::fabs(z - other.z) <= kFleeSamePlaceYd &&
                std::fabs(std::remainder(away - other.away, 6.283185307f)) < kFleeSameAwayRad;
        }
    };

    // Where the search of one bot stopped. The headings already asked say nothing about another place or
    // another "away", so a bot that moved, or whose attackers did, starts over at "straight away".
    struct FleeSearchResume
    {
        int next = 0; // first heading not asked yet; 0 = no stopped search
        FleeSearchFrom from;
        std::uint32_t atMs = 0;

        // The heading index this turn starts with.
        int Begin(FleeSearchFrom const& now, std::uint32_t nowMs) const
        {
            if (next <= 0 || next >= kPoolFleeHeadingCount || !from.Same(now) ||
                std::uint32_t(nowMs - atMs) >= kPoolFleeResumeMs)
                return 0;
            return next;
        }
        // A search stopped again keeps the place it began at, so small steps cannot add up unseen.
        void Stop(int nextHeading, FleeSearchFrom const& now, std::uint32_t nowMs)
        {
            if (Begin(now, nowMs) == 0)
                from = now;
            next = nextHeading;
            atMs = nowMs;
        }
        void Done() { next = 0; }
    };

    // Landings the bot could not walk to, so a flee a few seconds later from the same place does not pay
    // for the same answer again. Ground does not move: a match needs the same start and the same landing
    // within kFleeSamePlaceYd, and the entry lasts kFleeBlockedMs.
    constexpr int kFleeBlockedSpots = 16;
    constexpr std::uint32_t kFleeBlockedMs = 10000;

    struct FleeBlockedMemory
    {
        struct Spot
        {
            std::uint32_t mapId = 0;
            float fromX = 0.0f, fromY = 0.0f, fromZ = 0.0f, toX = 0.0f, toY = 0.0f;
            std::uint32_t atMs = 0;
            bool used = false;
        };
        Spot spots[kFleeBlockedSpots];
        int nextSlot = 0;

        void Remember(std::uint32_t mapId, float fromX, float fromY, float fromZ, float toX, float toY, std::uint32_t nowMs)
        {
            Spot& spot = spots[nextSlot];
            nextSlot = (nextSlot + 1) % kFleeBlockedSpots;
            spot.mapId = mapId;
            spot.fromX = fromX;
            spot.fromY = fromY;
            spot.fromZ = fromZ;
            spot.toX = toX;
            spot.toY = toY;
            spot.atMs = nowMs;
            spot.used = true;
        }
        bool IsBlocked(std::uint32_t mapId, float fromX, float fromY, float fromZ, float toX, float toY, std::uint32_t nowMs) const
        {
            for (Spot const& spot : spots)
            {
                if (!spot.used || spot.mapId != mapId || std::uint32_t(nowMs - spot.atMs) >= kFleeBlockedMs)
                    continue;
                float const dz = fromZ - spot.fromZ;
                if (dz > kFleeSamePlaceYd || dz < -kFleeSamePlaceYd)
                    continue;
                if (Near(fromX - spot.fromX, fromY - spot.fromY) && Near(toX - spot.toX, toY - spot.toY))
                    return true;
            }
            return false;
        }
    private:
        static bool Near(float dx, float dy) { return dx * dx + dy * dy < kFleeSamePlaceYd * kFleeSamePlaceYd; }
    };

    // Extra yards kept from an unpulled mob's aggro radius.
    constexpr float kPoolFleeAggroMargin = 2.0f;

    // An unpulled hostile mob vetoes a landing that is inside its aggro
    // radius (plus margin) and closer to it than the bot stands now, so a
    // bot already inside a radius may still step away from that mob.
    inline bool PoolFleeLandingWakesMob(float mobToLanding, float mobToBot, float aggroRadius)
    {
        return mobToLanding < aggroRadius + kPoolFleeAggroMargin && mobToLanding < mobToBot;
    }

    // A mob too far for one step to bring the bot into its radius is not
    // worth checking per candidate.
    inline bool PoolFleeMobInReach(float mobToBot, float aggroRadius, float stepLength)
    {
        return mobToBot < aggroRadius + kPoolFleeAggroMargin + stepLength;
    }

    // Cap for the per-tick live-attacker scratch in FleeStepAway: attacker
    // counts are tiny and this runs every flee tick, so a fixed stack array
    // replaces the heap vector.
    constexpr int kPoolFleeMaxPackAttackers = 8;

    // Non-owning prefix over a filled stack array, so the centroid helper
    // keeps its range interface without a heap vector.
    template <typename T>
    struct FleeAttackerPrefix
    {
        T* data = nullptr;
        int count = 0;
        T const* begin() const { return data; }
        T const* end() const { return data + count; }
    };

    // Pack centroid for the R3 outnumbered flee: the average position of the
    // live attackers, so the flee step runs from their pack, not from one
    // mob. A bot between two mobs must not "flee" toward the second one;
    // the centroid of a split pack sits between them and the fan-out finds
    // the gap. Count 0 (or no live attacker) means "no pack": the caller
    // keeps the single-target heading.
    struct FleePackPoint
    {
        float x = 0.0f;
        float y = 0.0f;
        bool valid = false;
    };
    template <typename AttackerList, typename PosFn>
    inline FleePackPoint PoolFleePackCentroid(AttackerList const& attackers, PosFn posOf)
    {
        FleePackPoint out;
        float sx = 0.0f, sy = 0.0f;
        int n = 0;
        for (auto const& attacker : attackers)
        {
            float x = 0.0f, y = 0.0f;
            if (!posOf(attacker, x, y))
                continue;
            sx += x;
            sy += y;
            ++n;
        }
        if (n == 0)
            return out;
        out.x = sx / n;
        out.y = sy / n;
        out.valid = true;
        return out;
    }
}
