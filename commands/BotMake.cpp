// `.bot make`: pool bots made to order, for game masters and the server console
// (scripts drive it there). The grammar and the draw: runtime/BotOrderPolicy.h;
// making them: runtime/BotOrderService.
#include "BotCommandHandlers.h"
#include "CommandShared.h"
#include "../runtime/BotOrderPolicy.h"
#include "../runtime/BotOrderService.h"
#include "../runtime/BotManager.h"
#include "../runtime/RandomBotService.h"
#include "../runtime/RandomBotAccountRegistry.h"
#include "../runtime/HireLifecycle.h"
#include "../runtime/CommandedGroupQuery.h"
#include "../ai/playerbot/PlayerbotAIConfig.h"

#include "Chat.h"
#include "Group/Group.h"
#include "Log.h"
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
    "[seed=N] [park] [dry]  |  .bot make status  |  .bot make stop  |  .bot make remove <name> [name...]  |  "
    ".bot make login <name>[,<name>...] [park]";
constexpr uint32_t kDryLinesShown = 50;

// `.bot make remove <name> [name...]` (WOW Desktop 2026-12-18: the training driver's replaced groups piled up in the
// pool): each named online pool bot leaves its party and is logged out (BotManager::RemoveBot, saved; the character
// stays). Not a hire, a bot of a bound run (unbind first) or a bot being teleported (a logout mid-teleport is the
// 2026-12-17 crash path). One "make remove:" line per name to the server log (the driver reads only that).
void MakeRemove(ChatHandler* handler, std::string const& names)
{
    std::vector<std::string> list;
    std::string word;
    for (char c : names + " ")
    {
        if (c == ' ' || c == ',')
        {
            if (!word.empty())
                list.push_back(word);
            word.clear();
        }
        else
            word += c;
    }
    if (list.empty())
    {
        handler->PSendSysMessage("Usage: .bot make remove <name> [name...]");
        return;
    }
    uint32_t removed = 0;
    for (std::string name : list)
    {
        char const* refusal = nullptr;
        Player* bot = normalizePlayerName(name) ? sObjectAccessor.FindPlayerByName(name.c_str()) : nullptr;
        BotRecord const* const record = bot ? BotManager::Instance().FindBot(bot->GetObjectGuid()) : nullptr;
        if (!bot || !bot->IsInWorld())
            refusal = "not online";
        else if (!record || !record->random)
            refusal = "not a pool bot";
        else if (HireLifecycle::Instance().IsHired(bot->GetObjectGuid()))
            refusal = "hired";
        else if (IsInCommandedGroup(bot))
            refusal = "in a bound run's party: unbind first";
        else if (bot->IsBeingTeleported())
            refusal = "being teleported: try again";
        if (!refusal)
        {
            // Out of its party first, so the party keeps no offline member.
            if (bot->GetGroup() && bot->GetSession())
            {
                WorldPacket leave;
                bot->GetSession()->HandleGroupDisbandOpcode(leave);
            }
            if (!BotManager::Instance().RemoveBot(bot->GetObjectGuid(), true))
                refusal = "the logout was refused";
        }
        if (refusal)
        {
            sLog.outString("TortoiseBots: make remove: %s not removed (%s)", name.c_str(), refusal);
            handler->PSendSysMessage("Bot make remove: %s not removed (%s).", name.c_str(), refusal);
            continue;
        }
        ++removed;
        sLog.outString("TortoiseBots: make remove: %s left its party and is logging out", name.c_str());
    }
    handler->PSendSysMessage("Bot make remove: %u of %u logging out.", removed, uint32_t(list.size()));
}
}

// `.bot relog <name>` (K3 canary hook): a pool bot out and back in, for the driver's re-login test. GM and console only.
bool HandleRelog(ChatHandler* handler, char const* args)
{
    if (!IsGmCliHandler(handler))
    {
        WorldSession* session = handler ? handler->GetSession() : nullptr;
        if (!session || session->GetSecurity() < SEC_GAMEMASTER)
        {
            sLog.outString("TortoiseBots: bot relog: %s refused (not a game master)", Trim(args ? args : "").c_str());
            handler->PSendSysMessage("Bot relog is for game masters and the server console.");
            return true;
        }
    }
    std::string const name = Trim(args ? args : "");
    std::string const why = BotOrderService::Instance().RelogBot(name);
    if (why.empty())
    {
        sLog.outString("TortoiseBots: bot relog: %s accepted, logging out", name.c_str());
        handler->PSendSysMessage("Bot relog: %s logging out; \"bot relog: %s back in the world\" follows in the server "
            "log.", name.c_str(), name.c_str());
    }
    else
    {
        sLog.outString("TortoiseBots: bot relog: %s refused (%s)", name.c_str(), why.c_str());
        handler->PSendSysMessage("Bot relog: %s refused (%s).", name.c_str(), why.c_str());
    }
    return true;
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
    if (lower.compare(0, 6, "login ") == 0 || lower == "login")
    {
        // T7: offline pool bots back in by name (after a restart), where they logged out. One "make login:" line per
        // name to the server log (the driver reads only that).
        std::vector<std::string> names;
        bool park = false;
        std::string const error = BotOrder::ParseLoginList(text.size() > 5 ? text.substr(5) : std::string(), names, park);
        if (!error.empty())
        {
            handler->PSendSysMessage("Bot make login: %s.", error.c_str());
            return true;
        }
        uint32_t started = 0;
        for (std::string const& name : names)
        {
            std::string const why = service.Relogin(name, park);
            if (why.empty())
            {
                ++started;
                sLog.outString("TortoiseBots: make login: %s login started%s", name.c_str(), park ? ", parked" : "");
            }
            else
            {
                sLog.outString("TortoiseBots: make login: %s refused (%s)", name.c_str(), why.c_str());
                handler->PSendSysMessage("Bot make login: %s refused (%s).", name.c_str(), why.c_str());
            }
        }
        handler->PSendSysMessage("Bot make login: %u of %u started; \"make login: <name> logged in\" follows in the "
            "server log.", started, uint32(names.size()));
        return true;
    }
    if (lower.compare(0, 7, "remove ") == 0 || lower == "remove")
    {
        MakeRemove(handler, text.size() > 6 ? text.substr(6) : std::string());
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

// `.bot trainroster add|remove|list [name...]` (planner 2026-12-19): the training roster (RandomBotService::IsRoster).
// Not `.bot roster`: that is the guild roster (Info.cpp HandleRoster, the addon's TBM:ROSTER).
// `.bot make` puts its characters there itself; this is for the console. A roster member is never a pool login.
bool HandleTrainingRoster(ChatHandler* handler, char const* args)
{
    if (!IsGmCliHandler(handler))
    {
        WorldSession* session = handler ? handler->GetSession() : nullptr;
        if (!session || session->GetSecurity() < SEC_GAMEMASTER)
        {
            handler->PSendSysMessage("The training roster is for game masters and the server console.");
            return true;
        }
    }
    std::string const text = Trim(args ? args : "");
    std::vector<std::string> words;
    std::string word;
    for (char c : text + " ")
    {
        if (c == ' ' || c == ',')
        {
            if (!word.empty())
                words.push_back(word);
            word.clear();
        }
        else
            word += c;
    }
    std::string const sub = words.empty() ? std::string() : BotOrder::Lower(words[0]);
    RandomBotService& pool = RandomBotService::Instance();
    if (sub == "list")
    {
        std::vector<uint32_t> const guids = pool.RosterList();
        std::string names;
        uint32_t shown = 0;
        for (uint32_t guidLow : guids)
        {
            std::string name;
            if (shown < 100 && sObjectMgr.GetPlayerNameByGUID(ObjectGuid(HIGHGUID_PLAYER, guidLow), name))
            {
                names += (shown ? ", " : "") + name;
                ++shown;
            }
        }
        handler->PSendSysMessage("Training roster: %u character(s)%s%s", uint32(guids.size()), shown ? ": " : "",
            names.c_str());
        return true;
    }
    if ((sub != "add" && sub != "remove") || words.size() < 2)
    {
        handler->PSendSysMessage("Usage: .bot trainroster add|remove <name> [name...]  |  .bot trainroster list");
        return true;
    }
    uint32_t changed = 0;
    for (size_t i = 1; i < words.size(); ++i)
    {
        std::string name = words[i];
        char const* refusal = nullptr;
        ObjectGuid const guid = normalizePlayerName(name) ? sObjectMgr.GetPlayerGuidByName(name) : ObjectGuid();
        uint32_t const accountId = guid.IsEmpty() ? 0 : sObjectMgr.GetPlayerAccountIdByGUID(guid);
        if (guid.IsEmpty())
            refusal = "no such character";
        else if (!accountId || !RandomBotAccountRegistry::Instance().IsRegistered(accountId))
            refusal = "not a pool bot (its account is not a pool account)";
        else if (sub == "add" ? !pool.RosterAdd(guid.GetCounter()) : !pool.RosterRemove(guid.GetCounter()))
            refusal = sub == "add" ? "already on the roster" : "not on the roster";
        if (refusal)
            handler->PSendSysMessage("Roster %s %s: %s.", sub.c_str(), name.c_str(), refusal);
        else
            ++changed;
        sLog.outString("TortoiseBots: roster %s: %s %s", sub.c_str(), name.c_str(), refusal ? refusal : "done");
    }
    handler->PSendSysMessage("Training roster: %s %u of %u.", sub == "add" ? "added" : "removed", changed,
        uint32(words.size() - 1));
    return true;
}

} // namespace BotCommands
} // namespace TortoiseBots
