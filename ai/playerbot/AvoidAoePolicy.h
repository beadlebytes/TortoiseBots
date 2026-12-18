#pragma once

// Pure decision rules for POS-2 (proactive AoE avoidance).
// Ported donor behaviour (mod-playerbots @ 79bd4281):
//   AvoidAoeAction::Execute (3-case sensor: dynobj aura, trap GO,
//     trigger NPC) + BestPositionForMeleeToFlee /
//     BestPositionForRangedToFlee (strafe-first, stay-in-range) +
//     MaxAoeAvoidRadius cap.
// Donor shape kept: radius cap 15yd; melee strafes +-90 degrees off the
// angle to the target first (non-strict), straight away only when tanking
// or as fallback; ranged strafes +-90 degrees off the angle to the target
// first, then straight away from the target, then straight away from the
// hazard. Strict candidates (the straight-line ones) must keep the bot in
// its combat band: melee stays within TooClose reach of the target, ranged
// stays inside the TooClose..Spell band.
// Adapted: callers own game state (positions, LoS, path, aggro checks via
// FindStep); this header owns the candidate ordering and the band tests so
// the rules stay testable in tools/test_avoid_aoe_policy.cpp.
// No core includes.

#include <cmath>
#include <vector>

namespace ai
{
    // Donor radius cap: hazards bigger than this are not dodged by stepping.
    constexpr float kMaxAoeAvoidRadiusYd = 15.0f;

    // Trap discovery range: wide enough that a held destination can be checked
    // against the fire around it, not only the fire under the bot (max(30 yd,
    // the largest supported hazard + 15 yd)).
    constexpr float kTrapScanRangeYd = 30.0f;

    // A retry step for a fire wider than the escape step (which is capped at
    // the flee distance).
    constexpr float kAoeFallbackStepYd = 12.0f;

    // The widened last-resort search: a full ring of headings at a third, wider
    // step, for the fires the ordered candidate list misses.
    constexpr float kAoeFallbackWideStepYd = 20.0f;
    constexpr int kAoeFallbackHeadings = 16;

    // Trap hazard radius. A trap GO's data2 radius (10 yd on Zul'Gurub's Inferno
    // 177764) is the activation radius, not the reach of its spell: Flames 19628
    // is school damage at the source with SpellRadius index 8 = 5 yd. A step out
    // and a walk back in use the spell's own circle plus this margin, so the
    // no-go zone is where the spell hits, not the whole trap trigger.
    constexpr float kTrapHazardMarginYd = 2.0f;

    inline float TrapHazardRadius(float spellRadiusYd, float trapRadius)
    {
        return spellRadiusYd > 0.0f ? spellRadiusYd + kTrapHazardMarginYd : trapRadius;
    }

    // A damaging ground effect as plain numbers (a trap GO's spell circle, a
    // damaging dynamic object). Centre to centre in 3D, the core's measure.
    struct AoeHazardCircle
    {
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;
        float radius = 0.0f;
        // The spell behind the circle when known (a dynamic object's, an incoming cast's): the step-out's log line.
        unsigned spellId = 0;
    };

    // Implicit target pair of an effect that hits enemies around its source
    // (Flames 19628: CASTER_SRC + ENEMY_AOE_AT_SRC_LOC).
    constexpr int kAoeAtSourceTargetA = 22;
    constexpr int kAoeAtSourceTargetB = 15;

    inline bool InsideAoeHazard(const AoeHazardCircle& hazard, float x, float y, float z)
    {
        float const dx = hazard.x - x;
        float const dy = hazard.y - y;
        float const dz = hazard.z - z;
        return hazard.radius > 0.0f && std::sqrt(dx * dx + dy * dy + dz * dz) < hazard.radius;
    }

    // Where a move towards a unit stops: the unit's centre moved toward the
    // bot by the action's stop range (melee reach, spell/heal range). Judging
    // the centre holds a reach whose target stands in fire although the bot
    // stops at its edge; the clamp keeps the point from passing the bot.
    struct AoePoint
    {
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;
    };

    inline AoePoint ReachEndpoint(float targetX, float targetY, float targetZ, float botX, float botY, float botZ,
        float stopRange)
    {
        float const dx = botX - targetX;
        float const dy = botY - targetY;
        float const dz = botZ - targetZ;
        float const distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (stopRange <= 0.0f || distance <= 0.0f)
            return AoePoint{targetX, targetY, targetZ};
        if (stopRange >= distance)
            return AoePoint{botX, botY, botZ};
        float const scale = stopRange / distance;
        return AoePoint{targetX + dx * scale, targetY + dy * scale, targetZ + dz * scale};
    }

    // A step-out landing as plain numbers.
    struct AoeLanding
    {
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;
    };

    // A step-out's landing must clear every damaging circle, not only the one it
    // leaves: the next fire is usually beside the one under the bot.
    inline bool LandingInsideHazard(const std::vector<AoeHazardCircle>& hazards, float x, float y, float z)
    {
        for (const AoeHazardCircle& hazard : hazards)
            if (InsideAoeHazard(hazard, x, y, z))
                return true;
        return false;
    }

    // Heading ring for the widened last-resort search: evenly spaced headings
    // all round the bot, so a fire the ordered candidate list steps the bot
    // past cannot wedge the bot in place.
    inline void AoeFallbackHeadings(float* out)
    {
        constexpr float twoPi = 6.2831853072f;
        for (int i = 0; i < kAoeFallbackHeadings; ++i)
            out[i] = twoPi * float(i) / float(kAoeFallbackHeadings);
    }

    // The widened search's pick: the first landing, in search order (nearest step
    // first, then heading), that clears every damaging circle and the circle
    // being stepped out of. -1 when every candidate stands in fire - the caller
    // then stays put; a landing in the next fire is not an escape from this one.
    inline int ChooseClearAoeLanding(const std::vector<AoeHazardCircle>& hazards, const AoeHazardCircle& current,
        const AoeLanding* landings, int count)
    {
        for (int i = 0; i < count; ++i)
            if (!InsideAoeHazard(current, landings[i].x, landings[i].y, landings[i].z) &&
                !LandingInsideHazard(hazards, landings[i].x, landings[i].y, landings[i].z))
                return i;
        return -1;
    }

    // The trap hold (the avoid_cast CastHoldsMove shape): a move whose destination
    // lies in a damaging circle is held, so a bot does not walk back into fire it
    // stepped out of. Not the step-out itself and not a move whose target is the
    // bot.
    inline bool HazardsHoldMove(bool isWalkOut, bool targetIsSelf, bool hasDestination, float x, float y, float z,
                                const std::vector<AoeHazardCircle>& hazards)
    {
        if (isWalkOut || targetIsSelf || !hasDestination)
            return false;
        return LandingInsideHazard(hazards, x, y, z);
    }

    // The incoming ground cast (AiPlayerbot.AvoidAoePredict): a creature's cast that will land a hostile circle at a
    // point (Flamestrike 11829: school damage at the destination, target 16, then a persistent area aura, effect 27).
    // The bot steps out while the cast bar runs, before the first hit, when it stands inside the circle plus a margin.
    constexpr int kSpellEffectPersistentAreaAura = 27;
    constexpr int kTargetEnemyAoeAtDestLoc = 16;
    constexpr int kTargetEnemyAoeAtDynObjLoc = 28;
    constexpr float kIncomingCastMarginYd = 1.5f;

    inline bool IsGroundCastEffect(int effect, int targetA, int targetB, bool positiveEffect)
    {
        if (positiveEffect || effect == 0)
            return false;
        return effect == kSpellEffectPersistentAreaAura ||
            targetA == kTargetEnemyAoeAtDestLoc || targetB == kTargetEnemyAoeAtDestLoc ||
            targetA == kTargetEnemyAoeAtDynObjLoc || targetB == kTargetEnemyAoeAtDynObjLoc;
    }

    // The party side (AiPlayerbot.AvoidAoePartySide): the strict pass's landing may not take the bot more than this
    // farther from the middle of its party (Jeff 2026-12-17: "Back up to a cleared area"; the party stands on ground
    // the run has cleared). The relaxed passes drop it, as they drop the heading veto.
    constexpr float kPartySideSlackYd = 2.0f;

    inline bool LandingKeepsToParty(float botToPartyYd, float landingToPartyYd)
    {
        return landingToPartyYd <= botToPartyYd + kPartySideSlackYd;
    }

    // Radius gate shared by all three sensor cases.
    inline bool IsAvoidableAoeRadius(float radius)
    {
        return radius > 0.0f && radius <= kMaxAoeAvoidRadiusYd;
    }

    // A dynamic object that marks a hazard: a non-positive spell effect within
    // the dodge cap, from a caster that is not a friend of the bot. The
    // friendly exemption applies to a player-controlled caster only (a player,
    // its pet or its charm): a friendly mage's Blizzard marks no hazard, but a
    // trigger NPC's damaging cloud hurts everyone, so a creature's cloud is a
    // hazard whatever its faction.
    inline bool DynObjIsHostileHazard(bool positiveEffect, bool casterPlayerControlled, bool casterFriendly,
        float radius)
    {
        return !positiveEffect && IsAvoidableAoeRadius(radius) && !(casterPlayerControlled && casterFriendly);
    }

    // A periodic-trigger aura whose triggered spell hurts around the caster
    // marks a hazard — but not the same one for every unit (#971 review):
    // school damage keeps the old rule (invisible NOT_SELECTABLE emitters
    // only: selectable mobs with a permanent burning aura such as Fire
    // Shield II 184 on the Scarlet Conjuror 4297 must stay fightable, or
    // melee would step out forever), while self-centred weapon-damage spins
    // (Herod's Whirlwind 8989 -> 15578: EFFECT_WEAPON_DAMAGE_NOSCHOOL at
    // TgtA CASTER_SRC / TgtB ENEMY_AOE_AT_SRC_LOC, 8 yd) are accepted on any
    // unit, selectable bosses included. Effect-only test (no radius check):
    // callers own the radius gate and the range test, and the unit test
    // feeds bare effect/target/selectable triples.
    inline bool TriggerSpellMarksSpinHazard(int effect, int targetA, int targetB, bool selectable)
    {
        if (effect == 2) // SPELL_EFFECT_SCHOOL_DAMAGE
            return !selectable;
        if (targetA != kAoeAtSourceTargetA || targetB != kAoeAtSourceTargetB)
            return false;
        return effect == 17 || // SPELL_EFFECT_WEAPON_DAMAGE_NOSCHOOL (Herod 15578)
            effect == 58 ||    // SPELL_EFFECT_WEAPON_DAMAGE
            effect == 31;      // SPELL_EFFECT_WEAPON_PERCENT_DAMAGE
    }

    // A periodic-trigger aura whose triggered spell lays a ground cloud
    // (SPELL_EFFECT_PERSISTENT_AREA_AURA 27) on every tick: Sapphiron's
    // Blizzard emitter 16474 carries Chill 28534, which drops Chill 28547 (a
    // persistent periodic-damage aura at the emitter's feet) every 3 s. The
    // circle is the effect-27 spell's own radius around the emitter, and the
    // emitter is a hazard between ticks too, not only while a cloud exists.
    // Harmful effects only, and invisible (NOT_SELECTABLE) emitters only, the
    // school-damage rule: a selectable mob that drops a cloud on itself must
    // stay fightable; the cloud it leaves behind is seen by the dynamic-object
    // sensor (it does not follow the mob). No placement-target check: a
    // periodic tick casts on the aura holder, so the cloud lands on the
    // emitter. Effect-only test; callers own the radius gate and the range.
    inline bool TriggerSpellMarksGroundHazard(int effect, bool positiveEffect, bool selectable)
    {
        return effect == 27 && !positiveEffect && !selectable; // SPELL_EFFECT_PERSISTENT_AREA_AURA
    }

    // Strafe-first candidate order. Returns the ordered heading offsets
    // (radians, relative to the angle bot->target) for the melee case:
    // left/right strafe, then straight away from the target.
    // `tanking` appends the straight-through-target and away-from-hazard
    // fallbacks the donor adds when the target is on the bot.
    constexpr int kAoeCandidatesMelee = 3;
    constexpr int kAoeCandidatesMeleeTanking = 5;

    // Donor BestPositionForMeleeToFlee order: left/right strafe (non-strict),
    // toward the target (strict — re-approach guard), then, when the target
    // is on the bot, away from the target and away from the hazard (both
    // non-strict fallbacks so a tank can always leave a wide zone).
    inline int MeleeAoeCandidates(bool tanking, float* out)
    {
        float const half = 1.5707963268f; // PI/2
        out[0] = half;
        out[1] = -half;
        out[2] = 0.0f; // toward target (strict)
        if (!tanking)
            return kAoeCandidatesMelee;
        out[3] = 3.1415926536f; // away from target (fallback, non-strict)
        out[4] = 3.1415926536f; // away from hazard (fallback, non-strict)
        return kAoeCandidatesMeleeTanking;
    }

    // Ranged order: left/right strafe, straight away from the target,
    // toward the target (re-approach guard), away from the hazard.
    constexpr int kAoeCandidatesRanged = 5;

    inline int RangedAoeCandidates(float* out)
    {
        float const half = 1.5707963268f; // PI/2
        out[0] = half;
        out[1] = -half;
        out[2] = 3.1415926536f;
        out[3] = 0.0f;
        out[4] = 3.1415926536f; // away-from-hazard slot (caller anchors it)
        return kAoeCandidatesRanged;
    }

    // Melee band test for strict (straight-line) candidates: the landing
    // must stay within TooClose reach of the target (donor:
    // fleePos - reach > TooCloseDistance is rejected while in melee).
    inline bool MeleeAoeLandingInRange(float landingToTarget, float tooCloseDistance)
    {
        return landingToTarget <= tooCloseDistance;
    }

    // Ranged band test for strict candidates: the landing must stay inside
    // the TooClose..Spell band (donor rejects past SpellDistance and inside
    // TooCloseDistance).
    inline bool RangedAoeLandingInRange(float landingToTarget,
        float tooCloseDistance, float spellDistance)
    {
        return landingToTarget >= tooCloseDistance && landingToTarget <= spellDistance;
    }

    // Escape step length: just past the hazard edge, capped at the flee
    // distance (donor: min(radius + 1, FleeDistance)).
    inline float AoeEscapeStep(float radius, float fleeDistance)
    {
        float step = radius + 1.0f;
        return step < fleeDistance ? step : fleeDistance;
    }

    // The landing test for the drag: the landing point clears the hazard by the
    // circle plus both reaches and a margin, so the boss the tank drags stops
    // outside it.
    inline float TankDragNeedYd(float radius, float targetReach, float botReach)
    {
        return radius + targetReach + botReach + 0.5f;
    }

    inline bool TankLandingDragsTargetOut(float landingToCentre, float radius, float targetReach, float botReach)
    {
        return landingToCentre >= TankDragNeedYd(radius, targetReach, botReach);
    }

    // The drag step's ceiling: a landing this far from the cloud's centre can
    // no longer be checked against the next cloud (the hazard scan reaches this
    // far), so it is the sensor's own reach. The cap must never fall below
    // TankDragNeedYd or the drag pass could never satisfy the landing test and
    // would silently degrade to the bot-only escape; TankDragFitsCap is the
    // caller's gate for the geometries where it does.
    constexpr float kMaxTankDragStepYd = kTrapScanRangeYd;

    inline bool TankDragFitsCap(float radius, float targetReach, float botReach)
    {
        return TankDragNeedYd(radius, targetReach, botReach) <= kMaxTankDragStepYd;
    }

    // A tank that steps out of a ground effect drops the boss at melee reach:
    // the boss keeps standing in the circle it landed in and the melee follow
    // it back. The drag step clears the circle plus the target's reach plus the
    // bot's reach, so the boss ends up outside it.
    inline float TankDragStep(float radius, float targetReach, float botReach)
    {
        float const step = radius + targetReach + botReach + 1.5f;
        return step < kMaxTankDragStepYd ? step : kMaxTankDragStepYd;
    }

    // The pick a bot holds while it walks out of one circle. The step-out ran on every turn the bot was still
    // inside and picked a landing again each time (level-23 round 2026-12-17: up to 10 picks a second for one
    // Flamestrike, the heading changing under the bot, 2311 lines in 9 minutes). One pick per circle and bot:
    // the bot keeps walking to it until it arrives, the circle changes or the hold runs out.
    constexpr unsigned kAoeHoldMs = 3000;
    constexpr float kAoeHoldArriveYd = 1.5f;
    constexpr float kAoeHoldSameCircleYd = 1.0f;
    struct AoeHeldPick
    {
        bool set = false;
        unsigned spellId = 0;
        float cx = 0.0f, cy = 0.0f; // the circle's centre
        float lx = 0.0f, ly = 0.0f, lz = 0.0f; // the landing picked
        unsigned untilMs = 0;
        // The creature a keep-out step-out left (0 = a circle on the ground): its centre walks with it, so the
        // same hazard is told by the creature, not by the centre.
        unsigned long long source = 0;
        // The move the pick started (the bot's spline id): any other spline is someone else's move.
        unsigned splineId = 0;
    };
    enum class AoeHoldVerdict
    {
        Repick,    // no pick held for this circle (or it ran out, or the bot stands on it and is still inside)
        KeepGoing, // the bot is walking to the held landing: nothing to do
        Reissue,   // the walk stopped short of the landing: send the same move again
    };
    // `moving`: the bot is on the move this pick started (the caller compares the spline id). A bot walking
    // somewhere else (a follow, a chase, a run order took the move over) is not: the same move goes out again.
    inline AoeHoldVerdict HoldAoePick(AoeHeldPick const& held, unsigned spellId, unsigned long long source, float cx,
        float cy, unsigned nowMs, float botToLandingYd, bool moving)
    {
        if (!held.set || held.spellId != spellId || held.source != source)
            return AoeHoldVerdict::Repick;
        if (static_cast<int>(held.untilMs - nowMs) <= 0) // safe across the ms timer's wrap
            return AoeHoldVerdict::Repick;
        float const dx = held.cx - cx, dy = held.cy - cy;
        if (!source && dx * dx + dy * dy > kAoeHoldSameCircleYd * kAoeHoldSameCircleYd)
            return AoeHoldVerdict::Repick;
        // On the landing and the sensor still fires: the landing was no way out.
        if (botToLandingYd <= kAoeHoldArriveYd)
            return AoeHoldVerdict::Repick;
        return moving ? AoeHoldVerdict::KeepGoing : AoeHoldVerdict::Reissue;
    }
} // namespace ai
