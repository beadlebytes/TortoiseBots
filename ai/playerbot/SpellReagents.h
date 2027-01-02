#pragma once
#include "playerbot/ServerFacade.h"

namespace ai
{
    // Does the bot carry what this spell takes? The core's own question (Spell::CheckItems), asked before a plan counts
    // on the cast. "has reagents for" answers yes for every spell under the item cheat, but the cheat does not reach the
    // core: a mage without a rune planned the same teleport again and again and was refused each time.
    inline bool CarriesSpellReagents(Player* bot, uint32 spellId)
    {
        SpellEntry const* spell = sServerFacade.LookupSpellInfo(spellId);
        if (!spell)
            return false;

        for (uint8 i = 0; i < MAX_SPELL_REAGENTS; ++i)
            if (spell->Reagent[i] > 0 && spell->ReagentCount[i] > 0 &&
                !bot->HasItemCount(spell->Reagent[i], spell->ReagentCount[i]))
                return false;

        return true;
    }
}
