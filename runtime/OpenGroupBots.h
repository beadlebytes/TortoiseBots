#pragma once
// What the services that make parties of free pool bots ask about a bot (OpenGroupService, EventHelpService). World thread.
// For their .cpp files only: it brings in the bots' own headers.

#include "CommandedGroupQuery.h"
#include "HireLifecycle.h"
#include "OpenGroupPolicy.h"
#include "PlayerbotAIStorage.h"
#include "RunReleaseHold.h"
#include "../ai/playerbot/playerbot.h"
#include "../ai/playerbot/PlayerbotAI.h"
#include "../ai/playerbot/RandomBotFacade.h"
#include "../ai/playerbot/WorldPosition.h"
#include "../commands/BotCommandHandlers.h"

#include "Group/Group.h"
#include "ObjectAccessor.h"
#include "Player.h"
#include "SharedDefines.h"
#include "WorldSession.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace TortoiseBots
{
namespace OpenGroup
{

inline ::Player* FindBot(uint32_t guid)
{
    return sObjectAccessor.FindPlayer(ObjectGuid(HIGHGUID_PLAYER, guid));
}

// Between two maps: FindBot does not find it, and neither does the core when it takes a member out of a party. So nothing is
// taken back until it is there again.
inline bool BetweenMaps(uint32_t guid)
{
    ::Player* const bot = sObjectAccessor.FindPlayerNotInWorld(ObjectGuid(HIGHGUID_PLAYER, guid));
    return bot && !bot->IsInWorld() && bot->IsBeingTeleportedFar();
}

inline ::PlayerbotAI* AiOf(::Player* bot)
{
    return bot ? PlayerbotAIStorage::Instance().GetAI(bot) : nullptr;
}

inline Side SideOf(::Player const* bot)
{
    return bot->GetTeam() == ALLIANCE ? Side::Alliance : bot->GetTeam() == HORDE ? Side::Horde : Side::None;
}

inline float YardsTo(::Player const* bot, uint32_t map, float x, float y)
{
    return bot->GetMapId() == map ? TownDuel::Distance2d(bot->GetPositionX(), bot->GetPositionY(), x, y) : 1.0e9f;
}

inline float YardsTo(::Player const* bot, ai::WorldPosition& point)
{
    return YardsTo(bot, point.getMapId(), point.getX(), point.getY());
}

inline bool Present(::Player* bot)
{
    ::Map* const map = bot->IsInWorld() ? bot->FindMap() : nullptr;
    return map && !map->Instanceable() && !bot->IsBeingTeleported() && !bot->IsTaxiFlying();
}

inline bool TakenByOthers(::Player* bot)
{
    return bot->InBattleGroundQueue() || HireLifecycle::Instance().IsHired(bot->GetObjectGuid()) ||
        sRandomBotFacade.IsPinnedBot(bot->GetGUIDLow()) || RunReleaseHold::HeldByRun(bot) || BotCommands::KeepsRunGroup(bot);
}

inline std::vector<std::string> StrategiesOf(::PlayerbotAI* ai)
{
    std::vector<std::string> names;
    for (std::string_view const name : ai->GetStrategies(BotState::BOT_STATE_NON_COMBAT))
        names.emplace_back(name);
    std::sort(names.begin(), names.end());
    return names;
}

// Full bags or broken gear.
inline bool NeedsErrand(::PlayerbotAI* ai)
{
    ai::AiObjectContext* const context = ai->GetAiObjectContext();
    return context->GetValue<bool>("should sell")->Get() || context->GetValue<bool>("should repair")->Get();
}

// Is a real player in the bot's party?
inline bool WithRealPlayer(::Player* bot)
{
    ::Group* const group = bot->GetGroup();
    for (GroupReference* it = group ? group->GetFirstMember() : nullptr; it; it = it->next())
        if (::Player* const member = it->getSource(); member && member->GetSession() && member->GetSession()->HasNetworkTransport())
            return true;
    return false;
}

// May one that is offline be taken out of the party this bot is in? The same rule as for one that is there (LeavesParty): not
// when it is a player's or a commander's by now, whichever of the members was bound.
inline bool MayTakeOut(uint32_t ownParty, ::Player* stays)
{
    ::Group* const group = stays->GetGroup();
    bool theirs = WithRealPlayer(stays);
    for (GroupReference* it = group ? group->GetFirstMember() : nullptr; it && !theirs; it = it->next())
        theirs = it->getSource() && BotCommands::IsBotBound(it->getSource());
    return group && LeavesParty(ownParty, group->GetId(), theirs);
}

} // namespace OpenGroup
} // namespace TortoiseBots
