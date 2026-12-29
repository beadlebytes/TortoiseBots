// pi-lens-ignore-file: all
// .bot travelroute <map> <ax> <ay> <az> <bx> <by> <bz> [bot name]: the route the module plans from A to B.
//
// The same planner a bot's travel move uses (TravelNodeMap::GetFullPath), but in the turn: no second try
// (AiPlayerbot.LongSearchNodes), so a bot may walk a direct way this does not show. Planned as a bot: the
// one named, else any pool bot in the world on that map (the pathfinder needs a unit on the map;
// with none every walk leg comes back empty, 2026-12-15). That bot's faction, level and gold
// limits apply. Printed as its turning points: every point that is not a plain walk
// point (travel nodes, portals, area triggers, transports, flights), and every 25th walk point,
// each with its place and height, the travel node there when one is within 5 yd, and the
// distance from the last printed point. Ends with the point count, the length, how close the
// path's end is to B, and the planner's failure reason when it gave none.
//
// For finding why walks to one place fail from everywhere (2026-12-15: Gnomeregan Reclamation
// Facility, Grim Batol, the Wetlands edge to Ironforge). Log only, world thread (console
// commands run between map updates). One route costs what one bot's travel move does.
#include "BotCommandHandlers.h"
#include "CommandShared.h"
#include "../ai/playerbot/TravelNode.h"
#include "../ai/playerbot/TravelRoads.h"
#include "../ai/playerbot/WorldPosition.h"
#include "../runtime/BotManager.h"
#include "ObjectAccessor.h"
#include "Player.h"
#include "Chat.h"
#include "Log.h"
#include <cstdio>
#include <sstream>
#include <string>

namespace TortoiseBots {
namespace BotCommands {
namespace
{
char const* TypeName(ai::PathNodeType type)
{
    switch (type)
    {
        case ai::PathNodeType::NODE_PREPATH: return "prepath";
        case ai::PathNodeType::NODE_PATH: return "walk";
        case ai::PathNodeType::NODE_NODE: return "node";
        case ai::PathNodeType::NODE_AREA_TRIGGER: return "area trigger";
        case ai::PathNodeType::NODE_TRANSPORT: return "transport";
        case ai::PathNodeType::NODE_FLIGHTPATH: return "flight";
        case ai::PathNodeType::NODE_TELEPORT: return "teleport";
        case ai::PathNodeType::NODE_STATIC_PORTAL: return "portal";
    }
    return "?";
}

void Say(ChatHandler* handler, std::string const& line)
{
    sLog.outString("TRAVELROUTE %s", line.c_str());
    if (handler && handler->GetSession())
        handler->PSendSysMessage("%s", line.c_str());
}
} // namespace

bool HandleTravelRoute(ChatHandler* handler, char const* args)
{
    if (!IsGmCliHandler(handler))
    {
        WorldSession* session = handler ? handler->GetSession() : nullptr;
        if (!session || session->GetSecurity() < SEC_GAMEMASTER)
        {
            handler->PSendSysMessage("The travel route report is for game masters and the server console.");
            return true;
        }
    }
    std::stringstream words(Trim(args ? args : ""));
    uint32 mapId = 0;
    float ax = 0, ay = 0, az = 0, bx = 0, by = 0, bz = 0;
    if (!(words >> mapId >> ax >> ay >> az >> bx >> by >> bz))
    {
        handler->PSendSysMessage("Usage: bot travelroute <map id> <ax> <ay> <az> <bx> <by> <bz> [bot name]   (log only: TRAVELROUTE lines)");
        return true;
    }
    std::string botName;
    words >> botName;
    ::Player* asBot = nullptr;
    if (!botName.empty())
        asBot = sObjectAccessor.FindPlayerByName(botName.c_str());
    else
        for (::Player* bot : BotManager::Instance().GetAllBots())
            if (bot && bot->IsInWorld() && bot->GetMapId() == mapId && !bot->IsBeingTeleported() && !bot->IsGameMaster()) // not a walk-test bot
            {
                asBot = bot;
                break;
            }
    if (!asBot || !asBot->IsInWorld() || asBot->GetMapId() != mapId)
    {
        Say(handler, botName.empty() ? "no bot in the world on that map to plan as; name one on it" : "that bot is not in the world on that map");
        return true;
    }
    ai::WorldPosition const a(mapId, ax, ay, az);
    ai::WorldPosition const b(mapId, bx, by, bz);
    ai::TravelRoads::LastNote().clear();
    ai::TravelPath path = ai::TravelNodeMap::GetFullPath(a, b, asBot);
    std::string const fail = ai::TravelNodeMap::LastRouteFail();
    if (!ai::TravelRoads::LastNote().empty())
        Say(handler, ai::TravelRoads::LastNote());
    std::vector<ai::PathNodePoint> const& points = path.GetPath();
    char line[400];
    snprintf(line, sizeof(line), "from map %u (%.1f %.1f %.1f) to (%.1f %.1f %.1f), %.0f yd straight, planned as %s (level %u, %s; a route that starts at an inn is its hearthstone): %u points%s%s", mapId, ax, ay, az, bx, by, bz,
        a.distance(b), asBot->GetName(), asBot->GetLevel(), asBot->GetTeam() == ALLIANCE ? "Alliance" : "Horde", static_cast<uint32>(points.size()), fail.empty() ? "" : ", planner says ", fail.c_str());
    Say(handler, line);
    float length = 0.0f, sinceShown = 0.0f;
    uint32 walkSeen = 0;
    for (size_t i = 0; i < points.size(); ++i)
    {
        ai::PathNodePoint const& p = points[i];
        float const leg = i ? points[i - 1].point.distance(p.point) : a.distance(p.point);
        length += leg;
        sinceShown += leg;
        bool const walk = p.type == ai::PathNodeType::NODE_PATH || p.type == ai::PathNodeType::NODE_PREPATH;
        bool const show = !walk || (++walkSeen % 25) == 0 || i + 1 == points.size() || leg > 60.0f;
        if (!show)
            continue;
        ai::TravelNode* node = sTravelNodeMap.getNode(p.point, nullptr, 5.0f);
        snprintf(line, sizeof(line), "  #%u %s map %u (%.1f %.1f %.1f)%s%s%s, %.0f yd on%s", static_cast<uint32>(i), TypeName(p.type), p.point.GetMapId(),
            p.point.getX(), p.point.getY(), p.point.getZ(), node ? " node \"" : "", node ? node->getName().c_str() : "", node ? "\"" : "",
            sinceShown, leg > 60.0f ? " (one leg over 60 yd)" : "");
        Say(handler, line);
        sinceShown = 0.0f;
    }
    float const endGap = points.empty() ? a.distance(b) : points.back().point.distance(b);
    snprintf(line, sizeof(line), "end: route %.0f yd long (non-walk legs counted straight), path end %.0f yd from B%s", length, endGap, points.empty() ? " (no path)" : "");
    Say(handler, line);
    return true;
}
} // namespace BotCommands
} // namespace TortoiseBots
