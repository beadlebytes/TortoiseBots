#include "playerbot/playerbot.h"
#include "AutoCompleteQuestAction.h"
#include "../../../runtime/HireLifecycle.h"
#include "../../../runtime/policy/hire/HireQuestPolicy.h"

using namespace ai;

namespace
{
// T4.1: namespace-scope constants (constant-initialized before main), not function-local statics built by the first
// turn that ran this action (the T4.0 audit's "static AutoCompleteQuestAction.cpp:16" and ":20").
constexpr uint32 kAutoCompleteQuests[] = {
    0,     //Dummy quest : please remove when a classic quest is found that needs to be skipped.
};

struct AutoCompleteObjective
{
    uint32 quest;
    uint8 objective;
};

constexpr AutoCompleteObjective kAutoCompleteObjectives[] = {
    {0,     0}
};

bool IsAutoCompleteQuest(uint32 questId)
{
    return std::find(std::begin(kAutoCompleteQuests), std::end(kAutoCompleteQuests), questId) != std::end(kAutoCompleteQuests);
}

bool IsAutoCompleteObjective(uint32 questId, uint8 objective)
{
    for (AutoCompleteObjective const& o : kAutoCompleteObjectives)
        if (o.quest == questId && o.objective == objective)
            return true;
    return false;
}
}

bool AutoCompleteQuestAction::Execute(Event& event)
{
    if (!TortoiseBots::HireMayDoQuests(TortoiseBots::HireLifecycle::Instance().IsHired(bot->GetObjectGuid())))
        return false;

    Player* requester = event.GetOwner() ? event.GetOwner() : GetMaster();

    bool completedQuest = false;

    bool isAutoCompleteQuest = false;
    bool isAutoCompleteObjective = false;

    // Check the bot's quest log for any active quests from the list
    for (uint8 slot = 0; slot < MAX_QUEST_LOG_SIZE; ++slot)
    {
        uint32 questId = GetQuestSlotIdCompat(bot, slot);
        if (!questId)
            continue;

        if (!ai->HasCheat(BotCheatMask::quest))
        {
            isAutoCompleteQuest = IsAutoCompleteQuest(questId);
        }
        else
            isAutoCompleteQuest = true;

        Quest const* pQuest = sObjectMgr.GetQuestTemplate(questId);
        if (!pQuest)
            continue;

        if (bot->GetQuestStatus(questId) == QUEST_STATUS_COMPLETE)
            continue;

        // Add quest items for quests that require items
        for (uint8 x = 0; x < QUEST_ITEM_OBJECTIVES_COUNT; ++x)
        {
            isAutoCompleteObjective = IsAutoCompleteObjective(questId, x);

            if (!isAutoCompleteQuest && !isAutoCompleteObjective)
                continue;

            uint32 id = pQuest->ReqItemId[x];
            uint32 count = pQuest->ReqItemCount[x];
            if (!id || !count)
                continue;

            uint32 curItemCount = bot->GetItemCount(id, true);

            ItemPosCountVec dest;
            uint8 msg = bot->CanStoreNewItem(NULL_BAG, NULL_SLOT, dest, id, count - curItemCount);
            if (msg == EQUIP_ERR_OK)
            {
                Item* item = bot->StoreNewItem(dest, id, true, Item::GenerateItemRandomPropertyId(id));
                bot->SendNewItem(item, count - curItemCount, true, false);
            }
        }

        // All creature/GO slain/casted (not required, but otherwise it will display "Creature slain 0/10")
        for (uint8 i = 0; i < QUEST_OBJECTIVES_COUNT; ++i)
        {
            isAutoCompleteObjective = IsAutoCompleteObjective(questId, i);

            if (!isAutoCompleteQuest && !isAutoCompleteObjective)
                continue;

            int32 creature = pQuest->ReqCreatureOrGOId[i];
            uint32 creaturecount = pQuest->ReqCreatureOrGOCount[i];

            if (uint32 spell_id = pQuest->ReqSpell[i])
            {
                for (uint16 z = 0; z < creaturecount; ++z)
                    bot->CastedCreatureOrGO(creature, ObjectGuid((creature > 0 ? HIGHGUID_UNIT : HIGHGUID_GAMEOBJECT), uint32(std::abs(creature)), 1u), spell_id);
            }
            else if (creature > 0)
            {
                if (CreatureInfo const* cInfo = sObjectMgr.GetCreatureTemplate(creature))
                    for (uint16 z = 0; z < creaturecount; ++z)
                        bot->KilledMonster(cInfo, ObjectGuid());
            }
            else if (creature < 0)
            {
                for (uint16 z = 0; z < creaturecount; ++z)
                    bot->CastedCreatureOrGO(-creature, ObjectGuid(), 0);
            }
        }

        if (!isAutoCompleteQuest)
            continue;


        // If the quest requires reputation to complete
        if (uint32 repFaction = pQuest->GetRepObjectiveFaction())
        {
            uint32 repValue = pQuest->GetRepObjectiveValue();
            uint32 curRep = bot->GetReputationMgr().GetReputation(repFaction);
            if (curRep < repValue)
                if (FactionEntry const* factionEntry = sFactionStore.LookupEntry(repFaction))
                    bot->GetReputationMgr().SetReputation(factionEntry, repValue);
        }

        // If the quest requires money
        int32 ReqOrRewMoney = pQuest->GetRewOrReqMoney();
        if (ReqOrRewMoney < 0)
            bot->ModifyMoney(-ReqOrRewMoney);

        bot->CompleteQuest(questId);
        completedQuest = true;
    }

    if (completedQuest)
    {
        return true;
    }

    return false;
}

bool AutoCompleteQuestAction::isUseful()
{
    if (ai->HasActivePlayerMaster() && !ai->HasCheat(BotCheatMask::quest))
        return false;

    return true;
}
