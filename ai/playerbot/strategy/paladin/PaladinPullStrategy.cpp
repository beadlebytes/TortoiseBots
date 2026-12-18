// Forward-ported from mod-playerbots Paladin/Strategy/PaladinPullStrategy.cpp
// Source: mod-playerbots@5397110
/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "PaladinPullStrategy.h"
#include "PlayerbotAI.h"
#include "Playerbots.h"
#include "playerbot/strategy/actions/BossTacticsActions.h"

std::string PaladinPullStrategy::GetPullActionName() const
{
    Unit* target = GetTarget();
    if (!target ||
        (!botAI->HasStrategy("tank", BOT_STATE_COMBAT) && !botAI->HasStrategy("tank", BOT_STATE_NON_COMBAT)))
    {
        return PullStrategy::GetPullActionName();
    }

    // Turtle's paladin taunt, Hand of Reckoning (trainer spell 51303 teaches 51302 at level 10), pulls from
    // its own range with no seal and no mana; Judgement needs a seal up first and reaches 10 yd, so a
    // paladin tank walked in on the pack or stood casting a seal (Deadmines 2026-12-17 G3 step 2, the
    // pullback refused with "casting 1"). The taunt gate's refusals (a taunt-immune unit) keep Judgement.
    if (botAI->CanCastSpell("hand of reckoning", target) &&
        !TauntRefusedByGate(botAI, botAI->GetBot(), target, "hand of reckoning"))
        return "hand of reckoning";

    if (botAI->CanCastSpell("judgement", target))
        return "judgement";

    return PullStrategy::GetPullActionName();
}

std::string PaladinPullStrategy::GetPreActionName() const
{
    if (botAI->HasStrategy("tank", BOT_STATE_COMBAT) || botAI->HasStrategy("tank", BOT_STATE_NON_COMBAT))
        return "";

    return PullStrategy::GetPreActionName();
}
