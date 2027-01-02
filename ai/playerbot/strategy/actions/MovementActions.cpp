
#include "playerbot/GroupMembers.h"
#include "playerbot/InstanceWorldReads.h"
#include "playerbot/TurnProfile.h"
#include "playerbot/RunTuningConfig.h"
#include "runtime/T4ParallelAudit.h"
#include "runtime/T5Audit.h"
#include "playerbot/TaxiRouteGuard.h"
#include "playerbot/playerbot.h"
#include "playerbot/PerformanceMonitor.h"
#include "MovementActions.h"
#include <atomic>
#include <mutex>
#include "../../../../runtime/BotTurnScheduler.h"
#include "../../../../runtime/MinimalMoveHopPolicy.h"
#include "playerbot/CastCancelLog.h"
#include "BossTacticsActions.h"
#include "playerbot/BossStandPolicy.h"
#include "playerbot/BossTacticsStand.h"
#include "Movement/MotionMaster.h"
#include "Movement/MovementGenerator.h"
#include "playerbot/FleeManager.h"
#include "playerbot/LootObjectStack.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/ServerFacade.h"
#include "playerbot/SpellReagents.h"
#include "playerbot/policy/combat/RangedApproachPolicy.h"
#include "playerbot/strategy/values/PositionValue.h"
#include "playerbot/strategy/values/Stances.h"
#include "Movement/TargetedMovementGenerator.h"
#include "Movement/spline/MoveSplineInit.h"
#include "Movement/spline/MoveSpline.h"
#include "playerbot/TravelMgr.h"
#include "playerbot/GrindSpotPolicy.h"
#include "playerbot/TravelRepickPolicy.h"
#include "playerbot/TravelRouteCachePolicy.h"
#include "playerbot/AvoidAoePolicy.h"
#include "playerbot/strategy/values/NearestGameObjects.h"
#include "playerbot/strategy/values/PossibleTargetsValue.h"
#include "playerbot/PoolFleePolicy.h"
#include "playerbot/CastKeepsRunningPolicy.h"
#include "playerbot/JumpPolicy.h"
#include "../../../../runtime/policy/movement/WalkModePolicy.h"
#include "playerbot/SwimPathPolicy.h"
#include "playerbot/MoveFailNotePolicy.h"
#include "playerbot/PlaceUnstickPolicy.h"
#include "playerbot/UndercityLiftTops.h"
#include "UseMeetingStoneAction.h"
#include "Maps/PathFinder.h"
#include "Maps/MoveMap.h" // the navmesh-island unstick's isolation query
#include "Maps/NavMeshGate.h"
#include "Maps/NavMeshSwap.h"
#include "playerbot/policy/travel/NavSwapRoutePolicy.h"
#include "Maps/GridNotifiers.h" // the safe drop's landing search (H6)
#include "Maps/GridNotifiersImpl.h"
#include "Maps/CellImpl.h"
#include "Pet.h"
#include "playerbot/TravelLegChainPolicy.h"
// The stored route only says where to go: the dispatch replays the leg over
// the live navmesh and walks the mesh's answer (RouteReplayPolicy.h).
#include "playerbot/RouteReplayPolicy.h"
#include "playerbot/MagmaHazardPolicy.h"
// The shared checked step's verdict (WalkChecked below).
#include "playerbot/LandWalkPolicy.h"
#include "playerbot/BoundRunMapGuard.h"
#include "../../../../runtime/CommandedGroupQuery.h"
#include "host/ModuleLog.h"
#include "vmap/VMapFactory.h"
#include "playerbot/BotActionLog.h"
#include "Database/DBCStores.h"
#include "playerbot/policy/travel/PointDangerPolicy.h"
#include "playerbot/EliteAvoidEarly.h"
#include "../../../../runtime/MeleeFlankProbeGlue.h" // melee flank probe (temporary)
#include "../../../../runtime/CasterMoveStuckLog.h" // temporary, log only
#include "TravelJump.h" // R7 travel-jump counters (repaths, idle jumps)
#include "../../../../runtime/policy/movement/JumpSearchPolicy.h"
#include "playerbot/policy/travel/TurnDeadlinePolicy.h"
#include "playerbot/policy/travel/MoveLegPolicy.h"
#include "playerbot/policy/travel/PathFloorLookPolicy.h"
#include "playerbot/policy/travel/BlindWalkPolicy.h"
#include "playerbot/policy/travel/RouteJoinPolicy.h"
#include "playerbot/policy/travel/SeaFloorLiftPolicy.h"
#include "playerbot/SlowTurnNote.h"
#include "../../../../runtime/ThinkPool.h"
#include "../../../../runtime/GraphCacheLock.h"
#include "../../../../runtime/AsyncMovePlanPolicy.h"

#include <atomic>
#include <chrono>
#include <future>
#include <memory>

using namespace ai;

// Crypt stairs (issue #217): how far UpdateAllowedPositionZ may pull a navmesh
// waypoint down before the rewrite is treated as a missed floor lookup instead
// of a real ground clamp. A stair step or slope is well under this; the
// subterranean terrain fallback is not.
static constexpr float kMaxWaypointDrop = 4.0f;

// Thin floor over magma (specs/dmr-step453.md Fix B): collision (vmap-only)
// floor confirmation, in yards — probe from navmeshZ + 1.0, accept within 1.0,
// search down 2.0. VMapManager2::getHeight is a pure vmap raycast (StaticMapTree):
// VMAP_INVALID_HEIGHT_VALUE when nothing is hit (IVMapManager.h). Map::GetHeight
// is banned here: it mixes .map terrain and dynamic trees and retries a failed
// vmap lookup with a 10000 yd search.
static constexpr float kMagmaFloorProbeAboveZ = 1.0f;
static constexpr float kMagmaFloorWindowZ = 1.0f;
static constexpr float kMagmaFloorSearchDistZ = 2.0f;

// MagmaHazardPolicy.h mirrors the core's liquid values (it has no core
// includes); these pin the copies to GridMapDefines.h.
static_assert(ai::kMagmaLiquidTypeFlag == MAP_LIQUID_TYPE_MAGMA, "magma type flag differs from the core");
static_assert(ai::kSlimeLiquidTypeFlag == MAP_LIQUID_TYPE_SLIME, "slime type flag differs from the core");
static_assert(ai::kLiquidStatusWaterWalk == static_cast<uint32>(LIQUID_MAP_WATER_WALK), "water-walk status differs from the core");
static_assert(ai::kLiquidStatusInWater == static_cast<uint32>(LIQUID_MAP_IN_WATER), "in-water status differs from the core");

// One "replay kept the stored leg" line per bot per this many seconds: the
// lead measures how often the raw fallback below still runs.
static constexpr time_t kRouteReplayLogSeconds = 60;
static constexpr float kRouteReplayReachYd = 3.0f;
static constexpr float kRouteReplayReachZYd = 5.0f;

// The leg replay (RouteReplayPolicy.h): the navmesh replays the stored
// stretch instead of the spline walking the stored points. `stored` are the
// leg's points past the bot (head first); `botPos` is the live start. Tries
// `goals` in turn (RouteReplayGoals: the leg's end first, then nearer stored
// points), and walks the mesh's answer to the first goal it
// reaches without an absurd detour (a jump down, a gap). Sets `replayedOut`
// and `replayedGoal` (index into `stored`) then. A refused grade falls back
// to the stored points, like getPathStepFrom's own strict answer does.
// `firstKept`: the leg's first road point (stored.size() = none).
static bool ReplayStoredLeg(Player* bot, const WorldPosition& botPos, const std::vector<WorldPosition>& stored,
    const std::vector<std::size_t>& goals, std::size_t firstKept, std::size_t& replayedGoal, std::vector<WorldPosition>& replayedOut)
{
    replayedOut.clear();
    if (stored.size() < 2)
        return false;
    for (std::size_t goal : goals)
    {
        WorldPosition const& goalPos = stored[goal];
        if (goalPos.GetMapId() != botPos.GetMapId())
            break;
        std::vector<WorldPosition> meshPath = goalPos.getPathStepFrom(botPos, bot);
        uint32 const type = WorldPosition::LastPathStepType();
        if (type & (ai::kPathTypeNoPath | ai::kPathTypeNotUsingPath | ai::kPathTypeShortcut))
            continue;
        if (meshPath.size() < 2)
            continue;
        float storedLen = 0.0f;
        WorldPosition prev = botPos;
        for (std::size_t i = 0; i <= goal; ++i)
        {
            storedLen += prev.distance(stored[i]);
            prev = stored[i];
        }
        float meshLen = 0.0f;
        for (std::size_t i = 1; i < meshPath.size(); ++i)
            meshLen += meshPath[i - 1].distance(meshPath[i]);
        ai::RouteReplayProbe probe;
        // The mesh path ends on the mesh; a stored point sits a little beside or
        // above it, so "reached" needs room.
        probe.reachable = !(type & ai::kPathTypeIncomplete) && goalPos.isPathTo(meshPath, kRouteReplayReachYd, kRouteReplayReachZYd);
        probe.meshLengthYd = meshLen;
        probe.storedLengthYd = storedLen;
        probe.lastPoint = goal + 1 == stored.size();
        probe.toKept = goal == firstKept;
        if (!ai::RouteReplayAcceptsProbe(probe))
            continue;
        replayedOut = std::move(meshPath);
        replayedGoal = goal;
        return true;
    }
    return false;
}

// AiPlayerbot.LiftWalkIntoWater: the map's way from dry ground runs over the sea floor, so a bot dived off every beach. MoveTo2
// lifts the way of a bot in the water before the dispatch; this is for the one it starts on land. tripEnd is the move's goal:
// when it lies under water the lift leaves the last 50 yd before it, where the bot has to dive. Counted at 0 too.
static void LiftWalkIntoWater(Player* bot, std::vector<WorldPosition>& path, WorldPosition const& tripEnd)
{
    auto const start = std::chrono::steady_clock::now();
    SeaFloorLift::Result const result = SeaFloorLift::LiftWalk(path, tripEnd, bot, SeaFloorLift::On().load(std::memory_order_relaxed) != 0);
    SeaFloorLift::Count(SeaFloorLift::Counters(), result,
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count());
}

// One "move refused: magma" line per bot per this many seconds.
static constexpr time_t kMagmaLogSeconds = 10;

// A bot already standing in magma walks out: spline points within this many
// yards of its own spot are its current footing, not a new entry, so the
// dispatch guard lets them through instead of trapping the bot.
static constexpr float kMagmaWalkOutYd = 3.0f;

// MagmaHazardPolicy.h, MagmaRouteCheckAllowed: maps where the guard has
// actually seen magma, so an unlisted map upgrades to the full guard once its
// own liquid data answers magma. One relaxed flag per map id, written by
// whichever map thread finds the first hit and read on every follow/chase
// tick. A map is learned by MoveTo2's end-point and route checks (every move
// order) and by the melee ring; the follow/chase guard itself runs on listed
// or learned maps only. Map ids are the .map file's three digits (custom ones
// below 1000); anything past the table is simply never learned.
static constexpr uint32 kMagmaSeenMapLimit = 4096;
static std::atomic<bool> gMagmaSeenOnMap[kMagmaSeenMapLimit];

static bool MagmaSeenOnMap(uint32 mapId)
{
    return mapId < kMagmaSeenMapLimit && gMagmaSeenOnMap[mapId].load(std::memory_order_relaxed);
}

static void NoteMagmaSeenOnMap(uint32 mapId)
{
    if (mapId < kMagmaSeenMapLimit)
        gMagmaSeenOnMap[mapId].store(true, std::memory_order_relaxed);
}

// MagmaHazardPolicy.h: the follow/chase guard runs on an instance map where
// magma can be (MagmaGuardApplies, MagmaRouteCheckAllowed). Elsewhere it costs
// nothing at all, terrain queries included: MoveTo2's end-point and route
// checks still learn a map that is missing from the list.
static bool MagmaGuardOn(Player* bot)
{
    return ai::MagmaGuardApplies(bot->GetMap()->IsDungeon()) &&
        ai::MagmaRouteCheckAllowed(ai::MagmaMapLiquidListed(bot->GetMapId()), MagmaSeenOnMap(bot->GetMapId()));
}

static void LogMagmaRefusal(Player* bot, LastMovement& lastMove, const WorldPosition& at, const char* what)
{
    time_t const now = time(nullptr);
    if (lastMove.magmaLogAt && now - lastMove.magmaLogAt < kMagmaLogSeconds)
        return;
    lastMove.magmaLogAt = now;
    TB_LOG_DETAIL("TortoiseBots: %s: move refused: magma at %.1f %.1f %.1f (map %u, %s)", bot->GetName(), at.getX(),
        at.getY(), at.getZ(), at.GetMapId(), what);
}

// One row per magma decision (site, bot, x/y/z, the z the core's clamp will
// move the bot to, the navmesh z), on the same per-bot clock as the refusal
// line. Level 1: a live check must see these rows with the stock config.
static void LogMagmaMoveZ(Player* bot, LastMovement& lastMove, const char* site, float x, float y,
    ai::MagmaMoveProbe const& move)
{
    time_t const now = time(nullptr);
    if (lastMove.magmaLogAt && now - lastMove.magmaLogAt < kMagmaLogSeconds)
        return;
    lastMove.magmaLogAt = now;
    TB_LOG_BASIC("TortoiseBots: %s: magma %s at %.1f %.1f %.1f: move z %.1f, navmesh z %.1f (map %u)",
        bot->GetName(), site, x, y, move.navmeshZ, move.moveZ, move.navmeshZ, bot->GetMapId());
}

// MagmaHazardPolicy.h: whether the route walks into a liquid hazard after dry
// ground (`hazardAt` then says roughly where: the path point ending the leg).
// ONE sampled guard for magma AND slime (round 2): the predicate asks the
// core's liquid at every CutPathBeforeMagma sample (same spacing, same
// traversal), magma always, slime too when `withSlime` (the 0x81, 0x1 and
// swim-out hand-off routes); `hazardIsSlime` tells a slime hit from magma.
static bool RouteEntersLiquidHazard(Player* bot, const WorldPosition& startPos, TravelPath& movePath,
    WorldPosition& hazardAt, bool withSlime, bool& hazardIsSlime)
{
    TerrainInfo const* terrain = bot->GetMap()->GetTerrain();
    std::vector<PathNodePoint>& points = movePath.GetPath();
    std::vector<ai::MagmaPoint> route;
    route.reserve(points.size());
    for (PathNodePoint const& p : points)
    {
        ai::MagmaPoint m;
        m.x = p.point.getX();
        m.y = p.point.getY();
        m.z = p.point.getZ();
        route.push_back(m);
    }
    ai::MagmaPoint start;
    start.x = startPos.getX();
    start.y = startPos.getY();
    start.z = startPos.getZ();
    ai::LiquidHazard hazard = ai::LiquidHazard::None;
    uint32 const mapId = bot->GetMapId();
    ai::MagmaPathCut const cut = ai::CutPathBeforeMagma(start, route, [terrain, mapId, withSlime, &hazard](ai::MagmaPoint const& m)
    {
        GridMapLiquidData liquid{};
        GridMapLiquidStatus const status = terrain->getLiquidStatus(m.x, m.y, m.z + 0.01f, MAP_ALL_LIQUIDS, &liquid);
        if (status == LIQUID_MAP_NO_WATER)
            return false;
        ai::LiquidHazard const at = ai::ClassifyLiquidHazard(liquid.type_flags, static_cast<uint32>(status), withSlime);
        if (at == ai::LiquidHazard::None)
            return false;
        hazard = at;
        return true;
    });
    if (!cut.cut)
        return false;
    if (hazard == ai::LiquidHazard::Magma)
        NoteMagmaSeenOnMap(mapId);
    hazardIsSlime = hazard == ai::LiquidHazard::Slime;
    hazardAt = points[cut.keepPoints].point;
    return true;
}

// Ordinary moves: the same sampled guard, magma only (slime does no damage in
// this core and refusing it would strand bots in Undercity).
static bool RouteEntersMagma(Player* bot, const WorldPosition& startPos, TravelPath& movePath, WorldPosition& magmaAt)
{
    bool hazardIsSlime = false;
    return RouteEntersLiquidHazard(bot, startPos, movePath, magmaAt, false, hazardIsSlime);
}

// The magma guard refuses the whole move: nothing is dispatched (no hop to
// the dry part of the route), the caller sees MOVE_FAIL_MAGMA, and the same
// destination is refused from memory for kMagmaRefusalSeconds: from anywhere
// for an end point in magma (`origin` null), from the same origin cell only
// for a route into magma.
static void RefuseMagmaMove(Player* bot, LastMovement& lastMove, const WorldPosition& endPos, const WorldPosition& magmaAt,
    const WorldPosition* origin, const char* what)
{
    std::int64_t const now = static_cast<std::int64_t>(time(nullptr));
    lastMove.magmaRefusal = origin
        ? ai::MagmaRouteRefusalFor(endPos.GetMapId(), endPos.getX(), endPos.getY(), endPos.getZ(),
              origin->getX(), origin->getY(), origin->getZ(), now)
        : ai::MagmaRefusalFor(endPos.GetMapId(), endPos.getX(), endPos.getY(), endPos.getZ(), now);
    lastMove.moveFailReason = MOVE_FAIL_MAGMA;
    LogMagmaRefusal(bot, lastMove, magmaAt, what);
}

// The magma verdict for ONE point a dispatch is about to send the core to,
// the one-point legs included: the same lowered-z check DispatchMovement's
// waypoint loop runs per point (ai::MagmaAtMoveZ at the z the core's own clamp
// will move the bot to). Round 6's policy applies: a dry navmesh floor more
// than kMagmaDryFloorAboveYd over the clamp reroutes the point there, anything
// else writes the MagmaRefuse row and refuses the whole move before a
// generator exists. A bot already standing in lava keeps walking its own
// footing (kMagmaWalkOutYd) so the guard cannot trap it. `z` is rewritten on a
// reroute; the caller dispatches nothing on false.
static bool DispatchPointMagmaChecked(Player* bot, LastMovement& lastMove, float& x, float& y, float& z,
    const char* site)
{
    if (!ai::MagmaGuardApplies(bot->GetMap()->IsDungeon()) || bot->GetTransport())
        return true;
    ai::MagmaMoveProbe const move = ai::MagmaAtMoveZ(bot, x, y, z);
    if (!move.moveInMagma)
        return true;
    ai::MagmaMoveZPlan const plan = ai::PlanMagmaMoveZ(true, move.moveInMagma, move.navmeshDry,
        move.navmeshZ, move.moveZ);
    if (plan == ai::MagmaMoveZPlan::KeepNavmeshZ)
    {
        z = move.navmeshZ;
        LogMagmaMoveZ(bot, lastMove, site, x, y, move);
        return true;
    }
    float const dx = x - bot->GetPositionX();
    float const dy = y - bot->GetPositionY();
    bool const walkingOut = WorldPosition(bot).isInMagma(bot->GetMap()->GetTerrain()) &&
        dx * dx + dy * dy <= kMagmaWalkOutYd * kMagmaWalkOutYd;
    LogMagmaMoveZ(bot, lastMove, walkingOut ? "walking out" : site, x, y, move);
    if (walkingOut)
    {
        z = move.moveZ;
        return true;
    }
    WorldPosition const magmaAt(bot->GetMapId(), x, y, move.moveZ);
    RefuseMagmaMove(bot, lastMove, magmaAt, magmaAt, nullptr, site);
    return false;
}

// The follow slot / chase goal of HoldFollowOutOfMagma and
// HoldChaseOutOfMagma: magma at the goal, or a route to it that walks into
// magma after dry ground. The goal is probed at the z the core will MOVE the
// bot to (ai::MagmaAtMoveZ: its UpdateAllowedPositionZ clamp), not at the
// unclamped z it was planned at: a slot over a thin floor above magma reads
// dry at the navmesh z and liquid level - 2, inside the lava, at the clamp
// (RFC first-bridge deaths 2026-11-14). `moveOut` carries that probe for the
// decision log. The route is the plain PathFinder (the core's, which excludes
// no liquid) sampled by the SAME guard MoveTo uses (RouteEntersMagma), so a
// hold stands exactly where a MoveTo to that spot would be refused; the
// guard's own rules are in ai::FollowSlotHolds. `magmaAt` is the goal's move
// point or the route's first magma point, for the log.
//
// The route calculation is the expensive half and runs only where magma can
// be (MagmaRouteCheckAllowed): a listed lava instance, or a map whose own
// liquid has answered magma before. Everywhere else the goal's probe stays
// (it is one clamp and one grid read, and it is what learns a map missing
// from the list), the path is skipped.
static bool SlotGoesIntoMagma(Player* bot, const WorldPosition& slot, WorldPosition& magmaAt,
    ai::MagmaMoveProbe* moveOut = nullptr)
{
    if (!ai::MagmaGuardApplies(bot->GetMap()->IsDungeon()))
        return false;
    ai::MagmaMoveProbe const move = ai::MagmaAtMoveZ(bot, slot.getX(), slot.getY(), slot.getZ());
    if (moveOut)
        *moveOut = move;
    if (move.moveInMagma)
    {
        NoteMagmaSeenOnMap(slot.GetMapId());
        magmaAt = WorldPosition(slot.GetMapId(), slot.getX(), slot.getY(), move.moveZ);
        return true;
    }
    bool const routeCheck = ai::MagmaRouteCheckAllowed(ai::MagmaMapLiquidListed(bot->GetMapId()),
        MagmaSeenOnMap(bot->GetMapId()));
    if (!routeCheck)
        return false;
    PathFinder path(bot);
    path.calculate(slot.getX(), slot.getY(), slot.getZ(), false);
    std::vector<WorldPosition> points;
    Movement::PointsArray const& meshPoints = path.getPath();
    points.reserve(meshPoints.size());
    for (Vector3 const& p : meshPoints)
        points.push_back(WorldPosition(slot.GetMapId(), p.x, p.y, p.z));
    if (points.size() < 2)
        return false;
    TravelPath route(std::move(points));
    return RouteEntersMagma(bot, WorldPosition(bot), route, magmaAt);
}

// A point the module can move a follower or chaser to instead of the core's
// sinking goal: (x, y) at the navmesh z the leader's own path uses, when that
// z is dry and the core's clamp there is either dry too or rescuable by the
// navmesh z (ai::PlanMagmaMoveZ: dry and more than kMagmaDryFloorAboveYd
// above the clamp). `out` is the point to dispatch; a navmesh z the move
// guard would refuse is no escape (false). One path calculation; the move
// dispatched to `out` plans its own route.
static bool DryNavmeshPoint(Player* bot, float x, float y, float zRef, WorldPosition& out)
{
    PathFinder path(bot);
    path.calculate(x, y, zRef, false);
    Movement::PointsArray const& points = path.getPath();
    if (points.size() < 2)
        return false;
    Vector3 const& end = points.back();
    ai::MagmaMoveProbe const move = ai::MagmaAtMoveZ(bot, end.x, end.y, end.z);
    if (!move.navmeshDry)
        return false;
    if (ai::PlanMagmaMoveZ(ai::MagmaGuardApplies(bot->GetMap()->IsDungeon()), move.moveInMagma,
            move.navmeshDry, move.navmeshZ, move.moveZ) == ai::MagmaMoveZPlan::Refuse)
        return false;
    out = WorldPosition(bot->GetMapId(), end.x, end.y, end.z);
    return true;
}

// Mounted follow spacing: the on-foot follow slot (FollowDistance 1.5 yd) is
// smaller than a mount model, so mounted companions parked on top of the
// master and each other after every ride. Out of combat and outside
// instances a mounted bot follows this much further out (mod-playerbots
// MovementAction::Follow also widens the follow distance for mounted bots).
static constexpr float kMountedFollowSpacing = 3.0f;

// Elevator boarding (issue #216): maximum 3D distance at which a bot may step
// directly onto the master's transport. Large enough to cover the gap between
// the shaft edge and a docked platform, small enough that the bot waits for it
// instead of teleporting across the shaft.
static constexpr float kTransportBoardDistance = 15.0f;

// "Move to loot" give-up watchdog: when navmesh pathing degrades to a direct spline
// (MovementAction::ResolveMovePath appends the end position), MoveTo reports success while the
// bot runs into the geometry, so a corpse behind a rock or on a ledge would be approached
// forever and the failure counter (which only sees !moved) would never fill. Anchor the bot's
// position per target; standing inside the radius for the whole timeout counts as a failed
// approach (three of those abandon the corpse, see LootObjectStack::NoteApproachFailure).
static constexpr float kLootApproachStuckRadius = 2.0f;  // yards
static constexpr time_t kLootApproachStuckTimeout = 5;   // seconds

void MovementAction::CreateWp(Player* wpOwner, float x, float y, float z, float o, uint32 entry, bool important)
{
    float dist = wpOwner->GetDistance(x, y, z);
    float delay = 1000.0f * dist / wpOwner->GetSpeed(MOVE_RUN) + sPlayerbotAIConfig.reactDelay;

    //if(!important)
    //    delay *= 0.25;

    Creature* wpCreature = wpOwner->SummonCreature(entry, x, y, z - 1, o, TEMPSPAWN_TIMED_DESPAWN, delay);
    if (!wpCreature)
        return;

    ai->AddAura(wpCreature, 246);

    if (!important)
        wpCreature->SetObjectScale(0.5f);
}

bool MovementAction::isPossible()
{
    return ai->CanMoveFor(this);
}

bool MovementAction::isUseful()
{
    return !ai->HasStrategy("stay", ai->GetState());
}

bool MovementAction::MoveNear(uint32 mapId, float x, float y, float z, float distance)
{
    float angle = GetFollowAngle();
    return MoveTo(mapId, x + cos(angle) * distance, y + sin(angle) * distance, z);
}

// Puts the points of a path on the floor: the core sets each one half a yard above the walking map. The stairs and magma
// rules are in here, for the main walk (DispatchMovement) and the short one (LaunchLandWalk, AiPlayerbot.LandWalkFloor).
// False: a point would sink into magma. With `refuse` that is the whole move's answer, logged and remembered; without it
// nothing is remembered and the caller goes by a path of its own (`pointPath` is then changed up to that point); a point
// kept over magma still writes its line. Without it a point in shallow water also stays on the ground, not under it.
// AiPlayerbot.PathFloorLookUpYd below 2 takes no floor from higher above the point than that (PathFloorLookPolicy.h).
// AiPlayerbot.PathFloorMaxUpYd: a floor found farther above the point than this is not taken, the point stays where it is.
static bool PutPathOnFloor(Player* bot, LastMovement& dispatchMove, std::vector<G3D::Vector3>& pointPath, bool refuse,
    LandWalkFloor::Points& done)
{
    // Hoisted for the magma floor guard below: the loop runs per path
    // point, the two liquid lookups only on a lowered point.
    TerrainInfo const* dispatchTerrain = bot->GetMap()->GetTerrain();
    bool const dispatchMagmaGuard = ai::MagmaGuardApplies(bot->GetMap()->IsDungeon());
    bool botMagmaChecked = false;
    bool botInMagma = false;
    float const lookUp = PathFloorLook::UpYd().load(std::memory_order_relaxed);
    bool const ownLook = lookUp < PathFloorLook::kCoreUpYd && !bot->GetTransport();
    bool const swims = ownLook && !bot->HasAuraType(SPELL_AURA_WATER_WALK);
    float const maxUp = PathFloorLook::MaxUpYd().load(std::memory_order_relaxed);
    PathFloorLook::PathCount lookCount(PathFloorLook::Counters());

    for (auto& p : pointPath)
    {
        if (bot->GetTransport())
            bot->GetTransport()->CalculatePassengerPosition(p.x, p.y, p.z);
        float const navmeshZ = p.z;
        ++done.all;
        ++lookCount.points;
        PathFloorLook::Answer look;
        if (ownLook)
        {
            // The core's own two steps (UpdateAllowedPositionZ), with the ground it found.
            float coreGround = navmeshZ;
            float const coreMaxZ = dispatchTerrain->GetWaterOrGroundLevel(p.x, p.y, navmeshZ, &coreGround, swims);
            look = PathFloorLook::Look(navmeshZ, lookUp, coreMaxZ, coreGround,
                [&] { return dispatchTerrain->GetHeightStatic(p.x, p.y, navmeshZ, false); },
                [&](float startZ, float dist)
                {
                    return VMAP::VMapFactory::createOrGetVMapManager()->getHeight(bot->GetMapId(), p.x, p.y, startZ, dist);
                },
                [&](float floorZ)
                {
                    GridMapLiquidData liquid;
                    if (!dispatchTerrain->getLiquidStatus(p.x, p.y, floorZ, MAP_ALL_LIQUIDS, &liquid))
                        return floorZ;
                    return swims ? liquid.level - 2.0f : liquid.level;
                });
            p.z = look.z;
            lookCount.Note(look);
        }
        else
            bot->UpdateAllowedPositionZ(p.x, p.y, p.z);
        // Under a wall in a hill the answer is the hill's surface. In dungeons it is only counted: a point in magma has to be
        // lifted out as before, and so far under the ground the core knows no liquid, so such a point can't be told apart.
        if (PathFloorLook::FarUp(navmeshZ, p.z, maxUp))
        {
            float const farZ = p.z;
            bool const keep = maxUp > 0.0f && !dispatchMagmaGuard;
            if (keep)
                p.z = navmeshZ;
            lookCount.NoteFarUp(farZ - navmeshZ, keep);
            if (PathFloorLook::TakeFarUpLine())
                TB_LOG_BASIC("TortoiseBots: path point far under its floor: %s map %u at %.1f %.1f %.1f, floor %.1f, kept down %u, %s walk",
                    bot->GetName(), bot->GetMapId(), p.x, p.y, navmeshZ, farZ, uint32(keep), refuse ? "main" : "short");
        }
        // ORIGINAL clamp, before either restore path below: the magma/slime
        // classification must see what the core produced, not what the
        // stair workaround already restored.
        float const clampedZ = p.z;
        bool const magmaFloorLowered = clampedZ < navmeshZ;
        // Cheap first: the clamped point's liquid status is usually dry, so
        // it gates the navmesh lookup and the vmap query behind it. Both
        // WorldPosition overloads are null-terrain safe.
        bool magmaFloorClampedWet = false;
        bool magmaFloorClampedMagma = false;
        bool magmaFloorNavmeshWet = false;
        if (!bot->GetTransport() && magmaFloorLowered && dispatchMagmaGuard)
        {
            bool const clampedMagma =
                WorldPosition(bot->GetMapId(), p.x, p.y, clampedZ).isInMagma(dispatchTerrain);
            bool const clampedSlime = !clampedMagma &&
                WorldPosition(bot->GetMapId(), p.x, p.y, clampedZ).isInSlime(dispatchTerrain);
            if (clampedMagma || clampedSlime)
            {
                magmaFloorClampedWet = true;
                magmaFloorClampedMagma = clampedMagma;
                magmaFloorNavmeshWet =
                    WorldPosition(bot->GetMapId(), p.x, p.y, navmeshZ).isInMagma(dispatchTerrain);
            }
        }
        // Crypt stairs (issue #217): a 3D navmesh waypoint carries the true
        // floor elevation. UpdateAllowedPositionZ re-derives the floor with a
        // downward raycast; when that ray starts underneath an uphill step it
        // misses the structure and the waypoint is clamped to the
        // subterranean terrain fallback - the bot then walks through the
        // floor. Keep the navmesh elevation on a big dry drop only: a big
        // drop into magma/slime (an unconfirmed polygon over a hole or an
        // open liquid pool) needs the confirmed-floor path below instead.
        bool const stairRestore = ai::KeepStairNavmeshZ(magmaFloorLowered,
            navmeshZ - clampedZ > kMaxWaypointDrop, magmaFloorClampedWet);
        if (stairRestore)
        {
            p.z = navmeshZ;
            ++done.tooBig;
        }
        // Thin floor over magma (specs/dmr-step453.md Fix B): over a WMO
        // magma bed under a floor the core's GetWaterOrGroundLevel answers
        // liquid level - 2 (swim=true, LIQUID_MAP_ABOVE_WATER), inside the
        // magma; the 2.35 yd drop there is under the stair limit above.
        // Keep the navmesh floor only when the core's COLLISION (vmap-only,
        // no .map terrain, no dynamic tree) height confirms a real floor at
        // the navmesh point: a dry navmesh z alone is no proof (bridged or
        // eroded point over a hole, or a polygon a little above open lava).
        // The vmap query runs only on the guard path that would otherwise
        // restore — small drops want it (the thin floor), big drops too
        // (the hole the stair path above refused to restore blindly).
        bool magmaFloorConfirmed = false;
        bool magmaFloorGuardFire = false;
        if (!bot->GetTransport() && magmaFloorLowered && dispatchMagmaGuard && magmaFloorClampedWet &&
            !magmaFloorNavmeshWet && !stairRestore)
        {
            // VMapManager2::getHeight is a pure vmap raycast down from
            // navmeshZ + 1.0 over 2.0 yd: it reaches a thin floor at the
            // navmesh point but not the lava bed or a deck far below/above.
            // VMAP_INVALID_HEIGHT_VALUE (IVMapManager.h) means no hit.
            float const collisionFloor = VMAP::VMapFactory::createOrGetVMapManager()->getHeight(
                bot->GetMapId(), p.x, p.y, navmeshZ + kMagmaFloorProbeAboveZ, kMagmaFloorSearchDistZ);
            magmaFloorConfirmed = collisionFloor > VMAP_INVALID_HEIGHT_VALUE &&
                fabs(collisionFloor - navmeshZ) <= kMagmaFloorWindowZ;
            magmaFloorGuardFire = ai::KeepNavmeshZOverMagma(dispatchMagmaGuard, magmaFloorLowered,
                true, false, magmaFloorConfirmed);
        }
        if (magmaFloorGuardFire)
        {
            p.z = navmeshZ;
            ++done.overMagma;
            time_t const now = time(nullptr);
            if (!dispatchMove.magmaLogAt || now - dispatchMove.magmaLogAt >= kMagmaLogSeconds)
            {
                dispatchMove.magmaLogAt = now;
                TB_LOG_DETAIL("TortoiseBots: %s: waypoint kept on the floor over magma at %.1f %.1f %.1f (clamp %.2f)",
                    bot->GetName(), p.x, p.y, navmeshZ, clampedZ);
            }
        }
        // The spline sends this z, and the core's clamp put it in the magma:
        // over a thin floor above liquid, UpdateAllowedPositionZ answers
        // liquid level - 2 (GetWaterOrGroundLevel, swim=true), while the
        // navmesh floor the leader walks is 2 yd up (RFC first-bridge deaths
        // 2026-11-14: the follower died at surface - 2). Send the dry navmesh
        // z when it is above the clamp (the floor the leader uses), and
        // refuse the whole move otherwise: never launch a spline into lava.
        bool const magmaMoveSinks = magmaFloorClampedMagma && !stairRestore && !magmaFloorGuardFire;
        if (magmaMoveSinks && dispatchMagmaGuard)
        {
            ai::MagmaMoveProbe move;
            move.navmeshZ = navmeshZ;
            move.moveZ = clampedZ;
            move.moveInMagma = true;
            move.navmeshDry = !magmaFloorNavmeshWet;
            move.navmeshOverrides = move.navmeshDry &&
                navmeshZ - clampedZ > ai::kMagmaDryFloorAboveYd;
            ai::MagmaMoveZPlan const plan = ai::PlanMagmaMoveZ(true, move.moveInMagma,
                move.navmeshDry, move.navmeshZ, move.moveZ);
            if (plan == ai::MagmaMoveZPlan::KeepNavmeshZ)
            {
                p.z = navmeshZ;
                ++done.overMagma;
                LogMagmaMoveZ(bot, dispatchMove, "clamped waypoint", p.x, p.y, move);
            }
            else
            {
                // A bot already standing in lava walks out: the route's first
                // points are wet because it walks them, and refusing them
                // would trap it there. Only points away from its own spot
                // (the ones it would newly walk into) are refused.
                if (!botMagmaChecked)
                {
                    botMagmaChecked = true;
                    botInMagma = WorldPosition(bot).isInMagma(dispatchTerrain);
                }
                float const dx = p.x - bot->GetPositionX();
                float const dy = p.y - bot->GetPositionY();
                bool const walkingOut = botInMagma &&
                    dx * dx + dy * dy <= kMagmaWalkOutYd * kMagmaWalkOutYd;
                if (!walkingOut && !refuse)
                    return false;
                LogMagmaMoveZ(bot, dispatchMove, walkingOut ? "walking out" : "clamped waypoint", p.x, p.y, move);
                if (!walkingOut)
                {
                    WorldPosition const magmaAt(bot->GetMapId(), p.x, p.y, clampedZ);
                    RefuseMagmaMove(bot, dispatchMove, magmaAt, magmaAt, nullptr, "clamped waypoint");
                    // The route is checked whole before any generator exists,
                    // so a refused waypoint launches nothing at all.
                    return false;
                }
            }
        }
        if (!refuse && !bot->GetTransport() && p.z < navmeshZ && !magmaFloorClampedWet)
        {
            // With a search of its own that floor counts: asked again, the core would answer the one above.
            float groundZ = ownLook ? look.ground : p.z;
            if (!ownLook)
                dispatchTerrain->GetWaterOrGroundLevel(p.x, p.y, navmeshZ, &groundZ, true);
            float const onGround = LandWalkFloor::OutOfTheGround(p.z, navmeshZ, groundZ);
            if (onGround > p.z)
            {
                p.z = onGround;
                ++done.shallow;
            }
        }
        // Counted for the main walk, which still takes the core's answer in shallow water.
        if (refuse && !bot->GetTransport() && navmeshZ - p.z > LandWalkFloor::kLookYd && !magmaFloorClampedWet)
        {
            float groundZ = ownLook ? look.ground : p.z;
            // The count wants the swimmer's height; for a bot that walks on water, maxZ is the surface itself.
            float const coreZ = ownLook ? (swims ? look.maxZ : look.maxZ - LandWalkFloor::kSwimYd) :
                dispatchTerrain->GetWaterOrGroundLevel(p.x, p.y, navmeshZ, &groundZ, true);
            LandWalkFloor::Under const under = LandWalkFloor::UnderTheGround(p.z, coreZ, navmeshZ, groundZ);
            done.underShallow += under == LandWalkFloor::kUnderShallow;
            done.underFloor += under == LandWalkFloor::kUnderFloor;
        }
        if (p.z < navmeshZ)
            ++done.lowered;
        if (bot->GetTransport())
            bot->GetTransport()->CalculatePassengerOffset(p.x, p.y, p.z);
    }
    return true;
}

// A short walk that never leaves the navmesh: the path comes from the same
// query the routes use (steep ground excluded, stairs allowed), and with no
// real path the bot does not move. The point generator under the spline only
// marks a walk in flight and re-paths in the core when the bot's speed changes.
bool MovementAction::LaunchLandWalk(Player* bot, const WorldPosition& endPos, bool walk, uint32* pathTypeOut)
{
    WorldPosition botPos(bot);
    std::vector<WorldPosition> path = endPos.getPathStepFrom(botPos, bot);
    uint32 const type = WorldPosition::LastPathStepType();
    if (pathTypeOut)
        *pathTypeOut = type;
    if (path.size() < 2)
        return false;
    WorldPosition const& reached = path.back();
    if (ai::ClassifyLandPath(type, botPos.getX(), botPos.getY(), botPos.getZ(),
            reached.getX(), reached.getY(), reached.getZ(), endPos.getX(), endPos.getY(), endPos.getZ()) !=
        ai::LandWalkVerdict::Walk)
        return false;

    // `reached` is the point the core generator walks to, and the checked
    // step can resolve somewhere other than the asked point: it takes the
    // same magma verdict as every other launch, before the generator exists.
    PlayerbotAI* const botAi = PlayerbotAIStorage::Instance().GetAI(bot);
    if (!botAi || !botAi->GetAiObjectContext())
        return false;
    float reachedX = reached.getX();
    float reachedY = reached.getY();
    float reachedZ = reached.getZ();
    LastMovement& lastMove = botAi->GetAiObjectContext()->GetValue<LastMovement&>("last movement")->Get();
    if (!DispatchPointMagmaChecked(bot, lastMove, reachedX, reachedY, reachedZ, "land walk"))
        return false;

    std::vector<G3D::Vector3> pointPath = WorldPosition().toPointsArray(path);
    LandWalkFloor::Stats& floorStats = LandWalkFloor::Counters();
    LandWalkFloor::Add(floorStats.walks);
    if (LandWalkFloor::On().load(std::memory_order_relaxed))
    {
        std::vector<G3D::Vector3> onFloor = pointPath;
        LandWalkFloor::Points floorPoints;
        if (PutPathOnFloor(bot, lastMove, onFloor, false, floorPoints))
        {
            pointPath = std::move(onFloor);
            reachedZ = pointPath.back().z;
        }
        else // a point over magma: the end was checked above, so the walk goes as it does without the setting
            LandWalkFloor::Add(floorStats.asBefore);
        LandWalkFloor::CountPath(floorStats, floorPoints);
    }

    bot->GetMotionMaster()->MovePoint(endPos.GetMapId(), reachedX, reachedY, reachedZ,
        (walk ? MOVE_WALK_MODE : MOVE_RUN_MODE) | MOVE_PATHFINDING);
    uint32 const firstId = bot->movespline->GetId();
    Movement::MoveSplineInit init(*bot, "LandWalk");
    init.MovebyPath(pointPath);
    init.SetWalk(walk);
    init.Launch();
    lastMove.floorMark.Walk(LandWalkFloor::kLand, firstId, bot->movespline->GetId(), pointPath.back().x, pointPath.back().y, pointPath.back().z);
    return true;
}

bool MovementAction::StopReachInRange(PlayerbotAI* ai, Unit* target, float range, bool moving)
{
    Player* const bot = ai->GetBot();
    // The distance first: the sight check is the dear part.
    if (!RangedApproachInPosition(bot->GetDistance(target), range, true) || !bot->IsWithinLOSInMap(target, true))
        return false;
    if (moving)
        ai->StopMoving();
    return true;
}

void MovementAction::StopCasterInRange(PlayerbotAI* ai, LastMovement& lastMove)
{
    std::uint32_t const mode = CasterStop::Mode().load(std::memory_order_relaxed);
    Player* const bot = ai->GetBot();
    if (!mode || lastMove.chase.range <= ATTACK_DISTANCE || !CasterStop::AppliesTo(mode, bot->GetGUIDLow()))
        return;
    if (!bot->IsAlive() || !sServerFacade.IsInCombat(bot))
        return;
    // A cast is refused by the movement flag, and the core's own mark can be gone before it: either one is running.
    if (bot->IsStopped() && !bot->m_movementInfo.HasMovementFlag(MOVEFLAG_MASK_MOVING))
        return;
    // Only the chase itself: a flee, a jump, a knockback, a walk to a point each run a move of their own.
    MotionMaster const* const motion = bot->GetMotionMaster();
    if (motion->GetCurrentMovementGeneratorType() != CHASE_MOTION_TYPE)
        return;
    if (ai->IsJumping() || bot->m_movementInfo.HasMovementFlag(MOVEFLAG_JUMPING | MOVEFLAG_FALLINGFAR) ||
        bot->GetTransport() || bot->IsTaxiFlying())
        return;
    Unit* const target = ai->GetAiObjectContext()->GetValue<Unit*>("current target")->Get();
    if (!target || !lastMove.chase.Runs(motion->GetCurrent(), target->GetObjectGuid().GetRawValue()) ||
        !sServerFacade.IsAlive(target) || sServerFacade.IsFriendlyTo(bot, target)) // a neutral beast is prey too
        return;
    if (!ai->IsRanged(bot) && !PlayerbotAI::IsHeal(bot))
        return;
    if (StopReachInRange(ai, target, lastMove.chase.range, true))
    {
        lastMove.chase = CasterStop::Chase();
        TortoiseBots::CasterMoveStuckLog::NoteStop(bot);
    }
}

// Counts each stop of a bot on land once, by the walk that brought it there, and names those that end above the floor.
// A stop in shallow water, or under a bridge or dock, is counted apart, and named when the bot is under the ground there.
void MovementAction::NoteFloorAtRest(Player* bot, LastMovement& lastMove)
{
    if (!lastMove.floorMark.NewStop(bot->movespline->GetId(), bot->movespline->Finalized()))
        return;
    if (!bot->IsAlive() || bot->IsFlying() || bot->IsTaxiFlying() || bot->GetTransport())
        return;
    float const x = bot->GetPositionX(), y = bot->GetPositionY(), z = bot->GetPositionZ();
    if (bot->IsInWater() || bot->IsUnderwater() || bot->HasMovementFlag(MOVEFLAG_SWIMMING))
    {
        TerrainInfo const* const terrain = bot->GetMap()->GetTerrain();
        float groundZ = z;
        float coreZ = terrain->GetWaterOrGroundLevel(x, y, z, &groundZ, true);
        if (LandWalkFloor::LookAgain(z, coreZ, groundZ))
        {
            float deckZ = groundZ;
            float const deckCoreZ = terrain->GetWaterOrGroundLevel(x, y, z + LandWalkFloor::kLookAgainYd, &deckZ, true);
            if (LandWalkFloor::UnderTheGround(z, deckCoreZ, z, deckZ) == LandWalkFloor::kUnderFloor)
            {
                groundZ = deckZ;
                coreZ = deckCoreZ;
            }
        }
        if (LandWalkFloor::CountWaterStop(LandWalkFloor::Counters(), z, coreZ, groundZ) &&
            lastMove.floorMark.LineDue(WorldTimer::getMSTime()))
            TB_LOG_DETAIL("TortoiseBots: stopped under the ground bot=%s walk=%s under=%.2f depth=%.2f at=map %u (%.1f %.1f %.1f)",
                bot->GetName(), LandWalkFloor::Name(lastMove.floorMark.From(bot->movespline->GetId(), x, y)), groundZ - z,
                coreZ + LandWalkFloor::kSwimYd - groundZ, bot->GetMapId(), x, y, z);
        return;
    }
    float floorZ = z;
    bot->UpdateAllowedPositionZ(x, y, floorZ);
    if (z - floorZ >= LandWalkFloor::kHighYd)
    {
        // On a floor over water that answer is 2 yd under the surface: the floor itself counts.
        float groundZ = floorZ;
        bot->GetMap()->GetTerrain()->GetWaterOrGroundLevel(x, y, z, &groundZ, true);
        floorZ = LandWalkFloor::OutOfTheGround(floorZ, z, groundZ);
    }
    // Where it stands, not where the path should have ended: a stopped path keeps its old end.
    LandWalkFloor::Stop const stop = lastMove.floorMark.From(bot->movespline->GetId(), x, y);
    if (LandWalkFloor::Lines().load(std::memory_order_relaxed))
    {
        G3D::Vector3 const pathEnd = bot->movespline->FinalDestination();
        LandWalkFloor::Mark const& own = lastMove.floorMark;
        char const* const by = bot->movespline->GetMovementOrigin();
        TB_LOG_BASIC("TortoiseBots: stop on land bot=%s walk=%s over=%.2f at=map %u (%.2f %.2f %.2f) path %u by=%s end=(%.2f %.2f %.2f) own path %u end=(%.2f %.2f %.2f)",
            bot->GetName(), LandWalkFloor::Name(stop), z - floorZ, bot->GetMapId(), x, y, z, bot->movespline->GetId(),
            by && *by ? by : "-", pathEnd.x, pathEnd.y, pathEnd.z, own.spline, own.x, own.y, own.z);
    }
    if (LandWalkFloor::CountStop(LandWalkFloor::Counters(), stop, z - floorZ) &&
        lastMove.floorMark.LineDue(WorldTimer::getMSTime()))
        TB_LOG_DETAIL("TortoiseBots: stopped above the floor bot=%s walk=%s over=%.2f at=map %u (%.1f %.1f %.1f)",
            bot->GetName(), LandWalkFloor::Name(stop), z - floorZ, bot->GetMapId(), x, y, z);
}

bool ai::LaunchLiftCrossing(Player* bot, float x, float y, float z)
{
    PlayerbotAI* const botAi = PlayerbotAIStorage::Instance().GetAI(bot);
    if (!botAi || !botAi->GetAiObjectContext() || !botAi->CanMove() || !bot->IsAlive() || bot->IsFlying() ||
        bot->IsTaxiFlying() || bot->GetTransport())
        return false;
    LastMovement& lastMove = botAi->GetAiObjectContext()->GetValue<LastMovement&>("last movement")->Get();
    if (!DispatchPointMagmaChecked(bot, lastMove, x, y, z, "lift crossing"))
        return false;
    // No MOVE_PATHFINDING: one straight line, the car and the door stand at the same height.
    bot->GetMotionMaster()->MovePoint(bot->GetMapId(), x, y, z, MOVE_RUN_MODE);
    return true;
}

// Water, transports, flight and ghosts keep their own movement.
bool MovementAction::WalkChecked(const WorldPosition& endPos, bool walk)
{
    if (!ai->CanMove() || !endPos.isValid() || endPos.GetMapId() != bot->GetMapId() ||
        bot->IsFlying() || bot->IsTaxiFlying() || bot->GetTransport() || !bot->IsAlive() ||
        bot->IsInWater() || bot->IsUnderwater() || bot->HasMovementFlag(MOVEFLAG_SWIMMING) ||
        sServerFacade.IsUnderwater(bot))
    {
        AI_VALUE(LastMovement&, "last movement").moveNote = ai::MoveNote::WalkBlocked;
        return false;
    }

    WorldPosition botPos(bot);
    if (botPos.distance(endPos) < sPlayerbotAIConfig.targetPosRecalcDistance)
    {
        AI_VALUE(LastMovement&, "last movement").moveNote = ai::MoveNote::WalkNear;
        return false;
    }

    uint32 type = 0;
    if (!LaunchLandWalk(bot, endPos, walk, &type))
    {
        AI_VALUE(LastMovement&, "last movement").moveFailReason = MOVE_FAIL_NO_LAND_PATH;
        AI_VALUE(LastMovement&, "last movement").movePathType = type;
        return false;
    }
    WaitForReach(botPos.distance(endPos));
    return true;
}


bool MovementAction::MoveNear(WorldObject* target, float distance, uint64 limitUs)
{
    if (!target)
        return false;
    uint64 const startUs = limitUs ? ai::slowturn::NowUs() : 0;

#ifdef MANGOS
    distance += target->getObjectBoundingRadius();
#endif

    float x = target->getPositionX();
    float y = target->getPositionY();
    float z = target->getPositionZ();
    float followAngle = GetFollowAngle();
    for (float angle = followAngle; angle <= followAngle + 2 * M_PI; angle += M_PI_F / 4.0f)
    {
#ifdef CMANGOS
        float dist = distance + target->GetObjectBoundingRadius();
        target->GetNearPoint(bot, x, y, z, bot->GetObjectBoundingRadius(), std::min(dist, ai->GetRange("follow")), angle);
#endif
#ifdef MANGOS
        float x = target->getPositionX() + cos(angle) * distance,
             y = target->getPositionY()+ sin(angle) * distance,
             z = target->getPositionZ();
#endif
        if (!bot->IsWithinLOS(x, y, z + bot->GetCollisionHeight(), true))
            continue;
        bool moved = MoveTo(target->GetMapId(), x, y, z);
        if (moved)
            return true;
        if (limitUs && ai::slowturn::NowUs() - startUs >= limitUs)
            return false;
    }

    //ai->TellError("All paths not in LOS");
    return false;
}

bool MovementAction::FlyDirect(const WorldPosition &startPosition, const WorldPosition &endPosition, WorldPosition& movePosition, TravelPath movePath)
{
    //Fly directly.
    return false;
}

bool MovementAction::UseTaxi(PlayerbotAI* ai, uint32 entry, bool needNpc)
{
    AiObjectContext* context = ai->GetAiObjectContext();
    Player* bot = ai->GetBot();

    TaxiPathEntry const* tEntry = sTaxiPathStore.LookupEntry(entry);

    if (!tEntry)
        return false;

    Creature* unit = nullptr;

    if (needNpc)
    {
        std::list<ObjectGuid> npcs = AI_VALUE(std::list<ObjectGuid>, "nearest npcs");
        for (std::list<ObjectGuid>::iterator i = npcs.begin(); i != npcs.end(); i++)
        {
            unit = bot->GetNPCIfCanInteractWith(*i, UNIT_NPC_FLAG_FLIGHTMASTER);
            if (unit)
                break;
        }

        if (!unit)
        {
            return false;
        }

        if (unit && !bot->GetTaxi().IsTaximaskNodeKnown(tEntry->from))
        {
            bot->GetSession()->SendLearnNewTaxiNode(unit);

            unit->SetFacingTo(unit->GetAngle(bot));
        }
    }

    uint32 botMoney = bot->GetMoney();
    if (ai->HasCheat(BotCheatMask::gold) || ai->HasCheat(BotCheatMask::taxi))
    {
        bot->SetMoney(botMoney + tEntry->price);
    }

    bot->CleanupFlagsOnTaxiPathFinished();

    ai->Unmount();

    bool goTaxi = ai::BotTaxiRouteAllowed({ tEntry->from, tEntry->to }) && bot->ActivateTaxiPathTo({tEntry->from, tEntry->to}, unit, 1);

    if (goTaxi)
        ai::BotInstantFlightFinish(bot, {tEntry->from, tEntry->to});
    else
        bot->SetMoney(botMoney);

    return goTaxi;
}

bool MovementAction::MoveOnTransport(PlayerbotAI* ai, GenericTransport* transport, bool doTeleport)
{
    AiObjectContext* context = ai->GetAiObjectContext();
    Player* bot = ai->GetBot();
    WorldPosition botPos(bot);

    uint32 radius = 20;

    GenericTransport* botTrans = bot->GetTransport();

    std::vector<WorldPosition> path;

    WorldPosition transPos = botPos.RandomPointOnTrans(transport, 20.0f, doTeleport ? nullptr : bot, path);

    if (!transPos)
        return false;

    if (doTeleport)
    {
        bot->GetMap()->PlayerRelocation(bot, transPos.getX(), transPos.getY(), transPos.getZ(), bot->getOrientation());
        transport->AddPassenger(bot);
        // Boarding is the one leg of travel nothing recorded. setNewTarget writes an
        // event for every destination a bot picks - taker, giver, objective - but the
        // vessel it needs to get there was invisible in the log, so "do bots use boats
        // at all" could only be argued, never counted. It fires once per boarding, so
        // it costs nothing next to the rest of bot_events.csv.
        sPlayerbotAIConfig.logEvent(ai, "BoardTransport", transport->GetName(), std::to_string(transport->GetEntry()));
        bot->SendHeartBeat();
        return true;
    }

    bot->SetTransport(botTrans);

    if (path.empty())
    {
        path = WorldPosition(transport).GetPathStepFrom(botPos, bot);

        if (path.empty())
            return false;
    }
    else
    {
        transport->AddPassenger(bot);
        sPlayerbotAIConfig.logEvent(ai, "BoardTransport", transport->GetName(), std::to_string(transport->GetEntry()));

        ai->StopMoving();

        if (!bot->GetMotionMaster()->empty())
            if (MovementGenerator* movgen = bot->GetMotionMaster()->top())
                movgen->Interrupt(*bot);

        bot->SendHeartBeat();

        if (!bot->GetMotionMaster()->empty())
            if (MovementGenerator* movgen = bot->GetMotionMaster()->top())
                movgen->Reset(*bot);
    }

    if (ai->HasStrategy("debug move", BotState::BOT_STATE_NON_COMBAT))
    {
        for (auto& p : path)
        {
            Creature* wpCreature = bot->SummonCreature(2334, p.getX(), p.getY(), p.getZ(), 0, TEMPSPAWN_TIMED_DESPAWN, 10000.0f);
            if (!wpCreature)
                continue;

            transport->AddPassenger(wpCreature);

            wpCreature->NearTeleportTo(p.getX(), p.getY(), p.getZ(), wpCreature->getOrientation());

            ai->AddAura(wpCreature, 246);

            if (p == path.back())
                ai->AddAura(wpCreature, 1130);
        }
    }

    bot->GetMotionMaster()->Clear();

    std::vector<G3D::Vector3> pointPath = transPos.toPointsArray(path);
    Movement::MoveSplineInit init(*bot, "MoveOnTransport");
    init.MovebyPath(pointPath);
    init.SetTransport(transport->GetGUIDLow());
    init.Launch();

    return true;
}

bool MovementAction::MoveOffTransport(PlayerbotAI* ai, WorldPosition exitPos, bool doTeleport)
{
    AiObjectContext* context = ai->GetAiObjectContext();
    Player* bot = ai->GetBot();
    WorldPosition botPos(bot);

    if (!bot->GetTransport())
    {
        return false;
    }

    GenericTransport* transport = bot->GetTransport();

    transport->RemovePassenger(bot);

    if (doTeleport)
    {
        bot->TeleportTo(exitPos.GetMapId(), exitPos.getX(), exitPos.getY(), exitPos.getZ(), exitPos.getO(), 0);
        return true;
    }

    bot->NearTeleportTo(bot->m_movementInfo.pos.x, bot->m_movementInfo.pos.y, bot->m_movementInfo.pos.z, bot->m_movementInfo.pos.o);

    std::vector<WorldPosition> path = WorldPosition(bot).GetPathStepFrom(exitPos, bot, false);

    if (path.empty())
    {
        return false;
    }

    if (exitPos.sqDistance(path.back()) > 5.0f)
    {
        return false;
    }

    bot->GetMotionMaster()->Clear();

    std::vector<G3D::Vector3> pointPath = exitPos.toPointsArray(path);
    Movement::MoveSplineInit init(*bot, "MoveOffTransport");
    init.MovebyPath(pointPath);
    init.Launch();

    return true;
}

bool MovementAction::UseTransport(PlayerbotAI* ai, uint32 entry, WorldPosition dockPosition, WorldPosition exitPosition, bool doTeleport)
{
    AiObjectContext* context = ai->GetAiObjectContext();
    Player* bot = ai->GetBot();
    WorldPosition botPos(bot);

    GenericTransport* transport = bot->GetTransport();

    if (transport)
    {
        GameObjectInfo const* data = sGOStorage.LookupEntry<GameObjectInfo>(transport->GetEntry());
        std::string transportName = transport->GetName();
        if (transportName.empty())
            transportName = data->name;

        if (dockPosition.mapId == bot->GetMapId() && dockPosition.sqDistance2d(transport) < INTERACTION_DISTANCE * INTERACTION_DISTANCE)
        {
            MoveOffTransport(ai, exitPosition, doTeleport);
            ai->TellDebug(ai->GetMaster(), "Leaving transport " + transportName, "debug move");
            return true;
        }

        if (urand(0, 50))
            MoveOnTransport(ai, transport, doTeleport);

        ai->TellDebug(ai->GetMaster(), "Waiting ontop of transport " + transportName + " at " + std::to_string((uint32)dockPosition.fDist(transport)) + "y from docking.", "debug move");

        return false;
    }

    float minDist = 0;

    std::string transportName;

    for (auto& trans : dockPosition.GetTransports(entry))
    {
        float distance = dockPosition.sqDistance2d(trans);

        if (minDist && distance > minDist)
            continue;

        transport = trans;
        minDist = distance;

        GameObjectInfo const* data = sGOStorage.LookupEntry<GameObjectInfo>(transport->GetEntry());
        transportName = transport->GetName();
        if (transportName.empty())
            transportName = data->name;
    }

    if (transport && dockPosition.mapId == bot->GetMapId() && dockPosition.sqDistance2d(transport) < INTERACTION_DISTANCE * INTERACTION_DISTANCE)
    {
        MoveOnTransport(ai, transport, doTeleport);

        return true;
    }

    if (transportName.empty())
        ai->TellDebug(ai->GetMaster(), "Waiting for transport on different map.", "debug move");
    else
        ai->TellDebug(ai->GetMaster(), "Waiting for transport " + std::string(transportName) + " at " + std::to_string((uint32)sqrt(minDist)) + "y from docking.", "debug move");

    return false;
}

// A remembered path whose next step is this far from the bot was built before something else
// moved the bot (a walk-test, random, level-fitting or summon teleport): following it would
// teleport the bot back. Measured 2026-12-15 (30,738 hops): 99.6% under 200 yd, with a cluster
// at 155-160 yd from the step cap; the rest reached 939 yd.
static constexpr float kMinimalMoveStalePathYards = 200.0f;
// After a teleport that was not the path's own hop, a next step farther than this is stale (the bot was moved off its
// walk). A fresh path starts beside the bot, so it is kept. Deadmines 2026-12-17: summoned bots hopped back 132 yd.
static constexpr float kMinimalMoveForeignTeleportYards = 50.0f;
// The bot counts as standing on its own last hop within this (2D).
static constexpr float kMinimalMoveOwnHopYards = 10.0f;
static std::atomic<uint32> sStalePathsDropped{ 0 };
static std::mutex sStalePathLogLock;
static uint32 sStalePathLineMs = 0;
// The foreign-teleport guard's drops (MinimalMove), for the load runs: thousands would mean own hops misread.
static std::atomic<uint32> sForeignTeleportPathsDropped{ 0 };
static uint32 sForeignTeleportLineMs = 0;

// AiPlayerbot.MinimalMoveHopCut (default 0; runtime/MinimalMoveHopPolicy.h). Read at most every 10 s.
static bool MinimalMoveHopCutOn()
{
    static std::atomic<uint32> readAt{ 0 };
    static std::atomic<bool> on{ false };
    uint32 const now = WorldTimer::getMSTime();
    uint32 const last = readAt.load();
    if (last && WorldTimer::getMSTimeDiff(last, now) < 10000)
        return on.load();
    readAt.store(now ? now : 1);
    std::string value;
    for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries("MinimalMoveHopCut"))
        if (entry.first == "AiPlayerbot.MinimalMoveHopCut")
            value = entry.second;
    bool const next = !value.empty() && value != "0";
    if (next != on.exchange(next) || !last)
        sLog.outString("TortoiseBots: run switch AiPlayerbot.MinimalMoveHopCut: %s", next ? "on" : "off");
    return next;
}

// AiPlayerbot.DungeonSafeDropYd (H6, default 0 = off; LedgeStepDownPolicy.h): the safe drop's height limit in
// yards (0-40). Read once at the first use (FindConfigEntries, then mangosd.conf), not a PlayerbotAIConfig member.
static float ReadDungeonSafeDropYd()
{
    std::string value;
    for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries("DungeonSafeDropYd"))
        if (entry.first == "AiPlayerbot.DungeonSafeDropYd")
            value = entry.second;
    if (value.empty())
        value = sConfig.GetStringDefault("AiPlayerbot.DungeonSafeDropYd", "0");
    float yd = value.empty() ? 0.0f : static_cast<float>(std::atof(value.c_str()));
    if (!(yd > 0.0f))
        yd = 0.0f;
    if (yd > kSafeDropMaxSettingYd)
        yd = kSafeDropMaxSettingYd;
    sLog.outString("TortoiseBots: run switch AiPlayerbot.DungeonSafeDropYd: %.1f (%s)", yd,
        yd > 0.0f ? "safe drop on" : "off, 8 yd ledge step-down");
    return yd;
}

static float DungeonSafeDropYd()
{
    // T4: read-only (magic static)
    static float const yd = ReadDungeonSafeDropYd();
    return yd;
}

// AiPlayerbot.AsyncMovePlan (move plan step 3, default 0 = off): 1 makes a travel move's long plan on the think
// pool (AiPlayerbot.ThinkThreads > 0, terrain preloaded) from a snapshot of the bot; the bot waits in place until it
// is done. Maps 0/1 and grounded bots only (TravelPlanSnapshot::Wanted). Read once at the first use
// (FindConfigEntries, then mangosd.conf), not a PlayerbotAIConfig member.
static int ReadAsyncMovePlanMode()
{
    std::string value;
    for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries("AsyncMovePlan"))
        if (entry.first == "AiPlayerbot.AsyncMovePlan")
            value = entry.second;
    if (value.empty())
        value = sConfig.GetStringDefault("AiPlayerbot.AsyncMovePlan", "0");
    int mode = value.empty() ? 0 : std::atoi(value.c_str());
    if (mode < 0 || mode > 1)
        mode = 0;
    sLog.outString("TortoiseBots: run switch AiPlayerbot.AsyncMovePlan: %d (%s)", mode,
        mode ? "travel move plans on the think pool" : "off");
    return mode;
}

static int AsyncMovePlanMode()
{
    // T4: read-only (magic static)
    static int const mode = ReadAsyncMovePlanMode();
    return mode;
}

namespace
{
    enum class AsyncPlanStep
    {
        Sync,      // plan in this turn, as before
        Pending,   // a pool plan is out: the bot waits in place this turn
        Installed, // a finished pool plan is in out
        Missed,    // inside AsyncMovePlanStep only: the pool plan is of no use; ask again or plan in this turn
    };

    // A finished plan may be up to kMaxReadyAgeUs old. What its route needs of the bot and can have changed since:
    // alive or dead, plannable (no transport, flight or taxi), and each hearthstone or class teleport on it (the last
    // with TravelPlanSnapshot::Take's own conditions).
    bool AsyncPlanStillFits(Player* bot, bool plannable, AsyncMovePlanSlot const& slot, TravelPath const& path)
    {
        if (bot->IsAlive() != slot.alive || !plannable)
            return false;
        PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot);
        uint32 checked = 0; // a teleport is two points with the same spell
        for (PathNodePoint const& step : path.GetPath())
        {
            if (step.type != PathNodeType::NODE_TELEPORT || !step.entry || step.entry == checked)
                continue;
            checked = step.entry;
            if (!ai)
                return false;
            AiObjectContext* context = ai->GetAiObjectContext();
            if (step.entry == 8690) // Hearthstone
            {
                if (!AI_VALUE2(bool, "action useful", "hearthstone") || AI_VALUE(WorldPosition, "home bind") != slot.homeBind)
                    return false;
            }
            else if (bot->IsInCombat() || !bot->HasSpell(step.entry) || !sServerFacade.IsSpellReady(bot, step.entry) ||
                !CarriesSpellReagents(bot, step.entry))
                return false;
        }
        return true;
    }

    bool RouteTouches(ai::navswap::Box const& box, TravelPath const& route)
    {
        std::vector<PathNodePoint> const& points = route.GetPath();
        for (size_t i = 0; i < points.size(); ++i)
        {
            WorldPosition const& a = points[i ? i - 1 : 0].point;
            WorldPosition const& b = points[i].point;
            if (ai::navswap::StepTouches(box, a.getMapId(), a.getX(), a.getY(), b.getMapId(), b.getX(), b.getY()))
                return true;
        }
        return false;
    }

    // After navmesh squares were replaced (core "mmaps reload"): the bot's kept routes over them are dropped, so its
    // next move plans again. One atomic read when nothing was replaced since the last look.
    void DropRoutesOverSwappedSquares(Player* bot, LastMovement& lastMove)
    {
        MMAP::NavMeshSwap const& swaps = MMAP::NavMeshSwap::Instance();
        uint32 const count = swaps.Count();
        if (lastMove.navSwapSeen == count)
            return;
        // Aboard (awake or asleep), or between two maps on the way, the route is what gets the bot off at its stop. The
        // look comes after the ride.
        if (bot->GetTransport() || bot->IsBeingTeleported())
            return;

        std::vector<MMAP::NavMeshSwap::DoneSwap> const& done = swaps.Done();
        bool dropPath = ai::navswap::MissedSome(count, lastMove.navSwapSeen, static_cast<uint32>(done.size()));
        bool dropStub = dropPath;
        bool dropPlan = dropPath;
        for (MMAP::NavMeshSwap::DoneSwap const& swap : done)
        {
            if (swap.number <= lastMove.navSwapSeen)
                continue;
            ai::navswap::Box const box{ swap.mapId, swap.minX, swap.maxX, swap.minY, swap.maxY };
            dropPath = dropPath || RouteTouches(box, lastMove.lastPath);
            dropStub = dropStub || RouteTouches(box, lastMove.routeCacheStub);
            // Where a plan on the pool leads is not known yet: any plan of that map is made again.
            dropPlan = dropPlan || (lastMove.asyncPlan &&
                (lastMove.asyncPlan->start.getMapId() == swap.mapId || lastMove.asyncPlan->end.getMapId() == swap.mapId));
        }
        lastMove.navSwapSeen = count;
        if (dropPath)
        {
            lastMove.lastPath.clear();
            lastMove.lastTransportEntry = 0; // WaitForTransport reads the route's first point while this is set
        }
        if (dropPath || dropStub) // the cache entry describes both
        {
            lastMove.routeCache = TravelRouteCacheEntry();
            lastMove.routeCacheStub.clear();
        }
        if (dropPlan)
            lastMove.asyncPlan.reset(); // a job still running finishes on its own; nobody reads it
    }

    // AiPlayerbot.AsyncMovePlan. With a plan out: drop it if the bot or the move changed, it is still not done after
    // kMaxWaitUs, it is done but older than kMaxReadyAgeUs or no longer fits the bot, or the pool dropped it (each
    // falls back to a plan in this turn); wait while it runs; use it when done.
    // With none out: launch one for a travel move (YieldScope) of the bot itself on maps 0/1.
    // why: the reason of a plan made now; a plan that was out on the pool brings back the one it was launched for.
    AsyncPlanStep AsyncMovePlanStep(Player* bot, bool moverIsBot, WorldPosition const& start, WorldPosition const& end,
        float maxDistChange, LastMovement& lastMove, TravelPath& out, char const*& why)
    {
        namespace ap = ai::asyncplan;
        if (!AsyncMovePlanMode() || !bot)
            return AsyncPlanStep::Sync;
        ap::Stats& stats = ap::TheStats();

        // AiPlayerbot.AsyncMovePlanRelaunch: a missed plan goes back to the pool (the launch below) this many times in
        // a row; only then, or with the setting at 0, does this turn plan the move itself.
        uint32 misses = 0;
        auto missed = [&lastMove, &stats, &misses]() -> bool
        {
            misses = lastMove.asyncPlan->misses;
            lastMove.asyncPlan.reset(); // a job still running finishes on its own; nobody reads it
            uint32 const relaunchMax = ap::RelaunchMax().load(std::memory_order_relaxed);
            if (ap::MayRelaunch(relaunchMax, misses))
            {
                ++misses;
                return true;
            }
            if (relaunchMax)
                stats.gaveUp.fetch_add(1, std::memory_order_relaxed);
            return false;
        };
        auto look = [&]() -> AsyncPlanStep
        {
            AsyncMovePlanSlot& slot = *lastMove.asyncPlan;
            uint64 const nowUs = TortoiseBots::GraphCache::NowUs();
            if (!slot.waitTurns) // the first look since the launch
                ap::NoteFirstLook(stats, ap::AgeUs(slot.launchedUs, nowUs));
            ap::InstallVerdict const verdict = ap::CheckInstall(
                slot.start.GetMapId(), slot.start.getX(), slot.start.getY(), slot.start.getZ(),
                slot.end.GetMapId(), slot.end.getX(), slot.end.getY(), slot.end.getZ(),
                start.GetMapId(), start.getX(), start.getY(), start.getZ(),
                end.GetMapId(), end.getX(), end.getY(), end.getZ(), maxDistChange);
            if (verdict != ap::InstallVerdict::Install)
            {
                stats.stale.fetch_add(1, std::memory_order_relaxed);
                return AsyncPlanStep::Missed;
            }

            bool const ready = slot.future.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
            ap::PollVerdict const poll = ap::Poll(ready, slot.launchedUs, nowUs);
            if (poll == ap::PollVerdict::TimedOut || poll == ap::PollVerdict::Expired)
            {
                (poll == ap::PollVerdict::TimedOut ? stats.timeout : stats.expired).fetch_add(1, std::memory_order_relaxed);
                return AsyncPlanStep::Missed;
            }
            if (poll == ap::PollVerdict::Pending)
            {
                ++slot.waitTurns;
                stats.pendingTurns.fetch_add(1, std::memory_order_relaxed);
                return AsyncPlanStep::Pending;
            }

            AsyncMovePlanResult result;
            try
            {
                result = slot.future.get();
            }
            catch (std::exception const&) // broken_promise: the pool stopped before the job ran
            {
                stats.broken.fetch_add(1, std::memory_order_relaxed);
                lastMove.asyncPlan.reset();
                return AsyncPlanStep::Sync;
            }
            if (!AsyncPlanStillFits(bot, TravelPlanSnapshot::Wanted(bot), slot, result.path))
            {
                stats.changed.fetch_add(1, std::memory_order_relaxed);
                return AsyncPlanStep::Missed;
            }
            uint32 const waitTurns = slot.waitTurns;
            why = slot.why;
            lastMove.asyncPlan.reset();

            out = std::move(result.path);
            TravelNodeMap::LastRouteFail() = result.routeFail;
            TravelNodeMap::LastPlanNote() = std::move(result.note);
            WorldPosition::LastPathStepType() = result.pathStepType;
            stats.installed.fetch_add(1, std::memory_order_relaxed);
            ap::RaiseMax(stats.waitTurnsMax, waitTurns);
            stats.scratchPaths.fetch_add(result.scratchPaths, std::memory_order_relaxed);
            ap::RaiseMax(stats.scratchMax, result.scratchPaths);
            ap::RaiseMax(stats.runUsMax, result.runUs);
            return AsyncPlanStep::Installed;
        };
        if (lastMove.asyncPlan)
        {
            AsyncPlanStep const step = look();
            if (step != AsyncPlanStep::Missed)
                return step;
            if (!missed())
                return AsyncPlanStep::Sync;
        }

        TortoiseBots::ThinkPool& pool = TortoiseBots::ThinkPool::Instance();
        if (!ap::ShouldLaunch(AsyncMovePlanMode(), ai::turndeadline::InYieldScope(), moverIsBot,
                TravelPlanSnapshot::Wanted(bot), pool.TerrainSafe(), start.GetMapId(), end.GetMapId()))
            return AsyncPlanStep::Sync;

        // Turn profile: what the launch costs the bot's turn (the snapshot walks every teleport trigger).
        static uint16_t profLaunchSlot = 0;
        ai::turnprof::SectionScope profLaunch(profLaunchSlot, "route plan pool launch");
        TravelPlanSnapshot const snap = TravelPlanSnapshot::Take(bot);
        auto job = [snap, s = start, e = end]() -> AsyncMovePlanResult
        {
            MMAP::NavMeshGate::OffTickRead navMeshRead; // first: no navmesh square is replaced while the plan runs
            TortoiseBots::GraphCache::PoolScope poolScope;
            ai::slowturn::Current() = ai::slowturn::TurnNote(); // the worker has no slow turn line to feed
            AsyncMovePlanResult r;
            uint32 const scratchBefore = TortoiseBots::GraphCache::Tls().scratchBuilt;
            std::uint64_t const startUs = TortoiseBots::GraphCache::NowUs();
            {
                TravelPlanSnapshot::Scope scope(&snap);
                WorldPosition::LastPathStepType() = 0;
                r.path = TravelNodeMap::getFullPathPlan(s, e, const_cast<Unit*>(snap.unit));
                r.routeFail = TravelNodeMap::LastRouteFail();
                r.note = TravelNodeMap::LastPlanNote();
                r.pathStepType = WorldPosition::LastPathStepType();
            }
            r.scratchPaths = TortoiseBots::GraphCache::Tls().scratchBuilt - scratchBefore;
            r.runUs = TortoiseBots::GraphCache::NowUs() - startUs;
            return r;
        };
        std::future<AsyncMovePlanResult> future = pool.TryLaunch(job);
        if (!future.valid())
        {
            stats.refused.fetch_add(1, std::memory_order_relaxed);
            return AsyncPlanStep::Sync;
        }
        auto slot = std::make_shared<AsyncMovePlanSlot>();
        slot->future = std::move(future);
        slot->start = start;
        slot->end = end;
        slot->launchedUs = TortoiseBots::GraphCache::NowUs();
        slot->alive = snap.isAlive;
        slot->homeBind = snap.homeBind;
        slot->misses = misses;
        slot->why = why;
        if (misses)
            stats.relaunched.fetch_add(1, std::memory_order_relaxed);
        lastMove.asyncPlan = std::move(slot);
        stats.launched.fetch_add(1, std::memory_order_relaxed);
        return AsyncPlanStep::Pending;
    }
}

// Failed safe-drop probes, all bots: the log keeps the first 50, then every 100th (SafeDropFailLogged).
static std::atomic<uint64_t> sSafeDropFailLines{ 0 };

// The safe drop's landing check (H6): an unpulled hostile counts when it is alive, selectable, hostile to the
// bot, not in combat, and the landing lies within its own aggro radius (Creature::GetAttackDistance) + 5 yd.
class SafeDropLandingMobCheck
{
public:
    // goal: the unit the bot is heading for (a pull target is alive, hostile
    // and out of combat by design); never counted.
    SafeDropLandingMobCheck(Player* bot, ObjectGuid goal, float x, float y, float z)
        : bot(bot), goal(goal), x(x), y(y), z(z) {}

    bool operator()(Creature* unit)
    {
        if (!unit || !unit->IsInWorld() || unit->GetObjectGuid() == goal || !sServerFacade.IsAlive(unit) ||
            unit->IsInCombat())
            return false;
        if (unit->HasFlag(UNIT_FIELD_FLAGS, UNIT_FLAG_NOT_SELECTABLE) || !unit->IsHostileTo(bot))
            return false;
        float const dx = unit->GetPositionX() - x;
        float const dy = unit->GetPositionY() - y;
        float const dz = unit->GetPositionZ() - z;
        return SafeDropLandingMobCounts(std::sqrt(dx * dx + dy * dy + dz * dz), unit->GetAttackDistance(bot));
    }

private:
    Player* bot;
    ObjectGuid goal;
    float x, y, z;
};
static std::atomic<uint32> sOwnSpotStepsSkipped{ 0 };
static uint32 sOwnSpotLineMs = 0;

bool MovementAction::MinimalMove(PlayerbotAI* ai)
{
    if (!sPlayerbotAIConfig.enableMinimalMove)
        return false;

    auto pmo1 = sPerformanceMonitor.start(PERF_MON_ACTION, "minimalMove", ai);

    AiObjectContext* context = ai->GetAiObjectContext();
    Player* bot = ai->GetBot();
    LastMovement& lastMove = AI_VALUE(LastMovement&, "last movement");

    if (bot->IsTaxiFlying())
        return false;

    DropRoutesOverSwappedSquares(bot, lastMove);

    if (lastMove.lastPath.empty())
        return false;

    time_t now = time(0);

    if (lastMove.nextTeleport > now)
        return false;

    lastMove.SetNextTeleport(now + sPlayerbotAIConfig.passiveDelay/1000, now, NextTeleportBy::Passive); //For teleports/transports/ect

    std::vector<PathNodePoint>& path = lastMove.lastPath.GetPath();

    auto nextStep = path.begin();

    // Foreign-teleport guard: a teleport acknowledged since the last look that did not land the bot on this path's own
    // last hop (a summon, a GM .tele, unstuck, a graveyard, a run's fetch) leaves the walk stale. Its next step is
    // dropped when far from the bot, instead of hopping the bot straight back (Deadmines 2026-12-17: Whiteward, six
    // summons, back 132.0 yd each time, under the 200 yd guard below).
    {
        uint64_t const generation = ai->GetTransitionGeneration();
        if (generation != lastMove.teleportGenSeen)
        {
            // 2D and loose: the landing snaps to the floor (and a landing fall can drop it), and a chase or a follow
            // nudge may move the bot a little before this look (wow's review of f0539b2b7).
            bool const ownHop = lastMove.lastHopSet && lastMove.lastHopTo.GetMapId() == bot->GetMapId() &&
                lastMove.lastHopTo.sqDistance2d(WorldPosition(bot)) <
                    kMinimalMoveOwnHopYards * kMinimalMoveOwnHopYards;
            lastMove.teleportGenSeen = generation;
            lastMove.lastHopSet = false;
            if (!ownHop && nextStep->type != PathNodeType::NODE_TRANSPORT && !bot->GetTransport() &&
                nextStep->point.GetMapId() == bot->GetMapId() &&
                nextStep->point.distance(WorldPosition(bot)) > kMinimalMoveForeignTeleportYards)
            {
                uint32 const dropped = ++sForeignTeleportPathsDropped;
                uint32 const nowMs = WorldTimer::getMSTime();
                {
                    std::lock_guard<std::mutex> guard(sStalePathLogLock);
                    if (nowMs - sForeignTeleportLineMs >= 1000)
                    {
                        sForeignTeleportLineMs = nowMs;
                        sLog.outString("MINIMALMOVE path dropped after a teleport bot=%s: next step %.0f yd away; %u dropped since start",
                            bot->GetName(), nextStep->point.distance(WorldPosition(bot)), dropped);
                    }
                }
                lastMove.lastPath.clear();
                return false;
            }
        }
    }

    // Stale path guard. Transport steps and a bot aboard are left alone: a boat or zeppelin exit
    // is a real trip and far by design. Other maps are handled below (the path is dropped there).
    if (nextStep->type != PathNodeType::NODE_TRANSPORT && !bot->GetTransport() && nextStep->point.GetMapId() == bot->GetMapId())
    {
        float const yards = nextStep->point.distance(WorldPosition(bot));
        if (yards > kMinimalMoveStalePathYards)
        {
            uint32 const dropped = ++sStalePathsDropped;
            uint32 const nowMs = WorldTimer::getMSTime();
            {
                std::lock_guard<std::mutex> guard(sStalePathLogLock);
                if (nowMs - sStalePathLineMs >= 1000)
                {
                    sStalePathLineMs = nowMs;
                    sLog.outString("MINIMALMOVE stale path dropped bot=%s: next step %.0f yd away at (%.1f %.1f %.1f) map %u, step type %u, %u steps; %u dropped since start",
                        bot->GetName(), yards, nextStep->point.getX(), nextStep->point.getY(), nextStep->point.getZ(), bot->GetMapId(),
                        static_cast<uint32>(nextStep->type), static_cast<uint32>(path.size()), dropped);
                }
            }
            lastMove.lastPath.clear();
            return false;
        }
    }

    bool doDelay = true;

    //Taxi handling: Start taxi and remove path until it ends.
    if (nextStep->type == PathNodeType::NODE_FLIGHTPATH)
    {
        // Same-map only (live 2026-10-03: bots on quest/grind trips teleported
        // cross-map onto auctioneer spots). A taxi leg stamped with another
        // map id is a bad path point, not a flight: the hop below would carry
        // the bot there. Refuse it instead so the stale path is dropped and a
        // fresh destination is picked.
        if (nextStep->point.GetMapId() != bot->GetMapId())
        {
            lastMove.lastPath.clear();
            return false;
        }
        if (nextStep->point.sqDistance(bot) > INTERACTION_DISTANCE * INTERACTION_DISTANCE)
        {
            lastMove.lastHopTo = nextStep->point;
            lastMove.lastHopSet = true;
            bot->TeleportTo(nextStep->point);

            return true;
        }

        bool didTaxi = UseTaxi(ai, nextStep->entry, false);
        if (!didTaxi)
            return false; // Retain this leg: the taxi was rejected, retry later.

        for (auto& step : path)
        {
            if (step.type == PathNodeType::NODE_FLIGHTPATH && step.entry == nextStep->entry)
                continue;

            lastMove.lastPath.cutTo(step, false); //Remove path until next walk or taxi.
            break;
        }

        return true;
    }

   //Transport handling: If not on transport wait for transport and teleport on it when it's near (and cut to last transport point). If on transport wait until it is near exit and teleport to exit.
    if (nextStep != path.end() && nextStep->type == PathNodeType::NODE_TRANSPORT)
    {
        auto exitStep = std::next(nextStep);

        WorldPosition exitPos = (exitStep != path.end()) ? exitStep->point : nextStep->point;

        bool didTransport = UseTransport(ai, nextStep->entry, nextStep->point, exitPos, true);

        if (!didTransport) //We did not board yet or are on the transport so just wait.
        {
            return true;
        }

        if (bot->GetTransport()) //Just boarded
        {
            PathNodePoint lastStep = *nextStep;

            for (auto& step : path)
            {
                if (step.type == PathNodeType::NODE_TRANSPORT && step.entry == nextStep->entry)
                {
                    lastStep = step;
                    continue;
                }

                break;
            }

            lastMove.lastPath.cutTo(lastStep, false); //Remove path up to last transport point.

            return true;
        }

        //Ready to exit
        lastMove.lastPath.cutTo(*nextStep, true); //Removing boarding point.

        if (path.empty()) // the boarding point was the last step
            return false;

        nextStep = path.begin();

        lastMove.lastHopTo = nextStep->point;
        lastMove.lastHopSet = true;
        bot->TeleportTo(nextStep->point);

        return true;
    }

    //Skip over stuff we don't walk.
    if (!nextStep->IsWalkable())
    {
        auto it = std::find_if(std::next(nextStep), path.end(), [](const auto& step) {
            return step.isWalkable();
        });

        if (it != path.end())
        {
            nextStep = it;
            doDelay = true;
        }
    }

    if (!nextStep->IsWalkable())
        return false;

    // Same-map only (live 2026-10-03: bots on quest/grind trips teleported
    // cross-map onto auctioneer spots). This hop stands in for a walk: a path
    // point stamped with another map id is a bad point, not a destination.
    // Drop the stale path so a fresh one is built instead of teleporting.
    if (nextStep->point.GetMapId() != bot->GetMapId())
    {
        lastMove.lastPath.clear();
        return false;
    }

    // A step the bot already stands on is no hop (R106: Emberblade hopped to its own spot 8 a second). The leading
    // such steps are skipped; a non-walkable or other-map step ends the skip.
    bool const hopCut = MinimalMoveHopCutOn();
    if (hopCut)
    {
        WorldPosition const here(bot);
        std::size_t const from = static_cast<std::size_t>(nextStep - path.begin());
        std::size_t const skip = TortoiseBots::MinimalMoveHop::FirstHopStep(path.size() - from, [&](std::size_t i) {
            PathNodePoint const& step = path[from + i];
            return step.isWalkable() && step.point.GetMapId() == bot->GetMapId() ? step.point.sqDistance(here) : 1.0e9f;
        });
        if (skip)
        {
            uint32 const skipped = sOwnSpotStepsSkipped += static_cast<uint32>(skip);
            uint32 const nowMs = WorldTimer::getMSTime();
            {
                std::lock_guard<std::mutex> guard(sStalePathLogLock);
                if (!sOwnSpotLineMs || nowMs - sOwnSpotLineMs >= 10000)
                {
                    sOwnSpotLineMs = nowMs ? nowMs : 1;
                    sLog.outString("TortoiseBots: minimal move: %s skipped %u steps on its own spot (%.1f %.1f %.1f map %u), "
                        "%u steps left; %u skipped since start", bot->GetName(), static_cast<uint32>(skip), here.getX(),
                        here.getY(), here.getZ(), bot->GetMapId(), static_cast<uint32>(path.size() - from - skip), skipped);
                }
            }
            if (from + skip >= path.size())
            {
                lastMove.lastPath.clear();
                return false;
            }
            nextStep = path.begin() + (from + skip);
            // The skip ended at a taxi, transport or other-map step: drop the walked steps, the next tick takes it.
            if (!nextStep->IsWalkable() || nextStep->point.GetMapId() != bot->GetMapId())
            {
                path.erase(path.begin(), nextStep);
                return true;
            }
        }
    }

    if (ai->HasPlayerNearby(nextStep->point, sWorld.getConfig(CONFIG_FLOAT_LISTEN_RANGE_YELL)))
        return true;

    lastMove.lastHopTo = nextStep->point;
    lastMove.lastHopSet = true;
    bot->TeleportTo(nextStep->point);

    if (std::next(nextStep) == path.end())
    {
        lastMove.lastPath.clear();
        return true;
    }

    uint32 time = 0;

    for (auto it = std::next(nextStep); it != path.end(); ++it)
    {
        time += (nextStep->point.distance(bot) / bot->GetSpeed(MOVE_RUN)) * 1000;

        nextStep = it;

        if (!it->IsWalkable() || time > sPlayerbotAIConfig.passiveDelay)
            break;
    }

    lastMove.SetNextTeleport(now + (time / 1000), now, NextTeleportBy::Hop);

    // By position (MinimalMoveHopCut): cutTo finds the step by value and stops at the first copy of a repeated point.
    if (hopCut)
        path.erase(path.begin(), path.begin() + TortoiseBots::MinimalMoveHop::CutCount(path.size(),
            static_cast<std::size_t>(nextStep - path.begin())));
    else
        lastMove.lastPath.cutTo(*nextStep, false);

    return true;
}

bool MovementAction::WaitForTransport()
{
    LastMovement& lastMove = AI_VALUE(LastMovement&, "last movement");

    // Check if we need to resume transport journey
    if (!lastMove.lastTransportEntry)
        return false;

    GenericTransport* transport = bot->GetTransport();

    if (!transport || transport->GetEntry() != lastMove.lastTransportEntry || lastMove.lastPath.GetPath().front().type != PathNodeType::NODE_TRANSPORT || lastMove.lastPath.GetPath().front().entry != lastMove.lastTransportEntry)
    {
        lastMove.lastTransportEntry = 0;
        return false;
    }

    TravelPath path = lastMove.lastPath;

    if(!path.UpcommingSpecialMovement(bot, 0.0f, bot->GetTransport()))
        return false;

    PathNodePoint dockPoint = path.GetPath().front();
    PathNodePoint telePoint = *std::next(path.GetPath().begin());

    if (!UseTransport(ai, dockPoint.entry, dockPoint.point, telePoint.point, sPlayerbotAIConfig.transportTeleportType > 0))
        return true;

    lastMove.lastTransportEntry = 0;
    return false;
}

void MovementAction::BeforeExecute()
{
    failNoteMark = AI_VALUE(LastMovement&, "last movement").moveTries;
}

std::string MovementAction::GetFailNote()
{
    LastMovement& lastMove = AI_VALUE(LastMovement&, "last movement");
    bool const tried = lastMove.moveTries != failNoteMark;
    return MoveFailNote(MoveFailNoteReason(failNoteMark, lastMove.moveTries, MoveFailReasonName(lastMove.moveFailReason)),
        bot->IsInWater(), bot->IsUnderwater(), bot->HasMovementFlag(MOVEFLAG_SWIMMING), tried ? lastMove.movePathType : 0);
}

std::atomic<uint32_t> MovementAction::routeReuseCount{ 0 };
std::atomic<uint32_t> MovementAction::routeRebuildCount{ 0 };

TravelPath MovementAction::ResolveMovePath(const WorldPosition& startPosition, const WorldPosition& endPosition, Unit* mover, LastMovement& lastMove)
{
    float totalDistance = startPosition.distance(endPosition);
    float maxDistChange = totalDistance * 0.1f;

    DropRoutesOverSwappedSquares(bot, lastMove);

    // Last long path still leads to roughly the same destination.
    if (!lastMove.lastPath.empty() && lastMove.lastPath.GetBack().distance(endPosition) < maxDistChange)
    {
        routeReuseCount.fetch_add(1, std::memory_order_relaxed);
        return lastMove.lastPath;
    }

    bool needsLongPath = false;

    if (startPosition.GetMapId() != endPosition.GetMapId())
        needsLongPath = true;
    else if (totalDistance > sPlayerbotAIConfig.sightDistance)
        needsLongPath = true;

    TravelPath outMovePath;
    // Stub memory: the planner's own result of this call when it was a stub (kept before the
    // "keep the held route" swap below), and whether a remembered stub stood in for the plan.
    bool plannedStub = false;
    bool replayedStub = false;
    TravelPath plannedPath;

    bool const useNodeRoute = needsLongPath && !sTravelNodeMap.GetNodes().empty() && !bot->InBattleGround();

    if (useNodeRoute)
    {
        // A route that stops short of the destination (no node route, or an incomplete
        // navmesh path) misses the check above on every turn, and rebuilding it is the
        // most expensive thing a travelling bot does. Keep walking the route it has for
        // a few seconds while the same question is asked. Nothing downstream changes:
        // the shortcut, clip and dispatch below still run each turn, so a move that
        // fails still fails (and is counted by the caller) at the same cadence.
        // Turn profile: how often the kept route is reused, and why not when it is not (empty
        // scopes, only the call counts mean anything). Index = TravelRouteCacheVerdict; the
        // last one is "the bot holds no route at all", which never reaches the decision.
        static uint16_t profCacheSlots[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
        static char const* const profCacheNames[8] = { "count route cache reuse", "count route cache miss no entry",
            "count route cache miss destination", "count route cache miss expired", "count route cache miss moved",
            "count route cache miss consumed", "count route cache miss route swap", "count route cache miss no last path" };
        int profCache = 7;
        if (!lastMove.lastPath.empty())
        {
            WorldPosition const lastBack = lastMove.lastPath.GetBack();
            TravelRouteCacheVerdict const cacheVerdict = TravelRouteCacheDecide(lastMove.routeCache, WorldTimer::getMSTime(),
                    startPosition.GetMapId(), startPosition.getX(), startPosition.getY(), startPosition.getZ(),
                    endPosition.GetMapId(), endPosition.getX(), endPosition.getY(), endPosition.getZ(),
                    lastMove.lastPath.GetPath().size(),
                    lastBack.GetMapId(), lastBack.getX(), lastBack.getY(), lastBack.getZ());
            profCache = static_cast<int>(cacheVerdict) < 7 ? static_cast<int>(cacheVerdict) : 7;
            if (cacheVerdict == TravelRouteCacheVerdict::Reuse)
            {
                {
                    ai::turnprof::SectionScope profCount(profCacheSlots[0], profCacheNames[0]);
                }
                // The rebuild also left its verdict for the TravelMoveFailed row and the
                // off-graph rescue; replay it.
                TravelNodeMap::LastRouteFail() = lastMove.routeCache.routeFail;
                routeReuseCount.fetch_add(1, std::memory_order_relaxed);
                return lastMove.lastPath;
            }
        }
        {
            ai::turnprof::SectionScope profCount(profCacheSlots[profCache], profCacheNames[profCache]);
        }

        // Stub memory (TravelRouteCachePolicy.h): the held route is consumed and the last plan,
        // made from this spot for this destination a moment ago, got the bot nowhere. The same
        // plan again would cost a direct try and about 25 node searches to say the same.
        if (profCache == static_cast<int>(TravelRouteCacheVerdict::MissConsumed))
        {
            TravelRouteStubVerdict const stubVerdict = TravelRouteStubDecide(lastMove.routeCache, WorldTimer::getMSTime(),
                startPosition.GetMapId(), startPosition.getX(), startPosition.getY(), startPosition.getZ(),
                endPosition.GetMapId(), endPosition.getX(), endPosition.getY(), endPosition.getZ());
            static uint16_t profStubSlots[5] = { 0, 0, 0, 0, 0 };
            static char const* const profStubNames[5] = { "count route stub replay", "count route stub miss no stub",
                "count route stub miss destination", "count route stub miss expired", "count route stub miss moved" };
            {
                ai::turnprof::SectionScope profCount(profStubSlots[static_cast<int>(stubVerdict)], profStubNames[static_cast<int>(stubVerdict)]);
            }
            if (stubVerdict == TravelRouteStubVerdict::Replay && !lastMove.routeCacheStub.empty())
            {
                outMovePath = lastMove.routeCacheStub;
                TravelNodeMap::LastRouteFail() = lastMove.routeCache.routeFail;
                replayedStub = true;
            }
        }

        if (!replayedStub)
        {
        // AiPlayerbot.AsyncMovePlan: the plan is out on the think pool (the bot waits in place, the caller ends
        // the move like a deadline abort), or a finished one is used here; otherwise it is planned here as before.
        char const* why = TravelReplanWhy(static_cast<TravelRouteCacheVerdict>(profCache));
        AsyncPlanStep const asyncStep = AsyncMovePlanStep(bot, mover == bot, startPosition, endPosition, maxDistChange,
            lastMove, outMovePath, why);
        if (asyncStep == AsyncPlanStep::Pending)
        {
            TravelNodeMap::LastRouteFail() = "pending";
            return TravelPath();
        }
        bool const poolPlan = asyncStep == AsyncPlanStep::Installed;
        static uint16_t profSlot = 0, profPoolSlot = 0;
        ai::turnprof::SectionScope profSection(poolPlan ? profPoolSlot : profSlot,
            poolPlan ? "route plan installed from pool" : "route by travel nodes");
        if (!poolPlan)
            outMovePath = sTravelNodeMap.GetFullPath(startPosition, endPosition, bot); //Pathfind using nodes.
        // C1: the turn deadline cut the plan short: nothing to stamp in the route cache.
        if (outMovePath.empty() && TravelNodeMap::LastRouteFail() == "deadline" && ai::turndeadline::Over())
            return outMovePath;
        {
            TravelTrigger::PlanNote& note = TravelNodeMap::LastPlanNote();
            note.made = true;
            note.why = why;
            for (PathNodePoint const& point : outMovePath.GetPath())
                if (point.type == PathNodeType::NODE_AREA_TRIGGER && point.entry && (note.triggers.empty() || note.triggers.back() != point.entry))
                    note.triggers.push_back(point.entry);
        }
        if (!outMovePath.empty())
        {
            WorldPosition const planBack = outMovePath.GetBack();
            plannedStub = TravelRouteIsStub(startPosition.GetMapId(), startPosition.getX(), startPosition.getY(), startPosition.getZ(),
                planBack.GetMapId(), planBack.getX(), planBack.getY(), planBack.getZ());
            if (plannedStub)
                plannedPath = outMovePath;
        }

        // Turn profile: what a new plan brings, by why it was made (empty scopes, only the call
        // counts mean anything). In the run of 2026-12-14 08:17, 84% of the plans were made
        // because the route the bot held was used up or gone ("consumed", "no last path") within
        // seconds and yards of the last plan. These lines say whether such a plan gets the bot
        // anywhere: nothing, a stub (ends within 10 yd of the bot), a partial path (ends short of
        // the target) or a full path (ends within 10 yd of the target).
        if (ai::turnprof::Active() && profCache >= 1)
        {
            static uint16_t profPlanSlots[7][4] = {};
            static char const* const profPlanNames[7][4] = {
            { "count plan after no entry gave nothing", "count plan after no entry gave a stub", "count plan after no entry gave a partial path", "count plan after no entry gave a full path" },
            { "count plan after destination gave nothing", "count plan after destination gave a stub", "count plan after destination gave a partial path", "count plan after destination gave a full path" },
            { "count plan after expired gave nothing", "count plan after expired gave a stub", "count plan after expired gave a partial path", "count plan after expired gave a full path" },
            { "count plan after moved gave nothing", "count plan after moved gave a stub", "count plan after moved gave a partial path", "count plan after moved gave a full path" },
            { "count plan after consumed gave nothing", "count plan after consumed gave a stub", "count plan after consumed gave a partial path", "count plan after consumed gave a full path" },
            { "count plan after route swap gave nothing", "count plan after route swap gave a stub", "count plan after route swap gave a partial path", "count plan after route swap gave a full path" },
            { "count plan after no last path gave nothing", "count plan after no last path gave a stub", "count plan after no last path gave a partial path", "count plan after no last path gave a full path" } };
            int profResult = 0;
            if (!outMovePath.empty())
            {
                WorldPosition const planBack = outMovePath.GetBack();
                if (planBack.GetMapId() == endPosition.GetMapId() && planBack.sqDistance(endPosition) <= 10.0f * 10.0f)
                    profResult = 3;
                else if (planBack.GetMapId() == startPosition.GetMapId() && planBack.sqDistance(startPosition) <= 10.0f * 10.0f)
                    profResult = 1;
                else
                    profResult = 2;
            }
            ai::turnprof::SectionScope profCount(profPlanSlots[profCache - 1][profResult], profPlanNames[profCache - 1][profResult]);
        }
        } // !replayedStub
    }
    else
    {
        static uint16_t profSlot = 0;
        ai::turnprof::SectionScope profSection(profSlot, "route by navmesh");
        ai::moveleg::Scope legBudget; // AiPlayerbot.MoveLegBudgetMs: may stop after a leg, with the part found
        std::vector<WorldPosition> path = startPosition.GetPathTo(endPosition, bot); //Navemesh pathfinding only.

        outMovePath.addPath(path);
    }

    // A route-cache hit returned above, so reaching this line means the route was planned,
    // or a remembered stub was replayed in place of the plan.
    if (replayedStub)
        routeReuseCount.fetch_add(1, std::memory_order_relaxed);
    else
    {
        routeRebuildCount.fetch_add(1, std::memory_order_relaxed);
        TravelJumpNoteRepath(ai); // counted only during and just after a travel-jump burst
    }

    if (!lastMove.lastPath.empty() && !outMovePath.empty() && lastMove.lastPath.GetBack().distance(endPosition) <= outMovePath.GetBack().distance(endPosition))
        outMovePath = lastMove.lastPath;

    if (replayedStub)
    {
        // The entry and its stub stay as the real plan left them: no new stamp, so the replay
        // ends TRAVEL_ROUTE_CACHE_MS after that plan.
    }
    else if (useNodeRoute && !outMovePath.empty())
    {
        WorldPosition const back = outMovePath.GetBack();
        lastMove.routeCache = TravelRouteCacheStamp(WorldTimer::getMSTime(),
            startPosition.GetMapId(), startPosition.getX(), startPosition.getY(), startPosition.getZ(),
            endPosition.GetMapId(), endPosition.getX(), endPosition.getY(), endPosition.getZ(),
            back.GetMapId(), back.getX(), back.getY(), back.getZ(),
            TravelNodeMap::LastRouteFail(), plannedStub);
        lastMove.routeCacheStub = plannedPath;
    }
    else if (useNodeRoute)
    {
        lastMove.routeCache = TravelRouteCacheEntry();
        lastMove.routeCacheStub.clear();
    }

    // A NOPATH fallback carries no route at all: tag the point so the dispatch
    // below can tell it from a clipped real path and keep failing (retry/drop)
    // instead of walking toward an unreachable target forever. PORTAL with no
    // entry is not a real route node (portals/teleports always carry one).
    if (outMovePath.empty())
        outMovePath.addPoint(PathNodePoint{ endPosition, PathNodeType::NODE_STATIC_PORTAL, 0 });

    return outMovePath;
}
bool MovementAction::HandleSpecialMovement(TravelPath& path)
{
    PathNodePoint currentPoint = path.GetPath().front();
    PathNodePoint nextPoint;
    if (path.GetPath().size() > 1)
        nextPoint = *std::next(path.GetPath().begin());

    // Every way out that does not do the step names it (MoveFailReasonName "special-..."), for the TravelMoveFailed row.
    auto const fail = [&](MoveFailReason reason)
    {
        AI_VALUE(LastMovement&, "last movement").moveFailReason = reason;
        return false;
    };

    //Game object portals
    if (currentPoint.type == PathNodeType::NODE_STATIC_PORTAL && currentPoint.entry)
    {
        GameObjectInfo const* goInfo = sGOStorage.LookupEntry<GameObjectInfo>(currentPoint.entry);
        if (!goInfo || goInfo->type != GAMEOBJECT_TYPE_SPELLCASTER)
            return fail(MOVE_FAIL_PORTAL);

        uint32 spellId = goInfo->spellcaster.spellId;
        const SpellEntry* pSpellInfo = sServerFacade.LookupSpellInfo(spellId);

        if (pSpellInfo->EffectTriggerSpell[0])
            pSpellInfo = sServerFacade.LookupSpellInfo(pSpellInfo->EffectTriggerSpell[0]);

        bool hasTeleportEffect = pSpellInfo->Effect[0] == SPELL_EFFECT_TELEPORT_UNITS || pSpellInfo->Effect[1] == SPELL_EFFECT_TELEPORT_UNITS || pSpellInfo->Effect[2] == SPELL_EFFECT_TELEPORT_UNITS;
        if (!hasTeleportEffect)
            return fail(MOVE_FAIL_PORTAL);

        if (bot->IsMounted())
        {
            if (bot->IsFlying() && (bot->GetPositionZ() - ai::InstanceReads::Height(WorldPosition(bot), bot)) > 10.0f)
                return fail(MOVE_FAIL_PORTAL);
            ai->Unmount();
        }

        std::list<ObjectGuid> gos = *context->GetValue<std::list<ObjectGuid>>("nearest game objects");
        for (auto i = gos.begin(); i != gos.end(); ++i)
        {
            GameObject* go = ai->GetGameObject(*i);
            if (!go || go->GetEntry() != currentPoint.entry)
                continue;

            if (!bot->GetGameObjectIfCanInteractWith(go->getObjectGuid(), MAX_GAMEOBJECT_TYPE))
                continue;

            std::unique_ptr<WorldPacket> packet(new WorldPacket(CMSG_GAMEOBJ_USE));
            *packet << *i;
            bot->GetSession()->QueuePacket(packet.release());
            return true;
        }

        return fail(MOVE_FAIL_PORTAL);
    }

    if (currentPoint.type == PathNodeType::NODE_AREA_TRIGGER)
    {
        if (currentPoint.entry)
            AI_VALUE(LastMovement&, "last area trigger").lastAreaTrigger = currentPoint.entry;
        else
            return bot->TeleportTo(nextPoint.point.GetMapId(), nextPoint.point.getX(), nextPoint.point.getY(), nextPoint.point.getZ(), nextPoint.point.getO(), 0) ? true : fail(MOVE_FAIL_TRIGGER_TELEPORT);
    }

    //We are getting 'on' transport.
    if (nextPoint.type == PathNodeType::NODE_TRANSPORT)
    {
        bool usedTransport = UseTransport(ai, nextPoint.entry, nextPoint.point, WorldPosition(), sPlayerbotAIConfig.transportTeleportType > 0);

        uint32 lastTransportEntry = 0;

        if (usedTransport)
            AI_VALUE(LastMovement&, "last movement").lastTransportEntry = nextPoint.entry;

        WaitForReach(1000.0f);
        return true;
    }

    if (currentPoint.type == PathNodeType::NODE_TRANSPORT)
    {
        bool usedTransport = UseTransport(ai, currentPoint.entry, currentPoint.point, nextPoint.point, sPlayerbotAIConfig.transportTeleportType > 0);

        uint32 lastTransportEntry = 0;

        if (!usedTransport)
        {
            if (bot->GetTransport())
                lastTransportEntry = nextPoint.entry;
        }
        else
        {
            if (!bot->GetTransport())
                return bot->TeleportTo(nextPoint.point.GetMapId(), nextPoint.point.getX(), nextPoint.point.getY(), nextPoint.point.getZ(), nextPoint.point.getO(), 0) ? true : fail(MOVE_FAIL_BOAT);

            lastTransportEntry = nextPoint.entry;
        }

        if (lastTransportEntry)
            AI_VALUE(LastMovement&, "last movement").lastTransportEntry = lastTransportEntry;

        WaitForReach(1000.0f);
        return true;
    }

    if (nextPoint.type == PathNodeType::NODE_FLIGHTPATH && nextPoint.entry)
        return UseTaxi(ai, nextPoint.entry, true) ? true : fail(MOVE_FAIL_FLIGHT);

    if (nextPoint.type == PathNodeType::NODE_TELEPORT && nextPoint.entry)
    {
        // The hearthstone and the class teleports are 10 s casts: wait for the one in
        // progress instead of declining the leg, which made the travel step walk on
        // and interrupt it every few seconds (live: bots re-hearthing every ~13 s).
        Spell* currentSpell = bot->GetCurrentSpell(CURRENT_GENERIC_SPELL);
        if (currentSpell && currentSpell->m_spellInfo->Id == nextPoint.entry)
            return true;

        bool canCastNow = !bot->IsFlying() || (bot->GetPositionZ() - ai::InstanceReads::Height(WorldPosition(bot), bot)) < 10.0f;

        MoveFailReason why = MOVE_FAIL_SPELL_CAST;
        if (nextPoint.entry == 8690) // Hearthstone
        {
            if (AI_VALUE2(bool, "action useful", "hearthstone") && canCastNow)
                return ai->DoSpecificAction("hearthstone", Event("move action"), true) ? true : fail(MOVE_FAIL_HEARTH_CAST);
            why = !bot->HasItemCount(6948, 1) ? MOVE_FAIL_HEARTH_NO_STONE : !canCastNow ? MOVE_FAIL_HEARTH_FLYING :
                !AI_VALUE2(bool, "spell ready", 8690) ? MOVE_FAIL_HEARTH_COOLDOWN : MOVE_FAIL_HEARTH_NOT_USEFUL;
        }
        else if (sServerFacade.IsSpellReady(bot, nextPoint.entry) && canCastNow && CarriesSpellReagents(bot, nextPoint.entry))
        {
            if (AI_VALUE2(uint32, "current mount speed", "self target"))
            {
                ai->Unmount();
            }

            ai->RemoveShapeshift();

            // Cast directly: the "cast" chat command read the spell id as a repeat
            // count after the bot link and never found the spell.
            if (bot->IsMoving())
                ai->StopMoving();

            if (ai->CastSpell(nextPoint.entry, bot))
                return true;
        }
        else
            why = !sServerFacade.IsSpellReady(bot, nextPoint.entry) ? MOVE_FAIL_SPELL_COOLDOWN :
                !canCastNow ? MOVE_FAIL_SPELL_FLYING : MOVE_FAIL_SPELL_NO_REAGENT;

        AI_VALUE(LastMovement&, "last movement").setPath(TravelPath());
        return fail(why);
    }

    if (currentPoint.type == PathNodeType::NODE_AREA_TRIGGER)
        return fail(MOVE_FAIL_TRIGGER_ARMED);
    if (currentPoint.type == PathNodeType::NODE_STATIC_PORTAL)
        return fail(MOVE_FAIL_NO_ROUTE); // no entry: ResolveMovePath's stand-in point
    return fail(MOVE_FAIL_SPECIAL_OTHER);
}

void MovementAction::UpdateFlyingState(
    WorldPosition& movePosition,
    float totalDistance,
    float originalZ,
    float maxDist,
    bool isWalking)
{
}

// Counts a walk DispatchMovement has just sent (BlindWalkPolicy.h). `leftOut`: what it is when the walking map was not asked;
// `points`: what went to the core, its first point is wherever the bot stood; `steps`: the leg as it came.
static void CountWalkSent(PlayerbotAI* ai, Player* bot, WorldPosition const& botPos, BlindWalk::Course const& course, BlindWalk::Kind leftOut,
    std::vector<G3D::Vector3> const& points, std::vector<PathNodePoint> const& steps)
{
    if (!BlindWalk::LineSec().load(std::memory_order_relaxed))
        return;
    bool const dungeon = bot->GetMap()->IsDungeon();
    bool const player = ai->HasPlayerNearby();
    BlindWalk::Stats& stats = BlindWalk::Counters(dungeon ? BlindWalk::kDungeon : BlindWalk::kWorld);
    stats.sent.Add(player);
    BlindWalk::Look look;
    look.kind = leftOut;
    if (!course.asked)
    {
        BlindWalk::Count(stats, look, player);
        return;
    }
    G3D::Vector3 const stand(botPos.getX(), botPos.getY(), botPos.getZ());
    look = BlindWalk::LookAt(course, points.size(),
        [&](std::size_t i) -> G3D::Vector3 const& { return i ? points[i] : stand; },
        [&](std::size_t k) { return k < steps.size() && steps[k].type == PathNodeType::NODE_PATH && steps[k].entry == ai::kKeptPointEntry; });
    BlindWalk::Count(stats, look, player);
    if (look.climb <= BlindWalk::kClimbYd)
        return;
    auto const point = [](G3D::Vector3 const& v) { return BlindWalk::Point{ v.x, v.y, v.z }; };
    BlindWalk::Point const climbAt = point(look.climbFrom ? points[look.climbFrom] : stand);
    if (!BlindWalk::WorstWalk().Wants(look.climb, bot->GetMapId(), climbAt))
        return;
    BlindWalk::Place place;
    place.bot = bot->GetName();
    place.map = bot->GetMapId();
    place.kind = look.kind;
    place.player = player;
    place.dungeon = dungeon;
    place.stand = point(stand);
    place.end = point(points[look.last]);
    place.climbAt = climbAt;
    place.climb = look.climb;
    // The saved points as they were stored, not as sent (the floor step moves them): the host finds their links by them.
    auto const stored = [&](std::size_t i) { return static_cast<std::size_t>(std::max<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(i) - course.shift, 0)); };
    std::size_t const base = stored(look.first), climbFrom = stored(look.climbFrom) - base, climbTo = stored(look.climbTo) - base;
    auto const [from, until] = BlindWalk::Window(std::min(stored(look.last) + 1, steps.size()) - base, climbFrom, climbTo);
    place.points.reserve(until - from + 1);
    for (std::size_t k = base + from; k < base + until; ++k)
        place.points.push_back({ steps[k].point.getX(), steps[k].point.getY(), steps[k].point.getZ() });
    place.climbFrom = climbFrom - from;
    place.climbTo = std::min(climbTo - from, place.points.size() - 1);
    place.savedRise = place.points[place.climbTo].z - place.points[place.climbFrom].z;
    if (look.climbFrom == 0) // no map before it: the climb is the bot's first step, maybe the last one of the link before
    {
        place.standFirst = true;
        place.points.insert(place.points.begin(), place.stand);
        ++place.climbTo;
    }
    TravelTarget const* const trip = ai->GetAiObjectContext()->GetValue<TravelTarget*>("travel target")->Get();
    if (trip && trip->GetStatus() == TravelStatus::TRAVEL_STATUS_TRAVEL && trip->GetDestination() && trip->getPosition())
    {
        WorldPosition const& goal = *trip->getPosition();
        place.hasGoal = true;
        place.goalMap = goal.GetMapId();
        place.goal = { goal.getX(), goal.getY(), goal.getZ() };
        place.goalKind = trip->GetDestination()->GetShortName();
        place.goalEntry = trip->GetEntry();
    }
    BlindWalk::WorstWalk().Offer(std::move(place));
}

bool MovementAction::DispatchMovement(TravelPath movePath, bool generatePath, bool masterWalking, WorldPosition const& tripEnd)
{
    MotionMaster& mm = *bot->GetMotionMaster();
    LastMovement& dispatchMove = AI_VALUE(LastMovement&, "last movement");

    mm.Clear();

    // A walk flag an action has just set (MoveToRpgTargetAction) must ride this
    // same dispatch, and a walking bot is never flipped to run here: the core
    // sends a launch's walk/run change with the pre-launch mode restored last,
    // so a run spline launched on walk flags leaves watching clients walking
    // until they reload. Leftover flags are cleared before the next tick's
    // moves are dispatched (PlayerbotAI::DoNextAction); the master's walking is
    // mimicked only through the walkDistance gate above.
    ForcedMovement moveMode = ai::WalkModePolicy::DispatchWalks(masterWalking, bot->m_movementInfo.HasMovementFlag(MOVEFLAG_WALK_MODE)) ? FORCED_MOVEMENT_WALK : FORCED_MOVEMENT_RUN;

    std::vector<WorldPosition> path = movePath.GetPointPath();

    // Same-map only (live 2026-10-03: cross-map walks landed on auctioneer
    // spots). A walk point stamped with another map id can never ride a
    // same-map spline: MovePoint below launches on the bot's own map, so a
    // far point with the wrong id walks somewhere unrelated instead of
    // failing. Refuse it so the travel target counts a retry and cools down.
    // Transport/scripted legs are not walks: HandleSpecialMovement consumes
    // them before this dispatch (RideTaxi/UseTransport), so skip them here.
    for (auto const& step : movePath.GetPath())
        if (step.IsWalkable() && step.point.GetMapId() != bot->GetMapId())
        {
            dispatchMove.moveNote = ai::MoveNote::OtherMap;
            return false;
        }

    // A path that leads nowhere - empty, or only the point the bot stands on - must not be
    // launched: the core rejects a one-point spline (MoveSplineInitArgs::Validate, path[0]
    // is always the current position) and the caller would ask for the same move every
    // tick. Report the failure instead, so the travel target counts a retry and cools down.
    // A clipped route tail (or a sparse first hop cut by the gap rule) can also leave a
    // single point further ahead: that still walks via a plain MovePoint below. The
    // ResolveMovePath NOPATH fallback (a lone entry-less portal point, no route behind
    // it) is not a real path: walking it would DecRetry forever and the unreachable
    // target would never drop. Mesh-hole self-paths and cross-map stubs fail too.
    WorldPosition botPos(bot);
    bool noRouteFallback = false;
    if (!movePath.GetPath().empty())
    {
        const PathNodePoint& front = movePath.GetPath().front();
        noRouteFallback = TravelIsNoRouteFallbackPoint(movePath.GetPath().size(),
            (int)front.type, front.entry);
    }
    bool singlePointMove = !noRouteFallback && path.size() == 1 && path.front().GetMapId() == botPos.GetMapId() &&
        path.front().distance(botPos) >= sPlayerbotAIConfig.targetPosRecalcDistance;
    if (path.size() < 2 && !singlePointMove)
    {
        AI_VALUE(LastMovement&, "last movement").moveFailReason = MOVE_FAIL_DISPATCH_SHORT;
        return false;
    }

    if (singlePointMove)
    {
        // A single point ahead cannot seed a spline (path[0] is the current
        // position). A leg the pathfinder owns (generatePath) walks as a
        // checked launch; a noPath/fly/swim leg keeps its plain MovePoint.
        // The hazard rewrite is skipped: with no segment there is nothing to
        // bend around a hazard. This point IS what the dispatch hands the
        // core (a clipped route tail can clamp into lava even when the end
        // point MoveTo2 probed was dry), so it takes the same magma verdict
        // as every spline waypoint before either launch below.
        WorldPosition movePosition = path.back();
        float checkedX = movePosition.getX();
        float checkedY = movePosition.getY();
        float checkedZ = movePosition.getZ();
        if (!DispatchPointMagmaChecked(bot, dispatchMove, checkedX, checkedY, checkedZ, "dispatch point"))
        {
            dispatchMove.setPath(TravelPath());
            return false;
        }
        movePosition = WorldPosition(movePosition.GetMapId(), checkedX, checkedY, checkedZ);
        if (!generatePath)
        {
            // A noPath/fly/swim leg keeps its plain launch (a MovePoint with
            // pathfinding): these legs asked for no module route, so only the
            // point itself is checked.
            uint32 moveOptions = (moveMode == FORCED_MOVEMENT_WALK) ? MOVE_WALK_MODE : MOVE_RUN_MODE;
            moveOptions |= MOVE_PATHFINDING;
            mm.MovePoint(movePosition.GetMapId(),
                movePosition.getX(),
                movePosition.getY(),
                movePosition.getZ(),
                moveOptions);
            CountWalkSent(ai, bot, botPos, {}, BlindWalk::kOnePoint, {}, {});
            dispatchMove.moveNote = ai::MoveNote::StoodPoint;
            WaitForReach(botPos.distance(movePosition));
            return true;
        }
        if (!WalkChecked(movePosition, moveMode == FORCED_MOVEMENT_WALK))
        {
            dispatchMove.setPath(TravelPath());
            return false;
        }
        CountWalkSent(ai, bot, botPos, {}, BlindWalk::kOnePoint, {}, {});
        dispatchMove.moveNote = ai::MoveNote::StoodPoint;
        return true;
    }

    bool const hazardRewrote = GeneratePathAvoidingHazards(path);
    if (path.size() < 2)
    {
        AI_VALUE(LastMovement&, "last movement").moveFailReason = MOVE_FAIL_HAZARD_SHORT;
        return false; // the hazard rewrite left nothing to walk
    }

    // The stored stretch only says where to go: ask the live navmesh for a
    // path from the bot to the leg's end and walk that instead; when the end
    // cannot be reached, try a nearer stored point (half the index, a bounded
    // number of times). Only on land, and never over a hazard rewrite (which
    // keeps its own bent shape): a mesh answer over a water or missing leg
    // must never replace the stored points. The fallback keeps today's stored
    // points, rate-limited on its own stamp so the lead can measure how often
    // it still runs.
    LastMovement& replayLog = AI_VALUE(LastMovement&, "last movement");
    BlindWalk::Course course; // for the counter after the launch
    bool roadWalk = false;    // for the "trips out of time" line
    ai::MoveNote sentNote = hazardRewrote ? ai::MoveNote::StoodHazard : ai::MoveNote::StoodWater;
    if (!hazardRewrote && ai::RouteReplayApplies(hazardRewrote,
            bot->IsInWater() || bot->IsUnderwater() || bot->HasMovementFlag(MOVEFLAG_SWIMMING) ||
            sServerFacade.IsUnderwater(bot)))
    {
        // A road (kKeptPointEntry) is walked as stored: the mesh leads up to its first point only.
        std::size_t firstKept = path.size();
        std::vector<PathNodePoint> const& steps = movePath.GetPath();
        for (std::size_t i = 0; i < steps.size() && i < path.size(); ++i)
            if (steps[i].type == PathNodeType::NODE_PATH && steps[i].entry == ai::kKeptPointEntry)
            {
                firstKept = i;
                break;
            }
        std::vector<std::size_t> const goals = ai::RouteReplayGoals(path.size(), firstKept,
            firstKept < path.size() ? std::sqrt(botPos.sqDistance2d(path[firstKept])) : 0.0f,
            firstKept < path.size() ? path[firstKept].getZ() - botPos.getZ() : 0.0f);
        std::vector<WorldPosition> replayPath;
        std::size_t replayedGoal = 0;
        course.asked = true;
        course.roadAt = firstKept;
        roadWalk = firstKept < path.size();
        sentNote = ai::MoveNote::StoodSaved;
        if (goals.empty())
        {
            if (roadWalk)
                sentNote = ai::MoveNote::StoodRoad;
            course.onRoad = firstKept < path.size();
            // On the road already. The launch puts the bot's place over the first point (MoveSplineInit::Launch), and the
            // leg's first point is the next one ahead: without this the bot would cut the corner there.
            if (path.front().distance(botPos) > 0.5f)
            {
                path.insert(path.begin(), botPos);
                course.shift = 1;
            }
        }
        else if (ReplayStoredLeg(bot, botPos, path, goals, firstKept, replayedGoal, replayPath))
        {
            // Walk the mesh's answer to the goal, then the stored tail past
            // it: progress (makeShortCut, leg chaining) still matches the
            // bot's position to stored points within TooCloseDistance.
            sentNote = replayedGoal + 1 == path.size() ? ai::MoveNote::StoodMap : ai::MoveNote::StoodMapPart;
            course.mapPoints = replayPath.size();
            course.shift = static_cast<std::ptrdiff_t>(replayPath.size()) - static_cast<std::ptrdiff_t>(replayedGoal + 1);
            replayPath.insert(replayPath.end(), path.begin() + replayedGoal + 1, path.end());
            path = std::move(replayPath);
            LiftWalkIntoWater(bot, path, tripEnd);
        }
        else
        {
            time_t const now = time(nullptr);
            if (now - replayLog.routeReplayLogAt >= kRouteReplayLogSeconds)
            {
                replayLog.routeReplayLogAt = now;
                TB_LOG_DETAIL("TortoiseBots: %s: route replay kept the stored leg (%u points) to %.1f %.1f %.1f",
                    bot->GetName(), static_cast<uint32>(path.size()),
                    path.back().getX(), path.back().getY(), path.back().getZ());
            }
        }
    }
    // Walked as stored (no map answer, in water, or bent round a hazard, which never moves the first point), and its first point is
    // where a kept route is taken up (kLeadPointEntry) or a road point: the bot goes there first. The launch puts the bot's place
    // over the first point.
    if (!course.mapPoints && !course.shift && !movePath.empty() && movePath.GetPath().front().isWalkable() &&
        (movePath.GetPath().front().entry == ai::kLeadPointEntry || movePath.GetPath().front().entry == ai::kKeptPointEntry) &&
        path.front().distance(botPos) > 0.5f)
    {
        path.insert(path.begin(), botPos);
        course.shift = 1;
    }

    std::vector<G3D::Vector3> pointPath = WorldPosition().toPointsArray(path);
    float size = WorldPosition().GetPathLength(path);

    LandWalkFloor::Points floorPoints;
    if (!PutPathOnFloor(bot, dispatchMove, pointPath, true, floorPoints))
        return false;
    LandWalkFloor::CountUnder(LandWalkFloor::Counters(), floorPoints);

    // The spline below is what moves the bot. The point generator stays under
    // it, aimed at the last CHECKED point: code that asks "is a walk in
    // flight" reads POINT_MOTION_TYPE (the ghost corpse run), and it re-paths
    // in the core when the speed changes. Created only here, after the magma
    // verdict, so a refused endpoint never reaches a generator and the one
    // created keeps any dry navmesh z the check restored.
    auto const startPoint = [&]
    {
        mm.MovePoint(path.back().GetMapId(), pointPath.back().x, pointPath.back().y, pointPath.back().z,
            (moveMode == FORCED_MOVEMENT_WALK ? MOVE_WALK_MODE : MOVE_RUN_MODE) | MOVE_PATHFINDING);
    };
    // It sends a path too. With ShowOnePathPerWalk players only get the route. A stop still goes out: Clear above has ended
    // the last walk, so the point movement finds none to stop, and any other stop is one that players need.
    bool const onePath = WalkPathPolicy::On().load(std::memory_order_acquire);
    {
        JumpRunHide const first(onePath ? bot : nullptr, JumpRunHide::Walk);
        startPoint();
    }
    uint32 const firstId = bot->movespline->GetId();

    Movement::MoveSplineInit init(*bot, "DispatchMovement");
    init.MovebyPath(pointPath);
    init.SetWalk(moveMode == FORCED_MOVEMENT_WALK);
    if (bot->GetTransport())
        init.SetTransport(bot->GetTransport()->GetGUIDLow());
    init.Launch();
    bool const refused = bot->movespline->GetId() == firstId;
    course.asked = course.asked && !refused;
    dispatchMove.moveNote = refused ? ai::MoveNote::StoodRefused : sentNote;
    if (roadWalk && !refused)
        AI_VALUE(TravelTarget*, "travel target")->MarkRoadTrip();
    CountWalkSent(ai, bot, botPos, course, refused ? BlindWalk::kRefused : hazardRewrote ? BlindWalk::kHazard : BlindWalk::kWater,
        pointPath, movePath.GetPath()); // never on a boat: MoveTo2 has left before
    dispatchMove.floorMark.Walk(LandWalkFloor::kMain, firstId, bot->movespline->GetId(), pointPath.back().x, pointPath.back().y, pointPath.back().z);
    if (onePath)
    {
        WalkPathPolicy::Count(WalkPathPolicy::Counters().walks);
        if (bot->movespline->GetId() == firstId && !bot->movespline->Finalized())
        {
            // The core refused the route and the bot walks the hidden path: start it again for players to see.
            WalkPathPolicy::Count(WalkPathPolicy::Counters().shown);
            mm.Clear();
            startPoint();
        }
    }
    // The spline keeps walking server-side; wake the next turn a margin
    // BEFORE this leg ends so the travel action can chain the next leg in
    // the same Execute instead of standing still until a fresh turn.
    float const chainMarginDist = static_cast<float>(TRAVEL_LEG_CHAIN_REMAIN_MS) / 1000.0f * bot->GetSpeed(MOVE_RUN);
    float const chainWait = size > chainMarginDist ? size - chainMarginDist : 0.0f;
    WaitForLeg(chainWait);
    return true;
}


Unit* MovementAction::GetMover(Player* bot)
{
    return bot;
}

static constexpr time_t kSwimHandoffLogSeconds = 10;

static void LogSwimHandoff(Player* bot, LastMovement& lastMove, const char* kind, const WorldPosition& endPos, float yd,
    uint32 coreType, size_t routePoints, float routeYd, const std::string& line)
{
    time_t const now = time(nullptr);
    if (lastMove.swimHandoffLogAt && now - lastMove.swimHandoffLogAt < kSwimHandoffLogSeconds)
        return;
    lastMove.swimHandoffLogAt = now;
    TB_LOG_DETAIL("TortoiseBots: %s: swim hand-off (%s) to %.1f %.1f %.1f, %.1f yd (core path 0x%x; own route %u points, "
        "%.1f yd; swim line: %s)", bot->GetName(), kind, endPos.getX(), endPos.getY(), endPos.getZ(), yd, coreType,
        static_cast<uint32>(routePoints), routeYd, line.c_str());
}

// The hand-off's refusal line (round 1, Codex + Opus 2026-10-25): a stall the hand-off will not take
// logs why, rate-limited on the same stamp as a taken hand-off, so the run leader can tell a stall
// from a quiet old-style failure. `kind` names the branch that refused ("core path", "core line",
// "swim out"); `reason` names the check ("clipped", "magma", "slime").
static void LogSwimHandoffRefused(Player* bot, LastMovement& lastMove, const char* kind, const char* reason,
    const WorldPosition& endPos, uint32 coreType, size_t routePoints, float routeYd)
{
    time_t const now = time(nullptr);
    if (lastMove.swimHandoffLogAt && now - lastMove.swimHandoffLogAt < kSwimHandoffLogSeconds)
        return;
    lastMove.swimHandoffLogAt = now;
    TB_LOG_DETAIL("TortoiseBots: %s: swim hand-off refused (%s: %s) to %.1f %.1f %.1f (core path 0x%x; own route %u points, "
        "%.1f yd)", bot->GetName(), kind, reason, endPos.getX(), endPos.getY(), endPos.getZ(), coreType,
        static_cast<uint32>(routePoints), routeYd);
}

// The rescue of a stalled swimmer (SwimStallTarget, then SwimHandoff) did not act: which bot, where, and why. On a
// stamp of its own, so the hand-off lines above keep their rate.
static constexpr uint32 kSwimDeclineLogMs = 60000;

static void LogSwimRescueDeclined(Player* bot, LastMovement& lastMove, const WorldPosition& endPos, const char* why,
    const char* core = "-")
{
    uint32 const nowMs = WorldTimer::getMSTime();
    if (lastMove.swimDeclineLogMs && WorldTimer::getMSTimeDiff(lastMove.swimDeclineLogMs, nowMs) < kSwimDeclineLogMs)
        return;
    lastMove.swimDeclineLogMs = nowMs ? nowMs : 1;
    TB_LOG_DETAIL("TortoiseBots: swim rescue declined bot=%s at=map %u (%.1f %.1f %.1f) to=map %u (%.1f %.1f %.1f) why=%s core=%s",
        bot->GetName(), bot->GetMapId(), bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(), endPos.GetMapId(),
        endPos.getX(), endPos.getY(), endPos.getZ(), why, core);
}

// A hand-off leg run through the SAME ClipPath (hostile/hazard + packHold) as an ordinary route (round
// 1: the hand-off used to run before ClipPath and swim through packs, enemies and hazards). Each 2-point
// segment is clipped on its own: the brief's "2-point line" has no travelled tail, so the window start
// cannot cut it, but an enemy ("ClipPath" melee clip), a hazard or a pack hold on the segment shortens
// it and the hand-off is refused. Returns false when any segment clips.
static constexpr float kSwimLegClipStepYd = 4.0f;

static bool SwimHandoffLegClear(PlayerbotAI* ai, Unit* mover, bool ignoreEnemyTargets, PackHoldResult* packHold,
    const std::vector<WorldPosition>& leg)
{
    if (leg.size() < 2)
        return false;
    for (size_t i = 1; i < leg.size(); ++i)
    {
        // ClipPath only looks at the path's points: a bare 2-point segment would check nothing between its
        // ends (wow review). Points every kSwimLegClipStepYd, as dense as an ordinary route, so a hostile or a
        // hazard inside the segment erases its end.
        std::vector<WorldPosition> points{ leg[i - 1] };
        float const segYd = leg[i - 1].distance(leg[i]);
        int const steps = static_cast<int>(segYd / kSwimLegClipStepYd);
        for (int k = 1; k <= steps; ++k)
        {
            float const t = k * kSwimLegClipStepYd / segYd;
            if (t >= 1.0f)
                break;
            points.push_back(WorldPosition(leg[i].GetMapId(),
                leg[i - 1].getX() + (leg[i].getX() - leg[i - 1].getX()) * t,
                leg[i - 1].getY() + (leg[i].getY() - leg[i - 1].getY()) * t,
                leg[i - 1].getZ() + (leg[i].getZ() - leg[i - 1].getZ()) * t));
        }
        points.push_back(leg[i]);
        TravelPath clipped;
        clipped.addPath(points);
        clipped.ClipPath(ai, mover, ignoreEnemyTargets, packHold);
        // Any clip shortens the segment: the walked route would not be the validated line. ClipPath first
        // cuts the path to the mover's next point, and a segment that starts on the mover itself (a swim-out's
        // first leg starts at the bot's own spot) always loses that start: getNextPoint moves on from a 0 yd
        // point. That is no clip; a clip is a lost end. (Shore rerun 2026-12-15: all 40 swim-outs "clipped",
        // none ever taken in any log.)
        std::vector<WorldPosition> const kept = clipped.GetPointPath();
        if (kept.empty() || kept.back().distance(leg[i]) > 0.1f)
            return false;
    }
    return true;
}

// The stall rows in bot_events.csv (Jeff 2026-12-15: water-to-land links and offmesh candidates from them).
// SwimStallNoDry: info1 the destination "map x y z", info2 the stall spot "x y z", info3 the route's first
// dry point with a floor under it at any distance "x y z" or "none". SwimStallOut: info1 the destination
// "map x y z", info2 the stall spot, info3 the dry target, info4 where the bot was on its first move out of
// the water, info5 the seconds from the hand-off. A stall hand-off older than this leaves no row.
static constexpr uint32 kSwimStallOutForgetMs = 120000;

static std::string StallPos(WorldPosition const& p)
{
    char buf[64];
    snprintf(buf, sizeof(buf), "%.1f %.1f %.1f", p.getX(), p.getY(), p.getZ());
    return buf;
}

static std::string StallMapPos(WorldPosition const& p)
{
    return std::to_string(p.GetMapId()) + " " + StallPos(p);
}

// SwimPathPolicy.h ChooseSwimHandoff: a bot in water whose own route makes no progress hands the move to the
// core's own swim (0x81 or the mid-water 0x11 shortcut via MovePoint with pathfinding, 0x1 by walking the
// module's spline over the core's clipped points) or swims up and out to a shore point at the waterline.
// Round 1 runs every hand-off route through the SAME ClipPath (hostile/hazard + packHold) as an ordinary route,
// guards the walked 0x1 path (not the chord) against magma, and refuses slime and groundless swim-out ends. The
// cheap gates come first: a route that walks never costs a path query.
MovementAction::SwimHandoffResult MovementAction::SwimHandoff(const WorldPosition& startPos, const WorldPosition& moveEnd,
    TravelPath& movePath, LastMovement& lastMove, PackHoldResult* packHold, bool ignoreEnemyTargets)
{
    if (!(bot->IsInWater() || bot->IsUnderwater() || bot->HasMovementFlag(MOVEFLAG_SWIMMING)))
    {
        lastMove.swimStallAnchorMs = 0; // out of the water: a new swim starts a new stall clock
        // A stall hand-off's bot is out of the water: its SwimStallOut row, the spot it is at on this first
        // dry move (within a move tick of where it left the water).
        if (lastMove.swimStallOutMs)
        {
            uint32 const tookMs = WorldTimer::getMSTimeDiff(lastMove.swimStallOutMs, WorldTimer::getMSTime());
            lastMove.swimStallOutMs = 0;
            if (tookMs <= kSwimStallOutForgetMs)
                sPlayerbotAIConfig.logEvent(ai, "SwimStallOut", StallMapPos(lastMove.swimStallDest), StallPos(lastMove.swimStallOutFrom),
                    StallPos(lastMove.swimStallOutTarget), StallPos(startPos), std::to_string(tookMs / 1000) + "." + std::to_string(tookMs % 1000 / 100));
        }
        return SwimHandoffResult::NotTaken;
    }
    // Round 1 (a): a follow that holds before packs keeps the old behaviour: never hand off.
    if (packHold != nullptr)
        return SwimHandoffResult::NotTaken;
    std::vector<WorldPosition> const route = movePath.GetPointPath();
    // The end the hand-off judges and moves to: the move's end, or for a stalled swimmer the first dry
    // route point (SwimPathPolicy.h kSwimStallMs).
    WorldPosition endPos = moveEnd;
    bool const stalled = SwimStallTarget(startPos, moveEnd, route, lastMove, endPos);
    // The stalled route's head against the water (wow, Balor stall 2026-12-16): does the route the swimmer
    // will not follow run along the sea floor under it? The first five points' "z/level" (level the water
    // surface there, "-" for none), on the hand-off log's rate, ahead of its own line.
    if (stalled && (!lastMove.swimHandoffLogAt || time(nullptr) - lastMove.swimHandoffLogAt >= kSwimHandoffLogSeconds))
    {
        std::string head;
        for (size_t i = 0; i < route.size() && i < 5; ++i)
        {
            float const level = route[i].getWaterLevel();
            char part[48];
            if (level > INVALID_HEIGHT)
                snprintf(part, sizeof(part), "%s%.1f/%.1f", i ? " " : "", route[i].getZ(), level);
            else
                snprintf(part, sizeof(part), "%s%.1f/-", i ? " " : "", route[i].getZ());
            head += part;
        }
        float const toSecond = route.size() > 1 ? std::sqrt(startPos.sqDistance2d(route[1])) : 0.0f;
        TB_LOG_DETAIL("TortoiseBots: %s: swim stall route head at %.1f %.1f %.1f (level %.1f; point 2 %.1f yd off): %s", bot->GetName(),
            startPos.getX(), startPos.getY(), startPos.getZ(), startPos.getWaterLevel(), toSecond, head.c_str());
    }
    ai::SwimHandoffFacts f;
    f.inWater = true;
    f.stalled = stalled;
    f.surfaceBandYd = stalled ? ai::kSwimStallSurfaceBandYd : ai::kSwimOutSurfaceBandYd;
    f.excluded = ai->IsRealPlayer() || bot->GetTransport() || bot->IsFlying() || bot->IsTaxiFlying() ||
        endPos.GetMapId() != bot->GetMapId();
    // Log only: a stalled swimmer that gets no way out says why.
    auto const declined = [&](const char* why, const char* core = "-")
    {
        if (stalled)
            LogSwimRescueDeclined(bot, lastMove, moveEnd, why, core);
    };
    // Round 1: a 1-point route far away is not "no progress": its distance is its progress.
    f.routeEndFromBot = route.empty() ? 0.0f : route.back().distance(startPos);
    f.endFromBot = startPos.distance(endPos);
    if (f.excluded || (!f.stalled && (!(f.endFromBot > ai::kSwimNoProgressYd) || f.routeEndFromBot > ai::kSwimNoProgressYd)))
    {
        declined("excluded");
        return SwimHandoffResult::NotTaken;
    }

    PathFinder path(bot);
    WorldPosition::ExcludeSteepSlopes(path);
    path.calculate(endPos.getX(), endPos.getY(), endPos.getZ(), false);
    f.coreType = static_cast<uint32>(path.getPathType());
    Vector3 const coreEnd = path.getActualEndPosition();
    Map* const map = bot->GetMap();
    bool const isShortcut0x11 = f.coreType == (ai::kPathTypeNormal | ai::kPathTypeNotUsingPath);
    f.coreLineHitsModel = isShortcut0x11
        ? map->FindCollisionModel(startPos.getX(), startPos.getY(), startPos.getZ(),
            coreEnd.x, coreEnd.y, coreEnd.z + 0.5f) != nullptr
        : map->FindCollisionModel(startPos.getX(), startPos.getY(), startPos.getZ(),
            coreEnd.x, coreEnd.y, coreEnd.z) != nullptr;
    TerrainInfo const* const terrain = map->GetTerrain();
    GridMapLiquidData here{};
    f.swimmableHere = terrain->IsSwimmable(startPos.getX(), startPos.getY(), startPos.getZ(), 1.5f, &here);
    f.endSwimmable = terrain->IsSwimmable(endPos.getX(), endPos.getY(), endPos.getZ());
    // Karazhan Crypt shaft dive (Fix 2): for the mid-water 0x11 shortcut, the end must be in water too.
    // Sampled at +0.5 yd like SwimPathFits' sight test, so the floor under the end is not read as a wall.
    if (f.coreType == (ai::kPathTypeNormal | ai::kPathTypeNotUsingPath))
    {
        GridMapLiquidData endData{};
        std::uint32_t const endStatus = terrain->getLiquidStatus(endPos.getX(), endPos.getY(), endPos.getZ() + 0.5f,
            ai::kSwimLiquidRequest, &endData);
        f.endInWater = ai::SwimSampleInWater(endStatus, endData.type_flags);
    }
    f.endGroundYd = std::sqrt(startPos.sqDistance2d(endPos));
    float const surfaceZ = here.level - ai::kSwimOutSurfaceDepthYd;
    f.endFromSurfaceYd = f.swimmableHere ? endPos.getZ() - here.level : 1000.0f;
    // Round 1: the swim-out end must have ground under it (a floor query within 1 yd below it).
    if (f.swimmableHere && !f.endSwimmable)
    {
        float const floorZ = map->GetHeight(endPos.getX(), endPos.getY(), endPos.getZ() + 0.5f);
        f.endHasGround = floorZ > INVALID_HEIGHT && endPos.getZ() - floorZ >= 0.0f && endPos.getZ() - floorZ <= 1.0f;
    }
    else
        f.endHasGround = false;
    f.surfaceLineClear = f.swimmableHere &&
        map->isInLineOfSight(startPos.getX(), startPos.getY(), startPos.getZ() + 0.5f,
            startPos.getX(), startPos.getY(), surfaceZ, true) &&
        map->isInLineOfSight(startPos.getX(), startPos.getY(), surfaceZ,
            endPos.getX(), endPos.getY(), endPos.getZ() + 0.5f, true);
    ai::SwimHandoff const kind = ai::ChooseSwimHandoff(f);
    // Round 1: name the stall the hand-off will not take (the brief's "model on the line, over
    // 100 yd" cases), rate-limited on the hand-off stamp. Anything else silent stays silent: it is
    // the old behaviour (on land, walking, a land line, a partial path), not a stall. Fix 2 covers the
    // 0x11 shortcut too when both ends are in water; a refused 0x11 falls through to the swim-out below.
    bool const swimShortcutWanted = f.coreType == (ai::kPathTypeNormal | ai::kPathTypeUnderwater) ||
        (f.coreType == (ai::kPathTypeNormal | ai::kPathTypeNotUsingPath) && f.swimmableHere && f.endInWater);
    if (kind == ai::SwimHandoff::None)
    {
        if (f.inWater && !f.excluded && f.endFromBot > ai::kSwimNoProgressYd &&
            f.routeEndFromBot <= ai::kSwimNoProgressYd && swimShortcutWanted)
        {
            if (f.coreLineHitsModel)
                LogSwimHandoffRefused(bot, lastMove, "core line", "model on the line", endPos, f.coreType,
                    route.size(), f.routeEndFromBot);
            else if (!(f.endFromBot <= ai::kSwimHandoffMaxLineYd))
                LogSwimHandoffRefused(bot, lastMove, "core line", "over 100 yd", endPos, f.coreType,
                    route.size(), f.routeEndFromBot);
        }
        declined(ai::SwimOutMiss(f), ai::SwimCoreLineMiss(f));
        return SwimHandoffResult::NotTaken;
    }

    // The 0x1 core path, as the module's own spline over the core's points (round 1 (b)/(2)):
    // the core's MovePoint would recompute a different route; the module walks exactly the path
    // it validated. It runs through the SAME ClipPath (hostile/hazard + packHold) as an ordinary
    // route; a cut route is dispatched when 2+ points remain, else the hand-off is refused.
    // path.getPath()[0] is the bot's own spot, so it is kept once, not duplicated (a zero-length
    // first leg would freeze the spline: Launch overwrites legs[0] with the live position).
    std::vector<WorldPosition> coreRoute;
    if (kind == ai::SwimHandoff::CoreLine && f.coreType == ai::kPathTypeNormal)
    {
        for (G3D::Vector3 const& p : path.getPath())
        {
            WorldPosition const wp(bot->GetMapId(), p.x, p.y, p.z);
            if (coreRoute.empty() && wp.distance(startPos) < 0.1f)
                continue;
            coreRoute.push_back(wp);
        }
        coreRoute.insert(coreRoute.begin(), startPos);
        if (coreRoute.size() < 2)
        {
            declined("core-path-empty");
            return SwimHandoffResult::NotTaken;
        }
        TravelPath clipped;
        clipped.addPath(coreRoute);
        clipped.ClipPath(ai, bot, ignoreEnemyTargets, packHold);
        std::vector<WorldPosition> const kept = clipped.GetPointPath();
        if (kept.size() < coreRoute.size())
        {
            if (kept.size() < 2)
            {
                LogSwimHandoffRefused(bot, lastMove, "core path", "clipped", endPos, f.coreType, route.size(),
                    f.routeEndFromBot);
                declined("clipped");
                lastMove.moveNote = ai::MoveNote::SwimClipped;
                return SwimHandoffResult::Refused;
            }
            coreRoute = kept;
        }
    }

    // The line the bot will take, for the magma/slime guard, the clip check and the spline.
    std::vector<WorldPosition> linePoints{ startPos };
    if (kind == ai::SwimHandoff::CoreLine)
    {
        if (f.coreType == ai::kPathTypeNormal)
            linePoints = coreRoute;
        else
            linePoints.push_back(WorldPosition(bot->GetMapId(), coreEnd.x, coreEnd.y, coreEnd.z));
    }
    else
    {
        if (ai::SwimOutNeedsRise(startPos.getZ(), here.level))
            linePoints.push_back(WorldPosition(bot->GetMapId(), startPos.getX(), startPos.getY(), surfaceZ));
        linePoints.push_back(endPos);
    }
    // Fix 2: the 0x11 shortcut is a straight swim line like 0x81: same ClipPath, and the magma/slime guard below
    // runs for it too.
    bool const swimShortcut = f.coreType == (ai::kPathTypeNormal | ai::kPathTypeUnderwater) || f.coreType ==
        (ai::kPathTypeNormal | ai::kPathTypeNotUsingPath);
    if (kind == ai::SwimHandoff::SwimOut || swimShortcut)
    {
        if (!SwimHandoffLegClear(ai, bot, ignoreEnemyTargets, packHold, linePoints))
        {
            LogSwimHandoffRefused(bot, lastMove,
                kind == ai::SwimHandoff::CoreLine ? "core line" : "swim out", "clipped", endPos, f.coreType,
                route.size(), f.routeEndFromBot);
            declined("clipped");
            lastMove.moveNote = ai::MoveNote::SwimClipped;
            return SwimHandoffResult::Refused;
        }
    }
    // Round 3 (Codex HIGH 2026-10-25): CutPathBeforeMagma spends one
    // route-wide budget of kMagmaMaxInteriorSamples interior samples (~96
    // yd); past it later legs are checked only at their endpoints, so
    // slime/magma between two safe late waypoints is missed. A hand-off route
    // longer than the budget covers at full density is refused instead (the
    // bot keeps the old behaviour); other callers keep the shared budget.
    std::vector<ai::MagmaPoint> guardRoute;
    guardRoute.reserve(linePoints.size());
    for (WorldPosition const& p : linePoints)
    {
        ai::MagmaPoint m;
        m.x = p.getX();
        m.y = p.getY();
        m.z = p.getZ();
        guardRoute.push_back(m);
    }
    if (ai::MagmaGuardApplies(map->IsDungeon()) && ai::MagmaRouteTooLongToCheck(guardRoute))
    {
        LogSwimHandoffRefused(bot, lastMove,
            kind == ai::SwimHandoff::CoreLine ? "core line" : "swim out", "route too long to check", endPos,
            f.coreType, route.size(), f.routeEndFromBot);
        declined("too-long-to-check");
        lastMove.moveNote = ai::MoveNote::SwimTooLong;
        return SwimHandoffResult::Refused;
    }
    TravelPath line;
    line.addPath(linePoints);
    WorldPosition hazardAt;
    // Round 2: ONE sampled liquid-hazard guard for magma AND slime (Codex HIGH
    // 2026-10-25): the old waypoint-only slime loop checked only the route's
    // points, so a leg between two safe points could cross a slime pool. Now
    // the hand-off routes (0x81, 0x1, swim-out) sample every leg for slime
    // exactly as for magma (same CutPathBeforeMagma spacing and traversal);
    // slime off would be the old missed crossing.
    bool hazardIsSlime = false;
    if (ai::MagmaGuardApplies(map->IsDungeon()) &&
        RouteEntersLiquidHazard(bot, startPos, line, hazardAt, true, hazardIsSlime))
    {
        if (hazardIsSlime)
        {
            lastMove.setPath(TravelPath());
            lastMove.moveFailReason = MOVE_FAIL_MAGMA;
            LogSwimHandoffRefused(bot, lastMove,
                kind == ai::SwimHandoff::CoreLine ? "core line" : "swim out", "slime", endPos, f.coreType,
                route.size(), f.routeEndFromBot);
            declined("slime");
        }
        else
        {
            lastMove.setPath(TravelPath());
            RefuseMagmaMove(bot, lastMove, endPos, hazardAt, &startPos, "swim");
            LogSwimHandoffRefused(bot, lastMove,
                kind == ai::SwimHandoff::CoreLine ? "core line" : "swim out", "magma", endPos, f.coreType,
                route.size(), f.routeEndFromBot);
            declined("magma");
        }
        return SwimHandoffResult::Refused;
    }

    // The taken line only: a 0x11 that fell to SwimOut logs the swim-out line, never the refused shortcut.
    std::string const why = kind == ai::SwimHandoff::CoreLine && swimShortcut
        ? WorldPosition::SwimLineWhy({ startPos, linePoints.back() }, bot) : std::string("-");
    MotionMaster& mm = *bot->GetMotionMaster();
    mm.Clear();
    float length = 0.0f;
    if (kind == ai::SwimHandoff::CoreLine && f.coreType == ai::kPathTypeNormal)
    {
        // Launch exactly the validated (and clipped) path: the module's own spline over those
        // points, as DispatchMovement walks an ordinary route (no fresh core recompute).
        std::vector<G3D::Vector3> pointPath = WorldPosition().toPointsArray(linePoints);
        length = WorldPosition().GetPathLength(linePoints);
        Movement::MoveSplineInit init(*bot, "SwimHandoffCore");
        init.MovebyPath(pointPath);
        init.SetWalk(false);
        init.Launch();
    }
    else if (kind == ai::SwimHandoff::CoreLine)
    {
        mm.MovePoint(endPos.GetMapId(), endPos.getX(), endPos.getY(), endPos.getZ(), MOVE_RUN_MODE | MOVE_PATHFINDING);
        length = path.Length() > 0.0f ? path.Length() : f.endFromBot;
    }
    else
    {
        Movement::PointsArray points;
        for (WorldPosition& p : linePoints)
            points.push_back(p.getVector3());
        for (size_t i = 1; i < points.size(); ++i)
            length += (points[i] - points[i - 1]).length();
        Movement::MoveSplineInit init(*bot, "SwimOut");
        init.MovebyPath(points);
        init.SetWalk(false);
        init.Launch();
    }
    lastMove.setPath(TravelPath()); // not reused: the next try asks again
    lastMove.movePathType = f.coreType;
    lastMove.moveFailReason = MOVE_FAIL_NONE;
    lastMove.moveNote = ai::MoveNote::StoodSwim;
    WaitForReach(length);
    LogSwimHandoff(bot, lastMove, kind == ai::SwimHandoff::CoreLine ? (stalled ? "stall, core line" : "core line")
        : (stalled ? "stall, swim out" : "swim out"), endPos, length, f.coreType, route.size(), f.routeEndFromBot, why);
    if (stalled)
    {
        ++lastMove.swimStallTries;
        lastMove.swimStallOutMs = WorldTimer::getMSTime() ? WorldTimer::getMSTime() : 1;
        lastMove.swimStallOutFrom = startPos;
        lastMove.swimStallOutTarget = endPos;
    }
    lastMove.swimStallAnchorMs = 0; // a hand-off taken starts the stall clock again
    return SwimHandoffResult::Moving;
}

// The swim stall trigger (SwimPathPolicy.h kSwimStallMs; wow review 2026-12-15). Keeps the bot's stall
// anchor: its real position (a frozen swimmer still reports moving), counted only while it holds a route
// of 2+ points out of combat and not casting. A stalled bot gets the first route point that is dry
// (not swimmable) with a floor within 1 yd under it, within kSwimOutMaxGroundYd on the ground plane, in
// `target`; at most kSwimStallMaxTries per destination. False: not stalled, or no such point (logged).
// A bank near a stalled swimmer (SwimPathPolicy.h kSwimShoreRingsYd): the ring spots whose floor is dry and
// at the water's surface, best detour toward the destination first, the first one in sight. The hand-off's
// own gates (ground, surface band, the surface line, ClipPath) still judge it.
bool MovementAction::SwimShoreNearBot(const WorldPosition& startPos, const WorldPosition& moveEnd, WorldPosition& target)
{
    Map* const map = bot->GetMap();
    TerrainInfo const* const terrain = map->GetTerrain();
    float const surfaceZ = startPos.getWaterLevel();
    if (!(surfaceZ > INVALID_HEIGHT))
        return false;
    struct Spot { float score; float x, y, z; };
    std::vector<Spot> spots;
    for (float const r : ai::kSwimShoreRingsYd)
    {
        for (int deg = 0; deg < 360; deg += ai::kSwimShoreBearingDeg)
        {
            float const a = deg * float(M_PI) / 180.0f;
            float const x = startPos.getX() + r * std::cos(a);
            float const y = startPos.getY() + r * std::sin(a);
            float const floorZ = map->GetHeight(x, y, surfaceZ + ai::kSwimStallSurfaceBandYd + 2.0f);
            if (!(floorZ > INVALID_HEIGHT) || !ai::SwimShoreBank(floorZ, surfaceZ))
                continue;
            if (terrain->IsSwimmable(x, y, floorZ + 0.5f))
                continue;
            WorldPosition const spot(startPos.GetMapId(), x, y, floorZ);
            float const toDest = moveEnd.GetMapId() == startPos.GetMapId() ? spot.distance(moveEnd) : 0.0f;
            spots.push_back({ ai::SwimShoreScore(r, toDest), x, y, floorZ });
        }
    }
    std::sort(spots.begin(), spots.end(), [](Spot const& a, Spot const& b) { return a.score < b.score; });
    int checks = 0;
    for (Spot const& s : spots)
    {
        if (++checks > ai::kSwimShoreMaxSightChecks)
            break;
        if (!map->isInLineOfSight(startPos.getX(), startPos.getY(), startPos.getZ() + 1.0f, s.x, s.y, s.z + 1.5f, true))
            continue;
        // A slope up from the water, not a bank face or a pier top (SwimPathPolicy.h SwimShoreClimbOut).
        float floors[16];
        float const dx = startPos.getX() - s.x;
        float const dy = startPos.getY() - s.y;
        float const len = std::sqrt(dx * dx + dy * dy);
        int count = 1;
        floors[0] = s.z;
        for (float d = ai::kSwimShoreClimbStepYd; d < len && count < 16; d += ai::kSwimShoreClimbStepYd)
            floors[count++] = map->GetHeight(s.x + dx * d / len, s.y + dy * d / len, surfaceZ + ai::kSwimStallSurfaceBandYd + 2.0f);
        if (!ai::SwimShoreClimbOut(floors, count, surfaceZ))
            continue;
        target = WorldPosition(startPos.GetMapId(), s.x, s.y, s.z);
        return true;
    }
    return false;
}

bool MovementAction::SwimStallTarget(const WorldPosition& startPos, const WorldPosition& moveEnd,
    std::vector<WorldPosition> const& route, LastMovement& lastMove, WorldPosition& target)
{
    uint32 const nowMs = WorldTimer::getMSTime();
    bool const countable = route.size() >= 2 && !bot->IsInCombat() && !bot->IsNonMeleeSpellCasted(false);
    if (!countable)
    {
        lastMove.swimStallAnchorMs = 0;
        return false;
    }
    // A new anchor when there is none, on another map (a teleport), the bot has moved off it, or the last
    // look was too long ago (an idle float is not a stall).
    uint32 const sinceSeenMs = lastMove.swimStallAnchorMs ? WorldTimer::getMSTimeDiff(lastMove.swimStallSeenMs, nowMs) : 0;
    lastMove.swimStallSeenMs = nowMs;
    if (!lastMove.swimStallAnchorMs || lastMove.swimStallAnchor.GetMapId() != startPos.GetMapId() ||
        !ai::SwimStallKeepsAnchor(startPos.distance(lastMove.swimStallAnchor), sinceSeenMs, lastMove.moveWaitMs))
    {
        lastMove.swimStallAnchor = startPos;
        lastMove.swimStallAnchorMs = nowMs ? nowMs : 1;
        return false;
    }
    if (!ai::SwimStalled(startPos.distance(lastMove.swimStallAnchor), WorldTimer::getMSTimeDiff(lastMove.swimStallAnchorMs, nowMs)))
        return false;
    if (lastMove.swimStallDest.GetMapId() != moveEnd.GetMapId() || lastMove.swimStallDest.distance(moveEnd) > 5.0f)
    {
        lastMove.swimStallDest = moveEnd;
        lastMove.swimStallTries = 0;
    }
    float const routeYd = route.back().distance(startPos);
    if (lastMove.swimStallTries >= ai::kSwimStallMaxTries)
    {
        if (lastMove.swimStallTries == ai::kSwimStallMaxTries) // once per destination
        {
            lastMove.swimHandoffLogAt = 0; // past the 10 s limiter: this line must print
            LogSwimHandoffRefused(bot, lastMove, "stall", "tries used up, the old way on", moveEnd, 0, route.size(), routeYd);
            ++lastMove.swimStallTries;
        }
        LogSwimRescueDeclined(bot, lastMove, moveEnd, "tries-used-up");
        return false;
    }
    Map* const map = bot->GetMap();
    TerrainInfo const* const terrain = map->GetTerrain();
    WorldPosition const* nextDry = nullptr; // the first dry point at any distance, for the SwimStallNoDry row
    float along = 0.0f;
    for (size_t i = 1; i < route.size(); ++i)
    {
        WorldPosition const& p = route[i];
        if (p.GetMapId() != startPos.GetMapId())
            break;
        along += route[i - 1].distance(p);
        // The target only within kSwimStallRouteYd along the route: where the route comes back near the
        // bot after a long way out may be another shore (wow review). Further on, only the row's point.
        bool const inReach = along <= ai::kSwimStallRouteYd && std::sqrt(startPos.sqDistance2d(p)) <= ai::kSwimOutMaxGroundYd;
        if (!inReach && nextDry)
        {
            if (along > ai::kSwimStallRouteYd)
                break;
            continue;
        }
        if (terrain->IsSwimmable(p.getX(), p.getY(), p.getZ()))
            continue;
        float const floorZ = map->GetHeight(p.getX(), p.getY(), p.getZ() + 0.5f);
        if (!(floorZ > INVALID_HEIGHT && p.getZ() - floorZ >= 0.0f && p.getZ() - floorZ <= 1.0f))
            continue;
        if (inReach)
        {
            target = p;
            return true;
        }
        nextDry = &p;
    }
    if (SwimShoreNearBot(startPos, moveEnd, target))
        return true;
    LogSwimHandoffRefused(bot, lastMove, "stall", "no dry route point or shore within 30 yd", moveEnd, 0, route.size(), routeYd);
    sPlayerbotAIConfig.logEvent(ai, "SwimStallNoDry", StallMapPos(moveEnd), StallPos(startPos), nextDry ? StallPos(*nextDry) : std::string("none"));
    LogSwimRescueDeclined(bot, lastMove, moveEnd, "no-dry-spot");
    lastMove.swimStallAnchorMs = 0; // asked again only after another full stall
    return false;
}

 
 bool MovementAction::MoveTo2(const WorldPosition& endPos, bool idle, bool react, bool noPath, bool ignoreEnemyTargets, PackHoldResult* packHold, const char* castCancelSite)
{
    LastMovement& lastMove = AI_VALUE(LastMovement&, "last movement");
    // Turn profile: the stretches of one move. Run U (2026-12-14 05:42) put 1.2 ms of every
    // "move to travel target" outside the route, shortcut and clip steps timed so far.
    static uint16_t profSetupSlot = 0, profResolveSlot = 0, profShapeSlot = 0, profPreSlot = 0, profDispatchSlot = 0;
    ai::turnprof::SectionSequence profMove;
    profMove.Next(profSetupSlot, "move setup");
    // Its own "no route yet" flag only: a move outside the three travel moves (a follow step) sets it too when it meets
    // a plan still out, and nobody takes it there. The next travel move on this thread, of any bot, that really failed
    // then took it and reported done.
    if (ai::turndeadline::TakeMoveAbort())
        ai::asyncplan::TheStats().flagLeft.fetch_add(1, std::memory_order_relaxed);
    // A new try: its own fail reason and path type only (the FAILED line's note).
    lastMove.moveNote = ai::MoveNote::None;
    ++lastMove.moveTries;
    lastMove.moveFailReason = MOVE_FAIL_NONE;
    lastMove.movePathType = 0;

    if (!endPos.isValid())
    {
        lastMove.moveFailReason = MOVE_FAIL_INVALID_DEST;
        return false;
    }

    // A bound run's bot never leaves the plan's map by its own move (pip S2
    // Deadmines 2026-10-26: a player's ghost outside made the follow ping-pong
    // through the portal). The cheap map compare comes first, so the run lookup
    // runs only for a cross-map destination.
    if (endPos.GetMapId() != bot->GetMapId() &&
        ai::BoundRunRefusesMapChange(bot->GetMapId(), endPos.GetMapId(), TortoiseBots::BotCommands::BoundRunPlanMap(bot)))
    {
        // A walk already headed off the map (built before the run bound it) is dropped too.
        if (!lastMove.lastPath.empty() && lastMove.lastPath.GetBack().GetMapId() != bot->GetMapId())
        {
            lastMove.clear();
            ai->StopMoving();
        }
        lastMove.moveFailReason = MOVE_FAIL_BOUND_RUN_MAP;
        return false;
    }

    UpdateMovementState();

    if (!ai->CanMove())
    {
        lastMove.moveFailReason = MOVE_FAIL_CANT_MOVE;
        return false;
    }

    // Magma guard (MagmaHazardPolicy.h, RFC r3-19z20): on an instance map no
    // move ends in magma and no route walks into it (a bot already in magma
    // may walk out). The refusal memory is checked first: a destination
    // refused in the last kMagmaRefusalSeconds costs no terrain query.
    bool const magmaGuard = ai::MagmaGuardApplies(bot->GetMap()->IsDungeon());
    if (magmaGuard)
    {
        if (ai::MagmaRefusalActive(lastMove.magmaRefusal, endPos.GetMapId(), endPos.getX(), endPos.getY(), endPos.getZ(),
                bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(), static_cast<std::int64_t>(time(nullptr))))
        {
            lastMove.moveFailReason = MOVE_FAIL_MAGMA;
            return false;
        }
        ai::MagmaMoveProbe const endMove = ai::MagmaAtMoveZ(bot, endPos.getX(), endPos.getY(), endPos.getZ());
        if (endMove.moveInMagma)
        {
            NoteMagmaSeenOnMap(endPos.GetMapId());
            // A dry navmesh z above the clamp is the floor the module sends
            // instead (DispatchMovement); only a clamp the navmesh cannot
            // rescue refuses the destination.
            if (ai::PlanMagmaMoveZ(true, endMove.moveInMagma, endMove.navmeshDry, endMove.navmeshZ,
                    endMove.moveZ) == ai::MagmaMoveZPlan::Refuse)
            {
                WorldPosition const magmaAt(endPos.GetMapId(), endPos.getX(), endPos.getY(), endMove.moveZ);
                LogMagmaMoveZ(bot, lastMove, "end point", endPos.getX(), endPos.getY(), endMove);
                RefuseMagmaMove(bot, lastMove, endPos, magmaAt, nullptr, "end point");
                return false;
            }
            LogMagmaMoveZ(bot, lastMove, "end point", endPos.getX(), endPos.getY(), endMove);
        }
    }

    Unit* mover = GetMover(bot);

    bool detailedMove = ai->AllowActivity(DETAILED_MOVE_ACTIVITY, true);
    if (!detailedMove && lastMove.nextTeleport)
    {
        time_t now = time(0);
        if (lastMove.nextTeleport > now)
        {
            SetDuration((lastMove.nextTeleport - now) * 1000);
            lastMove.moveNote = ai::MoveNote::StoodTeleport;
            return true;
        }
    }
    else
        lastMove.nextTeleport = 0;

    if (WaitForTransport())
    {
        lastMove.moveNote = ai::MoveNote::StoodTransport;
        return true;
    }

    WorldPosition startPos(bot);
    float totalDistance = startPos.distance(endPos);
    float maxDistChange = totalDistance * 0.1f;

    if (totalDistance < sPlayerbotAIConfig.targetPosRecalcDistance)
    {
        if (!lastMove.lastPath.empty() && lastMove.lastPath.GetBack().distance(endPos) <= totalDistance)
            lastMove.clear();

        if (mover == bot)
            ai->StopMoving();
        else
            mover->StopMoving();

        lastMove.moveFailReason = MOVE_FAIL_ARRIVED;
        return false;
    }

    WorldPosition flyMovePosition;
    if (FlyDirect(startPos, endPos, flyMovePosition, lastMove.lastPath))
    {
        lastMove.moveNote = ai::MoveNote::StoodFly;
        return true;
    }


    bool isWalking = false;

    profMove.Next(profResolveSlot, "move resolve path");
    WorldPosition::LastPathStepType() = 0;
    TravelPath movePath = ResolveMovePath(startPos, endPos, mover, lastMove);
    lastMove.movePathType = WorldPosition::LastPathStepType();
    // AiPlayerbot.AsyncMovePlanWaitMs: the caller reports a turn without a route as done, and the engine then waits this
    // action's duration, which is still the last move's (seconds). So this turn asks for a wait of its own (the engine
    // takes it). The duration and moveWaitMs stay: no move was sent.
    auto const waitForRoute = []()
    {
        uint32 const waitMs = ai::asyncplan::WaitMs().load(std::memory_order_relaxed);
        if (ai::asyncplan::SetsWait(waitMs, ai::turndeadline::InYieldScope()))
            ai::asyncplan::TurnWaitMs() = ai::asyncplan::BoundWait(waitMs, sPlayerbotAIConfig.reactDelay,
                sPlayerbotAIConfig.maxWaitForMove);
    };
    // C1 (BotTurnDeadlineMs): the plan stopped at the turn deadline. Not a failed move: moveFailReason
    // stays NONE, nothing is dispatched (no unstick), and the caller takes the flag and reports the
    // action as done, so the bot plans again next turn.
    if (movePath.empty() && TravelNodeMap::LastRouteFail() == "deadline" && ai::turndeadline::Over())
    {
        ai::turndeadline::SetMoveSearchAbort();
        ai::turndeadline::NoteAbort(ai::turndeadline::AbortSite::Move);
        lastMove.moveNote = ai::MoveNote::PlanDeadline;
        waitForRoute();
        return false;
    }
    // AiPlayerbot.AsyncMovePlan: the plan is still on the think pool. Not a failed move either: the bot stands
    // and the action ends as done (no unstick), so the next turn polls the plan. No NoteAbort: not a deadline.
    if (movePath.empty() && TravelNodeMap::LastRouteFail() == "pending")
    {
        ai::turndeadline::SetMoveAbort();
        lastMove.moveNote = ai::MoveNote::PlanPending;
        waitForRoute();
        return false;
    }
    profMove.Next(profShapeSlot, "move shape path");

    // The move's own route lifted off the sea floor for a swimmer (rerun_liftfloor 2026-12-16): the route a move
    // walks is mostly not a fresh getPathStepFrom from the bot (ResolveMovePath hands back lastPath, the route
    // cache reuses it), so the lift there never reached it: 134 Balor stall heads still dropped from the swimmer at
    // -2 to -11..-24. Before lastMove.setPath, so the stored path (makeShortCut's 5 yd on-path test, the next
    // move's reuse) holds the lifted z. Anchored at the bot (wow review): from the walkable point nearest it in the
    // plane, the walkable points after it up to the first transport, flight path, portal or trigger, judged from
    // the bot's own spot; every walkable type takes the lifted z (the bot -> first node stretch, the nodes too).
    if (!bot->GetTransport() && (bot->IsInWater() || bot->HasMovementFlag(MOVEFLAG_SWIMMING)) && !movePath.empty())
    {
        auto& full = movePath.getPath();
        size_t nearest = full.size();
        float nearestSq = 0.0f;
        for (size_t i = 0; i < full.size() && full[i].isWalkable(); ++i)
        {
            float const sq = startPos.sqDistance2d(full[i].point);
            if (nearest == full.size() || sq < nearestSq)
            {
                nearest = i;
                nearestSq = sq;
            }
        }
        if (nearest < full.size())
        {
            // The point under the bot too (wow review): a drifted bot or a reused path can have a floor point almost
            // under it as `nearest`, and the spline would still dive to it first. Same rule as the lift: 3 yd of
            // water under it, below level - 1.
            if (TerrainInfo const* const terrain = bot->GetTerrain())
            {
                WorldPosition& p = full[nearest].point;
                float ground = INVALID_HEIGHT;
                float const level = terrain->GetWaterLevel(p.getX(), p.getY(), p.getZ(), &ground);
                if (level > INVALID_HEIGHT && !(ground > INVALID_HEIGHT && level - ground < 3.0f) && p.getZ() < level - 1.0f)
                    p.setZ(level - 1.0f);
            }
            std::vector<WorldPosition> points{ startPos };
            for (size_t i = nearest + 1; i < full.size() && full[i].isWalkable(); ++i)
                points.push_back(full[i].point);
            WorldPosition::LiftSeaFloorRouteFor(points, endPos, bot);
            for (size_t k = 1; k < points.size(); ++k)
                full[nearest + k].point.setZ(points[k].getZ());
        }
    }

    lastMove.setPath(movePath);

    // A bot in water whose own route goes nowhere: the core's swim (SwimHandoff). Round 1: the
    // follow's packHold reaches the hand-off (a hold never hands off); the hand-off clips its own
    // route with the same ClipPath instead of running before it.
    switch (SwimHandoff(startPos, endPos, movePath, lastMove, packHold, ignoreEnemyTargets))
    {
        case SwimHandoffResult::Moving: return true;
        case SwimHandoffResult::Refused: return false;
        case SwimHandoffResult::NotTaken: break;
    }

    if (movePath.empty())
    {
        lastMove.moveFailReason = MOVE_FAIL_EMPTY_ROUTE;
        return false;
    }


    if (!bot->GetTransport())
    {
        static uint16_t profSlot = 0;
        ai::turnprof::SectionScope profSection(profSlot, "move shortcut");
        RouteJoin::Result badJoin;
        movePath.makeShortCut(startPos, sPlayerbotAIConfig.reactDistance, bot, badJoin);
        if (badJoin.bad != RouteJoin::kNone)
        {
            RouteJoin::Count(RouteJoin::Counters(), badJoin);
            RouteJoin::BadPlaces().Add(startPos.GetMapId(), startPos.getX(), startPos.getY(), startPos.getZ(), badJoin);
            if (RouteJoin::LineDue(badJoin.bad == RouteJoin::kFar ? lastMove.farJoinLogMs : lastMove.routeJoinLogMs, WorldTimer::getMSTime()))
                TB_LOG_BASIC("TortoiseBots: bad join %s: at map %u %.1f %.1f %.1f, %s", bot->GetName(), startPos.GetMapId(),
                    startPos.getX(), startPos.getY(), startPos.getZ(), RouteJoin::Detail(badJoin).c_str());
        }
    }

    if (movePath.empty())
    {
        lastMove.setPath(movePath);
        // The collapsed route goes nowhere: in water the core's swim may (SwimHandoff).
        switch (SwimHandoff(startPos, endPos, movePath, lastMove, packHold, ignoreEnemyTargets))
        {
            case SwimHandoffResult::Moving: return true;
            case SwimHandoffResult::Refused: return false;
            case SwimHandoffResult::NotTaken: break;
        }
        // No route and no swim: the caller counts the failure instead of
        // decaying its budget on a phantom success. Stamped shortcut-empty
        // (the reason made for this site), not empty-path: the route existed
        // until makeShortCut cleared it.
        lastMove.moveFailReason = MOVE_FAIL_SHORTCUT_EMPTY;
        return false;
    }


    TravelNodePathType pathType = TravelNodePathType::none;
    uint32 entry = 0;
    WorldPosition telePosition;
    bool specialMovement = false;
    {
        static uint16_t profSlot = 0;
        ai::turnprof::SectionScope profSection(profSlot, "move special check");
        specialMovement = movePath.UpcommingSpecialMovement(startPos, sPlayerbotAIConfig.reactDistance,bot->GetTransport());
    }

    if (specialMovement)
    {
        lastMove.moveNote = ai::MoveNote::StoodSpecial; // the row reads it only when the step was done
        return HandleSpecialMovement(movePath); // a refused step has named itself in moveFailReason
    }

    if (bot->GetTransport()) //Transports needed to be handled before now.
    {
        lastMove.moveFailReason = MOVE_FAIL_TRANSPORT;
        return false;
    }

    if (!movePath.empty())
    {
        lastMove.moveEvent = ai->GetLastEvent();
        lastMove.setPath(movePath);
    }

    {
        static uint16_t profSlot = 0;
        ai::turnprof::SectionScope profSection(profSlot, "move clip path");
        movePath.ClipPath(ai, mover, ignoreEnemyTargets, packHold, true);
    }

    WorldPosition magmaAt;
    bool entersMagma = false;
    if (magmaGuard && !movePath.empty())
    {
        static uint16_t profSlot = 0;
        ai::turnprof::SectionScope profSection(profSlot, "move magma check");
        entersMagma = RouteEntersMagma(bot, startPos, movePath, magmaAt);
    }

    if (entersMagma)
    {
        lastMove.setPath(TravelPath()); // not reused by the next call: the whole move is refused
        RefuseMagmaMove(bot, lastMove, endPos, magmaAt, &startPos, "route");
        return false;
    }

    if(ai->HasStrategy("debug move", BotState::BOT_STATE_NON_COMBAT))
    {
        for (auto& p : movePath.GetPath())
        {
            Creature* wpCreature = bot->SummonCreature(2334, p.point.getX(), p.point.getY(), p.point.getZ(), 0, TEMPSPAWN_TIMED_DESPAWN, 10000.0f);
            if (!wpCreature)
                continue;
            ai->AddAura(wpCreature, 246);
            if (p.point == movePath.GetBack())
                ai->AddAura(wpCreature, 1130);
        }
    }

    if (movePath.empty())
    {
        lastMove.moveFailReason = MOVE_FAIL_CLIPPED_EMPTY;
        return false;
    }

    if (movePath.GetFront().GetMapId() == endPos.GetMapId() && !endPos.isUnderWater())
    {
        // Turn profile: one water test per point of the route, every move. Run V (2026-12-14)
        // put 0.9 ms of each travel move in the stretch this loop is part of.
        static uint16_t profSlot = 0;
        ai::turnprof::SectionScope profSection(profSlot, "move water surface");
        // isUnderWater() resolves the terrain for every point: a navmesh tile check under the
        // point and a locked map lookup. Both give the same answer for all points on one tile of
        // one map, so the terrain is asked for again only when the route crosses to another
        // tile. Same tiles checked, same terrain, same water tests; with one lookup per water
        // test this loop still cost 0.2 ms a move (run of 2026-12-14 07:01).
        const TerrainInfo* terrain = nullptr;
        bool terrainKnown = false;
        uint32 terrainMapId = 0;
        mGridPair terrainTile;
        for (auto& p : movePath.GetPath())
        {
            mGridPair const tile = p.point.getmGridPair();
            if (!terrainKnown || p.point.GetMapId() != terrainMapId || tile != terrainTile)
            {
                terrain = p.point.getTerrain();
                terrainKnown = true;
                terrainMapId = p.point.GetMapId();
                terrainTile = tile;
            }

            if (terrain && terrain->IsUnderWater(p.point.getX(), p.point.getY(), p.point.getZ()))
            {
                p.point.setAtWaterSurface();
            }
        }
    }

    if (!react)
    {
        float fullPathDist = startPos.GetPathLength(movePath.GetPointPath());
        float waitDist = (totalDistance > sPlayerbotAIConfig.reactDistance) ? fullPathDist - 10.0f : fullPathDist;
        WaitForReach(waitDist);
    }

    if (bot == mover)
    {
        bot->HandleEmoteState(0);
        if (bot->GetStandState() != UNIT_STAND_STATE_STAND)
            bot->SetStandState(UNIT_STAND_STATE_STAND);

        if (bot->IsNonMeleeSpellCasted(true, false, true))
        {
            // An unnamed walk still names itself: the choke point's `ai` label is left for interrupts that come from
            // outside a walk, so a caller that passes no site is not an anonymous row.
            char const* const site = castCancelSite ? castCancelSite : "move_to";
            ai->InterruptSpell(false, site, castCancelSite ? std::sqrt(startPos.sqDistance2d(endPos)) : 0.0f);
        }
    }

    if (totalDistance > sPlayerbotAIConfig.reactDistance && !detailedMove)
    {
        static uint16_t profSlot = 0;
        ai::turnprof::SectionScope profSection(profSlot, "move far teleport");
        WorldPosition teleportPosition = movePath.GetBack();
        // Only skip the walk animation via a hard teleport if nobody is
        // watching from either end -- checking just the destination let a
        // bot teleport away in full view of a player standing at its
        // current position, which reads as the bot "zooming" instantly to
        // its new spot instead of walking there.
        // Same-map only: this hop stands in for a walk. A path point stamped
        // with another map id (live 2026-10-03: a level-2 Valley of Trials bot
        // landed on map 0 at its own x,y, in the Hinterlands) must never turn
        // into a cross-continent teleport.
        if (teleportPosition.GetMapId() == bot->GetMapId() &&
            !ai->HasPlayerNearby(teleportPosition) && !ai->HasPlayerNearby(startPos))
        {
            time_t now = time(0);
            lastMove.SetNextTeleport(now + (time_t)MoveDelay(startPos.distance(teleportPosition)), now, NextTeleportBy::Far);
            bool const teleported = bot->TeleportTo(teleportPosition.GetMapId(),
                teleportPosition.getX(),
                teleportPosition.getY(),
                teleportPosition.getZ(),
                startPos.GetAngleTo(teleportPosition));
            lastMove.moveNote = teleported ? ai::MoveNote::StoodFarTeleport : ai::MoveNote::FarTeleportRefused;
            return teleported;
        }
    }

    profMove.Next(profPreSlot, "move before dispatch");
    bool masterWalking = false;
    if (sPlayerbotAIConfig.walkDistance)
    {
        if (Unit* master = ai->GetMaster())
        {
            if (sServerFacade.IsFriendlyTo(bot, master) && master->m_movementInfo.HasMovementFlag(MOVEFLAG_WALK_MODE) && sServerFacade.getDistance2d(bot, master) < sPlayerbotAIConfig.walkDistance
                && ai->GetState() != BotState::BOT_STATE_COMBAT)
            {
                masterWalking = true;
            }
        }
    }

    bool generatePath = !noPath && !bot->IsFlying() && !bot->HasMovementFlag(MOVEFLAG_SWIMMING) && !bot->IsInWater() && !sServerFacade.IsUnderwater(bot);



    // DEBUG: Check for Ironforge AH roof climbing bug
    // IF Auction House is at approx -4900, -950, 500 (Military Ward)
    const float IF_AH_X = -4900.0f;
    const float IF_AH_Y = -950.0f;
    const float IF_AH_Z = 500.0f;
    const float IF_AH_MAP = 0.0f;  // Eastern Kingdoms
    const float CHECK_RADIUS = 150.0f;

    if (bot->GetMapId() == (uint32)IF_AH_MAP &&
        startPos.sqDistance2d(WorldPosition(0, IF_AH_X, IF_AH_Y, 0)) < CHECK_RADIUS * CHECK_RADIUS &&
        !movePath.empty())
    {
        // Calculate total XY distance and total Z change in path
        float totalXY = 0.0f;
        float totalZ = 0.0f;
        float maxZDelta = 0.0f;
        WorldPosition prevPos = startPos;

        for (const auto& point : movePath.GetPointPath())
        {
            float dXY = sqrtf(prevPos.sqDistance2d(WorldPosition(0, point.x, point.y, 0)));
            float dZ = fabs(point.z - prevPos.z);
            totalXY += dXY;
            totalZ += dZ;
            if (dZ > maxZDelta) maxZDelta = dZ;
            prevPos = point;
        }

        // Check if Z change is abnormally large compared to XY (climbing through roof)
        // Normal walking should have Z/X ratio < 0.5, roof climbing can be > 2.0
        bool isAbnormalClimb = (totalZ > 5.0f && totalXY > 0.1f && totalZ / totalXY > 1.5f) || maxZDelta > 50.0f;

        if (isAbnormalClimb)
        {
            bool isFromLastPath = (!lastMove.lastPath.empty() && lastMove.lastPath.GetPointPath().size() == movePath.GetPointPath().size());

            sLog.outError("[BOT PATH BUG] %s near IF AH - abnormal upward path detected!", bot->GetName());
            sLog.outError("[BOT PATH BUG] Bot pos: %.1f,%.1f,%.1f (map %d). Target: %.1f,%.1f,%.1f",
                bot->getPositionX(), bot->getPositionY(), bot->getPositionZ(), bot->GetMapId(),
                movePath.GetBack().x, movePath.GetBack().y, movePath.GetBack().z);
            sLog.outError("[BOT PATH BUG] Path stats: %u points, XY=%.1f, Z_total=%.1f, maxZ_delta=%.1f, ratio=%.2f",
                (uint32)movePath.GetPointPath().size(), totalXY, totalZ, maxZDelta, totalXY > 0 ? totalZ/totalXY : 0);
            sLog.outError("[BOT PATH BUG] Route type: %s (lastPath empty: %s, detailedMove: %s)",
                isFromLastPath ? "REUSED from lastPath" : "FRESH route",
                lastMove.lastPath.empty() ? "yes" : "no",
                detailedMove ? "yes" : "no");

            // Log first few path points
            char pathBuf[512];
            snprintf(pathBuf, sizeof(pathBuf), "[BOT PATH BUG] Path points: ");
            int logCount = std::min((int)movePath.GetPointPath().size(), 5);
            for (int i = 0; i < logCount; i++)
            {
                const auto& p = movePath.GetPointPath()[i];
                char pointBuf[64];
                snprintf(pointBuf, sizeof(pointBuf), "[#%d: %.1f,%.1f,%.1f] ", i, p.x, p.y, p.z);
                strncat(pathBuf, pointBuf, sizeof(pathBuf) - strlen(pathBuf) - 1);
            }
            sLog.outError("%s", pathBuf);
        }
    }
    // END DEBUG

    // The clipped route can end one step short of the destination: a single point
    // while already inside the recalc gate is the same arrival the gate above
    // reports, so stamp it arrived (DispatchMovement would reject the one-point
    // path). Anything further out keeps moving: DispatchMovement walks it as a
    // plain MovePoint.
    if (!movePath.empty() && movePath.GetPointPath().size() < 2 &&
        totalDistance < sPlayerbotAIConfig.targetPosRecalcDistance)
    {
        if (!lastMove.lastPath.empty() && lastMove.lastPath.GetBack().distance(endPos) <= totalDistance)
            lastMove.clear();

        if (mover == bot)
            ai->StopMoving();
        else
            mover->StopMoving();

        lastMove.moveFailReason = MOVE_FAIL_ARRIVED;
        return false;
    }

    profMove.Next(profDispatchSlot, "move dispatch");
    if (!DispatchMovement(movePath, generatePath, masterWalking, endPos))
    {
        // DispatchMovement stamps its own site (dispatch-short / hazard-short).
        lastMove.setPath(TravelPath());
        // A dispatch-short with a NOPATH route feeds the navmesh-island clock (flag-gated inside).
        TryPlaceUnstick(lastMove);
        return false; // nowhere to go: let the caller retry later or drop the target
    }

    lastMove.moveFailReason = MOVE_FAIL_NONE;
    // A launched move ends any NOPATH streak.
    if (sPlayerbotAIConfig.dungeonRunPlaceUnstick)
        ai::PlaceUnstickOnMoveResult(lastMove.placeUnstick, WorldTimer::getMSTime(), true, MOVE_FAIL_NONE, 0,
            ai::PlaceUnstickSpot());

    if (!idle)
        ClearIdleState();

    return true;
}

static_assert(ai::kPlaceUnstickFailDispatchShort == MOVE_FAIL_DISPATCH_SHORT, "PlaceUnstickPolicy.h mirrors MOVE_FAIL_DISPATCH_SHORT");
static_assert(ai::kPlaceUnstickPathNoPath == ai::TRAVEL_PATHFIND_NOPATH, "PlaceUnstickPolicy.h mirrors PATHFIND_NOPATH");

// Where the bot stands, for the navmesh-island clock.
static ai::PlaceUnstickSpot PlaceUnstickSpotOf(Player* bot)
{
    ai::PlaceUnstickSpot at;
    Map* map = bot->GetMap();
    at.inInstance = map && map->IsDungeon();
    at.mapId = bot->GetMapId();
    at.instanceId = bot->GetInstanceId();
    at.x = bot->GetPositionX();
    at.y = bot->GetPositionY();
    at.z = bot->GetPositionZ();
    return at;
}

// The enclosure test (PlaceUnstickRegionEnclosed): the polygons connected to startRef inside a
// kPlaceUnstickRegionRadiusYd circle around (fx, fy, fz), at most kPlaceUnstickRegionCap of them. Detour
// flags a full result buffer or node pool in the status: that is a truncated answer.
static bool PlaceUnstickRegionAround(dtNavMeshQuery const* query, dtQueryFilter const& filter, dtPolyRef startRef,
    float const* centerYZX)
{
    dtNavMesh const* const mesh = query->getAttachedNavMesh();
    dtPolyRef polys[ai::kPlaceUnstickRegionCap];
    int polyCount = 0;
    dtStatus const status = query->findPolysAroundCircle(startRef, centerYZX, ai::kPlaceUnstickRegionRadiusYd, &filter,
        polys, nullptr, nullptr, &polyCount, ai::kPlaceUnstickRegionCap);
    bool const queryOk = !dtStatusFailed(status) && polyCount > 0 && mesh;
    bool const truncated = dtStatusDetail(status, DT_BUFFER_TOO_SMALL) || dtStatusDetail(status, DT_OUT_OF_NODES);
    float maxVertexYd = 0.0f;
    for (int i = 0; queryOk && i < polyCount; ++i)
    {
        dtMeshTile const* tile = nullptr;
        dtPoly const* poly = nullptr;
        if (dtStatusFailed(mesh->getTileAndPolyByRef(polys[i], &tile, &poly)) || !tile || !poly)
            return false;
        for (unsigned int k = 0; k < poly->vertCount; ++k)
        {
            // Detour's vertices are Y, Z, X; the 2D distance is the one Detour's circle test uses.
            float const* v = &tile->verts[poly->verts[k] * 3];
            float const dy = v[0] - centerYZX[0];
            float const dx = v[2] - centerYZX[2];
            maxVertexYd = std::max(maxVertexYd, std::sqrt(dx * dx + dy * dy));
        }
    }
    return ai::PlaceUnstickRegionEnclosed(queryOk, truncated, maxVertexYd);
}

// The isolation query (PlaceUnstickStartIsolated): one navmesh path from (fx, fy, fz) to the
// master over the core's player filter (ground and water, PathInfo::createFilter), with the
// core's own poly pick (PathInfo::FindWalkPoly), and the enclosure test of the start's region.
// The core's NOPATH does not say which end failed; this does, and it reports how far the path
// gets and whether the start sits on a small closed region. Used for the bot and, when it is
// not beside the island, for the bot's pet.
static bool ProbePlaceUnstickIsolated(uint32 mapId, float fx, float fy, float fz, Player* master)
{
    MMAP::MMapManager* const mmap = MMAP::MMapFactory::createOrGetMMapManager();
    if (!mmap)
        return false;
    dtNavMeshQuery const* const query = mmap->GetNavMeshQuery(mapId);
    if (!query || !query->getAttachedNavMesh())
        return false;
    dtQueryFilter filter;
    filter.setIncludeFlags(NAV_GROUND | NAV_WATER);
    filter.setExcludeFlags(0);
    // Detour's coordinates are Y, Z, X.
    float start[VERTEX_SIZE] = {fy, fz, fx};
    float end[VERTEX_SIZE] = {master->GetPositionY(), master->GetPositionZ(), master->GetPositionX()};
    float startNearest[VERTEX_SIZE] = {0.0f, 0.0f, 0.0f};
    float endNearest[VERTEX_SIZE] = {0.0f, 0.0f, 0.0f};
    dtPolyRef const startRef = PathInfo::FindWalkPoly(query, start, filter, startNearest);
    if (startRef == INVALID_POLYREF)
        return ai::PlaceUnstickStartIsolated(true, false, false, false, 0.0f, false);
    dtPolyRef const endRef = PathInfo::FindWalkPoly(query, end, filter, endNearest);
    if (endRef == INVALID_POLYREF)
        return ai::PlaceUnstickStartIsolated(true, true, false, false, 0.0f, false);
    dtPolyRef polys[256];
    int polyCount = 0;
    if (dtStatusFailed(query->findPath(startRef, endRef, startNearest, endNearest, &filter, polys, &polyCount, 256)) ||
        polyCount < 1)
        return ai::PlaceUnstickStartIsolated(false, true, true, false, 0.0f, false);
    bool const reachedEnd = polys[polyCount - 1] == endRef;
    if (reachedEnd)
        return ai::PlaceUnstickStartIsolated(true, true, true, true, 0.0f, false);
    float straight[64 * VERTEX_SIZE];
    int straightCount = 0;
    if (dtStatusFailed(query->findStraightPath(startNearest, endNearest, polys, polyCount, straight, nullptr, nullptr,
            &straightCount, 64)) || straightCount < 1)
        return ai::PlaceUnstickStartIsolated(false, true, true, reachedEnd, 0.0f, false);
    // The farthest point the path reaches (its last corner), from the start.
    float const reachX = straight[(straightCount - 1) * VERTEX_SIZE + 2];
    float const reachY = straight[(straightCount - 1) * VERTEX_SIZE];
    float const reachZ = straight[(straightCount - 1) * VERTEX_SIZE + 1];
    float const reachYd = ai::PlaceUnstickDist(fx, fy, fz, reachX, reachY, reachZ);
    // The enclosure test only for a partial path that got past the 2 yd rule (bounded: one capped search).
    bool const regionEnclosed = reachYd > ai::kPlaceUnstickReachYd && PlaceUnstickRegionAround(query, filter, startRef, start);
    return ai::PlaceUnstickStartIsolated(true, true, true, reachedEnd, reachYd, regionEnclosed);
}

// The navmesh-island unstick (walk 55 FROZEN-REPRO): a bot on a piece of navmesh with no path
// off it fails every move as dispatch-short with path type NOPATH and never moves again. After
// 10 s of that, in a dungeon or raid, with the start proven cut off, it is teleported beside its
// master: the summon's spot (SummonAction::FindSpotBeside), its own teleport that keeps combat
// and the pet, no whisper. The decision is PlaceUnstickPolicy.h.
bool MovementAction::TryPlaceUnstick(LastMovement& lastMove)
{
    if (!sPlayerbotAIConfig.dungeonRunPlaceUnstick)
        return false;

    uint32 const nowMs = WorldTimer::getMSTime();
    ai::PlaceUnstickState& state = lastMove.placeUnstick;
    ai::PlaceUnstickSpot const at = PlaceUnstickSpotOf(bot);
    ai::PlaceUnstickOnMoveResult(state, nowMs, false, lastMove.moveFailReason, lastMove.movePathType, at);
    if (!ai::PlaceUnstickCountsFail(lastMove.moveFailReason, lastMove.movePathType))
        return false;

    // Cheap exits before any lookup: the clock must have run its 10 s first.
    uint32 const streakMs = ai::PlaceUnstickStreakMs(state, nowMs);
    if (streakMs < ai::kPlaceUnstickStreakMs)
        return false;

    Map* map = bot->GetMap();
    if (!map || !bot->IsInWorld() || bot->IsBeingTeleported() || bot->GetTransport() || bot->IsTaxiFlying())
        return false;

    // Its master: the player or bot it answers to, else the group's master (a bot leader it follows).
    Player* master = ai->GetMaster();
    if (!master || master == bot)
        master = ai->GetGroupMaster();
    bool const hasMaster = master && master != bot && master->IsInWorld() && !master->IsBeingTeleported() &&
        master->GetMapId() == bot->GetMapId() && master->GetInstanceId() == bot->GetInstanceId() &&
        sServerFacade.IsAlive(master);

    Unit* target = AI_VALUE(Unit*, "current target");
    bool const liveTarget = target && target->IsInWorld() && target->GetMapId() == bot->GetMapId() &&
        sServerFacade.IsAlive(target);

    ai::PlaceUnstickInputs in;
    in.flagOn = true;
    in.inInstance = map->IsDungeon();
    in.inBattleground = bot->InBattleGround() || map->IsBattleGround();
    in.hasMaster = hasMaster;
    in.masterYd = hasMaster ? bot->GetDistance(master) : 0.0f;
    in.masterOnTransport = hasMaster && master->GetTransport() != nullptr;
    // The misuse cap: the summon command's own bound (SummonAction::Execute), or a commander-bound group.
    in.masterInSight = hasMaster && in.masterYd <= sPlayerbotAIConfig.sightDistance;
    in.runCommanded = TortoiseBots::BotCommands::IsInCommandedGroup(bot);
    in.botAlive = sServerFacade.IsAlive(bot);
    in.botCharmed = !bot->GetCharmerGuid().IsEmpty();
    in.botCharming = ai::PlaceUnstickBotPossessing(bot->GetMover() == bot);
    in.botCasting = bot->IsNonMeleeSpellCasted(true);
    in.masterFightNearBot = ai::PlaceUnstickIsFight(hasMaster && master->IsInCombat(), liveTarget,
        liveTarget ? bot->GetDistance(target) : 0.0f);
    in.streakMs = streakMs;
    in.teleportedBefore = state.teleported;
    in.sinceTeleportMs = nowMs - state.lastTeleportMs;

    // Every cheap gate first (isolation assumed); the navmesh query runs only when they all pass.
    in.startIsolated = true;
    if (ai::PlaceUnstickDecide(in) != ai::PlaceUnstickVerdict::Teleport)
        return false;
    in.startIsolated = ProbePlaceUnstickIsolated(bot->GetMapId(), bot->GetPositionX(), bot->GetPositionY(),
        bot->GetPositionZ(), master);
    if (ai::PlaceUnstickDecide(in) != ai::PlaceUnstickVerdict::Teleport)
    {
        // Connected (a destination off the mesh, not an island): ask again after another 10 s.
        ai::PlaceUnstickRestartStreak(state, nowMs);
        return false;
    }

    float x = 0.0f, y = 0.0f, z = 0.0f;
    if (!SummonAction::FindSpotBeside(master, bot, ai->GetRange("follow"), GetFollowAngle(), x, y, z))
    {
        ai::PlaceUnstickStamp(state, nowMs);
        return false;
    }

    ai::PlaceUnstickStamp(state, nowMs);
    float const islandX = at.x, islandY = at.y, islandZ = at.z;
    // The pet goes along only when it is stuck too: beside the island start, or cut off itself
    // (the same probe from its spot, run only for a live pet farther out).
    Pet* const pet = bot->GetPet();
    bool const petLive = pet && pet->IsInWorld() && sServerFacade.IsAlive(pet) && pet->GetMapId() == bot->GetMapId();
    float const petFromIslandYd = petLive
        ? ai::PlaceUnstickDist(pet->GetPositionX(), pet->GetPositionY(), pet->GetPositionZ(), islandX, islandY, islandZ) : 0.0f;
    bool const petIsolated = petLive && petFromIslandYd > ai::kPlaceUnstickPetNearYd &&
        ProbePlaceUnstickIsolated(pet->GetMapId(), pet->GetPositionX(), pet->GetPositionY(), pet->GetPositionZ(), master);
    bool const movePet = ai::PlaceUnstickMovesPet(petLive, petFromIslandYd, petIsolated);

    bot->GetMotionMaster()->Clear();
    // A rescue, not a fight change: the core's same-map teleport drops combat (CombatStop) and
    // the pet unless told not to.
    bool const moved = bot->TeleportTo(bot->GetMapId(), x, y, z, bot->GetOrientation(),
        TELE_TO_NOT_LEAVE_COMBAT | TELE_TO_NOT_UNSUMMON_PET);

    if (moved)
    {
        if (movePet)
            pet->NearTeleportTo(x, y, z, pet->GetOrientation());
        // A stay or guard point on the island would walk the bot straight back: clear only that one.
        for (char const* anchor : {"stay", "guard"})
        {
            PositionEntry pos = AI_VALUE2(PositionEntry, "pos", anchor);
            if (ai::PlaceUnstickClearsAnchor(pos.isSet(), pos.mapId == bot->GetMapId(),
                    ai::PlaceUnstickDist(pos.x, pos.y, pos.z, islandX, islandY, islandZ)))
                RESET_AI_VALUE2(PositionEntry, "pos", anchor);
        }
    }

    // One row per attempt (the 30 s cooldown is the throttle); no whisper.
    std::ostringstream row;
    row << "reason=nopath_island secs=" << (state.lastStreakMs / 1000) << " master_yd=" << static_cast<int>(in.masterYd)
        << " result=" << (moved ? "teleported" : "refused");
    sPlayerbotAIConfig.logEvent(ai, "BotUnstick", master->GetName(), row.str());
    sLog.outDetail("BotUnstick %s reason=nopath_island secs=%u master_yd=%d result=%s",
        bot->GetName(), state.lastStreakMs / 1000, static_cast<int>(in.masterYd), moved ? "teleported" : "refused");

    if (moved)
    {
        lastMove.clear();
        lastMove.moveNote = ai::MoveNote::PlaceUnstick; // the clear took the reason with it
    }
    return moved;
}

bool MovementAction::MoveTo(uint32 mapId, float x, float y, float z, bool idle, bool react, bool noPath, bool ignoreEnemyTargets, const char* castCancelSite)
{
    return MoveTo2(WorldPosition(mapId, x, y, z), idle, react, noPath, ignoreEnemyTargets, nullptr, castCancelSite);
}


bool MovementAction::MoveTo(Unit* target, float distance, const char* castCancelSite)
{
    LastMovement& unitMove = AI_VALUE(LastMovement&, "last movement");
    unitMove.moveNote = ai::MoveNote::None;
    ++unitMove.moveTries;
    unitMove.moveFailReason = MOVE_FAIL_NONE;

    if (!target || !target->IsInWorld())
    {
        //ai->TellError("Seems I am stuck");
        unitMove.moveFailReason = MOVE_FAIL_BAD_UNIT_TARGET;
        return false;
    }

    float bx = bot->getPositionX(), by = bot->getPositionY(), bz = bot->getPositionZ();
    float tx = target->getPositionX(), ty = target->getPositionY(), tz = target->getPositionZ();

    if (sServerFacade.IsHostileTo(bot, target))
    {
        Stance* stance = AI_VALUE(Stance*, "stance");
        WorldLocation loc = stance->GetLocation();
        if (Formation::IsNullLocation(loc) || loc.mapId == -1)
        {
            //ai->TellError("Nowhere to move");
            unitMove.moveFailReason = MOVE_FAIL_NO_FORMATION;
            return false;
        }

        tx = loc.x;
        ty = loc.y;
        tz = loc.z;
    }

    float distanceToTarget = sServerFacade.getDistance2d(bot, tx, ty);
    if (sServerFacade.IsDistanceGreaterThan(distanceToTarget, sPlayerbotAIConfig.targetPosRecalcDistance))
    {
        /*
        float angle = bot->GetAngle(tx, ty);
        float needToGo = distanceToTarget - distance;

        float maxDistance = ai->GetRange("spell");
        if (needToGo > 0 && needToGo > maxDistance)
            needToGo = maxDistance;
        else if (needToGo < 0 && needToGo < -maxDistance)
            needToGo = -maxDistance;

        float dx = cos(angle) * needToGo + bx;
        float dy = sin(angle) * needToGo + by;
        float dz = bz + (tz - bz) * needToGo / distanceToTarget;
        */

        float dx = tx;
        float dy = ty;
        float dz = tz;
        return MoveTo(target->GetMapId(), dx, dy, dz, false, false, false, false, castCancelSite);
    }

    return true;
}

float MovementAction::GetFollowAngle()
{
    Player* master = GetMaster();
    Group* group = master ? master->GetGroup() : bot->GetGroup();
    if (!group || group->GetMembersCount() == 1)
        return 0.0f;

    int index = 1;
    for (Player* member : LiveGroupMembers(group))
    {
        if( member == master)
            continue;

        if( member == bot)
            return 2 * M_PI / (group->GetMembersCount() -1) * index;

        index++;
    }
    return 0;
}

bool MovementAction::IsMovingAllowed(Unit* target)
{
    if (!target)
        return false;

    if (bot->GetMapId() != target->GetMapId())
        return false;

    float distance = sServerFacade.getDistance2d(bot, target);
    if (!bot->InBattleGround() && distance > sPlayerbotAIConfig.reactDistance)
        return false;

    return ai->CanMove();
}

bool MovementAction::IsMovingAllowed(uint32 mapId, float x, float y, float z)
{
    float distance = bot->GetDistance(x, y, z);
    if (!bot->InBattleGround() && distance > sPlayerbotAIConfig.reactDistance)
        return false;

    return ai->CanMove();
}

bool MovementAction::Follow(Unit* target, float distance)
{
    if (!distance)
        distance = ai->GetRange("follow");
    return Follow(target, distance, GetFollowAngle());
}

void MovementAction::UpdateMovementState()
{
    if (bot->IsInWater() || sServerFacade.IsUnderwater(bot))
    {
		bot->m_movementInfo.AddMovementFlag(MOVEFLAG_SWIMMING);
        bot->UpdateSpeed(MOVE_SWIM, true);
    }
    else
    {
		bot->m_movementInfo.RemoveMovementFlag(MOVEFLAG_SWIMMING);
        bot->UpdateSpeed(MOVE_SWIM, true);
    }

}

bool MovementAction::Follow(Unit* target, float distance, float angle)
{
    if (!ai->IsSafe(target))
        return MoveTo2(target, false, false, false, false, nullptr, "move_follow");

    MotionMaster &mm = *bot->GetMotionMaster();

    distance = distance <= target->GetObjectBoundingRadius() ? 0 : distance - target->GetObjectBoundingRadius();

    if (bot->IsMounted() && !bot->IsInCombat() && bot->FindMap() && !bot->GetMap()->IsDungeon())
        distance += kMountedFollowSpacing;

    UpdateMovementState();

    if (FollowOnTransport(target))
        return true;

    WorldPosition botPos(bot);
    WorldPosition tarPos(target);

    //Move to target corpse if alive.
    if (!target->IsAlive() && bot->IsAlive() && target->getObjectGuid().IsPlayer())
    {
        Player* pTarget = (Player*)target;

        Corpse* corpse = pTarget->GetCorpse();

        if (corpse)
        {
            WorldPosition cPos(corpse);

            if(botPos.fDist(cPos) > sPlayerbotAIConfig.spellDistance)
                return MoveTo(cPos.GetMapId(),cPos.getX(),cPos.getY(), cPos.getZ());
            return false;
        }
    }

    float tDist = botPos.fDist(tarPos);

    if (tDist > sPlayerbotAIConfig.sightDistance || (target->IsFlying() && !bot->IsFlying()) || target->IsTaxiFlying())
    {
        if (target->getObjectGuid().IsPlayer())
        {
            Player* player = (Player*)target;

            if (ai->IsSafe(player))
            {
                if (PlayerbotAIStorage::Instance().GetAI(player)) //Try to move to where the bot is going if it is closer and in the same direction.
                {
                    WorldPosition longMove = PAI_VALUE(WorldPosition, "last long move");

                    if (longMove)
                    {
                        return MoveTo(longMove.GetMapId(), longMove.getX(), longMove.getY(), longMove.getZ());
                    }
                }
            }

            if (player->IsTaxiFlying()) //Move to where the player is flying to.
            {
                const Taxi::Map tMap(player->GetTaxi().GetTaxiPath());
                if (!tMap.empty())
                {
                    auto tEnd = tMap.back();

                    if (tEnd)
                        return MoveTo(tEnd->mapId, tEnd->x, tEnd->y, tEnd->z);
                }
            }
        }
        if (!target->IsTaxiFlying()/* || bot->GetTransport()*/)
           return MoveTo(target, ai->GetRange("follow"), "follow");
    }

    // Handle water transition
    {
        bool targetInWater = (tarPos.isInWater() || tarPos.isUnderWater()) && !botPos.isInWater() && !botPos.isUnderWater();
        bool selfInWater = (botPos.isInWater() || botPos.isUnderWater()) && !tarPos.isInWater() && !tarPos.isUnderWater();
        bool targetOnSurface = botPos.isUnderWater() && tarPos.isInWater() && !tarPos.isUnderWater();
        bool selfOnSurface = tarPos.isUnderWater() && botPos.isInWater() && !botPos.isUnderWater();
        if ((targetInWater || selfInWater || targetOnSurface || selfOnSurface) && !(tarPos.isUnderWater() && botPos.isUnderWater()))
        {
            // in or out of water
            WorldPosition moveToPos = (targetInWater || selfOnSurface) ? tarPos : botPos;
            Unit* targetToCheck = (targetInWater || selfOnSurface) ? target : bot;
            if (const TerrainInfo* terrain = moveToPos.GetTerrain())
            {
                float bottom = terrain->GetHeightStatic(moveToPos.getX(), moveToPos.getY(), moveToPos.getZ());
                float waterLevel = terrain->GetWaterOrGroundLevel(moveToPos.getX(), moveToPos.getY(), moveToPos.getZ(), &bottom, true);
                bool canSwimToTarget = selfOnSurface && ai::InstanceReads::Los(botPos, tarPos, bot);
                moveToPos.setZ(waterLevel);
                if (waterLevel > -200000.0f && waterLevel > bottom)
                {
                    PathFinder pathfinder(bot);
                    WorldPosition::ExcludeSteepSlopes(pathfinder);
                    //Use standard pathfinder to find a route.
                    WorldPosition prevPoint = botPos;
                    pathfinder.calculate(moveToPos.GetVector3(), tarPos.GetVector3());
                    Movement::PointsArray const& pathPoints = pathfinder.getPath();
                    if (pathPoints.size() >= 2)
                    {
                        for (uint32 i = 1; i < pathPoints.size() - 1; i++)
                        {
                            WorldPosition pathPoint(bot->GetMapId(), pathPoints[i].x, pathPoints[i].y, pathPoints[i].z);
                            if (selfInWater)
                            {
                                if (pathPoint.isInWater())
                                {
                                    prevPoint = pathPoint;
                                    continue;
                                }
                                if (!MoveTo(prevPoint))
                                {
                                    return MoveTo(pathPoint);
                                }
                                return true;
                            }
                        }
                    }
                    moveToPos = tarPos;
                    return MoveTo(moveToPos);
                }
            }
        }
    }

    bot->HandleEmoteState(0);
    if (bot->GetStandState() != UNIT_STAND_STATE_STAND)
        bot->SetStandState(UNIT_STAND_STATE_STAND);

    if (bot->IsNonMeleeSpellCasted(true))
    {
        ai::LogCastCancelStop(ai, "follow");
        bot->CastStop();
        ai->InterruptSpell(true, "follow");
    }

    AI_VALUE(LastMovement&, "last movement").Set(target);
    ClearIdleState();

    // Creature aura keep-out: never follow into a listed creature's hazard.
    // Checked before the native follow continues, so a running follow is
    // stopped at the edge too; normal follow resumes once the goal is clear.
    if (sPlayerbotAIConfig.avoidCreatureAuras && HoldFollowOutsideKeepout(target, distance, angle))
        return true;

    // Magma guard (MagmaHazardPolicy.h, RFC first-bridge deaths 2026-11-13):
    // the native follow is not magma-sampled, and the core puts its slot on
    // the navmesh, which calls a shallow lava shelf plain ground. The slot is
    // probed at the z the core will move the bot to (its own clamp, 2 yd into
    // the magma over a thin floor, RFC 2026-11-14): a sinking slot is walked
    // at the dry navmesh z by the module, never held, and the native follow
    // resumes at the caller's distance and angle once the slot clears
    // (PlanMagmaFollow, RestoreFollow).
    // Checked before the FOLLOW_MOTION_TYPE early return, so a follow already
    // running is re-checked too.
    if (HoldFollowOutOfMagma(target, distance, angle))
        return true;

    // H6 safe drop (AiPlayerbot.DungeonSafeDropYd): a follower on a deck or a
    // ledge above its leader has a complete but long path down, and the core
    // follow keeps walking it, so this shortcut probe runs before the
    // follow-generator guard below. It is paced to once per 3 s per action
    // (SafeDropClock) and replaces the follow only when a drop is launched.
    NoteSafeDropLanding();
    if (tDist > distance + 3.0f && DungeonSafeDropYd() > 0.0f && StepDownOffLedge(target, "leader", true))
        return true;

    if (bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == FOLLOW_MOTION_TYPE)
    {
        Unit* currentTarget = sServerFacade.GetChaseTarget(bot);
        // The Penqle generator intentionally keeps its requested angle and
        // offset private. The public target/current-motion contract is enough
        // to let the native generator continue; repeatedly replacing it while
        // following causes jitter and defeats the follow dead-zone.
        if (currentTarget && currentTarget->getObjectGuid() == target->getObjectGuid())
            return false;
    }

    // A follower stranded on a dungeon navmesh island (a dais the core follow
    // cannot leave) steps down off the edge; see StepDownOffLedge. After the
    // follow-generator guard above: an active follow move is still closing the
    // gap and must not be cleared for a new spline every tick.
    if (tDist > distance + 3.0f && StepDownOffLedge(target, "leader"))
        return true;

    // Find jump shortcut
    if (ai->HasStrategy("follow jump", BotState::BOT_STATE_NON_COMBAT) && ai->AllowActivity())
    {
        WorldPosition botPos(bot);
        if (!botPos.isInWater())
        {
            bool tryJump = ai->DoSpecificAction("jump::follow", Event(), true);
            if (tryJump)
                return true;
        }
    }

    mm.MoveFollow(target, distance, angle);
    return true;
}

bool MovementAction::HoldFollowOutsideKeepout(Unit* target, float distance, float angle)
{
    // Follow goal: the slot the native follow aims for (target position plus
    // `distance` at `angle` off the target's facing), else the target itself.
    // Bands and hysteresis: PlanCreatureAuraFollow (CreatureAuraKeepoutPolicy.h).
    float const slotAngle = target->GetOrientation() + angle;
    float const slotX = target->GetPositionX() + distance * cos(slotAngle);
    float const slotY = target->GetPositionY() + distance * sin(slotAngle);
    return HoldOutsideKeepout(slotX, slotY, target->GetPositionX(), target->GetPositionY(),
        keepoutFollowEngaged, FOLLOW_MOTION_TYPE);
}

bool MovementAction::HoldFollowOutOfMagma(Unit* target, float distance, float angle)
{
    MotionMaster& mm = *bot->GetMotionMaster();
    ObjectGuid const targetGuid = target->getObjectGuid();
    // A previous hold re-pointed the running follow at distance 0
    // (MagmaHazardPolicy.h: PlanMagmaFollow, RestoreFollow).
    bool const engaged = magmaFollowEngaged == targetGuid;

    // Where the guard runs at all (MagmaHazardPolicy.h): an instance map where
    // magma can be, a listed lava map or one a move's own check has learned.
    // The open world keeps its old movement, and an unlisted map without
    // magma answer is not queried per tick. Leaving the map ends a hold too:
    // the follow generator would keep the distance-0 goal it was handed, so
    // the caller's own slot is sent again.
    if (!MagmaGuardOn(bot))
    {
        if (!engaged)
            return false;
        magmaFollowEngaged = ObjectGuid();
        mm.MoveFollow(target, distance, angle);
        return true;
    }
    // Follow goal: the slot the native follow aims for (target position plus
    // `distance` at `angle` off the target's facing), the same point
    // HoldFollowOutsideKeepout plans against.
    float const slotAngle = target->GetOrientation() + angle;
    float const slotX = target->GetPositionX() + distance * cos(slotAngle);
    float const slotY = target->GetPositionY() + distance * sin(slotAngle);
    // Per-tick cost: the memo answers first. The same slot, checked less than
    // kMagmaRecheckMs ago and not moved kMagmaRecheckYd, is a dry follow at
    // once; only a held verdict goes on to the plan, and only a due check
    // costs the bot's own liquid, the slot's route and the target's spot.
    uint32 const nowMs = WorldTimer::getMSTime();
    bool const recheck = ai::MagmaRecheckDue(magmaFollowMemo.valid, slotX, slotY, magmaFollowMemo.x,
        magmaFollowMemo.y, nowMs, magmaFollowMemo.atMs);
    if (!recheck && !magmaFollowMemo.held)
        return false;

    // A bot already standing in magma walks out first: holding it there is a
    // death, and the MoveTo guard lets it out too (MagmaHazardPolicy.h). A
    // hold that already walks it to the target itself keeps running: that is
    // the way out.
    if (WorldPosition(bot).isInMagma())
        return engaged;

    WorldPosition magmaAt = magmaFollowMemo.hazard;
    bool slotInMagma = magmaFollowMemo.held;
    bool targetInMagma = magmaFollowMemo.targetHeld;
    if (recheck)
    {
        WorldPosition const slot(target->GetMapId(), slotX, slotY, target->GetPositionZ());
        ai::MagmaMoveProbe slotMove;
        slotInMagma = SlotGoesIntoMagma(bot, slot, magmaAt, &slotMove);
        // The target's own spot is planned against only when the slot is wet:
        // it decides between following the target itself and holding in place.
        targetInMagma = false;
        magmaFollowMemo.escape = false;
        if (slotInMagma)
        {
            // The rich row carries the clamped and navmesh heights when the
            // slot's own move point sinks; a route-only hazard keeps the
            // refusal line on the route's first magma point.
            if (slotMove.moveInMagma)
                LogMagmaMoveZ(bot, AI_VALUE(LastMovement&, "last movement"), "follow slot", slotX, slotY, slotMove);
            else
                LogMagmaRefusal(bot, AI_VALUE(LastMovement&, "last movement"), magmaAt, "follow slot");
            WorldPosition targetMagmaAt;
            targetInMagma = SlotGoesIntoMagma(bot, WorldPosition(target), targetMagmaAt);
            // The core slot's move point sinks (RFC first-bridge deaths
            // 2026-11-14): walk a dry navmesh point with the module instead
            // of holding. The slot itself first, else the safe side behind
            // the leader; no dry point at all holds.
            WorldPosition escape;
            if (slotMove.moveInMagma && DryNavmeshPoint(bot, slotX, slotY, target->GetPositionZ(), escape))
            {
                magmaFollowMemo.escape = true;
            }
            else if (slotMove.moveInMagma)
            {
                float const behind = target->GetOrientation() + 3.14159265f;
                float const reaches[2] = { 2.0f, 4.0f };
                for (float const reach : reaches)
                {
                    float const ex = target->GetPositionX() + reach * cos(behind);
                    float const ey = target->GetPositionY() + reach * sin(behind);
                    if (DryNavmeshPoint(bot, ex, ey, target->GetPositionZ(), escape))
                    {
                        magmaFollowMemo.escape = true;
                        break;
                    }
                }
            }
            if (magmaFollowMemo.escape)
            {
                magmaFollowMemo.escapeX = escape.getX();
                magmaFollowMemo.escapeY = escape.getY();
                magmaFollowMemo.escapeZ = escape.getZ();
            }
        }
        magmaFollowMemo.valid = true;
        magmaFollowMemo.held = slotInMagma;
        magmaFollowMemo.targetHeld = targetInMagma;
        magmaFollowMemo.x = slotX;
        magmaFollowMemo.y = slotY;
        magmaFollowMemo.hazard = magmaAt;
        magmaFollowMemo.atMs = nowMs;
    }

    // A sinking slot must not strand the follower: the module walks the dry
    // navmesh point every tick the slot stays wet (re-issued only when no
    // point move is running), and the native follow resumes at the caller's
    // distance and angle once the slot clears (RestoreFollow below).
    if (slotInMagma && magmaFollowMemo.escape)
    {
        magmaFollowEngaged = targetGuid;
        bool const walking = mm.GetCurrentMovementGeneratorType() == POINT_MOTION_TYPE &&
            sServerFacade.isMoving(bot);
        WorldPosition const escape(target->GetMapId(), magmaFollowMemo.escapeX,
            magmaFollowMemo.escapeY, magmaFollowMemo.escapeZ);
        if (!walking && !MoveTo(escape.GetMapId(), escape.getX(), escape.getY(), escape.getZ()))
            ai->StopMoving();
        return true;
    }

    switch (ai::PlanMagmaFollow(slotInMagma, targetInMagma, engaged))
    {
        case ai::MagmaFollowAction::FollowUpstream:
            return false;
        case ai::MagmaFollowAction::RestoreFollow:
            // The slot cleared while the generator still follows at distance
            // 0; Follow's FOLLOW_MOTION_TYPE early return would keep it there,
            // so hand it the caller's slot again. A caller that wants distance
            // 0 already has the goal it asked for; re-dispatching would only
            // reset the generator.
            magmaFollowEngaged = ObjectGuid();
            if (distance > 0.0f)
                mm.MoveFollow(target, distance, angle);
            return true;
        case ai::MagmaFollowAction::HoldOnTarget:
            // The slot is magma but the target's own spot is dry and
            // reachable: follow the target itself (distance 0) until the slot
            // clears. A follow already running on that goal is left alone;
            // re-dispatching it every tick would reset the generator and
            // jitter.
            LogMagmaRefusal(bot, AI_VALUE(LastMovement&, "last movement"), magmaAt, "follow slot");
            magmaFollowEngaged = targetGuid;
            if (mm.GetCurrentMovementGeneratorType() != FOLLOW_MOTION_TYPE ||
                sServerFacade.GetChaseTarget(bot) != target)
                mm.MoveFollow(target, 0.0f, 0.0f);
            return true;
        case ai::MagmaFollowAction::HoldInPlace:
            LogMagmaRefusal(bot, AI_VALUE(LastMovement&, "last movement"), magmaAt, "follow slot");
            magmaFollowEngaged = ObjectGuid();
            ai->StopMoving();
            return true;
    }
    return false;
}

bool MovementAction::HoldChaseOutOfMagma(WorldObject* target, float distance, float angle)
{
    // Where the guard runs at all, as above.
    if (!MagmaGuardOn(bot))
        return false;
    // A zero-offset (melee) chase has no angle: the core sends the bot to a
    // random attack point on the melee ring, so the whole ring decides.
    if (!(distance > 0.0f))
        return HoldMeleeChaseOutOfMagma(target);
    // Chase goal: the slot MoveChase aims for, `distance` from the target at
    // `angle` off the target's facing, with the final angle ChaseTo hands to
    // MoveChase. MoveChase places the point `distance` plus both bounding
    // radii out (TargetedMovementGenerator's GetNearPointAroundPosition).
    // Planning against a point on the bot's side of the target instead cleared
    // a dry radial goal while the behind slot the core actually walks to sat
    // in the lava.
    float const slotDistance = distance + target->GetObjectBoundingRadius() + bot->GetObjectBoundingRadius();
    ai::MagmaPoint const goalPoint = ai::ChaseGoalPoint(target->GetPositionX(), target->GetPositionY(),
        target->GetOrientation(), slotDistance, angle);
    // Per-tick cost: the goal point and the memo come first (a chased target
    // barely moves between two ChaseTo ticks). A dry verdict inside the window
    // returns at once; the height query and the route run only on a held hit
    // or a due check.
    uint32 const nowMs = WorldTimer::getMSTime();
    bool const recheck = ai::MagmaRecheckDue(magmaChaseMemo.valid, goalPoint.x, goalPoint.y, magmaChaseMemo.x,
        magmaChaseMemo.y, nowMs, magmaChaseMemo.atMs);
    if (!recheck && !magmaChaseMemo.held)
        return false;
    // No tank pass: the keep-out's tank exemption is about picking up and
    // holding a mob, while lava kills a tank exactly as fast as anything else.
    // A bot already standing in magma walks out first: its own spot is no
    // reason to hold the chase.
    if (WorldPosition(bot).isInMagma())
        return false;

    WorldPosition magmaAt = magmaChaseMemo.hazard;
    bool held = magmaChaseMemo.held;
    if (recheck)
    {
        WorldPosition goal(target->GetMapId(), goalPoint.x, goalPoint.y, target->GetPositionZ());
        float const ground = ai::InstanceReads::Height(goal, bot);
        if (ground > INVALID_HEIGHT)
            goal.setZ(ground);
        ai::MagmaMoveProbe goalMove;
        held = SlotGoesIntoMagma(bot, goal, magmaAt, &goalMove);
        magmaChaseMemo.valid = true;
        magmaChaseMemo.held = held;
        magmaChaseMemo.x = goalPoint.x;
        magmaChaseMemo.y = goalPoint.y;
        magmaChaseMemo.hazard = magmaAt;
        magmaChaseMemo.atMs = nowMs;
        magmaChaseMemo.escape = false;
        if (held && goalMove.moveInMagma)
        {
            LogMagmaMoveZ(bot, AI_VALUE(LastMovement&, "last movement"), "chase goal", goalPoint.x, goalPoint.y,
                goalMove);
            // The core chase's own move point sinks; a dry navmesh point on
            // the goal is walked with the module instead of standing still.
            WorldPosition escape;
            if (DryNavmeshPoint(bot, goalPoint.x, goalPoint.y, target->GetPositionZ(), escape))
            {
                magmaChaseMemo.escape = true;
                magmaChaseMemo.escapeX = escape.getX();
                magmaChaseMemo.escapeY = escape.getY();
                magmaChaseMemo.escapeZ = escape.getZ();
            }
        }
    }
    if (!held)
        return false;
    if (magmaChaseMemo.escape)
    {
        bool const walking = bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == POINT_MOTION_TYPE &&
            sServerFacade.isMoving(bot);
        WorldPosition const escape(target->GetMapId(), magmaChaseMemo.escapeX,
            magmaChaseMemo.escapeY, magmaChaseMemo.escapeZ);
        if (!walking && !MoveTo(escape.GetMapId(), escape.getX(), escape.getY(), escape.getZ()))
            ai->StopMoving();
        return true;
    }
    ai->StopMoving();
    LogMagmaRefusal(bot, AI_VALUE(LastMovement&, "last movement"), magmaAt, "chase goal");
    return true;
}

bool MovementAction::HoldMeleeChaseOutOfMagma(WorldObject* target)
{
    Unit* const chased = dynamic_cast<Unit*>(target);
    if (!chased)
        return false;
    // The core's random attack point sits on a ring around the target: at
    // most the target radius plus the bot's combat reach out.
    float const radius = target->GetObjectBoundingRadius() + bot->GetMeleeReach();
    uint32 const nowMs = WorldTimer::getMSTime();
    // The ring is re-sampled only when the target, its radius or the ring's
    // centre moved, or the window passed. Per-tick cost: a memo hit answers
    // before the reach check, the target's liquid and the eight samples, and
    // a dry one means the core chase runs untouched.
    bool const ringUnchanged = magmaRingMemoValid && magmaRingMemoTarget == target->getObjectGuid() &&
        std::fabs(radius - magmaRingMemoRadius) < 0.5f;
    bool const ringDue = ai::MagmaRecheckDue(ringUnchanged, target->GetPositionX(), target->GetPositionY(),
        magmaRingMemoX, magmaRingMemoY, nowMs, magmaRingMemoAtMs);
    if (!ringDue && !magmaRingMemoHeld)
        return false;

    // Already in melee reach of the target with line of sight: the core chase
    // does not move at all, so there is no destination to guard.
    if (bot->CanReachWithMeleeAutoAttack(chased))
        return false;
    bool inMagma[ai::kMeleeRingSamples] = {};
    WorldPosition magmaAt = magmaRingMemoMagmaAt;
    if (ringDue)
    {
        // The core's random attack point can be as close as the two bounding
        // radii, so a target standing in lava has no reliably dry ring around
        // it.
        WorldPosition const targetPos(target);
        if (targetPos.isInMagma())
        {
            NoteMagmaSeenOnMap(bot->GetMapId());
            magmaRingChaseTarget = ObjectGuid();
            magmaRingMemoValid = true;
            magmaRingMemoHeld = true;
            magmaRingMemoTargetHeld = true;
            magmaRingMemoTarget = target->getObjectGuid();
            magmaRingMemoX = target->GetPositionX();
            magmaRingMemoY = target->GetPositionY();
            magmaRingMemoRadius = radius;
            magmaRingMemoAtMs = nowMs;
            magmaRingMemoMagmaAt = targetPos;
            ai->StopMoving();
            LogMagmaRefusal(bot, AI_VALUE(LastMovement&, "last movement"), targetPos, "melee chase ring");
            return true;
        }
        // No magma has ever answered on this map: the single target lookup
        // above is the whole guard, so no ring sampling (8 liquid and height
        // queries) on the maps that have none. The dry verdict is remembered
        // so the next ticks inside the window answer from it.
        if (!ai::MagmaRouteCheckAllowed(ai::MagmaMapLiquidListed(bot->GetMapId()), MagmaSeenOnMap(bot->GetMapId())))
        {
            magmaRingMemoValid = true;
            magmaRingMemoHeld = false;
            magmaRingMemoTargetHeld = false;
            magmaRingMemoTarget = target->getObjectGuid();
            magmaRingMemoX = target->GetPositionX();
            magmaRingMemoY = target->GetPositionY();
            magmaRingMemoRadius = radius;
            magmaRingMemoAtMs = nowMs;
            return false;
        }
        // A dry target spot says nothing about which bearing the core draws.
        // Each bearing is probed at the z the core will move the chaser to
        // (ai::MagmaAtMoveZ): a ring point over a thin floor above magma is
        // as deadly as one on the lava itself.
        bool magmaSeen = false;
        for (int i = 0; i < ai::kMeleeRingSamples; ++i)
        {
            ai::MagmaPoint const samplePoint = ai::MeleeRingPoint(target->GetPositionX(), target->GetPositionY(), radius, i);
            WorldPosition sample(target->GetMapId(), samplePoint.x, samplePoint.y, target->GetPositionZ());
            float const ground = ai::InstanceReads::Height(sample, bot);
            if (ground > INVALID_HEIGHT)
                sample.setZ(ground);
            ai::MagmaMoveProbe const move = ai::MagmaAtMoveZ(bot, sample.getX(), sample.getY(), sample.getZ());
            inMagma[i] = move.moveInMagma;
            if (inMagma[i] && !magmaSeen)
            {
                magmaAt = WorldPosition(target->GetMapId(), sample.getX(), sample.getY(), move.moveZ);
                magmaSeen = true;
            }
        }
        if (magmaSeen)
            NoteMagmaSeenOnMap(bot->GetMapId());
        magmaRingMemoValid = true;
        magmaRingMemoHeld = magmaSeen;
        magmaRingMemoTargetHeld = false;
        magmaRingMemoTarget = target->getObjectGuid();
        magmaRingMemoX = target->GetPositionX();
        magmaRingMemoY = target->GetPositionY();
        magmaRingMemoRadius = radius;
        magmaRingMemoAtMs = nowMs;
        for (int i = 0; i < ai::kMeleeRingSamples; ++i)
            magmaRingMemoInMagma[i] = inMagma[i];
        magmaRingMemoMagmaAt = magmaAt;
    }
    // A memo hit whose target stood in lava: the ring verdicts were not
    // sampled then, so the target's own spot decides on its own.
    if (!ringDue && magmaRingMemoTargetHeld)
    {
        magmaRingChaseTarget = ObjectGuid();
        ai->StopMoving();
        LogMagmaRefusal(bot, AI_VALUE(LastMovement&, "last movement"), magmaAt, "melee chase ring");
        return true;
    }
    ai::MeleeRingPlan const plan = ringDue ? ai::PlanMeleeRing(inMagma, target->GetAngle(bot))
                                           : ai::PlanMeleeRing(magmaRingMemoInMagma, target->GetAngle(bot));
    if (plan.step == ai::MeleeRingStep::KeepRandom)
    {
        magmaRingChaseTarget = ObjectGuid();
        return false;
    }
    LastMovement& lastMove = AI_VALUE(LastMovement&, "last movement");
    if (plan.step == ai::MeleeRingStep::Hold)
    {
        magmaRingChaseTarget = ObjectGuid();
        // Every core bearing lands in lava, but a dry navmesh point at the
        // target may still close the gap; holding at range strands the
        // chaser. The next tick's melee-reach check takes over once the bot
        // is there.
        WorldPosition escape;
        bool const walking = bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == POINT_MOTION_TYPE &&
            sServerFacade.isMoving(bot);
        if (!walking && DryNavmeshPoint(bot, target->GetPositionX(), target->GetPositionY(),
                target->GetPositionZ(), escape) &&
            MoveTo(escape.GetMapId(), escape.getX(), escape.getY(), escape.getZ()))
            return true;
        ai->StopMoving();
        LogMagmaRefusal(bot, lastMove, magmaAt, "melee chase ring");
        return true;
    }
    // Mixed ring: chase the dry bearing nearest the bot's. MoveChase with a
    // nonzero offset honours the angle (GetNearPointAroundPosition, no random
    // step) and places the point target radius + offset + the bot's bounding
    // radius out, so this offset lands the core on the sampled bearing.
    // Accepted limit: only the destination bearing is checked. The eight
    // samples test one point on that ring per bearing; the path the core chase
    // (and the MoveTo fallback below) walks from the bot's spot to the dry
    // bearing is not sampled, so a lava pool between the bot and that bearing
    // is crossed. Sampling each spoke would be a route calculation per
    // bearing, the cost this guard exists to avoid; the MoveTo fallback keeps
    // its own MoveTo2 end-point and route guard.
    float const offset = radius - target->GetObjectBoundingRadius() - bot->GetObjectBoundingRadius();
    float const chaseAngle = plan.angle - target->GetOrientation();
    MotionMaster& mm = *bot->GetMotionMaster();
    // Same target and bearing as the chase already running: re-dispatching
    // would reset the generator every tick.
    if (magmaRingChaseTarget == target->getObjectGuid() && std::fabs(magmaRingChaseAngle - chaseAngle) < 0.01f &&
        mm.GetCurrentMovementGeneratorType() == CHASE_MOTION_TYPE && sServerFacade.GetChaseTarget(bot) == target)
        return true;
    if (!(offset > 0.0f))
    {
        // The generator adds both radii itself, so a zero offset would land
        // back in the random branch: walk to the dry bearing instead.
        ai::MagmaPoint const dry = ai::MeleeRingPoint(target->GetPositionX(), target->GetPositionY(), radius,
            plan.index);
        WorldPosition dryPoint(target->GetMapId(), dry.x, dry.y, target->GetPositionZ());
        float const dryGround = ai::InstanceReads::Height(dryPoint, bot);
        if (dryGround > INVALID_HEIGHT)
            dryPoint.setZ(dryGround);
        return MoveTo(dryPoint.GetMapId(), dryPoint.getX(), dryPoint.getY(), dryPoint.getZ());
    }
    magmaRingChaseTarget = target->getObjectGuid();
    magmaRingChaseAngle = chaseAngle;
    bot->SetTargetGuid(chased->getObjectGuid());
    bot->Attack(chased, false);
    mm.MoveChase(chased, offset, chaseAngle);
    TortoiseBots::CasterMoveStuckLog::NoteChase(bot, getName());
    AI_VALUE(LastMovement&, "last movement").chase = CasterStop::Chase(); // around magma: never stopped early
    return true;
}

bool MovementAction::HoldChaseOutsideKeepout(WorldObject* target, float distance)
{
    // Chase goal: `distance` from the target toward the bot (the target for a
    // melee chase). Without this a melee chase never met the keep-out: the
    // hazard end-point check below in ChaseTo looks at a point `distance`
    // toward the target from the bot (the bot's own spot for melee), finds no
    // hazard there and hands the move to the core chase, which runs into
    // melee contact with the creature - inside its pulse (Maraudon live test
    // 2026-10-13: a warrior on "reach melee" stood 2-4 yd from a sludge).
    // Tanks pick up and hold mobs: their chase is never held.
    // Not for the rows that give tanks no pass (Living Poison): HoldOutsideKeepout
    // skips only the exempt rows for a tank.
    bool const tankChase = PlayerbotAI::IsTank(bot);
    if (tankChase && !CreatureAuraMapHasNonTankExemptRow(bot->GetMapId()))
    {
        keepoutChaseEngaged = ObjectGuid();
        keepoutChaseHoldTarget = ObjectGuid();
        return false;
    }
    float gx = 0.0f, gy = 0.0f;
    CreatureAuraChaseGoal(bot->GetPositionX(), bot->GetPositionY(),
        target->GetPositionX(), target->GetPositionY(), distance, gx, gy);
    // The target itself is planned against first: the cached 15 yd list
    // does not see a sludge chased from farther away until the bot is almost
    // in its pulse.
    Unit* const targetUnit = target->ToUnit();
    if (!HoldOutsideKeepout(gx, gy, gx, gy, keepoutChaseEngaged, CHASE_MOTION_TYPE, targetUnit, tankChase))
    {
        keepoutChaseHoldTarget = ObjectGuid();
        return false;
    }

    // Bounded hold: holding outside a ring because the target is inside is
    // no headway. After a few seconds on the same hostile current target the
    // bot sets it aside and picks another (owner decision 2026-10-13), also
    // in group dungeons where the reach give-up is off, so a self-picked
    // sludge is not kited forever. A player's attack order keeps the hold.
    uint32 const nowMs = WorldTimer::getMSTime();
    ObjectGuid const targetGuid = target->GetObjectGuid();
    // The timer starts over for a new target and after a pause in the hold
    // (combat ended mid-hold): a later hold on the same mob must not set it
    // aside on its first tick.
    if (CreatureAuraChaseHoldRestarts(keepoutChaseHoldTarget == targetGuid, nowMs - keepoutChaseHoldLastMs))
    {
        keepoutChaseHoldTarget = targetGuid;
        keepoutChaseHoldSinceMs = nowMs;
    }
    keepoutChaseHoldLastMs = nowMs;
    bool const hostileCurrentTarget = targetUnit && targetUnit == AI_VALUE(Unit*, "current target") &&
        !sServerFacade.IsFriendlyTo(bot, targetUnit);
    bool const ordered = targetGuid == AI_VALUE(ObjectGuid, "explicit attack target");
    if (CreatureAuraSetAsideTarget(hostileCurrentTarget, ordered, nowMs - keepoutChaseHoldSinceMs))
    {
        // Its own book, read by IgnoreTarget and by the picks that bypass
        // the attackers list (the tank's victim, raid marks): all of them
        // refuse the target until the set-aside runs out.
        context->GetValue<std::map<ObjectGuid, uint32>&>("keepout set aside")->Get()[targetGuid] =
            nowMs + kCreatureAuraSetAsideMs;
        context->GetValue<ObjectGuid>("attack target")->Set(ObjectGuid());
        context->GetValue<Unit*>("current target")->Set(nullptr);
        bot->AttackStop();
        // Cached picks would hand the target back within the cache window.
        context->GetValue<std::list<ObjectGuid>>("attackers")->Reset();
        context->GetValue<std::list<ObjectGuid>>("attackers", 1)->Reset();
        context->GetValue<std::list<ObjectGuid>>("possible attack targets")->Reset();
        context->GetValue<Unit*>("dps target")->Reset();
        context->GetValue<Unit*>("dps aoe target")->Reset();
        context->GetValue<Unit*>("tank target")->Reset();
        context->GetValue<bool>("has attackers")->Reset();
        keepoutChaseHoldTarget = ObjectGuid();
        ai->TellDebug(GetMaster(), "Setting aside " + std::string(target->GetName()) +
            " - it stands in a creature aura keep-out", "debug move");
        // Once per set-aside (at most one per 3 s hold), never per tick: the
        // per-bot action log (AiPlayerbot.EnableActionLog) and the detail
        // server log, which carries the other [BOT CHASE] lines.
        botdiag::BotActionLog::Write(ai, "KEEPOUT_SET_ASIDE", "target=%s entry=%u guid=0x%llx forMs=%u",
            target->GetName(), target->GetEntry(), (unsigned long long)targetGuid.GetRawValue(),
            kCreatureAuraSetAsideMs);
        sLog.outDetail("[BOT CHASE] %s: set aside %s (entry %u) for %u ms - it stands in a creature aura keep-out",
            bot->GetName(), target->GetName(), target->GetEntry(), kCreatureAuraSetAsideMs);
    }
    return true;
}

bool MovementAction::HoldOutsideKeepout(float gx, float gy, float ax, float ay, ObjectGuid& engaged,
    MovementGeneratorType nativeType, Unit* first, bool tankChase)
{
    float const bx = bot->GetPositionX(), by = bot->GetPositionY();
    ObjectGuid const explicitTarget = AI_VALUE(ObjectGuid, "explicit attack target");
    MotionMaster& mm = *bot->GetMotionMaster();
    auto stopNative = [&mm, nativeType]()
    {
        // Only the native follow or chase is stopped: the hold and back-off
        // moves and the step-out's strafe are point moves that never head
        // inward.
        if (mm.GetCurrentMovementGeneratorType() == nativeType)
        {
            mm.Clear(false, true);
            mm.MoveIdle();
        }
    };
    std::list<ObjectGuid> candidates = AI_VALUE(std::list<ObjectGuid>, "possible triggers");
    if (first && PossibleTriggersValue::KeepoutFor(first))
    {
        ObjectGuid const firstGuid = first->GetObjectGuid();
        candidates.remove(firstGuid);
        candidates.push_front(firstGuid);
    }
    for (ObjectGuid const& guid : candidates)
    {
        Unit* unit = ai->GetUnit(guid);
        CreatureAuraKeepout const* row = PossibleTriggersValue::KeepoutFor(unit);
        if (!CreatureAuraKeepoutApplies(true, row, true, true, guid == explicitTarget))
            continue;
        if (tankChase && CreatureAuraChaseExempt(*row, true))
            continue; // a tank's chase is not held at this row
        bool const wasEngaged = guid == engaged;
        float const cx = unit->GetPositionX(), cy = unit->GetPositionY();
        float hx = 0.0f, hy = 0.0f;
        CreatureAuraFollowStep step = PlanCreatureAuraFollow(*row, wasEngaged, bx, by, gx, gy, cx, cy, hx, hy);
        if (step == CreatureAuraFollowStep::Follow)
            step = PlanCreatureAuraFollow(*row, wasEngaged, bx, by, ax, ay, cx, cy, hx, hy);
        if (step == CreatureAuraFollowStep::Follow)
            continue;
        engaged = guid;
        if (step == CreatureAuraFollowStep::BackOff || step == CreatureAuraFollowStep::Approach)
        {
            WorldPosition point(bot->GetMapId(), hx, hy, bot->GetPositionZ());
            point.setZ(ai::InstanceReads::Height(point, bot));
            if (MoveTo(point.GetMapId(), point.getX(), point.getY(), point.getZ()))
                return true;
        }
        else if (step == CreatureAuraFollowStep::Hold && mm.GetCurrentMovementGeneratorType() == POINT_MOTION_TYPE)
        {
            // A point move left over from before (e.g. an earlier move toward
            // the master) that ends inside the hazard is stopped too; the
            // hold and back-off moves end outside it and keep running.
            LastMovement& lastMove = AI_VALUE(LastMovement&, "last movement");
            if (!lastMove.lastPath.empty())
            {
                WorldPosition const end = lastMove.lastPath.GetBack();
                float const ex = end.getX() - cx, ey = end.getY() - cy;
                float const hazard = CreatureAuraHazardRadius(*row);
                if (ex * ex + ey * ey < hazard * hazard)
                {
                    lastMove.clear();
                    ai->StopMoving();
                }
            }
        }
        // StepOut (the avoid-aoe step-out moves the bot), Hold, or no way to
        // the point: stop rather than follow or chase into the pulse.
        stopNative();
        return true;
    }
    engaged = ObjectGuid();
    return false;
}

bool MovementAction::EndPointInCreatureAuraKeepout(float x, float y, float z)
{
    if (!sPlayerbotAIConfig.avoidCreatureAuras)
        return false;
    // A tank in combat is exempt from the rows that give tanks a pass only.
    bool const tankInCombat = PlayerbotAI::IsTank(bot) && bot->IsInCombat();
    if (tankInCombat && !CreatureAuraMapHasNonTankExemptRow(bot->GetMapId()))
        return false;
    return PossibleTriggersValue::EndPointRinged(ai, x, y, z, AI_VALUE(Unit*, "current target"), tankInCombat);
}

WorldPosition CalculatePerpendicularPoint(const WorldPosition& A, const WorldPosition& B, float offset, bool left = true)
{
    WorldPosition direction = (B - A);
    if (direction)
        direction = direction/direction.size();

    WorldPosition perpendicularDirection(0,-direction.getY(), direction.getX(), direction.getZ());

    if (!left)
    {
        perpendicularDirection.setX(-perpendicularDirection.getX());
        perpendicularDirection.setY(-perpendicularDirection.getY());
    }

    return B + (perpendicularDirection * offset);
}

bool MovementAction::ChaseTo(WorldObject* obj, float distance, float angle)
{
    if (!ai->CanMove())
    {
        sLog.outDetail("[BOT CHASE] %s: CanMove() blocked", bot->GetName());
        return false;
    }

    if (!ai->IsSafe(obj))
    {
        sLog.outDetail("[BOT CHASE] %s: IsSafe() blocked", bot->GetName());
        return false;
    }

    // The angle MoveChase is handed is final before the guards plan against
    // the chase goal: the behind strategy replaces the caller's angle, and
    // the core treats an angle above 20 (radians) as 0.
    if (ai->HasStrategy("behind", BotState::BOT_STATE_COMBAT))
        angle = GetFollowAngle() / 3 + obj->getOrientation() + M_PI;
    if (angle > 20)
        angle = 0;

    // Creature aura keep-out: never chase into a listed creature's pulse.
    // Before every chase branch below (the far/out-of-sight walk, the hazard
    // end-point shift and the core chase fallback, which ends in melee
    // contact with the target whatever hazard it stands in).
    if (sPlayerbotAIConfig.avoidCreatureAuras && HoldChaseOutsideKeepout(obj, distance))
        return true;

    // A live boss anchor (BossAnchorPolicy.h, Hakkar's platform): no chase to a hostile beyond its radius plus the melee
    // reach, and every chase destination stays on the circle. Without a live anchor row none of this runs.
    // The meet receiver's chase of its own meet Son inside the bounded allowance (DungeonRunSeekMeetTakeReach,
    // MeetSonChaseExempt) skips the gate and the clamps for that target only; every other chase stays anchored.
    BossAnchorCircle anchor;
    Unit* const chased = dynamic_cast<Unit*>(obj);
    const bool anchored = LiveBossAnchor(ai, bot, anchor) && !(chased && MeetSonChaseExempt(ai, bot, chased));
    if (anchored && chased && bot->IsHostileTo(chased) &&
        !AnchorAllowsChase(anchor, obj->GetPositionX(), obj->GetPositionY(), kBossAnchorChaseReachYd))
    {
        sLog.outDetail("[BOT CHASE] %s -> %s: outside the boss anchor, held", bot->GetName(), obj->GetName());
        return false;
    }


    UpdateMovementState();

    bot->HandleEmoteState(0);
    if (bot->GetStandState() != UNIT_STAND_STATE_STAND)
        bot->SetStandState(UNIT_STAND_STATE_STAND);


    // Calculate the chase position
    const WorldPosition botPosition(bot);
    const WorldPosition targetPosition(obj);
    const Vector3 botPoint = botPosition.GetVector3();
    const Vector3 targetPoint = targetPosition.GetVector3();

    const float distanceToTarget = botPosition.distance(targetPosition);

    // A target out of line of sight is approached the way a far one is: by path to the
    // target itself. The straight-line chase point below is snapped to the ground and
    // must be visible from the bot (IsValidPosition), so for a target inside a mine
    // and a bot on the hill above it that point is the hill - the bot walks there,
    // still sees nothing and repeats, or falls back to a chase that does not move.
    if (distanceToTarget > sPlayerbotAIConfig.sightDistance || !bot->IsWithinLOSInMap(obj, true))
    {
        float farX = targetPosition.getX();
        float farY = targetPosition.getY();
        float farZ = targetPosition.getZ();
        if (anchored && !ClampMoveToBossAnchor(ai, bot, farX, farY, farZ))
            return false;
        return MoveTo(targetPosition.GetMapId(), farX, farY, farZ);
    }

    // Magma hold (MagmaHazardPolicy.h, RFC first-bridge deaths 2026-11-13):
    // the chase goal comes off the navmesh unsampled, so a melee chase could
    // walk onto a lava-covered shelf. Here, after the far/out-of-sight
    // hand-off above (a MoveTo to the target itself, guarded by MoveTo) and
    // before the point move and core chase below; `angle` is the final one
    // MoveChase gets, so the guard plans against the slot the core walks to.
    if (HoldChaseOutOfMagma(obj, distance, angle))
        return true;

    const Vector3 directionToTarget = (targetPoint - botPoint).directionOrZero();
    Vector3 endPoint = botPoint + (directionToTarget * std::min(distance, distanceToTarget));
    WorldPosition endPosition(obj->GetMapId(), endPoint.x, endPoint.y, endPoint.z);
    endPosition.setZ(ai::InstanceReads::Height(endPosition, bot));
    if (anchored)
    {
        float endX = endPosition.getX();
        float endY = endPosition.getY();
        float endZ = endPosition.getZ();
        if (anchored && !ClampMoveToBossAnchor(ai, bot, endX, endY, endZ))
            return false;
        endPosition = WorldPosition(obj->GetMapId(), endX, endY, endZ);
        endPoint = Vector3(endX, endY, endZ);
    }

    // Check if the end position is inside a hazard
    HazardPosition hazardPosition;
    if (IsHazardNearPosition(endPosition, &hazardPosition))
    {
        // Try to generate a nearby position outside the hazard
        const Vector3 hazardPoint = hazardPosition.first.GetVector3();
        const float hazardRangeOffset = hazardPosition.second * 1.5f;

        if (anchored)
        {
            // A live boss anchor: both dodges, left then right, are clamped onto the circle and must clear the hazard,
            // stand on the platform floor and pass the hazard and navigation checks; the first that passes is taken,
            // and with neither the chase is held this tick.
            const Vector3 left = CalculatePerpendicularPoint(endPoint, hazardPoint, hazardRangeOffset, true).GetVector3();
            const Vector3 right = CalculatePerpendicularPoint(endPoint, hazardPoint, hazardRangeOffset, false).GetVector3();
            const float dodgeXs[2] = {left.x, right.x};
            const float dodgeYs[2] = {left.y, right.y};
            float dodgeX = 0.0f;
            float dodgeY = 0.0f;
            float dodgeZ = 0.0f;
            auto const accept = [&](float px, float py)
            {
                Map* map = bot->GetMap();
                float const floor = map ? map->GetHeight(px, py, anchor.z + 5.0f) : INVALID_HEIGHT;
                if (!AnchorFloorOk(anchor, floor > INVALID_HEIGHT, floor))
                    return false;
                WorldPosition const candidate(obj->GetMapId(), px, py, floor);
                if (IsHazardNearPosition(candidate) || !IsValidPosition(candidate, botPosition))
                    return false;
                dodgeZ = floor;
                return true;
            };
            if (AnchorPickDodge(anchor, hazardPoint.x, hazardPoint.y, hazardPosition.second, dodgeXs, dodgeYs,
                    dodgeX, dodgeY, accept) < 0)
                return false;
            endPosition = WorldPosition(obj->GetMapId(), dodgeX, dodgeY, dodgeZ);
        }
        else
        {
            // The original dodge, unchanged without an anchor.
            // Generate point translated to the left
            Vector3 possibleEndPoint = CalculatePerpendicularPoint(endPoint, hazardPoint, hazardRangeOffset, true).GetVector3();

            // Check if point is valid
            WorldPosition possibleEndPosition(bot->GetMapId(), possibleEndPoint.x, possibleEndPoint.y, possibleEndPoint.z);
            if (IsValidPosition(possibleEndPosition, botPosition))
            {
                endPosition.x = possibleEndPoint.x;
                endPosition.y = possibleEndPoint.y;
                endPosition.z = possibleEndPoint.z;
            }
            else
            {
                // Generate point translated to the right
                possibleEndPoint = CalculatePerpendicularPoint(endPoint, hazardPoint, hazardRangeOffset, false).GetVector3();

                endPosition.x = possibleEndPoint.x;
                endPosition.y = possibleEndPoint.y;
                endPosition.z = possibleEndPoint.z;
            }
        }
    }

    MotionMaster& mm = *bot->GetMotionMaster();

    // Prevent moving if requested to move into a hazard
    if (IsValidPosition(endPosition, botPosition))
    {
        std::vector<WorldPosition> path = botPosition.GetPathTo(endPosition,bot);
        bool const hazardPath = GeneratePathAvoidingHazards(path);
        // The hazard-avoiding path inserts sideways points; under a live boss anchor every one must stay inside, or
        // the chase is held this tick.
        std::vector<std::pair<float, float>> pathXY;
        if (anchored && hazardPath)
            for (const WorldPosition& point : path)
                pathXY.emplace_back(point.getX(), point.getY());
        if (anchored && hazardPath && !AnchorPathInside(anchor, pathXY))
        {
            sLog.outDetail("[BOT CHASE] %s -> %s: hazard path leaves the boss anchor, held", bot->GetName(),
                obj->GetName());
            return false;
        }
        if (hazardPath)
        {
            float distance = botPosition.GetPathLength(path);
            mm.Clear(false, true);
            mm.MoveIdle(); // A raw spline does not restore the default movement generator.

            std::vector<G3D::Vector3> pointsArray = WorldPosition().toPointsArray(path);
            Movement::MoveSplineInit init(*bot, "ChaseTo");
            init.MovebyPath(pointsArray);
            if (bot->GetTransport())
                init.SetTransport(bot->GetTransport()->GetGUIDLow());
            init.Launch();
            sLog.outDetail("[BOT CHASE] %s -> %s: dist=%.1f target=%.1f pts=%u wait=%.2f (MovePath)",
                bot->GetName(), obj->GetName(), distanceToTarget, distance, (uint32)path.size(), distance / bot->GetSpeed(MOVE_RUN));
            WaitForReach(distance);
            return true;
        }
        sLog.outDetail("[BOT CHASE] %s -> %s: dist=%.1f no hazard-avoidance path (no hazards or unroutable), using MoveChase", bot->GetName(), obj->GetName(), distanceToTarget);
    }
    else
    {
        sLog.outDetail("[BOT CHASE] %s -> %s: dist=%.1f endPos invalid, falling back", bot->GetName(), obj->GetName(), distanceToTarget);
    }

    if (bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == CHASE_MOTION_TYPE)
    {
        if (!bot->IsStopped() &&
            sServerFacade.GetChaseTarget(bot) == obj)
        {
            bot->SetTargetGuid(obj->getObjectGuid()); //Needed to keep chase going in combat.
            bot->Attack((Unit*)obj, false); //Needed to keep chase going in combat.
            // The running chase keeps its own distance: an action that joins it may only raise the range it is stopped at.
            CasterStop::Chase& chase = AI_VALUE(LastMovement&, "last movement").chase;
            if (chase.generator == mm.GetCurrent() && chase.range < ChaseCastRange())
                chase.range = ChaseCastRange();
            return true;
        }
    }

    // charge
    if (bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == EFFECT_MOTION_TYPE && !bot->IsStopped())
    {
        return false;
    }

    if (!ai->IsSafe(obj)) return false;

    // Find jump shortcut
    if (ai->HasStrategy("follow chase", BotState::BOT_STATE_NON_COMBAT) && ai->AllowActivity())
    {
        bool tryJump = ai->DoSpecificAction("jump::chase", Event(), true);
        if (tryJump)
            return true;
    }

    if (!endPosition.isValid()) return false;

    // The core chase follows its target wherever it goes: never toward one outside a live boss anchor.
    if (anchored && !InsideAnchor(anchor, obj->GetPositionX(), obj->GetPositionY()))
        return false;

    bot->SetTargetGuid(obj->getObjectGuid()); //Needed to keep chase going in combat.
    bot->Attack((Unit*)obj, false); //Needed to keep chase going in combat.

    mm.MoveChase((Unit*)obj, distance, angle);
    TortoiseBots::CasterMoveStuckLog::NoteChase(bot, getName());
    AI_VALUE(LastMovement&, "last movement").chase = {mm.GetCurrent(), obj->GetObjectGuid().GetRawValue(), ChaseCastRange()};
    float dist = sServerFacade.getDistance2d(bot, obj);
    float distDiff = dist > distance ? dist - distance : 0.f;
    sLog.outDetail("[BOT CHASE] %s -> %s: dist=%.1f target=%.1f wait=%.2f (MoveChase)",
        bot->GetName(), obj->GetName(), dist, distance, distDiff / bot->GetSpeed(MOVE_RUN));
    WaitForReach(distDiff);

    return true;
}

float MovementAction::MoveDelay(float distance)
{
    return distance / bot->GetSpeed(MOVE_RUN);
}

bool MovementAction::FollowOnTransport(Unit* target)
{
    bool const onDifferentTransports = bot->m_movementInfo.t_guid != target->m_movementInfo.t_guid;
    if (!onDifferentTransports || !sServerFacade.IsDistanceLessOrEqualThan(sServerFacade.getDistance2d(bot, target), sPlayerbotAIConfig.sightDistance))
        return false;

    ai->StopMoving();

    // Leaving a transport must also clear the on-transport move flag: core
    // Transport::RemovePassenger unregisters the passenger but leaves
    // MOVEFLAG_ONTRANSPORT set, and a stale flag without a transport freezes
    // every later movement until relog (issue #216).
    if (GenericTransport* pMyTransport = bot->GetTransport())
    {
        pMyTransport->RemovePassenger(bot);
        // RemovePassenger only clears the transport state when the passenger
        // was actually in the set; zero it unconditionally so no t_guid /
        // t_pos survive, and drop the on-transport move flag the core leaves
        // behind - a stale flag without a transport freezes every later
        // movement until relog (issue #216).
        bot->m_movementInfo.ClearTransportData();
        bot->m_movementInfo.RemoveMovementFlag(MOVEFLAG_ONTRANSPORT);
    }

    if (GenericTransport* pHisTransport = target->GetTransport())
    {
        // Boarding: the static navmesh has no tiles on a moving MO_TRANSPORT, so
        // pathfinding to a master on an elevator returns PATHFIND_NOPATH and the
        // bot stops at the shaft edge (issue #216). When the master is close
        // enough - in 3D, so the bot never snaps onto a platform far above or
        // below it - step onto the platform directly. PlayerRelocation (not
        // Relocate) keeps grid, visibility and the passenger position
        // consistent; AddPassenger then sets t_guid, the local t_pos and
        // MOVEFLAG_ONTRANSPORT.
        if (!sServerFacade.IsDistanceLessOrEqualThan(bot->GetDistance(target), kTransportBoardDistance))
            return false; // wait for the platform to come down instead of snapping across the shaft

        bot->GetMap()->PlayerRelocation(bot, target->getPositionX(), target->getPositionY(), target->getPositionZ(), target->getOrientation());
        pHisTransport->AddPassenger(bot);
    }
    else
    {
        // The master stepped off onto solid ground: snap out of the shaft to
        // the master's position so ordinary ground follow resumes (issue #216).
        bot->GetMap()->PlayerRelocation(bot, target->getPositionX(), target->getPositionY(), target->getPositionZ(), target->getOrientation());
    }

    bot->SendHeartBeat();
    return true;
}


void MovementAction::WaitForReach(float distance)
{
    float duration = 1000.0f * MoveDelay(distance) + sPlayerbotAIConfig.reactDelay;
    if (duration > sPlayerbotAIConfig.maxWaitForMove)
        duration = sPlayerbotAIConfig.maxWaitForMove;

    /*Unit* target = *ai->GetAiObjectContext()->GetValue<Unit*>("current target");
    Unit* player = *ai->GetAiObjectContext()->GetValue<Unit*>("enemy player target");
    if ((player || target) && duration > sPlayerbotAIConfig.globalCoolDown)
        duration = sPlayerbotAIConfig.globalCoolDown;*/

    if (duration < 0.0f)
        duration = 0.0f;

    SetDuration(duration);
    AI_VALUE(LastMovement&, "last movement").moveWaitMs = static_cast<uint32>(duration);
}

// The wait after dispatching a travel leg. A pool bot travelling alone (no
// group: a follower re-paths to a leader that keeps moving), with no real
// player within wake range, out of combat, waits for the leg itself (up to the
// passive cap) instead of the normal move wait: the core walks the spline,
// and a turn while it is being walked does nothing for the trip. An attack,
// an order or a real player coming near wakes it (BotTurnScheduler.h).
void MovementAction::WaitForLeg(float distance)
{
    bool const sleepAllowed = sPlayerbotAIConfig.poolTravelLegSleep && ai->PoolSleepAllowed() &&
        !bot->IsInCombat() && ai->GetState() == BotState::BOT_STATE_NON_COMBAT &&
        !bot->InBattleGround() && !bot->GetGroup() && !IsReaction();
    if (!sleepAllowed)
    {
        WaitForReach(distance);
        return;
    }

    float legMs = 1000.0f * MoveDelay(distance) + sPlayerbotAIConfig.reactDelay;
    if (legMs < 0.0f)
        legMs = 0.0f;
    uint32 const waitMs = TortoiseBots::TravelLegWaitMs(static_cast<uint32>(legMs),
        sPlayerbotAIConfig.maxWaitForMove, true);
    SetDuration(waitMs);
    AI_VALUE(LastMovement&, "last movement").moveWaitMs = waitMs;
    if (waitMs > sPlayerbotAIConfig.maxWaitForMove)
        ai->SetCruisingLeg(true);
}

void MovementAction::WaitForReach(const Movement::PointsArray& path)
{
    float distance = 0.0f;
    if(!path.empty())
    {
        const Vector3* previousPoint = &path[0];
        for (auto it = path.begin() + 1; it != path.end(); ++it)
        {
            const Vector3& pathPoint = (*it);
            distance += (*previousPoint - pathPoint).length();
            previousPoint = &pathPoint;
        }
    }

    WaitForReach(distance);
}

namespace
{
// AiPlayerbot.FleeStepCap (default 0), read once at the first use.
bool FleeStepCapOn()
{
    static bool const on = []
    {
        bool const v = TortoiseBots::RunTuningConfFlag("FleeStepCap") != 0;
        sLog.outString("TortoiseBots: run switch AiPlayerbot.FleeStepCap: %s (a flee search stops after %u ms of a turn and "
            "goes on in the next one)", v ? "1" : "0", uint32(ai::kPoolFleeTurnUs / 1000));
        return v;
    }();
    return on;
}

// The "flee searches" line, every 5 minutes with either value of the switch: a capped flee is too short for a
// slow turn line, so this is what shows whether bots still get away as often.
enum class FleeSearchEnd { Moved, NoSpot, Capped };
void CountFleeSearch(FleeSearchEnd end, bool resumed, uint32 skipped, uint64 us)
{
    constexpr uint64 kEveryUs = 300000000;
    static std::atomic<uint32> moved{ 0 }, noSpot{ 0 }, cappedTurns{ 0 }, cappedSearches{ 0 }, cappedMoved{ 0 }, cappedNoSpot{ 0 }, skips{ 0 };
    static std::atomic<uint64> totalUs{ 0 }, maxUs{ 0 }, windowUs{ 0 };
    auto const add = [](std::atomic<uint32>& n, uint32 by) { n.fetch_add(by, std::memory_order_relaxed); };
    switch (end)
    {
        case FleeSearchEnd::Moved: add(moved, 1); if (resumed) add(cappedMoved, 1); break;
        case FleeSearchEnd::NoSpot: add(noSpot, 1); if (resumed) add(cappedNoSpot, 1); break;
        case FleeSearchEnd::Capped: add(cappedTurns, 1); if (!resumed) add(cappedSearches, 1); break;
    }
    add(skips, skipped);
    totalUs.fetch_add(us, std::memory_order_relaxed);
    uint64 longest = maxUs.load(std::memory_order_relaxed);
    while (us > longest && !maxUs.compare_exchange_weak(longest, us, std::memory_order_relaxed)) {}

    uint64 const nowUs = ai::slowturn::NowUs();
    uint64 since = windowUs.load(std::memory_order_relaxed);
    if (since && nowUs - since < kEveryUs)
        return;
    if (!windowUs.compare_exchange_strong(since, nowUs, std::memory_order_relaxed) || !since)
        return; // another thread writes it, or this is the first search: the window starts here
    auto const take = [](auto& n) { return n.exchange(0, std::memory_order_relaxed); };
    uint32 const m = take(moved), n = take(noSpot), ct = take(cappedTurns), cs = take(cappedSearches), cm = take(cappedMoved),
        cn = take(cappedNoSpot), sk = take(skips);
    uint64 const total = take(totalUs), top = take(maxUs);
    sLog.outString("TortoiseBots: flee searches (%u s, FleeStepCap %u): moved %u, no spot %u, %u turns stopped by the cap in %u searches "
        "(then moved %u, no spot %u), headings skipped %u, %u ms in all, longest turn %u ms",
        uint32((nowUs - since) / 1000000), FleeStepCapOn() ? 1u : 0u, m, n, ct, cs, cm, cn, sk, uint32(total / 1000), uint32(top / 1000));
}
}

bool MovementAction::Flee(Unit *target)
{
    ai::slowturn::TurnNote& note = ai::slowturn::Current();
    ai::slowturn::PartTimer const fleeTimer(note.flees, note.fleeUs);
    uint64 const fleeStartUs = ai::slowturn::NowUs();
    note.fleeResult = "not now";

    Player* master = GetMaster();
    if (!target)
        target = master;

    if (!target)
        return false;

    if (!sPlayerbotAIConfig.fleeingEnabled)
        return false;

    LastMovement& fleeMovement = AI_VALUE(LastMovement&, "last movement");
    uint32 const nowMs = WorldTimer::getMSTime();
    fleeMovement.fleeFailures.Observe(target->GetObjectGuid().GetRawValue(),
        target->GetMapId(), sServerFacade.getDistance2d(bot, target), nowMs, bot->movespline->GetId());

    if (!ai->CanMove())
    {
        fleeMovement.fleeFailures.Clear();
        ai->TellError(GetMaster(), "I am stuck while fleeing");
        return false;
    }

    // (#903: melee-range repositioning is not a hazard escape - stepping
    // out mid-cast cancels the bar. Finish the cast first; the trigger
    // re-fires next tick. The already-running flee above keeps running.)
    if (ai::MoveBlockedByCast(bot->IsNonMeleeSpellCasted(false, true, true), false))
        return false;

    HostileReference* ref = sServerFacade.GetThreatManager(target).getCurrentVictim();
    const bool isTarget = ref && ref->getTarget() == bot;

    time_t lastFlee = AI_VALUE(LastMovement&, "last movement").lastFlee;
    time_t now = time(0);
    uint32 fleeDelay = urand(2, sPlayerbotAIConfig.returnDelay / 1000);

    // let hunter kite mob
    if (isTarget && bot->GetClass() == CLASS_HUNTER)
    {
        fleeDelay = 1;
    }

    if (lastFlee && sServerFacade.isMoving(bot))
    {
        if ((now - lastFlee) <= fleeDelay)
        {
            note.fleeResult = "still running";
            return true;
        }
    }

    const bool isHealer = ai->IsHeal(bot);
    const bool isTank = ai->IsTank(bot);
    const bool isDps = !isHealer && !isTank;
    const bool isRanged = ai->IsRanged(bot);
    const bool needHealer = !isHealer && AI_VALUE2(uint8, "health", "self target") < 50;

    Unit* fleeTarget = nullptr;
    Group* group = bot->GetGroup();
    // Cleared ground first: in a dungeon or raid a mob on a caster, healer or
    // ranged bot backs it off along the recorded trail before the old order runs, whose run-to-member
    // step can walk toward the next pack and whose usefulness check refuses a
    // mob that hits from melee range without standing inside the bot yet.
    // Hold position turns every self-initiated move away off.
    Map* instanceMap = bot->GetMap();
    if (isTarget && !isTank && (isRanged || isHealer) && !ai->HasStrategy("hold position", BotState::BOT_STATE_COMBAT) &&
        group && instanceMap && (instanceMap->IsDungeon() || instanceMap->IsRaid()))
    {
        bool const playerAttacker = target->IsPlayer();
        float const trailDistance = (playerAttacker || WorldPosition(bot).isOverworld())
            ? (ai->GetRange("flee") * 2) : ai->GetRange("flee");
        ai::slowturn::PartTimer const trailTimer(note.fleeTrails, note.fleeTrailUs);
        IdleMobVeto const trailVeto(ai, bot, AI_VALUE(std::list<ObjectGuid>, "possible targets no los"), target, trailDistance);
        if (FleeAlongLeadTrail(target, trailDistance, trailVeto, nowMs))
        {
            note.fleeResult = "trail";
            return true;
        }
    }

    if (group)
    {
        Unit* spareTarget = nullptr;
        std::vector<Unit*> possibleTargets;
        const float minFleeDistance = 5.0f;
        const float maxFleeDistance = isTarget ? 40.0f : ai->GetRange("spell") * 1.5;
        const float minRangedTargetDistance = ai->GetRange("spell") / 2 + ai->GetRange("follow");

        for (Player* groupMember : LiveGroupMembers(group))
        {

            // Ignore group member if is not alive or on a different zone
            if (!groupMember || groupMember->IsBeingTeleported() || groupMember == bot || groupMember == master || !sServerFacade.IsAlive(groupMember) || bot->GetMapId() != groupMember->GetMapId())
                continue;

            // Don't flee to group member if too close or too far
            float const distanceToGroupMember = sServerFacade.getDistance2d(bot, groupMember);
            if (distanceToGroupMember < minFleeDistance || distanceToGroupMember > maxFleeDistance)
                continue;

            if (PlayerbotAI* groupMemberBotAi = PlayerbotAIStorage::Instance().GetAI(groupMember))
            {
                // Ignore if the group member is affected by an aoe spell
                if (groupMemberBotAi->GetAiObjectContext()->GetValue<bool>("has area debuff", "self target")->Get())
                    continue;
            }

            // If the bot is currently being targeted
            if(isTarget)
            {
                // Try to flee to tank
                if (ai->IsTank(groupMember))
                {
                    float distanceToTank = sServerFacade.getDistance2d(bot, groupMember);
                    float distanceToTarget = sServerFacade.getDistance2d(bot, target);
                    if (distanceToTank > minFleeDistance && distanceToTank < maxFleeDistance)
                    {
                        possibleTargets.push_back(groupMember);
                    }
                }
            }
            else
            {
                // Try to flee to healers (group healers together or approach a healer if needed)
                if ((isHealer && ai->IsHeal(groupMember)) || needHealer)
                {
                    const float distanceToTarget = sServerFacade.getDistance2d(groupMember, target);
                    if (distanceToTarget > minRangedTargetDistance && (needHealer || groupMember->IsWithinLOSInMap(target, true)))
                    {
                        possibleTargets.push_back(groupMember);
                    }
                }
                // Try to flee to ranged (group ranged together)
                else if (isRanged && ai->IsRanged(groupMember))
                {
                    const float distanceToTarget = sServerFacade.getDistance2d(groupMember, target);
                    if (distanceToTarget > minRangedTargetDistance && distanceToTarget < ai->GetRange("spell") &&
                        groupMember->IsWithinLOSInMap(target, true))
                    {
                        possibleTargets.push_back(groupMember);
                    }
                }
            }
        }

        if (!possibleTargets.empty())
        {
            fleeTarget = possibleTargets[urand(0, possibleTargets.size() - 1)];
        }
        else
        {
            // If nothing was found, let's try the master
            if (master && sServerFacade.IsAlive(master) && master->IsWithinLOSInMap(target, true))
            {
                // Don't flee to group member if too close or too far
                float const distanceToMaster = sServerFacade.getDistance2d(bot, master);
                if (distanceToMaster > minFleeDistance && distanceToMaster < maxFleeDistance)
                {
                    if(isRanged)
                    {
                        const float distanceToTarget = sServerFacade.getDistance2d(master, target);
                        if (distanceToTarget > minRangedTargetDistance && distanceToTarget < ai->GetRange("spell"))
                        {
                            fleeTarget = master;
                        }
                    }
                    else
                    {
                        fleeTarget = master;
                    }
                }
            }
        }
    }

    bool succeeded = false;
    bool const stepAway = !ai->HasRealPlayerMaster() && !ai->IsRealPlayer(target);
    bool const capped = stepAway && FleeStepCapOn();
    // FleeStepCap: a run to a member that used up the turn's time and found no way is not asked again for
    // a while; the step away takes over.
    if (fleeTarget && !(capped && PoolFleeSearchBackedOff(fleeMovement.fleeMemberFailMs, nowMs)))
    {
        ai::slowturn::PartTimer const memberTimer(note.fleeMemberRuns, note.fleeMemberUs);
        uint64 const runStartUs = ai::slowturn::NowUs();
        succeeded = MoveNear(fleeTarget, sPlayerbotAIConfig.contactDistance, capped ? kPoolFleeTurnUs : 0);
        if (capped)
            fleeMovement.fleeMemberFailMs = !succeeded && ai::slowturn::NowUs() - runStartUs >= kPoolFleeTurnUs ? (nowMs ? nowMs : 1) : 0;
    }
    note.fleeResult = succeeded ? "member" : "no spot";
    if (succeeded)
        TortoiseBots::CasterMoveStuckLog::NoteFlee(bot);

    if (stepAway)
    {
        // A flee toward a group member is already under way: keep it.
        if (succeeded)
            return true;

        bool fullDistance = false;
        if (target->IsPlayer())
            fullDistance = true;
        if (WorldPosition(bot).isOverworld())
            fullDistance = true;

        float distance = fullDistance ? (ai->GetRange("flee") * 2) : ai->GetRange("flee");

        // Not a MoveChase at flee range: the core chase generator holds
        // position while a standing target is within 1.4x the offset, so that
        // flee "succeeded" every tick without moving. A checked point step
        // moves for real, and fails when there is nowhere to go so the
        // engine falls back to fighting.
        return FleeStepAway(target, distance, fleeStartUs);
    }

    // Generate a position to flee
    if(!succeeded)
    {
        if (lastFlee && bot->GetGroup())
        {
            if (!lastFlee)
            {
                AI_VALUE(LastMovement&, "last movement").lastFlee = now;
            }
            else
            {
                if ((now - lastFlee) > fleeDelay)
                {
                    AI_VALUE(LastMovement&, "last movement").lastFlee = 0;
                }
                else
                {
                    succeeded = false;
                }
            }
        }
        bool fullDistance = false;
        if (target->IsPlayer())
            fullDistance = true;
        if (WorldPosition(bot).isOverworld())
            fullDistance = true;

        float const fleeDistance = fullDistance ? (ai->GetRange("flee") * 2) : ai->GetRange("flee");
        FleeManager manager(bot, fleeDistance, bot->GetAngle(target) + M_PI);
        if (!manager.isUseful())
        {
            return false;
        }

        // Around a corner the next pack has no line of sight to the bot yet,
        // so the list without the sight filter is the one that knows it.
        IdleMobVeto const idleMobs(ai, bot, AI_VALUE(std::list<ObjectGuid>, "possible targets no los"), target, fleeDistance);
        if (FleeAlongLeadTrail(target, fleeDistance, idleMobs, nowMs))
        {
            note.fleeResult = "trail";
            return true;
        }
        manager.SetIdleMobVeto(&idleMobs);

        if (!urand(0, 50) && ai->HasStrategy("emote", BotState::BOT_STATE_NON_COMBAT))
        {
            std::vector<uint32> sounds;
            sounds.push_back(304); // guard
            sounds.push_back(306); // flee
            ai->PlayEmote(sounds[urand(0, sounds.size() - 1)]);
        }

        float rx, ry, rz;
        if (!manager.CalculateDestination(&rx, &ry, &rz, &fleeMovement.fleeFailures, nowMs))
        {
            ai->TellError(GetMaster(), "Nowhere to flee");
            return false;
        }

        float const fleeHeading = WorldPosition(bot).GetAngleTo(
            WorldPosition(target->GetMapId(), rx, ry, rz));
        float const fleeStartDistance = sServerFacade.getDistance2d(bot, target);
        if(MoveTo(target->GetMapId(), rx, ry, rz))
        {
            NoteFleeDispatch(target, fleeHeading, fleeStartDistance, nowMs);
            note.fleeResult = "manager";
            succeeded = true;
        }
    }

    return succeeded;
}

// Back off the way the group came: the leader's recorded path is ground the
// group already walked through. Farthest step first, shorter ones after it.
bool MovementAction::FleeAlongLeadTrail(Unit* target, float distance, IdleMobVeto const& idleMobs, uint32 nowMs)
{
    std::vector<FollowTrailPoint> const& trail = ai->GetLeadTrail();
    int nearest = -1;
    int const first = FollowTrailBackOffIndex(trail, bot->GetPositionX(), bot->GetPositionY(), distance, &nearest);
    if (first < 0)
        return false;

    LastMovement& lm = AI_VALUE(LastMovement&, "last movement");
    WorldPosition const botPos(bot);
    float const startDistance = sServerFacade.getDistance2d(bot, target);
    for (int i = first; i < nearest; ++i)
    {
        FollowTrailPoint const& point = trail[static_cast<std::size_t>(i)];
        if (sServerFacade.getDistance2d(target, point.x, point.y) < startDistance + sPlayerbotAIConfig.followDistance)
            continue;
        float const heading = botPos.GetAngleTo(WorldPosition(bot->GetMapId(), point.x, point.y, point.z));
        if (!lm.fleeFailures.IsHeadingFree(heading, nowMs))
            continue;
        if (idleMobs.Wakes(point.x, point.y))
            continue;
        if (!target->IsWithinLOS(point.x, point.y, point.z + bot->GetCollisionHeight(), true))
            continue;
        if (!MoveTo(bot->GetMapId(), point.x, point.y, point.z))
            continue;
        NoteFleeDispatch(target, heading, startDistance, nowMs);
        return true;
    }
    return false;
}

void MovementAction::NoteFleeDispatch(Unit* target, float heading, float startDistance, uint32 nowMs)
{
    LastMovement& lm = AI_VALUE(LastMovement&, "last movement");
    time_t const now = time(0);
    // Count successive flee dispatches so FleeMultiplier can detect a flee loop and
    // hand priority back to spellcasting. A dispatch within the return window of the
    // previous one is "subsequent" (loop); otherwise it's a fresh flee episode.
    if (lm.lastFleeAttempt && (now - lm.lastFleeAttempt) <= (time_t)(sPlayerbotAIConfig.returnDelay / 1000))
        lm.fleeCount++;
    else
        lm.fleeCount = 1;
    lm.lastFleeAttempt = now;
    lm.lastFlee = now;
    lm.fleeFailures.BeginAttempt(target->GetObjectGuid().GetRawValue(),
        target->GetMapId(), heading, startDistance, nowMs, bot->movespline->GetId());
    lm.lastSpreadStepMs = WorldTimer::getMSTime();
}

bool MovementAction::FleeStepAway(Unit* target, float distance, uint64 fleeStartUs)
{
    LastMovement& lm = AI_VALUE(LastMovement&, "last movement");
    uint32 const nowMs = WorldTimer::getMSTime();
    ai::slowturn::TurnNote& note = ai::slowturn::Current();
    // A search that just found nothing is not repeated every tick.
    if (PoolFleeSearchBackedOff(lm.fleeNoSpotMs, nowMs))
    {
        note.fleeResult = "backed off";
        return false;
    }

    uint64 const searchStartUs = ai::slowturn::NowUs();
    WorldPosition const botPos(bot);
    float const startDistance = sServerFacade.getDistance2d(bot, target);
    // R3 (fair-fight losses): flee from the attackers' pack, not from one
    // mob. A bot between two attackers that ran from the current target
    // alone could step toward the second one (median 0 yd gained, Oct 2026
    // poll). The centroid of the live attackers is the pack's middle; the
    // single-target heading stays when there is no pack (solo target).
    float away;
    {
        // Fixed stack scratch: attacker counts are tiny and this runs every
        // flee tick, so no heap vector. Total live attackers is counted
        // separately because the centroid only sees the capped prefix.
        Unit* liveAttackers[kPoolFleeMaxPackAttackers];
        int liveCount = 0;
        int totalLive = 0;
        for (Unit* attacker : bot->GetAttackers())
        {
            if (!attacker || !sServerFacade.IsAlive(attacker) || attacker->GetMapId() != bot->GetMapId())
                continue;
            ++totalLive;
            if (liveCount < kPoolFleeMaxPackAttackers)
                liveAttackers[liveCount++] = attacker;
        }
        ai::FleePackPoint pack = ai::PoolFleePackCentroid(
            ai::FleeAttackerPrefix<Unit*>{ liveAttackers, liveCount },
            [](Unit* unit, float& x, float& y) { x = unit->GetPositionX(); y = unit->GetPositionY(); return true; });
        if (pack.valid && totalLive > 1)
            away = std::atan2(bot->GetPositionY() - pack.y, bot->GetPositionX() - pack.x);
        else
            away = target->GetAngle(bot);
    }

    IdleMobVeto const idleMobs(ai, bot, AI_VALUE(std::list<ObjectGuid>, "possible targets"), target, distance);
    ++note.fleeSetups;
    note.fleeSetupUs += ai::slowturn::NowUs() - searchStartUs;

    // FleeStepCap: go on where the last turn stopped (PoolFleePolicy.h).
    bool const capped = FleeStepCapOn();
    FleeSearchFrom const from{ target->GetObjectGuid().GetRawValue(), bot->GetMapId(), botPos.getX(), botPos.getY(), botPos.getZ(), away };
    int const first = capped ? lm.fleeResume.Begin(from, nowMs) : 0;
    uint32 skipped = 0;
    int checks = 0;

    float offsets[kPoolFleeHeadingCount];
    int const count = PoolFleeHeadingOffsets(offsets);
    for (int i = first; i < count; ++i)
    {
        float const heading = away + offsets[i];
        // Headings that just failed to gain distance are skipped; when every
        // one has failed the bot fights instead of fleeing again.
        if (!lm.fleeFailures.IsHeadingFree(heading, nowMs))
        {
            ++note.fleeSkipped;
            ++skipped;
            continue;
        }

        WorldPosition cand = botPos + WorldPosition(0, distance * cos(heading), distance * sin(heading), 1.0f);
        if (capped && lm.fleeBlocked.IsBlocked(bot->GetMapId(), botPos.getX(), botPos.getY(), botPos.getZ(), cand.getX(), cand.getY(), nowMs))
        {
            ++note.fleeSkipped;
            ++skipped;
            continue;
        }
        ++note.fleeHeadings;
        cand.setZ(ai::InstanceReads::Height(cand, bot));
        if (cand.isInWater())
            continue;

        if (idleMobs.Wakes(cand.getX(), cand.getY()))
            continue;

        bool inSight;
        {
            ai::slowturn::PartTimer const sightTimer(note.fleeSights, note.fleeSightUs);
            inSight = bot->IsWithinLOS(cand.getX(), cand.getY(), cand.getZ() + bot->GetCollisionHeight());
        }
        if (!inSight)
            continue;

        // The turn's time is spent: fight this turn, ask this heading first in the next one.
        if (capped && !PoolFleeMayCheckPath(checks, ai::slowturn::NowUs() - fleeStartUs))
        {
            lm.fleeResume.Stop(i, from, nowMs);
            note.fleeResult = "capped";
            CountFleeSearch(FleeSearchEnd::Capped, first > 0, skipped, ai::slowturn::NowUs() - searchStartUs);
            return false;
        }

        ++checks;
        bool reachable;
        {
            ai::slowturn::PartTimer const pathTimer(note.fleePaths, note.fleePathUs);
            reachable = capped ? cand.isPathTo(cand.getPathFromPath({ botPos }, bot, kPoolFleePathSteps)) : botPos.canPathTo(cand, bot);
        }
        if (!reachable)
        {
            if (capped)
                lm.fleeBlocked.Remember(bot->GetMapId(), botPos.getX(), botPos.getY(), botPos.getZ(), cand.getX(), cand.getY(), nowMs);
            continue;
        }

        bool moving;
        {
            ai::slowturn::PartTimer const moveTimer(note.fleeMoves, note.fleeMoveUs);
            moving = MoveTo(bot->GetMapId(), cand.getX(), cand.getY(), cand.getZ());
        }
        if (!moving)
            continue;

        NoteFleeDispatch(target, heading, startDistance, nowMs);
        lm.fleeNoSpotMs = 0;
        lm.fleeResume.Done();
        note.fleeResult = "step";
        CountFleeSearch(FleeSearchEnd::Moved, first > 0, skipped, ai::slowturn::NowUs() - searchStartUs);
        return true;
    }

    lm.fleeNoSpotMs = nowMs ? nowMs : 1;
    lm.fleeResume.Done();
    note.fleeResult = "no spot";
    CountFleeSearch(FleeSearchEnd::NoSpot, first > 0, skipped, ai::slowturn::NowUs() - searchStartUs);
    return false;
}

void MovementAction::ClearIdleState()
{
    context->GetValue<time_t>("stay time")->Set(0);
    context->GetValue<ai::PositionMap&>("position")->Get()["random"].Reset();
}

bool MovementAction::IsValidPosition(const WorldPosition& position, const WorldPosition& visibleFromPosition)
{
    const WorldPosition botPosition(bot);
    return botPosition.canPathTo(position, bot) &&
           MaNGOS::IsValidMapCoord(position.getX(), position.getY(), position.getZ(), 0.0f) &&
           ai::InstanceReads::Los(position, visibleFromPosition, bot, bot->GetCollisionHeight()) &&
           !IsHazardNearPosition(position);
}

bool MovementAction::IsHazardNearPosition(const WorldPosition& position, HazardPosition* outHazard)
{
    AiObjectContext* context = PlayerbotAIStorage::Instance().GetAI(bot)->GetAiObjectContext();
    std::list<HazardPosition> hazards = AI_VALUE(std::list<HazardPosition>, "hazards");
    if (!hazards.empty())
    {
        for (const HazardPosition& hazard : hazards)
        {
            const WorldPosition& hazardPosition = hazard.first;
            const float hazardRange = hazard.second;
            const float distance = position.distance(hazardPosition);
            if (distance <= hazardRange)
            {
                if (outHazard)
                {
                    *outHazard = hazard;
                }

                return true;
            }
        }
    }

    return false;
}

void MovementAction::NoteSafeDropLanding()
{
    // The "landed" line of a launched safe drop (H6): the HP after the fall
    // shows whether a bot's server-side spline takes fall damage at all.
    if (!safeDropLanding.pending)
        return;
    uint32 const nowMs = WorldTimer::getMSTime();
    if (!safeDropLanding.Due(nowMs))
        return;
    safeDropLanding.pending = false;
    sLog.outString("safedrop: %s landed drop %.1f hp %.0f->%.0f at %.1f,%.1f,%.1f alive %d map %u",
        bot->GetName(), safeDropLanding.dropYd, safeDropLanding.hpBeforePct, bot->GetHealthPercent(),
        bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(), bot->IsAlive() ? 1 : 0, bot->GetMapId());
}

bool MovementAction::StepDownOffLedge(Unit* target, char const* goalName, bool shortcutOnly)
{
    // Dungeon navmeshes have islands: raised daises and ledges the mesh does
    // not link to the floor (Uldaman's Hall of the Keepers has 17, about 4 yd
    // up). A bot summoned or teleported onto one gets only a partial path to
    // its target that ends about a yard from it; the core's chase and follow
    // stand still on such a path in sight of the target and the reach waited
    // out the whole fight (Uldaman VM run 2026-10-12, the party on the dais
    // above the Rockchewer). Owner decision 2026-10-12: in dungeons only, the
    // bot steps down off the ledge like a player does. Nothing here runs
    // outside instances, and the probe is paced by ledgeStepDown so no bot
    // searches on every tick.
    //
    // H6 safe drop (Jeff 2026-12-20, AiPlayerbot.DungeonSafeDropYd, 0 = off):
    // the drop may be up to the setting (an HP gate past the core's 14.57 yd
    // no-damage height, no unpulled hostile at the landing), and besides the
    // island case a shortcut: the goal more than 4 yd lower and the complete
    // walk a detour (paced by safeDrop). shortcutOnly runs only the shortcut
    // (the follow's call before its generator guard).
    NoteSafeDropLanding();

    if (!target || !target->IsInWorld() || target->GetMapId() != bot->GetMapId())
        return false;

    Map* map = bot->GetMap();
    if (!map || !map->IsDungeon() || bot->GetTransport() || bot->IsTaxiFlying() || bot->IsFlying() || bot->IsInWater())
        return false;

    if (!ai->CanMove() || !ai->IsSafe(target) || bot->IsNonMeleeSpellCasted(true, false, true))
        return false;

    // Not while something is hitting the bot: stepping away would drag the
    // fight off the tank, and a creature in melee contact is reachable anyway.
    bool beingHit = false;
    for (Unit* attacker : bot->GetAttackers())
    {
        if (attacker && attacker->IsAlive() && attacker->CanReachWithMeleeAutoAttack(bot))
        {
            beingHit = true;
            break;
        }
    }
    if (beingHit)
        return false;

    LedgeStepDownLimits const limits = LedgeLimitsFor(DungeonSafeDropYd());
    if (shortcutOnly && !limits.safeDrop)
        return false;

    uint32 const nowMs = WorldTimer::getMSTime();
    uint64 const targetKey = target->GetObjectGuid().GetRawValue();
    bool const islandDue = !shortcutOnly && ledgeStepDown.Due(nowMs, bot->GetPositionX(), bot->GetPositionY(), targetKey);
    bool const shortcutDue = limits.safeDrop && safeDrop.Due(nowMs, targetKey);
    if (!islandDue && !shortcutDue)
        return false;

    LedgePoint from;
    from.x = bot->GetPositionX();
    from.y = bot->GetPositionY();
    from.z = bot->GetPositionZ();
    LedgePoint goal;
    goal.x = target->GetPositionX();
    goal.y = target->GetPositionY();
    goal.z = target->GetPositionZ();

    // The shortcut needs the goal more than 4 yd lower: no path search otherwise.
    if (!islandDue && from.z - goal.z <= kSafeDropGoalBelowYd)
    {
        safeDrop.NotNeeded(nowMs);
        return false;
    }

    // Times the whole probe: the walk pathfind plus up to 28 landing pathfinds.
    static uint16_t profSlot = 0;
    ai::turnprof::SectionScope profSection(profSlot, "safe drop probe");
    PathFinder path(bot);
    WorldPosition::ExcludeSteepSlopes(path);
    path.calculate(goal.x, goal.y, goal.z, false);
    bool const incomplete = (path.getPathType() & PATHFIND_INCOMPLETE) != 0;
    float partialEndDistance = 0.0f;
    float pathYd = 0.0f;
    Movement::PointsArray const& points = path.getPath();
    if (!points.empty())
    {
        // Horizontal only: the partial end sits on the navmesh, which can be a
        // yard above or below the bot's feet on stairs or slopes, and that Z
        // gap alone must not read as headway (or its absence).
        float const dx = points.back().x - from.x;
        float const dy = points.back().y - from.y;
        partialEndDistance = std::sqrt(dx * dx + dy * dy);
        for (size_t i = 1; i < points.size(); ++i)
            pathYd += (points[i] - points[i - 1]).length();
    }

    bool island = false;
    if (islandDue)
    {
        island = UseLedgeStepDown(true, incomplete, partialEndDistance, beingHit);
        if (!island)
            ledgeStepDown.Probed(nowMs, LedgeProbeResult::NotStuck);
    }
    bool shortcut = false;
    if (shortcutDue)
    {
        if (island)
            safeDrop.NotNeeded(nowMs); // the island step-down runs this time
        else
        {
            float const sx = goal.x - from.x;
            float const sy = goal.y - from.y;
            float const sz = goal.z - from.z;
            float const straightYd = std::sqrt(sx * sx + sy * sy + sz * sz);
            shortcut = UseSafeDropShortcut(true, beingHit, from.z, goal.z, path.getPathType() == PATHFIND_NORMAL,
                pathYd, straightYd);
            if (!shortcut)
                safeDrop.NotNeeded(nowMs);
        }
    }
    if (!island && !shortcut)
        return false;

    auto const groundAt = [map, &limits](float x, float y, float z, float& outZ)
    {
        if (!MaNGOS::IsValidMapCoord(x, y, z))
            return false;
        float const height = map->GetHeight(x, y, z + 0.5f, true, limits.maxDrop + 2.0f);
        if (height <= INVALID_HEIGHT)
            return false;
        outZ = height;
        return true;
    };
    // No lava or slime under the landing point (GetHeight returns the bed
    // under a liquid, which can sit inside the height band) and no AoE hazard.
    auto const landingSafe = [this, map](LedgePoint const& point)
    {
        GridMapLiquidData liquid{};
        // Half a yard above the bed: a ray from exactly on it can miss its own floor (t > 0, WorldModel.cpp:75; cf. GridMap.cpp:1212).
        if (map->GetTerrain()->getLiquidStatus(point.x, point.y, point.z + 0.5f, MAP_ALL_LIQUIDS, &liquid) != LIQUID_MAP_NO_WATER &&
            (liquid.type_flags & (MAP_LIQUID_TYPE_MAGMA | MAP_LIQUID_TYPE_SLIME)))
            return false;
        return !IsHazardNearPosition(WorldPosition(bot->GetMapId(), point.x, point.y, point.z));
    };
    // Each leg is checked low (half a yard up, so a railing or a low wall
    // blocks it; with the safe drop on, chest height, so a rail a player hops
    // over does not) and at eye height (so a wall or an overhang does).
    float const eyeHeight = bot->GetCollisionHeight();
    float const lowRay = limits.safeDrop ? kSafeDropChestRayYd : 0.5f;
    auto const clearLine = [map, eyeHeight, lowRay](LedgePoint const& a, LedgePoint const& b)
    {
        return map->isInLineOfSight(a.x, a.y, a.z + lowRay, b.x, b.y, b.z + lowRay, true) &&
            map->isInLineOfSight(a.x, a.y, a.z + eyeHeight, b.x, b.y, b.z + eyeHeight, true);
    };
    auto const pathFromLanding = [this, &goal](LedgePoint const& point)
    {
        PathFinder probe(bot);
        WorldPosition::ExcludeSteepSlopes(probe);
        probe.calculate(Vector3(point.x, point.y, point.z), Vector3(goal.x, goal.y, goal.z), false);
        LedgePathProbe result;
        result.normal = probe.getPathType() == PATHFIND_NORMAL;
        Movement::PointsArray const& steps = probe.getPath();
        if (!steps.empty())
        {
            result.hasStart = true;
            result.start.x = steps.front().x;
            result.start.y = steps.front().y;
            result.start.z = steps.front().z;
            for (size_t i = 1; i < steps.size(); ++i)
                result.length += (steps[i] - steps[i - 1]).length();
        }
        return result;
    };
    // Unpulled hostiles whose aggro reaches the landing: one bounded grid
    // visit, only for a candidate that passed every other check.
    ObjectGuid const goalGuid = target->GetObjectGuid();
    auto const landingMobs = [this, map, goalGuid](LedgePoint const& point)
    {
        std::list<Creature*> found;
        SafeDropLandingMobCheck check(bot, goalGuid, point.x, point.y, point.z);
        MaNGOS::CreatureListSearcher<SafeDropLandingMobCheck> searcher(found, check);
        Cell::VisitAllObjects(point.x, point.y, map, searcher, kSafeDropLandingSearchYd, true);
        return static_cast<uint32>(found.size());
    };

    float const hpBeforePct = bot->GetHealthPercent();
    LedgeDropInputs inputs;
    inputs.limits = limits;
    inputs.hpPct = hpBeforePct / 100.0f;
    inputs.pathBeforeYd = shortcut ? pathYd : 0.0f;
    LedgeStepDownChoice const choice = SelectLedgeDrop(from, goal, inputs, groundAt, landingSafe, clearLine,
        pathFromLanding, landingMobs);
    if (island)
        ledgeStepDown.Probed(nowMs, choice.valid ? LedgeProbeResult::Stepped : LedgeProbeResult::NoFloor);
    else
        safeDrop.Probed(nowMs, choice.valid);

    // The safedrop line (H6; only with the switch on): every drop, and the
    // first 50 failed probes, then every 100th (all bots). A probe with no
    // floor 2 yd or more below in reach (result none) is not logged.
    if (limits.safeDrop && choice.result != SafeDropResult::None &&
        (choice.valid || SafeDropFailLogged(++sSafeDropFailLines)))
    {
        sLog.outString("safedrop: %s goal %s from %.1f,%.1f,%.1f edge %.1f,%.1f,%.1f land %.1f,%.1f,%.1f drop %.1f "
            "los %d path %.1f -> %.1f hp %.0f->%.0f landing_mobs %u result %s mode %s map %u",
            bot->GetName(), goalName ? goalName : "target", from.x, from.y, from.z, choice.edge.x, choice.edge.y,
            choice.edge.z, choice.point.x, choice.point.y, choice.point.z, choice.dropYd, choice.los ? 1 : 0, pathYd,
            choice.pathAfterYd, hpBeforePct, choice.hpAfterPct * 100.0f, choice.landingMobs,
            SafeDropResultName(choice.result), island ? "island" : "shortcut", bot->GetMapId());
    }

    if (!choice.valid)
    {
        ai->TellDebug(GetMaster(), "Stuck on a ledge above " + std::string(target->GetName()) + " - no floor to step down to", "debug move");
        return false;
    }

    bot->HandleEmoteState(0);
    if (bot->GetStandState() != UNIT_STAND_STATE_STAND)
        bot->SetStandState(UNIT_STAND_STATE_STAND);

    // A raw two-leg spline, no navmesh (it has no link off the island, so a
    // path-finding move would stop at the edge again): flat out over the edge
    // at the bot's own height, then down to the floor. A straight line from
    // foot to foot would cut through the platform itself. path[0] is the
    // current position, as the core's spline expects. Both legs must have
    // length: Launch overwrites legs[0] with the live position, so a bot that
    // drifted onto the edge (or an edge sampled at the feet) would launch a
    // zero-length spline and freeze in MoveIdle.
    float const ex = choice.edge.x - from.x;
    float const ey = choice.edge.y - from.y;
    float const lx = choice.point.x - choice.edge.x;
    float const ly = choice.point.y - choice.edge.y;
    float const lz = choice.point.z - choice.edge.z;
    if (ex * ex + ey * ey < 0.01f || lx * lx + ly * ly + lz * lz < 0.01f)
        return false;
    std::vector<G3D::Vector3> legs;
    legs.push_back(G3D::Vector3(from.x, from.y, from.z));
    legs.push_back(G3D::Vector3(choice.edge.x, choice.edge.y, choice.edge.z));
    legs.push_back(G3D::Vector3(choice.point.x, choice.point.y, choice.point.z));

    MotionMaster& mm = *bot->GetMotionMaster();
    mm.Clear(false, true);
    mm.MoveIdle(); // A raw spline does not restore the default movement generator.
    Movement::MoveSplineInit init(*bot, "StepDownOffLedge");
    init.MovebyPath(legs);
    init.SetWalk(false);
    init.Launch();

    WaitForReach(std::sqrt(ex * ex + ey * ey) + std::sqrt(lx * lx + ly * ly + lz * lz));

    if (limits.safeDrop)
    {
        safeDropLanding.pending = true;
        safeDropLanding.launchMs = nowMs;
        int32 const durationMs = bot->movespline ? bot->movespline->Duration() : 0;
        safeDropLanding.durationMs = durationMs > 0 ? static_cast<uint32>(durationMs) : 0;
        safeDropLanding.hpBeforePct = hpBeforePct;
        safeDropLanding.dropYd = choice.dropYd;
    }

    ai->TellDebug(GetMaster(), "Stepping down off a ledge towards " + std::string(target->GetName()), "debug move");
    sPlayerbotAIConfig.logEvent(ai, "LedgeStepDown", target->GetName(),
        "drop=" + std::to_string((int)(from.z - choice.point.z)) + "|map=" + std::to_string(bot->GetMapId()));
    return true;
}

bool MovementAction::GeneratePathAvoidingHazards(std::vector<WorldPosition>& movePath)
{
    std::list<HazardPosition> hazards = AI_VALUE(std::list<HazardPosition>, "hazards");
    if (hazards.empty())
        return false;

    std::vector<WorldPosition> collidingHazards;
    // The rewrite below moves points sideways off the navmesh route; the
    // post-pass validates each moved leg and restores this snapshot when one
    // has no real path (the callers then keep the original route).
    std::vector<WorldPosition> const originalPath = movePath;
    std::vector<WorldPosition> movedPoints;
    bool pathModified = false;

    // Start the iteration on the second point (the first and last points can't be modified)
    bool firstPoint = true;
    uint8 pointsInserted = 0;
    const uint8 maxPointsInserted = 20;
    WorldPosition previousPosition = movePath.front();
    for (uint32 i = 1; i < movePath.size() - 1; i++)
    {
        bool pointInserted = false;
        WorldPosition pathPoint = movePath[i];
        for (auto& [hazardPosition, hazardRange] : hazards)
        {
            const float hazardRangeOffset = hazardRange * 1.5f;

            // Check if the path point is inside a hazard
            {
                const float distanceToHazard = pathPoint.distance(hazardPosition);
                if (distanceToHazard <= hazardRange)
                {
                    collidingHazards.push_back(hazardPosition);

                    // Move the point out of the hazard range in perpendicular from previous point
                    // Generate point translated to the left
                    WorldPosition possiblePathPoint = CalculatePerpendicularPoint(previousPosition, hazardPosition, hazardRangeOffset, true);

                    // Check if point is valid
                    WorldPosition possiblePathPosition(bot->GetMapId(), possiblePathPoint.getX(), possiblePathPoint.getY(), possiblePathPoint.getZ());
                    if (IsValidPosition(possiblePathPosition, previousPosition))
                    {
                        pathModified = true;
                        pathPoint = possiblePathPoint;
                        movedPoints.push_back(possiblePathPoint);
                    }
                    else
                    {
                        // Generate point translated to the right
                        possiblePathPoint = CalculatePerpendicularPoint(previousPosition, hazardPosition, hazardRangeOffset, false);

                        // Check if point is valid
                        WorldPosition possiblePathPosition(bot->GetMapId(), possiblePathPoint.getX(), possiblePathPoint.getY(), possiblePathPoint.getZ());
                        if (IsValidPosition(possiblePathPosition, previousPosition))
                        {
                            pathModified = true;
                            pathPoint = possiblePathPoint;
                            movedPoints.push_back(possiblePathPoint);
                        }
                    }
                }
            }

            // Check if the line between the previous point and the current point goes through a hazard
            // Don't check for the line between the first point and second
            if (!firstPoint && (pointsInserted < maxPointsInserted))
            {
                WorldPosition directionFromPreviousPoint = (pathPoint - previousPosition);
                const float distanceToPreviousPoint = std::max(directionFromPreviousPoint.size(), 0.0001f);
                directionFromPreviousPoint = directionFromPreviousPoint / distanceToPreviousPoint;
                WorldPosition inBetweenPathPoint = previousPosition + (directionFromPreviousPoint * distanceToPreviousPoint * 0.5f);

                // Check if the point between path points is inside a hazard
                WorldPosition directionFromHazard = (inBetweenPathPoint - hazardPosition);
                const float distanceToHazard = std::max(directionFromHazard.size(), 0.0001f);
                if (distanceToHazard <= hazardRange)
                {
                    collidingHazards.push_back(hazardPosition);

                    // If so generate a new path point to go around it
                    inBetweenPathPoint = hazardPosition + ((directionFromHazard / distanceToHazard) * hazardRangeOffset);

                    // Check if the point is valid
                    WorldPosition inBetweenPathPosition(bot->GetMapId(), inBetweenPathPoint.getX(), inBetweenPathPoint.getY(), inBetweenPathPoint.getZ());
                    if (IsValidPosition(inBetweenPathPosition, previousPosition))
                    {
                        // Insert the new point to the path (before current point)
                        pathModified = true;
                        pointInserted = true;
                        movePath.insert(movePath.begin() + i, inBetweenPathPoint);
                        movedPoints.push_back(inBetweenPathPoint);
                        pointsInserted++;
                        continue;
                    }
                }
            }
        }

        if (pointInserted)
        {
            // Go back one step to validate the inserted point and move to next loop
            i--;
        }
        else
        {
            firstPoint = false;
            movePath[i] = pathPoint;
            previousPosition.x = pathPoint.getX();
            previousPosition.y = pathPoint.getY();
            previousPosition.z = pathPoint.getZ();
        }
    }

    // A moved point must lie on the navmesh and the leg into it must be a
    // real path: IsValidPosition above only proved the bot reaches it and
    // sees it from the leg start. Ask the navmesh for each moved leg; when
    // one has no path, drop the whole rewrite and keep the original route.
    if (pathModified && !movedPoints.empty() && !movePath.empty())
    {
        for (WorldPosition const& moved : movedPoints)
        {
            bool legOk = false;
            for (uint32 i = 1; i < movePath.size(); ++i)
            {
                if (!(movePath[i] == moved))
                    continue;
                std::vector<WorldPosition> leg = movePath[i - 1].GetPathTo(moved, bot);
                if (!leg.empty())
                {
                    WorldPosition const& legEnd = leg.back();
                    float const dx = legEnd.getX() - moved.getX();
                    float const dy = legEnd.getY() - moved.getY();
                    if (ai::HazardLegReaches(legEnd.GetMapId() == moved.GetMapId(),
                            dx * dx + dy * dy, legEnd.getZ() - moved.getZ()))
                    {
                        legOk = true;
                        break;
                    }
                }
            }
            if (!legOk)
            {
                movePath = originalPath;
                return false;
            }
        }
    }

    if (pathModified && !movePath.empty())
    {
        if (ai->HasStrategy("debug move", BotState::BOT_STATE_COMBAT))
        {
            for (auto& pathPoint : movePath)
            {
                bot->SummonCreature(1, pathPoint.getX(), pathPoint.getY(), pathPoint.getZ(), 0.0f, TEMPSPAWN_TIMED_DESPAWN, 5000.0f);
            }

            for (auto& hazards : collidingHazards)
            {
                bot->SummonCreature(15631, hazards.getX(), hazards.getY(), hazards.getZ(), 0.0f, TEMPSPAWN_TIMED_DESPAWN, 5000.0f);
            }
        }

        return true;
    }

    return false;
}

bool FleeAction::Execute(Event& event)
{
    return Flee(AI_VALUE(Unit*, "current target"));
}

bool FleeAction::isUseful()
{
    if (!MovementAction::isUseful())
        return false;
    if (ai->HasStrategy("hold position", BotState::BOT_STATE_COMBAT))
        return false;
    // AiPlayerbot.BossStandWholeRaid: a bot on its seat does not flee, the seat is the escape (the stand action keeps
    // it there, and the reach, the dodge and the tank post's seated read already treat it as seated). The lookup runs
    // only with the key on.
    return !(sPlayerbotAIConfig.bossStandWholeRaid && FleeYieldsToStand(true, FindBossStand(ai, bot).valid));
}

bool FleeFromAreaAction::isUseful()
{
    if (!MovementAction::isUseful())
        return false;
    // The step-out (avoid aoe) owns a hostile ground cloud over the bot: a
    // plain flee runs in one straight line and ignores the landing filter, so
    // it can carry the bot into the next cloud. Creature-cast clouds only, the
    // same sensor the step-out uses.
    std::vector<AoeHazardCircle> clouds;
    CollectDamagingDynObjHazards(ai, bot, clouds, true);
    for (AoeHazardCircle const& cloud : clouds)
    {
        if (InsideAoeHazard(cloud, bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ()))
            return false;
    }
    // A tank that holds its boss does not run off it: fleeing drops the
    // threat and drags the fight onto the casters. The step-out (avoid aoe)
    // is the tank's way out of a ground effect. Only this fallback row skips a
    // tank; the shared "flee" action (panic, outnumbered, critical health,
    // range control) keeps its own rules.
    Unit* target = AI_VALUE(Unit*, "current target");
    return !(PlayerbotAI::IsTank(bot) && target && target->GetVictim() == bot);
}

bool AvoidAoeAction::isUseful()
{
    if (!MovementAction::isUseful())
        return false;
    float radius = 0.0f;
    WorldPosition center;
    keepoutSource = ObjectGuid();
    keepoutRow = nullptr;
    // Cheap sensor first (dynobj scan the value already caches); the GO
    // and trigger scans run only when no aura already marks the bot.
    if (AvoidAuraWithDynamicObj(radius, center))
        return true;
    if (AvoidIncomingGroundCast(radius, center))
        return true;
    if (AvoidDamagingTrap(radius, center))
        return true;
    if (!AvoidTriggerNpc(radius, center))
        return false;
    // A keep-out step-out that just found no landing spot backs off briefly.
    if (!keepoutSource.IsEmpty() && WorldTimer::getMSTime() < keepoutNoLandingUntilMs)
        return false;
    return true;
}

bool AvoidAoeAction::Execute(Event& event)
{
    (void)event;
    float radius = 0.0f;
    WorldPosition center;
    keepoutSource = ObjectGuid();
    keepoutRow = nullptr;
    hazardKind = "";
    hazardSpellId = 0;
    if (!AvoidAuraWithDynamicObj(radius, center) &&
        !AvoidIncomingGroundCast(radius, center) &&
        !AvoidDamagingTrap(radius, center) &&
        !AvoidTriggerNpc(radius, center))
        return false;
    // A pet left on the boss keeps biting inside the spin: pull it out with
    // the bot when it stands inside the hazard. Packet only, no stance
    // change (the CC-discipline passive gate in CanPetAttack is untouched).
    RecallPetFromHazard(radius, center);
    // One pick per circle and bot (ai::HoldAoePick): a bot already walking out keeps its landing. A fresh pick on
    // every turn changed the heading under the bot and wrote a line each time.
    uint32 const holdNowMs = WorldTimer::getMSTime();
    float const toHeld = heldPick.set ?
        WorldPosition(bot).distance(WorldPosition(bot->GetMapId(), heldPick.lx, heldPick.ly, heldPick.lz)) : 0.0f;
    // On its way only while the spline is the one this pick started: another action's move (a follow, a chase, a
    // run order) must not pass for the step-out (wow's review of 240569a56).
    bool const onHeldMove = !bot->movespline->Finalized() && bot->movespline->GetId() == heldPick.splineId;
    AoeHoldVerdict const hold = HoldAoePick(heldPick, hazardSpellId, keepoutSource.GetRawValue(), center.getX(),
        center.getY(), holdNowMs, toHeld, onHeldMove);
    if (hold == AoeHoldVerdict::KeepGoing)
        return true;
    if (hold == AoeHoldVerdict::Reissue &&
        MoveTo(bot->GetMapId(), heldPick.lx, heldPick.ly, heldPick.lz, false, IsReaction(), false, true))
    {
        heldPick.splineId = bot->movespline->GetId();
        return true;
    }
    heldPick.set = false;
    landingYd = 0.0f;
    landingKind = "";
    bool const moved = StrafeToSafety(center, radius);
    if (!moved && !keepoutSource.IsEmpty() && keepoutRow)
        keepoutNoLandingUntilMs = CreatureAuraNoLandingUntilMs(*keepoutRow, WorldTimer::getMSTime());
    if (moved)
    {
        heldPick.set = true;
        heldPick.spellId = hazardSpellId;
        heldPick.cx = center.getX();
        heldPick.cy = center.getY();
        heldPick.lx = landingX;
        heldPick.ly = landingY;
        heldPick.lz = landingZ;
        heldPick.untilMs = holdNowMs + kAoeHoldMs;
        heldPick.source = keepoutSource.GetRawValue();
        heldPick.splineId = bot->movespline->GetId();
    }
    // One line a pick in a dungeon (DungeonRun counts them; the open world stays quiet). With the hold that is
    // one line per circle and bot, or one per kAoeHoldMs for a bot that cannot get out.
    bool const inDungeon = bot->FindMap() && bot->FindMap()->IsDungeon();
    if (moved && inDungeon)
    {
        SpellEntry const* const spell = hazardSpellId ? sServerFacade.LookupSpellInfo(hazardSpellId) : nullptr;
        sLog.outString("avoid aoe: %s left a %s %s %u (%.1f yd) -> moved %.1f yd (%s)", bot->GetName(), hazardKind,
            spell ? spell->SpellName[0] : "-", hazardSpellId, radius, landingYd, landingKind);
    }
    // No landing: said too (at most once per 5 s and bot), or a bot left standing in fire looks like no step-out.
    else if (!moved && inDungeon && (!noLandingLogMs || WorldTimer::getMSTimeDiff(noLandingLogMs, holdNowMs) >= 5000))
    {
        noLandingLogMs = holdNowMs ? holdNowMs : 1;
        SpellEntry const* const spell = hazardSpellId ? sServerFacade.LookupSpellInfo(hazardSpellId) : nullptr;
        sLog.outString("avoid aoe: %s stays in a %s %s %u (%.1f yd): no landing clear of fire and unpulled mobs",
            bot->GetName(), hazardKind, spell ? spell->SpellName[0] : "-", hazardSpellId, radius);
    }
    return moved;
}

bool AvoidAoeAction::AvoidIncomingGroundCast(float& outRadius, WorldPosition& outCenter)
{
    // A creature's ground cast (Flamestrike) whose circle covers the bot: step out while the cast bar runs, before
    // the first hit and the burn (AiPlayerbot.AvoidAoePredict; the bot's run tuning, RunTuningFor).
    if (!TortoiseBots::RunTuningFor(bot->GetObjectGuid().GetRawValue()).avoidAoePredict)
        return false;
    AoeHazardCircle circle;
    if (!FindIncomingGroundCast(ai, bot, circle))
        return false;
    outRadius = circle.radius;
    outCenter = WorldPosition(bot->GetMapId(), circle.x, circle.y, circle.z);
    hazardKind = "cast";
    hazardSpellId = circle.spellId;
    return true;
}

void AvoidAoeAction::RecallPetFromHazard(float radius, const WorldPosition& center)
{
    Pet* pet = bot->GetPet();
    if (!pet || !pet->IsInWorld() || !sServerFacade.IsAlive(pet))
        return;
    // Only when the pet itself stands inside the hazard: no packet spam
    // when it already waits outside with the bot.
    WorldPosition petPos(pet);
    if (petPos.distance(center) > radius)
        return;
    // COMMAND_FOLLOW, the same packet ChooseTargetActions sends when the
    // fight ends: the pet breaks off and trails the stepping-out bot.
    // No stance change, so an explicitly passive pet stays passive and the
    // autonomous stance pin re-sends the attack once the bot re-engages.
    ObjectGuid const& petGuid = pet->GetObjectGuid();
    ObjectGuid const targetGuid;
    uint8 const flag = ACT_COMMAND;
    uint32 const spellId = COMMAND_FOLLOW;
    uint32 const command = (uint32(flag) << 24) | spellId;
    WorldPacket data(CMSG_PET_ACTION);
    data << petGuid;
    data << command;
    data << targetGuid;
    bot->GetSession()->HandlePetAction(data);
}

bool AvoidAoeAction::AvoidAuraWithDynamicObj(float& outRadius, WorldPosition& outCenter)
{
    // Proactive: a hostile ground cloud (Poison Cloud, Blizzard, Rain of Fire,
    // Consecration) whose circle covers the bot starts the step as soon as the
    // cloud appears, before its first 1 s tick lands. The old "has area debuff"
    // gate only saw the cloud after the aura was already on the bot.
    // Creature-cast clouds only: a player's (or a pet's) ground effect is left
    // to the normal engines, so the open world and PvP stay unchanged.
    std::vector<AoeHazardCircle> clouds;
    CollectDamagingDynObjHazards(ai, bot, clouds, true);
    for (AoeHazardCircle const& circle : clouds)
    {
        if (!InsideAoeHazard(circle, bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ()))
            continue;
        outRadius = circle.radius;
        outCenter = WorldPosition(bot->GetMapId(), circle.x, circle.y, circle.z);
        hazardKind = "cloud";
        hazardSpellId = circle.spellId;
        return true;
    }
    return false;
}

bool AvoidAoeAction::AvoidDamagingTrap(float& outRadius, WorldPosition& outCenter)
{
    std::list<ObjectGuid> const& traps = AI_VALUE(std::list<ObjectGuid>, "nearest damaging traps");
    for (ObjectGuid const& guid : traps)
    {
        GameObject* go = ai->GetGameObject(guid);
        if (!go || !go->IsInWorld())
            continue;
        GameObjectInfo const* goInfo = go->GetGOInfo();
        if (!goInfo || goInfo->type != GAMEOBJECT_TYPE_TRAP)
            continue;
        // The trap spell's own circle when it is an AoE at the source, the
        // GO's activation radius (1.12 traps carry no diameter) otherwise.
        float radius = DamagingTrapHazardRadius(go);
        if (!IsAvoidableAoeRadius(radius))
            continue;
        AoeHazardCircle const circle{go->GetPositionX(), go->GetPositionY(), go->GetPositionZ(), radius};
        if (!InsideAoeHazard(circle, bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ()))
            continue;
        outRadius = radius;
        outCenter = WorldPosition(go->GetMapId(), go->GetPositionX(), go->GetPositionY(), go->GetPositionZ());
        hazardKind = "trap";
        return true;
    }
    return false;
}

bool AvoidAoeAction::AvoidTriggerNpc(float& outRadius, WorldPosition& outCenter)
{
    std::list<ObjectGuid> const& triggers = AI_VALUE(std::list<ObjectGuid>, "possible triggers");
    ObjectGuid const explicitTarget = AI_VALUE(ObjectGuid, "explicit attack target");
    for (ObjectGuid const& guid : triggers)
    {
        Unit* unit = ai->GetUnit(guid);
        if (!unit || !unit->IsInWorld() || !sServerFacade.IsAlive(unit))
            continue;
        // Listed permanent-aura creature (AiPlayerbot.AvoidCreatureAuras):
        // keep out to the row's keep-out radius, wider than the pulse, for
        // every role. The creature the player ordered this bot to attack is
        // left alone (the order wins).
        if (CreatureAuraKeepout const* row = PossibleTriggersValue::KeepoutFor(unit))
        {
            if (!CreatureAuraKeepoutApplies(true, row, true, true, guid == explicitTarget))
                continue;
            // A tank in combat may stand in the ring to hold its mobs.
            if (CreatureAuraCombatExempt(*row, PlayerbotAI::IsTank(bot), bot->IsInCombat()))
                continue;
            // Centre to centre, the same measure as the movement hazard.
            if (!InsideCreatureAuraKeepout(*row, WorldPosition(bot).distance(WorldPosition(unit))))
                continue;
            keepoutSource = guid;
            keepoutRow = row;
            hazardKind = "keep-out";
            outRadius = row->keepoutRadius;
            outCenter = WorldPosition(unit->GetMapId(), unit->GetPositionX(), unit->GetPositionY(), unit->GetPositionZ());
            return true;
        }
        // Selectable spinning bosses (Herod 8989) count; a selectable mob
        // with a permanent burning aura (Fire Shield II 184) does not — its
        // school-damage pulse keeps the invisible-emitter-only rule, or
        // melee would step out forever and never fight it.
        bool const selectable = !unit->HasFlag(UNIT_FIELD_FLAGS, UNIT_FLAG_NOT_SELECTABLE);
        Unit::AuraList const& periodic = unit->GetAurasByType(SPELL_AURA_PERIODIC_TRIGGER_SPELL);
        for (Unit::AuraList::const_iterator it = periodic.begin(); it != periodic.end(); ++it)
        {
            Aura* aura = *it;
            if (!aura)
                continue;
            SpellEntry const* spellProto = aura->GetSpellProto();
            if (!spellProto)
                continue;
            SpellEntry const* triggerProto = sServerFacade.LookupSpellInfo(
                spellProto->EffectTriggerSpell[aura->GetEffIndex()]);
            if (!triggerProto)
                continue;
            for (int i = 0; i < MAX_EFFECT_INDEX; ++i)
            {
                // School damage lists invisible emitters only; self-centred
                // weapon-damage spins (Herod's Whirlwind 8989 -> 15578) list
                // anyone. The radius gate and the range test below are
                // unchanged.
                // A periodic tick that lays a ground cloud (effect 27) at an
                // invisible emitter's feet marks the cloud's circle too.
                if (!TriggerSpellMarksSpinHazard((int)triggerProto->Effect[i],
                    (int)triggerProto->EffectImplicitTargetA[i], (int)triggerProto->EffectImplicitTargetB[i], selectable) &&
                    !TriggerSpellMarksGroundHazard((int)triggerProto->Effect[i],
                    triggerProto->IsPositiveEffect(SpellEffectIndex(i)), selectable))
                    continue;
                SpellRadiusEntry const* radiusEntry = sSpellRadiusStore.LookupEntry(triggerProto->EffectRadiusIndex[i]);
                float radius = radiusEntry ? radiusEntry->Radius : 0.0f;
                if (!IsAvoidableAoeRadius(radius))
                    continue;
                AoeHazardCircle const circle{unit->GetPositionX(), unit->GetPositionY(), unit->GetPositionZ(), radius};
                if (!InsideAoeHazard(circle, bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ()))
                    continue;
                outRadius = radius;
                outCenter = WorldPosition(unit->GetMapId(), unit->GetPositionX(), unit->GetPositionY(), unit->GetPositionZ());
                hazardKind = "pulse";
                hazardSpellId = triggerProto->Id;
                return true;
            }
        }
    }
    return false;
}

bool AvoidAoeAction::StrafeToSafety(const WorldPosition& hazardCenter, float radius)
{
    Unit* target = AI_VALUE(Unit*, "current target");
    // Ordered offsets (policy): strafes off the target first, straight
    // lines after; straight landings must stay in the combat band.
    float offsets[5] = {};
    int count = 0;
    bool const melee = ai->IsMelee(bot);
    bool tanking = false;
    if (target && target->GetVictim() == bot &&
        !target->HasAuraType(SPELL_AURA_MOD_ROOT) && !target->HasAuraType(SPELL_AURA_MOD_STUN))
        tanking = true;
    // A tank whose own target stands inside the circle must drag the boss out,
    // not only itself: a plain escape step drops the boss at melee reach, i.e.
    // still inside the old cloud with the melee around it. The drag step clears
    // the circle plus both reaches.
    AoeHazardCircle const hazardCircle{hazardCenter.getX(), hazardCenter.getY(), hazardCenter.getZ(), radius};
    // Only when the drag step can reach past the landing test's need: a cloud
    // wider than the drag cap would refuse every drag landing, so the tank
    // falls back to the bot-only escape instead of the cap step.
    bool const dragTargetOut = tanking && target &&
        TankDragFitsCap(radius, target->GetCombatReach(), bot->GetCombatReach()) &&
        InsideAoeHazard(hazardCircle, target->GetPositionX(), target->GetPositionY(), target->GetPositionZ());
    float const step = dragTargetOut
        ? TankDragStep(radius, target->GetCombatReach(), bot->GetCombatReach())
        : AoeEscapeStep(radius, sPlayerbotAIConfig.fleeDistance);
    if (!target)
    {
        // Donor shape: with no target a single away-from-hazard candidate.
        // The full anchored list would step into the zone (the ranged PI
        // slot heads away+PI = toward the center, and open-ground LOS/path
        // lets it through with no band check to reject it).
        offsets[0] = 0.0f;
        count = 1;
    }
    else if (melee)
        count = MeleeAoeCandidates(tanking, offsets);
    else
        count = RangedAoeCandidates(offsets);
    float const angleFromHazard = hazardCenter.GetAngleTo(WorldPosition(bot));
    // No target (opened on the bot, target died mid-tick): the single
    // candidate above heads straight away from the hazard — never toward it.
    float const angleToTarget = target ? bot->GetAngle(target) : angleFromHazard;
    const WorldPosition botPos(bot);
    LastMovement& lastMove = AI_VALUE(LastMovement&, "last movement");
    uint32 const nowMs = WorldTimer::getMSTime();
    lastMove.fleeFailures.Observe(target ? target->GetObjectGuid().GetRawValue() : 0,
        bot->GetMapId(), target ? sServerFacade.getDistance2d(bot, target) : 0.0f, nowMs, bot->movespline->GetId());
    // Unpulled-hostile guard (mirrors the FindStep aggro sense used by the
    // bomb/spread step-outs: FindStep itself lives in DungeonActions.cpp):
    // one cached "possible targets" read, no scan per candidate.
    std::list<ObjectGuid> const& possibleTargets = AI_VALUE(std::list<ObjectGuid>, "possible targets");
    // Creature aura keep-out: listed creatures other than the one stepped
    // away from (sludges stand in groups; in the Maraudon live test four
    // pulled at once). A landing clears their keep-out, or on the second
    // pass at least their pulse, so a step-out never lands in another one.
    struct OtherKeepout { WorldPosition centre; CreatureAuraKeepout const* row; };
    std::vector<OtherKeepout> otherKeepouts;
    if (sPlayerbotAIConfig.avoidCreatureAuras)
    {
        ObjectGuid const explicitTarget = AI_VALUE(ObjectGuid, "explicit attack target");
        for (ObjectGuid const& guid : AI_VALUE(std::list<ObjectGuid>, "possible triggers"))
        {
            if (guid == keepoutSource)
                continue;
            Unit* unit = ai->GetUnit(guid);
            CreatureAuraKeepout const* row = PossibleTriggersValue::KeepoutFor(unit);
            if (!CreatureAuraKeepoutApplies(true, row, true, true, guid == explicitTarget))
                continue;
            otherKeepouts.push_back({ WorldPosition(unit), row });
        }
    }
    // Damaging circles: every trap the value lists (the one being left
    // included, so a strafe never stays inside it) and every hostile ground
    // cloud. A landing in any of them is the next fire; a friendly caster's or
    // a positive dynamic object is not a hazard.
    std::vector<AoeHazardCircle> damagingHazards;
    CollectDamagingTrapHazards(ai, bot, damagingHazards);
    std::vector<AoeHazardCircle> dynObjHazards;
    CollectDamagingDynObjHazards(ai, bot, dynObjHazards);
    damagingHazards.insert(damagingHazards.end(), dynObjHazards.begin(), dynObjHazards.end());
    // The party side (AiPlayerbot.AvoidAoePartySide): the middle of the living party members within 40 yd, the
    // ground the group stands on and has cleared. None near: no rule.
    bool partySide = false;
    float partyX = 0.0f, partyY = 0.0f;
    if (TortoiseBots::RunTuningFor(bot->GetObjectGuid().GetRawValue()).avoidAoePartySide)
    {
        if (Group* const group = bot->GetGroup())
        {
            int n = 0;
            for (GroupReference* ref = group->GetFirstMember(); ref; ref = ref->next())
            {
                Player* const member = ref->getSource();
                if (!member || member == bot || !member->IsInWorld() || member->GetMapId() != bot->GetMapId() ||
                    !sServerFacade.IsAlive(member) || !sServerFacade.IsDistanceLessThan(sServerFacade.GetDistance2d(bot, member), 40.0f))
                    continue;
                partyX += member->GetPositionX();
                partyY += member->GetPositionY();
                ++n;
            }
            if (n)
            {
                partyX /= n;
                partyY /= n;
                partySide = true;
            }
        }
    }
    float const botToParty = partySide ? std::hypot(botPos.getX() - partyX, botPos.getY() - partyY) : 0.0f;
    // Candidate point for a heading: `stepYd` from the bot, on the ground.
    auto candidateAt = [&](int i, float stepYd)
    {
        bool const hazardAnchored = (i == count - 1) && count > 3;
        float const heading = hazardAnchored ? angleFromHazard : angleToTarget + offsets[i];
        WorldPosition cand = botPos + WorldPosition(0, stepYd * cos(heading), stepYd * sin(heading), 1.0f);
        cand.setZ(ai::InstanceReads::Height(cand, bot));
        return cand;
    };
    // An unpulled hostile within aggro range of a landing: the bot would bring it into the fight.
    auto nearUnpulledAt = [&](float x, float y)
    {
        for (ObjectGuid const& guid : possibleTargets)
        {
            Unit* unit = ai->GetUnit(guid);
            if (!unit || !sServerFacade.IsAlive(unit) || unit == bot)
                continue;
            if (unit->GetVictim())
                continue;
            // The idle keep-out creature being stepped away from is not an
            // unpulled hostile to avoid: every landing is within its aggro
            // range. Other unpulled hostiles still count.
            if (guid == keepoutSource)
                continue;
            if (sServerFacade.IsDistanceLessThan(sServerFacade.getDistance2d(unit, x, y), sPlayerbotAIConfig.aggroDistance))
                return true;
        }
        return false;
    };
    for (int pass = 0; pass < 3; ++pass)
    {
        // First pass keeps the failed-heading veto; the retries drop it. The
        // third pass steps past a fire wider than the flee-distance escape
        // step, which is what the veto and the circles refused before.
        bool const relaxed = (pass != 0);
        float const stepYd = pass == 2 ? kAoeFallbackStepYd : step;
        for (int i = 0; i < count; ++i)
        {
            // Last slot anchors away-from-hazard; the rest anchor the target.
            // Strict = the toward-target re-approach guard only (melee index
            // 2, ranged toward/away/hazard slots): strafes and tank-fallback
            // escapes never band-reject, so a tank can always leave a zone
            // wider than the cast band.
            bool strict = melee ? (i == 2)
                : (offsets[i] == 0.0f || offsets[i] > 3.14f || (i == count - 1 && count > 3));
            WorldPosition cand = candidateAt(i, stepYd);
            if (target && strict)
            {
                // Reach-relative (donor shape: raw target reach, not the
                // melee-range helper with its +1.33/min-5.0 padding) — on
                // large mobs/bosses the reach is 10-20 yd, and raw center
                // distance would fail every melee landing.
                float landing = sqrtf((cand.getX() - target->GetPositionX()) * (cand.getX() - target->GetPositionX()) +
                    (cand.getY() - target->GetPositionY()) * (cand.getY() - target->GetPositionY()));
                float const distFromReach = std::max(0.0f, landing - target->GetCombatReach());
                if (melee)
                {
                    if (!MeleeAoeLandingInRange(distFromReach, sPlayerbotAIConfig.tooCloseDistance))
                        continue;
                }
                else if (!RangedAoeLandingInRange(distFromReach, sPlayerbotAIConfig.tooCloseDistance, sPlayerbotAIConfig.spellDistance))
                    continue;
            }
            if (!relaxed)
            {
                float checkHeading = botPos.GetAngleTo(cand);
                if (!lastMove.fleeFailures.IsHeadingFree(checkHeading, nowMs))
                    continue;
                // Not for a tank dragging its target out: the pack and the next ground cast on the tank would come
                // to the healers and casters (wow's review of a2f02aac4).
                if (partySide && !dragTargetOut && !LandingKeepsToParty(botToParty, std::hypot(cand.getX() - partyX, cand.getY() - partyY)))
                    continue;
            }
            // The landing must leave the circle being stepped out of (the
            // same centre-to-centre test the sensor used), or the next tick
            // steps out again. A tank drag must take the boss's whole body
            // out too, not only the bot. Traps and dynobjs are also in
            // damagingHazards below; a spin hazard only lives here.
            if (dragTargetOut)
            {
                if (!TankLandingDragsTargetOut(cand.distance(hazardCenter), radius,
                        target->GetCombatReach(), bot->GetCombatReach()))
                    continue;
            }
            else if (cand.distance(hazardCenter) <= radius)
                continue;
            bool inOtherKeepout = false;
            for (OtherKeepout const& other : otherKeepouts)
            {
                if (cand.distance(other.centre) <= CreatureAuraLandingClearance(*other.row, relaxed))
                {
                    inOtherKeepout = true;
                    break;
                }
            }
            if (inOtherKeepout)
                continue;
            // Trap/dynobj circle: a landing inside one is no safer than the
            // hazard being left (Jeklik's bats drop one fire after another).
            if (LandingInsideHazard(damagingHazards, cand.getX(), cand.getY(), cand.getZ()))
                continue;
            WorldPosition out = cand;
            if (!bot->IsWithinLOS(out.getX(), out.getY(), out.getZ() + bot->GetCollisionHeight()))
                continue;
            if (!botPos.canPathTo(out, bot))
                continue;
            if (nearUnpulledAt(out.getX(), out.getY()))
                continue;
            if (!MoveTo(bot->GetMapId(), out.getX(), out.getY(), out.getZ(), false, IsReaction(), false, true))
                continue;
            lastMove.fleeFailures.BeginAttempt(target ? target->GetObjectGuid().GetRawValue() : 0,
                bot->GetMapId(), botPos.GetAngleTo(out),
                target ? sServerFacade.getDistance2d(bot, target) : 0.0f, nowMs, bot->movespline->GetId());
            landingYd = botPos.distance(out);
            landingX = out.getX();
            landingY = out.getY();
            landingZ = out.getZ();
            landingKind = dragTargetOut ? "tank drag, clear of unpulled mobs" :
                relaxed ? "clear of unpulled mobs, relaxed" : partySide ? "cleared ground by the party" :
                "clear of unpulled mobs";
            return true;
        }
    }
    // A lethal keep-out (Living Poison) with every landing refused: step
    // straight away from the creature rather than stand in the blast. Only
    // the module's own safe-point checks stay (line of sight and a path, then
    // MoveTo); the heading veto, the target band and the unpulled-hostile
    // guard are dropped, because they are what refused the landings and
    // staying put is worse.
    if (!keepoutSource.IsEmpty() && keepoutRow && !keepoutRow->tankExempt)
    {
        float px = 0.0f, py = 0.0f;
        CreatureAuraStepAwayPoint(hazardCenter.getX(), hazardCenter.getY(), botPos.getX(), botPos.getY(),
            keepoutRow->keepoutRadius, angleFromHazard, px, py);
        WorldPosition away(bot->GetMapId(), px, py, botPos.getZ() + 1.0f, 0.0f);
        away.setZ(ai::InstanceReads::Height(away, bot));
        if (bot->IsWithinLOS(away.getX(), away.getY(), away.getZ() + bot->GetCollisionHeight()) &&
            botPos.canPathTo(away, bot) &&
            MoveTo(bot->GetMapId(), away.getX(), away.getY(), away.getZ(), false, IsReaction(), false, true))
        {
            landingYd = botPos.distance(away);
            landingX = away.getX();
            landingY = away.getY();
            landingZ = away.getZ();
            landingKind = "keep-out step away";
            return true;
        }
    }
    // Every ordered landing stands in fire: widen the search before giving up.
    // Sixteen headings all round the bot at three step lengths, nearest first,
    // then the same pick as before with one rule changed - a landing must clear
    // every damaging circle, not only the one it leaves. No such point: stay
    // where the bot is and let the next tick's sensor try again; stepping into
    // the next fire is worse than standing in this one.
    {
        float headings[kAoeFallbackHeadings] = {};
        AoeFallbackHeadings(headings);
        std::vector<AoeLanding> landings;
        float const steps[3] = { step, kAoeFallbackStepYd, kAoeFallbackWideStepYd };
        for (float stepYd : steps)
        {
            for (int i = 0; i < kAoeFallbackHeadings; ++i)
            {
                WorldPosition cand = botPos +
                    WorldPosition(0, stepYd * cos(headings[i]), stepYd * sin(headings[i]), 1.0f);
                cand.setZ(ai::InstanceReads::Height(cand, bot));
                if (!bot->IsWithinLOS(cand.getX(), cand.getY(), cand.getZ() + bot->GetCollisionHeight()))
                    continue;
                if (!botPos.canPathTo(cand, bot))
                    continue;
                // The ring took any landing clear of fire, unpulled mobs or not (836 of 2311 step-outs in the
                // level-23 round): a step into a fresh pack costs more than the circle. Refused like above.
                if (nearUnpulledAt(cand.getX(), cand.getY()))
                    continue;
                landings.push_back(AoeLanding{ cand.getX(), cand.getY(), cand.getZ() });
            }
        }
        AoeHazardCircle const current{ hazardCenter.getX(), hazardCenter.getY(), hazardCenter.getZ(), radius };
        int const pick = ChooseClearAoeLanding(damagingHazards, current, landings.data(), (int)landings.size());
        if (pick >= 0)
        {
            AoeLanding const& out = landings[pick];
            if (MoveTo(bot->GetMapId(), out.x, out.y, out.z, false, IsReaction(), false, true))
            {
                lastMove.fleeFailures.BeginAttempt(target ? target->GetObjectGuid().GetRawValue() : 0,
                    bot->GetMapId(), botPos.GetAngleTo(WorldPosition(bot->GetMapId(), out.x, out.y, out.z)),
                    target ? sServerFacade.getDistance2d(bot, target) : 0.0f, nowMs, bot->movespline->GetId());
                landingYd = botPos.distance(WorldPosition(bot->GetMapId(), out.x, out.y, out.z));
                landingX = out.x;
                landingY = out.y;
                landingZ = out.z;
                landingKind = "fallback ring, clear of unpulled mobs";
                return true;
            }
        }
    }
    return false;
}

bool FleeWithPetAction::Execute(Event& event)
{
    Pet* pet = bot->GetPet();
    if (pet)
    {
        UnitAI* creatureAI = ((Creature*)pet)->AI();
        if (creatureAI)
        {
            pet->SetReactState(REACT_PASSIVE);
            pet->AttackStop();
        }
    }

    return Flee(AI_VALUE(Unit*, "current target"));
}

bool RunAwayAction::Execute(Event& event)
{
    return Flee(AI_VALUE(Unit*, "master target"));
}

bool RunAwayAction::isUseful()
{
    return MovementAction::isUseful() && !ai->HasStrategy("hold position", BotState::BOT_STATE_COMBAT);
}

bool MoveToLootAction::StuckOnApproach(ObjectGuid guid)
{
    time_t now = time(0);
    float x = bot->GetPositionX();
    float y = bot->GetPositionY();

    float dx = x - approachX;
    float dy = y - approachY;
    bool anchored = guid == approachGuid && dx * dx + dy * dy <= kLootApproachStuckRadius * kLootApproachStuckRadius;
    if (!anchored)
    {
        approachGuid = guid;
        approachX = x;
        approachY = y;
        approachSince = now;
        return false;
    }

    if (now - approachSince < kLootApproachStuckTimeout)
        return false;

    // Same spot for the whole window while still out of loot range: count it, start a new
    // window, and let the shared failure counter decide when to abandon the corpse.
    approachSince = now;
    return true;
}

bool MoveToLootAction::Execute(Event& event)
{
    LootObject loot = AI_VALUE(LootObject, "loot target");
    if (!loot.IsLootPossible(bot))
    {
        sLog.outDebug("[BOT LOOT] %s: MoveToLoot abort guid=%lu (IsLootPossible=false)",
            bot->GetName(), loot.guid.GetRawValue());
        if (ai->HasStrategy("debug loot", BotState::BOT_STATE_NON_COMBAT))
        {
            WorldObject* wo = loot.GetWorldObject(bot);

            if (!wo)
            {
                ai->TellPlayerNoFacing(GetMaster(), "Can not move to loot " + std::to_string(loot.guid) +  " because it no longer exists.");
            }
            else
            {
                ai->TellPlayerNoFacing(GetMaster(), "Can not move to loot " + ChatHelper::formatWorldobject(wo) + " because it is not possible to loot.");
            }
        }

        return false;
    }

    WorldObject *wo = loot.GetWorldObject(bot);

    if (ai->HasStrategy("debug move", BotState::BOT_STATE_NON_COMBAT) || ai->HasStrategy("debug loot", BotState::BOT_STATE_NON_COMBAT))
    {
        std::ostringstream out;
        out << "Moving to loot " << ChatHelper::formatWorldobject(wo);
        ai->TellPlayerNoFacing(GetMaster(), out);
    }

    bool los = sServerFacade.IsWithinLOSInMap(bot, wo);
    float dist = sServerFacade.getDistance2d(bot, wo);
    bool moved = los ? MoveNear(wo, sPlayerbotAIConfig.contactDistance) : MoveTo(WorldPosition(wo));

    // Bounded give-up: a corpse the bot cannot path to must not pin the loot
    // chain (and with it the next pull) indefinitely. Count failed approaches
    // per corpse -- a move that failed to launch and a move that launched but
    // made no progress (see StuckOnApproach); once one is abandoned, drop it
    // and clear the target so "loot" selects the next corpse. The memory lives
    // in the loot stack and ages out, so a corpse that becomes reachable later
    // is retried.
    if (!moved || StuckOnApproach(loot.guid))
    {
        LootObjectStack* lootStack = AI_VALUE(LootObjectStack*, "available loot");
        if (lootStack)
        {
            lootStack->NoteApproachFailure(loot.guid);
            if (lootStack->IsAbandoned(loot.guid))
            {
                sLog.outDebug("[BOT LOOT] %s: giving up on unreachable guid=%lu after repeated failed approaches",
                    bot->GetName(), loot.guid.GetRawValue());
                lootStack->Remove(loot.guid);
                context->GetValue<LootObject>("loot target")->Set(LootObject());
            }
        }
    }

    sLog.outDebug("[BOT LOOT] %s: MoveToLoot guid=%lu dist=%.1f los=%d via=%s result=%d",
        bot->GetName(), loot.guid.GetRawValue(), dist, los ? 1 : 0, los ? "MoveNear" : "MoveTo", moved ? 1 : 0);
    return moved;
}

bool MoveOutOfEnemyContactAction::Execute(Event& event)
{
    Unit* target = AI_VALUE(Unit*, "current target");
    if (!target)
        return false;

    return MoveTo(target, sPlayerbotAIConfig.contactDistance, "step_out");
}

bool MoveOutOfEnemyContactAction::isUseful()
{
    return MovementAction::isUseful() && AI_VALUE2(bool, "inside target", "current target");
}

bool SetFacingTargetAction::Execute(Event& event)
{
    Unit* target = AI_VALUE(Unit*, "current target");
    if (!target)
        return false;

    if (bot->IsTaxiFlying())
        return true;

    sServerFacade.SetFacingTo(bot, target);
    //SetDuration(sPlayerbotAIConfig.globalCoolDown);
    return true;
}

bool SetFacingTargetAction::isUseful()
{
    return !AI_VALUE2(bool, "facing", "current target");
}

bool SetFacingTargetAction::isPossible()
{
    if (sServerFacade.IsFrozen(bot) || bot->IsPolymorphed() ||
        (sServerFacade.UnitIsDead(bot) && !bot->HasFlag(PLAYER_FLAGS, PLAYER_FLAGS_GHOST)) ||
        bot->IsBeingTeleported() ||
        bot->HasAuraType(SPELL_AURA_MOD_CONFUSE) || sServerFacade.IsCharmed(bot) ||
        bot->HasAuraType(SPELL_AURA_MOD_STUN) || bot->IsTaxiFlying() ||
        bot->HasUnitState(UNIT_STAT_CAN_NOT_REACT_OR_LOST_CONTROL))
        return false;

    return true;
}

bool SetBehindTargetAction::Execute(Event& event)
{
    Unit* target = AI_VALUE(Unit*, "current target");
    if (!target)
        return false;

    float angle = GetFollowAngle() / 3 + target->getOrientation() + M_PI / 2.0f;

    float distance = bot->GetCombatReach(target, true, 0.0f) * 0.8f;
    float x = target->getPositionX() + cos(target->getOrientation()) * -1.0f * distance,
        y = target->getPositionY() + sin(target->getOrientation()) * -1.0f * distance,
        z = target->getPositionZ();
    bot->UpdateGroundPositionZ(x, y, z);

    // prevent going into terrain
    float ox, oy, oz;
    target->GetPosition(ox, oy, oz);
    target->GetMap()->GetLosHitPosition(ox, oy, oz + bot->GetCollisionHeight(), x, y, z, -0.5f);

    const bool isLos = target->IsWithinLOS(x, y, z + bot->GetCollisionHeight(), true);
    // Creature aura keep-out: never end behind a mob inside a listed
    // creature's ring (the hazard check only bends the path there).
    bool moved = !EndPointInCreatureAuraKeepout(x, y, z) && MoveTo(bot->GetMapId(), x, y, z);
    if (!moved && !isLos)
    {
        distance = sPlayerbotAIConfig.contactDistance;
        x = target->getPositionX() + cos(angle) * distance;
        y = target->getPositionY() + sin(angle) * distance;
        z = target->getPositionZ();
        bot->UpdateGroundPositionZ(x, y, z);
        moved = !EndPointInCreatureAuraKeepout(x, y, z) && MoveTo(bot->GetMapId(), x, y, z);
    }

    return moved;
}

bool SetBehindTargetAction::isUseful()
{
    if(!MovementAction::isUseful())
        return false;

    Unit* target = AI_VALUE(Unit*, "current target");
    if (!target)
        return false;

    // Mirror isPossible/Execute (donor): while the mob attacks the bot or is
    // moving, set-behind cannot act, so do not count the streak either.
    if ((target->GetVictim() && target->GetVictim()->getObjectGuid() == bot->getObjectGuid()) || target->IsMoving())
        return false;

    // Issue #911: position only once in melee reach (donor shape); closing in
    // is "reach melee"'s job, which this ACTION_HIGH row used to starve.
    const bool inMeleeReach = bot->CanReachWithMeleeAutoAttack(target);
    const bool alreadyBehind = bot->IsBehindTarget(target, false);
    if (!inMeleeReach || alreadyBehind)
        return false;

    // Bounded per-target streak: a blocked behind spot falls back to
    // attacking from the front instead of re-issuing the move forever.
    const uint32 nowMs = WorldTimer::getMSTime();
    SetBehindStreakPoll(streak, target->getObjectGuid().GetRawValue(), nowMs);
    return SetBehindUseful(inMeleeReach, alreadyBehind, SetBehindStreakExpired(streak, nowMs));
}

bool SetBehindTargetAction::isPossible()
{
    if(MovementAction::isPossible())
    {
        // Check if the target is targeting the bot
        Unit* target = AI_VALUE(Unit*, "current target");
        if (target)
        {
            // If the target is a player
            Player* playerTarget = dynamic_cast<Player*>(target);
            if(playerTarget)
            {
                return bot->getObjectGuid() != playerTarget->GetSelectionGuid();
            }
            // If the target is a NPC
            else
            {
                return !(target->GetVictim() && (target->GetVictim()->getObjectGuid() == bot->getObjectGuid()));
            }
        }
    }

    return false;
}

bool RearFlankAction::isUseful()
{
    if (!MovementAction::isUseful())
        return false;
    Unit* target = AI_VALUE(Unit*, "current target");
    if (!target || !target->IsCreature() || !sServerFacade.IsAlive(target))
        return false;
    // Front-arc-only (mirrors the trigger): the tail clause would re-fire
    // at set-behind's exact-rear destination and ping-pong every tick.
    // (1.12 HasInArc takes the target first, arc second.)
    return target->HasInArc(bot, 2.0f * (float)M_PI / 2.0f);
}

bool RearFlankAction::isPossible()
{
    if (!MovementAction::isPossible() || !ai->CanMove())
        return false;
    // Tank guard (mirrors SetBehindTargetAction::isPossible): an aggro flip
    // between trigger poll and Execute must not walk a tank off its mob.
    Unit* target = AI_VALUE(Unit*, "current target");
    return !target || !(target->GetVictim() && target->GetVictim()->getObjectGuid() == bot->getObjectGuid());
}

bool RearFlankAction::Execute(Event& event)
{
    (void)event;
    Unit* target = AI_VALUE(Unit*, "current target");
    if (!target || !sServerFacade.IsAlive(target))
        return false;
    // Donor shape: nearest of +-frand(90, 120)-degree polar offsets at
    // meleeRange x 0.5. The sidestep lands on a flank, never through the
    // frontal cone to the exact rear point.
    float facing = target->GetOrientation();
    float flankAngle = frand((float)M_PI / 2.0f, 2.0f * (float)M_PI / 3.0f);
    float baseDist = bot->GetCombatReach(target, true, 0.0f) * 0.5f;
    float leftX = target->getPositionX() + cosf(facing + flankAngle) * baseDist;
    float leftY = target->getPositionY() + sinf(facing + flankAngle) * baseDist;
    float rightX = target->getPositionX() + cosf(facing - flankAngle) * baseDist;
    float rightY = target->getPositionY() + sinf(facing - flankAngle) * baseDist;
    float dxl = leftX - bot->getPositionX(), dyl = leftY - bot->getPositionY();
    float dxr = rightX - bot->getPositionX(), dyr = rightY - bot->getPositionY();
    bool leftFirst = (dxl * dxl + dyl * dyl) < (dxr * dxr + dyr * dyr);
    // Resolve each flank to where the bot would really stand (ground height,
    // then pulled in by the line of sight from the mob) before the keep-out
    // check, so its 5 yd height filter judges the destination's floor, not
    // the mob's.
    float ox, oy, oz;
    target->GetPosition(ox, oy, oz);
    auto resolve = [&](float& x, float& y, float& z)
    {
        z = target->getPositionZ();
        bot->UpdateGroundPositionZ(x, y, z);
        target->GetMap()->GetLosHitPosition(ox, oy, oz + bot->GetCollisionHeight(), x, y, z, -0.5f);
    };
    float leftZ = 0.0f, rightZ = 0.0f;
    resolve(leftX, leftY, leftZ);
    resolve(rightX, rightY, rightZ);
    // Creature aura keep-out: a flank inside a listed creature's ring is
    // refused; take the other flank, or stay put when both are ringed.
    bool const leftRinged = EndPointInCreatureAuraKeepout(leftX, leftY, leftZ);
    bool const rightRinged = EndPointInCreatureAuraKeepout(rightX, rightY, rightZ);
    if (leftRinged && rightRinged)
        return false;
    if (leftRinged || rightRinged)
        leftFirst = !leftRinged;
    float const destX = leftFirst ? leftX : rightX;
    float const destY = leftFirst ? leftY : rightY;
    float const destZ = leftFirst ? leftZ : rightZ;
    if (!target->IsWithinLOS(destX, destY, destZ + bot->GetCollisionHeight(), true))
        return false;
    bool const moved = MoveTo(bot->GetMapId(), destX, destY, destZ);
    if (moved)
        TortoiseBots::MeleeFlankProbe::NoteRearFlank(bot); // melee flank probe (temporary)
    return moved;
}

bool TankFaceAwayAction::Execute(Event& event)
{
    (void)event;
    Unit* target = AI_VALUE(Unit*, "current target");
    if (!target || !sServerFacade.IsAlive(target))
        return false;
    Group* group = bot->GetGroup();
    if (!group)
        return false;
    // Average angle from the mob to the live party (donor
    // CombatFormationMoveAction::AverageGroupAngle, self excluded).
    float sumX = 0.0f, sumY = 0.0f;
    int count = 0;
    for (Player* member : LiveGroupMembers(group))
    {
        if (!member || member == bot || !sServerFacade.IsAlive(member))
            continue;
        if (member->GetMapId() != bot->GetMapId())
            continue;
        sumX += member->GetPositionX() - target->GetPositionX();
        sumY += member->GetPositionY() - target->GetPositionY();
        ++count;
    }
    if (!count)
        return false;
    float averageAngle = atan2(sumY, sumX);
    // Donor TankFaceAction destinations: averageAngle +- 3*PI/5 puts the
    // ranged clump behind the tank, outside the frontal cone, while staying
    // in melee. Nearest of the two wins. The 90-degree trigger window is
    // the anti-oscillation: after the sidestep the tank sits ~108 degrees
    // off, outside the fire window, so it holds instead of ping-ponging.
    const float dist = std::max(sServerFacade.getDistance2d(bot, target), 3.0f);
    const float sides[] = { averageAngle + 3.0f * M_PI / 5.0f, averageAngle - 3.0f * M_PI / 5.0f };
    float bestX = 0.0f, bestY = 0.0f, bestZ = 0.0f, bestDist = FLT_MAX;
    bool found = false;
    for (float side : sides)
    {
        float x = target->getPositionX() + cos(side) * dist;
        float y = target->getPositionY() + sin(side) * dist;
        float z = target->getPositionZ();
        bot->UpdateGroundPositionZ(x, y, z);
        float ox, oy, oz;
        target->GetPosition(ox, oy, oz);
        target->GetMap()->GetLosHitPosition(ox, oy, oz + bot->GetCollisionHeight(), x, y, z, -0.5f);
        if (!target->IsWithinLOS(x, y, z + bot->GetCollisionHeight(), true))
            continue;
        float d = sServerFacade.getDistance2d(bot, x, y);
        if (d < bestDist)
        {
            bestDist = d;
            bestX = x;
            bestY = y;
            bestZ = z;
            found = true;
        }
    }
    if (!found)
        return false;
    // A live boss anchor keeps the tank's sidestep on the boss's platform (Hakkar evades off it).
    if (!ClampMoveToBossAnchor(ai, bot, bestX, bestY, bestZ))
        return false;
    return MoveTo(bot->GetMapId(), bestX, bestY, bestZ);
}

bool MoveOutOfCollisionAction::Execute(Event& event)
{
    WorldPosition botPos(bot);
    float gx, gy, gz;
    gx = botPos.getX();
    gy = botPos.getY();
    gz = botPos.getZ();

    uint32 tries = 1;
    for (; tries < 10; ++tries)
    {
        WorldPosition randomPoint = botPos;
        if (randomPoint.GetReachableRandomPointOnGround(bot, ai->GetRange("follow")))
        {
            // Creature aura keep-out: try another point rather than unstack
            // into a listed creature's ring.
            if (EndPointInCreatureAuraKeepout(randomPoint.getX(), randomPoint.getY(), randomPoint.getZ()))
                continue;
            return MoveTo(bot->GetMapId(), randomPoint.getX(), randomPoint.getY(), randomPoint.getZ());
        }
    }

    // old style
    float angle = M_PI * 2000 / (float)urand(1, 1000);
    float distance = ai->GetRange("follow");
    float const oldX = bot->getPositionX() + cos(angle) * distance;
    float const oldY = bot->getPositionY() + sin(angle) * distance;
    if (EndPointInCreatureAuraKeepout(oldX, oldY, bot->getPositionZ()))
        return false;
    return MoveTo(bot->GetMapId(), oldX, oldY, bot->getPositionZ());
}

bool MoveOutOfCollisionAction::isUseful()
{
    if(!MovementAction::isUseful())
        return false;


    return AI_VALUE2(bool, "collision", "self target") && ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid> >("nearest friendly players")->Get().size() < 15 &&
        ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid> >("nearest non bot players")->Get().size() > 0;
}

bool MoveRandomAction::Execute(Event& event)
{
    //uint32 randnum = bot->GetGUIDLow();                            //Semi-random but fixed number for each bot.
    //uint32 cycle = floor(WorldTimer::getMSTime() / (1000*60));     //Semi-random number adds 1 each minute.

    //randnum = ((randnum + cycle) % 1000) + 1;

    uint32 randnum = urand(1, 2000);

    float angle = M_PI  * (float)randnum / 1000; //urand(1, 1000);
    float distance = urand(20,200);

    return MoveTo(bot->GetMapId(), bot->getPositionX() + cos(angle) * distance, bot->getPositionY() + sin(angle) * distance, bot->getPositionZ());
}

bool MoveRandomAction::isUseful()
{
    return !ai->HasRealPlayerMaster() && ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid> >("nearest friendly players")->Get().size() > urand(25, 100);
}

bool IdleWanderAction::Execute(Event& event)
{
    // One short drift to a near reachable point (donor mod-playerbots
    // MoveRandomNear, same shape): 8 sampled candidates, height + static
    // line-of-sight vetted inside GetReachableRandomPointOnGround, and the
    // ordinary core path runs the winner. A bad roll returns false and the
    // next often tick tries again - never a blind walk.
    WorldPosition botPos(bot);
    WorldPosition wanderTo = botPos;
    if (!wanderTo.GetReachableRandomPointOnGround(bot, ai::IDLE_WANDER_RANGE_YD))
        return false;
    // The helper may return a point underfoot when every sample fails open;
    // standing still is not a wander.
    if (wanderTo.sqDistance2d(botPos) < 5.0f * 5.0f)
        return false;
    return MoveTo(bot->GetMapId(), wanderTo.getX(), wanderTo.getY(), wanderTo.getZ());
}

bool IdleWanderAction::isUseful()
{
    if (!MovementAction::isUseful())
        return false;
    // No grind-target clause: a held-but-unattackable pick must not veto the
    // only motion that can break the standstill (see IdleWanderAllowed). The
    // attack row (5.0) outranks this drift (0.6), so a usable prey still wins.
    if (!ai::IdleWanderAllowed(sRandomBotFacade.IsFreeBot(bot) && !ai->HasRealPlayerMaster(),
        AI_VALUE(bool, "travel target active"), sServerFacade.IsInCombat(bot),
        bot->InBattleGround(), WorldPosition(bot).isOverworld(),
        AI_VALUE(bool, "can move around")))
        return false;
    // A bot already walking to its held prey is not standing still: never
    // turn that approach into a drift.
    if (bot->IsMoving() && AI_VALUE(Unit*, "grind target"))
        return false;
    return true;
}

bool MoveToAction::Execute(Event& event)
{
    std::list<GuidPosition> guidList = AI_VALUE_SAFE(std::list<GuidPosition>, getQualifier());

    if (guidList.empty())
        return false;

    GuidPosition guid = guidList.front();

    return MoveTo(guid.GetMapId(), guid.getX(), guid.getY(), guid.getZ());
}

// A jump's sight and path checks, counted for the slow turn line.
static bool JumpSightHit(Unit* jumper, float x, float y, float z, float& hitX, float& hitY, float& hitZ)
{
    ai::slowturn::TurnNote& note = ai::slowturn::Current();
    ai::slowturn::PartTimer const timer(note.jumpSights, note.jumpSightUs);
    return jumper->GetMap()->GetLosHitPosition(x, y, z, hitX, hitY, hitZ, -0.5f);
}

static std::vector<WorldPosition> JumpPath(WorldPosition const& from, WorldPosition const& to, Unit* jumper, bool forceNormalPath)
{
    ai::slowturn::TurnNote& note = ai::slowturn::Current();
    ai::slowturn::PartTimer const timer(note.jumpPaths, note.jumpPathUs);
    return to.GetPathStepFrom(from, jumper, forceNormalPath);
}

bool JumpAction::isUseful()
{
    return bot->IsInWorld() && ai->HasPlayerNearby() && !ai->IsJumping();
}

bool JumpAction::Execute(ai::Event &event)
{
    // Audit fix 125: no automatic jumps inside dungeons/raids (strategies);
    // an explicit player `jump` command (event has an owner) still works.
    if (!ai::JumpAllowedOnMap(bot->FindMap() && bot->GetMap()->IsDungeon(), event.GetOwner() != nullptr))
        return false;

    // don't jump while casting without real player command
    if (!event.GetOwner() && bot->IsNonMeleeSpellCasted(false, false, true))
        return false;

    std::string param = event.GetParam();
    std::string qualify = getQualifier();
    std::string options = !param.empty() ? param : !qualify.empty() ? qualify : "";
    bool jumpInPlace = false;
    bool jumpBackward = false;
    bool showLanding = false;
    bool toPosition = false;

    // only show landing
    if (options.find("show") != std::string::npos && options.size() > 5)
    {
        options = options.substr(5);
        showLanding = true;
    }
    // to position
    if (options.find("position") != std::string::npos && options.size() > 9)
    {
        options = options.substr(9);
        toPosition = true;
    }
    ai::slowturn::JumpTimer const slowJump(ai::slowturn::JumpKind(options, toPosition)); // the slow turn line's split
    // a hop of a bot that waits (IdleHopDrive in TravelJump.cpp): on the spot
    bool const idleHop = options == "hop";
    // handle options
    if (options.empty() || options == "i" || options == "inplace" || idleHop)
    {
        jumpInPlace = true;
    }
    if (options == "r" || options == "random")
    {
        jumpInPlace = frand(0.0f, 1.0f) < sPlayerbotAIConfig.jumpInPlaceChance;
        jumpBackward = frand(0.0f, 1.0f) < sPlayerbotAIConfig.jumpBackwardChance;
        if (sServerFacade.isMoving(bot) || bot->IsMounted())
        {
            jumpInPlace = false;
        }
        if (jumpInPlace)
            jumpBackward = false;
    }
    if (options == "b" || options == "back")
    {
        jumpBackward = true;
        jumpInPlace = false;
    }
    // R7 travel jump: forward at full run speed, along the travel path (TravelJump.cpp)
    bool const travelJump = options == "travel";
    if (options == "f" || options == "forward" || travelJump)
    {
        jumpInPlace = false;
        jumpBackward = false;
    }
    if (ai->HasStrategy("stay", ai->GetState()))
    {
        if (!jumpInPlace && !showLanding)
            return false;
    }

    // find jump position
    if (options == "tome" || options == "follow" || options == "chase" || toPosition)
    {
        if (options == "follow" && !(ai->HasStrategy("follow", BotState::BOT_STATE_NON_COMBAT) || ai->HasStrategy("wander", BotState::BOT_STATE_NON_COMBAT)))
            return false;

        WorldPosition const src = WorldPosition(bot);
        WorldPosition dest = WorldPosition();
        WorldPosition jumpPoint = WorldPosition();
        WorldPosition possibleLanding = WorldPosition();
        float requiredSpeed = 0.f;
        float distanceTo = 30.f;
        float distanceFrom = 30.f;

        if (options == "tome")
        {
            if (!event.GetOwner())
                return false;

            dest = WorldPosition(event.GetOwner());
        }

        if (options == "follow")
        {
            if (!ai->HasRealPlayerMaster())
                return false;

            Unit* followTarget = AI_VALUE(Unit*, "follow target");
            if (!followTarget || !ai->IsSafe(followTarget))
                return false;

            if (bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == FOLLOW_MOTION_TYPE &&
            (sServerFacade.GetChaseTarget(bot) != followTarget ||
            /*bot->InBattleGround() ||*/
            bot->GetTransport()))
                return false;

            // do not try if very close
            Formation* formation = AI_VALUE(Formation*, "formation");
            if (formation)
            {
                WorldLocation loc = formation->GetLocation();
                if (!Formation::IsNullLocation(loc) && loc.mapId != -1)
                {
                    if (sServerFacade.getDistance2d(bot, loc.x, loc.y) < ai->GetRange("follow") && fabs(src.getZ() - loc.z) < ai->GetRange("follow"))
                        return false;
                }
            }

            dest = WorldPosition(followTarget);
            distanceTo = 30.f;
            distanceFrom = 40.f;
        }

        if (options == "chase")
        {
            Unit* chaseTarget = AI_VALUE(Unit*, "current target");
            if (!chaseTarget || !ai->IsSafe(chaseTarget))
                return false;

            if (bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == CHASE_MOTION_TYPE &&
            (sServerFacade.GetChaseTarget(bot) != chaseTarget ||
            /*bot->InBattleGround() ||*/
            bot->GetTransport()))
                return false;

            dest = WorldPosition(chaseTarget);
            distanceTo = 30.f;
            distanceFrom = sPlayerbotAIConfig.sightDistance;
        }

        if (toPosition)
        {
            ai::PositionMap& posMap = context->GetValue<ai::PositionMap&>("position")->Get();
            ai::PositionEntry pos = context->GetValue<ai::PositionMap&>("position")->Get()[options];
            if (!pos.isSet())
                return false;

            dest = WorldPosition(pos.Get());
            distanceTo = 50.0f;
            distanceFrom = 50.0f;
        }

        // AiPlayerbot.JumpSearchSpots (JumpSearchPolicy.h): the walk first, then fewer spots. A player's `tome` keeps
        // the old search and is not in the "jump searches" line; nor is a target the search gives up on at once.
        namespace JS = ai::JumpSearchPolicy;
        bool const byCommand = options == "tome";
        uint32 const searchSpots = JS::Spots().load(std::memory_order_relaxed);
        bool const inReach = src && dest && src.GetMapId() == dest.GetMapId() && src.fDist(dest) <= sPlayerbotAIConfig.sightDistance;
        JS::Search search{ JS::LimitsFor(searchSpots, byCommand) };
        uint64 const searchStartUs = ai::slowturn::NowUs();
        uint64 searchUs = 0;
        auto const searchEnded = [&](JS::End end)
        {
            if (inReach && !byCommand)
                JS::Note(JS::Counters(), end, search, searchUs);
        };

        if (inReach && JS::Limited(searchSpots, byCommand))
        {
            // the same walk IsJumpFasterThanWalking asks for once a spot is found
            std::vector<WorldPosition> const walk = JumpPath(src, dest, bot, true);
            if (JS::ShortWalk(!walk.empty(), src.GetPathLength(walk)))
            {
                searchUs = ai::slowturn::NowUs() - searchStartUs;
                searchEnded(JS::End::ShortWalk);
                return false;
            }
        }

        // try nearby random points
        if (!jumpPoint && ai->AllowActivity())
            jumpPoint = GetPossibleJumpStartForInRange(src, dest, possibleLanding, bot, requiredSpeed, distanceTo, distanceFrom, search);
        // try with pathfinder
        if (!jumpPoint)
            jumpPoint = GetPossibleJumpStartFor(src, dest, possibleLanding, bot, requiredSpeed, distanceTo, distanceFrom, search);
        searchUs = ai::slowturn::NowUs() - searchStartUs;
        if (jumpPoint && requiredSpeed > 0.f)
        {
            // check if jumping is much faster
            if (options == "follow" || options == "chase" || toPosition)
            {
                bool const faster = IsJumpFasterThanWalking(src, dest, possibleLanding, bot);
                searchUs = ai::slowturn::NowUs() - searchStartUs;
                if (!faster)
                {
                    searchEnded(JS::End::WalkingFaster);
                    return false;
                }
            }
            sLog.outDebug("%s: GetPossibleJumpStartFor success! Jump speed: %f", bot->GetName(), requiredSpeed);

            // move to jump point
            if (src != jumpPoint && src.distance(jumpPoint) > sPlayerbotAIConfig.contactDistance)
            {
                if (ai->HasStrategy("debug", BotState::BOT_STATE_NON_COMBAT))
                {
                    std::string text = "Moving to jumping position!";
                    bot->Say(text, (bot->GetTeam() == ALLIANCE ? LANG_COMMON : LANG_ORCISH));
                }

                if (showLanding)
                {
                    Creature* wpCreature = bot->SummonCreature(2334, jumpPoint.getX(), jumpPoint.getY(), jumpPoint.getZ() - 1, bot->getOrientation(), TEMPSPAWN_TIMED_DESPAWN, 3000);
                    if (wpCreature)
                        PlayerbotAI::AddAura(wpCreature, 246);

                    float pointAngle = src.GetAngleTo(jumpPoint);
                    sServerFacade.SetFacingTo(bot, pointAngle, true);
                    bot->HandleEmoteCommand(EMOTE_ONESHOT_POINT);
                    SetDuration(sPlayerbotAIConfig.reactDelay);
                    return true;
                }

                bool const walks = MoveTo(jumpPoint.GetMapId(), jumpPoint.getX(), jumpPoint.getY(), jumpPoint.getZ());
                searchEnded(walks ? JS::End::Went : JS::End::MoveRefused);
                return walks;
            }
            else // jump from current position
            {
                if (ai->HasStrategy("debug", BotState::BOT_STATE_NON_COMBAT))
                {
                    std::string text = "Jumping to you!";
                    bot->Say(text, (bot->GetTeam() == ALLIANCE ? LANG_COMMON : LANG_ORCISH));
                }

                if (showLanding)
                {
                    Creature* wpCreature = bot->SummonCreature(2334, possibleLanding.getX(), possibleLanding.getY(), possibleLanding.getZ() - 1, bot->getOrientation(), TEMPSPAWN_TIMED_DESPAWN, 3000);
                    if (wpCreature)
                        PlayerbotAI::AddAura(wpCreature, 246);

                    float pointAngle = src.GetAngleTo(possibleLanding);
                    sServerFacade.SetFacingTo(bot, pointAngle, true);
                    bot->HandleEmoteCommand(EMOTE_ONESHOT_POINT);
                    SetDuration(sPlayerbotAIConfig.reactDelay);
                    return true;
                }

                float pointAngle = jumpPoint.GetAngleTo(possibleLanding ? possibleLanding : dest);
                sServerFacade.SetFacingTo(bot, pointAngle, true);
                bool success = JumpTowards(jumpPoint, possibleLanding ? possibleLanding : dest, bot, requiredSpeed, possibleLanding);

                searchEnded(success ? JS::End::Went : JS::End::MoveRefused);
                return success;
            }
        }
        searchEnded(JS::End::NoSpot);
        return false;
    }

    float angle = bot->getOrientation();
    if (jumpBackward)
        angle += M_PI_F;

    float jumpSpeed;
    if (jumpInPlace)
        jumpSpeed = 0.f;
    else
    {
        jumpSpeed = jumpBackward ? bot->GetSpeed(MOVE_WALK) : bot->GetSpeedRate(MOVE_RUN) * sPlayerbotAIConfig.jumpHSpeed;

        if (options == "r" || options == "random")
        {
            // slow jump
            if (urand(0, 1))
                jumpSpeed = bot->GetSpeed(MOVE_WALK);
        }
    }

    float timeToLand, distToLand, maxHeight;
    bool goodLanding = true;
    std::vector<WorldPosition> path;
    WorldPosition jumpLanding = JumpAction::CalculateJumpParameters(WorldPosition(bot), bot, angle, sPlayerbotAIConfig.jumpVSpeed, jumpSpeed, timeToLand, distToLand, maxHeight, goodLanding, path);
    if (jumpLanding)
    {
        // not jump randomly in the water
        if ((options == "r" || options == "random" || travelJump) && !event.GetOwner() && (jumpLanding.isInWater() || jumpLanding.isUnderWater()))
        {
            sLog.outDetail("%s: Jump random fail: landing in water!", bot->GetName());
            return false;
        }
        // a travel jump never falls off a ledge mid-route, a hop needs room above for its turn
        if ((travelJump || idleHop) && !goodLanding)
            return false;

        // only show landing
        if (showLanding || ai->HasStrategy("debug move", BotState::BOT_STATE_NON_COMBAT))
        {
            Creature* wpCreature = bot->SummonCreature(2334, jumpLanding.getX(), jumpLanding.getY(), jumpLanding.getZ() - 1, bot->getOrientation(), TEMPSPAWN_TIMED_DESPAWN, 3000);
            if (wpCreature)
                PlayerbotAI::AddAura(wpCreature, 246);
            if (showLanding)
            {
                WorldPosition botPos = WorldPosition(bot);
                float pointAngle = botPos.GetAngleTo(jumpLanding);
                sServerFacade.SetFacingTo(bot, pointAngle, true);
                bot->HandleEmoteCommand(EMOTE_ONESHOT_POINT);
                SetDuration(sPlayerbotAIConfig.reactDelay);
                return true;
            }
        }

        // set highest jump point to relocate
        WorldPosition highestPoint = jumpLanding;
        for (auto& point : path)
        {
            if (point.getZ() > highestPoint.getZ())
                highestPoint = point;
        }

        // R7: with TravelJump on, a bot jumps out of combat only while it travels.
        if (!travelJump && !idleHop && !event.GetOwner() && !showLanding && !bot->IsInCombat() && !sServerFacade.isMoving(bot))
            TravelJumpNoteStillJump(ai->GetState() == BotState::BOT_STATE_COMBAT);

        return DoJump(jumpLanding, highestPoint, angle, sPlayerbotAIConfig.jumpVSpeed, jumpSpeed, timeToLand, distToLand, maxHeight, goodLanding, jumpInPlace, jumpBackward, showLanding, !event.GetOwner());
    }
    return false;
}

WorldPosition JumpAction::CalculateJumpParameters(const WorldPosition& src, Unit* jumper, float angle, float vSpeed, float hSpeed, float &timeToLand, float &distanceToLand, float &maxHeight, bool &goodLanding, std::vector<WorldPosition>& path, float maxJumpHeight)
{
    static uint16_t profSlot = 0;
    turnprof::SectionScope profSection(profSlot, "jump arc search");
    if (!jumper)
        return WorldPosition();

    // static data
    float const m_gravity = 19.2911f;
    float const timeForMaxHeight = vSpeed / m_gravity;
    float velocity = sqrt(vSpeed * vSpeed + hSpeed * hSpeed);
    double jumpVerticalAngle = 48.f * M_PI / 180; // approximate
    maxHeight = vSpeed * timeForMaxHeight - m_gravity * timeForMaxHeight * timeForMaxHeight / 2;

    // jump in place
    if (hSpeed == 0.f)
    {
        timeToLand = timeForMaxHeight * 2;
        distanceToLand = 0.f;

        // calculate collision up
        float ox, oy, oz;
        ox = src.getX();
        oy = src.getY();
        oz = src.getZ() + 0.5f;
        float fx = ox;
        float fy = oy;
        float fz = oz + maxHeight + jumper->GetCollisionHeight();
        if (JumpSightHit(jumper, ox, oy, oz, fx, fy, fz))
        {
            // hit object above
            goodLanding = false;
            timeToLand = JumpAction::CalculateJumpTime(fz - oz, vSpeed, true);
            maxHeight = fz;
            return WorldPosition(src.GetMapId(), fx, fy, fz - CONTACT_DISTANCE - jumper->GetCollisionHeight());
        }
        else
        {
            // can jump full height and back
            goodLanding = true;
            maxHeight = fz;
            return src;
        }
    }

    float vsin = sin(angle);
    float vcos = cos(angle);

    // calculate approximate distance on ideal surface
    float rough_distance = 2 * timeForMaxHeight * hSpeed;

    // calculate collision
    float const path_part = rough_distance / 10.0f;
    float check_dist = path_part;
    float ox, oy, oz;
    ox = src.getX();
    oy = src.getY();
    oz = src.getZ() + 0.5f;
    bool foundCollision = false;
    for (auto i = 1; i <= 30; i++)
    {
        // not found - calculate very far
        if (i >= 25 && check_dist > (rough_distance + path_part))
        {
            sLog.outDetail("%s: Jump checks too many, possible no collision!", jumper->GetName());
            check_dist += rough_distance;
        }

        float fx = src.getX() + check_dist * vcos;
        float fy = src.getY() + check_dist * vsin;
        float fz = src.getZ() + 0.5f + float((check_dist * tan(jumpVerticalAngle)) - (m_gravity * check_dist * check_dist)/(2 * velocity * velocity * cos(jumpVerticalAngle) * cos(jumpVerticalAngle)));

        // add collision height while ascending
        bool ascending = fz > src.getZ() && check_dist < (rough_distance / 2);
        if (ascending)
            fz += jumper->GetCollisionHeight();

        // add some collision distances
        fx += jumper->GetObjectBoundingRadius() * vcos;
        fy += jumper->GetObjectBoundingRadius() * vsin;

        foundCollision = JumpSightHit(jumper, ox, oy, oz, fx, fy, fz);

        if (!foundCollision)
        {
            // check distanct collision
            if (ascending)
                fz += jumper->GetCollisionHeight();

            fx += jumper->GetObjectBoundingRadius() * vcos;
            fy += jumper->GetObjectBoundingRadius() * vsin;

            foundCollision = JumpSightHit(jumper, ox, oy, oz + 0.5f, fx, fy, fz);

            if (!foundCollision)
            {
                fx -= jumper->GetObjectBoundingRadius() * vcos;
                fy -= jumper->GetObjectBoundingRadius() * vsin;
                if (ascending)
                    fz -= jumper->GetCollisionHeight();
            }
        }

        path.push_back(WorldPosition(src.GetMapId(), fx, fy, fz));

        // vmaps collision not found - check maps (terrain or water)
        if (!foundCollision && !ascending)
        {
            // check ground below current previous point
            float prevGroundZ = oz;
            float nextGroundZ = fz;
            jumper->UpdateAllowedPositionZ(ox, oy, prevGroundZ);
            jumper->UpdateAllowedPositionZ(fx, fy, nextGroundZ);
            // calculated point is lower than terrain - land on terrain
            if (fz < nextGroundZ && oz > prevGroundZ)
            {
                foundCollision = true;
                fx = ox;
                fy = oy;
                fz = prevGroundZ;
            }
        }

        if (maxJumpHeight > 0.f && fabs(src.getZ() - fz) > maxJumpHeight)
            return WorldPosition();

        // vmaps collision found
        if (foundCollision)
        {
            // hit something while ascending
            if (ascending)
            {
                goodLanding = false;
                // reduce landing height by collision height
                float fz_mod = fz - CONTACT_DISTANCE - jumper->GetCollisionHeight();
                JumpSightHit(jumper, fx, fy, fz, fx, fy, fz_mod);
                fz = fz_mod;
                //fz = fz - CONTACT_DISTANCE - jumper->GetCollisionHeight();
            }

            WorldPosition destination = WorldPosition(src.GetMapId(), fx, fy ,fz);
            if (!IsJumpSafe(src, destination, jumper))
                return WorldPosition();

            distanceToLand = sqrtf(src.sqDistance2d(destination));
            timeToLand = CalculateJumpTime(fz - (src.getZ() + 0.5f), vSpeed, ascending);

            // some error in time calculations - cancel the jump
            if (timeToLand == 0.f)
                return WorldPosition();

            // maybe hit a wall while descending
            if (goodLanding)
            {
                float groundZ = destination.getZ() + 0.5f;
                if (!destination.isInWater())
                    jumper->UpdateAllowedPositionZ(destination.getX(), destination.getY(), groundZ);
                // set to fall after land if not at the ground
                if (groundZ < destination.getZ() && fabs(oz - destination.getZ()) > 5.0f)
                {
                    goodLanding = false;
                }
            }

            maxHeight = fz;
            return destination;
        }

        ox = fx;
        oy = fy;
        oz = fz/* + 0.5f*/;

        check_dist += path_part;
    }

    sLog.outDetail("%s: Jump collision fail to calculate!", jumper->GetName());
    timeToLand = 0.f;
    distanceToLand = 0.f;
    return WorldPosition();
}

float JumpAction::CalculateJumpTime(float srcZ, float destZ, float vSpeed, float hSpeed, float distance)
{
    double jumpVerticalAngle = 48.6717 * M_PI / 180;
    float m_gravity = 19.2911f;
    float timeForMaxHeight = vSpeed / m_gravity;
    float rough_distance = 2 * timeForMaxHeight * hSpeed;
    bool ascending = destZ > srcZ && distance < (rough_distance / 2);
    float jumpTime = 0.f;
    float sqroot = vSpeed * vSpeed - (m_gravity * 2 * (destZ - srcZ));
    // some collision error allowing jump above max height
    if (sqroot < 0.f)
    {
        sLog.outDetail("Jump above max height! srcZ: %f, destZ: %f, distance: %f", srcZ, destZ, distance);
        return 0.f;
    }

    if (ascending)
    {
        jumpTime = (vSpeed - sqrtf(sqroot)) / m_gravity;
    }
    else
        jumpTime = (vSpeed + sqrtf(sqroot)) / m_gravity;

    return jumpTime;
}

float JumpAction::CalculateJumpTime(float z_diff, float vSpeed, bool ascending)
{
    float m_gravity = 19.2911f;
    float jumpTime = 0.f;
    float sqroot = vSpeed * vSpeed - (m_gravity * 2 * (z_diff));
    // some collision error allowing jump above max height
    if (sqroot < 0.f)
    {
        sLog.outDetail("Jump above max height!");
        return 0.f;
    }

    if (ascending)
    {
        jumpTime = (vSpeed - sqrtf(sqroot)) / m_gravity;
    }
    else
        jumpTime = (vSpeed + sqrtf(sqroot)) / m_gravity;

    return jumpTime;
}

bool JumpAction::IsJumpSafe(const WorldPosition &src, const WorldPosition &dest, Unit* jumper)
{
    return CanLand(dest, jumper) && IsNotMagmaSlime(dest, jumper);
}

bool JumpAction::CanWalkTo(const WorldPosition &src, const WorldPosition &dest, Unit* jumper, float maxDistance)
{
    if (!src || !dest)
        return false;

    if (src.GetMapId() != dest.GetMapId())
        return false;

    if (src.fDist(dest) > sPlayerbotAIConfig.sightDistance)
        return false;

    std::vector<WorldPosition> path = JumpPath(src, dest, jumper, true);
    if (path.empty())
    {
        sLog.outDetail("%s: Jump CanWalkTo Fail! No Path!", jumper->GetName());
        return false;
    }

    float pathLength = src.GetPathLength(path);
    // todo add config
    if (pathLength > maxDistance)
    {
        sLog.outDetail("%s: Jump CanWalkTo Fail! Path is too big! Max Distance: %f, Path Distance %f", jumper->GetName(), maxDistance, pathLength);
        return false;
    }

    return true;
}

bool JumpAction::IsJumpFasterThanWalking(const WorldPosition& src, const WorldPosition& dest, const WorldPosition& jumpLanding, Unit* jumper, float maxDistance)
{
    if (!src || !dest || !jumpLanding)
        return false;

    if (src.GetMapId() != dest.GetMapId() || src.GetMapId() != jumpLanding.GetMapId())
        return false;

    // landing too far from destination
    if (dest.fDist(jumpLanding) > maxDistance)
        return false;

    std::vector<WorldPosition> pathWalk = JumpPath(src, dest, jumper, true);
    std::vector<WorldPosition> pathJump = JumpPath(jumpLanding, dest, jumper, true);
    if (pathJump.empty())
        return false;
    if (pathWalk.empty())
        return true;

    float pathLengthWalk = src.GetPathLength(pathWalk);
    float pathLengthJump = jumpLanding.GetPathLength(pathJump);

    if (pathLengthWalk > JumpSearchPolicy::kShortWalkYd && pathLengthWalk > (pathLengthJump * 2))
    {
        sLog.outDebug("%s: Jump IsJumpFasterThanWalking Jumping is faster than walking! Walk Distance: %f, Jump Distance: %f", jumper->GetName(), pathLengthWalk, pathLengthJump);
        return true;
    }

    sLog.outDebug("%s: Jump IsJumpFasterThanWalking Jumping is slower than walking! Walk Distance: %f, Jump Distance: %f", jumper->GetName(), pathLengthWalk, pathLengthJump);
    return false;
}

bool JumpAction::CanLand(const ai::WorldPosition &dest, Unit *jumper)
{
    // do not let jump to abyss
    float mapHeightCheck = jumper->GetMap()->GetHeight(dest.getX(), dest.getY(), dest.getZ() + 0.5f);
    if (mapHeightCheck <= INVALID_HEIGHT)
    {
        sLog.outDetail("%s: Jump Fail! Invalid landing height: %f", jumper->GetName(), mapHeightCheck);
        return false;
    }
    return true;
}

bool JumpAction::IsNotMagmaSlime(const WorldPosition &dest, Unit *jumper)
{
    if (const TerrainInfo* terrain = dest.GetTerrain())
    {
        GridMapLiquidData data;
        if (terrain->getLiquidStatus(dest.getX(), dest.getY(), dest.getZ(), MAP_ALL_LIQUIDS, &data) == LIQUID_MAP_NO_WATER)
            return true;

        switch (data.type_flags)
        {
            case MAP_LIQUID_TYPE_MAGMA:
            case MAP_LIQUID_TYPE_SLIME:
            {
                sLog.outDetail("%s: Jump Fail! Landing is Magma or Slime!", jumper->GetName());
                return false;
            }
        }
    }

    return true;
}

bool JumpAction::CanJumpTo(const WorldPosition& src, const WorldPosition& dest, WorldPosition& possiblelanding, float& jumpAngle, Unit* jumper, float jumpSpeed, float maxDistance, JumpSearchPolicy::Search& search)
{
    ++search.tests;
    if (!src || !dest)
        return false;

    if (src.GetMapId() != dest.GetMapId())
        return false;

    if (src.fDist(dest) > sPlayerbotAIConfig.sightDistance)
        return false;

    // some preparation
    static float m_gravity = 19.2911f;
    float timeForMaxHeight = sPlayerbotAIConfig.jumpVSpeed / m_gravity;
    float maxHeight = sPlayerbotAIConfig.jumpVSpeed * timeForMaxHeight - m_gravity * timeForMaxHeight * timeForMaxHeight / 2;

    // can't jump too high
    if ((src.getZ() + maxHeight) < dest.getZ())
        return false;

    float destAngle = src.GetAngleTo(dest);
    for (float angle = destAngle; angle <= destAngle + 2 * M_PI; angle += M_PI_F / 4.0f)
    {
        float timeToLand, distToLand;
        bool goodLanding = true;
        std::vector<WorldPosition> path;
        WorldPosition jumpLanding = JumpAction::CalculateJumpParameters(src, jumper, angle, sPlayerbotAIConfig.jumpVSpeed, jumpSpeed, timeToLand, distToLand, maxHeight, goodLanding, path);
        if (jumpLanding && CanWalkTo(jumpLanding, dest, jumper, maxDistance))
        {
            jumpAngle = angle;
            possiblelanding = jumpLanding;
            return true;
        }
    }

    return false;
}

bool JumpAction::JumpTowards(const ai::WorldPosition &src, const ai::WorldPosition &dest, Unit* jumper, float jumpSpeed, bool preSetLanding)
{
    if (src.GetMapId() != dest.GetMapId())
        return false;

    if (src.fDist(dest) > sPlayerbotAIConfig.sightDistance)
        return false;

    bool jumpInPlace = false;
    bool jumpBackward = false;

    float angle = src.GetAngleTo(dest);

    float timeToLand, distToLand, maxHeight;
    bool goodLanding = true;
    std::vector<WorldPosition> path;
    WorldPosition jumpLanding = JumpAction::CalculateJumpParameters(src, jumper, angle, sPlayerbotAIConfig.jumpVSpeed, jumpSpeed, timeToLand, distToLand, maxHeight, goodLanding, path);
    sLog.outDebug("%s: JumpTowards attempt! Jump speed: %f", bot->GetName(), jumpSpeed);
    if (jumpLanding && goodLanding)
    {
        // set highest jump point to relocate
        WorldPosition highestPoint = dest;
        for (auto& point : path)
        {
            if (point.getZ() > highestPoint.getZ())
                highestPoint = point;
        }

        return DoJump((preSetLanding ? dest : jumpLanding), highestPoint, angle, sPlayerbotAIConfig.jumpVSpeed, jumpSpeed, timeToLand, distToLand, maxHeight, goodLanding, jumpInPlace, jumpBackward, false);
    }

    sLog.outDetail("%s: Jump ForwardTo Fail!", jumper->GetName());
    return false;
}

bool JumpAction::DoJump(const WorldPosition &dest, const WorldPosition& highestPoint, float angle, float vSpeed, float hSpeed, float timeToLand, float distanceToLand, float maxHeight, bool goodLanding, bool jumpInPlace, bool jumpBackward, bool showOnly, bool mayRefuse)
{
    if (!dest)
        return false;

    WorldPosition landing = dest;

    // fix height
    if (goodLanding && !dest.isInWater())
    {
        float ox = dest.getX();
        float oy = dest.getY();
        float oz = dest.getZ() + 0.5f;
        bot->UpdateAllowedPositionZ(ox, oy, oz);
        // The landing came out of a collision test against the world; this is only meant to
        // settle it onto the floor. Where the map's floor lookup misses the structure the bot
        // lands on (a WMO deck over terrain: a custom cave, Stormwind's streets and canal
        // edges) UpdateAllowedPositionZ answers with the TERRAIN far below - same family as
        // the waypoint clamp of issue #217. A correction of more than kMaxWaypointDrop is a
        // missed floor, not a floor: keep the computed landing.
        if (oz < dest.getZ() - kMaxWaypointDrop)
            oz = dest.getZ();
        landing = WorldPosition(dest.GetMapId(), ox, oy, oz);
    }

    // AiPlayerbot.JumpFloorGuard: a jump known to end under the world does not start, so nobody sees the bot come back.
    auto const jumpStart = [&] { return ai->MakeJumpStart("jump", cos(angle), sin(angle), jumpInPlace ? 0.0f : hSpeed, vSpeed); };
    ai::JumpFloorPolicy::Act const guard = ai->GuardJumpStart(jumpStart(), landing, !goodLanding);
    if (guard == ai::JumpFloorPolicy::Act::GoBack)
        return false;
    if (guard == ai::JumpFloorPolicy::Act::ToFloor)
        timeToLand = ai::JumpFloorPolicy::LevelSeconds(vSpeed);

    // Players see it: it ends where and when their client's own arc meets the floor, not at the planned spot.
    JumpArcPolicy::Arc& arc = ai->GetAiObjectContext()->GetValue<JumpArcPolicy::Arc&>("jump arc state")->Get();
    arc.on = false;
    if (JumpShowPolicy::On().load(std::memory_order_relaxed) && goodLanding && !jumpInPlace && !jumpBackward &&
        hSpeed > 0.1f && !bot->GetTransport() && guard == ai::JumpFloorPolicy::Act::Keep)
    {
        arc.mounted = bot->IsMounted();
        arc.from = {bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ()};
        arc.cosA = cos(angle);
        arc.sinA = sin(angle);
        arc.hSpeed = hSpeed;
        arc.vSpeed = vSpeed;
        float floorZ = arc.from.z;
        arc.airMs = JumpArcPolicy::LandMs(arc, [&](TravelJumpPolicy::Point const& p)
        {
            floorZ = p.z;
            bot->UpdateAllowedPositionZ(p.x, p.y, floorZ);
            return floorZ;
        });
        float const planYd = std::hypot(landing.getX() - arc.from.x, landing.getY() - arc.from.y);
        arc.land = JumpArcPolicy::At(arc, arc.airMs);
        arc.land.z = floorZ;
        WorldPosition const arcLanding(dest.GetMapId(), arc.land.x, arc.land.y, arc.land.z);
        if (arc.airMs && !JumpArcPolicy::Blocked(JumpArcPolicy::ReachYd(arc, arc.airMs), planYd, floorZ, landing.getZ()) &&
            IsJumpSafe(dest, arcLanding, bot)) // the plan's own check for lava, slime and the abyss saw the planned spot only
        {
            landing = arcLanding;
            arc.on = true;
        }
        else if (mayRefuse)
        {
            JumpArcPolicy::Count(JumpArcPolicy::Counters().blocked);
            return false;
        }
        else
            JumpArcPolicy::Count(JumpArcPolicy::Counters().planKept);

        // Only counted; dest is the spot as it was planned, before the core's floor was asked there.
        float const overYd = JumpArcPolicy::OverYd(landing.getZ(), dest.getZ(), arc.from.z);
        if (overYd > JumpArcPolicy::kFarUpYd &&
            JumpArcPolicy::NoteFarUp(JumpArcPolicy::Counters(), overYd, static_cast<uint64>(
                std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count())))
            TB_LOG_BASIC("TortoiseBots: jump lands far above its plan: %s map %u from %.1f %.1f %.1f to %.1f %.1f %.1f, planned %.1f, by the %s",
                bot->GetName(), bot->GetMapId(), arc.from.x, arc.from.y, arc.from.z, landing.getX(), landing.getY(), landing.getZ(),
                dest.getZ(), arc.on ? "arc" : "plan");
    }

    if (!goodLanding)
        ai->SetFallAfterJump();

    ai->InterruptSpell(false, "jump");
    bool const runJump = JumpRunTakesOff(ai);
    {
        JumpRunHide const quiet(runJump ? bot : nullptr);
        ai->StopMoving();
    }
    uint32 const takeoffAt = runJump ? JumpRunAnnounce(ai) : 0; // 0: now
    ai->SetJumpStart(jumpStart());
    TortoiseBots::CasterMoveStuckLog::NoteJump(bot);
    ai->SetJumpDestination(landing);
    bot->SetFallInformation(maxHeight);

    bool slowJump = false;// !jumpBackward && hSpeed == bot->GetSpeed(MOVE_WALK);
    // TODO calculate slow jump (jump + move forward)

    // send move packet before jump
    if (!jumpInPlace && !slowJump)
    {
        bot->m_movementInfo.AddMovementFlag(jumpBackward ? MOVEFLAG_BACKWARD : MOVEFLAG_FORWARD);
        WorldPacket move(jumpBackward ? MSG_MOVE_START_BACKWARD : MSG_MOVE_START_FORWARD);
// write packet info
        move << bot->m_movementInfo;
        if (!runJump) // out of the run: the jump itself says "forward"
        {
            if (!ShowJumpMove(bot, move.GetOpcode(), bot->m_movementInfo, JumpShowPolicy::MoveRun))
                ai->QueuePacket(move);
        }
    }

    float vsin = jumpInPlace ? 0 : sin(angle);
    float vcos = jumpInPlace ? 1 : cos(angle);

    // write jump info
    uint32 curTime = takeoffAt ? takeoffAt : WorldTimer::getMSTime();
    uint32 jumpTime = curTime + sWorld.GetAverageDiff() * 2 + uint32(timeToLand * static_cast<float>(IN_MILLISECONDS));
    if (arc.on)
    {
        jumpTime = curTime + arc.airMs;
        arc.takeoffMs = curTime;
        arc.landAtMs = jumpTime;
    }
    ai->SetJumpTime(jumpTime);
    bot->m_movementInfo.jump.zspeed = -vSpeed;
    bot->m_movementInfo.jump.cosAngle = vcos;
    bot->m_movementInfo.jump.sinAngle = vsin;
    bot->m_movementInfo.jump.xyspeed = slowJump ? 0.f : hSpeed;

    sLog.outDetail("%s: Jump x: %f, y: %f, z: %f, time: %f, dist: %f, inPlace: %u, landTime: %u, curTime: %u", bot->GetName(), landing.getX(), landing.getY(), landing.getZ(), timeToLand, distanceToLand, jumpInPlace, jumpTime, curTime);

    // send jump packet
    bot->m_movementInfo.AddMovementFlag(MOVEFLAG_JUMPING);

    // client doesn't seem to show proper bigger jump with faster than real speeds
    if (vSpeed > (7.96f * 1.3f) || hSpeed > (bot->GetSpeed(MOVE_RUN) * 1.3f))
    {
        WorldPacket data(MSG_MOVE_KNOCK_BACK);
        data << bot->GetMover()->GetPackGUID();
        data << bot->m_movementInfo;
        data << bot->m_movementInfo.jump.cosAngle;
        data << bot->m_movementInfo.jump.sinAngle;
        data << bot->m_movementInfo.jump.xyspeed;
        data << bot->m_movementInfo.jump.zspeed;
        if (!ShowJumpMove(bot, MSG_MOVE_KNOCK_BACK, bot->m_movementInfo, JumpShowPolicy::MoveJump, takeoffAt))
            bot->GetMover()->SendMessageToSetExcept(&data, bot);
    }
    else
    {
        WorldPacket jump(MSG_MOVE_JUMP);
        // write packet info
        jump << bot->m_movementInfo;
        if (!ShowJumpMove(bot, MSG_MOVE_JUMP, bot->m_movementInfo, JumpShowPolicy::MoveJump, takeoffAt))
            ai->QueuePacket(jump);
    }

    // send move packet after jump
    if (!jumpInPlace && slowJump)
    {
        bot->m_movementInfo.AddMovementFlag(jumpBackward ? MOVEFLAG_BACKWARD : MOVEFLAG_FORWARD);
        bot->m_movementInfo.jump.xyspeed = hSpeed;
        WorldPacket move(jumpBackward ? MSG_MOVE_START_BACKWARD : MSG_MOVE_START_FORWARD);
        // write packet info
        move << bot->m_movementInfo;
        if (!ShowJumpMove(bot, move.GetOpcode(), bot->m_movementInfo, JumpShowPolicy::MoveRun))
            ai->QueuePacket(move);
    }

    // change position to highest position
    // todo add in between points to avoid mobs instant aggro before landing
    if (TortoiseBots::T4::PhaseBot().tier && TortoiseBots::T4::ReportingPhase()) // W2b: a world turn's hook-less move
        TortoiseBots::T5::Relocs().Add(TortoiseBots::T5::Reloc::Jump, bot->GetPositionX(), bot->GetPositionY(), highestPoint.getX(), highestPoint.getY());
    bot->Relocate(highestPoint.getX(), highestPoint.getY(), highestPoint.getZ());

    if (ai->HasStrategy("debug", BotState::BOT_STATE_NON_COMBAT))
    {
        std::string text = "Jump: cos: " + std::to_string(vcos) + " sin: " + std::to_string(vsin) + " distance: " + std::to_string(distanceToLand) + " speed: " + std::to_string(hSpeed);
        bot->Say(text, (bot->GetTeam() == ALLIANCE ? LANG_COMMON : LANG_ORCISH));
    }

    return true;
}

WorldPosition JumpAction::GetPossibleJumpStartFor(const WorldPosition& src, const WorldPosition& dest, WorldPosition& possibleLanding, Unit* jumper, float &requiredSpeed, float distanceTo, float distanceFrom, JumpSearchPolicy::Search& search)
{
    if (!src || !dest)
        return WorldPosition();

    if (src.GetMapId() != dest.GetMapId())
        return WorldPosition();

    if (src.fDist(dest) > sPlayerbotAIConfig.sightDistance)
        return WorldPosition();

    float jumpAngle;
    // try jump from where at
    if (CanJumpTo(src, dest, possibleLanding, jumpAngle, jumper, bot->GetSpeed(MOVE_WALK), distanceFrom, search))
    {
        requiredSpeed = bot->GetSpeed(MOVE_WALK);
        return src;
    }
    else
    {
        // try slow jump
        if (CanJumpTo(src, dest, possibleLanding, jumpAngle, jumper, jumper->GetSpeedRate(MOVE_RUN) * sPlayerbotAIConfig.jumpHSpeed, distanceFrom, search))
        {
            requiredSpeed = jumper->GetSpeedRate(MOVE_RUN) * sPlayerbotAIConfig.jumpHSpeed;
            return src;
        }
    }

    // try find a closer point
    std::vector<WorldPosition> path = JumpPath(src, dest, jumper, false);

    // no path found closer to it...
    if (path.empty() || path.size() == 2)
    {
        sLog.outDetail("%s: Jump Fail! Can't pathfind closer!", jumper->GetName());
        return WorldPosition();
    }

    float pathLength = src.GetPathLength(path);
    uint32 const testsBefore = search.tests;
    for (auto& p : path)
    {
        if (p.fDist(src) > distanceTo)
            break;

        // AiPlayerbot.JumpSearchSpots
        if (!search.PathTestAllowed(testsBefore))
            break;

        // try slow jump
        if (CanJumpTo(p, dest, possibleLanding, jumpAngle, jumper, bot->GetSpeed(MOVE_WALK), distanceFrom, search))
        {
            requiredSpeed = bot->GetSpeed(MOVE_WALK);
            return p;
        }
        else
        {
            if (!search.PathTestAllowed(testsBefore))
                break;

            // try fast jump
            if (CanJumpTo(p, dest, possibleLanding, jumpAngle, jumper, jumper->GetSpeedRate(MOVE_RUN) * sPlayerbotAIConfig.jumpHSpeed, distanceFrom, search))
            {
                requiredSpeed = jumper->GetSpeedRate(MOVE_RUN) * sPlayerbotAIConfig.jumpHSpeed;
                return p;
            }
            else
                continue;
        }
    }

    sLog.outDetail("%s: GetPossibleJumpStartFor Failed to find jump point!", jumper->GetName());
    return WorldPosition();
}

WorldPosition JumpAction::GetPossibleJumpStartForInRange(const WorldPosition& src, const WorldPosition& dest, WorldPosition& possibleLanding, Unit* jumper, float& requiredSpeed, float distanceTo, float distanceFrom, JumpSearchPolicy::Search& search)
{
    if (!src || !dest)
        return WorldPosition();

    if (src.GetMapId() != dest.GetMapId())
        return WorldPosition();

    if (src.fDist(dest) > sPlayerbotAIConfig.sightDistance)
        return WorldPosition();

    float jumpAngle;
    // try jump from where at
    if (CanJumpTo(src, dest, possibleLanding, jumpAngle, jumper, jumper->GetSpeed(MOVE_WALK), distanceFrom, search))
    {
        if (ai->HasStrategy("debug move", BotState::BOT_STATE_NON_COMBAT))
        {
            jumper->SummonCreature(VISUAL_WAYPOINT, src.getX(), src.getY(), src.getZ(), 0, TEMPSPAWN_TIMED_DESPAWN, 10000);
        }
        requiredSpeed = jumper->GetSpeed(MOVE_WALK);
        return src;
    }
    else
    {
        // try slow jump
        if (CanJumpTo(src, dest, possibleLanding, jumpAngle, jumper, jumper->GetSpeedRate(MOVE_RUN) * sPlayerbotAIConfig.jumpHSpeed, distanceFrom, search))
        {
            if (ai->HasStrategy("debug move", BotState::BOT_STATE_NON_COMBAT))
            {
                jumper->SummonCreature(VISUAL_WAYPOINT, src.getX(), src.getY(), src.getZ(), 0, TEMPSPAWN_TIMED_DESPAWN, 10000);
            }
            requiredSpeed = jumper->GetSpeedRate(MOVE_RUN) * sPlayerbotAIConfig.jumpHSpeed;
            return src;
        }
    }

    // try find a point in range to jump from

    // some limitations
    /*if (range > 40.0f)
        range = 40.0f;
    if (range < 0.1f)
        range = 5.0f;*/

    std::vector<WorldPosition> jumpPoints;

    float gx, gy, gz;
    gx = src.getX();
    gy = src.getY();
    gz = src.getZ();

    uint32 tries = 1;
    uint32 successes = 0;
    uint32 attempts = 0;
    uint32 startTime = WorldTimer::getMSTime();
    for (; search.PointAllowed(tries); ++tries)
    {
        WorldPosition randomPoint = src;
        Player const* jumperPlayer = jumper && jumper->IsPlayer() ? static_cast<Player const*>(jumper) : nullptr;
        if (randomPoint.GetReachableRandomPointOnGround(jumperPlayer, distanceTo))
        {
            WorldPosition p = randomPoint;
            gx = p.getX();
            gy = p.getY();
            gz = p.getZ();
            ++attempts;
            if (!search.SpotAllowed(attempts))
                break;

            // point is not reachable
            if (!CanWalkTo(src, p, jumper))
                continue;

            if (CanJumpTo(p, dest, possibleLanding, jumpAngle, jumper, jumper->GetSpeedRate(MOVE_RUN) * sPlayerbotAIConfig.jumpHSpeed, distanceFrom, search))
            {
                requiredSpeed = jumper->GetSpeedRate(MOVE_RUN) * sPlayerbotAIConfig.jumpHSpeed;
                jumpPoints.push_back(p);
            }
            else
                continue;

            if (ai->HasStrategy("debug move", BotState::BOT_STATE_NON_COMBAT))
            {
                jumper->SummonCreature(VISUAL_WAYPOINT, gx, gy, gz, 0, TEMPSPAWN_TIMED_DESPAWN, 10000);
            }
            ++successes;
            if (successes >= 10)
                break;
        }
    }

    if (!jumpPoints.empty())
    {
        WorldPosition closest = src.closestSq(jumpPoints);
        if (ai->HasStrategy("debug move", BotState::BOT_STATE_NON_COMBAT))
        {
            Creature* wpCreature = bot->SummonCreature(15631, closest.getX(), closest.getY(), closest.getZ(), closest.getO(), TEMPSPAWN_TIMED_DESPAWN, 2000.0f);
            if (wpCreature)
                wpCreature->SetObjectScale(0.2f);
        }

        // recalculate to get landing and angle
        CanJumpTo(closest, dest, possibleLanding, jumpAngle, jumper, jumper->GetSpeedRate(MOVE_RUN) * sPlayerbotAIConfig.jumpHSpeed, distanceFrom, search);
        return closest;
    }

    sLog.outDetail("%s: GetPossibleJumpStartFor Failed to find jump point!", jumper->GetName());
    return WorldPosition();
}

bool AvoidEliteAction::Execute(Event& event)
{
    bool const early = ai::EliteAvoidEarlyOn();
    ai::EliteAvoidPick const pick = early ? ai::PickRoamingElite(ai) : ai::EliteAvoidPick();
    Unit* elite = early ? pick.elite : AI_VALUE(Unit*, "dangerous elite");
    if (!elite)
        return false;

    // Straight away from the elite first, then fanning out to the sides.
    WorldPosition const from(elite);
    float const away = from.getAngleTo(WorldPosition(bot));
    float const stepYd = early ? pick.stepYd : ai::ROAMING_ELITE_AVOID_YD + 15.0f;

    // AiPlayerbot.EliteAvoidRetrySec (EliteStepAwayPolicy.h): stop at the turn's limit, and rest after a round of failures.
    namespace SA = ai::EliteStepAway;
    uint32 const retrySec = SA::RetrySec().load(std::memory_order_relaxed);
    SA::Round& round = AI_VALUE(ai::EliteMeetings&, "elite meetings").stepAway;
    SA::Place const place{ elite->GetObjectGuid().GetRawValue(), bot->GetDistance(elite), bot->GetMapId(),
        bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ() };
    uint32 const nowMs = WorldTimer::getMSTime();
    int const first = round.Begin(place, nowMs, retrySec);
    if (first == SA::Round::kWait)
    {
        SA::NoteWait(SA::Counters());
        return false;
    }
    uint64 const startUs = ai::turndeadline::NowUs();
    uint64 const stopAtUs = SA::StopAtUs(retrySec, ai::turndeadline::DeadlineMs().load(std::memory_order_relaxed),
        ai::turndeadline::Local().deadlineUs, ai::turndeadline::GraceNow(), startUs);

    for (int i = first; i < SA::kDirections; ++i)
    {
        float const turn = SA::kTurns[i];
        float const x = from.getX() + stepYd * cos(away + turn);
        float const y = from.getY() + stepYd * sin(away + turn);
        float const z = bot->GetMap()->GetHeight(x, y, bot->GetPositionZ() + 5.0f);
        if (MoveTo(bot->GetMapId(), x, y, z, false, false, false, true))
        {
            round.Moved();
            SA::Note(SA::Counters(), SA::End::Moved, ai::turndeadline::NowUs() - startUs);
            ai::NoteEliteMeeting(ai, dynamic_cast<Creature*>(elite), ai::EliteMeetingRow::Moved);
            return true;
        }
        uint64 const nowUs = ai::turndeadline::NowUs();
        if (SA::StopAfter(i, stopAtUs, nowUs))
        {
            round.Stop(i + 1, place, nowMs);
            SA::Note(SA::Counters(), SA::End::Stopped, nowUs - startUs);
            // Not a failure. Out of combat the turn ends here, and the next one comes soon (an older move may have left a
            // long duration). In a fight the bot fights on.
            SetDuration(sPlayerbotAIConfig.reactDelay);
            return !bot->IsInCombat() && ai->GetState() == BotState::BOT_STATE_NON_COMBAT;
        }
    }
    round.AllBlocked(place, nowMs);
    SA::Note(SA::Counters(), SA::End::AllBlocked, ai::turndeadline::NowUs() - startUs);
    ai::NoteEliteMeeting(ai, dynamic_cast<Creature*>(elite), ai::EliteMeetingRow::Failed);
    return false;
}
