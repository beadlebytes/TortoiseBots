#include "WorldPosition.h"
#include "runtime/T4ParallelAudit.h"
#include "runtime/T5Audit.h"
#include "runtime/GraphCacheLock.h"
#include "GuidPosition.h"
#include "playerbot/PlayerbotAI.h"
#include "playerbot/TravelMgr.h"
#include "TravelNode.h"
#include "playerbot/MagmaHazardPolicy.h"
#include "playerbot/SwimPathPolicy.h"
#include "../../runtime/PlayerbotAIStorage.h"
#include "playerbot/policy/travel/TravelGraphGenPolicy.h"
#include "playerbot/policy/travel/PointDangerPolicy.h"
#include "playerbot/policy/travel/KeepPartPolicy.h"
#include "playerbot/policy/travel/LongSearchPolicy.h"
#include "playerbot/policy/travel/TurnDeadlinePolicy.h"
#include "playerbot/policy/travel/MoveLegPolicy.h"
#include "playerbot/EliteAvoidEarly.h"
#include "../../runtime/TravelHostileTown.h"
#include "playerbot/MmapGate.h"
#include "playerbot/PlayerbotAIConfig.h"

#include "Maps/Map.h"

#include "World.h"
#include "Maps/CellImpl.h"
#include "ObjectAccessor.h"
#include "Transports/Transport.h"

#include "Maps/MoveMap.h"

#include "vmap/VMapFactory.h"

#include <numeric>
#include <atomic>
#include <mutex>
#ifdef _MSC_VER
#include <intrin.h>
#endif
#include <atomic>
#include <iomanip>
#include <cstring>

using namespace ai;
using namespace MaNGOS;

// SwimPathPolicy.h mirrors the core's path types and liquid states.
static_assert(ai::kPathTypeNormal == PATHFIND_NORMAL && ai::kPathTypeShortcut == PATHFIND_SHORTCUT &&
    ai::kPathTypeIncomplete == PATHFIND_INCOMPLETE && ai::kPathTypeNoPath == PATHFIND_NOPATH &&
    ai::kPathTypeNotUsingPath == PATHFIND_NOT_USING_PATH && ai::kPathTypeDestForced == PATHFIND_DEST_FORCED &&
    ai::kPathTypeFlyPath == PATHFIND_FLYPATH && ai::kPathTypeUnderwater == PATHFIND_UNDERWATER,
    "SwimPathPolicy.h path types out of step with the core's PathFinder.h");
static_assert(ai::kLiquidNoWater == LIQUID_MAP_NO_WATER && ai::kLiquidAboveWater == LIQUID_MAP_ABOVE_WATER &&
    ai::kLiquidWaterWalk == LIQUID_MAP_WATER_WALK && ai::kLiquidInWater == LIQUID_MAP_IN_WATER &&
    ai::kLiquidUnderWater == LIQUID_MAP_UNDER_WATER,
    "SwimPathPolicy.h liquid states out of step with the core's GridMapDefines.h");
static_assert(ai::kLiquidTypeMagma == MAP_LIQUID_TYPE_MAGMA && ai::kLiquidTypeOcean == MAP_LIQUID_TYPE_OCEAN &&
    ai::kLiquidTypeSlime == MAP_LIQUID_TYPE_SLIME && ai::kLiquidTypeWater == MAP_LIQUID_TYPE_WATER &&
    ai::kSwimLiquidRequest == 0,
    "SwimPathPolicy.h liquid types out of step with the core's GridMapDefines.h");
static_assert(ai::kNavGround == NAV_GROUND && ai::kNavMagma == NAV_MAGMA && ai::kNavSlime == NAV_SLIME &&
    ai::kNavWater == NAV_WATER && ai::kNavSteepSlopes == NAV_STEEP_SLOPES,
    "SteepSlopePolicy.h nav flags out of step with the core's MoveMapSharedDefines.h");
static_assert(ai::kSteepPathNoPath == PATHFIND_NOPATH,
    "SteepSlopePolicy.h NOPATH out of step with the core's PathFinder.h");
static_assert(ai::KeepPart::kNormal == PATHFIND_NORMAL && ai::KeepPart::kIncomplete == PATHFIND_INCOMPLETE,
    "KeepPartPolicy.h path types out of step with the core's PathFinder.h");

namespace
{
    // Move plan step 2 (grid-free navmesh calls): what getPathStepFrom, getPathFromPath and the swim checks
    // read about the mover. With the plan's TravelPlanSnapshot in scope for `bot` (getFullPath,
    // AiPlayerbot.TravelPlanSnapshot 1 or 2) they read the snapshot, taken on the bot's own thread, and the
    // PathFinder is made from its PathSource; otherwise the live Unit, the same calls as before. A snapshot is
    // only taken for a grounded bot off transports (TravelPlanSnapshot::Wanted), so it has no transport.
    // `bot` is non-null in every caller.
    TravelPlanSnapshot const* MoverSnapshot(const Unit* bot)
    {
        TravelPlanSnapshot const* const snap = TravelPlanSnapshot::For(bot);
        return snap && snap->pathSource.map ? snap : nullptr;
    }
    std::unique_ptr<PathFinder> MakePathFinder(const Unit* bot)
    {
        TravelPlanSnapshot const* const snap = bot ? MoverSnapshot(bot) : nullptr;
        std::unique_ptr<PathFinder> finder = snap ? std::make_unique<PathFinder>(snap->pathSource) : std::make_unique<PathFinder>(bot);
        if (LongSearch::Try const* const longTry = LongSearch::Try::Current())
            finder->SetLongSearch(static_cast<int32>(longTry->nodes), longTry->corners);
        return finder;
    }
    uint32 MoverMapId(const Unit* bot)
    {
        TravelPlanSnapshot const* const snap = MoverSnapshot(bot);
        return snap ? snap->pathSource.mapId : bot->GetMapId();
    }
    uint32 MoverInstanceId(const Unit* bot)
    {
        TravelPlanSnapshot const* const snap = MoverSnapshot(bot);
        return snap ? snap->instanceId : bot->GetInstanceId();
    }
    bool MoverOnTransport(const Unit* bot)
    {
        return !MoverSnapshot(bot) && bot->GetTransport();
    }
    Map const* MoverMap(const Unit* bot)
    {
        TravelPlanSnapshot const* const snap = MoverSnapshot(bot);
        return snap ? snap->pathSource.map : bot->FindMap();
    }
    TerrainInfo const* MoverTerrain(const Unit* bot)
    {
        TravelPlanSnapshot const* const snap = MoverSnapshot(bot);
        return snap ? snap->pathSource.terrain : bot->GetTerrain();
    }
    bool MoverInWater(const Unit* bot)
    {
        TravelPlanSnapshot const* const snap = MoverSnapshot(bot);
        return snap ? snap->inWater : bot->IsInWater();
    }
    WorldPosition MoverPosition(const Unit* bot)
    {
        TravelPlanSnapshot const* const snap = MoverSnapshot(bot);
        return snap ? snap->position : WorldPosition(bot);
    }

    // The core's straight swim answer (SwimPathPolicy.h) for `bot`: every leg of
    // the path in water or ocean (no magma, no slime) at every sample, and in the
    // bot's sight (vmaps and dynamic objects, half a yard up). False for a bot on
    // a transport, out of the world, or on another map than the path.
    bool SwimPathFits(const std::vector<WorldPosition>& path, const Unit* bot)
    {
        if (!bot || MoverOnTransport(bot) || path.size() < 2)
            return false;
        Map const* const map = MoverMap(bot);
        TerrainInfo const* const terrain = map ? map->GetTerrain() : nullptr;
        if (!terrain)
            return false;
        auto const liquidAt = [terrain](float x, float y, float z, uint32 request, uint32& typeFlags)
        {
            GridMapLiquidData data{};
            uint32 const status = static_cast<uint32>(terrain->getLiquidStatus(x, y, z, static_cast<uint8>(request), &data));
            typeFlags = status != LIQUID_MAP_NO_WATER ? data.type_flags : 0;
            return status;
        };
        for (size_t i = 1; i < path.size(); ++i)
        {
            WorldPosition const& a = path[i - 1];
            WorldPosition const& b = path[i];
            if (a.GetMapId() != map->GetId() || b.GetMapId() != map->GetId())
                return false;
            if (!ai::SwimLineInWater(a.getX(), a.getY(), a.getZ(), b.getX(), b.getY(), b.getZ(), liquidAt))
                return false;
            if (!map->isInLineOfSight(a.getX(), a.getY(), a.getZ() + 0.5f, b.getX(), b.getY(), b.getZ() + 0.5f, true))
                return false;
        }
        return true;
    }

    // A swim route as getPathStepFrom judges it (rerun_dive 2026-12-16; wow review of 792cc15c8):
    // - The core counts a point as in the liquid down to 2 yd under its own ground (GridMap.cpp
    //   getLiquidStatus: z > ground_level - 2). A target sunk deeper than that under the core's ground read
    //   as out of the water (Everstill footlocker: "sample 14 of 15 at z 28.9: liquid status 0", sample 13
    //   two yd up the same line in water), so every dive to it failed its last sample. The end is judged at
    //   the core's ground - kSwimFloorJudgeYd when it lies deeper; the walked route still ends on it.
    // - dive: a descent from just under the surface to an end in the water. Its legs are judged in pieces of
    //   at most kSwimRoutePieceYd, so a straight dive past SwimPathFits' 80 yd leg cap (Desolace Slitherblade
    //   sea witch, 103 yd under a bot on the surface) can be judged, but only within kSwimDiveMaxPlaneYd in the
    //   plane: depth, not a long blind swim under water (breath). Other lines keep the 80 yd cap.
    constexpr float kSwimFloorJudgeYd = 1.5f;
    constexpr float kSwimRoutePieceYd = 40.0f;
    constexpr float kSwimDiveMaxPlaneYd = 50.0f;
    bool SwimRouteFits(std::vector<WorldPosition> path, const Unit* bot, bool dive)
    {
        if (!bot || path.size() < 2)
            return false;
        WorldPosition const end = path.back();
        if (dive && std::sqrt(path.front().sqDistance2d(end)) > kSwimDiveMaxPlaneYd)
            return false;
        if (TerrainInfo const* const terrain = MoverTerrain(bot))
        {
            float const ground = terrain->GetHeightStatic(end.getX(), end.getY(), end.getZ(), true, DEFAULT_WATER_SEARCH);
            if (ground > INVALID_HEIGHT && end.getZ() <= ground - 2.0f)
                path.back() = WorldPosition(end.GetMapId(), end.getX(), end.getY(), ground - kSwimFloorJudgeYd);
        }
        if (!dive)
            return SwimPathFits(path, bot);
        std::vector<WorldPosition> pieces{ path.front() };
        for (size_t i = 1; i < path.size(); ++i)
        {
            WorldPosition const& a = path[i - 1];
            WorldPosition const& b = path[i];
            int const n = std::max(1, static_cast<int>(std::ceil(a.distance(b) / kSwimRoutePieceYd)));
            for (int k = 1; k <= n; ++k)
            {
                float const t = static_cast<float>(k) / n;
                pieces.push_back(WorldPosition(b.GetMapId(), a.getX() + (b.getX() - a.getX()) * t,
                    a.getY() + (b.getY() - a.getY()) * t, a.getZ() + (b.getZ() - a.getZ()) * t));
            }
        }
        return SwimPathFits(pieces, bot);
    }

    // Open sea far from any surface poly (water mmaps put the polys on the floor): the core answers a swimmer
    // with a straight 0x81/0x11 line hundreds of yd long, refused by the 80 yd cap or a model on it, and the
    // bot had no route at all (rerun_watercost2 2026-12-16, Southridge -> Wavethrasher: "own route 1 points,
    // 0.0 yd", left 490 and 966, the bot bobbing at the surface). Give it one surface leg toward the end: up
    // to kSwimSeaLegYd in the plane, 1 yd under the water level there (it keeps breathing), straight at the end
    // or turned up to 50 degrees round a model, the first that is a swim line. Re-planned as it is walked.
    constexpr float kSwimSeaLegYd = 60.0f;
    constexpr float kSwimSeaLegDryEndYd = 100.0f;
    constexpr float kSwimSeaLegMinDepthYd = 3.0f; // water under a leg's end: offshore, not wading
    std::vector<WorldPosition> SwimSeaLeg(WorldPosition const& start, WorldPosition const& end, const Unit* bot)
    {
        float const dx = end.getX() - start.getX();
        float const dy = end.getY() - start.getY();
        float const plane = std::sqrt(dx * dx + dy * dy);
        if (plane <= kSwimSeaLegYd)
            return {};
        // A dry end (rerun_seachunk 2026-12-16: Rethress and Naszharr -> Southridge Beach ran out of time 73 and
        // 92 yd off in the shallows): legs moving 30-60 yd keep the no-progress hand-off and the stall trigger from
        // firing, so the swim-out and shore search that landed these bots never got a turn. Within
        // kSwimSeaLegDryEndYd of a dry end, landing is theirs (both reach 30 yd); further out (a crossing to
        // Balor), legs as before (wow review).
        float const endLevel = end.getWaterLevel();
        if ((endLevel <= INVALID_HEIGHT || endLevel < end.getZ()) && plane <= kSwimSeaLegDryEndYd)
            return {};
        float const heading = std::atan2(dy, dx);
        constexpr float kTurnsDeg[] = { 0.0f, 25.0f, -25.0f, 50.0f, -50.0f };
        for (float const reach : { kSwimSeaLegYd, kSwimSeaLegYd / 2.0f })
            for (float const turnDeg : kTurnsDeg)
            {
                float const a = heading + turnDeg * static_cast<float>(M_PI) / 180.0f;
                WorldPosition leg(start.GetMapId(), start.getX() + reach * std::cos(a), start.getY() + reach * std::sin(a), start.getZ());
                TerrainInfo const* const terrain = MoverTerrain(bot);
                float ground = INVALID_HEIGHT;
                float const level = terrain ? terrain->GetWaterLevel(leg.getX(), leg.getY(), leg.getZ(), &ground) : INVALID_HEIGHT;
                if (level <= INVALID_HEIGHT || level < start.getZ() - 5.0f || level > start.getZ() + 5.0f)
                    continue;
                if (ground > INVALID_HEIGHT && level - ground < kSwimSeaLegMinDepthYd) // no ground in 50 yd: deep
                    continue;
                leg.setZ(level - 1.0f);
                if (SwimPathFits({ start, leg }, bot))
                    return { start, leg };
            }
        return {};
    }

    // See getPathStepFrom: a swimmer's route lifted off the sea floor while it runs over deep water (wow review of
    // d12f8dfa2): leading shallows (a bot just waded in) are left as they are and the run starts at the first deep
    // point; the run ends at the first shallow point after it, within kSwimDiveMaxPlaneYd of the end, or past
    // kSwimLiftRouteYd along the route (cost: points come every 4 yd and the bot re-plans long before); and the
    // longest prefix whose legs are swim lines is kept, its join to the next mesh point only asked to be in sight.
    constexpr float kSwimLiftRouteYd = 120.0f;
    void LiftSeaFloorRoute(std::vector<WorldPosition>& route, WorldPosition const& end, const Unit* bot)
    {
        TerrainInfo const* const terrain = MoverTerrain(bot);
        Map const* const map = MoverMap(bot);
        if (!terrain || !map)
            return;
        std::vector<WorldPosition> lifted = route;
        size_t first = 0, last = 0; // deep run [first, last], lifted in `lifted`
        float along = 0.0f;
        for (size_t i = 1; i < lifted.size(); ++i)
        {
            along += route[i - 1].distance(route[i]);
            WorldPosition& p = lifted[i];
            if (along > kSwimLiftRouteYd || std::sqrt(p.sqDistance2d(end)) <= kSwimDiveMaxPlaneYd)
                break;
            float ground = INVALID_HEIGHT;
            float const level = terrain->GetWaterLevel(p.getX(), p.getY(), p.getZ(), &ground);
            bool const deep = level > INVALID_HEIGHT && !(ground > INVALID_HEIGHT && level - ground < kSwimSeaLegMinDepthYd);
            if (!deep)
            {
                if (first)
                    break;
                continue;
            }
            if (!first)
                first = i;
            last = i;
            if (p.getZ() < level - 1.0f)
                p.setZ(level - 1.0f);
        }
        if (!first)
            return;
        // The longest prefix of swim-line legs, from the point before the run.
        size_t good = first - 1;
        for (size_t k = first; k <= last; ++k)
        {
            if (!SwimPathFits({ lifted[k - 1], lifted[k] }, bot))
                break;
            good = k;
        }
        // Its join to the next point left on the mesh must be in sight; shorten until it is.
        auto const inSight = [map](WorldPosition const& a, WorldPosition const& b)
        {
            return map->isInLineOfSight(a.getX(), a.getY(), a.getZ() + 0.5f, b.getX(), b.getY(), b.getZ() + 0.5f, true);
        };
        while (good >= first && good + 1 < route.size() && !inSight(lifted[good], route[good + 1]))
            --good;
        if (good < first)
            return;
        for (size_t k = first; k <= good; ++k)
            route[k] = lifted[k];
    }
}

namespace
{
    // The water cost's cost-1 retry (getPathStepFrom): one bot_events row per route the first time it is
    // used, so a run shows how often (wow review). info1 the step's start "map x y z", info2 its end "x y z",
    // info3 the kept core path type.
    thread_local bool tWaterCostFallbackLogged = false;
    void WaterCostFallbackUsed(const Unit* bot, WorldPosition const& from, WorldPosition const& to, uint32 type)
    {
        if (tWaterCostFallbackLogged || !bot || TortoiseBots::GraphCache::InPool() || !bot->IsPlayer())
            return;
        tWaterCostFallbackLogged = true;
        PlayerbotAI* const botAi = PlayerbotAIStorage::Instance().GetAI(const_cast<Player*>(static_cast<Player const*>(bot)));
        if (!botAi)
            return;
        char a[96], b[64], t[16];
        snprintf(a, sizeof(a), "%u %.1f %.1f %.1f", from.GetMapId(), from.getX(), from.getY(), from.getZ());
        snprintf(b, sizeof(b), "%.1f %.1f %.1f", to.getX(), to.getY(), to.getZ());
        snprintf(t, sizeof(t), "0x%x", type);
        sPlayerbotAIConfig.logEvent(botAi, "WaterCostFallback", a, b, t);
    }
}

WorldPosition::WorldPosition(const uint32 mapId, const GuidPosition& guidP, uint32 instanceId)
{
    if (guidP.mapId !=0 || guidP.x != 0 || guidP.y != 0 || guidP.z !=0) {
        set(WorldPosition(guidP.mapId, guidP.x, guidP.y, guidP.z, guidP.o));
        return;
    }

    set(ObjectGuid(guidP), guidP.mapId, instanceId);
 }

void WorldPosition::set(const ObjectGuid& guid, const uint32 mapId, const uint32 instanceId)
{
    switch (guid.GetHigh())
    {
    case HIGHGUID_PLAYER:
    {
        Player* player = sObjectAccessor.FindPlayer(guid);
        T4_GUARD_PLAYER("player WorldPosition.cpp:275", player);
        if (player)
        {
            set(player);
            return;
        }
        break;
    }
    case HIGHGUID_GAMEOBJECT:
    {
        GameObjectDataPair const* gpair = sObjectMgr.GetGODataPair(guid.GetCounter());
        if (gpair)
        {
            set(gpair);
            return;
        }
        break;
    }
    case HIGHGUID_UNIT:
    {
        setMapId(mapId);
        setX(1); //Pretend to know so map can be loaded.
        if (Map* map = getMap(instanceId))
        {
            Creature* creature = map->GetAnyTypeCreature(guid);
            if (creature)
            {
                set(creature);
                return;
            }
        }

        CreatureDataPair const* cpair = sObjectMgr.GetCreatureDataPair(guid.GetCounter());
        if (cpair)
        {
            set(cpair);
            return;
        }
        break;
    }
    case HIGHGUID_TRANSPORT:
    case HIGHGUID_MO_TRANSPORT:
    case HIGHGUID_ITEM:
    case HIGHGUID_PET:
    case HIGHGUID_DYNAMICOBJECT:
    case HIGHGUID_CORPSE:
        set(WorldPosition());
        return;
    }

    set(WorldPosition());
}

WorldPosition::WorldPosition(const std::vector<WorldPosition*>& list, const WorldPositionConst conType)
{
    uint32 size = list.size();
    if (size == 0)
        return;
    else if (size == 1)
        set(*list.front());
    else if (conType == WP_RANDOM)
        set(*list[urand(0, size - 1)]);
    else if (conType == WP_CENTROID)
        set(std::accumulate(list.begin(), list.end(), WorldLocation(list[0]->GetMapId(), 0, 0, 0, 0), [size](WorldLocation i, WorldPosition* j) {i.x += j->getX() / size; i.y += j->getY() / size; i.z += j->getZ() / size; i.o += j->getO() / size; return i; }));
    else if (conType == WP_MEAN_CENTROID)
    {
        WorldPosition pos = WorldPosition(list, WP_CENTROID);
        set(*pos.closestSq(list));
    }
}

WorldPosition::WorldPosition(const std::vector<WorldPosition>& list, const WorldPositionConst conType)
{
    uint32 size = list.size();
    if (size == 0)
        return;
    else if (size == 1)
        set(list.front());
    else if (conType == WP_RANDOM)
        set(list[urand(0, size - 1)]);
    else if (conType == WP_CENTROID)
        set(std::accumulate(list.begin(), list.end(), WorldLocation(list[0].GetMapId(), 0, 0, 0, 0), [size](WorldLocation i, WorldPosition j) {i.x += j.getX() / size; i.y += j.getY() / size; i.z += j.getZ() / size; i.o += j.getO() / size; return i; }));
    else if (conType == WP_MEAN_CENTROID)
    {
        WorldPosition pos = WorldPosition(list, WP_CENTROID);
        set(pos.closestSq(list));
    }
}

float WorldPosition::distance(const WorldPosition& to) const
{
    if(mapId == to.GetMapId())
        return relPoint(to).size();

    //this -> mapTransfer | mapTransfer -> center
    return sTravelMgr.MapTransDistance(*this, to);
};

float WorldPosition::fDist(const WorldPosition& to) const
{
    if (mapId == to.GetMapId())
        return sqrt(sqDistance2d(to));

    //this -> mapTransfer | mapTransfer -> center
    return sTravelMgr.MapTransDistance(*this, to);
};

//When moving from this along list return last point that falls within range.
//Distance is move distance along path.
WorldPosition WorldPosition::lastInRange(const std::vector<WorldPosition>& list, const float minDist, const float maxDist) const
{
    WorldPosition rPoint;

    float startDist = 0.0f;

    //Enter the path at the closest point.
    for (auto& p : list)
    {
        float curDist = distance(p);
        if (startDist < curDist || p == list.front())
            startDist = curDist + 0.1f;
    }

    float totalDist = 0.0f;

    //Follow the path from the last nearest point
    //Return last point in range.
    for (auto& p : list)
    {
        float curDist = distance(p);

        if (totalDist > 0) //We have started the path. Keep counting.
            totalDist += p.distance(*std::prev(&p, 1));

        if (curDist == startDist) //Start the path here.
            totalDist = startDist;

        if (minDist > 0 && totalDist < minDist)
            continue;

        if (maxDist > 0 && totalDist > maxDist)
            continue; //We do not break here because the path may loop back and have a second startDist point.

        rPoint = p;
    }

    return rPoint;
};

//Todo: remove or adjust to above standard.
WorldPosition WorldPosition::firstOutRange(const std::vector<WorldPosition>& list, const float minDist, const float maxDist) const
{
    WorldPosition rPoint;

    for (auto& p : list)
    {
        if (minDist > 0 && distance(p) < minDist)
            return p;

        if (maxDist > 0 && distance(p) > maxDist)
            return p;

        rPoint = p;
    }

    return rPoint;
}

//Returns true if (on the x-y plane) the position is inside the three points.
bool WorldPosition::isInside(const WorldPosition* p1, const WorldPosition* p2, const WorldPosition* p3) const
{
    if (getMapId() != p1->GetMapId() != p2->GetMapId() != p3->GetMapId())
        return false;

    float d1, d2, d3;
    bool has_neg, has_pos;

    d1 = mSign(p1, p2);
    d2 = mSign(p2, p3);
    d3 = mSign(p3, p1);

    has_neg = (d1 < 0) || (d2 < 0) || (d3 < 0);
    has_pos = (d1 > 0) || (d2 > 0) || (d3 > 0);

    return !(has_neg && has_pos);
}

void WorldPosition::distancePartition(const std::vector<float>& distanceLimits, WorldPosition* to, std::vector<std::vector<WorldPosition*>>& partitions) const
{
    float dist = distance(*to);

    for (uint8 l = 0; l < distanceLimits.size(); l++)
        if (dist <= distanceLimits[l])
            partitions[l].push_back(to);
}

std::vector<std::vector<WorldPosition*>> WorldPosition::distancePartition(const std::vector<float>& distanceLimits, std::vector<WorldPosition*> points) const
{
    std::vector<std::vector<WorldPosition*>> partitions;

    for (auto lim : distanceLimits)
        partitions.push_back({});

    for (auto& point : points)
    {
        distancePartition(distanceLimits, point, partitions);
    }

    return partitions;
}

std::vector<WorldPosition*> WorldPosition::GetNextPoint(std::vector<WorldPosition*> points, uint32 amount) const {
    std::vector<WorldPosition*> retVec;

    if (points.size() < 2)
    {
        retVec.push_back(points[0]);
        return retVec;
    }

    retVec = points;

    std::vector<uint32> weights;

    std::transform(retVec.begin(), retVec.end(), std::back_inserter(weights), [this](WorldPosition* point) { return 200000 / (1 + this->distance(*point)); });

    //If any weight is 0 add 1 to all weights.
    for (auto& w : weights)
    {
        if (w > 0)
            continue;

        std::for_each(weights.begin(), weights.end(), [](uint32& d) { d += 1; });
        break;

    }

    std::mt19937 gen(time(0));

    WeightedShuffle(retVec.begin(), retVec.end(), weights.begin(), weights.end(), gen);

    return retVec;
}

std::vector<WorldPosition> WorldPosition::GetNextPoint(std::vector<WorldPosition> points, uint32 amount) const {
    std::vector<WorldPosition> retVec;

    if (points.size() < 2)
    {
        if (points.size() == 1)
            retVec.push_back(points[0]);
        return retVec;
    }

    retVec = points;


    std::vector<uint32> weights;

    //List of weights based on distance (Gausian curve that starts at 100 and lower to 1 at 1000 distance)
    //std::transform(retVec.begin(), retVec.end(), std::back_inserter(weights), [center](WorldPosition point) { return 1 + 1000 * exp(-1 * pow(point.distance(center) / 400.0, 2)); });

    //List of weights based on distance (Twice the distance = half the weight). Caps out at 200.0000 range.
    std::transform(retVec.begin(), retVec.end(), std::back_inserter(weights), [this](WorldPosition point) { return 200000 / (1 + this->distance(point)); });

    //If any weight is 0 add 1 to all weights.
    for (auto& w : weights)
    {
        if (w > 0)
            continue;

        std::for_each(weights.begin(), weights.end(), [](uint32& d) { d += 1; });
        break;

    }

    std::mt19937 gen(time(0));

    WeightedShuffle(retVec.begin(), retVec.end(), weights.begin(), weights.end(), gen);

    return retVec;
}

bool WorldPosition::IsInStaticLineOfSight(WorldPosition pos, float heightMod) const
{
    if (mapId != pos.mapId)
    {
        return false;
    }

    float srcX = x;
    float srcY = y;
    float srcZ = z + heightMod;
    float dstX = pos.x;
    float dstY = pos.y;
    float dstZ = pos.z + heightMod;

    return VMAP::VMapFactory::createOrGetVMapManager()->isInLineOfSight(mapId, srcX, srcY, srcZ, dstX, dstY, dstZ);
}

float WorldPosition::projectOnSegment(const WorldPosition& p1, const WorldPosition& p2) const
{
    if (p1.GetMapId() != p2.GetMapId() || p1.GetMapId() != getMapId())
        return 0.0f;

    float dx = p2.x - p1.x;
    float dy = p2.y - p1.y;
    float dz = p2.z - p1.z;

    float lenSq = dx * dx + dy * dy + dz * dz;
    if (lenSq == 0.0f)
        return 0.0f; // p1 and p2 are the same point

    return ((x - p1.x) * dx + (y - p1.y) * dy + (z - p1.z) * dz) / lenSq;
}

G3D::Vector3 WorldPosition::getVector3() const
{
    return G3D::Vector3(x, y, z);
}

std::string WorldPosition::print(uint8 precision, bool onlyXyz) const
{
    std::ostringstream out;

    if (!onlyXyz)
        out << mapId << ";";

    out << std::fixed << std::setprecision(precision);
    out << x;
    out << ';' << y;
    out << ';' << z;

    if (!onlyXyz)
        out << ';' << o;

    return out.str();
}

void WorldPosition::printWKT(const std::vector<WorldPosition>& points, std::ostringstream& out, const uint32 dim, const bool loop)
{
    switch (dim) {
    case 0:
        if(points.size() == 1)
            out << "\"POINT(";
        else
            out << "\"MULTIPOINT(";
        break;
    case 1:
        out << "\"LINESTRING(";
        break;
    case 2:
        out << "\"POLYGON((";
    }

    for (auto& p : points)
        out << p.getDisplayX() << " " << p.getDisplayY() << (!loop && &p == &points.back() ? "" : ",");

    if (loop)
        out << points.front().getDisplayX() << " " << points.front().getDisplayY();

    out << (dim == 2 ? "))\"," : ")\",");
}

WorldPosition WorldPosition::getDisplayLocation() const
{
    WorldPosition mapOffset = sTravelNodeMap.getMapOffset(getMapId());
    return offset(mapOffset);
};

AreaTableEntry const* WorldPosition::GetArea() const
{
    // getAreaFlag returns an area *flag*; GetById expects an area *id*. Handing
    // one to the other returns whatever area happens to carry that number as its
    // id - a position in the Barrens reported "Silverpine Forest". The warning
    // was already written into isEnemyHomeZoneFor below, which works around it,
    // but this function was left as it was and everything else went on using it.
    //
    // What it cost: TravelMgr::IsLocationLevelValid measures a travel point
    // against the level of the area it sits in, so quest turn-ins were being
    // judged by an unrelated zone's level and discarded.
    return AreaEntry::GetByAreaFlagAndMap(getAreaFlag(), getMapId());
}

bool WorldPosition::isEnemyHomeZoneFor(Team team) const
{
    // Deliberately not GetArea(): that passes an area *flag* to
    // AreaEntry::GetById(), which expects an area *id*, and returns unrelated
    // areas - a position in the Barrens reported "Silverpine Forest".
    AreaEntry const* area = AreaEntry::GetByAreaFlagAndMap(getAreaFlag(), getMapId());
    if (!area)
        return false;

    uint32 areaTeam = area->Team;
    if (areaTeam == AREATEAM_NONE && area->ZoneId)
        if (AreaEntry const* zone = AreaEntry::GetById(area->ZoneId))
            areaTeam = zone->Team;

    return (areaTeam == AREATEAM_ALLY  && team == HORDE)
        || (areaTeam == AREATEAM_HORDE && team == ALLIANCE);
}

std::once_flag WorldPosition::s_hostileTownOnceFlag;
std::unordered_map<WorldPosition::HostileTownCellKey, std::vector<WorldPosition::HostileTownGuard>, WorldPosition::HostileTownCellKeyHash> WorldPosition::s_hostileTownCells[2];
size_t WorldPosition::s_hostileTownGuards[2] = { 0, 0 };
std::atomic<bool> WorldPosition::s_hostileTownIndexBuilt{ false };
std::once_flag WorldPosition::s_pointDangerOnceFlag;
std::unordered_map<WorldPosition::PointDangerCellKey, std::vector<WorldPosition::PointDangerSpawn>, WorldPosition::PointDangerCellKeyHash> WorldPosition::s_pointDangerCells;

// One-pass build over the static spawn table (~88k rows): template + faction
// lookups only, no world objects, no DB, no map loads. Runs once via call_once
// on the first hostile-town query (creature data is loaded by then); bot AI
// runs on parallel map threads, so no double-checked locking — after the build
// the maps are immutable and queries never take a lock.
void WorldPosition::EnsureHostileTownIndex()
{
    std::call_once(s_hostileTownOnceFlag, []()
    {
        // Build into locals, then move in: readers only ever run after
        // call_once returns, so they see the full index or (before the first
        // build finishes) block inside call_once — never a half-built map.
        std::unordered_map<HostileTownCellKey, std::vector<HostileTownGuard>, HostileTownCellKeyHash> cells[2];
        size_t guards[2] = { 0, 0 };
        struct HostileTownBuildWorker
        {
            std::unordered_map<HostileTownCellKey, std::vector<HostileTownGuard>, HostileTownCellKeyHash>* cells;
            size_t* guards;
            bool operator()(CreatureDataPair const& dataPair)
            {
                uint32 entry = dataPair.second.creature_id[0];
                if (!entry)
                    return false;
                uint32 mapId = dataPair.second.position.mapId;
                // Open world only: battleground/dungeon sentries (e.g. AV map 30
                // bunkers) are objectives, not towns — indexing them would make
                // bots refuse to assault towers as "hostile towns".
                if (mapId != 0 && mapId != 1)
                    return false;
                CreatureInfo const* info = sObjectMgr.GetCreatureTemplate(entry);
                if (!info || !info->faction)
                    return false;
                // Civilians never guard: excludes vendors/quest NPCs whose name
                // happens to contain a guard word (e.g. Fanny Forgeguard 62463,
                // an Ironforge vendor). Note some "Guard"-labeled quest NPCs ARE
                // civilian-flagged (Guard Parker 464) — they don't aggro, out.
                if (info->civilian)
                    return false;
                // Guard identity: CREATURE_FLAG_EXTRA_GUARD bit (0x400,
                // Creature.h:62) OR a guard-title name match. The DB is
                // inconsistent: Splintertree 12903, Nijel's 8151, Guard Clarke
                // 934, all Braves/Grunts/Watchers/Elites/Cavalrymen carry 0x80000
                // (PVP) WITHOUT 0x400, yet kill bots. Titles cover EN + FR/DE/ES
                // client locales. Numeric literal: the cmangos shim only aliases
                // the INVISIBLE bit. strstr cost is build-time only.
                uint32 constexpr GUARD_EXTRA_FLAG = 0x00000400;
                bool isGuard = (info->flags_extra & GUARD_EXTRA_FLAG) != 0 ||
                    sPlayerbotAIConfig.IsExtraTownGuard(entry);
                if (!isGuard && info->name.c_str() != nullptr)
                {
                    const char* n = info->name.c_str();
                    isGuard = strstr(n, "Guard") != nullptr ||
                        strstr(n, "Sentinel") != nullptr || strstr(n, "Sentry") != nullptr ||
                        strstr(n, "Deathguard") != nullptr || strstr(n, "Brave") != nullptr ||
                        strstr(n, "Grunt") != nullptr || strstr(n, "Watcher") != nullptr ||
                        strstr(n, "Elite") != nullptr || strstr(n, "Cavalryman") != nullptr ||
                        strstr(n, "Mountaineer") != nullptr || strstr(n, "Gardien") != nullptr ||
                        strstr(n, "Schildwache") != nullptr || strstr(n, "Guardia") != nullptr;
                }
                if (!isGuard)
                    return false;
                // Faction routing (data-driven, core IsHostileTo: enemy/friend
                // lists first, then hostile mask). Player templates: 1 = Alliance,
                // 2 = Horde.
                FactionTemplateEntry const* ally = sObjectMgr.GetFactionTemplateEntry(1);
                FactionTemplateEntry const* horde = sObjectMgr.GetFactionTemplateEntry(2);
                FactionTemplateEntry const* guardFaction = info->faction ? sObjectMgr.GetFactionTemplateEntry(info->faction) : nullptr;
                if (!ally || !horde || !guardFaction)
                    return false;
                auto hostileTo = [](FactionTemplateEntry const* guard, FactionTemplateEntry const* player)
                {
                    return guard->IsHostileTo(*player);
                };
                // Neutral-town bruisers: guard-bit faction neutral to BOTH baseline
                // templates (Booty Bay 121, Gadgetzan 475, Ratchet 637, Everlook
                // 854 — all our 1 / hostile 8). They kill whoever fights in town
                // regardless of standing, so both teams avoid them unconditionally
                // (query skips the live check for these).
                bool neutralBruiser = !hostileTo(guardFaction, ally) && !hostileTo(guardFaction, horde);
                // Opposing-faction guard: hostile to T, NOT hostile to T's enemy
                // (keeps out monster-team mobs that hate everyone — no town).
                // Faction id stored for the query-time live check (bot hostile to
                // the guard faction via template, at-war or forced-rank).
                bool threatensAlly = hostileTo(guardFaction, ally) && !hostileTo(guardFaction, horde);
                bool threatensHorde = hostileTo(guardFaction, horde) && !hostileTo(guardFaction, ally);
                if (!neutralBruiser && !threatensAlly && !threatensHorde)
                    return false;
                // Query radius is 2D (sqDistance2d at IsValid). Store the exact
                // position so the query does the exact 2D distance check.
                HostileTownCellKey key{ mapId,
                    HostileTownCellCoord(dataPair.second.position.x),
                    HostileTownCellCoord(dataPair.second.position.y) };
                auto push = [&](uint32 teamIdx)
                {
                    cells[teamIdx][key].push_back(HostileTownGuard{ dataPair.second.position.x, dataPair.second.position.y, info->faction, neutralBruiser });
                    ++guards[teamIdx];
                };
                if (neutralBruiser)
                {
                    push(0);
                    push(1);
                }
                else
                {
                    if (threatensAlly)
                        push(0);
                    if (threatensHorde)
                        push(1);
                }
                return false;
            }
        };
        HostileTownBuildWorker worker{ cells, guards };
        sObjectMgr.DoCreatureData(worker);
        s_hostileTownCells[0] = std::move(cells[0]);
        s_hostileTownCells[1] = std::move(cells[1]);
        s_hostileTownGuards[0] = guards[0];
        s_hostileTownGuards[1] = guards[1];
        s_hostileTownIndexBuilt.store(true, std::memory_order_release);
    });
}

// One-pass build over the static spawn table (~88k rows): template + faction
// lookups only, no world objects, no DB, no map loads. Runs once via call_once
// on the first point-danger query (creature data is loaded by then); bot AI
// runs on parallel map threads, so no double-checked locking - after the build
// the map is immutable and queries never take a lock.
void WorldPosition::EnsurePointDangerIndex()
{
    std::call_once(s_pointDangerOnceFlag, []()
    {
        std::unordered_map<PointDangerCellKey, std::vector<PointDangerSpawn>, PointDangerCellKeyHash> cells;
        struct PointDangerBuildWorker
        {
            std::unordered_map<PointDangerCellKey, std::vector<PointDangerSpawn>, PointDangerCellKeyHash>* cells;
            bool operator()(CreatureDataPair const& dataPair)
            {
                uint32 entry = dataPair.second.creature_id[0];
                if (!entry)
                    return false;
                uint32 mapId = dataPair.second.position.mapId;
                if (mapId != 0 && mapId != 1)
                    return false;
                CreatureInfo const* info = sObjectMgr.GetCreatureTemplate(entry);
                if (!info || info->civilian)
                    return false;
                // Invisible triggers and no-target spawns never aggro.
                if (info->flags_extra & 0x00000080u /* CREATURE_FLAG_EXTRA_INVISIBLE */)
                    return false;
                if (info->flags_extra & 0x00020000u /* CREATURE_FLAG_EXTRA_NO_TARGET */)
                    return false;
                if (info->type == CREATURE_TYPE_CRITTER)
                    return false;
                FactionTemplateEntry const* spawnFaction = info->faction ? sObjectMgr.GetFactionTemplateEntry(info->faction) : nullptr;
                if (!spawnFaction)
                    return false;
                FactionTemplateEntry const* ally = sObjectMgr.GetFactionTemplateEntry(1);
                FactionTemplateEntry const* horde = sObjectMgr.GetFactionTemplateEntry(2);
                if (!ally || !horde)
                    return false;
                // Static hostility per side (same reaction the target selection
                // applies): a neutral-to-everyone spawn (wildlife on a neutral
                // template) counts for neither side and never bars a point.
                bool const toAlly = ally->IsHostileTo(*spawnFaction);
                bool const toHorde = horde->IsHostileTo(*spawnFaction);
                if (!toAlly && !toHorde)
                    return false;
                PointDangerCellKey key{ mapId,
                    PointDangerCellCoord(dataPair.second.position.x),
                    PointDangerCellCoord(dataPair.second.position.y) };
                (*cells)[key].push_back(PointDangerSpawn{ dataPair.second.position.x,
                    dataPair.second.position.y, dataPair.second.position.z, toAlly, toHorde, info->level_max,
                    info->rank > CREATURE_ELITE_NORMAL });
                return false;
            }
        };
        PointDangerBuildWorker worker{ &cells };
        sObjectMgr.DoCreatureData(worker);
        s_pointDangerCells = std::move(cells);
    });
}

uint32 WorldPosition::getHighestHostileLevelNear(float radius, Team botTeam, bool countElites) const
{
    // O(1)-ish lock-free cell lookup after the one-time build: the query cell
    // + neighbours within radius, exact 2D distance per spawn. Static template
    // reaction only (no reputation traffic, no map loads, no per-query
    // allocation): sub-10 pool bots have no meaningful standings, and the
    // caller only runs this gate for pool bots below level 10.
    if (botTeam != ALLIANCE && botTeam != HORDE)
        return 0;
    EnsurePointDangerIndex();
    bool const isHorde = botTeam == HORDE;
    int32 minCX = PointDangerCellCoord(x - radius);
    int32 maxCX = PointDangerCellCoord(x + radius);
    int32 minCY = PointDangerCellCoord(y - radius);
    int32 maxCY = PointDangerCellCoord(y + radius);
    float const radiusSq = radius * radius;
    uint32 highest = 0;
    for (int32 cx = minCX; cx <= maxCX; ++cx)
        for (int32 cy = minCY; cy <= maxCY; ++cy)
        {
            auto it = s_pointDangerCells.find(PointDangerCellKey{ mapId, cx, cy });
            if (it == s_pointDangerCells.end())
                continue;
            for (auto const& spawn : it->second)
            {
                if (!(isHorde ? spawn.hostileToHorde : spawn.hostileToAlliance))
                    continue;
                if (spawn.elite && !countElites)
                    continue;
                float dx = spawn.x - x;
                float dy = spawn.y - y;
                if (dx * dx + dy * dy > radiusSq)
                    continue;
                if (spawn.levelMax > highest)
                    highest = spawn.levelMax;
            }
        }
    return highest;
}

uint32 WorldPosition::getHighestHostileEliteLevelNear(float radius, Team botTeam) const
{
    // Same cell walk as getHighestHostileLevelNear, elite spawns only: one
    // extra bool per stored spawn, no second index, no per-query allocation.
    if (botTeam != ALLIANCE && botTeam != HORDE)
        return 0;
    EnsurePointDangerIndex();
    bool const isHorde = botTeam == HORDE;
    int32 minCX = PointDangerCellCoord(x - radius);
    int32 maxCX = PointDangerCellCoord(x + radius);
    int32 minCY = PointDangerCellCoord(y - radius);
    int32 maxCY = PointDangerCellCoord(y + radius);
    float const radiusSq = radius * radius;
    uint32 highest = 0;
    for (int32 cx = minCX; cx <= maxCX; ++cx)
        for (int32 cy = minCY; cy <= maxCY; ++cy)
        {
            auto it = s_pointDangerCells.find(PointDangerCellKey{ mapId, cx, cy });
            if (it == s_pointDangerCells.end())
                continue;
            for (auto const& spawn : it->second)
            {
                if (!spawn.elite)
                    continue;
                if (!(isHorde ? spawn.hostileToHorde : spawn.hostileToAlliance))
                    continue;
                float dx = spawn.x - x;
                float dy = spawn.y - y;
                if (dx * dx + dy * dy > radiusSq)
                    continue;
                if (spawn.levelMax > highest)
                    highest = spawn.levelMax;
            }
        }
    return highest;
}

bool WorldPosition::EliteCampBars(float radius, Team botTeam, uint32 botLevel, uint32* hiddenLevel) const
{
    if (hiddenLevel)
        *hiddenLevel = 0;
    if (botTeam != ALLIANCE && botTeam != HORDE)
        return false;
    EnsurePointDangerIndex();
    bool const isHorde = botTeam == HORDE;
    int32 const minCX = PointDangerCellCoord(x - radius);
    int32 const maxCX = PointDangerCellCoord(x + radius);
    int32 const minCY = PointDangerCellCoord(y - radius);
    int32 const maxCY = PointDangerCellCoord(y + radius);
    float const radiusSq = radius * radius;
    bool const everyLevel = ai::EliteAvoidEarlyOn();
    ai::EliteCampRays rays;
    for (int32 cx = minCX; cx <= maxCX; ++cx)
        for (int32 cy = minCY; cy <= maxCY; ++cy)
        {
            auto it = s_pointDangerCells.find(PointDangerCellKey{ mapId, cx, cy });
            if (it == s_pointDangerCells.end())
                continue;
            for (auto const& spawn : it->second)
            {
                if (!spawn.elite || !(isHorde ? spawn.hostileToHorde : spawn.hostileToAlliance))
                    continue;
                float const dx = spawn.x - x;
                float const dy = spawn.y - y;
                if (dx * dx + dy * dy > radiusSq)
                    continue;
                if (!ai::EliteCampDangerous(true, (int)spawn.levelMax, botLevel, everyLevel))
                    continue;
                // The VMap manager itself, not Map: the travel search runs off the map thread. An unloaded tile reads
                // clear (barred), so the answer must not be kept.
                if (rays.Bars(spawn.levelMax, [&]
                    {
                        return VMAP::VMapFactory::createOrGetVMapManager()->isInLineOfSight(mapId, spawn.x, spawn.y,
                            spawn.z + ai::ELITE_CAMP_RAY_FROM_Z, x, y, z + ai::ELITE_CAMP_RAY_TO_Z);
                    }))
                    return true;
            }
        }
    if (hiddenLevel)
        *hiddenLevel = rays.HiddenLevel();
    return false;
}
// Diagnostics only: 0 until the one-time build completes (callers must check
// IsHostileTownIndexBuilt() first). After the build the maps are immutable, so
// size reads need no lock.
size_t WorldPosition::GetHostileTownIndexCells()
{
    if (!s_hostileTownIndexBuilt.load(std::memory_order_acquire))
        return 0;
    return s_hostileTownCells[0].size() + s_hostileTownCells[1].size();
}

size_t WorldPosition::GetHostileTownIndexGuards()
{
    if (!s_hostileTownIndexBuilt.load(std::memory_order_acquire))
        return 0;
    return s_hostileTownGuards[0] + s_hostileTownGuards[1];
}

bool WorldPosition::IsNearGuardPostAgainst(Team team, float radius) const
{
    if ((team != ALLIANCE && team != HORDE) || radius <= 0.0f)
        return false;
    EnsureHostileTownIndex();
    auto const& cells = s_hostileTownCells[HostileTownTeamIndex(team)];
    int32 const maxCX = HostileTownCellCoord(x + radius);
    int32 const maxCY = HostileTownCellCoord(y + radius);
    for (int32 cx = HostileTownCellCoord(x - radius); cx <= maxCX; ++cx)
        for (int32 cy = HostileTownCellCoord(y - radius); cy <= maxCY; ++cy)
        {
            auto const it = cells.find(HostileTownCellKey{ mapId, cx, cy });
            if (it == cells.end())
                continue;
            for (HostileTownGuard const& guard : it->second)
                if (!guard.neutralBruiser &&
                    (guard.x - x) * (guard.x - x) + (guard.y - y) * (guard.y - y) <= radius * radius)
                    return true;
        }
    return false;
}

bool WorldPosition::IsNearNeutralGuardPost(float radius) const
{
    if (radius <= 0.0f)
        return false;
    EnsureHostileTownIndex();
    auto const& cells = s_hostileTownCells[HostileTownTeamIndex(ALLIANCE)]; // neutral guards are in both sides' lists
    int32 const maxCX = HostileTownCellCoord(x + radius);
    int32 const maxCY = HostileTownCellCoord(y + radius);
    for (int32 cx = HostileTownCellCoord(x - radius); cx <= maxCX; ++cx)
        for (int32 cy = HostileTownCellCoord(y - radius); cy <= maxCY; ++cy)
        {
            auto const it = cells.find(HostileTownCellKey{ mapId, cx, cy });
            if (it == cells.end())
                continue;
            for (HostileTownGuard const& guard : it->second)
                if (guard.neutralBruiser &&
                    (guard.x - x) * (guard.x - x) + (guard.y - y) * (guard.y - y) <= radius * radius)
                    return true;
        }
    return false;
}

bool WorldPosition::isGuardedHostileTownFor(Player const* bot, float radius, bool neutralTowns, bool neutralByStanding) const
{
    // O(1)-ish lock-free cell lookup after the one-time build: the query cell
    // + neighbours within radius, exact 2D distance per guard, then the live
    // hostility check below. No level gate: same-level enemy towns (Lakeshire
    // 55s, Splintertree 40s) kill too. No spawn-table walk, no DB, no map
    // loads, no per-query allocation.
    if (!bot)
        return false;
    Team team = bot->GetTeam();
    if (team != ALLIANCE && team != HORDE)
        return false;
    EnsureHostileTownIndex();
    uint32 teamIdx = HostileTownTeamIndex(team);
    int32 minCX = HostileTownCellCoord(x - radius);
    int32 maxCX = HostileTownCellCoord(x + radius);
    int32 minCY = HostileTownCellCoord(y - radius);
    int32 maxCY = HostileTownCellCoord(y + radius);
    float const radiusSq = radius * radius;
    FactionTemplateEntry const* botFaction = bot->GetFactionTemplateEntry();
    auto const& cells = s_hostileTownCells[teamIdx];
    for (int32 cx = minCX; cx <= maxCX; ++cx)
        for (int32 cy = minCY; cy <= maxCY; ++cy)
        {
            auto it = cells.find(HostileTownCellKey{ mapId, cx, cy });
            if (it == cells.end())
                continue;
            for (auto const& guard : it->second)
            {
                float dx = guard.x - x;
                float dy = guard.y - y;
                if (dx * dx + dy * dy > radiusSq)
                    continue;
                // Neutral-town bruisers (Booty Bay/Gadgetzan/Ratchet/Everlook)
                // kill whoever fights in town regardless of standing: always
                // guarded inside the radius, unless the caller asks by standing.
                if (guard.neutralBruiser)
                {
                    // By standing (neutralByStanding, or H-2, AiPlayerbot.BruiserByReputation, for every caller):
                    // bruisers only count against a bot that is Hostile or
                    // worse with the town's faction (Facts: templates 121/475/637/854 are factions 21/369/470/577,
                    // our 1 hostile 8, neutral to both player templates: a bot at Neutral or better is welcome).
                    if (TortoiseBots::TravelHostileTown::NeutralGuardCloses(neutralTowns,
                        neutralByStanding || TortoiseBots::TravelHostileTown::BruiserByReputation(), [&]
                        {
                            FactionTemplateEntry const* bruiserFaction = sObjectMgr.GetFactionTemplateEntry(guard.factionTemplate);
                            FactionEntry const* townFaction = bruiserFaction ? sObjectMgr.GetFactionEntry(bruiserFaction->faction) : nullptr;
                            return TortoiseBots::TravelHostileTown::GuardFactionRefuses(townFaction != nullptr,
                                [&] { return bot->GetReputationMgr().IsAtWar(townFaction); },
                                [&] { return bot->GetReputationMgr().GetRank(townFaction); }, REP_HOSTILE);
                        }))
                        return true;
                    continue;
                }
                // Live check per the rule: hostile to the bot only if the bot is
                // hostile to the guard's faction. Static template reaction first
                // (covers the indexed opposing-faction case with zero reputation
                // traffic), then the bot's live standing: forced-rank override,
                // else at-war state — the same two calls the core's GetReactionTo
                // consults before the mask math.
                FactionTemplateEntry const* guardFaction = sObjectMgr.GetFactionTemplateEntry(guard.factionTemplate);
                if (!guardFaction || !botFaction)
                    continue;
                if (!botFaction->IsHostileTo(*guardFaction))
                    continue;
                if (bot->GetReputationMgr().GetForcedRankIfAny(guardFaction) != nullptr)
                    return true;
                if (FactionEntry const* factionEntry = sObjectMgr.GetFactionEntry(guardFaction->faction))
                    if (bot->GetReputationMgr().IsAtWar(factionEntry))
                        return true;
                return true;
            }
        }
    return false;
}

std::string WorldPosition::getAreaName(const bool fullName, const bool zoneName) const
{
    if (!isOverworld())
    {
        MapEntry const* map = sMapStore.LookupEntry(getMapId());
        if (map)
            return std::string(map->name ? map->name : "");
    }

    AreaTableEntry const* area = GetArea();

    if (!area)
        return "";

    std::string areaName = area->Name ? area->Name : "";

    if (fullName)
    {
        uint16 zoneId = area->ZoneId;

        while (zoneId > 0)
        {
            AreaTableEntry const* parentArea = GetAreaEntryByAreaID(zoneId);

            if (!parentArea)
                break;

            std::string subAreaName = parentArea->Name ? parentArea->Name : "";

            if (zoneName)
                areaName = subAreaName;
            else
                areaName = subAreaName + " " + areaName;

            zoneId = parentArea->ZoneId;
        }
    }

    return areaName;
}

int32 WorldPosition::getAreaLevel() const
{
    if (mapId == 609)
        return 1;

    if(GetArea())
        return sTravelMgr.GetAreaLevel(GetArea()->Id);

    return 0;
}

bool WorldPosition::HasAreaFlag(const AreaFlags flag) const
{
    AreaTableEntry const* areaEntry = GetArea();
    if (areaEntry)
    {
        if (areaEntry->ZoneId)
            areaEntry = GetAreaEntryByAreaID(areaEntry->ZoneId);

        if (areaEntry && areaEntry->Flags & flag)
            return true;
    }

    return false;
}

bool WorldPosition::HasFaction(const Team team) const
{
    AreaTableEntry const* areaEntry = GetArea();
    if (areaEntry)
    {
        if (areaEntry->Team == 2 && team == ALLIANCE)
            return true;
        if (areaEntry->Team == 4 && team == HORDE)
            return true;
        if (areaEntry->Team == 6)
            return true;
    }
    return false;
}

std::set<GenericTransport*> WorldPosition::getTransports(uint32 entry)
{
    std::set<GenericTransport*> transports;
    HashMapHolder<Transport>::ReadGuard guard(HashMapHolder<Transport>::GetLock());
    for (auto const& transportEntry : HashMapHolder<Transport>::GetContainer()) // Boats & zeppelins.
    {
        GenericTransport* transport = transportEntry.second;
        if (transport && transport->GetMapId() == getMapId() && (!entry || transport->GetEntry() == entry))
            transports.insert(transport);
    }

    if (transports.empty() || !entry) //Elevators&rams
    {
        // gopair->first is a bare spawn id, not an ObjectGuid. Handing it over
        // straight compiled - ObjectGuid has a converting constructor from uint64 -
        // but produced a guid whose high bits are 0 instead of HIGHGUID_GAMEOBJECT,
        // so GetGameObject could never match it and this branch always came back
        // empty. Built properly it needs the entry too, which is gopair->second.id.
        for (auto gopair : getGameObjectsNear(0.0f, entry))
            if (GameObject* go = getMap(getFirstInstanceId())->GetGameObject(
                    ObjectGuid(HIGHGUID_GAMEOBJECT, gopair->second.id, gopair->first)))
                if (GenericTransport* transport = dynamic_cast<GenericTransport*>(go))
                    transports.insert(transport);
    }

    return transports;
}

void WorldPosition::CalculatePassengerPosition(GenericTransport* transport)
{
    transport->CalculatePassengerPosition(x, y, z, &o);
}

void WorldPosition::CalculatePassengerOffset(GenericTransport* transport)
{
    transport->CalculatePassengerOffset(x, y, z, &o);
}

bool WorldPosition::isOnTransport(GenericTransport* transport)
{
    if (!transport)
        return false;

    WorldPosition trans(transport);

    if (distance(trans) > 40.0f)
        return false;

    WorldPosition below(*this);

    below.setZ(below.getZ() - 5.0f);

    bool result0 = VMAP::VMapFactory::createOrGetVMapManager()->getObjectHitPos(mapId, x, y, z + 0.5f, below.getX(), below.getY(), below.getZ(), below.x, below.y, below.z, 0.0f);

    if (result0)
        return false;

    return GetHitPosition(below);
}

float WorldPosition::GetTransporFloorOffset(uint32 entry)
{
    auto data = sGOStorage.LookupEntry<GameObjectInfo>(entry);
    switch (data->displayId)
    {
        case 3831: //Subway
            return -10.0f;
        case 807: //Vator
            return -1.25f;
        case 455: //Undervator
            return -0.46f;
        case 3015: //Boat
            return 6.0f;
        case 3031: //Zepelin
            return -17.0f;
        case 7087: //Moonspray
            return 4.88f;
        default:
            return 0.0f;
    }

    return 0.0f;
}

bool WorldPosition::SetOnTransport(GenericTransport* transport, int32 startHeight, int32 endHeight)
{
    if (!transport)
        return false;

    WorldPosition transPos(transport);

    transPos.SetTranpotHeightToFloor(transport->GetEntry());

    if (sqDistance2d(transPos) > 1600)
        return false;

    WorldPosition start(*this), below(*this);

    start.setZ(transPos.getZ() + startHeight);
    below.setZ(transPos.getZ() + endHeight);

    bool result = VMAP::VMapFactory::createOrGetVMapManager()->getObjectHitPos(mapId, x, y, z, below.getX(), below.getY(), below.getZ(), below.x, below.y, below.z, 0.0f);

    if (result)
        return false;

    bool gotHit = start.GetHitPosition(below);

    if (gotHit)
        set(below);

    return gotHit;
}

WorldPosition WorldPosition::RandomPointOnTrans(GenericTransport* transport, uint32 radius)
{
    std::vector<WorldPosition> path;
    return RandomPointOnTrans(transport, radius, nullptr, path);
}

WorldPosition WorldPosition::RandomPointOnTrans(GenericTransport* transport, uint32 radius, Player* botForPath, std::vector<WorldPosition>& path)
{
    GenericTransport* oldTrans = botForPath ? botForPath->GetTransport() : nullptr;

    if (!transport)
        return WorldPosition();

    WorldPosition transPos(transport);
    transPos.SetTranpotHeightToFloor(transport->GetEntry());
    WorldPosition bestPos;
    std::vector<WorldPosition> bestPath;

    bool wantThisPoint = false;

    uint32 tries = 0;

    for (uint32 i = 0; i < 100; i++)
    {
        WorldPosition pos = transPos + WorldPosition(0, irand(-radius, radius), irand(-radius, radius));

        pos.SetOnTransport(transport, 1, -1);

        tries++;

        if (pos.getZ() < transPos.getZ() - 1.0f)
            continue;

        if (pos.getZ() > transPos.getZ() + 1.0f)
            continue;

        pos += WorldPosition(0, 0, 0, 0.1f);

        if (!pos.isOnTransport(transport))
            continue;

        bestPos = pos;

        if (botForPath)
        {
            botForPath->SetTransport(transport);

            std::vector<WorldPosition> posPath = pos.getPathStepFrom(WorldPosition(botForPath), botForPath, false);

            if (posPath.empty())
                continue;

            WorldPosition wantedEnd = pos;
            wantedEnd.CalculatePassengerOffset(transport);

            if (wantedEnd.sqDistance(posPath.back()) > 5.0f)
                continue;

            bestPath = posPath;
        }

        if (bestPath.size() > 2)
            break;
    }

    if (botForPath)
        botForPath->SetTransport(oldTrans);

    path = bestPath;

    return bestPos;
}

std::vector<GridPair> WorldPosition::getGridPairs(const WorldPosition& secondPos) const
{
    std::vector<GridPair> retVec;

    int lx = std::min(getGridPair().x_coord, secondPos.getGridPair().x_coord);
    int ly = std::min(getGridPair().y_coord, secondPos.getGridPair().y_coord);
    int ux = std::max(getGridPair().x_coord, secondPos.getGridPair().x_coord);
    int uy = std::max(getGridPair().y_coord, secondPos.getGridPair().y_coord);
    int border = 1;

    lx = std::min(std::max(border, lx), MAX_NUMBER_OF_GRIDS - border);
    ly = std::min(std::max(border, ly), MAX_NUMBER_OF_GRIDS - border);
    ux = std::min(std::max(border, ux), MAX_NUMBER_OF_GRIDS - border);
    uy = std::min(std::max(border, uy), MAX_NUMBER_OF_GRIDS - border);

    for (int x = lx - border; x <= ux + border; x++)
    {
        for (int y = ly - border; y <= uy + border; y++)
        {
            retVec.push_back(GridPair(x, y));
        }
    }

    return retVec;
}

std::vector<WorldPosition> WorldPosition::fromGridPair(const GridPair& gridPair, uint32 mapId)
{
    std::vector<WorldPosition> retVec;
    GridPair g;

    for (uint32 d = 0; d < 4; d++)
    {
        g = gridPair;

        if (d == 1 || d == 2)
            g >> 1;
        if (d == 2 || d == 3)
            g += 1;

        retVec.push_back(WorldPosition(mapId, g));
    }

    return retVec;
}

std::vector<WorldPosition> WorldPosition::fromCellPair(const CellPair& cellPair) const
{
    std::vector<WorldPosition> retVec;
    CellPair p;

    for (uint32 d = 0; d < 4; d++)
    {
        p = cellPair;

        if (d == 1 || d == 2)
            p >> 1;
        if (d == 2 || d == 3)
            p += 1;

        retVec.push_back(WorldPosition(getMapId(), p));
    }
    return retVec;
}

std::vector<WorldPosition> WorldPosition::gridFromCellPair(const CellPair& cellPair) const
{
    Cell c(cellPair);

    return fromGridPair(GridPair(c.GridX(), c.GridY()), getMapId());
}

std::vector<std::pair<int,int>> WorldPosition::getmGridPairs(const WorldPosition& secondPos) const
{
    std::vector<mGridPair> retVec;

    int lx = std::min(getmGridPair().first, secondPos.getmGridPair().first);
    int ly = std::min(getmGridPair().second, secondPos.getmGridPair().second);
    int ux = std::max(getmGridPair().first, secondPos.getmGridPair().first);
    int uy = std::max(getmGridPair().second, secondPos.getmGridPair().second);
    int border = 1;

    lx = std::min(std::max(border, lx), MAX_NUMBER_OF_GRIDS - border);
    ly = std::min(std::max(border, ly), MAX_NUMBER_OF_GRIDS - border);
    ux = std::min(std::max(border, ux), MAX_NUMBER_OF_GRIDS - border);
    uy = std::min(std::max(border, uy), MAX_NUMBER_OF_GRIDS - border);

    for (int x = lx - border; x <= ux + border; x++)
    {
        for (int y = ly - border; y <= uy + border; y++)
        {
            retVec.push_back(std::make_pair(x, y));
        }
    }

    return retVec;
}

std::vector<WorldPosition> WorldPosition::frommGridPair(const mGridPair& gridPair, uint32 mapId)
{
    std::vector<WorldPosition> retVec;
    mGridPair g;

    for (uint32 d = 0; d < 4; d++)
    {
        g = gridPair;

        if (d == 1 || d == 2)
            g.second++;
        if (d == 2 || d == 3)
            g.first++;

        retVec.push_back(WorldPosition(mapId, g));
    }

    return retVec;
}

bool WorldPosition::isVmapLoaded(uint32 /*mapId*/, int /*x*/, int /*y*/)
{
    // Penqle has no IsTileLoaded equivalent; assume true.
    return true;
}

bool WorldPosition::isMmapLoaded(uint32 mapId, uint32 instanceId, int x, int y)
{
    (void)instanceId; // Penqle owns one navmesh per map; tiles are not per-instance.
    MMAP::MMapManager* mmap = MMAP::MMapFactory::createOrGetMMapManager();
    dtNavMesh const* navMesh = mmap ? mmap->GetNavMesh(mapId) : nullptr;
    if (!navMesh)
        return false;

    // Per-tile probe (same as core PathInfo::HaveTiles): Detour swaps world
    // (x, y) into tile (y, x); pull into the tile interior by a quarter grid
    // so calcTileLoc does not floor a boundary corner into a neighbour.
    WorldPosition corner(mapId, mGridPair(x, y));
    float point[VERTEX_SIZE] = { corner.getY() - SIZE_OF_GRIDS / 4, corner.getZ(), corner.getX() - SIZE_OF_GRIDS / 4 };
    int tx = 0, ty = 0;
    if (ai::MmapLoadedTileCheck() == 0)
    {
        // The old check: false everywhere on maps 0 and 1 (TravelGraphGenPolicy.h).
        navMesh->calcTileLoc(point, &tx, &ty);
        if (!ai::TravelGenTileCoordsMatch(tx, ty, x, y))
            return false;
        return navMesh->getTileAt(tx, ty, 0) != nullptr;
    }
    // Detour counts tiles from the navmesh origin, not from the grid, so the tile under the pulled-in
    // corner is the one to look for, as core PathFinder::HaveTile does.
    dtNavMeshParams const* params = navMesh->getParams();
    ai::TravelGenDetourTileOf(point[2], point[0], params->orig[0], params->orig[2], params->tileWidth, tx, ty);
    return navMesh->getTileAt(tx, ty, 0) != nullptr;
}

namespace ai
{
    int MmapLoadedTileCheck()
    {
        // AiPlayerbot.MmapLoadedTileCheck (default 0 = the old check). Read once, like
        // TravelLinkFloor, not as a PlayerbotAIConfig member.
        static int const mode = []()
        {
            std::string value;
            for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries("MmapLoadedTileCheck"))
                if (entry.first == "AiPlayerbot.MmapLoadedTileCheck")
                    value = entry.second;
            if (value.empty())
                value = sConfig.GetStringDefault("AiPlayerbot.MmapLoadedTileCheck", "0");
            int const read = value.empty() ? 0 : std::atoi(value.c_str());
            sLog.outString("TRAVELMMAP AiPlayerbot.MmapLoadedTileCheck = %d (%s)", read,
                read ? "tile lookup alone" : "old check, false on maps 0 and 1");
            return read;
        }();
        return mode;
    }

    bool MmapLoadedAt(WorldPosition const& pos, uint32 instanceId, MmapGateSite site)
    {
        bool const loaded = pos.isMmapLoaded(instanceId);
        if (loaded && pos.getMapId() <= 1)
        {
            static char const* const names[] = { "jump landing", "teleport ack floor", "wander on empty pick",
                "destination on mesh", "rescue landing", "step toward target", "mesa lift", "mesa lift ride",
                "move walk point", "run lead facts", "walk test settle", "walk test hop", "loadMapAndVMap" };
            static_assert(sizeof(names) / sizeof(names[0]) == static_cast<size_t>(MmapGateSite::Count), "one name per site");
            static std::atomic<bool> seen[static_cast<size_t>(MmapGateSite::Count)] = {};
            size_t const i = static_cast<size_t>(site);
            if (!seen[i].load(std::memory_order_relaxed) && !seen[i].exchange(true))
                sLog.outString("TRAVELMMAP gate first open site=[%s] map %u at (%.1f %.1f %.1f), MmapLoadedTileCheck=%d",
                    names[i], pos.getMapId(), pos.getX(), pos.getY(), pos.getZ(), MmapLoadedTileCheck());
        }
        return loaded;
    }
}

namespace
{
    // S-d (InstanceWorldReads.h): AiPlayerbot.WposCopyOneCount (default 0). Read once.
    bool WposCopyOneCountOn()
    {
        static bool const on = []()
        {
            std::string value;
            for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries("WposCopyOneCount"))
                if (entry.first == "AiPlayerbot.WposCopyOneCount")
                    value = entry.second;
            if (value.empty())
                value = sConfig.GetStringDefault("AiPlayerbot.WposCopyOneCount", "0");
            bool const read = !value.empty() && std::atoi(value.c_str()) != 0;
            sLog.outString("TortoiseBots: run switch AiPlayerbot.WposCopyOneCount = %d", read ? 1 : 0);
            return read;
        }();
        return on;
    }

    // Every getMap() comes through loadMapAndVMap, the inline header reads too. A read of an instanced map that is
    // served by copy #1 while another copy of the map exists is one that may read the wrong copy: counted, the
    // total logged at 1, 2, 4, 8 ... and each of the first 32 distinct callers (return address; WOW Desktop's PDB
    // names it) logged once. A caller that passes its own bot's instance, and that bot is in copy #1, is counted
    // too: the T4 note's source list tells those apart.
    void NoteWposCopyOne(uint32 mapId, uint32 instanceId, void const* caller)
    {
        if (!instanceId)
            return;
        MapEntry const* const entry = sMapStorage.LookupEntry<MapEntry>(mapId);
        if (!entry || !entry->Instanceable())
            return;
        uint32 first = 0;
        bool other = false;
        for (auto& map : sMapMgr.Maps())
        {
            if (map.second->GetId() != mapId)
                continue;
            if (!first)
                first = map.second->GetInstanceId();
            else
            {
                other = true;
                break;
            }
        }
        if (instanceId != first || !other)
            return;

        static std::atomic<uint64> count{ 0 };
        uint64 const n = ++count;
        if ((n & (n - 1)) == 0)
            sLog.outString("TortoiseBots: wpos dyn without instance: %llu reads of copy #1 while another copy exists "
                "(map %u, last caller %p)", static_cast<unsigned long long>(n), mapId, caller);

        static std::atomic<bool> full{ false };
        if (full.load(std::memory_order_relaxed))
            return;
        static std::mutex lock;
        static void const* seen[32] = {};
        static uint32 seenCount = 0;
        std::lock_guard<std::mutex> guard(lock);
        for (uint32 i = 0; i < seenCount; ++i)
            if (seen[i] == caller)
                return;
        if (seenCount >= 32)
        {
            full.store(true, std::memory_order_relaxed);
            return;
        }
        seen[seenCount++] = caller;
        sLog.outString("TortoiseBots: wpos dyn without instance: new caller %p (map %u, %u of 32)", caller, mapId,
            seenCount);
    }
}

// Not inlined while WposCopyOneCount exists: its _ReturnAddress must name the reading call site, not that site's
// caller (review of 5204faf18).
#ifdef _MSC_VER
__declspec(noinline)
#else
__attribute__((noinline))
#endif
bool WorldPosition::loadMapAndVMap(uint32 mapId, uint32 instanceId, int x, int y)
{
    if (WposCopyOneCountOn())
#ifdef _MSC_VER
        NoteWposCopyOne(mapId, instanceId, _ReturnAddress());
#else
        NoteWposCopyOne(mapId, instanceId, __builtin_return_address(0));
#endif
    // Static: every getMap() comes through here, and building the string on each call was a
    // heap allocation on one of the module's hottest paths.
    T4_STATIC_INIT("static WorldPosition.cpp:1487");
    static std::string const logName = "load_map_grid.csv";

    bool hasMmap = false;
    if (mapId == 0 || mapId == 1)
        // The grid's centre: its getmGridPair() is (x, y).
        hasMmap = ai::MmapLoadedAt(WorldPosition(mapId, (32 - x - 0.5f) * SIZE_OF_GRIDS, (32 - y - 0.5f) * SIZE_OF_GRIDS, 0.0f), 0,
            ai::MmapGateSite::LoadMapAndVMap);
    else
        hasMmap = isMmapLoaded(mapId, instanceId, x, y);

    if (hasMmap)
        return true;

    if (sTravelMgr.IsBadMmap(mapId, x, y))
        return false;

    // T5-W W2b: a world turn does not load a navmesh tile: MMapManager::loadMap adds it to the map's dtNavMesh while
    // the other runners' path queries read it. In a world phase (ParallelWorldTurns 2) the turn asks for its bot's
    // next turn in the serial rest and goes on without the tile (its path this turn may fail or come up short; the
    // serial turn loads it); observe-only (1) counts the ask and loads it here as before.
    // One ask per turn (getMap() reaches here many times a turn): tileAsks= counts turns, and a deferred turn skips
    // every later load without asking again.
    if (TortoiseBots::T4::PhaseBot().tier &&
        (TortoiseBots::T4::InParallelBotPhase() || TortoiseBots::T4::ObservingPhase()))
    {
        std::uint8_t& tileState = TortoiseBots::T5::TurnTileState();
        if (tileState == 2)
            return false;
        if (tileState == 0)
        {
            TortoiseBots::T5::TileAsks().fetch_add(1, std::memory_order_relaxed);
            tileState = 1;
            if (TortoiseBots::T4::DeferToSerialTurn(TortoiseBots::T4::PhaseBot().guidLow, "navmesh tile load"))
            {
                tileState = 2;
                return false;
            }
        }
    }

    bool isLoaded = false;

    if (ai::MmapLoadedTileCheck() == 1)
    {
        // Upstream 2931180c7, behind the same switch as the tile check it depends on. The load
        // takes the grid transposed (TravelGenMmapLoadPair); the old call loaded the mirror tile
        // and never the one asked for. A grid whose tile is not on disk is remembered: loadMap is
        // also false for a tile already loaded, hence the GetNavMesh and loaded-check guard.
        if (!ai::TravelGenGridInBounds(x, y, MAX_NUMBER_OF_GRIDS))
            return false;
        MMAP::MMapManager* const mmap = MMAP::MMapFactory::createOrGetMMapManager();
        std::pair<int, int> const load = ai::TravelGenMmapLoadPair(x, y);
        isLoaded = mmap && mmap->loadMap(mapId, load.first, load.second);
        if (!isLoaded && mmap && mmap->GetNavMesh(mapId) &&
            !((mapId == 0 || mapId == 1)
                ? ai::MmapLoadedAt(WorldPosition(mapId, (32 - x - 0.5f) * SIZE_OF_GRIDS, (32 - y - 0.5f) * SIZE_OF_GRIDS, 0.0f), 0,
                    ai::MmapGateSite::LoadMapAndVMap)
                : isMmapLoaded(mapId, instanceId, x, y)))
            sTravelMgr.AddBadMmap(mapId, x, y);
    }
    else
    {
        // Penqle owns one navmesh per map; instances do not need a separate load.
        isLoaded = MMAP::MMapFactory::createOrGetMMapManager()->loadMap(mapId, x, y);

        //if (!isLoaded)
        //    sTravelMgr.AddBadMmap(mapId, x, y);
    }

    //if (!hasVmap)
    //{
    //    loadVMap(mapId, x, y);
    //}

    if (sPlayerbotAIConfig.hasLog(logName))
    {
        std::ostringstream out;
        out << sPlayerbotAIConfig.GetTimestampStr();
        out << "+00,\"mmap\", " << x << "," << y << "," << (sTravelMgr.IsBadMmap(mapId, x, y) ? "0" : "1") << ",";
        printWKT(frommGridPair(mGridPair(x, y), mapId), out, 1, true);
        sPlayerbotAIConfig.log(logName, out.str().c_str());
    }

    return isLoaded;
}

void WorldPosition::loadMapAndVMaps(const WorldPosition& secondPos, uint32 instanceId) const
{
    for (auto& grid : getmGridPairs(secondPos))
    {
        loadMapAndVMap(getMapId(), instanceId, grid.first, grid.second);
    }
}

void WorldPosition::unloadMapAndVMaps(uint32 mapId)
{
    //TerrainInfoAccess* terrain = reinterpret_cast<TerrainInfoAccess*>(const_cast<TerrainInfo*>(sTerrainMgr.LoadTerrain(mapId)));
    //terrain->UnLoadUnused();
}

bool WorldPosition::loadVMap(uint32 mapId, int x, int y)
{
    if (isVmapLoaded(mapId, x, y))
        return true;

    return VMAP::VMapFactory::createOrGetVMapManager()->loadMap(sWorld.GetDataPath().c_str(), mapId, x, y);
}

std::vector<WorldPosition> WorldPosition::fromPointsArray(const std::vector<G3D::Vector3>& path) const
{
    std::vector<WorldPosition> retVec;
    for (auto p : path)
        retVec.push_back(WorldPosition(getMapId(), p.x, p.y, p.z, getO()));

    return retVec;
}

std::vector<G3D::Vector3> WorldPosition::toPointsArray(const std::vector<WorldPosition>& path) const
{
    std::vector<G3D::Vector3> retVec;
    for (auto p : path)
        retVec.push_back(p.getVector3());

    return retVec;
}

bool WorldPosition::IsSwimLine(const std::vector<WorldPosition>& path, const Unit* bot)
{
    return SwimPathFits(path, bot);
}

std::string WorldPosition::SwimLineWhy(const std::vector<WorldPosition>& path, const Unit* bot)
{
    if (!bot || bot->GetTransport() || path.size() < 2)
        return "no line";
    Map* const map = bot->FindMap();
    TerrainInfo const* const terrain = map ? map->GetTerrain() : nullptr;
    if (!terrain)
        return "no terrain";
    auto const liquidAt = [terrain](float x, float y, float z, uint32 request, uint32& typeFlags)
    {
        GridMapLiquidData data{};
        uint32 const status = static_cast<uint32>(terrain->getLiquidStatus(x, y, z, static_cast<uint8>(request), &data));
        typeFlags = status != LIQUID_MAP_NO_WATER ? data.type_flags : 0;
        return status;
    };
    for (size_t i = 1; i < path.size(); ++i)
    {
        WorldPosition const& a = path[i - 1];
        WorldPosition const& b = path[i];
        if (a.GetMapId() != map->GetId() || b.GetMapId() != map->GetId())
            return "other map";
        uint32 status = 0, flags = 0;
        float sx = 0.0f, sy = 0.0f, sz = 0.0f;
        int const failing = ai::SwimLineFirstFailing(a.getX(), a.getY(), a.getZ(), b.getX(), b.getY(), b.getZ(),
            liquidAt, status, flags, sx, sy, sz);
        if (failing == -2)
            return "longer than 80 yd";
        if (failing >= 0)
        {
            std::ostringstream out;
            out << std::fixed << std::setprecision(1) << "sample " << failing << " of "
                << ai::SwimSampleCount(a.distance(b)) << " at " << sx << " " << sy << " " << sz
                << ": liquid status " << status << ", type flags " << flags;
            return out.str();
        }
        if (!map->isInLineOfSight(a.getX(), a.getY(), a.getZ() + 0.5f, b.getX(), b.getY(), b.getZ() + 0.5f, true))
            return "out of sight at +0.5 yd";
    }
    return "ok";
}

//A single pathfinding attempt from one position to another. Returns pathfinding status and path.
void WorldPosition::ExcludeSteepSlopes(PathFinder& pathfinder) { pathfinder.ExcludeSteepSlopes(); }
 bool WorldPosition::FellBackToPermissive(PathType strictType)
 {
     return ai::ShouldRetryPermissive(static_cast<std::uint32_t>(strictType));
 }
 bool WorldPosition::PermissivePathWalkable(PointsArray const& path)
 {
     std::vector<ai::SteepGradePoint> line;
     line.reserve(path.size());
     for (Vector3 const& p : path)
         line.push_back({p.x, p.y, p.z});
     return ai::PermissivePathWalkable(line);
 }
 bool WorldPosition::PermissivePathWalkable(std::vector<WorldPosition> const& path)
 {
     std::vector<ai::SteepGradePoint> line;
     line.reserve(path.size());
     for (WorldPosition const& p : path)
         line.push_back({p.getX(), p.getY(), p.getZ()});
     return ai::PermissivePathWalkable(line);
 }

std::vector<WorldPosition> WorldPosition::getPathStepFrom(const WorldPosition& startPos, std::unique_ptr<PathFinder>& pathfinder, const Unit* bot, bool forceNormalPath) const
{
    // A pool job's graph read hold is dropped around the navmesh (runtime/GraphCacheLock.h); off the pool: nothing.
    TortoiseBots::GraphCache::Pause cachePause;
    std::hash<std::thread::id> hasher;
    uint32 instanceId;
    if (sTravelNodeMap.gethasToGen())
        instanceId = 0;
    else if (!bot || MoverMapId(bot) != startPos.GetMapId())
        instanceId = hasher(std::this_thread::get_id());
    else
        instanceId = MoverInstanceId(bot);
    //Load mmaps and vmaps between the two points.

    loadMapAndVMaps(startPos, instanceId);

    PointsArray points;
    PathType type;

    WorldPosition start = startPos, end = *this;

    // A snapshot is only taken for a grounded bot off transports (TravelPlanSnapshot::Wanted).
    TravelPlanSnapshot const* const snap = bot ? MoverSnapshot(bot) : nullptr;
    if (bot && !snap && bot->GetTransport())
    {
        start.CalculatePassengerOffset(bot->GetTransport());
        end.CalculatePassengerOffset(bot->GetTransport());
    }

    bool const grounded = !bot || snap || (!bot->IsFlying() && !bot->IsTaxiFlying() && !bot->GetTransport());
    if (grounded)
    {
        ExcludeSteepSlopes(*pathfinder);
        pathfinder->SetAreaCost(ai::kNavAreaWater, ai::kWaterAreaCost);
    }
    pathfinder->calculate(start.getVector3(), end.getVector3(), false);
    PathType strictType = pathfinder->getPathType();
    PointsArray strictPoints = pathfinder->getPath();
    // The water cost can flood the A* node pool on land before a forced crossing takes the sea (Balor, an
    // island: "477:incomplete" from the shore at 4.0, some still at 2.0; wow review). An INCOMPLETE strict
    // answer is asked once more at cost 1 on the same finder, and that answer is kept when it is complete or
    // ends nearer the end; otherwise the costed one stands (the Moonglade gain). Before the permissive check,
    // so the worst route still takes three queries.
    // Gated on progress (rerun_fallback 2026-12-16): ungated, it ran 4274 times in four runs, never once came back
    // NORMAL (every kept answer an INCOMPLETE "nearer"), and on a long step any cost-1 search reaches further, so it
    // undid the cost where it mattered (Moonglade lake: spirithealer -> Nighthaven failed again in the lake). The
    // Balor flood ends where it began ("477" left from 478); a costed route round a lake makes real way. So it runs
    // only when the costed answer gained under kWaterCostRetryGain of the straight distance.
    float const stepYd = (end.getVector3() - start.getVector3()).length();
    float const costedLeftYd = strictPoints.empty() ? stepYd : (strictPoints.back() - end.getVector3()).length();
    if (grounded && strictType == PATHFIND_INCOMPLETE && stepYd - costedLeftYd < ai::kWaterCostRetryGain * stepYd)
    {
        // A fresh finder (wow review): a second calculate on the same one reuses the costed corridor (BuildPolyPath's
        // startPolyFound && !endPolyFound branch keeps its first 80%, the very land flood), so it would not be the
        // cost-1 search from the bot. Kept, it becomes the caller's finder, whose corridor the next step reuses.
        std::unique_ptr<PathFinder> plainFinder = MakePathFinder(bot);
        ExcludeSteepSlopes(*plainFinder); // strict as before; the area cost stays at its default 1
        plainFinder->calculate(start.getVector3(), end.getVector3(), false);
        PathType const plainType = plainFinder->getPathType();
        PointsArray const plainPoints = plainFinder->getPath();
        // Nearer by a margin (wow review): an unreachable end (cliff top, closed building) gives the same corridor
        // at cost 1, a yard or two nearer, and is not worth keeping.
        float const nearerByYd = std::max(10.0f, 0.1f * stepYd);
        bool const nearer = plainType == PATHFIND_INCOMPLETE && !plainPoints.empty() &&
            (plainPoints.back() - end.getVector3()).length() + nearerByYd <= costedLeftYd;
        if (plainType == PATHFIND_NORMAL || nearer)
        {
            strictType = plainType;
            strictPoints = plainPoints;
            pathfinder = std::move(plainFinder);
            WaterCostFallbackUsed(bot, startPos, end, static_cast<uint32>(plainType));
        }
    }
    // The flag over-marks stairs a player walks: when strict does not reach,
    // one permissive query runs, and its path is walked only when a player
    // could climb it. A refused grade falls back to the strict answer below.
    // (It only beats the steep flag, so it plans water at its length.)
    bool const fellBack = grounded && FellBackToPermissive(strictType);
    bool permissiveKept = false;
    if (fellBack)
    {
        pathfinder = MakePathFinder(bot);
        pathfinder->calculate(start.getVector3(), end.getVector3(), false);
        // A failed second search comes back as a straight line; with AiPlayerbot.KeepPartOverNoPath 1 it does
        // not replace the part the strict search found (KeepPartPolicy.h).
        bool const longTry = LongSearch::Try::Current() != nullptr;
        permissiveKept = KeepPart::TakeSecond(KeepPart::Counters(), KeepPart::OnHere() || longTry,
            static_cast<uint32>(strictType), static_cast<uint32>(pathfinder->getPathType()),
            PermissivePathWalkable(pathfinder->getPath()));
        // A long second try (LongSearchPolicy.h) also keeps the strict part when the other one ends further from the goal.
        if (longTry && permissiveKept && strictType == PATHFIND_INCOMPLETE && pathfinder->getPathType() == PATHFIND_INCOMPLETE &&
            !strictPoints.empty() && !pathfinder->getPath().empty() &&
            (pathfinder->getPath().back() - end.getVector3()).length() > (strictPoints.back() - end.getVector3()).length())
            permissiveKept = false;
    }

    points = permissiveKept ? pathfinder->getPath() : strictPoints;

    if (bot && !snap && bot->GetTransport())
    {
        for (auto& p : points)
            bot->GetTransport()->CalculatePassengerPosition(p.x, p.y, p.z);
    }

    type = permissiveKept ? pathfinder->getPathType() : strictType;
    LastPathStepType() = static_cast<uint32>(type);

    std::vector<WorldPosition> retvec = fromPointsArray(points);

    // A swimmer's mesh route along the sea floor (rerun_routehead 2026-12-16, the Balor stalls: every stalled
    // route starts at the swimmer, z -2 under level 0, and drops to the seabed at -7 to -40, which it does not
    // follow; the stall swim-out then takes it back to the mainland shore 8 yd off). Its leading run of points
    // over deep water (kSwimSeaLegMinDepthYd) and further than kSwimDiveMaxPlaneYd from the end is lifted to
    // 1 yd under the surface, the same x,y; the shallows (a landing) and the dive near the end stay on the mesh.
    // Kept only when the lifted run is a swim line (SwimRouteFits); otherwise the route stands as it was.
    if ((type == PATHFIND_NORMAL || type == PATHFIND_INCOMPLETE) && grounded && bot && MoverInWater(bot) &&
        retvec.size() >= 2 && startPos.distance(MoverPosition(bot)) < 5.0f)
        LiftSeaFloorRoute(retvec, end, bot);

    // A partial path that stops in the water short of a point in the water swims
    // on toward it, at most 5 yd a step. Only when the whole straight line from the
    // path's end to the point is a swim line (SwimPathFits: every 2 yd sample in
    // water or ocean, no magma or slime, in sight). It used to ask only the two
    // ends (WorldPosition::isUnderWater, a water | ocean request the vmap refuses
    // for every Blackfathom Deeps liquid) and the sight line: a dry or magma
    // middle passed, and in BFD it never fired (Codex review 2026-10-23).
    if (type == PATHFIND_INCOMPLETE && !retvec.empty())
    {
        WorldPosition lastPoint = retvec.back();

        float dist = lastPoint.distance(end);

        // From 1 yd under the path's end: on the water mmaps it can lie on a surface poly, whose height sits
        // above the core's 0.1 yd liquid band and read as out of the water (wow review of 67fb8d586).
        WorldPosition const underLast(lastPoint.GetMapId(), lastPoint.getX(), lastPoint.getY(), lastPoint.getZ() - 1.0f);
        if (dist < 50.0f && SwimRouteFits({ underLast, end }, bot, false))
        {
            if (dist < 5.0f)
                retvec.push_back(end);
            else
            {
                WorldPosition stepPoint = lastPoint + ((end - lastPoint) / dist * 5.0f);
                retvec.push_back(stepPoint);
            }

            return retvec;
        }
    }

    // Water mmaps (fix/mmap-water-flags, live 2026-12-16): water polys lie at the liquid's surface, so a
    // complete path to a point under the water ends on the surface above it, and the bot stopped there
    // (Everstill footlocker z 28.9 from the surface at 55.2; the Slitherblade sea witch). When the path's end
    // is short of an end in the water and the line down from just under the surface is a swim line
    // (SwimPathFits), the end itself closes the path.
    if (type == PATHFIND_NORMAL && retvec.size() >= 2 && end.GetMapId() == retvec.back().GetMapId())
    {
        WorldPosition const lastPoint = retvec.back();
        float const dist = lastPoint.distance(end);
        WorldPosition const underSurface(lastPoint.GetMapId(), lastPoint.getX(), lastPoint.getY(), lastPoint.getZ() - 1.0f);
        if (dist > 2.0f && dist < 200.0f && SwimRouteFits({ underSurface, end }, bot, true))
        {
            retvec.push_back(end);
            return retvec;
        }
    }

    // Water mmaps: the sea floor is no longer meshed, so a deep end under the surface polys gets a straight
    // core answer instead of a mesh path (wow review): no poly near the end at all (PathFinder.cpp:224-233,
    // BuildShortcut, 0x11 for a swimmable end), or for a bot already swimming an end far from its poly
    // (farFromPoly with canSwimToDestination, BuildUnderwaterPath, 0x81). Over open sea that line runs
    // through models and is refused, and the bot had no route at all (Valley of Spears -> Slitherblade:
    // "core line: model on the line", own route 1 point, left 547 yd). Path to the surface above the end
    // instead, then dive to it when that last line is a swim line. The inner call's end at level - 0.5
    // cannot retry again; when it finds nothing, today's answer below stands.
    if (bot && !MoverOnTransport(bot) && (static_cast<uint32>(type) & (PATHFIND_NOT_USING_PATH | PATHFIND_UNDERWATER)) &&
        !SwimRouteFits(retvec, bot, false) && !SwimRouteFits(retvec, bot, true))
    {
        float const level = end.getWaterLevel();
        if (level > end.getZ() + 3.0f && level < end.getZ() + 200.0f)
        {
            WorldPosition const surfaceEnd(end.GetMapId(), end.getX(), end.getY(), level - 0.5f);
            std::unique_ptr<PathFinder> surfaceFinder = MakePathFinder(bot);
            std::vector<WorldPosition> surfacePath = surfaceEnd.getPathStepFrom(startPos, surfaceFinder, bot, forceNormalPath);
            if (surfacePath.size() >= 2 && surfacePath.back().distance(surfaceEnd) < 5.0f)
            {
                // LastPathStepType() now holds the inner call's type (usually NORMAL), and that is load-bearing:
                // ReplayStoredLeg skips NOT_USING_PATH answers and MoveTo's ClassifyLandPath reads it, so with the
                // outer 0x11 kept both would refuse this route. Do not restore the outer type here.
                WorldPosition const& last = surfacePath.back();
                WorldPosition const underSurface(last.GetMapId(), last.getX(), last.getY(), last.getZ() - 1.0f);
                if (SwimRouteFits({ underSurface, end }, bot, true))
                    surfacePath.push_back(end);
                return surfacePath;
            }
            // No usable surface path: today's answer stands, and so does its type (MoveFail notes, the
            // place-unstick NOPATH count read it), not the inner call's (wow review).
            LastPathStepType() = static_cast<uint32>(type);
        }
    }

    // A navmesh path (NORMAL, or INCOMPLETE unless a complete one is wanted), or
    // the core's straight swim answer (NORMAL|UNDERWATER, NORMAL|NOT_USING_PATH)
    // when its whole line lies in water and in sight (SwimPathPolicy.h). The
    // same answer on land (no mmaps, a no-movement area) stays refused.
    PathStepVerdict const verdict = ClassifyPathStepType(static_cast<uint32>(type), forceNormalPath);
    bool const swimLine = verdict == PathStepVerdict::KeepIfSwimLine && (SwimRouteFits(retvec, bot, false) || (retvec.size() == 2 && SwimRouteFits(retvec, bot, true)));
    if (KeepPathStep(static_cast<uint32>(type), forceNormalPath, swimLine, swimLine))
        return retvec;

    // Only from the swimmer's own spot (a later step of a route starts where the last one ended).
    if (verdict == PathStepVerdict::KeepIfSwimLine && bot && !MoverOnTransport(bot) && MoverInWater(bot) &&
        startPos.distance(MoverPosition(bot)) < 5.0f)
    {
        std::vector<WorldPosition> seaLeg = SwimSeaLeg(startPos, *this, bot);
        if (!seaLeg.empty())
        {
            // A module-made swim line SwimPathFits has passed: typed as a kept core swim line (NORMAL|UNDERWATER),
            // not the outer 0x11, which ClassifyLandPath and ReplayStoredLeg refuse (wow review).
            LastPathStepType() = static_cast<uint32>(PATHFIND_NORMAL | PATHFIND_UNDERWATER);
            return seaLeg;
        }
    }

    return {};
}

std::vector<WorldPosition> WorldPosition::getPathStepFrom(const WorldPosition& startPos, const Unit* bot, bool forceNormalPath) const
{
    std::unique_ptr<PathFinder> pathfinder = MakePathFinder(bot);
    return getPathStepFrom(startPos, pathfinder, bot, forceNormalPath);
}

bool WorldPosition::isPathTo(const std::vector<WorldPosition>& path, float const maxDistance, float const maxZDistance) const
{
    float realMaxDistance = maxDistance ? maxDistance : sPlayerbotAIConfig.targetPosRecalcDistance;
    return !path.empty() && path.back().GetMapId() == getMapId() && sqDistance2d(path.back()) < realMaxDistance * realMaxDistance && abs(path.back().getZ() - getZ()) < maxZDistance;
};

// The query Player::UpdateTerainEnvironmentFlags makes before it sets
// ENVIRONMENT_FLAG_IN_MAGMA (z + 0.01, all liquids), read by the same rule.
bool WorldPosition::isInMagma(const TerrainInfo* terrain) const
{
    if (!terrain)
        return false;
    GridMapLiquidData liquid{};
    GridMapLiquidStatus const status = terrain->getLiquidStatus(x, y, z + 0.01f, MAP_ALL_LIQUIDS, &liquid);
    if (status == LIQUID_MAP_NO_WATER)
        return false;
    return ai::IsMagmaHazard(liquid.type_flags, static_cast<uint32>(status));
}
// Same rule as isInMagma, for the slime type flag: the DispatchMovement
// restore gate classifies a wet clamp on clampedZ, and slime is no safer a
// floor signal than magma there. Route refusal stays magma-only (slime does
// no damage in this core); callers keep using isInMagma for that.
bool WorldPosition::isInSlime(const TerrainInfo* terrain) const
{
    if (!terrain)
        return false;
    GridMapLiquidData liquid{};
    GridMapLiquidStatus const status = terrain->getLiquidStatus(x, y, z + 0.01f, MAP_ALL_LIQUIDS, &liquid);
    if (status == LIQUID_MAP_NO_WATER)
        return false;
    return ai::IsSlimeHazard(liquid.type_flags, static_cast<uint32>(status));
}

// The point the core will move a server-moved player to: its own
// UpdateAllowedPositionZ clamp (swim=true, so a point over liquid answers
// liquid level - 2 wherever the liquid lies under the floor), then the core's
// in-magma rule at that height.
MagmaMoveProbe ai::MagmaAtMoveZ(Unit* mover, float x, float y, float z)
{
    MagmaMoveProbe probe;
    probe.navmeshZ = z;
    probe.moveZ = z;
    Map* const map = mover ? mover->FindMap() : nullptr;
    if (!map)
        return probe;
    mover->UpdateAllowedPositionZ(x, y, probe.moveZ);
    TerrainInfo const* const terrain = map->GetTerrain();
    probe.moveInMagma = WorldPosition(mover->GetMapId(), x, y, probe.moveZ).isInMagma(terrain);
    probe.navmeshDry = !WorldPosition(mover->GetMapId(), x, y, z).isInMagma(terrain);
    probe.navmeshOverrides = probe.moveInMagma && probe.navmeshDry &&
        z - probe.moveZ > ai::kMagmaDryFloorAboveYd;
    return probe;
}

bool WorldPosition::setAtWaterSurface()
{
    // One terrain lookup instead of one per query; getTerrain() resolves the
    // map every time.
    TerrainInfo const* terrain = getTerrain();
    if (!terrain)
        return false;

    if (!terrain->IsInWater(x, y, z) && !terrain->IsUnderWater(x, y, z))
        return false;

    float waterLevel = terrain->GetWaterLevel(x, y, z);
    if (waterLevel > -100000.0f)
    {
        z = waterLevel + 0.5f;
        return true;
    }
    return false;
}


bool WorldPosition::cropPathTo(std::vector<WorldPosition>& path, const float maxDistance) const
{
    float realMaxDistance = maxDistance ? maxDistance : sPlayerbotAIConfig.targetPosRecalcDistance;

    if (path.empty())
        return false;

   auto bestPos = std::min_element(path.begin(), path.end(), [this](WorldPosition i, WorldPosition j) {return this->sqDistance(i) < this->sqDistance(j); });

   if (bestPos == path.end())
       return false;

   bool insRange = this->sqDistance(*bestPos) <= realMaxDistance * realMaxDistance;

   path.erase(std::next(bestPos), path.end());

   return insRange;
}

//A sequential series of pathfinding attempts. Returns the complete path and if the patfinder eventually found a way to the destination.
void WorldPosition::LiftSeaFloorRouteFor(std::vector<WorldPosition>& route, WorldPosition const& end, const Unit* bot)
{
    if (bot && route.size() >= 2)
        LiftSeaFloorRoute(route, end, bot);
}

std::vector<WorldPosition> WorldPosition::getPathFromPath(const std::vector<WorldPosition>& startPath, const Unit* bot, uint8 maxAttempt) const
{
    TortoiseBots::GraphCache::Pause cachePause; // the whole leg walk (the steps inside nest: nothing)
    tWaterCostFallbackLogged = false; // one WaterCostFallback row per route
    //We start at the end of the last path.
    WorldPosition const currentPos = startPath.back();

    //No pathfinding across maps.
    if (getMapId() != currentPos.GetMapId())
        return { };

    if (!bot)
        return {};

    // One walk from startPath's end towards this position. True: the short move's time or untilUs (0 = none) ended it.
    auto const walk = [&](std::vector<WorldPosition>& fullPath, uint64 untilUs)
    {
        WorldPosition from = currentPos;
        std::unique_ptr<PathFinder> pathfinder = MakePathFinder(bot);

        //Limit the pathfinding attempts
        for (uint32 i = 0; i < maxAttempt; i++)
        {
            //Try to pathfind to this position.
            std::vector<WorldPosition> const subPath = getPathStepFrom(from, pathfinder, bot);

            //If we could not find a path return what we have now.
            if (subPath.empty() || from.distance(subPath.back()) < sPlayerbotAIConfig.targetPosRecalcDistance)
                return false;

            //Append the path excluding the start (this should be the same as the end of the startPath)
            fullPath.insert(fullPath.end(), std::next(subPath.begin(), 1), subPath.end());

            //Are we there yet?
            bool const arrived = isPathTo(subPath);

            // Or the short move's time is used up (AiPlayerbot.MoveLegBudgetMs): return the part found.
            if (ai::moveleg::Scope::LegDone(arrived))
                return true;
            if (arrived)
                return false;
            if (untilUs && (ai::moveleg::NowUs() >= untilUs || ai::turndeadline::Over()))
                return true;

            //Continue pathfinding.
            from = subPath.back();
        }
        return false;
    };

    std::vector<WorldPosition> fullPath = startPath;
    bool const wholeWay = LongSearch::WholeWay(getMapId(), maxAttempt, KeepPart::InGraphLink() || sTravelNodeMap.gethasToGen());
    uint64 const startUs = wholeWay ? ai::moveleg::NowUs() : 0;
    bool const cut = walk(fullPath, 0);
    if (!wholeWay || cut)
        return fullPath;

    // A way the usual search gives up on gets a second try with more room (AiPlayerbot.LongSearchNodes, LongSearchPolicy.h).
    LongSearch::Settings const& conf = LongSearch::Conf();
    uint32 const minLeftYd = conf.minLeftYd.load(std::memory_order_relaxed);
    uint32 const nodes = conf.nodes.load(std::memory_order_relaxed);
    if (!LongSearch::NoteWalk(LongSearch::Counters(), distance(fullPath.back()), distance(currentPos), minLeftYd) || !nodes)
        return fullPath;
    uint64 const untilUs = startUs + uint64(conf.maxMs.load(std::memory_order_relaxed)) * 1000;
    uint64 const tryUs = ai::moveleg::NowUs();
    if (tryUs >= untilUs || ai::turndeadline::Over())
        return fullPath;

    uint32 const firstType = LastPathStepType();
    std::vector<WorldPosition> longPath = startPath;
    bool outOfTime = false;
    {
        LongSearch::Try const longTry(nodes, conf.corners.load(std::memory_order_relaxed));
        outOfTime = walk(longPath, untilUs);
    }
    bool const won = distance(longPath.back()) < float(minLeftYd);
    uint64 const doneUs = ai::moveleg::NowUs();
    LongSearch::NoteTry(LongSearch::Counters(), won, outOfTime, doneUs - tryUs, doneUs - startUs);
    if (won)
        return longPath;
    LastPathStepType() = firstType; // of the answer that stands
    return fullPath;
}

bool WorldPosition::ClosestCorrectPoint(float maxRange, float maxHeight, uint32 instanceId)
{
    MANGOS_ASSERT(std::isfinite(x) && std::isfinite(y) && std::isfinite(z));

    MMAP::MMapManager* mmap = MMAP::MMapFactory::createOrGetMMapManager();

    MANGOS_ASSERT(mmap);

    dtNavMeshQuery const* query = mmap->GetNavMeshQuery(getMapId());

    MANGOS_ASSERT(query && query->getAttachedNavMesh());

    float curPoint[VERTEX_SIZE] = {y, z, x };
    float extend[VERTEX_SIZE] = { maxRange, maxHeight, maxRange };
    float newPoint[VERTEX_SIZE];

    dtQueryFilter filter;
    dtPolyRef polyRef = INVALID_POLYREF;

    uint16 includeFlags = NAV_GROUND;
    // Walkable ground that is not steep, the same ground ExcludeSteepSlopes
    // plans over: magma, slime and water were never walkable here either.
    uint16 excludeFlags = NAV_MAGMA | NAV_SLIME | NAV_WATER | NAV_STEEP_SLOPES;
    filter.setIncludeFlags(includeFlags);
    filter.setExcludeFlags(excludeFlags);

    dtStatus dtResult = query->findNearestPoly(curPoint, extend, &filter, &polyRef, newPoint);

    // With no polygon in the box Detour still answers success and leaves newPoint as it was,
    // which is uninitialised here: the position stays untouched then.
    if (!dtStatusSucceed(dtResult) || polyRef == INVALID_POLYREF)
        return false;

    y = newPoint[0];
    z = newPoint[1];
    x = newPoint[2];

    return true;
}

bool WorldPosition::GetReachableRandomPointOnGround(const Player* bot, const float radius, const bool randomRange)
{
    if (radius <= 0.0f)
        return false;

    Map* map = getMap(bot ? bot->GetInstanceId() : getFirstInstanceId());
    if (!map)
        return false;

    WorldPosition const start = *this;
    uint32 const attempts = 8;
    for (uint32 attempt = 0; attempt < attempts; ++attempt)
    {
        float const angle = rand_norm_f() * 2.0f * M_PI_F;
        float const distance = randomRange ? radius * rand_norm_f() : radius;

        WorldPosition candidate = start;
        candidate.x += cos(angle) * distance;
        candidate.y += sin(angle) * distance;
        candidate.z = map->GetHeight(candidate.x, candidate.y, start.z, true);

        // The core has no navmesh random-point query. Height plus static VMap
        // line of sight is the strongest generic terrain contract available to
        // the module; the caller still performs ordinary core pathfinding.
        if (!std::isfinite(candidate.z) || candidate.z <= INVALID_HEIGHT || !candidate.isValid())
            continue;
        if (!start.IsInStaticLineOfSight(candidate))
            continue;

        *this = candidate;
        return true;
    }

    return false;
}

bool WorldPosition::isUnderground() const
{
    float groundZ = getMap(getFirstInstanceId())->GetHeight(x, y, z+0.5f, true), maxZ;
    maxZ = getTerrain()->GetWaterOrGroundLevel(x, y, z + 0.5f, &groundZ, true);

    if (maxZ > INVALID_HEIGHT)
    {
        if (z + 0.5f > maxZ)
            return false;
        else if (z < groundZ)
            return true;
    }

    return true;
}

std::vector<WorldPosition> WorldPosition::ComputePathToRandomPoint(const Player* bot, const float radius, const bool randomRange)
{
    WorldPosition start = *this;

    float angle = rand_norm_f() * 2 * M_PI_F;
    float range = radius;

    if (randomRange)
        range *= rand_norm_f();

    x += range * cos(angle);
    y += range * sin(angle);

    std::unique_ptr<PathFinder> pathfinder = std::make_unique<PathFinder>(bot);

    std::vector<WorldPosition> path = getPathStepFrom(start, pathfinder, bot);

    if (path.size())
        set(path.back());
    else
        set(start);

    return path;
}

uint32 WorldPosition::getUnitsAggro(const std::list<ObjectGuid>& units, const Player* bot) const
{
    uint32 count = 0;
    for (auto guid : units)
    {
        Unit* unit = GuidPosition(guid,bot).GetUnit(bot->GetInstanceId());

        if (!unit) continue;

        float attackDistance = unit->GetCombatReach(bot, false, 0.0f);
        if (this->sqDistance(unit) > attackDistance * attackDistance)
            continue;

        count++;
    }

    return count;
};



bool FindPointCreatureData::operator()(CreatureDataPair const& dataPair)
{
    if (!entry || dataPair.second.creature_id[0] == entry)
        if ((!point || dataPair.second.position.mapId == point.GetMapId()) && (!radius || point.sqDistance(WorldPosition(dataPair.second.position.mapId, dataPair.second.position.x, dataPair.second.position.y, dataPair.second.position.z)) < radius * radius))
        {
            data.push_back(&dataPair);
        }

    return false;
}

bool FindPointGameObjectData::operator()(GameObjectDataPair const& dataPair)
{
    if (!entry || dataPair.second.id == entry)
        if ((!point || dataPair.second.position.mapId == point.GetMapId()) && (!radius || point.sqDistance(WorldPosition(dataPair.second.position.mapId, dataPair.second.position.x, dataPair.second.position.y, dataPair.second.position.z)) < radius * radius))
        {
            data.push_back(&dataPair);
        }

    return false;
}

std::vector<CreatureDataPair const*> WorldPosition::getCreaturesNear(const float radius, const uint32 entry) const
{
    FindPointCreatureData worker(*this, radius, entry);
    sObjectMgr.DoCreatureData(worker);
    return worker.GetResult();
}

std::vector<GameObjectDataPair const*> WorldPosition::getGameObjectsNear(const float radius, const uint32 entry) const
{
    FindPointGameObjectData worker(*this, radius, entry);
    sObjectMgr.DoGOData(worker);
    return worker.GetResult();
}
