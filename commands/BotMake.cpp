// `.bot make`: pool bots made to order, for game masters and the server console
// (scripts drive it there). The grammar and the draw: runtime/BotOrderPolicy.h;
// making them: runtime/BotOrderService.
#include "BotCommandHandlers.h"
#include "CommandShared.h"
#include "../runtime/BotOrderPolicy.h"
#include "../runtime/BotOrderService.h"
#include "../ai/playerbot/PlayerbotAIConfig.h"

#include "Chat.h"
#include "ObjectAccessor.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "WorldSession.h"

#include <chrono>
#include <random>
#include <string>
#include <vector>

namespace TortoiseBots {
namespace BotCommands {

namespace {
char const* const kMakeUsage =
    "Usage: .bot make <count> [faction=alliance|horde] [race=<race>] [class=<class>] [role=tank|healer|dps] "
    "[spec=<word>] [gender=male|female] [level=N|N-M] [spread] [gear=green|blue|purple | ilvl=N | tier=N] "
    "[zone=<zone id> | at=<map>,<x>,<y>,<z> | near=<player>] [names=mixed|rp|compound|fun] [login|create] "
    "[seed=N] [dry]  |  .bot make status  |  .bot make stop";
constexpr uint32_t kDryLinesShown = 50;
}

bool HandleMake(ChatHandler* handler, char const* args)
{
    if (!IsGmCliHandler(handler))
    {
        WorldSession* session = handler ? handler->GetSession() : nullptr;
        if (!session || session->GetSecurity() < SEC_GAMEMASTER)
        {
            handler->PSendSysMessage("Bots to order are for game masters and the server console.");
            return true;
        }
    }
    std::string const text = Trim(args ? args : "");
    std::string const lower = BotOrder::Lower(text);
    BotOrderService& service = BotOrderService::Instance();
    if (text.empty())
    {
        handler->PSendSysMessage("%s", kMakeUsage);
        return true;
    }
    if (lower == "status")
    {
        handler->PSendSysMessage("%s", service.Status().c_str());
        return true;
    }
    if (lower == "stop")
    {
        service.Stop();
        handler->PSendSysMessage("%s", service.Status().c_str());
        return true;
    }

    BotOrder::Request request;
    std::string error = BotOrder::Parse(text, request);
    if (!error.empty())
    {
        handler->PSendSysMessage("Bot make: %s.", error.c_str());
        handler->PSendSysMessage("%s", kMakeUsage);
        return true;
    }
    // near=<player>: that player's spot now, used as at=.
    if (request.place == BotOrder::Place::Near)
    {
        Player* target = sObjectAccessor.FindPlayerByName(request.nearName.c_str());
        if (!target || !target->IsInWorld())
        {
            handler->PSendSysMessage("Bot make: no player %s online.", request.nearName.c_str());
            return true;
        }
        request.map = target->GetMapId();
        request.x = target->GetPositionX();
        request.y = target->GetPositionY();
        request.z = target->GetPositionZ();
    }
    uint32_t const seed = request.seedSet ? request.seed :
        static_cast<uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count() & 0x7fffffff);
    std::mt19937 rng(seed);
    std::vector<BotOrder::Pick> picks;
    auto validCombo = [](uint8_t race, uint8_t cls) { return sObjectMgr.GetPlayerInfo(race, cls) != nullptr; };
    error = BotOrder::Draw(request, validCombo, sPlayerbotAIConfig.shamanTankEnabled, rng, picks);
    if (!error.empty())
    {
        handler->PSendSysMessage("Bot make: %s.", error.c_str());
        return true;
    }
    if (request.dry)
    {
        handler->PSendSysMessage("Bot make dry run (seed %u): %u bots, %s.", seed, uint32(picks.size()),
            request.login ? "logged in" : "created and logged out");
        for (size_t i = 0; i < picks.size() && i < kDryLinesShown; ++i)
            handler->PSendSysMessage("  %u. %s", uint32(i + 1), BotOrder::Describe(picks[i]).c_str());
        if (picks.size() > kDryLinesShown)
            handler->PSendSysMessage("  ... and %u more.", uint32(picks.size() - kDryLinesShown));
        return true;
    }
    error = service.Start(request, picks, seed);
    if (!error.empty())
    {
        handler->PSendSysMessage("Bot make: %s.", error.c_str());
        return true;
    }
    handler->PSendSysMessage("Bot make started: %u bots (seed %u), one every %u ms. .bot make status shows progress; "
        "each bot and the summary go to the server log.", uint32(picks.size()), seed, BotOrderService::kCreateEveryMs);
    return true;
}

} // namespace BotCommands
} // namespace TortoiseBots
