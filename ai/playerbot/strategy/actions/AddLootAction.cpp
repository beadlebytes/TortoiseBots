
#include <mutex>
#include "runtime/T4ParallelAudit.h"
#include <map>
#include "playerbot/playerbot.h"
#include "AddLootAction.h"

#include "playerbot/HoldObject.h"
#include "playerbot/LootObjectStack.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/ServerFacade.h"
#include "playerbot/policy/travel/TravelInstancePolicy.h"

#include "Maps/GridNotifiers.h"
#include "Maps/GridNotifiersImpl.h"
#include "Maps/CellImpl.h"

#include "playerbot/strategy/actions/DestroyItemAction.h"
#include "playerbot/strategy/actions/LootRollAction.h"
#include "../../policy/loot/LootWindowPolicy.h"
#include "../../policy/loot/BlockedTellPolicy.h"
#include "../../policy/loot/BlockerSightPolicy.h"
#include "playerbot/RunTuningConfig.h"

#include <atomic>

using namespace ai;
using namespace MaNGOS;

using namespace ai;

namespace
{
    // AiPlayerbot.LootBlockerNeedsSight (default 0): read once (RunTuningConfFlag), not a PlayerbotAIConfig member.
    // 1: a hostile near a corpse or node only blocks a non-leader's loot or gather when it can see the object
    // (BlockerSightPolicy.h); 0: every hostile in range blocks, as before.
    bool LootBlockerNeedsSightOn()
    {
        static bool const on = []()  // T4: read-only (magic static)
        {
            bool const read = TortoiseBots::RunTuningConfFlag("LootBlockerNeedsSight") != 0;
            sLog.outString("TortoiseBots: run switch AiPlayerbot.LootBlockerNeedsSight: %s (a hostile near a corpse or "
                "node blocks loot and gather only when it can see it)", read ? "on" : "off");
            return read;
        }();
        return on;
    }

    // Every hostile skipped because it cannot see the object, all bots together (the log line's n=).
    std::atomic<uint64_t> s_hiddenBlockersSkipped{0};

    // With the switch on, drops from hostiles each one that cannot see wo, logging "[BOT LOOT] ... out of its sight,
    // skipped (n=)" (BlockerSkipLogged decides which). what: "loot" or "gather", the path that asked.
    void DropHiddenBlockers(Player* bot, WorldObject* wo, std::list<Unit*>& hostiles, char const* what)
    {
        if (hostiles.empty() || !LootBlockerNeedsSightOn())
            return;

        float const x = wo->GetPositionX();
        float const y = wo->GetPositionY();
        float const z = wo->GetPositionZ();
        for (std::list<Unit*>::iterator it = hostiles.begin(); it != hostiles.end();)
        {
            Unit* hostile = *it;
            if (hostile->IsWithinLOS(x, y, z, true, kBlockerSightHeight))
            {
                ++it;
                continue;
            }

            uint64_t const n = ++s_hiddenBlockersSkipped;
            if (BlockerSkipLogged(n))
                sLog.outString("[BOT LOOT] %s: %s blocker '%s' (entry %u, level %u, %.1fy from %s) out of its sight, "
                    "skipped (n=%llu)", bot->GetName(), what, hostile->GetName(), hostile->GetEntry(),
                    hostile->GetLevel(), hostile->GetDistance(wo), wo->GetName(), (unsigned long long)n);
            it = hostiles.erase(it);
        }
    }
}

bool AddLootAction::Execute(Event& event)
{
    ObjectGuid guid = event.getObject();
    if (!guid)
        return false;

    bool const added = AI_VALUE(LootObjectStack*, "available loot")->Add(guid);
    if (added)
        RESET_AI_VALUE(bool, "has available loot");
    return added;
}

void AddAllLootAction::TellBlocked(Player* requester, ObjectGuid objectGuid, const std::string& text)
{
    if (bot->GetMap()->IsDungeon() || bot->IsInCombat())
        return;

    // Only a whisper that will really reach a real player is recorded: a
    // masterless pool bot, a bot requester or a silent bot never touches the
    // shared map, so it cannot mute the group or crowd out real entries.
    if (!requester || PlayerbotAIStorage::Instance().GetAI(requester) ||
        ai->HasStrategy("silent", BotState::BOT_STATE_NON_COMBAT) ||
        !ai->IsTellAllowed(requester) || !ai->IsSafe(requester))
        return;

    // One record shared by every bot, keyed by the group (or the requester
    // outside a group) and the object: the first companion to notice tells
    // the group, the rest stay quiet, and nobody repeats it for 10 minutes.
    static std::mutex blockedMutex;
    T4_STATIC_INIT("static AddLootAction.cpp:55");
    static std::map<std::pair<uint64_t, uint64_t>, time_t> blockedTold;

    Group* group = requester->GetGroup();
    const uint64_t owner = BlockedTellOwner(requester->GetObjectGuid().GetRawValue(),
        group ? group->GetId() : 0);

    {
        std::lock_guard<std::mutex> lock(blockedMutex);
        if (!BlockedTellAllowed(blockedTold, owner, objectGuid.GetRawValue(), time(nullptr)))
            return;
    }

    ai->TellError(requester, text);
}

bool AddAllLootAction::Execute(Event& event)
{
    Player* requester = event.GetOwner() ? event.GetOwner() : GetMaster();
    bool added = false;
    playerOrder = IsPlayerLootOrder(event.getSource(), event.GetOwner() != nullptr);

    if (playerOrder)
        RESET_AI_VALUE(uint8, "bag space");

    added |= ServicePendingWonLoot(ai, playerOrder);

    std::string text = event.GetParam();

    if (!text.empty())
    {
        std::list<ObjectGuid> objects = ChatHelper::parseGameobjects(text);

        for (auto& guid : objects)
            added |= AddLoot(requester, guid);
    }
    else
    {
        std::list<ObjectGuid> gos = context->GetValue<std::list<ObjectGuid>>("nearest game objects no los")->Get();
        for (std::list<ObjectGuid>::iterator i = gos.begin(); i != gos.end(); i++)
        {
            // A player's "loot" that names no object does not mean one that holds its user.
            GameObject* const go = playerOrder ? ai->GetGameObject(*i) : nullptr;
            if (go && HoldObject::Skips(bot, go->GetGOInfo(), HoldObject::From::Loot))
                continue;
            added |= AddLoot(requester, *i);
        }

        std::list<ObjectGuid> corpses = context->GetValue<std::list<ObjectGuid>>("nearest corpses")->Get();
        for (std::list<ObjectGuid>::iterator i = corpses.begin(); i != corpses.end(); i++)
            added |= AddLoot(requester, *i);
    }

    return added;
}

bool AddLootAction::isUseful()
{
    return true;
}

bool AddAllLootAction::isUseful()
{
    return true;
}

bool AddAllLootAction::AddLoot(Player* requester, ObjectGuid guid)
{
    if (playerOrder)
    {
        RESET_AI_VALUE(uint8, "bag space");
        RESET_AI_VALUE2(bool, "should loot object", std::to_string(guid.GetRawValue()));
    }

    // A player's "add all loot" run builds the target as the order it is; an automatic sweep
    // keeps the common-loot pickup filter.
    LootObject loot(bot, guid, playerOrder);

    if (ai->HasStrategy("debug loot", BotState::BOT_STATE_NON_COMBAT))
        loot.Refresh(bot, guid, true);

    WorldObject* wo = loot.GetWorldObject(bot);

    if (!wo)
    {
        wo = ai->GetWorldObject(guid);

        if (!wo)
            ai->TellDebug(requester, "Trying to add loot from " + std::to_string(guid) + " but it doesn't exists.", "debug loot");
        else
            ai->TellDebug(requester, "for trying to add loot from " + ChatHelper::formatWorldobject(wo), "debug loot");

        sLog.outDebug("[BOT LOOT] %s: AddLoot reject guid=%lu (no lootable WorldObject: creature corpse not this bot's to loot (round robin/tap), already looted, or wrong type)",
            bot->GetName(), guid.GetRawValue());
        return false;
    }
    else
    {
        ai->TellDebug(requester, "Add loot from " + ChatHelper::formatWorldobject(wo), "debug loot");
    }

    if (loot.IsEmpty())
    {
        ai->TellDebug(requester, "Loot object is empty.", "debug loot");
        sLog.outDebug("[BOT LOOT] %s: AddLoot reject guid=%lu (loot object empty: nothing lootable for this bot)",
            bot->GetName(), guid.GetRawValue());
        return false;
    }

    if (abs(wo->getPositionZ() - bot->getPositionZ()) > INTERACTION_DISTANCE)
    {
        ai->TellDebug(requester, "Object too high or low.", "debug loot");
        sLog.outDebug("[BOT LOOT] %s: AddLoot reject guid=%lu (z-diff %.1f > %.1f)",
            bot->GetName(), guid.GetRawValue(), (float)fabs(wo->getPositionZ() - bot->getPositionZ()), (float)INTERACTION_DISTANCE);
        return false;
    }

    if (!loot.IsLootPossible(bot))
    {
        ai->TellDebug(requester, "Looting is not possible.", "debug loot");
        sLog.outDebug("[BOT LOOT] %s: AddLoot reject guid=%lu (IsLootPossible=false)",
            bot->GetName(), guid.GetRawValue());
        return false;
    }

    float lootDistanceToUse = sPlayerbotAIConfig.lootDistance;

    Group* group = bot->GetGroup();

    bool isInGroup = group ? true : false;

    if (isInGroup)
    {
        // MASTER_LOOT and another member's loot turn are already handled centrally: the corpse
        // only reaches this action when LootObjectStack::Refresh's entitlement check let it
        // (MayLootCorpse), which covers the overworld too - the old dungeon-only check here left
        // master-looted world bosses open to whichever bot arrived first.
        if (ai->IsGroupLeader())
        {
            lootDistanceToUse = sPlayerbotAIConfig.lootDistance;
        }
        else
        {
            if (ai->HasActivePlayerMaster())
            {
                // Alt bots: use the full loot distance. Downstream safety checks
                // (the master safe range in LootObjectStack::OrderByDistance, free-move
                // range expansion) already prevent the bot from straying too far from the master.
                lootDistanceToUse = sPlayerbotAIConfig.lootDistance;
            }
            else
            {
                lootDistanceToUse = sPlayerbotAIConfig.groupMemberLootDistance;
            }
        }
    }
    else
    {
        lootDistanceToUse = sPlayerbotAIConfig.lootDistance;
    }

    float botDist = sServerFacade.getDistance2d(bot, wo);
    float masterDist = sServerFacade.getDistance2d(requester, wo);
    if (sServerFacade.IsDistanceGreaterThan(masterDist, lootDistanceToUse))
    {
        ai->TellDebug(requester, "Outside of loot range: " + std::to_string(lootDistanceToUse), "debug loot");
        sLog.outDebug("[BOT LOOT] %s: AddLoot reject guid=%lu (range: masterDist=%.1f > cap=%.1f; botDist=%.1f)",
            bot->GetName(), guid.GetRawValue(), masterDist, lootDistanceToUse, botDist);
        return false;
    }

    //check hostile units after distance checks, to avoid unnecessary calculations

    if (isInGroup && !ai->IsGroupLeader())
    {
        float MOB_AGGRO_DISTANCE = 10.0f;
        std::list<Unit*> hostiles = ai->GetAllHostileNPCNonPetUnitsAroundWO(wo, MOB_AGGRO_DISTANCE);
        DropHiddenBlockers(bot, wo, hostiles, "loot");

        if (hostiles.size() > 0)
        {
            std::ostringstream out;
            out << hostiles.front()->GetName() << " is blocking " << wo->GetName() << ", need to kill it or I will not loot";
            TellBlocked(requester, guid, out.str());
            sLog.outDebug("[BOT LOOT] %s: AddLoot reject guid=%lu (hostile '%s' within %.0fy of corpse, count=%zu)",
                bot->GetName(), guid.GetRawValue(), hostiles.front()->GetName(), MOB_AGGRO_DISTANCE, hostiles.size());
            return false;
        }
    }

    uint8 usedBagSpacePercent = AI_VALUE(uint8, "bag space");

    if (usedBagSpacePercent > 99 && !ai->CanLootSomethingFromWO(wo))
    {
        if (ai->HasQuestItemsInWOLootList(wo))
        {
            if (usedBagSpacePercent > 99 && ai->DoSpecificAction("destroy all gray"))
            {
                usedBagSpacePercent = AI_VALUE(uint8, "bag space");
            }

            if (usedBagSpacePercent > 99 && ai->DoSpecificAction("smart destroy item"))
            {
                usedBagSpacePercent = AI_VALUE(uint8, "bag space");
            }

            if (usedBagSpacePercent > 99)
            {
                ai->TellPlayer(requester, "Can not loot quest item, my bags are full", PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false);
                sLog.outDebug("[BOT LOOT] %s: AddLoot reject guid=%lu (bags full, quest item)", bot->GetName(), guid.GetRawValue());
                return false;
            }

        }

        if (usedBagSpacePercent > 99)
        {
            ai->TellError(requester, "There is some loot but I do not have free bag space, so not looting");
            sLog.outDebug("[BOT LOOT] %s: AddLoot reject guid=%lu (bags full)", bot->GetName(), guid.GetRawValue());
            return false;
        }
    }

    LootObjectStack* lootStack = AI_VALUE(LootObjectStack*, "available loot");
    // A player's explicit order is never vetoed by an earlier give-up on this object
    // (an empty/refused window or three failed opens), and its window does not record
    // a new one (StoreLootAction).
    if (playerOrder)
        lootStack->NotePlayerOrder(guid);

    bool added = lootStack->Add(guid, playerOrder);
    if (added || playerOrder)
        RESET_AI_VALUE(bool, "has available loot");
    sLog.outDebug("[BOT LOOT] %s: AddLoot queued guid=%lu (botDist=%.1f masterDist=%.1f cap=%.1f added=%d)",
        bot->GetName(), guid.GetRawValue(), botDist, masterDist, lootDistanceToUse, added ? 1 : 0);
    return added || playerOrder;
}

bool AddGatheringLootAction::isUseful()
{
    // The automatic node sweep stands down for a companion inside a dungeon or raid
    // (TravelInstancePolicy.h, same rule as travel #388). Map check first: the master
    // lookup is the dearer half and the open world is the common case.
    Map* map = bot->GetMap();
    bool const inInstance = map && (map->IsDungeon() || map->IsRaid());
    if (inInstance && GatherSweepBlockedByInstance(ai->HasRealPlayerMaster(), inInstance))
        return false;

    return AddAllLootAction::isUseful();
}

bool AddGatheringLootAction::AddLoot(Player* requester, ObjectGuid guid)
{
    // The bot's own sweep, not an order: the common-loot pickup filter applies.
    LootObject loot(bot, guid, false);

    WorldObject *wo = loot.GetWorldObject(bot);
    if (loot.IsEmpty() || !wo)
        return false;

    if (!sServerFacade.IsWithinLOSInMap(bot, wo))
        return false;

    if (loot.skillId == SKILL_NONE)
        return false;

    if (!loot.IsLootPossible(bot))
        return false;

    float gatheringDistanceToUse = sPlayerbotAIConfig.gatheringDistance;

    Group* group = bot->GetGroup();

    bool isInGroup = group ? true : false;
    bool isInDungeon = bot->GetMap()->IsDungeon();

    if (isInGroup && !ai->IsGroupLeader())
    {
        if (ai->HasActivePlayerMaster())
        {
            gatheringDistanceToUse = sPlayerbotAIConfig.groupMemberGatheringDistanceWithActiveMaster;
        }
        else
        {
            gatheringDistanceToUse = sPlayerbotAIConfig.groupMemberGatheringDistance;
        }
    }
    else if (ai->IsGroupLeader())
    {
        gatheringDistanceToUse = sPlayerbotAIConfig.gatheringDistance;
    }
    else
    {
        gatheringDistanceToUse = sPlayerbotAIConfig.gatheringDistance;
    }

    if (sServerFacade.IsDistanceGreaterThan(sServerFacade.getDistance2d(requester, wo), gatheringDistanceToUse))
    {
        return false;
    }

    //check hostile units after distance checks, to avoid unnecessary calculations

    float MOB_AGGRO_DISTANCE = 30.0f;
    std::list<Unit*> hostiles = ai->GetAllHostileNPCNonPetUnitsAroundWO(wo, MOB_AGGRO_DISTANCE);
    DropHiddenBlockers(bot, wo, hostiles, "gather");
    std::list<Unit*> strongHostiles;
    for (auto hostile : hostiles)
    {
        if (!(bot->GetLevel() > hostile->GetLevel() + 7))
        {
            strongHostiles.push_back(hostile);
        }
    }

    if (isInGroup && !ai->IsGroupLeader())
    {
        if (hostiles.size() > 0)
        {
            std::ostringstream out;
            out << hostiles.front()->GetName() << " is blocking " << wo->GetName() << ", need to kill it or I will not gather";
            TellBlocked(requester, guid, out.str());
            return false;
        }
    }
    else
    {
        if (strongHostiles.size() > 1)
        {
            std::ostringstream out;
            out << strongHostiles.front()->GetName() << " is blocking " << wo->GetName() << ", need to kill it or I will not gather";
            TellBlocked(requester, guid, out.str());
            return false;
        }
    }

    uint8 usedBagSpacePercent = AI_VALUE(uint8, "bag space");

    if (usedBagSpacePercent > 99 && !ai->CanLootSomethingFromWO(wo))
    {
        if (ai->HasQuestItemsInWOLootList(wo))
        {
            if (usedBagSpacePercent > 99 && ai->DoSpecificAction("destroy all gray"))
            {
                usedBagSpacePercent = AI_VALUE(uint8, "bag space");
            }

            if (usedBagSpacePercent > 99 && ai->DoSpecificAction("smart destroy item"))
            {
                usedBagSpacePercent = AI_VALUE(uint8, "bag space");
            }

            if (usedBagSpacePercent > 99)
            {
                ai->TellPlayer(requester, "Can not loot quest item, my bags are full", PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false);
                return false;
            }

        }

        if (usedBagSpacePercent > 99)
        {
            ai->TellError(requester, "There is some loot but I do not have free bag space, so not looting");
            return false;
        }
    }

    return AddAllLootAction::AddLoot(requester, guid);
}
