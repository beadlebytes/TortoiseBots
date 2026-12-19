#pragma once
#include "playerbot/PlayerbotAI.h"
#include "playerbot/strategy/AiObjectContext.h"
#include "playerbot/strategy/Value.h"
#include "ItemCountValue.h"

namespace ai
{
    class ItemsUsefulToGiveValue : public ItemCalculatedValue< std::list<Item*>>, public Qualified
	{
	public:
        ItemsUsefulToGiveValue(PlayerbotAI* ai, std::string name = "useful to give") : ItemCalculatedValue(ai, name), Qualified() {}
        std::list<Item*> CalculateItems() override;

    private:
        bool IsTradingItem(uint32 entry);
    };

    class ItemsUsefulToEnchantValue : public ItemCalculatedValue< std::list<Item*>>, public Qualified
    {
    public:
        ItemsUsefulToEnchantValue(PlayerbotAI* ai, std::string name = "useful to enchant") : ItemCalculatedValue(ai, name), Qualified() {}
        std::list<Item*> CalculateItems() override;
    };
}