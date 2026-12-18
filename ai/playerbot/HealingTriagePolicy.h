#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>
#include "HealerManaPolicy.h"

namespace ai
{
    struct HealingBands
    {
        float critical;
        float low;
        float medium;
        float almostFull;
        // RunTuning tankHealBias (AiPlayerbot.DungeonRunTankHealBias, 0-30; Jeff 2026-12-18: "healers' focus should be
        // the tank, without abandoning others"). Up to 10 it is the tank's lead inside its band (10: the old fixed
        // lead); above 10 the rest also lifts the tank's band (TankBandLift), never into critical.
        float tankBias = 10.0f;
    };

    // How far a tank's health is lowered to find its urgency band: the bias over the in-band lead (10), 0 up to 10.
    inline float TankBandLift(HealingBands const& bands)
    {
        return bands.tankBias > 10.0f ? bands.tankBias - 10.0f : 0.0f;
    }

    // The tank's lead inside its band: the bias up to 10 (0: no tank preference at all).
    inline float TankInBandLead(HealingBands const& bands)
    {
        return bands.tankBias < 0.0f ? 0.0f : bands.tankBias > 10.0f ? 10.0f : bands.tankBias;
    }

    struct HealingCandidate
    {
        std::uint64_t guid;
        std::uint32_t health;
        std::uint32_t maxHealth;
        std::uint32_t incomingDamage;
        bool tank;
        bool pet;
        bool incomingHeal;
        bool inLos = true;
        // A Shade of Jin'do (a needs_aura unit) attacks it (t1105h J1): healed one urgency band earlier, with the
        // tank's in-band lead. The Shade's victim is a healer half the time and dies in seconds.
        bool hunted = false;
        // CapHuntedBoost set it: a tank is in this member's raw band or a more urgent one, so the hunt keeps only the
        // in-band lead and never lifts it over that tank.
        bool boostCapped = false;
    };

    inline float PredictedHealHealth(HealingCandidate const& candidate)
    {
        if (!candidate.maxHealth)
            return 100.0f;
        auto const remaining = candidate.incomingDamage >= candidate.health
            ? 0 : candidate.health - candidate.incomingDamage;
        return 100.0f * remaining / candidate.maxHealth;
    }

    // The one effective-health number every heal decision classifies: incoming heals other healers are casting are
    // credited above the danger line (HealthWithIncoming, as the pick credits them) and the predicted incoming damage
    // comes off after. Triage, the reserve's tier and the top-up gate all read this, never the raw health percent.
    inline float HealEffectiveHealthPct(std::uint32_t health, std::uint32_t maxHealth, std::uint32_t incomingHeal,
                                        std::uint32_t incomingDamage, std::uint8_t lowHealth)
    {
        HealingCandidate candidate{};
        candidate.health = HealthWithIncoming(health, maxHealth, incomingHeal, lowHealth);
        candidate.maxHealth = maxHealth;
        candidate.incomingDamage = incomingDamage;
        return PredictedHealHealth(candidate);
    }

    inline bool NeedsPartyHealing(HealingCandidate const& candidate, HealingBands const& bands)
    {
        if (!candidate.health || !candidate.maxHealth)
            return false;
        float const health = PredictedHealHealth(candidate);
        // A heal in flight is not a guarantee of survival: never veto urgent help.
        return health < bands.almostFull && (!candidate.incomingHeal || health < bands.medium);
    }

    // The member's own band, before any hunt boost: 0 critical, 1 low, 2 medium, 3 above.
    inline unsigned HealingRawBand(HealingCandidate const& candidate, HealingBands const& bands)
    {
        float const health = PredictedHealHealth(candidate);
        return health < bands.critical ? 0 : health < bands.low ? 1 : health < bands.medium ? 2 : 3;
    }

    inline unsigned HealingUrgency(HealingCandidate const& candidate, HealingBands const& bands)
    {
        unsigned band = HealingRawBand(candidate, bands);
        // The tank heal bias over 10 lifts a tank's band, but never into critical: a really critical member (any role)
        // keeps the first band to itself, and a critical tank is there on its own health.
        float const lift = TankBandLift(bands);
        if (candidate.tank && !candidate.pet && lift > 0.0f && band > 1)
        {
            float const lowered = PredictedHealHealth(candidate) - lift;
            unsigned const lifted = lowered < bands.low ? 1 : lowered < bands.medium ? 2 : 3;
            band = std::max(1u, std::min(band, lifted));
        }
        if (candidate.hunted && !candidate.boostCapped && !candidate.tank && band > 0)
            --band;
        // Pets are a fallback, not competitors for an injured raid member's slot.
        return band + (candidate.pet ? 4 : 0);
    }

    // The hunt boost never lifts a non-tank over a tank in a more urgent band (t1105h review): over the whole list, a
    // hunted non-tank whose raw band a tank's band equals or beats keeps only the in-band lead (boostCapped). Run once
    // before the sort, so HealingPriority stays a per-candidate order (a pairwise rule would not be transitive).
    inline void CapHuntedBoost(std::vector<HealingCandidate>& candidates, HealingBands const& bands)
    {
        unsigned bestTank = 4;
        for (HealingCandidate const& candidate : candidates)
            if (candidate.tank && !candidate.pet)
                bestTank = std::min(bestTank, HealingRawBand(candidate, bands));
        for (HealingCandidate& candidate : candidates)
            candidate.boostCapped = candidate.hunted && !candidate.tank && bestTank <= HealingRawBand(candidate, bands);
    }

    // A visible eligible target prevents opportunistic pursuit behind a wall.
    // Explicit focus assignments may still use their normal reach prerequisite.
    inline void FilterHealingLineOfSight(std::vector<HealingCandidate>& candidates,
                                         bool focused, bool canReach)
    {
        bool const visible = std::any_of(candidates.begin(), candidates.end(),
            [](HealingCandidate const& candidate) { return candidate.inLos; });
        candidates.erase(std::remove_if(candidates.begin(), candidates.end(),
            [&](HealingCandidate const& candidate)
            { return !candidate.inLos && (!canReach || (visible && !focused)); }), candidates.end());
    }

    inline bool HealingPriority(HealingCandidate const& left, HealingCandidate const& right,
                                HealingBands const& bands)
    {
        unsigned const leftBand = HealingUrgency(left, bands);
        unsigned const rightBand = HealingUrgency(right, bands);
        if (leftBand != rightBand)
            return leftBand < rightBand;
        if (left.inLos != right.inLos)
            return left.inLos;
        float leftHealth = PredictedHealHealth(left);
        float rightHealth = PredictedHealHealth(right);
        // Small tank preference within a band; in emergencies the lowest health wins.
        if (leftBand != 0)
        {
            // The tank's lead is TankInBandLead (10 by default); a hunted member keeps its fixed 10.
            leftHealth -= left.tank ? std::max(TankInBandLead(bands), left.hunted ? 10.0f : 0.0f) :
                (left.hunted ? 10.0f : 0.0f);
            rightHealth -= right.tank ? std::max(TankInBandLead(bands), right.hunted ? 10.0f : 0.0f) :
                (right.hunted ? 10.0f : 0.0f);
        }
        if (leftHealth != rightHealth)
            return leftHealth < rightHealth;
        if (left.tank != right.tank)
            return left.tank;
        return left.guid < right.guid;
    }

    // Input is sorted by HealingPriority. Distribute only across the most urgent
    // band, so an extra healer never tops somebody up while an emergency waits.
    inline std::size_t HealingAssignment(std::vector<HealingCandidate> const& candidates,
                                         HealingBands const& bands, std::size_t healerOrdinal)
    {
        if (candidates.empty())
            return 0;
        unsigned const urgency = HealingUrgency(candidates.front(), bands);
        std::size_t count = 1;
        while (count < candidates.size() && HealingUrgency(candidates[count], bands) == urgency &&
               candidates[count].inLos == candidates.front().inLos)
            ++count;
        return healerOrdinal % count;
    }
}
