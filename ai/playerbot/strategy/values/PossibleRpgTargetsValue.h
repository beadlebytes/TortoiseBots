#pragma once
#include "playerbot/PlayerbotAI.h"
#include "playerbot/strategy/AiObjectContext.h"
#include "playerbot/strategy/Value.h"
#include "NearestUnitsValue.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/policy/rpg/CheapLookupsPolicy.h"

namespace ai
{
    class PossibleRpgTargetsValue : public NearestUnitsValue
	{
	public:
        PossibleRpgTargetsValue(PlayerbotAI* ai, float range = sPlayerbotAIConfig.rpgDistance);

        std::list<ObjectGuid> Calculate() override;
        std::list<ObjectGuid> Get() override;

        // Reads the list and says who asks (counted, log only).
        static std::list<ObjectGuid> AskedBy(cheaplookups::ListAsker asker, AiObjectContext* context);

    protected:
        void FindUnits(std::list<Unit*> &targets) override;
        bool AcceptUnit(Unit* unit) override;

    private:
        // For a travel target of entry 0 with RpgTargetsSkipPlayers 0: then players can be targets too.
        void FindPlayersToo(std::list<Unit*>& targets);

        // Read once per search by FindUnits, used by AcceptUnit.
        bool matchEntry = false; // units with targetEntry, the travel target's entry, are always targets
        uint32 targetEntry = 0;

        cheaplookups::ListUse use;
	};
}
