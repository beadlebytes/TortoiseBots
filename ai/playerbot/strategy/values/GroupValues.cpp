
#include "playerbot/GroupMembers.h"
#include "playerbot/playerbot.h"
#include "GroupValues.h"
#include "playerbot/ServerFacade.h"
#include "playerbot/TravelMgr.h"
#include "AttackerCountValues.h"
#include "DpsTargetValue.h"
#include "EnemyPlayerValue.h"
#include "host/ModuleLog.h"

using namespace ai;

std::list<ObjectGuid> GroupMembersValue::Calculate()
{
    std::list<ObjectGuid> members;

    Group* group = bot->GetGroup();
    if (group)
    {
        for (Player* member : LiveGroupMembers(group))
        {
            members.push_back(member->getObjectGuid());
        }
    }
    else
        members.push_back(bot->getObjectGuid());

    return members;
}


bool IsFollowingPartyValue::Calculate()
{
    if (ai->GetGroupMaster() == bot)
        return true;

    if (ai->HasStrategy("follow", BotState::BOT_STATE_NON_COMBAT) ||
        ai->HasStrategy("wander", BotState::BOT_STATE_NON_COMBAT))
        return true;

    return false;
}

bool IsNearLeaderValue::Calculate()
{
    Player* groupMaster = ai->GetGroupMaster();

    if (!groupMaster)
        return false;

    if (groupMaster == bot)
        return true;

    return sServerFacade.getDistance2d(bot, ai->GetGroupMaster()) < sPlayerbotAIConfig.reactDistance;
}

uint32 GroupBoolCountValue::Calculate()
{
    uint32 count = 0;

    for (ObjectGuid guid : AI_VALUE(std::list<ObjectGuid>, "group members"))
    {
        Player* player = sObjectMgr.GetPlayer(guid);

        if (!player)
            continue;

        if (!ai->IsSafe(player))
            continue;

        if (!PlayerbotAIStorage::Instance().GetAI(player))
            continue;

        if (PAI_VALUE2(bool, "and", getQualifier()))
            return count++;
    }

    return count;
};

bool GroupBoolANDValue::Calculate()
{
    for (ObjectGuid guid : AI_VALUE(std::list<ObjectGuid>, "group members"))
    {
        Player* player = sObjectMgr.GetPlayer(guid);

        if (!player)
            continue;

        if (!ai->IsSafe(player))
            continue;

        if (!PlayerbotAIStorage::Instance().GetAI(player))
            continue;

        if (!PAI_VALUE2(bool,"and", getQualifier()))
            return false;
    }

    return true;
};

bool GroupBoolORValue::Calculate()
{
    for (ObjectGuid guid : AI_VALUE(std::list<ObjectGuid>, "group members"))
    {
        Player* player = sObjectMgr.GetPlayer(guid);

        if (!player)
            continue;

        if (!ai->IsSafe(player))
            continue;

        if (!PlayerbotAIStorage::Instance().GetAI(player))
            continue;

        if (PAI_VALUE2(bool, "and", getQualifier()))
            return true;
    }

    return false;
};

namespace
{
    // A kept yes, without working anything out: its age in whole seconds up to an hour, -1 = no or nothing kept.
    template <class T>
    int32 KeptYesAge(AiObjectContext* context, char const* name)
    {
        auto* const value = dynamic_cast<CalculatedValue<T>*>(context->GetValue<T>(name));
        if (!value || !value->HasCachedValue() || !value->LazyGet())
            return -1;
        uint32 low = 0, high = HOUR;
        while (low < high)
        {
            uint32 const mid = low + (high - low + 1) / 2;
            if (value->Expired(mid))
                low = mid;
            else
                high = mid - 1;
        }
        return (int32)low;
    }
}

void GroupReadyValue::CountOldFightAnswer(bool held)
{
    namespace OF = ai::OldFightAnswer;
    if (!oldFight.Check(OF::Counters(), held, WorldTimer::getMSTime()))
        return;
    int32 const attackers = KeptYesAge<bool>(context, "has attackers");
    int32 const enemies = KeptYesAge<bool>(context, "has enemy player targets");
    int32 const target = KeptYesAge<Unit*>(context, "dps target");
    // Values of their own, so the kept answers stay as they are.
    bool const yes = HasAttackersValue(ai).Get() || HasEnemyPlayersValue(ai).Get() || DpsTargetValue(ai).Get();
    int32 const age = std::max(attackers, std::max(enemies, target));
    if (oldFight.Asked(OF::Counters(), yes, age > 0 ? (uint32)age : 0))
        TB_LOG_BASIC("TortoiseBots: old fight answer bot=%s health=%u%% held=%us attackers=%ds enemies=%ds target=%ds fresh=no",
            bot->GetName(), (uint32)bot->GetHealthPercent(), oldFight.HeldMs() / 1000, attackers, enemies, target);
}

bool GroupReadyValue::Calculate()
{
    bool inDungeon = !WorldPosition(bot).isOverworld();

    for (ObjectGuid guid : AI_VALUE(std::list<ObjectGuid>, "group members"))
    {
        Player* member = sObjectMgr.GetPlayer(guid);

        if (!member)
            continue;

        if (inDungeon) // In dungeons all following members need to be alive before continuing.
        {
            PlayerbotAI* memberAi = PlayerbotAIStorage::Instance().GetAI(member);

            bool isFollowing = memberAi
                ? (memberAi->HasStrategy("follow", BotState::BOT_STATE_NON_COMBAT) ||
                    memberAi->HasStrategy("wander", BotState::BOT_STATE_NON_COMBAT))
                : true;

            if (!member->IsAlive() && isFollowing)
                return false;
        }
        //We only wait for members that are in range otherwise we might be waiting for bots stuck in dead loops forever.
        if (ai->GetGroupMaster() && sServerFacade.getDistance2d(member, ai->GetGroupMaster()) > sPlayerbotAIConfig.sightDistance)
            continue;

        // Between pulls the party drinks/eats together: like the donor
        // (GroupReadyValue, no attacker gate), hold movement until members
        // are topped up. The live hasAttackers conjunct released the wait the
        // moment a fight ended, so wounded/OOM bots walked on at once.
        // Still skip members already fighting (they are being healed, not
        // resting) and mana-less classes below. Grouped bots only: a solo
        // bot is its own only member, and holding it below almostFull would
        // freeze every wounded pool bot that is not eating - solo keeps the
        // old attacker-gated wait.
        bool const holdForRegen = bot->GetGroup() ||
            AI_VALUE_LAZY(bool, "has attackers") || AI_VALUE_LAZY(bool, "has enemy player targets") || AI_VALUE_LAZY(Unit*, "dps target");
        bool const heldForRegen = holdForRegen && member->GetHealthPercent() < sPlayerbotAIConfig.almostFullHealth && !member->IsInCombat();
        // Low mana holds a bot without a group whatever the answers say (below), so that is not counted.
        if (!inDungeon && member == bot && !bot->GetGroup())
            CountOldFightAnswer(heldForRegen && (!bot->GetPower(POWER_MANA) ||
                bot->GetPower(POWER_MANA) * 100.0f / bot->GetMaxPower(POWER_MANA) >= sPlayerbotAIConfig.mediumMana));
        if (heldForRegen)
            return false;

        if (!member->GetPower(POWER_MANA))
            continue;

        float mana = (static_cast<float> (member->GetPower(POWER_MANA)) / member->GetMaxPower(POWER_MANA)) * 100;

        if (mana < sPlayerbotAIConfig.mediumMana && !member->IsInCombat())
            return false;
    }

    return true;
};