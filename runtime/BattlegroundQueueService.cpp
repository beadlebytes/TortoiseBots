#include "BattlegroundQueueService.h"
#include "runtime/T4ParallelAudit.h"
#include "runtime/policy/pvp/AutonomousBgPolicy.h"
#include "runtime/policy/pvp/HumanBgDemandPolicy.h"
#include "BotActivityLease.h"

// pi-lens-ignore: clang:pp_file_not_found
#include "BotManager.h"
#include "AhBotSellerAccount.h"
#include "HireLifecycle.h"
#include "NearStay.h"
#include "RandomBotService.h"
#include "PlayerbotAIStorage.h"
#include "../ai/playerbot/PlayerbotAI.h"
#include "../ai/playerbot/PlayerbotAIConfig.h"
#include "../ai/playerbot/strategy/actions/BattleGroundJoinAction.h"
// pi-lens-ignore: clang:pp_file_not_found
#include "WorldSession.h"
// pi-lens-ignore: clang:pp_file_not_found
#include "ObjectAccessor.h"
// pi-lens-ignore: clang:pp_file_not_found
#include "Player.h"
// pi-lens-ignore: clang:pp_file_not_found
#include "ObjectMgr.h"
// pi-lens-ignore: clang:pp_file_not_found
#include "World.h"
// pi-lens-ignore: clang:pp_file_not_found
#include "Log.h"
// pi-lens-ignore: clang:pp_file_not_found
#include "Database/DatabaseEnv.h"
// pi-lens-ignore: clang:pp_file_not_found
#include "Battlegrounds/BattleGroundMgr.h"
// pi-lens-ignore: clang:pp_file_not_found
#include "Battlegrounds/BattleGround.h"
// pi-lens-ignore: clang:pp_file_not_found
#include "WorldPacket.h"
// pi-lens-ignore: clang:pp_file_not_found
#include "Opcodes.h"
// pi-lens-ignore: clang:pp_file_not_found
#include "Group/Group.h"
// pi-lens-ignore: clang:pp_file_not_found
#include "LFT/LFTMgr.h"
#ifndef MANGOSSERVER_LFTMGR_H
#error "TortoiseBots BG auto-queue requires the existing Penqle LFT lifecycle API"
#endif
// pi-lens-ignore: clang:pp_file_not_found
#include "Maps/Map.h"
#include "../host/ModuleLog.h"

#include <algorithm>
#include <utility>
#include <vector>

namespace TortoiseBots
{

namespace
{
struct HumanBgDemand
{
    BattleGroundQueueTypeId queueType;
    BattleGroundTypeId bgType;
    BattleGroundBracketId bracket;
    // Bots still wanted per side ([0] Alliance, [1] Horde), bots queued per
    // side in the current check, and bots to pull out of a running match so
    // waiting humans can enter.
    uint32 need[2] = {0, 0};
    uint32 queuedThisCheck[2] = {0, 0};
    uint32 evict[2] = {0, 0};
};

// One running instance that human demand can fill.
struct DemandInstance
{
    uint32 maxPerTeam = 0;
    uint32 spareSlots = 0;
    // Humans already inside or invited but not ported in yet, and everyone
    // (humans and bots) invited to this instance.
    uint32 humansIn[2] = {0, 0};
    uint32 invited[2] = {0, 0};
};

int BgSideIndex(Team team)
{
    if (team == ALLIANCE)
        return 0;
    if (team == HORDE)
        return 1;
    return -1;
}

// Battlegrounds the service fills: the three vanilla ones plus Turtle's own
// Sunnyglade Valley (type 5, map 27) and the Blood Ring 3v3 arena (type 4,
// map 26), see the core's SharedDefines.h / battleground_template.
bool IsServiceBgType(BattleGroundTypeId bgType)
{
    switch (bgType)
    {
        case BATTLEGROUND_WS:
        case BATTLEGROUND_AB:
        case BATTLEGROUND_AV:
        case BATTLEGROUND_SV:
        case BATTLEGROUND_BR:
            return true;
        default:
            return false;
    }
}

// The core's own Blood Ring join (BattleGroundMgr::ProcessQueueArenaJoin)
// takes max-level players only; bots keep to the same rule.
bool MeetsServiceTypeGate(::Player* bot, BattleGroundTypeId bgType)
{
    if (bgType == BATTLEGROUND_BR)
        return bot->GetLevel() >= sWorld.getConfig(CONFIG_UINT32_MAX_PLAYER_LEVEL);
    return true;
}

bool IsHumanPlayer(::Player* player)
{
    if (!player || !player->IsInWorld() || !player->GetSession())
        return false;
    if (player->GetSession()->IsHeadless())
        return false;
    return !BotManager::Instance().IsRandomBot(player->GetObjectGuid());
}

bool IsHumanParticipant(BattleGroundQueue::QueuedParticipantInfo const& info)
{
    if (!info.online)
        return false;
    return IsHumanPlayer(sObjectAccessor.FindPlayer(info.guid));
}

// Running instances of this type/bracket hold real players or have room for
// them, so bots fill them; a running arena never accepts anyone, so Blood
// Ring keeps using the queue-formation path only.
std::vector<DemandInstance> GetDemandInstances(BattleGroundTypeId bgType,
    BattleGroundBracketId bracket, BattleGround* bgTemplate,
    std::vector<BattleGroundQueue::QueuedParticipantInfo> const& participants,
    uint32 spareSlots, bool humansWantEntry)
{
    std::vector<DemandInstance> humanInstances;
    std::vector<DemandInstance> freeInstances;
    if (bgType == BATTLEGROUND_BR)
        return humanInstances;

    for (auto it = sBattleGroundMgr.GetBattleGroundsBegin(bgType);
        it != sBattleGroundMgr.GetBattleGroundsEnd(bgType); ++it)
    {
        BattleGround* bg = it->second;
        if (!bg || bg->GetBracketId() != bracket)
            continue;
        if (bg->GetStatus() != STATUS_WAIT_JOIN && bg->GetStatus() != STATUS_IN_PROGRESS)
            continue;

        DemandInstance instance;
        instance.maxPerTeam = bg->GetMaxPlayersPerTeam()
            ? bg->GetMaxPlayersPerTeam() : bgTemplate->GetMaxPlayersPerTeam();
        uint32 minPerTeam = bg->GetMinPlayersPerTeam()
            ? bg->GetMinPlayersPerTeam() : bgTemplate->GetMinPlayersPerTeam();
        instance.spareSlots = HumanBgSpareSlots(minPerTeam, instance.maxPerTeam, spareSlots);
        instance.invited[0] = bg->GetInvitedCount(ALLIANCE);
        instance.invited[1] = bg->GetInvitedCount(HORDE);

        for (auto const& playerPair : bg->GetPlayers())
        {
            Player* member = sObjectAccessor.FindPlayer(playerPair.first);
            if (!IsHumanPlayer(member))
                continue;
            int side = BgSideIndex(member->GetTeam());
            if (side >= 0)
                ++instance.humansIn[side];
        }
        // A human invited to this instance counts as demand even before the
        // port, so the top-up does not stop in the invite window.
        for (auto const& participant : participants)
        {
            if (!participant.isInvited || participant.invitedInstanceId != bg->GetInstanceID())
                continue;
            if (participant.bgTypeId != bgType || participant.bracketId != bracket)
                continue;
            if (!IsHumanParticipant(participant))
                continue;
            if (bg->GetPlayers().find(participant.guid) != bg->GetPlayers().end())
                continue;
            int side = BgSideIndex(participant.team);
            if (side >= 0)
                ++instance.humansIn[side];
        }

        bool hasHuman = instance.humansIn[0] || instance.humansIn[1];
        if (hasHuman)
            humanInstances.push_back(instance);
        else if (humansWantEntry)
            freeInstances.push_back(instance);
    }
    // A match that already holds a real player is the one to fill; a bot-only
    // match only counts when waiting humans have no human match to join.
    return humanInstances.empty() ? freeInstances : humanInstances;
}

std::vector<HumanBgDemand> GetHumanBgDemands()
{
    int configuredSpare = sPlayerbotAIConfig.randomBotBgSpareSlots;
    uint32 spareSlots = configuredSpare > 0 ? uint32(configuredSpare) : 0;

    std::vector<HumanBgDemand> demands;
    for (uint32 queueIndex = 1; queueIndex < MAX_BATTLEGROUND_QUEUE_TYPES; ++queueIndex)
    {
        BattleGroundQueueTypeId queueType = BattleGroundQueueTypeId(queueIndex);
        BattleGroundTypeId bgType = sServerFacade.BGTemplateId(queueType);
        if (!IsServiceBgType(bgType))
            continue;

        BattleGround* bgTemplate = sBattleGroundMgr.GetBattleGroundTemplate(bgType);
        if (!bgTemplate)
            continue;

        for (uint32 bracketIndex = 0; bracketIndex < MAX_BATTLEGROUND_BRACKETS; ++bracketIndex)
        {
            BattleGroundBracketId bracket = BattleGroundBracketId(bracketIndex);
            std::vector<BattleGroundQueue::QueuedParticipantInfo> participants =
                sBattleGroundMgr.GetQueuedParticipants(queueType, bracket);
            uint32 waiting[2] = {0, 0};
            uint32 humansWaiting[2] = {0, 0};
            for (auto const& participant : participants)
            {
                if (participant.bgTypeId != bgType || participant.bracketId != bracket)
                    continue;
                if (participant.isInvited || !participant.online)
                    continue;
                int side = BgSideIndex(participant.team);
                if (side < 0)
                    continue;
                ++waiting[side];
                if (IsHumanParticipant(participant))
                    ++humansWaiting[side];
            }
            bool humansWantEntry = humansWaiting[0] || humansWaiting[1];

            // Running matches with a real player (or room for a waiting one)
            // keep getting topped up after launch; the queue-formation target
            // only applies when there is no match to fill.
            std::vector<DemandInstance> instances = GetDemandInstances(bgType,
                bracket, bgTemplate, participants, spareSlots, humansWantEntry);
            if (instances.empty() && !humansWantEntry)
                continue;

            HumanBgDemand demand{queueType, bgType, bracket};
            if (instances.empty())
            {
                uint32 queueFloor = bgType == BATTLEGROUND_AV
                    ? sWorld.getConfig(CONFIG_UINT32_AV_MIN_PLAYERS_IN_QUEUE) : 0;
                for (int side = 0; side < 2; ++side)
                {
                    uint32 desired = HumanBgFormationBots(
                        bgTemplate->GetMinPlayersPerTeam(),
                        bgTemplate->GetMaxPlayersPerTeam(),
                        humansWaiting[side], spareSlots, queueFloor);
                    uint32 waitingBots = waiting[side] > humansWaiting[side]
                        ? waiting[side] - humansWaiting[side] : 0;
                    demand.need[side] = HumanBgSideNeed(desired, waitingBots);
                }
            }
            else
            {
                uint32 maxTotal = 0;
                uint32 spareTotal = 0;
                uint32 humansInTotal[2] = {0, 0};
                uint32 botsInTotal[2] = {0, 0};
                for (DemandInstance const& instance : instances)
                {
                    maxTotal += instance.maxPerTeam;
                    spareTotal += instance.spareSlots;
                    for (int side = 0; side < 2; ++side)
                    {
                        humansInTotal[side] += instance.humansIn[side];
                        botsInTotal[side] += instance.invited[side] > instance.humansIn[side]
                            ? instance.invited[side] - instance.humansIn[side] : 0;
                    }
                }
                for (int side = 0; side < 2; ++side)
                {
                    uint32 desired = HumanBgDesiredBots(maxTotal,
                        humansInTotal[side] + humansWaiting[side], spareTotal);
                    uint32 waitingBots = waiting[side] > humansWaiting[side]
                        ? waiting[side] - humansWaiting[side] : 0;
                    demand.need[side] = HumanBgSideNeed(desired,
                        botsInTotal[side] + waitingBots);
                    uint32 evict = HumanBgEvictionsNeeded(botsInTotal[side], desired);
                    if (evict > kHumanBgDemandPerSidePerCheck)
                        evict = kHumanBgDemandPerSidePerCheck;
                    demand.evict[side] = evict;
                }
            }
            demands.push_back(demand);
        }
    }
    return demands;
}

// Pull bots out of running matches when more real players are waiting than
// the spare slots can take. The core's leave path refuses in combat, so this
// calls the generic Player::LeaveBattleground directly, the same transition
// the native handler performs.
void EvictBotsForHumanDemand(HumanBgDemand const& demand)
{
    if (!demand.evict[0] && !demand.evict[1])
        return;

    // Preferred: matches that already hold a real player, so a waiting human
    // joins that match instead of an unrelated bot-only one. Collect players
    // first: leaving mutates the BG player map and can free a match.
    std::vector<std::pair<Player*, int>> preferred;
    std::vector<std::pair<Player*, int>> other;
    for (auto it = sBattleGroundMgr.GetBattleGroundsBegin(demand.bgType);
        it != sBattleGroundMgr.GetBattleGroundsEnd(demand.bgType); ++it)
    {
        BattleGround* bg = it->second;
        if (!bg || bg->GetBracketId() != demand.bracket)
            continue;
        if (bg->GetStatus() != STATUS_WAIT_JOIN && bg->GetStatus() != STATUS_IN_PROGRESS)
            continue;

        bool hasHuman = false;
        std::vector<std::pair<Player*, int>> bots;
        for (auto const& playerPair : bg->GetPlayers())
        {
            Player* member = sObjectAccessor.FindPlayer(playerPair.first);
            if (!member || !member->IsInWorld() || !member->GetSession())
                continue;
            int side = BgSideIndex(member->GetTeam());
            if (side < 0)
                continue;
            if (IsHumanPlayer(member))
            {
                hasHuman = true;
                continue;
            }
            if (!member->GetSession()->IsHeadless())
                continue;
            if (!BotManager::Instance().IsRandomBot(member->GetObjectGuid()))
                continue;
            if (!sPlayerbotAIConfig.hireAllowPvP &&
                HireLifecycle::Instance().IsHired(member->GetObjectGuid()))
                continue;
            if (PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(member))
                if (ai->HasActivePlayerMaster())
                    continue;
            bots.emplace_back(member, side);
        }
        std::vector<std::pair<Player*, int>>& target = hasHuman ? preferred : other;
        target.insert(target.end(), bots.begin(), bots.end());
    }

    uint32 evicted[2] = {0, 0};
    auto evictFrom = [&](std::vector<std::pair<Player*, int>> const& candidates)
    {
        for (auto const& candidate : candidates)
        {
            int side = candidate.second;
            if (evicted[side] >= demand.evict[side])
                continue;
            Player* bot = candidate.first;
            if (!bot->InBattleGround())
                continue;
            bot->LeaveBattleground();
            if (bot->InBattleGround())
                continue;
            ++evicted[side];
            if (PlayerbotAI* botAi = PlayerbotAIStorage::Instance().GetAI(bot))
                ai::ResetBattlegroundState(botAi);
        }
    };
    evictFrom(preferred);
    evictFrom(other);

    if (evicted[0] || evicted[1])
        TB_LOG_DEBUG("TortoiseBots: BG auto-queue evicted %u/%u %s bots for waiting human players (bracket %u)",
            evicted[0], evicted[1],
            demand.bgType == BATTLEGROUND_AV ? "AV" :
            demand.bgType == BATTLEGROUND_WS ? "WSG" :
            demand.bgType == BATTLEGROUND_AB ? "AB" :
            demand.bgType == BATTLEGROUND_SV ? "SV" : "BG",
            uint32(demand.bracket));
}
}

BattlegroundQueueService& BattlegroundQueueService::Instance()
{
    static BattlegroundQueueService instance;
    return instance;
}

void BattlegroundQueueService::Initialize()
{
    if (m_initialized)
        return;
    m_initialized = true;
    m_elapsedMs = 0;
    m_demandElapsedMs = 0;

    if (!sPlayerbotAIConfig.enabled || !sPlayerbotAIConfig.randomBotBgEnabled)
    {
        TB_LOG_BASIC("TortoiseBots: BG auto-queue disabled (ai %u bg %u)",
            sPlayerbotAIConfig.enabled, sPlayerbotAIConfig.randomBotBgEnabled);
        return;
    }

    TB_LOG_BASIC("TortoiseBots: demand-aware BG auto-queue enabled interval %u max %u, human demand every %u ms up to %u (WSG/AB/AV/SV/BR, guid 1337 bypass, core BattleGroundMgr ownership)",
        sPlayerbotAIConfig.randomBotBgQueueInterval, sPlayerbotAIConfig.randomBotBgMaxQueuePerInterval,
        kHumanBgDemandIntervalMs, kHumanBgDemandMaxPerCheck);
}

bool BattlegroundQueueService::IsEligible(::Player* bot) const
{
    if (!bot)
        return false;
    if (!bot->IsInWorld())
        return false;
    if (!bot->GetSession() || !bot->GetSession()->IsHeadless())
        return false;
    if (AhBotSellerAccount::Instance().IsSellerGuid(bot->GetGUIDLow()))
        return false;
    // In-memory live Headless/random selection: only random bots discovered
    // via RandomBotService's RNDBOT pool (pinned included). Owned/manual bots
    // remain human-driven. Hired companions never queue on their own: with
    // HireAllowPvP they ride only in their master's group queue.
    if (!BotManager::Instance().IsRandomBot(bot->GetObjectGuid()))
        return false;
    if (!sPlayerbotAIConfig.hireAllowPvP &&
        HireLifecycle::Instance().IsHired(bot->GetObjectGuid()))
        return false;
    if (bot->InBattleGround())
        return false;
    if (bot->InBattleGroundQueue())
        return false;
    if (!bot->HasFreeBattleGroundQueueId())
        return false;
    // Deserter debuff and generic BG join gate.
    if (!bot->CanJoinToBattleground())
        return false;
    if (bot->IsBeingTeleported())
        return false;
    if (bot->IsTaxiFlying())
        return false;
    if (bot->IsInCombat())
        return false;
    if (!bot->IsAlive())
        return false;
    if (bot->GetLevel() < 10)
        return false;
    // Solo or group leader only; non-leader group members cannot queue solo
    // without splitting the group (donor crash fix).
    if (bot->GetGroup() && !bot->GetGroup()->IsLeader(bot->GetObjectGuid()))
        return false;
    // Do not queue bots actively piloted by a real player master.
    if (PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot))
        if (ai->HasActivePlayerMaster())
            return false;
    // Cross-feature arbitration without new core seam: reject bots already
    // queued/in-offer in native LFT and bots currently in a dungeon/instance.
    if (sLFTMgr.IsQueued(bot->GetObjectGuid()) || sLFTMgr.IsInOffer(bot->GetObjectGuid()))
        return false;
    if (Map* map = bot->FindMap())
        if (map->IsDungeon() || map->IsBattleGround())
            return false;
    // Lease arbitration (issue #89): host guards above stay authoritative.
    if (!BotActivityLeaseManager::Instance().IsAvailableForBackground(bot->GetGUIDLow()))
        return false;
    // Must have at least one WSG/AB/AV/SV/BR type accessible by level.
    bool hasEligibleType = false;
    for (uint32 i = 1; i < MAX_BATTLEGROUND_QUEUE_TYPES; ++i)
    {
        BattleGroundQueueTypeId q = BattleGroundQueueTypeId(i);
        BattleGroundTypeId bgType = sServerFacade.BGTemplateId(q);
        if (!IsServiceBgType(bgType))
            continue;
        BattleGround* bg = sBattleGroundMgr.GetBattleGroundTemplate(bgType);
        if (!bg)
            continue;
        if (!bot->GetBGAccessByLevel(bgType))
            continue;
        if (!MeetsServiceTypeGate(bot, bgType))
            continue;
        if (bot->InBattleGroundQueueForBattleGroundQueueType(q))
            continue;
        hasEligibleType = true;
        break;
    }
    if (!hasEligibleType)
        return false;

    return true;
}

bool BattlegroundQueueService::IsGroupFullyBotOwned(::Group* group) const
{
    if (!group)
        return false;
    for (auto const& slot : group->GetMemberSlots())
    {
        Player* member = sObjectAccessor.FindPlayer(slot.guid);
        if (!member || !member->IsInWorld())
            return false;
        WorldSession* sess = member->GetSession();
        if (!sess || !sess->IsHeadless())
            return false;
        if (!BotManager::Instance().IsRandomBot(slot.guid))
            return false;
        if (PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(member))
            if (ai->HasActivePlayerMaster())
                return false;
    }
    return true;
}

bool BattlegroundQueueService::HasLiveNonBotMember(::Group* group) const
{
    if (!group)
        return false;
    for (auto const& slot : group->GetMemberSlots())
    {
        Player* member = sObjectAccessor.FindPlayer(slot.guid);
        if (!member || !member->IsInWorld())
            continue; // offline/non-live -> not considered live
        WorldSession* sess = member->GetSession();
        if (!sess || !sess->IsHeadless())
            return true;
        if (!BotManager::Instance().IsRandomBot(slot.guid))
            return true;
        if (PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(member))
            if (ai->HasActivePlayerMaster())
                return true;
    }
    return false;
}

void BattlegroundQueueService::PruneOwnedQueueSet()
{
    // Build live queued (guid, queueType) pairs from in-memory BotManager
    // snapshot (no DB, no world scan). Prune any owned pair no longer queued
    // or no longer live - covers native leave/logout/external removal.
    std::unordered_set<uint64_t> liveQueued;
    for (Player* p : BotManager::Instance().GetAllBots())
    {
        if (!p || !p->InBattleGroundQueue())
            continue;
        for (uint32 i = 1; i < MAX_BATTLEGROUND_QUEUE_TYPES; ++i)
        {
            BattleGroundQueueTypeId q = BattleGroundQueueTypeId(i);
            BattleGroundTypeId bgType = sServerFacade.BGTemplateId(q);
            if (!IsServiceBgType(bgType))
                continue;
            if (p->InBattleGroundQueueForBattleGroundQueueType(q))
                liveQueued.insert(EncodeOwnedKey(p->GetObjectGuid().GetCounter(), uint32_t(q)));
        }
    }
    std::vector<uint64_t> pruned;
    for (auto it = m_ownedQueuedGuids.begin(); it != m_ownedQueuedGuids.end(); )
    {
        if (liveQueued.find(*it) == liveQueued.end())
        {
            pruned.push_back(*it);
            it = m_ownedQueuedGuids.erase(it);
        }
        else
            ++it;
    }
    // Release the BgQueued lease only when the guid holds no other live
    // owned queue entry (leases are per-bot, ownership is per queueType).
    for (uint64_t key : pruned)
    {
        uint32_t guidLow = uint32_t(key >> 32);
        bool stillOwned = false;
        for (uint64_t live : m_ownedQueuedGuids)
            if (uint32_t(live >> 32) == guidLow) { stillOwned = true; break; }
        if (!stillOwned)
            BotActivityLeaseManager::Instance().Release(guidLow, BotActivity::BgQueued);
    }
}

bool BattlegroundQueueService::TryQueue(::Player* bot, uint32 queueTypeValue)
{
    if (!IsEligible(bot) || queueTypeValue >= MAX_BATTLEGROUND_QUEUE_TYPES)
        return false;

    // W2b (planner): the join writes the global BG queue (HandleBattlemasterJoinOpcode). Its callers are this service's
    // Update (the world thread, outside any bot turn), so this is a backstop: a world turn that ever reaches it asks a
    // serial turn (mode 2: not queued now, the next interval retries) or counts the would-ask (mode 1).
    if (TortoiseBots::T4::PhaseBot().tier && TortoiseBots::T4::DeferToSerialTurn(bot->GetGUIDLow(), "bg queue join"))
        return false;

    BattleGroundQueueTypeId queueType = BattleGroundQueueTypeId(queueTypeValue);
    BattleGroundTypeId bgType = sServerFacade.BGTemplateId(queueType);
    if (!IsServiceBgType(bgType))
        return false;

    BattleGround* bg = sBattleGroundMgr.GetBattleGroundTemplate(bgType);
    if (!bg || !bot->GetBGAccessByLevel(bgType) || !MeetsServiceTypeGate(bot, bgType) ||
        bot->InBattleGroundQueueForBattleGroundQueueType(queueType))
        return false;

    uint32 instanceId = 0;
    uint8 joinAsGroup = (bot->GetGroup() && bot->GetGroup()->IsLeader(bot->GetObjectGuid())) ? 1 : 0;
    if (bot->GetGroup() && !joinAsGroup)
        return false;
    // The module's own auto-queue never starts a queue from a party with a
    // hire in it: the core's group path would queue its members, and the
    // HireLifecycle sweep owns hires queued any other way (human master).
    if (!sPlayerbotAIConfig.hireAllowPvP && bot->GetGroup())
        for (auto const& slot : bot->GetGroup()->GetMemberSlots())
            if (HireLifecycle::Instance().IsHired(slot.guid))
                return false;
    // AV cannot queue as group in core (BattleGroundHandler returns early
    // for bgTypeId==BATTLEGROUND_AV && joinAsGroup). Force solo to avoid
    // silent failure and never report success for joinAsGroup AV.
    // Blood Ring is a 3v3 arena: a bot group of any other size cannot fill
    // one side, so it queues solo as well.
    if (bgType == BATTLEGROUND_AV || bgType == BATTLEGROUND_BR)
        joinAsGroup = 0;
    else if (joinAsGroup)
    {
        // WSG/AB group safety: fallback to solo only when non-bot members
        // are offline/non-live; skip rather than solo-queue if any live
        // non-bot/human member would be silently pulled.
        if (!IsGroupFullyBotOwned(bot->GetGroup()))
        {
            if (HasLiveNonBotMember(bot->GetGroup()))
            {
                TB_LOG_DEBUG("TortoiseBots: BG auto-queue %s group has live non-bot/human member -> skip (would silently pull)", bot->GetName());
                return false;
            }
            TB_LOG_DEBUG("TortoiseBots: BG auto-queue %s group not all Headless random bots (offline/non-live) -> fallback solo", bot->GetName());
            joinAsGroup = 0;
        }
    }

    // Atomic all-or-nothing BgQueued acquisition (30-minute lease, issue #89).
    // A Trading/LFT/PlayerMaster member aborts the whole group queue with
    // rollback so no partial queueing occurs.
    std::vector<uint32_t> leaseGuids;
    leaseGuids.push_back(bot->GetObjectGuid().GetCounter());
    if (joinAsGroup)
    {
        if (Group* grp = bot->GetGroup())
            for (auto const& slot : grp->GetMemberSlots())
                if (slot.guid.GetCounter() != bot->GetObjectGuid().GetCounter())
                    leaseGuids.push_back(slot.guid.GetCounter());
    }
    struct LeaseAttempt
    {
        uint32_t guidLow;
        BotActivity previousActivity;
    };
    std::vector<LeaseAttempt> acquired;
    auto rollbackLeases = [&]()
    {
        for (LeaseAttempt const& attempt : acquired)
        {
            // A same-activity re-acquire did not create ownership for this
            // attempt; keep the existing BgQueued lease intact.
            if (attempt.previousActivity == BotActivity::BgQueued)
                continue;
            BotActivity restore = attempt.previousActivity == BotActivity::Grinding
                ? BotActivity::Grinding : BotActivity::Idle;
            BotActivityLeaseManager::Instance().Release(attempt.guidLow, BotActivity::BgQueued, restore);
        }
    };
    for (uint32_t guidLow : leaseGuids)
    {
        BotActivity previousActivity = BotActivityLeaseManager::Instance().GetActivity(guidLow);
        if (!BotActivityLeaseManager::Instance().TryAcquire(guidLow, BotActivity::BgQueued, 1800000))
        {
            rollbackLeases();
            return false;
        }
        acquired.push_back(LeaseAttempt{guidLow, previousActivity});
    }
    // Leases held for the atomic group attempt; core rejection below rolls back.

    // Native command path via WorldSession::HandleBattlemasterJoinOpcode
    // with guid 1337 bypass (core queued-via-command check) so no nearby
    // battlemaster unit is required. Uses direct handler to avoid headless
    // recvQueue drain (World::UpdateSessions never drains headless).
    ObjectGuid guid(uint64(1337));
    WorldPacket packet(CMSG_BATTLEMASTER_JOIN, 20);

#ifdef MANGOSBOT_ZERO
    uint32 mapId = bg->GetMapId();
    // Fallback if template map is zero (should not happen for Vanilla
    // WSG/AB/AV, but fail closed rather than sending 0).
    if (!mapId)
    {
        TB_LOG_DETAIL("TortoiseBots: BG auto-queue no map for bgType %u for bot %s", bgType, bot->GetName());
        rollbackLeases();
        return false;
    }
    packet << guid << mapId << instanceId << joinAsGroup;
#else
    packet << guid << uint32(bgType) << instanceId << joinAsGroup;
#endif

    // WorldSession::HandleBattlemasterJoinOpcode is the native handler that
    // owns queue/invite/cancellation state (BattleGroundMgr/BattleGroundQueue).
    // Invites are delivered via SMSG_BATTLEFIELD_STATUS and handled by the
    // existing PlayerbotAI BGStatusAction -> HandleBattleFieldPortOpcode path.
    bot->GetSession()->HandleBattlemasterJoinOpcode(packet);

    const char* name = "BG";
    if (bgType == BATTLEGROUND_WS) name = "WSG";
    else if (bgType == BATTLEGROUND_AB) name = "AB";
    else if (bgType == BATTLEGROUND_AV) name = "AV";
    else if (bgType == BATTLEGROUND_SV) name = "SV";
    else if (bgType == BATTLEGROUND_BR) name = "BR";

    // Verify native queue ownership: core silently drops AV joinAsGroup and
    // other invalid joins; never report success if not actually queued.
    if (!bot->InBattleGroundQueueForBattleGroundQueueType(queueType))
    {
        TB_LOG_DETAIL("TortoiseBots: BG auto-queue %s (%s) not queued (core rejected joinAsGroup=%u)", bot->GetName(), name, joinAsGroup);
        rollbackLeases();
        return false;
    }
    // In-memory ownership as (guidLow, queueType) pairs: track only GUIDs
    // the core actually queued for this queueType so an excluded
    // bracket/offline group member is never mistaken for a service-owned
    // entry and a separate manual queueType is not cancelled on master reclaim.
    m_ownedQueuedGuids.insert(EncodeOwnedKey(bot->GetObjectGuid().GetCounter(), uint32_t(queueType)));
    if (joinAsGroup)
    {
        if (Group* grp = bot->GetGroup())
            for (auto const& slot : grp->GetMemberSlots())
            {
                if (slot.guid.GetCounter() == bot->GetObjectGuid().GetCounter())
                    continue;
                Player* member = sObjectAccessor.FindPlayer(slot.guid);
                if (member && member->InBattleGroundQueueForBattleGroundQueueType(queueType))
                    m_ownedQueuedGuids.insert(EncodeOwnedKey(slot.guid.GetCounter(), uint32_t(queueType)));
            }
        // Release leases for group members the core did not actually queue
        // (excluded bracket/offline) so no ghost BgQueued lingers to timeout.
        for (LeaseAttempt const& attempt : acquired)
        {
            bool owned = false;
            for (uint64_t key : m_ownedQueuedGuids)
                if (uint32_t(key >> 32) == attempt.guidLow) { owned = true; break; }
            if (!owned)
            {
                if (attempt.previousActivity == BotActivity::BgQueued)
                    continue;
                BotActivity restore = attempt.previousActivity == BotActivity::Grinding
                    ? BotActivity::Grinding : BotActivity::Idle;
                BotActivityLeaseManager::Instance().Release(attempt.guidLow, BotActivity::BgQueued, restore);
            }
        }
    }

    TB_LOG_DETAIL("TortoiseBots: BG auto-queue %s (%s) level %u team %u guid %s%s",
        bot->GetName(), name, bot->GetLevel(), bot->GetTeam(), bot->GetObjectGuid().GetString().c_str(),
        joinAsGroup ? " as group" : " solo");
    return true;
}

void BattlegroundQueueService::ReconcileMasterQueue()
{
    if (!sPlayerbotAIConfig.enabled || !sPlayerbotAIConfig.randomBotBgEnabled)
        return;
    if (m_ownedQueuedGuids.empty())
        return;
    PruneOwnedQueueSet();
    // Reconcile service-owned queued bots whose human master became active
    // before invite. Only touches (guid, queueType) pairs owned by this service
    // so manual/native queues are never cancelled. Uses the existing native
    // WorldSession::HandleBattleFieldPortOpcode action=0 leave path (no new core
    // seam, no queue internals from module, no second queue/thread). Fail-closed
    // map validation via GetBattleGroundTemplate/GetMapId before sending.
    std::vector<Player*> snapshot = BotManager::Instance().GetAllBots();
    for (Player* bot : snapshot)
    {
        if (!bot || !bot->InBattleGroundQueue())
            continue;
        if (bot->InBattleGround())
            continue;
        PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot);
        if (!ai || !ai->HasActivePlayerMaster())
            continue;
        WorldSession* sess = bot->GetSession();
        if (!sess)
            continue;
        for (uint32 i = 1; i < MAX_BATTLEGROUND_QUEUE_TYPES; ++i)
        {
            BattleGroundQueueTypeId q = BattleGroundQueueTypeId(i);
            if (!bot->InBattleGroundQueueForBattleGroundQueueType(q))
                continue;
            BattleGroundTypeId bgType = sServerFacade.BGTemplateId(q);
            if (!IsServiceBgType(bgType))
                continue;
            uint64_t key = EncodeOwnedKey(bot->GetObjectGuid().GetCounter(), uint32_t(q));
            if (m_ownedQueuedGuids.find(key) == m_ownedQueuedGuids.end())
                continue;
            BattleGround* bg = sBattleGroundMgr.GetBattleGroundTemplate(bgType);
            if (!bg)
                continue;
            uint32 mapId = bg->GetMapId();
            if (!mapId)
                continue; // fail-closed: no valid map for this bg type
            WorldPacket packet(CMSG_BATTLEFIELD_PORT, 8);
            packet << mapId << uint8(0);
            sess->HandleBattleFieldPortOpcode(packet);
            if (!bot->InBattleGroundQueueForBattleGroundQueueType(q))
            {
                m_ownedQueuedGuids.erase(key);
                // Defensive lease release; no-op if ClaimForMaster already
                // moved the bot to PlayerMaster via active eviction.
                BotActivityLeaseManager::Instance().Release(bot->GetObjectGuid().GetCounter(), BotActivity::BgQueued);
            }
        }
    }
    PruneOwnedQueueSet();
}

void BattlegroundQueueService::Update(uint32_t diff)
{
    if (!m_initialized)
        return;
    if (!sPlayerbotAIConfig.enabled || !sPlayerbotAIConfig.randomBotBgEnabled)
        return;
    // Issue #265: no pool bot is queued while the managed pool is being reset.
    if (!RandomBotService::Instance().IsPoolAvailable())
        return;

    // Reconcile once a second: if a bot queued by this service now has an
    // active human master, leave queue via native BattleGroundQueue before
    // invite. Every tick it scanned the whole pool twice (~4% of the world
    // thread at 2000 bots) for a queue that is almost always empty.
    m_reconcileElapsedMs += diff;
    if (m_reconcileElapsedMs >= 1000)
    {
        m_reconcileElapsedMs = 0;
        ReconcileMasterQueue();
    }

    uint32 interval = sPlayerbotAIConfig.randomBotBgQueueInterval;
    if (interval < 5000)
        interval = 5000;
    if (interval > 600000)
        interval = 600000;

    // Two cadences: the configured interval paces the autonomous bot-only
    // seeder (unchanged); a fixed 5 s check serves a waiting human so a
    // match forms in seconds, not after 1 bot per 30 s.
    m_elapsedMs += diff;
    m_demandElapsedMs += diff;
    bool seedDue = m_elapsedMs >= interval;
    bool demandDue = m_demandElapsedMs >= kHumanBgDemandIntervalMs;
    if (!seedDue && !demandDue)
        return;
    if (seedDue)
        m_elapsedMs = 0;
    if (demandDue)
        m_demandElapsedMs = 0;

    // Budget 0 still switches both paths off.
    if (!sPlayerbotAIConfig.randomBotBgMaxQueuePerInterval)
        return;
    // Observe actual human demand through the core's copy-only snapshot.
    std::vector<HumanBgDemand> demands = GetHumanBgDemands();
    if (demands.empty())
    {
        // No human demand: autonomous bot-only WSG seeding (default on,
        // opt out with AiPlayerbot.RandomBotBgAutonomous = 0) runs on the
        // configured cadence/budget instead of idling.
        if (seedDue)
            UpdateAutonomousSeeding();
        return;
    }

    bool anyNeed = false;
    bool anyEvict = false;
    for (HumanBgDemand const& demand : demands)
    {
        if (demand.need[0] || demand.need[1])
            anyNeed = true;
        if (demand.evict[0] || demand.evict[1])
            anyEvict = true;
    }
    if (!anyNeed && !anyEvict)
        return;

    // In-memory live Headless/random candidate selection: no DB or world scan.
    std::vector<Player*> candidates;
    if (anyNeed)
        for (Player* p : BotManager::Instance().GetAllBots())
            if (IsEligible(p))
                candidates.push_back(p);

    // Randomize order so the same low GUIDs are not always selected.
    for (size_t i = candidates.size(); i > 1; --i)
    {
        size_t j = urand(0, static_cast<uint32>(i - 1));
        std::swap(candidates[i - 1], candidates[j]);
    }

    // Fill both sides of every human-demand bucket up to the team size minus
    // the slots kept for real players, a few bots per side per check so the
    // sides grow together.
    uint32 queued = 0;
    for (Player* bot : candidates)
    {
        if (queued >= kHumanBgDemandMaxPerCheck)
            break;
        if (!IsEligible(bot))
            continue;
        int side = BgSideIndex(bot->GetTeam());
        if (side < 0)
            continue;

        for (HumanBgDemand& demand : demands)
        {
            if (bot->GetBattleGroundBracketIdFromLevel(demand.bgType) != demand.bracket)
                continue;
            // A WSG/AB bot group leader queues its whole group; count every
            // member so a group never pushes the side past its target. AV and
            // Blood Ring are always queued solo, so they count per bot.
            uint32 entrySize = 1;
            if (demand.bgType != BATTLEGROUND_AV && demand.bgType != BATTLEGROUND_BR)
                if (Group* group = bot->GetGroup())
                    entrySize = group->GetMembersCount();
            if (!HumanBgSideWantsBot(demand.need[side], demand.queuedThisCheck[side], entrySize))
                continue;
            if (TryQueue(bot, uint32(demand.queueType)))
            {
                ++queued;
                demand.need[side] -= std::min(entrySize, demand.need[side]);
                ++demand.queuedThisCheck[side];
                break;
            }
        }
    }

    // Real players beat bots: leave a running match when the spare slots are
    // gone. The core invites the waiting human into the freed slot.
    for (HumanBgDemand const& demand : demands)
        EvictBotsForHumanDemand(demand);

    if (queued)
        TB_LOG_DEBUG("TortoiseBots: BG auto-queue check queued %u/%u for human demand (eligible %u, demand buckets %u, every %u ms)",
            queued, kHumanBgDemandMaxPerCheck, static_cast<uint32>(candidates.size()),
            static_cast<uint32>(demands.size()), kHumanBgDemandIntervalMs);
}

uint32_t BattlegroundQueueService::CountRunningBotOnlyWsg(uint32_t bracketIndex) const
{
    // A FULL bot-only instance of THIS bracket: running WSG whose players are
    // all service Headless random bots and whose sides are both at max, so
    // the core's free-slot path no longer invites queued seeds into it.
    // A still-forming match (either side below max) absorbs queued seeds
    // through FillPlayersToBG, so it must NOT count — otherwise top-up would
    // stall at core min (4v4) instead of reaching 10v10. Humans, owned/party
    // bots, other brackets, or an empty map fail the check so mixed matches
    // and parallel brackets never count against this bracket's cap.
    uint32_t count = 0;
    for (auto it = sBattleGroundMgr.GetBattleGroundsBegin(BATTLEGROUND_WS);
        it != sBattleGroundMgr.GetBattleGroundsEnd(BATTLEGROUND_WS); ++it)
    {
        BattleGround* bg = it->second;
        if (!bg || bg->GetStatus() == STATUS_WAIT_LEAVE)
            continue;
        if (bracketIndex < MAX_BATTLEGROUND_BRACKETS &&
            bg->GetBracketId() != BattleGroundBracketId(bracketIndex))
            continue;
        if (bg->GetStatus() != STATUS_WAIT_JOIN && bg->GetStatus() != STATUS_IN_PROGRESS)
            continue;
        uint32_t maxPerTeam = bg->GetMaxPlayersPerTeam();
        if (!maxPerTeam)
            maxPerTeam = AutonomousBgTeamTarget();
        BattleGround::BattleGroundPlayerMap const& players = bg->GetPlayers();
        if (players.empty())
            continue;
        bool botOnly = true;
        uint32_t inAlliance = 0;
        uint32_t inHorde = 0;
        for (BattleGround::BattleGroundPlayerMap::value_type const& pair : players)
        {
            Player* member = sObjectAccessor.FindPlayer(pair.first);
            if (!member || !member->IsInWorld() || !member->GetSession() ||
                !member->GetSession()->IsHeadless() ||
                !BotManager::Instance().IsRandomBot(pair.first))
            {
                botOnly = false;
                break;
            }
            if (PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(member))
                if (ai->HasActivePlayerMaster())
                {
                    botOnly = false;
                    break;
                }
            if (uint32(member->GetTeam()) == uint32(ALLIANCE))
                ++inAlliance;
            else if (uint32(member->GetTeam()) == uint32(HORDE))
                ++inHorde;
        }
        if (!botOnly)
            continue;
        // Both sides at max: full, closed to top-up. Anything less is still
        // forming and keeps absorbing queued seeds.
        if (inAlliance >= maxPerTeam && inHorde >= maxPerTeam)
            ++count;
    }
    return count;
}

uint32_t BattlegroundQueueService::CountOwnedQueuedFor(uint32_t queueTypeValue, uint32_t bracketIndex) const
{
    if (queueTypeValue >= MAX_BATTLEGROUND_QUEUE_TYPES || bracketIndex >= MAX_BATTLEGROUND_BRACKETS)
        return 0;
    BattleGroundQueueTypeId queueType = BattleGroundQueueTypeId(queueTypeValue);
    BattleGroundTypeId bgType = sServerFacade.BGTemplateId(queueType);
    uint32_t count = 0;
    // Service-owned seeds only: entries this service queued (m_ownedQueuedGuids
    // as (guidLow, queueType) pairs). Demand backfill and party/manual queues
    // belong to other paths and must not steer the seed bracket.
    for (uint64_t key : m_ownedQueuedGuids)
    {
        if (uint32_t(key & 0xFFFFFFFFu) != queueTypeValue)
            continue;
        ObjectGuid guid(HIGHGUID_PLAYER, uint32_t(key >> 32));
        Player* p = sObjectAccessor.FindPlayer(guid);
        if (!p || !p->InBattleGroundQueueForBattleGroundQueueType(queueType))
            continue;
        if (p->GetBattleGroundBracketIdFromLevel(bgType) != BattleGroundBracketId(bracketIndex))
            continue;
        ++count;
    }
    return count;
}

void BattlegroundQueueService::CountSeededForTeams(uint32_t queueTypeValue, uint32_t bracketIndex,
    uint32_t& seededAlliance, uint32_t& seededHorde) const
{
    seededAlliance = 0;
    seededHorde = 0;
    if (queueTypeValue >= MAX_BATTLEGROUND_QUEUE_TYPES || bracketIndex >= MAX_BATTLEGROUND_BRACKETS)
        return;
    BattleGroundQueueTypeId queueType = BattleGroundQueueTypeId(queueTypeValue);
    BattleGroundTypeId bgType = sServerFacade.BGTemplateId(queueType);
    // Queued seeds for this bracket, both teams in one pass.
    for (Player* p : BotManager::Instance().GetAllBots())
    {
        if (!p || !p->InBattleGroundQueueForBattleGroundQueueType(queueType))
            continue;
        // The queue slot stays set after entry (the core clears it only on
        // leave), so bots already inside are counted by the in-match loop
        // below, not here - counting both stalled top-up at ~5v5.
        if (p->InBattleGround())
            continue;
        if (p->GetBattleGroundBracketIdFromLevel(bgType) != BattleGroundBracketId(bracketIndex))
            continue;
        if (uint32(p->GetTeam()) == uint32(ALLIANCE))
            ++seededAlliance;
        else if (uint32(p->GetTeam()) == uint32(HORDE))
            ++seededHorde;
    }
    // In-match bots of a still-forming bot-only instance count toward the
    // target: the queued seeds plus the players already inside must reach
    // 10v10 together, and the core's free-slot path keeps inviting the queued
    // seeds in while either side is below max. A FULL instance (both sides at
    // max) absorbs nothing more, so it contributes nothing here — the
    // bracket-scoped cap in UpdateAutonomousSeeding stops new seeds.
    for (auto it = sBattleGroundMgr.GetBattleGroundsBegin(BATTLEGROUND_WS);
        it != sBattleGroundMgr.GetBattleGroundsEnd(BATTLEGROUND_WS); ++it)
    {
        BattleGround* bg = it->second;
        if (!bg || bg->GetStatus() == STATUS_WAIT_LEAVE)
            continue;
        if (bg->GetBracketId() != BattleGroundBracketId(bracketIndex))
            continue;
        if (bg->GetStatus() != STATUS_WAIT_JOIN && bg->GetStatus() != STATUS_IN_PROGRESS)
            continue;
        uint32_t maxPerTeam = bg->GetMaxPlayersPerTeam();
        if (!maxPerTeam)
            maxPerTeam = AutonomousBgTeamTarget();
        BattleGround::BattleGroundPlayerMap const& players = bg->GetPlayers();
        if (players.empty())
            continue;
        // Bot-only instance: every player a service Headless random bot.
        bool botOnly = true;
        uint32_t inAlliance = 0;
        uint32_t inHorde = 0;
        for (BattleGround::BattleGroundPlayerMap::value_type const& pair : players)
        {
            Player* inMember = sObjectAccessor.FindPlayer(pair.first);
            if (!inMember || !inMember->IsInWorld() || !inMember->GetSession() ||
                !inMember->GetSession()->IsHeadless() ||
                !BotManager::Instance().IsRandomBot(pair.first))
            {
                botOnly = false;
                break;
            }
            if (PlayerbotAI* inAi = PlayerbotAIStorage::Instance().GetAI(inMember))
                if (inAi->HasActivePlayerMaster())
                {
                    botOnly = false;
                    break;
                }
            if (uint32(inMember->GetTeam()) == uint32(ALLIANCE))
                ++inAlliance;
            else if (uint32(inMember->GetTeam()) == uint32(HORDE))
                ++inHorde;
        }
        if (!botOnly)
            continue;
        // Full on both sides: absorbs nothing more; the cap path stops seeds.
        if (inAlliance >= maxPerTeam && inHorde >= maxPerTeam)
            continue;
        seededAlliance += inAlliance;
        seededHorde += inHorde;
    }
}

void BattlegroundQueueService::UpdateAutonomousSeeding()
{
    if (!sPlayerbotAIConfig.randomBotBgAutonomous)
        return;
    // Pool reset in progress: same guard as the demand path (issue #265).
    if (!RandomBotService::Instance().IsPoolAvailable())
        return;
    uint32_t maxPerInterval = sPlayerbotAIConfig.randomBotBgMaxQueuePerInterval;
    if (!maxPerInterval)
        return;
    if (maxPerInterval > 10)
        maxPerInterval = 10;

    // Single in-memory snapshot for the whole tick: per-bracket eligible
    // counts per team plus the reusable candidate list (no 8x pool scans,
    // no per-candidate recounts). Readiness counts solo bots only — the queue
    // loop never seeds grouped bots, so grouped leaders must not make a
    // bracket look ready.
    uint32_t wsgQueue = uint32(BATTLEGROUND_QUEUE_WS);
    std::vector<Player*> snapshot = BotManager::Instance().GetAllBots();
    uint32_t eligible[MAX_BATTLEGROUND_BRACKETS][2] = {};
    std::vector<Player*> wsgEligible;
    wsgEligible.reserve(snapshot.size());
    for (Player* p : snapshot)
    {
        if (!IsEligible(p))
            continue;
        if (!p->GetBGAccessByLevel(BATTLEGROUND_WS))
            continue;
        BattleGroundBracketId bracket = p->GetBattleGroundBracketIdFromLevel(BATTLEGROUND_WS);
        if (bracket < 0 || bracket >= MAX_BATTLEGROUND_BRACKETS)
            continue;
        if (p->GetGroup())
            continue;
        // LivingNearStay: a bot on a stay near a player is no fill for a bots' own battleground, only for a player's queue.
        if (NearStay::Service::Instance().Has(p->GetGUIDLow()))
            continue;
        uint32 team = uint32(p->GetTeam());
        uint32 side = (team == uint32(ALLIANCE)) ? 0 : (team == uint32(HORDE) ? 1 : 2);
        if (side > 1)
            continue;
        ++eligible[uint32(bracket)][side];
        wsgEligible.push_back(p);
    }

    // Sticky seed bracket: while service-owned seeds wait in a bracket, keep
    // filling it so 1-per-tick batches converge instead of scattering.
    // Only when no seeds are queued anywhere pick the most populated ready
    // bracket (both teams >= target, so a 19/1 bracket never seeds).
    uint32_t bestBracket = 0;
    bool found = false;
    for (uint32_t b = 0; b < MAX_BATTLEGROUND_BRACKETS; ++b)
    {
        if (CountOwnedQueuedFor(wsgQueue, b) > 0)
        {
            bestBracket = b;
            found = true;
            break;
        }
    }
    if (!found)
    {
        uint32_t bestTotal = 0;
        for (uint32_t b = 0; b < MAX_BATTLEGROUND_BRACKETS; ++b)
        {
            if (!BracketCanSeed(eligible[b][0], eligible[b][1]))
                continue;
            uint32_t total = eligible[b][0] + eligible[b][1];
            if (total > bestTotal)
            {
                bestTotal = total;
                bestBracket = b;
                found = true;
            }
        }
    }
    if (!found)
        return;

    // Bracket-scoped cap: a FULL bot-only instance in THIS bracket blocks new
    // seeds for it; a still-forming match keeps absorbing queued seeds, so it
    // does not count. Other brackets are unaffected.
    uint32_t running = CountRunningBotOnlyWsg(bestBracket);
    uint32_t seededAlliance = 0;
    uint32_t seededHorde = 0;
    CountSeededForTeams(wsgQueue, bestBracket, seededAlliance, seededHorde);
    bool needAlliance = TeamNeedsSeedBots(seededAlliance);
    bool needHorde = TeamNeedsSeedBots(seededHorde);
    if (!ShouldSeedAutonomousBg(true, false, running, needAlliance || needHorde,
        sPlayerbotAIConfig.randomBotBgAutonomousMaxInstances))
        return;

    // Candidates for the seed bracket, shuffled so the same bots are not
    // always picked. Solo-only: groups stay out of autonomous seeds (a group
    // leader queueing would silently pull members into a bot-only match).
    std::vector<Player*> candidates;
    candidates.reserve(wsgEligible.size());
    for (Player* p : wsgEligible)
    {
        if (p->GetBattleGroundBracketIdFromLevel(BATTLEGROUND_WS) != BattleGroundBracketId(bestBracket))
            continue;
        if (p->GetGroup())
            continue;
        candidates.push_back(p);
    }
    if (candidates.empty())
        return;
    for (size_t i = candidates.size() - 1; i > 0; --i)
    {
        size_t j = urand(0, static_cast<uint32>(i));
        std::swap(candidates[i], candidates[j]);
    }

    // Local per-team counters: computed once above, incremented on each
    // success — no per-candidate recount over the pool and BG maps.
    uint32_t queued = 0;
    for (Player* bot : candidates)
    {
        if (queued >= maxPerInterval)
            break;
        if (!IsEligible(bot) || bot->GetGroup())
            continue;
        bool isAlliance = uint32(bot->GetTeam()) == uint32(ALLIANCE);
        bool isHorde = uint32(bot->GetTeam()) == uint32(HORDE);
        if (!isAlliance && !isHorde)
            continue;
        uint32_t seeded = isAlliance ? seededAlliance : seededHorde;
        if (!TeamNeedsSeedBots(seeded))
            continue;
        if (TryQueue(bot, wsgQueue))
        {
            ++queued;
            if (isAlliance)
                ++seededAlliance;
            else
                ++seededHorde;
        }
    }

    if (queued)
        TB_LOG_DEBUG("TortoiseBots: BG autonomous seed queued %u/%u WSG bracket %u (running %u)",
            queued, maxPerInterval, bestBracket, running);
}

void BattlegroundQueueService::Shutdown()
{
    if (!m_initialized)
        return;
    for (uint64_t key : m_ownedQueuedGuids)
        BotActivityLeaseManager::Instance().Release(uint32_t(key >> 32), BotActivity::BgQueued);
    m_ownedQueuedGuids.clear();
    m_initialized = false;
    m_elapsedMs = 0;
    m_demandElapsedMs = 0;
}

void BattlegroundQueueService::OnLeaseEvicted(uint32_t guidLow)
{
    if (!guidLow)
        return;
    ObjectGuid guid(HIGHGUID_PLAYER, guidLow);
    Player* bot = sObjectAccessor.FindPlayer(guid);
    // Cancel every owned native queue entry for this guid via the existing
    // native leave path, then prune ownership. Never touches the lease map.
    for (uint32 i = 1; i < MAX_BATTLEGROUND_QUEUE_TYPES; ++i)
    {
        BattleGroundQueueTypeId q = BattleGroundQueueTypeId(i);
        uint64_t key = EncodeOwnedKey(guidLow, uint32_t(q));
        if (m_ownedQueuedGuids.find(key) == m_ownedQueuedGuids.end())
            continue;
        BattleGroundTypeId bgType = sServerFacade.BGTemplateId(q);
        if (!IsServiceBgType(bgType))
            continue;
        if (bot && bot->InBattleGroundQueueForBattleGroundQueueType(q))
        {
            BattleGround* bg = sBattleGroundMgr.GetBattleGroundTemplate(bgType);
            uint32 mapId = bg ? bg->GetMapId() : 0;
            if (mapId)
            {
                WorldPacket packet(CMSG_BATTLEFIELD_PORT, 8);
                packet << mapId << uint8(0);
                if (WorldSession* sess = bot->GetSession())
                    sess->HandleBattleFieldPortOpcode(packet);
            }
        }
        m_ownedQueuedGuids.erase(key);
    }
}

} // namespace TortoiseBots
