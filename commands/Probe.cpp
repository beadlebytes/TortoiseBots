// pi-lens-ignore-file: all
// .bot probe <map> <x> <y> <z> [fromX fromY fromZ]: read-only terrain, water, path and sight facts at one
// point, as the core sees them (Hatecrest, 2026-12-16: two naga under a Feralas hill that bots walk over the
// top of, 29 yd above them). Prints:
//   1. the grid height (ADT, no vmap) and the vmap height, both searched from z + 2;
//   2. getLiquidStatus at z: the status, the liquid level and its type flags;
//   3. GetWaterLevel at z: the level and the ground it read the liquid at;
//   4. with a from point: the core path from it to the point (type, points, last point, its gap to the point);
//   5. line of sight from the point straight up to 0.5 yd under that water level.
// Paths and sight need a unit on the map: the first bot in the world there. Nothing is written anywhere.
#include "BotCommandHandlers.h"
#include "CommandShared.h"
#include "../runtime/BotManager.h"
#include "Maps/GridMap.h"
#include "Maps/Map.h"
#include "Maps/PathFinder.h"
#include "Player.h"
#include "Chat.h"
#include "Log.h"
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <sstream>
#include <string>

namespace TortoiseBots {
namespace BotCommands {
namespace
{
void Say(ChatHandler* handler, std::string const& line)
{
    sLog.outString("BOTPROBE %s", line.c_str());
    if (handler && handler->GetSession())
        handler->PSendSysMessage("%s", line.c_str());
}

std::string Fmt(char const* format, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, format);
    vsnprintf(buf, sizeof(buf), format, ap);
    va_end(ap);
    return buf;
}

std::string Height(float h)
{
    return h > INVALID_HEIGHT ? Fmt("%.2f", h) : std::string("none");
}
}

bool HandleProbe(ChatHandler* handler, char const* args)
{
    std::istringstream in(args ? args : "");
    uint32 mapId = 0;
    float x = 0, y = 0, z = 0, fx = 0, fy = 0, fz = 0;
    if (!(in >> mapId >> x >> y >> z))
    {
        Say(handler, "usage: probe <map> <x> <y> <z> [fromX fromY fromZ]");
        return true;
    }
    bool const hasFrom = static_cast<bool>(in >> fx >> fy >> fz);

    ::Player* asBot = nullptr;
    for (::Player* bot : BotManager::Instance().GetAllBots())
        if (bot && bot->IsInWorld() && bot->GetMapId() == mapId && !bot->IsBeingTeleported() && !bot->GetTransport())
        {
            asBot = bot;
            break;
        }
    if (!asBot)
    {
        Say(handler, "no bot in the world on that map to probe as");
        return true;
    }
    TerrainInfo const* const terrain = asBot->GetTerrain();
    Map* const map = asBot->GetMap();
    if (!terrain || !map)
    {
        Say(handler, "no terrain or map for that bot");
        return true;
    }

    Say(handler, Fmt("point %u %.2f %.2f %.2f (as %s)", mapId, x, y, z, asBot->GetName()));

    float const grid = terrain->GetHeightStatic(x, y, z + 2.0f, false);
    float const vmap = terrain->GetHeightStatic(x, y, z + 2.0f, true);
    Say(handler, "1 height from z+2: grid " + Height(grid) + ", vmap " + Height(vmap));

    GridMapLiquidData liquid{};
    GridMapLiquidStatus const status = terrain->getLiquidStatus(x, y, z, MAP_ALL_LIQUIDS, &liquid);
    if (status == LIQUID_MAP_NO_WATER)
        Say(handler, "2 liquid at z: no water");
    else
        Say(handler, Fmt("2 liquid at z: status 0x%x, level %.2f, depth level %.2f, type flags 0x%x", static_cast<uint32>(status),
            liquid.level, liquid.depth_level, static_cast<uint32>(liquid.type_flags)));

    float ground = INVALID_HEIGHT;
    float const level = terrain->GetWaterLevel(x, y, z, &ground);
    Say(handler, "3 GetWaterLevel at z: level " + Height(level) + ", ground " + Height(ground));

    if (hasFrom)
    {
        PathFinder path(asBot);
        path.calculate(Vector3(fx, fy, fz), Vector3(x, y, z), false);
        PointsArray const& points = path.getPath();
        if (points.empty())
            Say(handler, Fmt("4 path from %.2f %.2f %.2f: type 0x%x, no points", fx, fy, fz, static_cast<uint32>(path.getPathType())));
        else
        {
            Vector3 const& last = points.back();
            float const gap = (last - Vector3(x, y, z)).length();
            Say(handler, Fmt("4 path from %.2f %.2f %.2f: type 0x%x, %u points, last %.2f %.2f %.2f, %.2f yd from the point",
                fx, fy, fz, static_cast<uint32>(path.getPathType()), static_cast<uint32>(points.size()), last.x, last.y, last.z, gap));
        }
    }

    if (level > INVALID_HEIGHT)
    {
        float const up = level - 0.5f;
        bool const sight = map->isInLineOfSight(x, y, z + 0.5f, x, y, up, true);
        Say(handler, Fmt("5 sight straight up to %.2f: %s", up, sight ? "clear" : "blocked"));
    }
    else
        Say(handler, "5 sight straight up: no water level to look up to");
    return true;
}
} // namespace BotCommands
} // namespace TortoiseBots
