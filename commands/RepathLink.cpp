// pi-lens-ignore-file: all
// .bot repathlink <from node id> <to node id> [bot name]: rebuild one walk link's path on the
// navmesh of today, in memory only, and write the SQL that would store it.
//
// Some stored walk-link paths climb cliffs no bot can walk (2026-12-15: the Dragonmaw basin road
// 556 -> 1126 rises 49 yd over 48 yd; 42 such steps on 14 link pairs held 1,133 stuck walk-test
// bots). There is no other way to rebuild one link: a link row with calculated = 0 makes the next
// start regenerate and rewrite the whole store. This command rebuilds the path from the start
// node with the navmesh walk the generator's TravelNode::buildPath starts with (not its fall-back to
// the reverse link's path), as a bot on that map (the pathfinder needs
// a unit), and keeps it in the loaded graph until the next start, so routes and walk tests can
// try it. It prints the old and the new path (points, length, steep steps: a rise of more than
// 10 yd that is steeper than 45 degrees). When the new path reaches the end node it writes
// logs/repath_<from>_<to>.sql: DELETE and INSERT of that link's path rows and an UPDATE of its
// distance, nothing else. Nothing is written to the database by the command; applying the file
// is a world-DB write (Jeff's yes, a snapshot first, the travel-graph save procedure).
//
// Console only: console commands run between map updates, so no bot is reading the graph.
// One direction per call; run it again with the ids swapped for the way back.
#include "BotCommandHandlers.h"
#include "CommandShared.h"
#include "../ai/playerbot/TravelNode.h"
#include "../ai/playerbot/WorldPosition.h"
#include "../runtime/BotManager.h"
#include "Config/Config.h"
#include "ObjectAccessor.h"
#include "Player.h"
#include "Chat.h"
#include "Log.h"
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace TortoiseBots {
namespace BotCommands {
namespace
{
void Say(ChatHandler* handler, std::string const& line)
{
    sLog.outString("REPATHLINK %s", line.c_str());
    if (handler && handler->GetSession())
        handler->PSendSysMessage("%s", line.c_str());
}

struct PathShape
{
    uint32 points = 0;
    float length = 0.0f;
    uint32 steepSteps = 0;
    float worstRise = 0.0f, worstRiseFlat = 0.0f;
    float endGap = 0.0f;
    float startGap = 0.0f;               // first point to the start node
    float endX = 0.0f, endY = 0.0f, endZ = 0.0f; // last point, to line an incomplete path up with bot stall spots
};

PathShape Shape(std::vector<ai::WorldPosition> const& path, ai::WorldPosition const& start, ai::WorldPosition const& end)
{
    PathShape shape;
    shape.points = static_cast<uint32>(path.size());
    for (size_t i = 1; i < path.size(); ++i)
    {
        float const dx = path[i].getX() - path[i - 1].getX(), dy = path[i].getY() - path[i - 1].getY();
        float const flat = std::sqrt(dx * dx + dy * dy);
        float const dz = path[i].getZ() - path[i - 1].getZ();
        shape.length += path[i].distance(path[i - 1]);
        if (std::fabs(dz) > 10.0f && std::fabs(dz) > flat)
        {
            ++shape.steepSteps;
            if (std::fabs(dz) > std::fabs(shape.worstRise))
            {
                shape.worstRise = dz;
                shape.worstRiseFlat = flat;
            }
        }
    }
    shape.endGap = path.empty() ? -1.0f : path.back().distance(end);
    shape.startGap = path.empty() ? -1.0f : path.front().distance(start);
    if (!path.empty())
    {
        shape.endX = path.back().getX();
        shape.endY = path.back().getY();
        shape.endZ = path.back().getZ();
    }
    return shape;
}

std::string Describe(char const* which, PathShape const& shape, bool complete)
{
    char line[400];
    snprintf(line, sizeof(line), "%s path: %u points, %.0f yd, ends %.1f yd from the end node, %s, %u steep steps%s", which,
        shape.points, shape.length, shape.endGap, complete ? "complete" : "not complete", shape.steepSteps,
        shape.steepSteps ? "" : " (none)");
    std::string text = line;
    snprintf(line, sizeof(line), " start-gap=%.1f end=(%.1f %.1f %.1f)", shape.startGap, shape.endX, shape.endY, shape.endZ);
    text += line;
    if (shape.steepSteps)
    {
        snprintf(line, sizeof(line), " (worst %+.1f yd over %.1f yd flat)", shape.worstRise, shape.worstRiseFlat);
        text += line;
    }
    return text;
}
} // namespace

bool HandleRepathLink(ChatHandler* handler, char const* args)
{
    if (!IsGmCliHandler(handler))
    {
        handler->PSendSysMessage("repathlink runs from the server console only.");
        return true;
    }
    std::stringstream words(Trim(args ? args : ""));
    uint32 fromId = 0, toId = 0;
    if (!(words >> fromId >> toId))
    {
        handler->PSendSysMessage("Usage: bot repathlink <from node id> <to node id> [bot name]   (in memory only; writes logs/repath_<from>_<to>.sql)");
        return true;
    }
    std::string botName;
    words >> botName;

    ai::TravelNode* from = sTravelNodeMap.GetNodeByStoreId(fromId);
    ai::TravelNode* to = sTravelNodeMap.GetNodeByStoreId(toId);
    if (!from || !to)
    {
        Say(handler, "no loaded node has that id (ids are ai_playerbot_travelnode.id)");
        return true;
    }
    if (from->GetMapId() != to->GetMapId())
    {
        Say(handler, "the two nodes are on different maps; only walk links can be rebuilt");
        return true;
    }
    if (!from->hasPathTo(to))
    {
        Say(handler, "there is no link from the first node to the second");
        return true;
    }
    ai::TravelNodePath* path = from->getPathTo(to);
    if (path->getPathType() != TravelNodePathType::walk)
    {
        Say(handler, "that link is not a walk link");
        return true;
    }

    uint32 const mapId = from->GetMapId();
    ::Player* asBot = nullptr;
    if (!botName.empty())
        asBot = sObjectAccessor.FindPlayerByName(botName.c_str());
    else
        for (::Player* bot : BotManager::Instance().GetAllBots())
            if (bot && bot->IsInWorld() && bot->GetMapId() == mapId && !bot->IsBeingTeleported() && !bot->IsGameMaster())
            {
                asBot = bot;
                break;
            }
    if (!asBot || !asBot->IsInWorld() || asBot->GetMapId() != mapId)
    {
        Say(handler, botName.empty() ? "no bot in the world on that map to path as; name one on it" : "that bot is not in the world on that map");
        return true;
    }

    std::unique_lock<std::shared_timed_mutex> lock(sTravelNodeMap.m_nMapMtx, std::defer_lock);
    if (!lock.try_lock_for(std::chrono::seconds(5)))
    {
        Say(handler, "the travel graph is busy; try again");
        return true;
    }

    ai::WorldPosition const endPos = *to->getPosition();
    std::vector<ai::WorldPosition> const oldPath = path->getPath();
    float const oldDistance = path->getDistance();
    bool const oldComplete = path->getComplete();

    char head[256];
    snprintf(head, sizeof(head), "link %u [%s] -> %u [%s], map %u, planned as %s; old distance %.0f", fromId, from->getName().c_str(),
        toId, to->getName().c_str(), mapId, asBot->GetName(), oldDistance);
    Say(handler, head);
    Say(handler, Describe("old", Shape(oldPath, *from->getPosition(), endPos), oldComplete));

    // The navmesh walk from the start node, as TravelNode::buildPath begins it, but without its
    // fall-backs: when the forward walk fails, buildPath takes the reverse link's stored path,
    // which here is the same bad path the other way.
    ai::WorldPosition const startPos = *from->getPosition();
    std::vector<ai::WorldPosition> const newPath = endPos.GetPathFromPath({ startPos }, asBot);
    bool const newComplete = newPath.size() >= 2 && endPos.isPathTo(newPath);
    PathShape const newShape = Shape(newPath, startPos, endPos);
    if (newComplete)
    {
        path->setPath(newPath);
        path->setComplete(true);
        path->setCalculated(false);
        path->calculateCost(false); // distance, swim distance and the creature levels along the new path; sets calculated
    }
    Say(handler, Describe("new", newShape, newComplete));

    if (!newComplete)
    {
        Say(handler, "the navmesh gives no whole path between the two nodes; the old path is kept and no file is written");
        return true;
    }
    if (newShape.steepSteps)
        Say(handler, "note: the new path has steep steps too (the navmesh itself climbs there); judge it before storing it");
    path->setCalculated(true);

    std::string logsDir = sConfig.GetStringDefault("LogsDir", "");
    if (!logsDir.empty() && logsDir.back() != '/' && logsDir.back() != '\\')
        logsDir += '/';
    std::string const fileName = logsDir + "repath_" + std::to_string(fromId) + "_" + std::to_string(toId) + ".sql";
    std::ofstream file(fileName, std::ios::trunc);
    if (!file)
    {
        Say(handler, "the new path is in the loaded graph, but the SQL file could not be written: " + fileName);
        return true;
    }
    char line[400];
    file << "-- .bot repathlink " << fromId << ' ' << toId << ": " << from->getName() << " -> " << to->getName() << '\n';
    file << "-- old: " << oldPath.size() << " points, distance " << oldDistance << "; new: " << newPath.size() << " points, distance "
        << path->getDistance() << ", " << newShape.steepSteps << " steep steps\n";
    file << "-- World-DB write: Jeff's yes and a snapshot first.\n";
    file << "-- One direction only: the reverse link (" << toId << " -> " << fromId << ") keeps its old path until it is rebuilt too.\n";
    snprintf(line, sizeof(line), "DELETE FROM `ai_playerbot_travelnode_path` WHERE `node_id` = %u AND `to_node_id` = %u;\n", fromId, toId);
    file << line;
    for (uint32 nr = 0; nr < newPath.size(); ++nr)
    {
        snprintf(line, sizeof(line), "INSERT INTO `ai_playerbot_travelnode_path` (`node_id`, `to_node_id`, `nr`, `map_id`, `x`, `y`, `z`) VALUES (%u, %u, %u, %u, %f, %f, %f);\n",
            fromId, toId, nr, newPath[nr].GetMapId(), newPath[nr].getX(), newPath[nr].getY(), newPath[nr].getZ());
        file << line;
    }
    std::vector<uint8> const levels = path->getMaxLevelCreature();
    snprintf(line, sizeof(line), "UPDATE `ai_playerbot_travelnode_link` SET `distance` = %f, `swim_distance` = %f, `max_creature_0` = %u, `max_creature_1` = %u, `max_creature_2` = %u WHERE `node_id` = %u AND `to_node_id` = %u AND `type` = 1;\n",
        path->getDistance(), path->getSwimDistance(), (uint32)levels[0], (uint32)levels[1], (uint32)levels[2], fromId, toId);
    file << line;
    Say(handler, "the new path is in the loaded graph until the next start; SQL to store it: " + fileName);
    return true;
}
} // namespace BotCommands
} // namespace TortoiseBots
