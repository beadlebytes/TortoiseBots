#pragma once

// TankAddPickupPolicy — pure off-tank add-pickup rules (issue #905).
//
// Donor behaviour (mod-playerbots, read-only reference @ ed54b459):
// `PlayerbotAI::HasAggro` (Bot/PlayerbotAI.cpp) counts a mob as held when
// its victim is the bot, or — for any tank but the explicit main tank —
// when its victim is another tank; and `FindTankTargetSmartStrategy::
// IsBetter` (Ai/Base/Value/TankTargetValue.cpp) pins the explicitly flagged
// main tank to its current target while the group fields more than one
// tank. So the main tank keeps the skull and the off-tanks peel to loose
// adds first; a lone tank, or a group with no raid Main Tank flag, keeps
// the normal loose-add-first tournament.
//
// The shared "has aggro" value keeps victim==bot on purpose: raid DPS rows
// (wand-on-aggro, kite, pet torment) depend on it. Only the tank assist
// gate reads the wider rule, through TankHoldsCurrentTarget; the explicit
// main-tank pin lives in the tournament via MainTankPolicy.h.

namespace ai
{
    // Donor `PlayerbotAI::HasAggro` minus the validity preamble: the bot's
    // own mob is held, and — unless this bot is the explicit main tank — so
    // is a mob on another tank. An off-tank parked on the main tank's skull
    // therefore still counts as holding it and peels to loose adds.
    inline bool TankHoldsCurrentTarget(bool victimIsBot, bool victimIsTank, bool isExplicitMainTank)
    {
        if (victimIsBot)
            return true;

        return !isExplicitMainTank && victimIsTank;
    }

    // The rest of the assist gate. `tankTargetHeld` is TankHoldsCurrentTarget
    // for the tank target. A loose add on a party member is the tank's job
    // even while its current mob stands on somebody else: it holds nothing it
    // would give up, and waiting for that mob to die leaves the add on the
    // healer. A candidate another tank holds keeps the donor rule (return to
    // it only while holding the current mob); a held current mob at or below
    // LowHealth is finished before either switch, so a half-dead mob is not
    // left behind forever.
    inline bool TankSwitchesToTankTarget(bool holdsCurrent, bool tankTargetHeld,
        float currentHealthPct, float lowHealthPct)
    {
        if (holdsCurrent && currentHealthPct <= lowHealthPct)
            return false;

        if (!tankTargetHeld)
            return true;

        return holdsCurrent;
    }

    // Ordering inside the loose bucket (TankTargetValue's tournament): a mob
    // on the healer outranks a nearer one on anybody else — the healer's
    // death ends the pull — and the nearest breaks ties. Same rank as the
    // off-target taunt (AttackerOfNonTankPolicy.h).
    inline bool TankLooseAddBetter(bool newVictimIsHealer, float newDistance,
        bool oldVictimIsHealer, float oldDistance)
    {
        if (newVictimIsHealer != oldVictimIsHealer)
            return newVictimIsHealer;

        return newDistance < oldDistance;
    }
}
