// pi-lens-ignore-file: all
// .bot navislands <map> [all]: which parts of a map's navmesh no bot can walk to from the rest.
//
// The navmesh of the map (its tiles loaded now, or with "all" every tile file there is) is split
// into its connected pieces: polygons joined by an edge or an off-mesh link belong to one piece.
// The largest piece is the mainland. Every other piece is an island: a bot on it cannot walk
// off, and a bot elsewhere cannot walk onto it. Travel nodes are placed on their pieces, so a
// node on an island is a node no walk reaches (research item 4, 2026-12-14: check every mmap
// change, and skip shortcut candidates whose ends are on different pieces).
//
// Without "all", a piece can be cut at the edge of a tile that is not loaded and show as a false
// island; the CSV marks such pieces. "all" reads every tile file of the map on the world thread
// (about 1 GB for a continent): the server stands still for several seconds or more, and the
// tiles stay loaded until restart (GridUnload is 0 here). Not for a measurement window.
// Off-mesh connections (only in Alterac Valley) are left out: the pieces are what a bot walks.
//
// Log only: one summary line in the server log and on the console, and the pieces (largest
// first) in LogsDir/travel_islands_map<N>.csv. World thread: commands run between map updates,
// so no tile is added or removed meanwhile (that stops holding if AsyncTravelPartitions is on).
#include "BotCommandHandlers.h"
#include "CommandShared.h"
#include "../ai/playerbot/TravelNode.h"
#include "../ai/playerbot/WorldPosition.h"
#include "Chat.h"
#include "Config/Config.h"
#include "Log.h"
#include "Timer.h"
#include "Maps/MoveMap.h"
#include "Maps/MoveMapSharedDefines.h"
#include "DetourNavMesh.h"
#include "DetourNavMeshQuery.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace TortoiseBots {
namespace BotCommands {
namespace
{
    struct Piece
    {
        uint32 polys = 0;
        double area = 0.0;               // square yards, flat
        double sumX = 0.0, sumY = 0.0, sumZ = 0.0; // area-weighted, WoW coordinates
        int tileX = 0, tileY = 0;
        std::vector<std::string> nodes;
        bool cut = false;                // touches the edge of a tile that is not loaded
    };

    // Flat area and centre of one polygon, in WoW coordinates (Recast: x = wowY, y = wowZ, z = wowX).
    void PolyShape(dtMeshTile const* tile, dtPoly const* poly, double& area, double& cx, double& cy, double& cz)
    {
        area = 0.0;
        cx = cy = cz = 0.0;
        int const n = poly->vertCount;
        for (int i = 0; i < n; ++i)
        {
            float const* v = &tile->verts[poly->verts[i] * 3];
            cx += v[2];
            cy += v[0];
            cz += v[1];
        }
        if (n)
        {
            cx /= n;
            cy /= n;
            cz /= n;
        }
        for (int i = 0; i < n; ++i)
        {
            float const* a = &tile->verts[poly->verts[i] * 3];
            float const* b = &tile->verts[poly->verts[(i + 1) % n] * 3];
            area += static_cast<double>(a[0]) * b[2] - static_cast<double>(b[0]) * a[2];
        }
        area = std::fabs(area) * 0.5;
    }
} // namespace

bool HandleNavIslands(ChatHandler* handler, char const* args)
{
    if (!IsGmCliHandler(handler))
    {
        WorldSession* session = handler ? handler->GetSession() : nullptr;
        if (!session || session->GetSecurity() < SEC_GAMEMASTER)
        {
            handler->PSendSysMessage("The navmesh island report is for game masters and the server console.");
            return true;
        }
    }
    std::stringstream words(Trim(args ? args : ""));
    uint32 mapId = 0;
    std::string option;
    if (!(words >> mapId))
    {
        handler->PSendSysMessage("Usage: bot navislands <map id> [all]   all: load every tile file of the map first; the server stands still for seconds or more and keeps about 1 GB a continent loaded until restart. Not during a measurement.");
        return true;
    }
    words >> option;
    bool const loadAll = option == "all";

    MMAP::MMapManager* mmap = MMAP::MMapFactory::createOrGetMMapManager();
    if (!mmap)
    {
        handler->PSendSysMessage("No navmesh manager.");
        return true;
    }
    uint32 const startedMs = WorldTimer::getMSTime();
    uint32 const tilesBefore = mmap->getLoadedTilesCount();
    uint32 loadedNow = 0;
    if (loadAll)
        for (int32 x = 0; x < 64; ++x)
            for (int32 y = 0; y < 64; ++y)
                loadedNow += mmap->loadMap(mapId, x, y) ? 1 : 0;
    uint32 const loadMs = WorldTimer::getMSTime() - startedMs;

    dtNavMesh const* mesh = mmap->GetNavMesh(mapId);
    dtNavMeshQuery const* query = mmap->GetNavMeshQuery(mapId);
    if (!mesh || !query)
    {
        handler->PSendSysMessage("Map %u has no navmesh loaded. Try: bot navislands %u all", mapId, mapId);
        return true;
    }

    // Piece number of every walkable polygon, by tile index and polygon index; -1 not yet seen,
    // -2 not walkable (no flags).
    int const maxTiles = mesh->getMaxTiles();
    std::vector<std::vector<int32>> pieceOf(maxTiles);
    uint32 tiles = 0, polys = 0;
    for (int t = 0; t < maxTiles; ++t)
    {
        dtMeshTile const* tile = mesh->getTile(t);
        if (!tile || !tile->header)
            continue;
        ++tiles;
        pieceOf[t].assign(tile->header->polyCount, -1);
        for (int p = 0; p < tile->header->polyCount; ++p)
            if (!tile->polys[p].flags || tile->polys[p].getType() == DT_POLYTYPE_OFFMESH_CONNECTION)
                pieceOf[t][p] = -2;
            else
                ++polys;
    }

    std::vector<Piece> pieces;
    std::vector<dtPolyRef> stack;
    for (int t = 0; t < maxTiles; ++t)
    {
        dtMeshTile const* tile = mesh->getTile(t);
        if (!tile || !tile->header)
            continue;
        for (int p = 0; p < tile->header->polyCount; ++p)
        {
            if (pieceOf[t][p] != -1)
                continue;
            int32 const id = static_cast<int32>(pieces.size());
            pieces.emplace_back();
            Piece& piece = pieces.back();
            piece.tileX = tile->header->x;
            piece.tileY = tile->header->y;
            double biggest = -1.0;
            pieceOf[t][p] = id;
            stack.assign(1, mesh->getPolyRefBase(tile) | static_cast<dtPolyRef>(p));
            while (!stack.empty())
            {
                dtPolyRef const ref = stack.back();
                stack.pop_back();
                dtMeshTile const* at = nullptr;
                dtPoly const* poly = nullptr;
                if (dtStatusFailed(mesh->getTileAndPolyByRef(ref, &at, &poly)))
                    continue;
                ++piece.polys;
                double area, cx, cy, cz;
                PolyShape(at, poly, area, cx, cy, cz);
                piece.area += area;
                piece.sumX += cx * area;
                piece.sumY += cy * area;
                piece.sumZ += cz * area;
                // An edge on the tile border whose neighbour tile is not loaded: the piece may go on there.
                for (int e = 0; e < poly->vertCount && !piece.cut; ++e)
                    if (poly->neis[e] & DT_EXT_LINK)
                    {
                        static int const dx[8] = { 1, 1, 0, -1, -1, -1, 0, 1 };
                        static int const dy[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };
                        int const side = poly->neis[e] & 0xff;
                        if (side < 8 && !mesh->getTileAt(at->header->x + dx[side], at->header->y + dy[side], 0))
                            piece.cut = true;
                    }
                if (area > biggest)
                {
                    biggest = area;
                    piece.tileX = at->header->x;
                    piece.tileY = at->header->y;
                }
                for (unsigned int k = poly->firstLink; k != DT_NULL_LINK; k = at->links[k].next)
                {
                    dtPolyRef const next = at->links[k].ref;
                    if (!next)
                        continue;
                    unsigned int salt = 0, it = 0, ip = 0;
                    mesh->decodePolyId(next, salt, it, ip);
                    if (it >= pieceOf.size() || ip >= pieceOf[it].size() || pieceOf[it][ip] != -1)
                        continue;
                    pieceOf[it][ip] = id;
                    stack.push_back(next);
                }
            }
        }
    }
    if (pieces.empty())
    {
        handler->PSendSysMessage("Map %u: no walkable polygons in the %u loaded tiles.", mapId, tiles);
        return true;
    }

    // Travel nodes onto their pieces.
    dtQueryFilter filter;
    filter.setIncludeFlags(NAV_GROUND | NAV_WATER);
    filter.setExcludeFlags(0);
    float const extents[3] = { 5.0f, 10.0f, 5.0f };
    uint32 nodesPlaced = 0, nodesOffMesh = 0;
    for (TravelNode* node : sTravelNodeMap.GetNodes())
    {
        if (!node || node->getMapId() != mapId)
            continue;
        WorldPosition const& at = *node->getPosition();
        float const point[3] = { at.getY(), at.getZ(), at.getX() };
        float nearest[3] = { 0.0f, 0.0f, 0.0f };
        dtPolyRef ref = 0;
        if (dtStatusFailed(query->findNearestPoly(point, extents, &filter, &ref, nearest)) || !ref)
        {
            ++nodesOffMesh;
            continue;
        }
        unsigned int salt = 0, it = 0, ip = 0;
        mesh->decodePolyId(ref, salt, it, ip);
        if (it >= pieceOf.size() || ip >= pieceOf[it].size() || pieceOf[it][ip] < 0)
        {
            ++nodesOffMesh;
            continue;
        }
        pieces[pieceOf[it][ip]].nodes.push_back(node->getName());
        ++nodesPlaced;
    }

    std::vector<uint32> order(pieces.size());
    for (uint32 i = 0; i < order.size(); ++i)
        order[i] = i;
    std::sort(order.begin(), order.end(), [&](uint32 l, uint32 r) { return pieces[l].area > pieces[r].area; });
    Piece const& mainland = pieces[order[0]]; // not "main": ACE defines it as a macro
    uint32 islandsWithNodes = 0, nodesOnIslands = 0, cutPieces = 0;
    for (uint32 i = 1; i < order.size(); ++i)
        cutPieces += pieces[order[i]].cut ? 1 : 0;
    for (uint32 i = 1; i < order.size(); ++i)
        if (!pieces[order[i]].nodes.empty())
        {
            ++islandsWithNodes;
            nodesOnIslands += static_cast<uint32>(pieces[order[i]].nodes.size());
        }

    std::string logsDir = sConfig.GetStringDefault("LogsDir", "");
    if (!logsDir.empty() && logsDir.back() != '/' && logsDir.back() != '\\')
        logsDir += '/';
    std::string const fileName = logsDir + "travel_islands_map" + std::to_string(mapId) + ".csv";
    if (FILE* file = fopen(fileName.c_str(), "w"))
    {
        fprintf(file, "rank,polys,area_sq_yd,x,y,z,tile_x,tile_y,cut_at_unloaded_tile,node_count,nodes\n");
        for (uint32 i = 0; i < order.size(); ++i)
        {
            Piece const& piece = pieces[order[i]];
            double const a = piece.area > 0.0 ? piece.area : 1.0;
            std::string names;
            for (std::string const& name : piece.nodes)
            {
                std::string clean = name;
                std::replace(clean.begin(), clean.end(), ',', ' ');
                std::replace(clean.begin(), clean.end(), ';', ' ');
                names += (names.empty() ? "" : ";") + clean;
            }
            fprintf(file, "%u,%u,%.0f,%.1f,%.1f,%.1f,%d,%d,%s,%u,%s\n", i, piece.polys, piece.area, piece.sumX / a, piece.sumY / a,
                piece.sumZ / a, piece.tileX, piece.tileY, piece.cut ? "yes" : "no", static_cast<uint32>(piece.nodes.size()), names.c_str());
        }
        fclose(file);
    }
    else
        sLog.outError("TRAVELISLANDS cannot write %s", fileName.c_str());

    char summary[800];
    snprintf(summary, sizeof(summary),
        "TRAVELISLANDS map=%u: %u tiles of this map in the mesh%s (all maps: %u tiles loaded before, %u after); %u walkable polygons in %u pieces; "
        "mainland %u polygons, %.0f sq yd, %u nodes; %u other pieces (%u of them cut at a tile that is not loaded, so maybe not islands), "
        "%u of them hold %u travel nodes; %u nodes found no polygon; %.1f s (%.1f s loading); list in %s",
        mapId, tiles, loadAll ? (", " + std::to_string(loadedNow) + " read now").c_str() : ", loaded ones only", tilesBefore,
        mmap->getLoadedTilesCount(), polys, static_cast<uint32>(pieces.size()), mainland.polys, mainland.area,
        static_cast<uint32>(mainland.nodes.size()), static_cast<uint32>(pieces.size() - 1), cutPieces, islandsWithNodes, nodesOnIslands,
        nodesOffMesh, (WorldTimer::getMSTime() - startedMs) / 1000.0f, loadAll ? loadMs / 1000.0f : 0.0f, fileName.c_str());
    sLog.outString("%s", summary);
    handler->PSendSysMessage("%s", summary);
    return true;
}

} // namespace BotCommands
} // namespace TortoiseBots
