#pragma once
#include "playerbot/PlayerbotAI.h"

#include "playerbot/strategy/Action.h"
#include "RpgAction.h"
#include "playerbot/strategy/values/LastMovementValue.h"
#include <unordered_map>

namespace ai
{
    int RpgRelevanceCacheMode(); // AiPlayerbot.RpgRelevanceCache, read once

    class RpgSubAction;

    class ChooseRpgTargetAction : public Action {
    public:
        ChooseRpgTargetAction(PlayerbotAI* ai, std::string name = "choose rpg target") : Action(ai, name) {}

        virtual bool Execute(Event& event);
        virtual bool isUseful();

        std::unordered_map<ObjectGuid, float> GetTargets(Player* requester, bool debug = false);

        std::string GetRpgActionReason(ObjectGuid target) { auto reason = rgpActionReason.find(target); if (reason != rgpActionReason.end())  return reason->second; return ""; }

        // True while a travel target is picked, under way or cooling down: the
        // rpg layer must not hijack that journey. An arrived trip (WORK) is
        // not in flight - working the NPC the bot walked to is the rpg layer's job.
        static bool TravelJourneyInFlight(PlayerbotAI* ai);
    private:
        // One trigger of the bot's enabled rpg strategies, as getMaxRelevance reads it.
        // With AiPlayerbot.RpgRelevanceCache on, the list is built once per GetTargets call
        // instead of once per candidate target: only IsActive depends on the target.
        struct RpgRelevanceNode
        {
            Trigger* trigger;
            float relevance;            // the node's first relevance
            bool isRpg;                 // a handler is an RpgEnabled action
            // The last handler that is an RpgSubAction (context-owned, lives as long as the AI).
            // Its GetRpgActionName is asked per target: the craft one reads the rpg target.
            RpgSubAction* lastSubAction;
            std::string triggerName;
            // BOTPROF line "rpg eval <trigger>" (0 = not profiled): the per-target cost by trigger.
            uint16_t profSlot = 0;
        };
        std::vector<RpgRelevanceNode> BuildRpgRelevanceNodes();
        float getMaxRelevanceCached(GuidPosition guidP, std::vector<RpgRelevanceNode> const& nodes);
        float getMaxRelevance(GuidPosition guidP);
        bool HasSameTarget(ObjectGuid guid, uint32 max, std::list<ObjectGuid>& nearGuids);
        // HasSameTarget's count for all targets at once: raw guid of the rpg target -> bots of nearGuids that have it.
        std::unordered_map<uint64_t, uint32_t> CountBotsByTarget(std::list<ObjectGuid> const& nearGuids);
        // RpgRelevanceCache 2: scores the target both ways with the quest item roll won and logs a difference. Changes nothing.
        void CompareRelevance(GuidPosition const& guidP, std::vector<RpgRelevanceNode> const& nodes);

        std::unordered_map <ObjectGuid, std::string> rgpActionReason;
    };

    class ClearRpgTargetAction : public ChooseRpgTargetAction {
    public:
        ClearRpgTargetAction(PlayerbotAI* ai) : ChooseRpgTargetAction(ai, "clear rpg target") {}
    };

}