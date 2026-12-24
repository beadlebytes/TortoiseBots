#pragma once
#include "playerbot/PlayerbotAI.h"
#include "playerbot/strategy/AiObjectContext.h"
#include "playerbot/strategy/Value.h"
#include "NearestUnitsValue.h"
#include "playerbot/PlayerbotAIConfig.h"

namespace ai
{
    class PossibleRpgTargetsValue : public NearestUnitsValue
	{
	public:
        PossibleRpgTargetsValue(PlayerbotAI* ai, float range = sPlayerbotAIConfig.rpgDistance);

        std::list<ObjectGuid> Calculate() override;

    protected:
        void FindUnits(std::list<Unit*> &targets) override;
        bool AcceptUnit(Unit* unit) override;

    public:
        static std::vector<uint32> allowedNpcFlags;

    private:
        void FindUnitsOld(std::list<Unit*>& targets);
        void CompareWithOld(std::list<Unit*> const& targets);

        // Read once per search by FindUnits, used by AcceptUnit.
        uint32 mode = 0;          // AiPlayerbot.CheapLookups
        bool skipPlayers = false; // AiPlayerbot.RpgTargetsSkipPlayers
        bool matchEntry = false;  // units with targetEntry, the travel target's entry, are always targets
        uint32 targetEntry = 0;
	};
}
