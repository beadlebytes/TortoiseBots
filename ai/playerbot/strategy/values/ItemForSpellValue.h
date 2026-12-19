#pragma once
#include "playerbot/PlayerbotAI.h"
#include "playerbot/strategy/AiObjectContext.h"
#include "playerbot/strategy/Value.h"
#include "ItemCountValue.h"

namespace ai
{
    class ItemForSpellValue : public ItemCalculatedValue<Item*>, public Qualified
	{
	public:
        ItemForSpellValue(PlayerbotAI* ai, std::string name = "item for spell") : ItemCalculatedValue<Item*>(ai, name), Qualified() {}
        virtual Item* CalculateItems() override;

    private:
        Item* GetItemFitsToSpellRequirements(Item* itemForSpell, SpellEntry const* spellInfo);
        Item* GetItemFitsToSpellRequirements(uint8 slot, SpellEntry const *spellInfo);
    };
}
