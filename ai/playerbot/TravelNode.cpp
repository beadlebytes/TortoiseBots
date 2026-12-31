#include <array>
#include "runtime/T4ParallelAudit.h"
#include "runtime/T5Audit.h"
#include "playerbot/SlowTurnNote.h"
#include <atomic>
#include <cstdlib>
#include <numeric>
#include <queue>
#include <unordered_set>
#include <map>
#include <functional>
#include <fstream>
#include <mutex>
#include <set>
#include <sstream>
#include "TravelNode.h"
#include "TravelRoads.h"
#include "TravelLinkCostPolicy.h"
#include "playerbot/TravelMgr.h"
#include "playerbot/TurnProfile.h"
#include "playerbot/policy/travel/BlindWalkPolicy.h"
#include "playerbot/policy/travel/KeepPartPolicy.h"
#include "playerbot/policy/travel/LongSearchPolicy.h"
#include "playerbot/policy/travel/TurnDeadlinePolicy.h"
#include "playerbot/policy/travel/TravelGraphGenPolicy.h"
#include "playerbot/policy/travel/TravelRoutePolicy.h"
#include "playerbot/policy/travel/MesaLiftPolicy.h"
#include "playerbot/UndercityLiftTops.h"
#include "playerbot/DungeonFollowHoldPolicy.h"

#include <iomanip>
#include <optional>
#include <unordered_map>
#include <regex>

#include "ObjectMgr.h"
#include "PlayerbotAI.h"
#include "Maps/MoveMapSharedDefines.h"
#include "Maps/PathFinder.h"
#include "Transports/Transport.h"
#include "strategy/values/BudgetValues.h"
#include "strategy/values/LastMovementValue.h"
#include "playerbot/ServerFacade.h"
#include "playerbot/RandomBotFacade.h"
#include "Maps/MoveMap.h"
#include "Maps/NavMeshSwap.h"
#include "strategy/values/HazardsValue.h"
#include "Timer.h"
#include "runtime/T5Audit.h"
#include "runtime/GraphCacheLock.h"
#include "playerbot/policy/travel/RouteReachPolicy.h"
#include <chrono>

namespace
{
// T5-W W2 (race-hunt 7): a route search (getRoute, getNodeRoute and the paths they build) writes the node graph's
// caches: buildPath's paths[node], getPathTo's operator[], hasRouteTo's routes. Callers held m_nMapMtx shared at most
// (the travel-target checks none), which let two runners of the parallel bot phase write them at once. In the phase
// every route search entry point (the getRoute overloads, getNodeRoute, getFullPathPlan's blocks) and manageNodes hold
// the phase lock (T4_SERIAL, outermost, taken before m_nMapMtx), so runners search one at a time; off the phase nothing
// changes. The depth marks a buildPath reached from such a search, which needs no "T5 unsafe" line; the outermost
// scope in a phase times the hold (T5::RouteHolds, BOTPERF t5).
thread_local int t_routeSearch = 0;
thread_local uint64_t t_routeSearchStartUs = 0;
uint64_t RouteNowUs()
{
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}
struct RouteSearchScope
{
    RouteSearchScope()
    {
        if (!t_routeSearch++ && TortoiseBots::T4::InParallelBotPhase())
            t_routeSearchStartUs = RouteNowUs();
    }
    ~RouteSearchScope()
    {
        if (!--t_routeSearch && t_routeSearchStartUs)
        {
            TortoiseBots::T5::RouteHolds().Add(RouteNowUs() - t_routeSearchStartUs);
            t_routeSearchStartUs = 0;
        }
    }
    RouteSearchScope(RouteSearchScope const&) = delete;
    RouteSearchScope& operator=(RouteSearchScope const&) = delete;
};
}

using namespace ai;
using namespace MaNGOS;

// Penqle's Singleton<> requires an explicit instantiation in a .cpp file.
INSTANTIATE_SINGLETON_1(ai::TravelNodeMap);

namespace
{
// Cores without the taxipathnode rebuild size each path by its highest node
// index, so a DBC path that skips an index keeps an empty slot; indexing it
// dereferences null.
struct TaxiPathNodeListAccess : TaxiPathNodeList
{
    static TaxiPathNodeEntry const* At(TaxiPathNodeList const& path, size_t index)
    {
        return (path.*(&TaxiPathNodeListAccess::i_nodes))[index].i_ptr;
    }
};
}

//TravelNodePath(float distance = 0.1f, float extraCost = 0, TravelNodePathType pathType = TravelNodePathType::walk, uint64 pathObject = 0, bool calculated = false, std::vector<uint8> maxLevelCreature = { 0,0,0 }, float swimDistance = 0)
std::string TravelNodePath::print()
{
    std::ostringstream out;
    out << std::fixed << std::setprecision(1);
    out << distance << "f,";
    out << extraCost << "f,";
    out << std::to_string(uint8(pathType)) << ",";
    out << pathObject << ",";
    out << (calculated ? "true" : "false") << ",";
    out << std::to_string(maxLevelCreature[0]) << "," << std::to_string(maxLevelCreature[1]) << "," << std::to_string(maxLevelCreature[2]) << ",";
    out << swimDistance << "f";

    return out.str().c_str();
}

//Gets the extra information needed to properly calculate the cost.
void TravelNodePath::calculateCost(bool distanceOnly)
{
    std::unordered_map<FactionTemplateEntry const*, bool> aReact, hReact;

    bool aFriend, hFriend;

    if (calculated)
        return;

    try
    {

        distance = 0.1f;
        maxLevelCreature = { 0,0,0 };
        swimDistance = 0;

        WorldPosition lastPoint = WorldPosition();
        for (auto& point : path)
        {
            if (!distanceOnly)
                for (auto& creaturePair : point.GetCreaturesNear(50)) //Agro radius + 5
                {
                    CreatureData const cData = creaturePair->second;
                    CreatureInfo const* cInfo = sObjectMgr.GetCreatureTemplate(cData.creature_id[0]);

                    if (cInfo)
                    {
                        FactionTemplateEntry const* factionEntry = sFactionTemplateStore.LookupEntry(cInfo->faction);

                        if (aReact.find(factionEntry) == aReact.end())
                            aReact.insert(std::make_pair(factionEntry, PlayerbotAI::friendToAlliance(factionEntry)));
                        aFriend = aReact.find(factionEntry)->second;

                        if (hReact.find(factionEntry) == hReact.end())
                            hReact.insert(std::make_pair(factionEntry, PlayerbotAI::friendToHorde(factionEntry)));
                        hFriend = hReact.find(factionEntry)->second;

                        if (maxLevelCreature[0] < cInfo->level_max && !aFriend && !hFriend)
                            maxLevelCreature[0] = cInfo->level_max;
                        if (maxLevelCreature[1] < cInfo->level_max && aFriend && !hFriend)
                            maxLevelCreature[1] = cInfo->level_max;
                        if (maxLevelCreature[2] < cInfo->level_max && !aFriend && hFriend)
                            maxLevelCreature[2] = cInfo->level_max;
                    }
                }

            if (lastPoint && point.GetMapId() == lastPoint.GetMapId())
            {
                if (!distanceOnly && (point.isVmapLoaded() && point.isInWater()) || (lastPoint.isVmapLoaded() && lastPoint.isInWater()))
                    swimDistance += point.distance(lastPoint);

                distance += point.distance(lastPoint);
            }

            lastPoint = point;
        }

        if (!distanceOnly)
            calculated = true;
    }
    catch (...)
    {
    }
}

// AiPlayerbot.TravelPlanSnapshot: 0 = a long move plan reads the live bot (old), 1 = it reads a
// TravelPlanSnapshot taken at its start, 2 = as 1, and one plan in 20 is also made the old way
// twice and compared (PLANSNAP lines). Read here, not in PlayerbotAIConfig.
static int TravelPlanSnapshotMode()
{
    static int const mode = []()
    {
        std::string value;
        for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries("TravelPlanSnapshot"))
            if (entry.first == "AiPlayerbot.TravelPlanSnapshot")
                value = entry.second;
        if (value.empty())
            value = sConfig.GetStringDefault("AiPlayerbot.TravelPlanSnapshot", "0");
        int const read = value.empty() ? 0 : std::atoi(value.c_str());
        return read < 0 ? 0 : read > 2 ? 2 : read;
    }();
    return mode;
}
constexpr time_t kOwnTripAfterFleeSec = 10;  // a bot that fled this short ago is not on a trip of its own
constexpr uint32 kPlanSnapShadowEvery = 20;   // mode 2: one plan in 20 is also made the old way
constexpr uint32 kPlanSnapSummaryEvery = 25;  // mode 2: a PLANSNAP summary line every 25 samples

static TravelPlanSnapshot const*& CurrentPlanSnapshot()
{
    static thread_local TravelPlanSnapshot const* current = nullptr;
    return current;
}

TravelPlanSnapshot::Scope::Scope(TravelPlanSnapshot const* snap) : previous(CurrentPlanSnapshot())
{
    CurrentPlanSnapshot() = snap;
}

TravelPlanSnapshot::Scope::~Scope()
{
    CurrentPlanSnapshot() = previous;
}

TravelPlanSnapshot const* TravelPlanSnapshot::For(Unit const* unit)
{
    TravelPlanSnapshot const* const current = CurrentPlanSnapshot();
    return current && unit && current->unit == unit ? current : nullptr;
}

int TravelPlanSnapshot::Mode()
{
    return TravelPlanSnapshotMode();
}

bool TravelPlanSnapshot::Wanted(Unit* unit)
{
    Player* bot = dynamic_cast<Player*>(unit);
    if (!bot)
        return false;
    if (bot->GetMapId() != 0 && bot->GetMapId() != 1)
        return false;
    return !bot->GetTransport() && !bot->IsFlying() && !bot->IsTaxiFlying();
}

// Teleport area triggers: the only ones the old check can refuse (no teleport, no condition, and
// AreaTriggerAction records a refusal only for a trigger with a teleport). Static after startup.
static std::vector<uint32> const& TeleportAreaTriggers()
{
    T4_STATIC_INIT("static TravelNode.cpp:198");
    static std::vector<uint32> const ids = []()
    {
        std::vector<uint32> found;
        for (uint32 i = 0; i < sAreaTriggerStore.GetNumRows(); ++i)
            if (sObjectMgr.GetAreaTriggerTeleport(i))
                found.push_back(i);
        return found;
    }();
    return ids;
}

TravelTrigger::Answer ai::AskAreaTrigger(Player* bot, uint32 triggerId)
{
    AreaTriggerEntry const* atEntry = sAreaTriggerStore.LookupEntry(triggerId);
    AreaTriggerTeleport const* at = sObjectMgr.GetAreaTriggerTeleport(triggerId);
    bool const onBotMap = atEntry && at && atEntry->mapid == bot->GetMapId();
    return TravelTrigger::Ask(TravelTrigger::Check().load(std::memory_order_relaxed), onBotMap, onBotMap ? at->requiredCondition : 0,
        [&]() { return WorldPosition(atEntry->mapid, atEntry->box_x, atEntry->box_y, atEntry->box_z).GetMap(bot->GetInstanceId()); },
        [&]() { return bot->FindMap(); },
        [&](Map* map) { return sObjectMgr.IsConditionSatisfied(at->requiredCondition, bot, map, nullptr, (ConditionSource)CONDITION_FROM_AREATRIGGER_TELEPORT); });
}

// The faction template of the bot's race. The one it wears is friendly to everyone while it is a game master (every
// walk-test bot is), and the other side's under mind control: a route planned by that takes the enemy's ways.
static FactionTemplateEntry const* RaceFaction(Player* bot)
{
    return sFactionTemplateStore.LookupEntry(Player::GetFactionForRace(bot->GetRace()));
}

// Each block reads what the live code reads, in the same order and under the same conditions:
// TravelCostContext(Unit*), canUseAreaTrigger, getCost (flight path and static portal), the start
// of getRoute(TravelNode*...) and the hearthstone question of getRoute(WorldPosition...).
TravelPlanSnapshot TravelPlanSnapshot::Take(Player* bot)
{
    TravelPlanSnapshot s;
    s.unit = bot;
    s.name = bot->GetName();

    PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot);

    // TravelCostContext(Unit*)
    s.mapId = bot->GetMapId();
    s.instanceId = bot->GetInstanceId();
    s.level = bot->GetLevel();
    s.isAlliance = bot->GetTeam() == ALLIANCE;
    s.taxiCheater = bot->IsTaxiCheater();
    s.speed = bot->GetSpeed(MOVE_RUN);
    s.swimSpeed = bot->GetSpeed(MOVE_SWIM);
    if (bot->HasSpell(1066))
        s.swimSpeed *= 1.5;

    // getCost
    s.isAlive = bot->IsAlive();
    s.isAllianceTeam = bot->GetTeam() == ALLIANCE;
    s.factionTemplate = RaceFaction(bot);
    for (uint32 node = 0; node < s.taxiNodeKnown.size(); ++node)
        s.taxiNodeKnown[node] = bot->GetTaxi().IsTaximaskNodeKnown(node);

    // canUseAreaTrigger, for every trigger it could refuse. The refusal value is only read
    // where AreaTriggerAction created it: an uncreated one holds its default 0, never > now.
    s.realPlayerMaster = ai && ai->HasRealPlayerMaster();
    time_t const now = time(0);
    for (uint32 triggerId : TeleportAreaTriggers())
    {
        AreaTriggerTeleport const* at = sObjectMgr.GetAreaTriggerTeleport(triggerId);
        TravelTrigger::Answer const answer = AskAreaTrigger(bot, triggerId);
        bool usable = !answer.refused;
        if (answer.forbidden)
            s.areaTriggerForbidden.insert(triggerId);

        if (usable && ai)
        {
            std::string const refused = "area trigger refused::" + std::to_string(triggerId);
            if (ai->GetAiObjectContext()->HasValue("manual time", refused) &&
                ai->GetAiObjectContext()->GetValue<time_t>("manual time", refused)->Get() > now)
                usable = false;

            if (usable && at && at->destination.mapId == MAP_DEEPRUN_TRAM && !s.realPlayerMaster)
                usable = false;
        }

        if (!usable)
            s.areaTriggerRefused.insert(triggerId);
    }

    // getRoute(TravelNode*...): speed, route seed, start gold, hearthstone and teleport spells.
    s.runSpeed = bot->GetSpeed(MOVE_RUN);
    s.routeSeed = bot->GetGUIDLow();
    if (Group* group = bot->GetGroup())
        s.routeSeed = group->GetLeaderGuid().GetCounter();

    s.hasAi = ai != nullptr;
    s.ignorePathfinding = bot->HasUnitState(UNIT_STAT_IGNORE_PATHFINDING);
    if (ai)
    {
        AiObjectContext* context = ai->GetAiObjectContext();

        if (ai->HasCheat(BotCheatMask::gold))
            s.startGold = 10000000;
        else {
            s.startGold = 9999999;
            for (ObjectGuid guid : AI_VALUE(std::list<ObjectGuid>, "group members"))
            {
                Player* player = sObjectMgr.GetPlayer(guid);

                if (!player)
                    continue;

                if (!ai->IsGroupLeader() && player != bot)
                    continue;

                if (!ai->IsSafe(player))
                {
                    s.startGold = 0;
                    continue;
                }

                if (!PlayerbotAIStorage::Instance().GetAI(player))
                    continue;

                s.startGold = std::min(s.startGold, PAI_VALUE2(uint32, "free money for", (uint32)NeedMoneyFor::travel));
            }
        }

        s.hearthUseful = AI_VALUE2(bool, "action useful", "hearthstone");
        s.hearthUsable = s.hearthUseful && bot->IsAlive();
        if (s.hearthUsable)
        {
            s.homeBind = AI_VALUE(WorldPosition, "home bind");
            s.deathCount = AI_VALUE(uint32, "death count");
        }
    }
    else
        s.startGold = bot->GetMoney();

    std::vector<uint32> teleSpells = { 3561,3562,3563,3565,3566,3567,18960 };

    for (auto spellId : teleSpells)
    {
        if (!bot->IsAlive())
            continue;

        if (bot->IsInCombat())
            continue;

        if (!bot->HasSpell(spellId))
            continue;

        if (!sServerFacade.IsSpellReady(bot, spellId))
            continue;

        if (!sSpellMgr.GetSpellTargetPosition(spellId))
            continue;

        if (ai)
        {
            AiObjectContext* context = ai->GetAiObjectContext();
            if (AI_VALUE2(uint32, "has reagents for", spellId) == 0)
                continue;
        }

        s.teleSpells.push_back(spellId);
    }

    // The navmesh calls (step 2).
    s.pathSource = PathSource::From(bot);
    s.inWater = bot->IsInWater();
    s.position = WorldPosition(bot);

    // The road planner (AiPlayerbot.TravelRoads).
    Group* const roadGroup = bot->GetGroup();
    time_t const lastFlee = ai ? ai->GetAiObjectContext()->GetValue<LastMovement&>("last movement")->Get().lastFlee : 0;
    s.notOwnTrip = !ai ? "not a bot" :
        !s.isAlive ? "dead" :
        s.ignorePathfinding ? "goes without paths" :
        bot->IsInCombat() ? "in combat" :
        s.realPlayerMaster ? "follows a player" :
        roadGroup && roadGroup->GetLeaderGuid() != bot->GetObjectGuid() ? "follows its group" :
        lastFlee && now - lastFlee <= kOwnTripAfterFleeSec ? "just fled" : nullptr;

    return s;
}

std::string TravelPlanSnapshot::Differ(TravelPlanSnapshot const& a, TravelPlanSnapshot const& b)
{
    std::string out;
    auto const field = [&out](char const* name, bool same)
    {
        if (!same)
            out += out.empty() ? name : std::string(",") + name;
    };
    field("mapId", a.mapId == b.mapId);
    field("instanceId", a.instanceId == b.instanceId);
    field("level", a.level == b.level);
    field("isAlliance", a.isAlliance == b.isAlliance);
    field("taxiCheater", a.taxiCheater == b.taxiCheater);
    field("speed", a.speed == b.speed);
    field("swimSpeed", a.swimSpeed == b.swimSpeed);
    field("isAlive", a.isAlive == b.isAlive);
    field("isAllianceTeam", a.isAllianceTeam == b.isAllianceTeam);
    field("factionTemplate", a.factionTemplate == b.factionTemplate);
    field("taxiNodeKnown", a.taxiNodeKnown == b.taxiNodeKnown);
    field("realPlayerMaster", a.realPlayerMaster == b.realPlayerMaster);
    field("areaTriggerRefused", a.areaTriggerRefused == b.areaTriggerRefused);
    field("areaTriggerForbidden", a.areaTriggerForbidden == b.areaTriggerForbidden);
    field("runSpeed", a.runSpeed == b.runSpeed);
    field("routeSeed", a.routeSeed == b.routeSeed);
    field("hasAi", a.hasAi == b.hasAi);
    field("startGold", a.startGold == b.startGold);
    field("hearthUsable", a.hearthUsable == b.hearthUsable);
    field("homeBind", a.homeBind == b.homeBind);
    field("deathCount", a.deathCount == b.deathCount);
    field("teleSpells", a.teleSpells == b.teleSpells);
    field("hearthUseful", a.hearthUseful == b.hearthUseful);
    field("ignorePathfinding", a.ignorePathfinding == b.ignorePathfinding);
    PathSource const& pa = a.pathSource;
    PathSource const& pb = b.pathSource;
    field("pathMap", pa.map == pb.map && pa.terrain == pb.terrain && pa.mapId == pb.mapId);
    field("pathZoneArea", pa.zoneId == pb.zoneId && pa.areaId == pb.areaId);
    field("pathPosition", pa.x == pb.x && pa.y == pb.y && pa.z == pb.z);
    field("pathRadius", pa.boundingRadius == pb.boundingRadius);
    field("pathMoveFlags", pa.canWalk == pb.canWalk && pa.canSwim == pb.canSwim && pa.canFly == pb.canFly &&
        pa.isPlayer == pb.isPlayer && pa.isFlyingCreature == pb.isFlyingCreature && pa.ignorePathfinding == pb.ignorePathfinding);
    field("inWater", a.inWater == b.inWater);
    field("position", a.position == b.position);
    return out;
}

TravelCostContext::TravelCostContext(Unit* unit)
{
    // A plan that holds a snapshot of this bot reads it, never the live Player.
    snap = TravelPlanSnapshot::For(unit);
    if (snap)
    {
        isPlayer = true;
        mapId = snap->mapId;
        instanceId = snap->instanceId;
        level = snap->level;
        isAlliance = snap->isAlliance;
        taxiCheater = snap->taxiCheater;
        speed = snap->speed;
        swimSpeed = snap->swimSpeed;
        return;
    }

    bot = dynamic_cast<Player*>(unit);
    if (!bot)
        return;

    isPlayer = true;

    ai = PlayerbotAIStorage::Instance().GetAI(bot);
    mapId = bot->GetMapId();
    instanceId = bot->GetInstanceId();
    level = bot->GetLevel();
    isAlliance = bot->GetTeam() == ALLIANCE;
    taxiCheater = bot->IsTaxiCheater();
    speed = bot->GetSpeed(MOVE_RUN);
    swimSpeed = bot->GetSpeed(MOVE_SWIM);

    if (bot->HasSpell(1066))
        swimSpeed *= 1.5;

    now = time(0);
}

bool TravelCostContext::IsAlive() const { return snap ? snap->isAlive : bot->IsAlive(); }
bool TravelCostContext::IsAllianceTeam() const { return snap ? snap->isAllianceTeam : bot->GetTeam() == ALLIANCE; }
FactionTemplateEntry const* TravelCostContext::FactionTemplate() const { return snap ? snap->factionTemplate : RaceFaction(bot); }
bool TravelCostContext::TaxiNodeKnown(uint32 node) const
{
    if (!snap)
        return bot->GetTaxi().IsTaximaskNodeKnown(node);
    return node < snap->taxiNodeKnown.size() && snap->taxiNodeKnown[node];
}

bool TravelCostContext::hasRealPlayerMaster()
{
    if (realPlayerMaster < 0)
        realPlayerMaster = ai && ai->HasRealPlayerMaster() ? 1 : 0;

    return realPlayerMaster == 1;
}

bool TravelCostContext::canUseAreaTrigger(uint32 triggerId)
{
    if (snap)
    {
        if (snap->areaTriggerForbidden.count(triggerId))
            TravelNodeMap::LastPlanNote().refused = true;
        return !snap->areaTriggerRefused.count(triggerId);
    }

    auto const cached = areaTriggerUsable.find(triggerId);
    if (cached != areaTriggerUsable.end())
        return cached->second;

    AreaTriggerTeleport const* at = sObjectMgr.GetAreaTriggerTeleport(triggerId);
    TravelTrigger::Answer const answer = AskAreaTrigger(bot, triggerId);
    bool usable = !answer.refused;
    if (answer.forbidden)
        TravelNodeMap::LastPlanNote().refused = true;

    if (usable && ai)
    {
        // Closed by AreaTriggerAction after the server refused to teleport this bot.
        if (ai->GetAiObjectContext()->GetValue<time_t>("manual time", "area trigger refused::" + std::to_string(triggerId))->Get() > now)
            usable = false;

        // The Deeprun Tram is crossed by riding the train, which bots
        // cannot board: a bot routed through it stood on the platform
        // for good (13 of 2000 pool bots, live 2026-10-09). Masterless
        // bots walk or fly between Stormwind and Ironforge instead.
        if (usable && at && at->destination.mapId == MAP_DEEPRUN_TRAM && !hasRealPlayerMaster())
            usable = false;
    }

    areaTriggerUsable.emplace(triggerId, usable);
    return usable;
}

//The cost to travel this path.
float TravelNodePath::getCost(Unit* unit, uint32 cGold)
{
    TravelCostContext context(unit);
    return getCost(context, cGold);
}

float TravelNodePath::getCost(TravelCostContext& context, uint32 cGold)
{
    float modifier = 1.0f; //Global modifier
    float timeCost = 0.1f;
    float runDistance = distance - swimDistance;
    float speed = 8.0f; //default run speed
    float swimSpeed = 4.0f; //default swim speed.

    // A snapshot plan has no live bot here: the reads go through the context (TravelPlanSnapshot).
    if (context.isPlayer)
    {
        //Check if we can use this area trigger.
        if (getPathType() == TravelNodePathType::areaTrigger && pathObject)
        {
            if (!context.canUseAreaTrigger(getPathObject()))
                return -1;
        }

        if (getPathType() == TravelNodePathType::staticPortal && pathObject)
        {
            uint32 goEntry = getPathObject();

            auto data = sGOStorage.LookupEntry<GameObjectInfo>(goEntry);

            if (!data)
                return -1;

            FactionTemplateEntry const* factionEntry = sFactionTemplateStore.LookupEntry(data->faction);

            if(factionEntry)
                if (PlayerbotAI::GetFactionReaction(factionEntry, context.FactionTemplate()) < REP_NEUTRAL)
                    return -1;
        }

        if (getPathType() == TravelNodePathType::flightPath && pathObject)
        {
            if (!context.IsAlive())
                return -1;

            TaxiPathEntry const* taxiPath = sTaxiPathStore.LookupEntry(pathObject);

            if (taxiPath)
            {
                bool const taxiCheater = context.snap ? context.taxiCheater : context.bot->IsTaxiCheater();

                if (!taxiCheater && taxiPath->price > cGold)
                    return -1;

                if (!taxiCheater && !context.TaxiNodeKnown(taxiPath->to))
                    return -1;

                TaxiNodesEntry const* startTaxiNode = sTaxiNodesStore.LookupEntry(taxiPath->from);
                TaxiNodesEntry const* endTaxiNode = sTaxiNodesStore.LookupEntry(taxiPath->to);

                if (!startTaxiNode || !endTaxiNode || !startTaxiNode->MountCreatureID[context.IsAllianceTeam() ? 1 : 0] || !endTaxiNode->MountCreatureID[context.IsAllianceTeam() ? 1 : 0])
                    return -1;
            }
            else
            {
                return -1;
            }
        }

        speed = context.speed;
        swimSpeed = context.swimSpeed;

        if (maxLevelCreature.size() > 0)
            modifier = GetCreatureLevelRouteModifier(context.level, context.isAlliance,
                maxLevelCreature[0], maxLevelCreature[1], maxLevelCreature[2]);
    }
    else if (getPathType() == TravelNodePathType::flightPath)
        return -1;


    if (getPathType() != TravelNodePathType::walk)
        timeCost = extraCost * modifier;
    else
        timeCost = GetWalkTravelTime(runDistance, swimDistance, speed, swimSpeed) * modifier;

    return timeCost;
}

uint32 TravelNodePath::getPrice()
{
    if (getPathType() != TravelNodePathType::flightPath)
        return 0;

    if (!pathObject)
        return 0;

    TaxiPathEntry const* taxiPath = sTaxiPathStore.LookupEntry(pathObject);

    if (!taxiPath)
        return 0;

    return taxiPath->price;
}


uint32 TravelNode::getAreaTriggerId()
{
    for (auto link : *getLinks())
    {
        if (link.second->getPathType() != TravelNodePathType::areaTrigger)
            continue;

        AreaTriggerEntry const* atEntry = sAreaTriggerStore.LookupEntry(link.second->getPathObject());
        if (!atEntry)
            continue;

        WorldPosition inPos = WorldPosition(atEntry->mapid, atEntry->x, atEntry->y, atEntry->z - 4.0f, 0);

        if (*getPosition() == inPos)
            return link.second->getPathObject();
    }

    return 0;
}

bool TravelNode::isAreaTriggerTarget(uint32 areaTriggerId)
{
    for (uint32 i = 0; i < sAreaTriggerStore.GetNumRows(); i++)
    {
        if (areaTriggerId && areaTriggerId != i)
            continue;

        AreaTriggerEntry const* atEntry = sAreaTriggerStore.LookupEntry(i);
        if (!atEntry)
            continue;

        AreaTriggerTeleport const* at = sObjectMgr.GetAreaTriggerTeleport(i);
        if (!at)
            continue;

        WorldPosition outPos = WorldPosition(at->destination.mapId, at->destination.x, at->destination.y, at->destination.z, at->destination.o);

        if (*getPosition() == outPos)
            return true;
    }

    return false;
}

namespace
{
// Move plan on the think pool (runtime/GraphCacheLock.h): the paths a pool job builds, keyed (from, to). Cleared when
// the thread's generation moves on (a new job or a new read hold); a freed node's entries go in ~TravelNode.
struct ScratchStore
{
    uint32_t generation = 0;
    std::map<std::pair<TravelNode*, TravelNode*>, TravelNodePath> paths; // std::map: element pointers stay put
};
ScratchStore& Scratch()
{
    thread_local ScratchStore store; // T4: thread-local
    if (store.generation != TortoiseBots::GraphCache::PoolGeneration())
    {
        store.paths.clear();
        store.generation = TortoiseBots::GraphCache::PoolGeneration();
    }
    return store;
}
TravelNodePath* ScratchFind(TravelNode* from, TravelNode* to)
{
    ScratchStore& store = Scratch();
    auto found = store.paths.find({ from, to });
    return found != store.paths.end() ? &found->second : nullptr;
}

// buildPath's forward leg (unchanged from the old body): extends path towards endNode and says if it gets there.
bool BuildForwardPath(TravelNode* from, TravelNode* endNode, Unit* bot, std::vector<WorldPosition>& path)
{
    WorldPosition startPos = *from->getPosition();
    WorldPosition endPos = *endNode->getPosition();

    if (path.empty())
        path = { startPos };

    {
        KeepPart::GraphLinkScope oldRule; // longer parts would join more unfinished links over a gap (MergeBackPath)
        path = endPos.GetPathFromPath(path, bot);
    }
    bool canPath = endPos.isPathTo(path);

    //Cheat a little for walk -> portal/transport.
    if (!canPath && !from->isTransport() && !from->getAreaTriggerId() && (endNode->GetAreaTriggerId() || endNode->IsTransport()))
    {
        if (endPos.isPathTo(path, 20.0f))
        {
            if(path.back().distance(endPos) > 1.0f)
                path.push_back((endPos+path.back())*0.5f);
            path.push_back(endPos);
            canPath = true;
        }
    }

    if (canPath && path.size() == 2 && from->getDistance(endNode) > 5.0f) //Very small path probably bad pathfinder or flying. Stop using it.
        canPath = false;

    if (canPath && path.size() > 2) //Do not allow the path to slope too much at the end (pathfinder cheating)
    {
        WorldPosition firstPos = path.front();
        WorldPosition secondPos = path[1];

        float vDist = fabs(firstPos.getZ() - secondPos.getZ());
        float hDist = firstPos.fDist(secondPos);

        if (vDist > 10 && (hDist == 0 || vDist / hDist > 2))
            canPath = false;
        else
        {
            WorldPosition firstPos = path.back();
            WorldPosition secondPos = path[path.size() - 2];

            float vDist = fabs(firstPos.getZ() - secondPos.getZ());
            float hDist = firstPos.fDist(secondPos);

            if (vDist > 10 && (hDist == 0 || vDist / hDist > 2))
                canPath = false;
        }
    }

    return canPath;
}

// buildPath's fallback when the forward leg fails (unchanged): the reverse path, whole or nearly touching.
bool MergeBackPath(std::vector<WorldPosition>& path, TravelNodePath* backNodePath)
{
    std::vector<WorldPosition> backPath = backNodePath->GetPath();

    if (backPath.empty())
        return false;

    if (backNodePath->getComplete()) //Reverse works so use that.
    {
        std::reverse(backPath.begin(), backPath.end());
        path = backPath;
        return true;
    }

    if (path.back().distance(backPath.back()) < 5.0f) //Both paths are nearly touching. Make a jump.
    {
        std::reverse(backPath.begin(), backPath.end());
        path.insert(path.end(), backPath.begin(), backPath.end());
        return true;
    }

    return false;
}
}

TravelNode::~TravelNode()
{
    // A temporary node (getRoute's "Bot Pos", a portal node) dies inside the job's hold; its address can come back.
    if (!TortoiseBots::GraphCache::InPool())
        return;
    auto& scratch = Scratch().paths;
    for (auto it = scratch.begin(); it != scratch.end();)
    {
        if (it->first.first == this || it->first.second == this)
            it = scratch.erase(it);
        else
            ++it;
    }
}

TravelNodePath* TravelNode::insertPathTo(TravelNode* node)
{
    // The old getPathTo inserted an empty path (paths[node]). A pool job inserts into its scratch instead.
    if (TortoiseBots::GraphCache::InPool())
    {
        TortoiseBots::GraphCache::NoteRead(); // getPathTo read paths just before
        return &Scratch().paths[{ this, node }];
    }
    TortoiseBots::GraphCache::WriteLock cacheWrite;
    return &paths[node];
}

TravelNodePath* TravelNode::setPathTo(TravelNode* node, TravelNodePath path, bool isLink)
{
    if (this == node)
        return nullptr;
    if (TortoiseBots::GraphCache::InPool())
    {
        // Not a shared write: the job keeps it (no link: links are shared only).
        TortoiseBots::GraphCache::GetStats().poolRefused.fetch_add(1, std::memory_order_relaxed);
        TravelNodePath& mine = Scratch().paths[{ this, node }];
        mine = path;
        return &mine;
    }
    TortoiseBots::GraphCache::WriteLock cacheWrite;
    return setPathToRaw(node, path, isLink);
}

void TravelNode::setLinkTo(TravelNode* node, float distance)
{
    if (this == node)
        return;
    if (TortoiseBots::GraphCache::InPool())
    {
        TortoiseBots::GraphCache::GetStats().poolRefused.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    TortoiseBots::GraphCache::WriteLock cacheWrite;
    auto found = paths.find(node);
    if (found == paths.end())
        setPathToRaw(node, TravelNodePath(distance));
    else
        links[node] = &found->second;
}

void TravelNode::fillRoutes(bool mapOnly)
{
    {
        TortoiseBots::GraphCache::RoutesLock routesRead(false);
        if (!routes.empty())
            return;
    }
    // The walk first (it reads links, and may breathe), then the inserts under the leaf lock.
    std::vector<TravelNode*> nodeMap = getNodeMap(false, {}, mapOnly);
    TortoiseBots::GraphCache::RoutesLock routesWrite(true);
    if (!routes.empty())
        return; // another thread filled it meanwhile
    for (auto mNode : nodeMap)
        routes[mNode] = true;
    TortoiseBots::GraphCache::GetStats().routeFills.fetch_add(1, std::memory_order_relaxed);
}

bool TravelNode::hasRouteTo(TravelNode* node, bool mapOnly)
{
    fillRoutes(mapOnly);
    TortoiseBots::GraphCache::RoutesLock routesRead(false);
    return routes.find(node) != routes.end();
}

uint32 TravelNode::getRouteSize(bool mapOnly)
{
    fillRoutes(mapOnly);
    TortoiseBots::GraphCache::RoutesLock routesRead(false);
    return routes.size();
}

void TravelNode::clearRoutes()
{
    TortoiseBots::GraphCache::RoutesLock routesWrite(true);
    routes.clear();
}

//Creates or appends the path from one node to another. Returns if the path.
TravelNodePath* TravelNode::buildPath(TravelNode* endNode, Unit* bot, bool postProcess)
{
    if (getMapId() != endNode->GetMapId())
        return nullptr;

    // A pool job never writes the shared paths (runtime/GraphCacheLock.h).
    if (TortoiseBots::GraphCache::InPool())
        return buildPathScratch(endNode, bot);

    TravelNodePath* returnNodePath;

    returnNodePath = getPathTo(endNode);

    if (returnNodePath->getComplete())
        return returnNodePath;

    // T5-W W1 (W0 row 11): from here the path is written, and getPathTo above may have inserted it (paths[] is a map).
    // W2: a route search holds the phase lock in the phase (RouteSearchScope); any other caller is reported.
    if (!t_routeSearch)
        T5_GUARD("TravelNode::buildPath write");

    // The navmesh calls run unlocked; each store takes the cache lock for the store only. The entry's address is
    // stable (unordered_map elements do not move), and only owner threads write it.
    std::vector<WorldPosition> path = returnNodePath->GetPath();
    bool canPath = BuildForwardPath(this, endNode, bot, path);

    {
        TortoiseBots::GraphCache::WriteLock cacheWrite;
        returnNodePath->setPath(path);
        returnNodePath->setComplete(canPath);
    }

    TravelNodePath* backNodePath; //Get/Build the reverse path.

    if (!endNode->hasPathTo(this))
        backNodePath = endNode->buildPath(this, bot, postProcess);
    else
        backNodePath = endNode->GetPathTo(this);

    if (!canPath)
        canPath = MergeBackPath(path, backNodePath);

    {
        TortoiseBots::GraphCache::WriteLock cacheWrite;
        returnNodePath->setPath(path);
        returnNodePath->setComplete(canPath);
    }

    if (canPath && !hasLinkTo(endNode))
        setLinkTo(endNode);

    if (!returnNodePath->GetCalculated())
    {
        // The cost walk reads only the path itself: run it on a copy, store the result.
        TravelNodePath costed = *returnNodePath;
        costed.calculateCost(!postProcess);
        TortoiseBots::GraphCache::WriteLock cacheWrite;
        *returnNodePath = costed;
    }

    return returnNodePath;
}

TravelNodePath* TravelNode::buildPathScratch(TravelNode* endNode, Unit* bot)
{
    // The shared path when it is done: the common case, a read.
    TortoiseBots::GraphCache::NoteRead();
    auto shared = paths.find(endNode);
    if (shared != paths.end() && shared->second.getComplete())
        return &shared->second;

    TravelNodePath* mine = ScratchFind(this, endNode);
    if (mine && mine->getComplete())
        return mine;
    if (!mine)
    {
        // Made before any navmesh call (a Pause lets writers in): the reverse leg below finds it and stops there.
        mine = &Scratch().paths[{ this, endNode }];
        if (shared != paths.end())
            *mine = shared->second; // copied now: the shared entry may change during a pause
    }

    std::vector<WorldPosition> path = mine->GetPath();
    bool canPath = BuildForwardPath(this, endNode, bot, path);
    mine->setPath(path);
    mine->setComplete(canPath);

    TravelNodePath* backNodePath = ScratchFind(endNode, this);
    if (!backNodePath)
    {
        auto back = endNode->paths.find(this);
        if (back == endNode->paths.end())
            backNodePath = endNode->buildPath(this, bot);
        else
            backNodePath = &back->second;
    }

    if (!canPath)
        canPath = MergeBackPath(path, backNodePath);
    mine->setPath(path);
    mine->setComplete(canPath);

    // No link and no cost: both are shared writes, left to the owner threads' searches.
    TortoiseBots::GraphCache::GetStats().scratchPaths.fetch_add(1, std::memory_order_relaxed);
    ++TortoiseBots::GraphCache::Tls().scratchBuilt;
    return mine;
}

//Generic routine to remove references to nodes.
// No WriteLock here: every caller holds m_nMapMtx unique or runs at load, so no pool job (it holds m_nMapMtx shared
// for its whole plan) can be reading these maps.
void TravelNode::removeLinkTo(TravelNode* node, bool removePaths) {

    if (node) //Unlink this specific node
    {
        if (removePaths)
            paths.erase(node);

        links.erase(node);
        routes.erase(node);
    }
    else { //Remove all references to this node.
        for (auto& other : sTravelNodeMap.GetNodes())
        {
            if (other == this)
                continue;
            other->removeLinkTo(this, removePaths);
        }
        links.clear();
        paths.clear();
        routes.clear();
    }
}

std::vector<TravelNode*> TravelNode::getNodeMap(bool importantOnly, std::vector<TravelNode*> ignoreNodes, bool mapOnly)
{
    std::vector<TravelNode*> openList;
    std::vector<TravelNode*> closeList;

    openList.push_back(this);

    uint32 i = 0;

    while (i < openList.size())
    {
        TortoiseBots::GraphCache::Breathe(); // no graph iterator is live here
        TravelNode* currentNode = openList[i];

        i++;

        if (!importantOnly || currentNode->IsImportant())
            closeList.push_back(currentNode);

        for (auto& nextPath : *currentNode->GetLinks())
        {
            TravelNode* nextNode = nextPath.first;

            if (mapOnly && nextNode->GetMapId() != getMapId())
                continue;

            if (std::find(openList.begin(), openList.end(), nextNode) != openList.end())
                continue;

            if (!ignoreNodes.empty() && std::find(ignoreNodes.begin(), ignoreNodes.end(), nextNode) != ignoreNodes.end())
                continue;

            openList.push_back(nextNode);
        }
    }

    return closeList;
}

bool TravelNode::isUselessLink(TravelNode* farNode)
{
    if (getPathTo(farNode)->getPathType() != TravelNodePathType::walk)
        return false;

    float farLength;
    TravelNodePath* farPath = nullptr;
    if (hasLinkTo(farNode))
    {
        farPath = getPathTo(farNode);
        farLength = farPath->getDistance();

        if (uint32 areaTriggerId = getAreaTriggerId()) //If area triggers are linked to a nearby exit remove all other links.
        {
            bool farIsTarget = farNode->IsAreaTriggerTarget();

            for (auto& link : *getLinks())
            {
                TravelNode* nearNode = link.first;

                if (farNode == nearNode)
                    continue;

                if (farNode->GetMapId() != nearNode->GetMapId())
                    continue;

                WorldPosition nearPos = *nearNode->getPosition();
                float nearLength = link.second->getDistance();

                if (!farIsTarget && nearNode->IsAreaTriggerTarget() && nearLength < 20.0f)
                    return true;
            }
        }
    }
    else
        farLength = getDistance(farNode);

    for (auto& link : *getLinks())
    {
        TravelNode* nearNode = link.first;
        WorldPosition nearPos = *nearNode->getPosition();
        float nearLength = link.second->getDistance();

        if (farNode == nearNode)
            continue;

        if (farNode->hasLinkTo(this) && !nearNode->hasLinkTo(this))
            continue;

        if (nearNode->GetAreaTriggerId()) //This node might get removed later, can not use it as a faster route.
            continue;

        if (nearNode->hasLinkTo(farNode))
        {
            //Is it quicker to go past second node to reach first node instead of going directly?
            if (nearLength + nearNode->linkDistanceTo(farNode) < farLength * 1.1)
                return true;

            //Does the path come across the nearby node.
            if (farPath)
                if (nearPos.closestSq(farPath->GetPath()).distance(nearPos) < INTERACTION_DISTANCE)
                    return true;
        }
        else
        {
            if (!nearNode->hasRouteTo(farNode, true))
                continue;

            if (nearNode->GetAreaTriggerId()) //This node might get removed later, can not use it as a faster route.
                continue;

            TravelNodeRoute route = sTravelNodeMap.GetRoute(nearNode, farNode, nullptr);

            if (route.isEmpty())
                continue;

            if (route.hasNode(this))
                continue;

            //Is it quicker to go past second (and multiple) nodes to reach the first node instead of going directly?
            if (nearLength + route.GetTotalDistance() < farLength * 1.1)
                return true;
        }
    }

    return false;
}

bool TravelNode::cropUselessLinks()
{
    bool hasRemoved = false;

    for (auto& firstLink : *getPaths())
    {
        TravelNode* farNode = firstLink.first;
        if (this->hasLinkTo(farNode) && this->IsUselessLink(farNode))
        {
            this->removeLinkTo(farNode, false);
            farNode->removeLinkTo(this, false);
            hasRemoved = true;

            if (sPlayerbotAIConfig.hasLog("crop.csv"))
            {
                std::ostringstream out;
                out << getName() << ",";
                out << farNode->GetName() << ",";
                WorldPosition().printWKT({ *getPosition(),*farNode->getPosition() },out,1);
                out << std::fixed;

                sPlayerbotAIConfig.log("crop.csv", out.str().c_str());
            }
        }
        if (farNode->hasLinkTo(this) && farNode->IsUselessLink(this))
        {
            farNode->removeLinkTo(this, false);
            this->removeLinkTo(farNode, false);
            hasRemoved = true;

            if (sPlayerbotAIConfig.hasLog("crop.csv"))
            {
                std::ostringstream out;
                out << getName() << ",";
                out << farNode->GetName() << ",";
                WorldPosition().printWKT({ *getPosition(),*farNode->getPosition() }, out,1);
                out << std::fixed;

                sPlayerbotAIConfig.log("crop.csv", out.str().c_str());
            }
        }
    }

    return hasRemoved;

    /*

    //vector<std::pair<TravelNode*, TravelNode*>> toRemove;
    for (auto& firstLink : getLinks())
    {


        TravelNode* firstNode = firstLink.first;
        float firstLength = firstLink.second.getDistance();
        for (auto& secondLink : getLinks())
        {
            TravelNode* secondNode = secondLink.first;
            float secondLength = secondLink.second.getDistance();

            if (firstNode == secondNode)
                continue;

            if (std::find(toRemove.begin(), toRemove.end(), [firstNode, secondNode](std::pair<TravelNode*, TravelNode*> pair) {return pair.first == firstNode || pair.first == secondNode;}) != toRemove.end())
                continue;

            if (firstNode->hasLinkTo(secondNode))
            {
                //Is it quicker to go past first node to reach second node instead of going directly?
                if (firstLength + firstNode->linkLengthTo(secondNode) < secondLength * 1.1)
                {
                    if (secondNode->hasLinkTo(this) && !firstNode->hasLinkTo(this))
                        continue;

                    toRemove.push_back(make_pair(this, secondNode));
                }
            }
            else
            {
                TravelNodeRoute route = sTravelNodeMap.GetRoute(firstNode, secondNode, false);

                if (route.isEmpty())
                    continue;

                if (route.hasNode(this))
                    continue;

                //Is it quicker to go past first (and multiple) nodes to reach the second node instead of going directly?
                if (firstLength + route.GetLength() < secondLength * 1.1)
                {
                    if (secondNode->hasLinkTo(this) && !firstNode->hasLinkTo(this))
                        continue;

                    toRemove.push_back(make_pair(this, secondNode));
                }
            }
        }

        //Reverse cleanup. This is needed when we add a node in an existing map.
        if (firstNode->hasLinkTo(this))
        {
            firstLength = firstNode->GetPathTo(this)->getDistance();

            for (auto& secondLink : firstNode->GetLinks())
            {
                TravelNode* secondNode = secondLink.first;
                float secondLength = secondLink.second.getDistance();

                if (this == secondNode)
                    continue;

                if (std::find(toRemove.begin(), toRemove.end(), [firstNode, secondNode](std::pair<TravelNode*, TravelNode*> pair) {return pair.first == firstNode || pair.first == secondNode; }) != toRemove.end())
                    continue;

                if (firstNode->hasLinkTo(secondNode))
                {
                    //Is it quicker to go past first node to reach second node instead of going directly?
                    if (firstLength + firstNode->linkLengthTo(secondNode) < secondLength * 1.1)
                    {
                        if (secondNode->hasLinkTo(this) && !firstNode->hasLinkTo(this))
                            continue;

                        toRemove.push_back(make_pair(this, secondNode));
                    }
                }
                else
                {
                    TravelNodeRoute route = sTravelNodeMap.GetRoute(firstNode, secondNode, false);

                    if (route.isEmpty())
                        continue;

                    if (route.hasNode(this))
                        continue;

                    //Is it quicker to go past first (and multiple) nodes to reach the second node instead of going directly?
                    if (firstLength + route.GetLength() < secondLength * 1.1)
                    {
                        if (secondNode->hasLinkTo(this) && !firstNode->hasLinkTo(this))
                            continue;

                        toRemove.push_back(make_pair(this, secondNode));
                    }
                }
            }
        }

    }

    for (auto& nodePair : toRemove)
        nodePair.first->unlinkNode(nodePair.second, false);
        */
}

bool TravelNode::isEqual(TravelNode* compareNode)
{
    if (!hasLinkTo(compareNode))
        return false;

    if (!compareNode->hasLinkTo(this))
        return false;

    for (auto& node : sTravelNodeMap.GetNodes())
    {
        if (node == this || node == compareNode)
            continue;

        if (node->hasLinkTo(this) != node->hasLinkTo(compareNode))
            return false;

        if (hasLinkTo(node) != compareNode->hasLinkTo(node))
            return false;
    }

    return true;
}

void TravelNode::print(bool printFailed)
{
    WorldPosition* startPosition = getPosition();

    uint32 mapSize = getNodeMap(true).size();

    std::ostringstream out;
    std::string name = getName();
    name.erase(remove(name.begin(), name.end(), '\"'), name.end());
    out << name.c_str() << ",";
    out << std::fixed << std::setprecision(2);
    point.printWKT(out);
    out << getZ() << ",";
    out << getO() << ",";
    out << (isImportant() ? 1 : 0) << ",";
    out << mapSize;

    sPlayerbotAIConfig.log("travelNodes.csv", out.str().c_str());

    std::vector<WorldPosition> ppath;

    for (auto& endNode : sTravelNodeMap.GetNodes())
    {
        if (endNode == this)
            continue;

        if (!hasPathTo(endNode))
            continue;

        TravelNodePath* path = getPathTo(endNode);

        if (!hasLinkTo(endNode) && urand(0, 20) && !printFailed)
            continue;

        ppath = path->GetPath();

        if (ppath.size() < 2 && hasLinkTo(endNode))
        {
            ppath.push_back(point);
            ppath.push_back(*endNode->getPosition());
        }

        if (ppath.size() > 1)
        {
            std::ostringstream out;

            uint32 pathType = 1;
            if (!hasLinkTo(endNode) && !path->getComplete())
                pathType = 0;
            else if (path->getPathType() == TravelNodePathType::transport)
                pathType = 2;
            else if (path->getPathType() == TravelNodePathType::areaTrigger && getMapId() == endNode->GetMapId())
                pathType = 3;
            else if (path->getPathType() == TravelNodePathType::areaTrigger)
                pathType = 4;
            else if (path->getPathType() == TravelNodePathType::flightPath)
                pathType = 5;
            else if (!hasLinkTo(endNode))
                pathType = 6;
            else if (path->getPathType() == TravelNodePathType::staticPortal)
                pathType = 7;

            out << pathType << ",";
            out << std::fixed << std::setprecision(2);
            point.printWKT(ppath, out, 1);
            out << path->getPathObject() << ",";
            out << path->getDistance() << ",";
            out << path->GetCost() << ",";
            out << (path->getComplete() ? 0 : 1) << ",";
            out << std::to_string(path->GetMaxLevelCreature()[0])<< ",";
            out << std::to_string(path->GetMaxLevelCreature()[1]) << ",";
            out << std::to_string(path->GetMaxLevelCreature()[2]) << ",";

            name = getName();
            name.erase(remove(name.begin(), name.end(), '\"'), name.end());
            out << name.c_str() << ",";

            name = endNode->GetName();
            name.erase(remove(name.begin(), name.end(), '\"'), name.end());
            out << name.c_str();

            sPlayerbotAIConfig.log("travelPaths.csv", out.str().c_str());
        }
    }
}

bool TravelPath::cutTo(PathNodePoint point, bool including)
{
    auto it = std::find(fullPath.begin(), fullPath.end(), point);

    if (it != fullPath.end())
    {
        auto cutIt = including ? std::next(it) : it;

        if (cutIt != fullPath.begin())
            if (std::prev(cutIt)->type == PathNodeType::NODE_FLIGHTPATH)
                MANGOS_ASSERT(cutIt->type != PathNodeType::NODE_FLIGHTPATH || cutIt->entry != std::prev(cutIt)->entry);


        fullPath.erase(fullPath.begin(), cutIt);
        return true;
    }

    return false;
}

//Attempts to move ahead of the path.
void TravelPath::makeShortCut(WorldPosition startPos, float maxDist, Unit* bot)
{
    if (getPath().empty())
        return;

    float maxDistSq = maxDist * maxDist;
    float minDist = -1;
    float totalDist = fullPath.begin()->point.sqDistance(startPos);
    std::vector<PathNodePoint> newPath;
    WorldPosition firstNode;

    for (auto& p : fullPath) //cycle over the full path
    {
        //if (p.point.GetMapId() != startPos.GetMapId())
        //    continue;

        if (p.point.GetMapId() == startPos.GetMapId() && p.isWalkable())
        {
            float curDist = p.point.sqDistance(startPos);

            if (&p != &fullPath.front())
                totalDist += p.point.sqDistance(std::prev(&p)->point);

            if (curDist < sPlayerbotAIConfig.tooCloseDistance * sPlayerbotAIConfig.tooCloseDistance) //We are on the path. This is a good starting point
            {
                minDist = curDist;
                totalDist = curDist;
                newPath.clear();
            }

            if (p.type != PathNodeType::NODE_PREPATH) //Only look at the part after the first node and in the same map.
            {
                if (!firstNode)
                    firstNode = p.point;

                if (minDist == -1 || curDist < minDist || (curDist < maxDistSq && curDist < totalDist / 2)) //Start building from the last closest point or a point that is close but far on the path.
                {
                    minDist = curDist;
                    totalDist = curDist;
                    newPath.clear();
                }
            }
        }

        newPath.push_back(p);
    }

    if (newPath.empty() || minDist > maxDistSq || newPath.front().point.GetMapId() != startPos.GetMapId())
    {
        clear();
        return;
    }

    WorldPosition beginPos = newPath.begin()->point;

    //The old path seems to be the best.
    if (newPath.front() == fullPath.front() || beginPos.distance(firstNode) < sPlayerbotAIConfig.tooCloseDistance)
        return;

    //We are (nearly) on the new path. Just follow the rest.
    if (beginPos.distance(startPos) < sPlayerbotAIConfig.tooCloseDistance)
    {
        fullPath = newPath;
        return;
    }

    // The route is walked as one spline from the bot's position, so a join
    // point with no real path to it would be reached in a straight line.
    // Drop the route instead; the caller plans a new one.
    std::vector<WorldPosition> toPath = startPos.GetPathTo(beginPos, bot);
    if (!beginPos.isPathTo(toPath, 3.0f, 5.0f))
    {
        clear();
        return;
    }

    //Move to the new path and continue.
    fullPath.clear();
    addPath(toPath);
    addPath(newPath);

    return;
}

bool TravelPath::shouldMoveToNextPoint(WorldPosition startPos, std::vector<PathNodePoint>::iterator beg, std::vector<PathNodePoint>::iterator ed, std::vector<PathNodePoint>::iterator p, float& moveDist, float maxDist)
{
    if (p == ed) //We are the end. Stop now.
        return false;

    auto nextP = std::next(p);

    // Fix assertion fail due to nextP to be invalidate
    if (nextP == ed) //We are the end. Stop now.
        return false;

    //We are moving to a area trigger node and want to move to the next teleport node.
    if (p->type == PathNodeType::NODE_AREA_TRIGGER && nextP->type == PathNodeType::NODE_AREA_TRIGGER && p->entry == nextP->entry)
    {
        return false; //Move to teleport and activate area trigger.
    }

    //We are moving to a area trigger node and want to move to the next teleport node.
    if (p->type == PathNodeType::NODE_STATIC_PORTAL && nextP->type == PathNodeType::NODE_STATIC_PORTAL && p->entry == nextP->entry)
    {
        return false; //Move to teleport and activate area trigger.
    }

    //We are using a hearthstone.
    if (p->type == PathNodeType::NODE_TELEPORT && nextP->type == PathNodeType::NODE_TELEPORT && p->entry == nextP->entry)
    {
        return false; //Use the teleport
    }

    //We are almost at a transport node. Move to the node before this.
    if (nextP->type == PathNodeType::NODE_TRANSPORT && nextP->entry)
    {
        return false;
    }

    //We are moving to a transport node.
    if (p->type == PathNodeType::NODE_TRANSPORT && p->entry)
    {
        if (nextP->type != PathNodeType::NODE_TRANSPORT && p != beg && std::prev(p)->type != PathNodeType::NODE_TRANSPORT) //We are not using the transport. Skip it.
            return true;

        return false; //Teleport to exit of transport.
    }

    //We are moving to a flightpath and want to fly.
    if (p->type == PathNodeType::NODE_FLIGHTPATH && nextP->type == PathNodeType::NODE_FLIGHTPATH)
    {
        return false;
    }

    float nextMove = p->point.distance(nextP->point);

    if (p->point.GetMapId() != startPos.GetMapId() || ((moveDist + nextMove > maxDist || startPos.distance(nextP->point) > maxDist) && moveDist > 0))
    {
        return false;
    }

    moveDist += nextMove;

    return true;
}

//Next position to move to
std::vector<PathNodePoint>::iterator TravelPath::getNextPoint(WorldPosition startPos, float maxDist, bool onTransport)
{
    float minDist = FLT_MAX;
    auto startP = fullPath.begin();

    if (!onTransport)
    {
        //Get the closest point on the path to start from.
        for (auto p = startP; p != fullPath.end(); p++)
        {
            if (p->point.GetMapId() != startPos.GetMapId())
                continue;

            float curDist = p->point.distance(startPos);

            if (!p->IsWalkable())
                continue;

            if (curDist <= minDist)
            {
                minDist = curDist;
                startP = p;
            }
        }
    }

    if (startP == fullPath.end())
        return startP;

    float moveDist = startP->point.distance(startPos);

    //Move as far as we are allowed
    for (auto p = startP; p != fullPath.end(); p++)
    {
        if (shouldMoveToNextPoint(startPos, fullPath.begin(), fullPath.end(), p, moveDist, maxDist))
            continue;

        startP = p;

        break;
    }

    if (startP == fullPath.end() || !startP->IsWalkable())
        return startP;

    auto nextP = std::next(startP);

    if (nextP == fullPath.end())
        return startP;

    //If startPos is between startP and nextP we want to move to NextP instead.
    float project = startPos.projectOnSegment(startP->point, nextP->point);
    if (project > 0.0f && project < 1.0f)
        return nextP;

    return startP;
}

bool TravelPath::UpcommingSpecialMovement(WorldPosition startPos, float maxDist, bool onTransport)
{
    if (getPath().empty())
        return false;

    auto startP = getNextPoint(startPos, maxDist, onTransport);

    auto prevP = startP, nextP = startP;
    if (startP != fullPath.begin())
        prevP = std::prev(prevP);
    if (std::next(nextP) != fullPath.end())
        nextP = std::next(nextP);

    //We are moving towards a teleport. Move to portal an activate area trigger
    if (startP->type == PathNodeType::NODE_AREA_TRIGGER)
    {
        if (startP->entry) //For area triggers we need to be close enough to trigger it's activation.
        {
            AreaTriggerEntry const* atEntry = sAreaTriggerStore.LookupEntry(startP->entry);
            if (!atEntry)
                return false;

            AreaTrigger const* at = sObjectMgr.GetAreaTrigger(startP->entry);
            if (!at)
                return false;

            if(!IsPointInAreaTriggerZone(atEntry, startPos.GetMapId(), startPos.getX(), startPos.getY(), startPos.getZ(), 0.5f))
                return false;
        }

        cutTo(*startP, false);

        return true;
    }

    //We are moving towards a static portal. Move to portal and use it.
    if (startP->type == PathNodeType::NODE_STATIC_PORTAL && startPos.distance(startP->point) < INTERACTION_DISTANCE)
    {
        cutTo(*startP, false);

        return true;
    }

    //We are at the cast point of a hearthstone/teleport pair: keep it as the front so
    //HandleSpecialMovement sees the landing point next. Cutting to nextP here left the
    //landing point first and every tick declined the leg (live: mages stepping 50 yd per
    //10 s toward the far side of an 11,000 yd teleport route).
    if (startP->type == PathNodeType::NODE_TELEPORT && nextP->type == PathNodeType::NODE_TELEPORT && startP->entry == nextP->entry)
    {
        cutTo(*startP, false);
        return true;
    }

    //We are using a hearthstone
    if (nextP->type == PathNodeType::NODE_TELEPORT)
    {
        cutTo(*nextP, false);
        return true;
    }

    //We are moving towards a flight path. Move to flight master and activate flight path.
    if (startP->type == PathNodeType::NODE_FLIGHTPATH && startPos.distance(startP->point) < INTERACTION_DISTANCE)
    {
        cutTo(*startP, false);
        return true;
    }

    //Walk on / teleport to transport.
    if (sPlayerbotAIConfig.transportTeleportType < 2 && startP->type == PathNodeType::NODE_TRANSPORT)
    {
        uint32 entry = nextP->entry;

        if (!onTransport)
        {
            cutTo(*prevP, false); //Previous point = dock, startP = where transport will stop.
            return true;
        }

        for (auto p = startP; p != fullPath.end(); p++) //Move along the transport path to the end of the boat ride.
        {
            if (p->type != PathNodeType::NODE_TRANSPORT || (p->entry && p->entry != entry))
            {
                cutTo(*p, false); //PrevP = where transport will stop, startP = dock where we want to walk to.
                return true;
            }

            prevP = p;
        }
    }

    //Teleport to end of transport.
    if (sPlayerbotAIConfig.transportTeleportType == 2 && nextP->type == PathNodeType::NODE_TRANSPORT)
    {
        for (auto p = startP + 1; p != fullPath.end(); p++) //Move along the transport path to the end of the boat ride.
        {
            if (p->type != PathNodeType::NODE_TRANSPORT)
            {
                cutTo(*prevP, false); //PrevP = where transport will stop, startP = dock where we want to walk to.
                return true;
            }
        }
    }

    return false;
}

void TravelPath::ClipPath(PlayerbotAI* ai, Unit* mover, bool ignoreEnemyTargets, PackHoldResult* packHold)
{
    auto startP = getNextPoint(mover, 0.0f, false);

    cutTo(*startP, false);

    if (startP == fullPath.end())
        return;

    AiObjectContext* context = ai->GetAiObjectContext();
    std::list<ObjectGuid> targets;
    if (!ai->IsStateActive(BotState::BOT_STATE_COMBAT) && !ai->GetBot()->IsDead() && !ignoreEnemyTargets)
        targets = AI_VALUE_LAZY(std::list<ObjectGuid>, "possible attack targets");

    std::list<HazardPosition> hazards = AI_VALUE(std::list<HazardPosition>, "hazards");

    auto endP = fullPath.end();
    auto prevP = fullPath.begin();

    for (auto p = fullPath.begin(); p != fullPath.end(); p++)
    {
        for (auto& targetGuid : targets)
        {
            if (!targetGuid.IsCreature())
                continue;

            Unit* unit = ai->GetUnit(targetGuid);
            if (!unit || unit->IsDead())
                continue;

            if (unit->GetLevel() > mover->GetLevel() + 5)
                continue;

            float range = unit->GetCombatReach(mover, false, 0.0f);
            if (WorldPosition(unit).sqDistance(p->point) > range * range)
                continue;

            if (!unit->IsHostileTo(mover) || !unit->IsWithinLOSInMap(mover))
                continue;

            endP = p;
            break;
        }

        if (endP != fullPath.end())
            break;

        for (const HazardPosition& hazard : hazards)
        {
            const WorldPosition& hazardPosition = hazard.first;
            const float hazardRange = hazard.second;
            const float distance = p->point.sqDistance(hazardPosition);
            if (distance <= hazardRange * hazardRange)
            {

                endP = p;
                break;
            }
        }

        if (endP != fullPath.end())
            break;

        if (p->point.sqDistance(fullPath.begin()->point) > sPlayerbotAIConfig.reactDistance * sPlayerbotAIConfig.reactDistance)
            endP = p;
        else if (!p->IsWalkable())
            endP = p;
        else if (prevP != fullPath.begin() && p->point.sqDistance(prevP->point) > 125)
        {
            // Navmesh legs regularly space waypoints wider than ~11 yd; only a gap
            // after the window start means a broken route. The first hop may simply
            // start sparse, and cutting there left a single point that the dispatch
            // below could not launch.
            endP = prevP;
        }


        if (endP != fullPath.end())
            break;



        prevP = p;
    }

    if (endP != fullPath.end())
        fullPath.erase(std::next(endP), fullPath.end());

    if (packHold)
        ClipBeforePack(ai, mover, ignoreEnemyTargets, *packHold);
}

// Dungeon "hold before a pack" follow (AiPlayerbot.DungeonFollowHoldBeforePacks):
// end the route just outside the aggro radius (Creature::GetAttackDistance) of the
// first unpulled hostile creature it passes. The melee-reach clip above only stops
// a bot once it is already in the pack. Reads the cached "possible targets" list
// (recalculated at most once a second by its own cache; the pull and step-out code
// read the same list), so this adds no grid search of its own.
void TravelPath::ClipBeforePack(PlayerbotAI* ai, Unit* mover, bool ignoreEnemyTargets, PackHoldResult& packHold)
{
    bool const reuseTargets = packHold.reuseTargets;
    packHold = PackHoldResult();
    packHold.reuseTargets = reuseTargets;

    if (fullPath.empty() || ignoreEnemyTargets || !mover->IsAlive())
        return;

    if (ai->IsStateActive(BotState::BOT_STATE_COMBAT) || mover->IsInCombat())
        return;

    AiObjectContext* context = ai->GetAiObjectContext();
    // Standing at a hold point the resume check only needs the cached GUIDs
    // (dead, gone or pulled shows on the units themselves); refresh the list
    // only while walking, where a new pack can come into sight.
    std::list<ObjectGuid> nearby = reuseTargets ? AI_VALUE_LAZY(std::list<ObjectGuid>, "possible targets")
                                                : AI_VALUE(std::list<ObjectGuid>, "possible targets");
    if (nearby.empty())
        return;

    std::vector<FollowHoldPack> packs;
    std::vector<ObjectGuid> packGuids;
    for (ObjectGuid const& guid : nearby)
    {
        if (!guid.IsCreature())
            continue;

        Unit* unit = ai->GetUnit(guid);
        Creature* creature = unit ? unit->ToCreature() : nullptr;
        if (!creature || !creature->IsAlive())
            continue;

        // Already fighting someone (the leader's own fight, a pet, an escort,
        // another member: the gate keeps the bot out of combat). Not held for: in a
        // dungeon such a creature also pulls a passer-by, but that fight is
        // already on and the bot joining it is acceptable.
        if (creature->IsInCombat() || creature->GetVictim())
            continue;

        if (!creature->IsHostileTo(mover) || !creature->CanInitiateAttack())
            continue;

        float const radius = creature->GetAttackDistance(mover);
        if (radius <= 0.0f)
            continue;

        // Core vertical gate: GetDistanceZ(who) > CREATURE_Z_ATTACK_RANGE, where
        // GetDistanceZ subtracts both bounding radii, so the band is 3 yd plus both.
        float const zRange = creature->CanFly() ? 0.0f :
            kDungeonFollowHoldZRangeYd + creature->GetObjectBoundingRadius() + mover->GetObjectBoundingRadius();
        packs.push_back(FollowHoldPack{ creature->GetPositionX(), creature->GetPositionY(), creature->GetPositionZ(),
            radius, zRange });
        packGuids.push_back(guid);
    }

    if (packs.empty())
        return;

    // route[0] is where the bot stands; route[k] is fullPath[k - 1]. Only the
    // walkable part counts (the clip above already ends the route at the first
    // special node).
    std::vector<FollowHoldPoint> route;
    route.reserve(fullPath.size() + 1);
    route.push_back(FollowHoldPoint{ mover->GetPositionX(), mover->GetPositionY(), mover->GetPositionZ() });
    for (PathNodePoint const& p : fullPath)
    {
        if (!p.IsWalkable())
            break;
        route.push_back(FollowHoldPoint{ p.point.getX(), p.point.getY(), p.point.getZ() });
    }

    FollowHoldResult const hold = FindFollowHoldPoint(route.data(), route.size(), packs.data(), packs.size(),
        kDungeonFollowHoldMarginYd);
    if (!hold.hold)
        return;

    WorldPosition const holdPoint(mover->GetMapId(), hold.point.x, hold.point.y, hold.point.z);

    packHold.hold = true;
    packHold.pack = packGuids[hold.pack];
    packHold.point = holdPoint;

    // Keep the points before the hold segment, then end on the hold point.
    // Already standing on it: leave nothing to walk.
    fullPath.erase(fullPath.begin() + hold.segment, fullPath.end());
    if (hold.segment == 0 && WorldPosition(mover).distance(holdPoint) < 1.0f)
        return;

    // The hold point can coincide with the last kept waypoint (the route turns
    // into the radius right there); a repeated point is not a step.
    if (!fullPath.empty() && fullPath.back().point.distance(holdPoint) < 0.5f)
        return;

    fullPath.push_back(PathNodePoint{ holdPoint, PathNodeType::NODE_PATH, 0 });
}

std::ostringstream TravelPath::print()
{
    std::ostringstream out;

    out << sPlayerbotAIConfig.GetTimestampStr();
    out << "+00," << "1,";
    out << std::fixed;

    WorldPosition().printWKT(getPointPath(), out, 1);

    return out;
}

float TravelNodeRoute::getTotalDistance()
{
    float totalLength = 0;
    for (size_t i = 1; i < nodes.size(); i++)
    {
        totalLength += nodes[i - 1]->linkDistanceTo(nodes[i]);
    }

    return totalLength;
}

TravelPath TravelNodeRoute::buildPath(std::vector<WorldPosition> pathToStart, std::vector<WorldPosition> pathToEnd, Unit* bot)
{
    static uint16_t profSlot = 0;
    ai::turnprof::SectionScope profSection(profSlot, "route build path");

    TravelPath travelPath;

    Unit* botForPath = bot;

    if (!pathToStart.empty()) //From start position to start of path.
    {
        travelPath.addPath(pathToStart, PathNodeType::NODE_PREPATH);
    }

    TravelNode* prevNode = nullptr;
    for (auto& node : nodes)
    {
        if (prevNode)
        {
            TravelNodePath* nodePath = nullptr;
            if (prevNode->hasPathTo(node))  //Get the path to the next node if it exists.
                nodePath = prevNode->GetPathTo(node);

            if (!nodePath || !nodePath->getComplete()) //Build the path to the next node if it doesn't exist.
            {
                if (!prevNode->IsTransport())
                    nodePath = prevNode->buildPath(node, botForPath);
                else //For transports we have no proper path since the node is in air/water. Instead we build a reverse path and follow that.
                {
                    node->buildPath(prevNode, botForPath); //Reverse build to get proper path.
                    nodePath = prevNode->GetPathTo(node);
                }
            }

            TravelNodePath returnNodePath;

            if (!nodePath || !nodePath->getComplete()) //It looks like we can't properly path to our node. Make a temporary reverse path and see if that works instead.
            {
                returnNodePath = *node->buildPath(prevNode, botForPath); //Build reverse path and save it to a temporary variable.
                std::vector<WorldPosition> path = returnNodePath.GetPath();
                reverse(path.begin(), path.end()); //Reverse the path
                returnNodePath.setPath(path);
                nodePath = &returnNodePath;
            }

            if (!nodePath || !nodePath->getComplete()) //If we can not build a path just try to move to the node.
            {
                travelPath.addPoint(*prevNode->getPosition(), PathNodeType::NODE_NODE);
            }
            else if (nodePath->getPathType() == TravelNodePathType::areaTrigger) //Teleport to next node.
            {
                travelPath.addPoint(*prevNode->getPosition(), PathNodeType::NODE_AREA_TRIGGER, nodePath->getPathObject()); //Entry point
                travelPath.addPoint(*node->getPosition(), PathNodeType::NODE_AREA_TRIGGER, nodePath->getPathObject());     //Exit point
            }
            else if (nodePath->getPathType() == TravelNodePathType::staticPortal) //Teleport to next node.
            {
                travelPath.addPoint(*prevNode->getPosition(), PathNodeType::NODE_STATIC_PORTAL, nodePath->getPathObject()); //Entry point
                travelPath.addPoint(*node->getPosition(), PathNodeType::NODE_STATIC_PORTAL, nodePath->getPathObject());     //Exit point
            }
            else if (nodePath->getPathType() == TravelNodePathType::transport) //Move onto transport
            {
                travelPath.addPath(nodePath->GetPath(), PathNodeType::NODE_TRANSPORT, nodePath->getPathObject());
                //travelPath.addPoint(*prevNode->getPosition(), PathNodeType::NODE_TRANSPORT, nodePath->getPathObject()); //Departure point
                //travelPath.addPoint(*node->getPosition(), PathNodeType::NODE_TRANSPORT, nodePath->getPathObject());     //Arrival point
            }
            else if (nodePath->getPathType() == TravelNodePathType::flightPath) //Use the flightpath
            {
                travelPath.addPath(nodePath->GetPath(), PathNodeType::NODE_FLIGHTPATH, nodePath->getPathObject());
                //travelPath.addPoint(*prevNode->getPosition(), PathNodeType::NODE_FLIGHTPATH, nodePath->getPathObject()); //Departure point
                //travelPath.addPoint(*node->getPosition(), PathNodeType::NODE_FLIGHTPATH, nodePath->getPathObject());     //Arrival point
            }
            else if (nodePath->getPathType() == TravelNodePathType::teleportSpell)
            {
                travelPath.addPoint(*prevNode->getPosition(), PathNodeType::NODE_TELEPORT, nodePath->getPathObject());
                travelPath.addPoint(*node->getPosition(), PathNodeType::NODE_TELEPORT, nodePath->getPathObject());
            }
            else
            {
                std::vector<WorldPosition> path = nodePath->GetPath();

                if (path.size() > 1 && node != nodes.back()) //Remove the last point since that will also be the start of the next path.
                    path.pop_back();

                if (path.size() > 1 && prevNode->IsPortal() && nodePath->getPathType() != TravelNodePathType::areaTrigger) //Do not move to the area trigger if we don't plan to take the portal.
                    path.erase(path.begin());

                if (path.size() > 1 && prevNode->IsTransport() && nodePath->getPathType() != TravelNodePathType::transport) //Do not move to the transport if we aren't going to take it.
                    path.erase(path.begin());

                travelPath.addPath(path, PathNodeType::NODE_PATH);
            }
        }
        prevNode = node;
    }

    if (!pathToEnd.empty())
    {
        travelPath.addPath(pathToEnd, PathNodeType::NODE_PATH);
    }

    return travelPath;
}

std::ostringstream TravelNodeRoute::print()
{
    std::ostringstream out;

    out << sPlayerbotAIConfig.GetTimestampStr();
    out << "+00" << ",0," << "\"LINESTRING(";

    for (auto& node : nodes)
    {
        out << std::fixed << node->getPosition()->GetDisplayX() << " " << node->getPosition()->GetDisplayY() << ",";
    }

    out << ")\"";

    return out;
}

TravelNodeMap::TravelNodeMap(TravelNodeMap* baseMap)
{
    TravelNode* newNode;

    baseMap->m_nMapMtx.lock_shared();

    for (auto& node : baseMap->GetNodes())
    {
        addNode(*node->getPosition(), node->GetName(), node->IsImportant(), true, node->IsTransport(), node->GetTransportId());
    }

    for (auto& node : baseMap->GetNodes())
    {
        newNode = getNode(node);

        for (auto& path : *node->GetPaths())
        {
            TravelNode* endNode = getNode(path.first);

            newNode->setPathTo(endNode, path.second);
        }
    }

    baseMap->m_nMapMtx.unlock_shared();
}

TravelNode* TravelNodeMap::addNode(WorldPosition pos, std::string preferedName, bool isImportant, bool checkDuplicate, bool transport, uint32 transportId)
{
    TravelNode* newNode;

    if (checkDuplicate)
    {
        newNode = getNode(pos, nullptr, 5.0f);
        if (newNode)
            return newNode;
    }

    std::string finalName = preferedName;

    if (!isImportant)
    {
        std::regex last_num("[[:digit:]]+$");
        finalName = std::regex_replace(finalName, last_num, "");
        uint32 nameCount = 1;

        for (auto& node : getNodes(pos))
        {
            if (node->GetName().find(preferedName + std::to_string(nameCount)) != std::string::npos)
                nameCount++;
        }

        if(nameCount)
            finalName += std::to_string(nameCount);
    }

    newNode = new TravelNode(pos, finalName, isImportant);

    m_nodes.push_back(newNode);
    m_map_nodes[pos.GetMapId()].push_back(newNode);

    return newNode;
}

void TravelNodeMap::removeNode(TravelNode* node)
{
    if (!node || std::find(m_nodes.begin(), m_nodes.end(), node) == m_nodes.end())
        return;

    node->removeLinkTo(NULL, true);

    uint32 mapId = node->GetMapId();

    for (auto& tnode : m_map_nodes[mapId])
    {
        if (tnode == node)
        {
            delete tnode;
            tnode = nullptr;
        }
    }

    for (auto& tnode : m_nodes)
    {
        if (tnode == node)
        {
            tnode = nullptr;
        }
    }

    m_nodes.erase(std::remove(m_nodes.begin(), m_nodes.end(), nullptr), m_nodes.end());
    m_map_nodes[mapId].erase(std::remove(m_map_nodes[mapId].begin(), m_map_nodes[mapId].end(), nullptr), m_map_nodes[mapId].end());
}

void TravelNodeMap::fullLinkNode(TravelNode* startNode, Unit* bot)
{
    WorldPosition* startPosition = startNode->getPosition();
    std::vector<TravelNode*> linkNodes = getNodes(*startPosition);

    for (auto& endNode : linkNodes)
    {
        if (endNode == startNode)
            continue;

        if (startNode->hasLinkTo(endNode))
            continue;

        startNode->buildPath(endNode, bot);
        endNode->buildPath(startNode, bot);
    }

    startNode->setLinked(true);
}

std::vector<TravelNode*> TravelNodeMap::getNodes(WorldPosition pos, float range, uint32 transportEntry)
{
    // Score each candidate once, then sort by the cached key. The old code
    // re-ran the portal-aware distance() (with a vector alloc per call) on
    // every comparison: O(n log n) portal-table walks instead of O(n).
    std::vector<std::pair<TravelNode*, float>> scored;
    std::vector<TravelNode*> const& mapNodes = MapNodes(pos.GetMapId()); // W2: find, no insert
    scored.reserve(mapNodes.size());
    for (auto& node : mapNodes)
    {
        if (transportEntry && node->GetTransportId() != transportEntry)
            continue;

        float dist = node->getDistance(pos);

        if (range >= 0 && dist > range)
            continue;

        scored.emplace_back(node, dist * dist);
    }

    std::sort(scored.begin(), scored.end(), [](auto& i, auto& j) { return i.second < j.second; });

    std::vector<TravelNode*> retVec;
    retVec.reserve(scored.size());
    for (auto& [node, dist] : scored)
        retVec.push_back(node);

    return retVec;
}

// Not from a pool job (AsyncMovePlan): reads the live bot (IsInWorld) with no snapshot check.
TravelNode* TravelNodeMap::getNode(WorldPosition pos, std::vector<WorldPosition>& ppath, Unit* bot, float range)
{
    if (bot && !bot->IsInWorld())
        return NULL;

    uint32 c = 0;

    std::vector<TravelNode*> nodes = sTravelNodeMap.GetNodes(pos, range);
    for (auto& node : nodes)
    {
        if (!bot || pos.canPathTo(*node->getPosition(), bot))
            return node;

        c++;

        if (c > 5) //Max 5 attempts
            break;
    }

    return NULL;
}

TravelNodeRoute TravelNodeMap::getRoute(TravelNode* start, TravelNode* goal, Unit* unit, std::unordered_set<TravelNode*>* reached)
{
    T4_SERIAL(); // T5-W W2: in the parallel phase, one route search at a time (RouteSearchScope)
    RouteSearchScope routeSearch;
    static uint16_t profSlot = 0;
    ai::turnprof::SectionScope profSection(profSlot, "route node search");
    // Turn profile: how a node search ends (empty scopes, only the call counts mean anything).
    // 906 of 1099 failed route plans were "no link" in the run of 2026-12-14 07:58; these
    // lines say which of the three ways out it is.
    static uint16_t profEndSlots[4] = { 0, 0, 0, 0 };
    static char const* const profEndNames[4] = { "count node search same node", "count node search not connected",
        "count node search found", "count node search exhausted" };

    // A plan that holds a snapshot of this bot reads it instead of the live bot (TravelPlanSnapshot).
    TravelPlanSnapshot const* const snap = TravelPlanSnapshot::For(unit);

    float unitSpeed = snap ? snap->runSpeed : unit ? unit->GetSpeed(MOVE_RUN) : 7.0f;

    if (start == goal)
    {
        {
            ai::turnprof::SectionScope profCount(profEndSlots[0], profEndNames[0]);
        }
        return TravelNodeRoute();
    }

    if(!start->hasRouteTo(goal))
    {
        {
            ai::turnprof::SectionScope profCount(profEndSlots[1], profEndNames[1]);
        }
        return TravelNodeRoute();
    }

    //Basic A* algoritm
    std::unordered_map<TravelNode*, TravelNodeStub> m_stubs;

    TravelNodeStub* startStub = &m_stubs.insert(std::make_pair(start, TravelNodeStub(start))).first->second;

    TravelNodeStub* currentNode, * childNode;

    float f, g, h;

    // Open list: min-heap of (f at push time, stub), smallest f popped first.
    // Keys are copied into the entry, so a stub whose f improves later gets
    // a new entry and the old one stays valid heap data until it pops and is
    // skipped as stale (its stored f no longer matches the stub).
    typedef std::pair<float, TravelNodeStub*> OpenEntry;
    std::vector<OpenEntry> open;
    auto const openLess = [](OpenEntry const& i, OpenEntry const& j)
    {
        if (i.first != j.first)
            return i.first > j.first;
        return std::less<TravelNodeStub*>()(j.second, i.second); // deterministic tie-break
    };

    std::vector<TravelNode*> portNodes;

    // Everything the edge costs need to know about the bot, resolved once for
    // the whole search instead of on every edge.
    TravelCostContext costContext(unit);
    Player* bot = costContext.bot; // nullptr for a snapshot plan: read snap instead
    bool const isPlayer = costContext.isPlayer;

    // A portal from the start node (hearthstone or a teleport spell) into the open list.
    auto const pushPortal = [&](TravelNode* homeNode, uint32 spellId, float portalG)
    {
        PortalNode* portNode = new PortalNode(start);
        portNode->SetPortal(start, homeNode, spellId);

        childNode = &m_stubs.insert(std::make_pair(portNode, TravelNodeStub(portNode))).first->second;

        childNode->m_g = portalG;
        childNode->m_h = childNode->dataNode->fDist(goal) / unitSpeed;
        childNode->m_f = childNode->m_g + childNode->m_h;

        open.emplace_back(childNode->m_f, childNode);
        std::push_heap(open.begin(), open.end(), openLess);
        childNode->open = true;
        portNodes.push_back(portNode);
    };

    // Parties share the route preference of their leader.
    uint32 routeSeed = 0;
    if (snap)
        routeSeed = snap->routeSeed;
    else if (bot)
    {
        routeSeed = bot->GetGUIDLow();
        if (Group* group = bot->GetGroup())
            routeSeed = group->GetLeaderGuid().GetCounter();
    }

    if (snap)
    {
        // The same start as below, from what TravelPlanSnapshot::Take read.
        startStub->currentGold = snap->startGold;

        if (snap->hasAi && snap->hearthUsable)
        {
            TravelNode* homeNode = sTravelNodeMap.GetNode(snap->homeBind, nullptr, 50.0f);
            if (homeNode)
                pushPortal(homeNode, 8690, std::max((uint32)2, (10 - snap->deathCount) * MINUTE)); //If we can walk there in 10 minutes, walk instead.
        }

        for (auto spellId : snap->teleSpells)
        {
            WorldPosition telePos(sSpellMgr.GetSpellTargetPosition(spellId));

            TravelNode* homeNode = sTravelNodeMap.GetNode(telePos, nullptr, 10.0f);

            if (!homeNode)
                continue;

            pushPortal(homeNode, spellId, MINUTE); //If we can walk there in a minute. Walk instead.
        }
    }
    else if (bot)
    {
        PlayerbotAI* ai = costContext.ai;
        if (ai)
        {
            AiObjectContext* context = ai->GetAiObjectContext();

            if (ai->HasCheat(BotCheatMask::gold))
                startStub->currentGold = 10000000;
            else {
                startStub->currentGold = 9999999;
                for (ObjectGuid guid : AI_VALUE(std::list<ObjectGuid>, "group members"))
                {
                    Player* player = sObjectMgr.GetPlayer(guid);

                    if (!player)
                        continue;

                    if (!ai->IsGroupLeader() && player != bot)
                        continue;

                    if (!ai->IsSafe(player))
                    {
                        startStub->currentGold = 0;
                        continue;
                    }

                    if (!PlayerbotAIStorage::Instance().GetAI(player))
                        continue;

                    startStub->currentGold = std::min(startStub->currentGold, PAI_VALUE2(uint32, "free money for", (uint32)NeedMoneyFor::travel));
                }
            }

            if (AI_VALUE2(bool, "action useful", "hearthstone") && bot->IsAlive())
            {
                TravelNode* homeNode = sTravelNodeMap.GetNode(AI_VALUE(WorldPosition, "home bind"), nullptr, 50.0f);
                if (homeNode)
                    pushPortal(homeNode, 8690, std::max((uint32)2, (10 - AI_VALUE(uint32, "death count")) * MINUTE)); //If we can walk there in 10 minutes, walk instead.
            }
        }
        else
            startStub->currentGold = bot->GetMoney();

        std::vector<uint32> teleSpells = { 3561,3562,3563,3565,3566,3567,18960 };

        for (auto spellId : teleSpells)
        {
            if (!bot->IsAlive())
                continue;

            if (bot->IsInCombat())
                continue;

            if (!bot->HasSpell(spellId))
                continue;

            if (!sServerFacade.IsSpellReady(bot, spellId))
                continue;

            if (!sSpellMgr.GetSpellTargetPosition(spellId))
                continue;

            if (ai)
            {
                AiObjectContext* context = ai->GetAiObjectContext();
                if (AI_VALUE2(uint32, "has reagents for", spellId) == 0)
                    continue;
            }

            WorldPosition telePos(sSpellMgr.GetSpellTargetPosition(spellId));

            TravelNode* homeNode = sTravelNodeMap.GetNode(telePos, nullptr, 10.0f);

            if (!homeNode)
                continue;

            pushPortal(homeNode, spellId, MINUTE); //If we can walk there in a minute. Walk instead.
        }
    }

    if (open.size() == 0 && !start->hasRouteTo(goal))
    {
        sLog.outDetail("TortoiseBots: Travel route unreachable from '%s' to '%s': no connected route",
            start->getName().c_str(), goal->getName().c_str());
        for (auto node : portNodes) delete node;
        return TravelNodeRoute();
    }

    open.emplace_back(startStub->m_f, startStub);
    std::push_heap(open.begin(), open.end(), openLess);
    startStub->open = true;

    // What a link refuses a bot for is the same wherever the search comes from, with two
    // exceptions: a flight the bot cannot pay with the gold left on the way it came, and a node
    // with no known way to the goal's map. Only a search that met neither has got to the same
    // nodes as a search for any other goal would. With AiPlayerbot.RouteReachKeep the nodes behind
    // such refusals are kept, and a search that runs out finishes the list from them (RouteReachPolicy.h).
    uint32 priceRefusals = 0, mapRefusals = 0;
    bool const finishReach = reached && ai::routereach::Keep().load(std::memory_order_relaxed);
    std::vector<TravelNode*> refusedNodes;

    // No short cut through a dungeon. A route between two points outside may not step onto
    // a dungeon map that neither end is on: the walk test's bot went Goldshire to Stormwind
    // City by the Stormwind Vault door (2026-12-14). Not counted as a goal-dependent refusal:
    // for one start node it is the same for every goal outside a dungeon, and the caller
    // does not use the known-reach skip for a goal inside one.
    auto const cutsThroughDungeon = [start, goal](TravelNode* from, TravelNode* to) -> bool
    {
        if (to->GetMapId() == from->GetMapId() || to->GetMapId() == goal->GetMapId() || to->GetMapId() == start->GetMapId())
            return false;
        MapEntry const* toMap = to->getPosition()->getMapEntry();
        return toMap && toMap->IsDungeon();
    };

    while (!open.empty())
    {
        TortoiseBots::GraphCache::Breathe(); // no graph iterator is live here (runtime/GraphCacheLock.h)
        std::pop_heap(open.begin(), open.end(), openLess); // pop the entry with minimal f
        float const poppedF = open.back().first;
        currentNode = open.back().second;
        open.pop_back();
        if (!currentNode->open || currentNode->m_f != poppedF)
            continue; // stale entry: the stub was re-queued with a better f or already expanded
        currentNode->open = false;

        currentNode->close = true;

        if (currentNode->dataNode == goal)
        {
            TravelNodeStub* parent = currentNode->parent;

            std::vector<TravelNode*> path;

            path.push_back(currentNode->dataNode);

            while (parent != nullptr)
            {
                path.push_back(parent->dataNode);
                parent = parent->parent;
            }

            std::reverse(path.begin(), path.end());

            {
                ai::turnprof::SectionScope profCount(profEndSlots[2], profEndNames[2]);
            }
            return TravelNodeRoute(path, portNodes);
        }

        for (const auto& link : *currentNode->dataNode->GetLinks())// for each successor n' of n
        {
            TravelNode* linkNode = link.first;

            if (cutsThroughDungeon(currentNode->dataNode, linkNode))
            {
                static uint16_t profDungeonSlot = 0;
                ai::turnprof::SectionScope profCount(profDungeonSlot, "count node search dungeon link refused");
                continue;
            }

            float linkCost = link.second->getCost(costContext, currentNode->currentGold);

            if (linkCost <= 0)
            {
                if (isPlayer && link.second->getPathType() == TravelNodePathType::flightPath &&
                    !(snap ? snap->taxiCheater : bot->IsTaxiCheater()) &&
                    link.second->getPrice() > currentNode->currentGold)
                {
                    ++priceRefusals;
                    if (finishReach && link.second->getCost(costContext, UINT32_MAX) > 0)
                        refusedNodes.push_back(linkNode);
                }
                continue;
            }

            if (isPlayer)
            {
                WorldPosition const* from = currentNode->dataNode->getPosition();
                WorldPosition const* to = linkNode->getPosition();
                linkCost *= GetStableRouteCostMultiplier(routeSeed,
                    from->GetMapId(), from->getX(), from->getY(),
                    to->GetMapId(), to->getX(), to->getY());
            }

            childNode = &m_stubs.insert(std::make_pair(linkNode, TravelNodeStub(linkNode))).first->second;

            g = currentNode->m_g + linkCost; // stance from start + distance between the two nodes
            if ((childNode->open || childNode->close) && childNode->m_g <= g) // n' is already in opend or closed with a lower cost g(n')
                continue; // consider next successor
            float distance = childNode->dataNode->fDist(goal);

            if (distance == FLT_MAX)
            {
                ++mapRefusals;
                if (finishReach)
                    refusedNodes.push_back(linkNode);
                continue;
            }

            h = distance / unitSpeed;
            f = g + h; // compute f(n')
            childNode->m_f = f;
            childNode->m_g = g;
            childNode->m_h = h;
            childNode->parent = currentNode;

            if (isPlayer && !costContext.taxiCheater)
                childNode->currentGold = currentNode->currentGold - link.second->GetPrice();

            if (childNode->close)
                childNode->close = false;
            // New, reopened or improved stub: queue an entry with the new f.
            // An older entry for an already-open stub is skipped when popped.
            open.emplace_back(childNode->m_f, childNode);
            std::push_heap(open.begin(), open.end(), openLess);
            childNode->open = true;
        }
    }

    {
        ai::turnprof::SectionScope profCount(profEndSlots[3], profEndNames[3]);
    }
    if (reached)
    {
        static uint16_t profKeptSlots[2] = { 0, 0 };
        MapEntry const* goalMap = goal->getPosition()->getMapEntry();
        ai::routereach::Outcome const outcome = ai::routereach::Judge(priceRefusals, mapRefusals,
            goalMap && goalMap->IsDungeon());
        ai::routereach::NoteOutcome(outcome);
        bool const sameForAnyGoal = outcome == ai::routereach::Outcome::SameForAnyGoal;
        ai::turnprof::SectionScope profCount(profKeptSlots[sameForAnyGoal ? 1 : 0],
            sameForAnyGoal ? "count node search reach kept" : "count node search reach not kept");
        if (sameForAnyGoal)
        {
            for (auto const& stub : m_stubs)
                if (std::find(portNodes.begin(), portNodes.end(), stub.first) == portNodes.end())
                    reached->insert(stub.first);
        }
        else if (finishReach && ai::routereach::MayFinish(outcome))
        {
            static uint16_t profFinishSlot = 0;
            ai::turnprof::SectionScope profFinish(profFinishSlot, "node search finish reach");
            auto const finishStart = std::chrono::steady_clock::now();
            // Only what this search expanded: a node refused for its map has a stub too, but was not walked from.
            for (auto const& stub : m_stubs)
                if (stub.second.close && std::find(portNodes.begin(), portNodes.end(), stub.first) == portNodes.end())
                    reached->insert(stub.first);
            ai::routereach::Flood(*reached, std::move(refusedNodes), [&](TravelNode* node, auto&& visit)
            {
                TortoiseBots::GraphCache::Breathe(); // no graph iterator is live here
                for (auto const& link : *node->GetLinks())
                    if (!cutsThroughDungeon(node, link.first) && link.second->getCost(costContext, UINT32_MAX) > 0)
                        visit(link.first);
            });
            ai::routereach::NoteFinished(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() - finishStart).count()));
        }
    }
    sLog.outDetail("TortoiseBots: Travel route unreachable from '%s' to '%s': open list exhausted",
        start->getName().c_str(), goal->getName().c_str());

    for (auto node : portNodes) delete node;

    return TravelNodeRoute();
}

// How close a walk leg to/from the node route must end to count as reaching it.
static float const TRAVEL_WALK_LEG_REACH_YD = 5.0f;

bool LeaveDeeprunTram(PlayerbotAI* ai, Player* bot, WorldPosition const& goal)
{
    if (bot->GetMapId() != MAP_DEEPRUN_TRAM || ai->HasRealPlayerMaster() || !sRandomBotFacade.IsFreeBot(bot) ||
        bot->IsInCombat() || !bot->IsAlive() || bot->IsBeingTeleported())
        return false;

    // The station exits are the tram map's own area triggers leading back to
    // Stormwind and Ironforge: a bot routed in before tram links were refused
    // (TravelNodePath::getCost) has no other way out.
    AreaTriggerTeleport const* best = nullptr;
    float bestDistance = 0.0f;
    for (uint32 i = 0; i < sAreaTriggerStore.GetNumRows(); i++)
    {
        AreaTriggerEntry const* atEntry = sAreaTriggerStore.LookupEntry(i);
        if (!atEntry || atEntry->mapid != MAP_DEEPRUN_TRAM)
            continue;
        AreaTriggerTeleport const* at = sObjectMgr.GetAreaTriggerTeleport(i);
        if (!at || at->destination.mapId == MAP_DEEPRUN_TRAM)
            continue;
        WorldPosition const exit(at->destination.mapId, at->destination.x, at->destination.y, at->destination.z);
        float const distance = goal.GetMapId() == exit.GetMapId() ? exit.distance(goal) : 0.0f;
        if (!best || distance < bestDistance)
        {
            best = at;
            bestDistance = distance;
        }
    }

    if (!best || !bot->TeleportTo(best->destination.mapId, best->destination.x, best->destination.y, best->destination.z, best->destination.o))
        return false;

    sPlayerbotAIConfig.logEvent(ai, "TramExitTeleport", std::to_string(best->destination.mapId), std::to_string((int32)bestDistance));
    return true;
}

namespace
{
// The kept answers of the end walk in getRoute (see there). The key is the two places to a
// tenth of a yard, not the node: a route's temporary nodes come and go at reused addresses.
struct EndWalkMemoKey
{
    uint32 mapId;
    int32 from[3];
    int32 to[3];
    bool operator==(EndWalkMemoKey const& other) const
    {
        return mapId == other.mapId && from[0] == other.from[0] && from[1] == other.from[1] && from[2] == other.from[2] &&
            to[0] == other.to[0] && to[1] == other.to[1] && to[2] == other.to[2];
    }
};
struct EndWalkMemoKeyHash
{
    size_t operator()(EndWalkMemoKey const& key) const
    {
        uint64 hash = 1469598103934665603ull ^ key.mapId;
        for (int32 part : { key.from[0], key.from[1], key.from[2], key.to[0], key.to[1], key.to[2] })
            hash = (hash ^ static_cast<uint32>(part)) * 1099511628211ull;
        return static_cast<size_t>(hash);
    }
};
struct EndWalkMemoEntry
{
    std::vector<WorldPosition> path;
    bool hasPath;
};
constexpr size_t kEndWalkMemoMax = 8192; // emptied whole when full: a path is a few hundred bytes
// The walks are the navmesh's answers: when squares of it were replaced (core "mmaps reload") a memo is emptied at its
// next use. A walk is found and stored in one tick or under one OffTickRead, so no swap comes between the two.
// The same when AiPlayerbot.KeepPartOverNoPath changes: it decides what a walk gives. So the map can be emptied at
// any call: ask for it once under the lock, and let StoreWalk keep a new walk.
uint32 WalkRuleNow() { return KeepPart::WalkRule(MMAP::NavMeshSwap::Instance().Count()); }
// Called with EndWalkMemoMutex held; swapsSeen is that memo's own.
template <class Memo>
void DropWalksOfOldNavMesh(Memo& memo, uint32& swapsSeen)
{
    uint32 const swaps = WalkRuleNow();
    if (swapsSeen == swaps)
        return;
    swapsSeen = swaps;
    memo.clear();
}
// Under the same mutex. ruleBefore: WalkRuleNow() from before the walk; one found under another rule is not kept.
template <class Memo, class Key, class Walk>
void StoreWalk(Memo& memo, uint32 ruleBefore, Key const& key, Walk&& walk)
{
    if (WalkRuleNow() != ruleBefore)
        return;
    if (memo.size() >= kEndWalkMemoMax)
        memo.clear();
    memo[key] = std::forward<Walk>(walk);
}
std::unordered_map<EndWalkMemoKey, EndWalkMemoEntry, EndWalkMemoKeyHash>& EndWalkMemo()
{
    T4_STATIC_INIT("static TravelNode.cpp:2403");
    static std::unordered_map<EndWalkMemoKey, EndWalkMemoEntry, EndWalkMemoKeyHash> memo;
    static uint32 swapsSeen = 0; // T4: locked (EndWalkMemoMutex, as the memo)
    DropWalksOfOldNavMesh(memo, swapsSeen);
    return memo;
}
std::mutex& EndWalkMemoMutex()
{
    static std::mutex mutex;
    return mutex;
}
// The same for the walk from where a bot stands to a route's first node: only the path the
// navmesh gave, before any retry. It pays when a bot plans again from the very spot it planned
// from before (one that stands still, or whose last plan failed). Under the same mutex.
std::unordered_map<EndWalkMemoKey, std::vector<WorldPosition>, EndWalkMemoKeyHash>& StartWalkMemo()
{
    T4_STATIC_INIT("static TravelNode.cpp:2416");
    static std::unordered_map<EndWalkMemoKey, std::vector<WorldPosition>, EndWalkMemoKeyHash> memo;
    static uint32 swapsSeen = 0; // T4: locked (EndWalkMemoMutex, as the memo)
    DropWalksOfOldNavMesh(memo, swapsSeen);
    return memo;
}
EndWalkMemoKey MakeEndWalkMemoKey(WorldPosition const& from, WorldPosition const& to)
{
    auto const tenth = [](float value) { return static_cast<int32>(std::lround(value * 10.0f)); };
    return EndWalkMemoKey{ to.getMapId(), { tenth(from.getX()), tenth(from.getY()), tenth(from.getZ()) },
        { tenth(to.getX()), tenth(to.getY()), tenth(to.getZ()) } };
}

// Whether the bot can walk from startPos to a route's first node, asked as getRoute asks it when it
// has no direct path to crop (the route-safety check never has one): the kept walk first, else the
// navmesh (and kept, by the same rule), then once more from or to the water surface. Same reach as
// getRoute (20 yd to a transport node, else TRAVEL_WALK_LEG_REACH_YD). For getNodeRoute's
// checkStartWalk; getRoute keeps its own copy, which also hands the path on.
bool StartWalkReaches(WorldPosition const& startPos, TravelNode* startNode, Unit* unit)
{
    WorldPosition const startNodePosition = *startNode->getPosition();
    float const maxStartDistance = startNode->IsTransport() ? 20.0f : TRAVEL_WALK_LEG_REACH_YD;
    TravelPlanSnapshot const* const snap = TravelPlanSnapshot::For(unit);

    uint32 const walkRule = WalkRuleNow();
    EndWalkMemoKey const startKey = MakeEndWalkMemoKey(startPos, startNodePosition);
    bool const startMemoUsable = snap ? snap->mapId == startPos.getMapId() && !snap->ignorePathfinding :
        unit && unit->GetMapId() == startPos.getMapId() && !unit->IsFlying() &&
        !unit->IsTaxiFlying() && !unit->GetTransport() && !unit->HasUnitState(UNIT_STAT_IGNORE_PATHFINDING);
    std::vector<WorldPosition> path;
    bool memoHit = false;
    if (startMemoUsable)
    {
        std::lock_guard<std::mutex> memoLock(EndWalkMemoMutex());
        auto& memo = StartWalkMemo();
        auto found = memo.find(startKey);
        if (found != memo.end())
        {
            path = found->second;
            memoHit = true;
        }
    }
    if (!memoHit)
    {
        static uint16_t profAskSlot = 0;
        ai::turnprof::SectionScope profAsk(profAskSlot, "route nodes only start walk asked");
        path = startPos.GetPathTo(startNodePosition, unit);
        if (startMemoUsable && !TortoiseBots::T5::TurnSkippedTile()) // W2b: no tile-less path in the memo
        {
            std::lock_guard<std::mutex> memoLock(EndWalkMemoMutex());
            StoreWalk(StartWalkMemo(), walkRule, startKey, path);
        }
    }
    if (startNodePosition.isPathTo(path, maxStartDistance))
        return true;

    WorldPosition surfaceStart = startPos;
    WorldPosition surfaceNode = startNodePosition;
    bool moved = surfaceStart.setAtWaterSurface();
    if (!moved)
        moved = surfaceNode.setAtWaterSurface();
    if (!moved)
        return false;
    path = surfaceStart.GetPathTo(surfaceNode, unit);
    return surfaceNode.isPathTo(path, maxStartDistance);
}
} // namespace

// The node part of getRoute (below) without its walks: getRoute asks the navmesh for the walk from
// each of up to five end nodes to the target and from the bot to the first node, and those walks are
// what one call spends (think A/B 2026-12-16: 240-300 ms calls, all of it in end walks of 80-97 ms
// each, while the node search itself stayed under 1 ms). The route-safety check of the travel pick
// reads only the nodes, so it can skip them. Same node choice and order as getRoute; with no walk to
// fail, the first pair the node search joins is the route. Nothing here touches the pathfinder or
// the walk memos.
//
// checkStartWalk (AiPlayerbot.TravelRouteCheckStartWalk): getRoute takes a joined pair only when
// the bot can walk to its start node, and nodes-only took the first joined pair whatever its start
// node. In the A/B of 2026-12-17 that judged routes the bot would not take: 7 of the 31 stricter
// ROUTECHECK verdicts were a full route that passed against a node route through another start node
// (a level-16 bot in Coldridge Valley refused six destinations for a route through Northwind). With
// it, a joined pair whose start node the bot cannot walk to is passed over, and that start node is
// not tried again in this call, as getRoute's badStartNodes. The walk is the kept one (StartWalkMemo),
// one per start node and bot spot, a few ms at most; the end walks (80-97 ms each) stay skipped. If
// every joined pair failed its start walk, the first joined route is returned as before (getRoute
// would try the hearthstone there; the check judges what it did without the walk).
//
// startWalkBudget (AiPlayerbot.TravelRouteCheckStartWalkBudget): think A/B 3 (2026-12-17) asked
// 5,202 start walks over 3,500 checks and 1,957 of them failed; each failed walk sends the call on
// to the next start node's node search and walk, and the 181 calls where all of them failed paid
// for up to five of each (this section's max went from 54 to 164 ms). With a budget of n, a call
// whose n walks failed stops before the node search of a start node it has not walked to, and
// returns the first joined route, the answer it gives when every walk fails. passedAt shows how
// many passes a budget would have cut.
// Not from a pool job (AsyncMovePlan): reads the live unit (GetTransport) with no snapshot check.
TravelNodeRoute TravelNodeMap::getNodeRoute(WorldPosition startPos, WorldPosition endPos, Unit* unit,
    bool checkStartWalk, StartWalkStats* startWalkStats, uint32 startWalkBudget)
{
    T4_SERIAL(); // T5-W W2: in the parallel phase, one route search at a time (RouteSearchScope)
    RouteSearchScope routeSearch;
    if (m_nodes.empty())
        return TravelNodeRoute();

    static uint16_t profSlot = 0;
    ai::turnprof::SectionScope profSection(profSlot, "route nodes only");

    uint32 transportEntry = 0;
    if (unit && unit->GetTransport())
        transportEntry = unit->GetTransport()->GetEntry();

    std::vector<TravelNode*> startNodes = getNodes(startPos, -1, transportEntry), endNodes = getNodes(endPos);
    if (startNodes.empty() || endNodes.empty())
        return TravelNodeRoute();

    uint32 const startNr = std::min(5, (int)startNodes.size());
    uint32 const endNr = std::min(5, (int)endNodes.size());
    std::partial_sort(startNodes.begin(), startNodes.begin() + startNr, startNodes.end(), [startPos](TravelNode* i, TravelNode* j) {return i->getPosition()->sqDistance(startPos) < j->getPosition()->sqDistance(startPos); });
    startNodes.resize(startNr);
    std::partial_sort(endNodes.begin(), endNodes.begin() + endNr, endNodes.end(), [endPos](TravelNode* i, TravelNode* j) {return i->getPosition()->sqDistance(endPos) < j->getPosition()->sqDistance(endPos); });
    endNodes.resize(endNr);

    // As in getRoute: what a search that ran out reached is kept for this call, and an end node
    // outside it is not searched for again (not for a goal inside a dungeon).
    std::unordered_map<TravelNode*, std::unordered_set<TravelNode*>> knownReach;

    // checkStartWalk: the start walk's answer per start node (this call only), and the first joined
    // route, kept for the case where no start node can be walked to.
    std::unordered_map<TravelNode*, bool> startWalkOk;
    TravelNodeRoute firstJoined;
    bool haveFirstJoined = false;
    bool budgetStop = false;

    for (auto& endNode : endNodes)
    {
        MapEntry const* endMap = endNode->getPosition()->getMapEntry();
        bool const useReach = !transportEntry && !(endMap && endMap->IsDungeon());
        for (auto& startNode : startNodes)
        {
            if (checkStartWalk)
            {
                auto const walked = startWalkOk.find(startNode);
                if (walked != startWalkOk.end() && !walked->second)
                    continue;
            }

            if (useReach)
            {
                auto const known = knownReach.find(startNode);
                if (known != knownReach.end() && !known->second.count(endNode))
                {
                    ai::routereach::NoteSkipped();
                    continue;
                }
            }

            // C1 (BotTurnDeadlineMs): the pool bot's turn deadline passed inside a yield scope. Not a route
            // failure: the caller sees an empty route with LastRouteFail() "deadline" and tries next turn.
            if (ai::turndeadline::Over())
            {
                if (haveFirstJoined)
                    firstJoined.cleanTempNodes();
                LastRouteFail() = "deadline";
                ai::turndeadline::NoteAbort(ai::turndeadline::AbortSite::Route);
                return TravelNodeRoute();
            }

            // Budget spent: a start node not walked yet would need one more walk if it joined, so stop
            // before its node search (the costly part). startWalkOk holds one entry per walk asked, all
            // failed (a pass returns), and a walk is asked only after a joined route, so firstJoined is
            // set. The route returned is the one a later stop or the loop's end would return; the only
            // difference is that a call whose remaining pairs would not have joined counts as a
            // budgetStop, not allFailed (wow review of 07b52d699).
            if (checkStartWalk && startWalkBudget && startWalkOk.size() >= startWalkBudget &&
                !startWalkOk.count(startNode))
            {
                if (startWalkStats)
                    ++startWalkStats->budgetStops;
                budgetStop = true;
                break;
            }

            std::unordered_set<TravelNode*> reachedNodes;
            bool const wantReach = !transportEntry && ai::routereach::WantList(knownReach.count(startNode) != 0);
            TravelNodeRoute route;
            {
                ai::slowturn::TurnNote& slowNote = ai::slowturn::Current(); // the slow turn line's split
                ai::slowturn::PartTimer searchTimer(slowNote.nodeSearches, slowNote.nodeSearchUs);
                route = getRoute(startNode, endNode, unit, wantReach ? &reachedNodes : nullptr);
            }

            // On a transport getRoute returns its first answer whatever the walks say; so does this.
            if (transportEntry)
                return route;

            if (!route.isEmpty())
            {
                if (!checkStartWalk)
                    return route;

                auto walked = startWalkOk.find(startNode);
                if (walked == startWalkOk.end())
                {
                    // Under budget here: the budget stop above runs before the node search.
                    if (startWalkStats)
                        ++startWalkStats->asked;
                    walked = startWalkOk.emplace(startNode, StartWalkReaches(startPos, startNode, unit)).first;
                }
                if (walked->second)
                {
                    if (startWalkStats)
                    {
                        size_t const walkNr = startWalkOk.size() - 1;
                        ++startWalkStats->passedAt[walkNr < 5 ? walkNr : 4];
                    }
                    if (haveFirstJoined)
                        firstJoined.cleanTempNodes();
                    return route;
                }
                if (startWalkStats)
                    ++startWalkStats->skipped;
                if (!haveFirstJoined)
                {
                    firstJoined = route;
                    haveFirstJoined = true;
                }
                else
                    route.cleanTempNodes();
                continue;
            }

            if (!reachedNodes.empty())
                knownReach[startNode] = std::move(reachedNodes);
        }
        if (budgetStop)
            break;
    }

    if (haveFirstJoined)
    {
        if (startWalkStats && !budgetStop)
            ++startWalkStats->allFailed;
        return firstJoined;
    }
    return TravelNodeRoute();
}

namespace
{
// T4c 2: AiPlayerbot.RouteEndInAirSkip (default 0), read once (restart to change it). 1: a dungeon route whose target
// hangs in the air (more than kRouteEndInAirGapYd over the floor under it, or no floor) is refused before the end
// walks (RouteEndHangsInAir, TravelRoutePolicy.h).
bool RouteEndInAirSkipOn()
{
    static bool const on = []
    {
        std::string value;
        for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries("RouteEndInAirSkip"))
            if (entry.first == "AiPlayerbot.RouteEndInAirSkip")
                value = entry.second;
        if (value.empty())
            value = sConfig.GetStringDefault("AiPlayerbot.RouteEndInAirSkip", "0");
        bool const v = !value.empty() && std::atoi(value.c_str()) != 0;
        sLog.outString("TortoiseBots: run switch AiPlayerbot.RouteEndInAirSkip: %s (T4c 2, read at load: a dungeon route "
            "to a target more than %.0f yd over the floor under it is refused before the end walks)", v ? "on" : "off",
            ai::kRouteEndInAirGapYd);
        return v;
    }();
    return on;
}
}

TravelNodeRoute TravelNodeMap::getRoute(WorldPosition startPos, WorldPosition endPos, std::vector<WorldPosition>& startPath, std::vector<WorldPosition>& endPath, Unit* unit)
{
    T4_SERIAL(); // T5-W W2: in the parallel phase, one route search at a time (RouteSearchScope)
    RouteSearchScope routeSearch;
    if (m_nodes.empty())
        return TravelNodeRoute();

    uint32 transportEntry = 0;

    // A plan with a snapshot is never on a transport (TravelPlanSnapshot::Wanted).
    TravelPlanSnapshot const* const snap = TravelPlanSnapshot::For(unit);

    if (!snap && unit && unit->GetTransport())
        transportEntry = unit->GetTransport()->GetEntry();

    // T4c 2: a dungeon target hanging in the air fails every end walk below (35-55 ms each); refuse it first.
    if (!transportEntry && RouteEndInAirSkipOn())
    {
        MapEntry const* const endMapEntry = endPos.getMapEntry();
        bool const walker = snap ? snap->mapId == endPos.getMapId() && !snap->ignorePathfinding :
            unit && unit->GetMapId() == endPos.getMapId() && !unit->IsFlying() && !unit->IsTaxiFlying() &&
            !unit->HasUnitState(UNIT_STAT_IGNORE_PATHFINDING);
        if (endMapEntry && endMapEntry->IsDungeon() && walker &&
            MaNGOS::IsValidMapCoord(endPos.getX(), endPos.getY(), endPos.getZ()))
        {
            // The turn's own map when the bot is on it (FindMap, no assert); a snapshot's plan reads the terrain the
            // way the water-surface checks below do.
            Map* const map = !snap && unit ? unit->FindMap() : nullptr;
            float const ground = map ? map->GetHeight(endPos.getX(), endPos.getY(), endPos.getZ()) : endPos.getHeight();
            bool const inWater = map ? map->GetTerrain()->IsInWater(endPos.getX(), endPos.getY(), endPos.getZ()) :
                endPos.isInWater();
            if (ai::RouteEndHangsInAir(true, true, inWater, endPos.getZ(), ground, INVALID_HEIGHT))
            {
                LastRouteFail() = "endinair";
                {
                    static uint16_t profInAirSlot = 0;
                    ai::turnprof::SectionScope profCount(profInAirSlot, "count route failed end in air");
                }
                static std::atomic<std::uint32_t> inAirSince{0};
                static std::atomic<std::uint64_t> lastInAirUs{0};
                std::uint32_t const since = inAirSince.fetch_add(1, std::memory_order_relaxed) + 1;
                if (ai::slowturn::LineDue(lastInAirUs, ai::slowturn::NowUs()))
                {
                    inAirSince.fetch_sub(since, std::memory_order_relaxed);
                    char floorText[48];
                    if (ground > INVALID_HEIGHT)
                        snprintf(floorText, sizeof(floorText), "%.0f yd over the floor at %.1f", endPos.getZ() - ground, ground);
                    else
                        snprintf(floorText, sizeof(floorText), "over no floor");
                    sLog.outString("TortoiseBots: route end in air: %s map %u: target %.1f %.1f %.1f is %s, not in water; "
                        "route refused before the end walks (%u since the last line)",
                        snap ? snap->name.c_str() : unit ? unit->GetName() : "-", endPos.getMapId(), endPos.getX(),
                        endPos.getY(), endPos.getZ(), floorText, since);
                }
                return TravelNodeRoute();
            }
        }
    }

    // Turn profile: where a route's time goes. The stretches follow each other at this
    // function's top level; the node search and the end walk are timed inside the loop, so
    // "route start walk" is what the loop itself spends, which is the walk to the first node.
    static uint16_t profPickSlot = 0, profWalkSlot = 0, profFallbackSlot = 0;
    ai::turnprof::SectionSequence profStretch;
    profStretch.Next(profPickSlot, "route pick nodes");

    std::vector<WorldPosition> newStartPath;
    std::vector<TravelNode*> startNodes = getNodes(startPos, -1, transportEntry), endNodes = getNodes(endPos);

    if (startNodes.empty() || endNodes.empty())
    {
        LastRouteFail() = startNodes.empty() ? "nostartnode" : "noendnode";
        {
            // Turn profile: why routes fail (empty scopes, only the call counts mean anything).
            static uint16_t profNoNodeSlots[2] = { 0, 0 };
            int const profNoNode = startNodes.empty() ? 0 : 1;
            ai::turnprof::SectionScope profCount(profNoNodeSlots[profNoNode],
                profNoNode == 0 ? "count route failed no start node" : "count route failed no end node");
        }
        sLog.outDetail("TortoiseBots: Travel route unreachable from (map %u, %.1f, %.1f, %.1f) to (map %u, %.1f, %.1f, %.1f): %s",
            startPos.getMapId(), startPos.getX(), startPos.getY(), startPos.getZ(),
            endPos.getMapId(), endPos.getX(), endPos.getY(), endPos.getZ(),
            startNodes.empty() ? "no nearby start nodes" : "no nearby end nodes");
        return TravelNodeRoute();
    }

    uint32 startNr = std::min(5, (int)startNodes.size());
    uint32 endNr = std::min(5, (int)endNodes.size());

    //Partial sort to get the closest 5 nodes at the begin of the array.
    std::partial_sort(startNodes.begin(), startNodes.begin() + startNr, startNodes.end(), [startPos](TravelNode* i, TravelNode* j) {return i->getPosition()->sqDistance(startPos) < j->getPosition()->sqDistance(startPos); });
    startNodes.resize(startNr);
    std::partial_sort(endNodes.begin(), endNodes.begin() + endNr, endNodes.end(), [endPos](TravelNode* i, TravelNode* j) {return i->getPosition()->sqDistance(endPos) < j->getPosition()->sqDistance(endPos); });
    endNodes.resize(endNr);

    uint64 uid = urand(0, UINT32_MAX) * urand(0, UINT32_MAX);

    // setAtWaterSurface() reads terrain (and loads the grid when it was never
    // touched), and the same few positions are asked again for every start/end
    // combination below. The answer only depends on the position, so each
    // one is computed on its first use and reused for the rest of this call.
    // The leg checks keep their order and short-circuit: a position that
    // the original code did not ask about is still not asked about.
    struct WaterSurface
    {
        bool moved;
        WorldPosition position;
    };
    auto const toWaterSurface = [](WorldPosition const& position)
    {
        WaterSurface surface{ false, position };
        surface.moved = surface.position.setAtWaterSurface();
        return surface;
    };
    std::unordered_map<TravelNode*, WaterSurface> nodeSurfaces;
    auto const nodeSurface = [&](TravelNode* node) -> WaterSurface const&
    {
        auto found = nodeSurfaces.find(node);
        if (found == nodeSurfaces.end())
            found = nodeSurfaces.emplace(node, toWaterSurface(*node->getPosition())).first;
        return found->second;
    };
    std::optional<WaterSurface> startPosSurface, endPosSurface;

    std::vector<TravelNode*> badStartNodes, badEndNodes;
    uint32 noRouteCombos = 0;

    // A node search that runs out has been to every node this bot can get to from its start node
    // (3,845 of 11,842 searches in run R25, 2026-12-14 14:45: the reach table counts every kind
    // of link, the search refuses those this bot cannot use). The same start node is asked again
    // for each end node below, so what such a search got to is kept for this one call, and an end
    // node that is not in it is not searched for. Same bot, same moment: nothing it depends on
    // changes in between. Kept only when the set is the same for any goal, or with
    // AiPlayerbot.RouteReachKeep finished until it holds for any goal (see the search).
    std::unordered_map<TravelNode*, std::unordered_set<TravelNode*>> knownReach;

    profStretch.Next(profWalkSlot, "route start walk");

    // C1: the turn deadline passed between two node searches (see the return after the loop).
    bool deadlineHit = false;

    //Cycle over the combinations of these 5 nodes.
    for (auto& endNode : endNodes)
    {
        endPath.clear();
        for (auto& startNode : startNodes)
        {
            if (std::find(badStartNodes.begin(), badStartNodes.end(), startNode) != badStartNodes.end())
                continue;

            WorldPosition startNodePosition = *startNode->getPosition();
            WorldPosition endNodePosition = *endNode->getPosition();

            float maxStartDistance = startNode->IsTransport() ? 20.0f : TRAVEL_WALK_LEG_REACH_YD;

            // Not for a goal inside a dungeon: a search for one may enter that dungeon, which the
            // stored searches for other goals were refused (see the dungeon link rule in getRoute).
            MapEntry const* endMap = endNode->getPosition()->getMapEntry();
            if (!transportEntry && !(endMap && endMap->IsDungeon()))
            {
                auto const known = knownReach.find(startNode);
                if (known != knownReach.end() && !known->second.count(endNode))
                {
                    static uint16_t profSkipSlot = 0;
                    ai::turnprof::SectionScope profCount(profSkipSlot, "count node search skipped known unreachable");
                    ai::routereach::NoteSkipped();
                    ++noRouteCombos;
                    continue;
                }
            }

            if (ai::turndeadline::Over())
            {
                deadlineHit = true;
                break;
            }

            std::unordered_set<TravelNode*> reachedNodes;
            bool const wantReach = !transportEntry && ai::routereach::WantList(knownReach.count(startNode) != 0);
            TravelNodeRoute route;
            {
                ai::slowturn::TurnNote& slowNote = ai::slowturn::Current(); // the slow turn line's split
                ai::slowturn::PartTimer searchTimer(slowNote.nodeSearches, slowNote.nodeSearchUs);
                route = getRoute(startNode, endNode, unit, wantReach ? &reachedNodes : nullptr);
            }

            if (transportEntry)
                return route;

            if (route.isEmpty())
            {
                if (!reachedNodes.empty())
                    knownReach[startNode] = std::move(reachedNodes);
                ++noRouteCombos;
                continue;
            }
            {
                // Freed here and not at the end of the turn of the loop: the set may hold thousands of nodes, and the
                // profile then shows what that costs.
                static uint16_t profReachSlot = 0;
                ai::turnprof::SectionScope profReach(profReachSlot, "route start walk free reach");
                reachedNodes = std::unordered_set<TravelNode*>();
            }

            if (endPath.empty())
            {
                if (endPos.mapId == startPos.mapId)
                {
                    static uint16_t profEndSlot = 0;
                    ai::turnprof::SectionScope profEndSection(profEndSlot, "route end walk");
                    std::uint64_t const endWalkStartUs = ai::slowturn::NowUs(); // the "slow end walk" line

                    // The walk from a node to a target is the same whoever asks: both ends are
                    // fixed places and the navmesh only changes by "mmaps reload" (DropWalksOfOldNavMesh). With the graph joined up
                    // (bridges saved 2026-12-14) four times as many routes get this far, and the
                    // walk became the largest single cost of a bot turn (4,452 walks of 2.8 ms in
                    // six minutes, half of them failing). So the answer is kept by the two
                    // places, to a tenth of a yard. Only for a bot on the ground and off a
                    // vehicle, which is all the pathfinder looks at besides the two places.
                    uint32 const walkRule = WalkRuleNow();
                    EndWalkMemoKey const memoKey = MakeEndWalkMemoKey(endNodePosition, endPos);
                    bool const memoUsable = snap ? snap->mapId == endPos.getMapId() && !snap->ignorePathfinding :
                        unit && unit->GetMapId() == endPos.getMapId() && !unit->IsFlying() &&
                        !unit->IsTaxiFlying() && !unit->GetTransport() && !unit->HasUnitState(UNIT_STAT_IGNORE_PATHFINDING);
                    bool memoHit = false, memoHasPath = false;
                    if (memoUsable)
                    {
                        std::lock_guard<std::mutex> memoLock(EndWalkMemoMutex());
                        auto& memo = EndWalkMemo();
                        auto found = memo.find(memoKey);
                        if (found != memo.end())
                        {
                            endPath = found->second.path;
                            memoHasPath = found->second.hasPath;
                            memoHit = true;
                        }
                    }
                    {
                        static uint16_t profMemoSlots[2] = { 0, 0 };
                        ai::turnprof::SectionScope profCount(profMemoSlots[memoHit ? 1 : 0],
                            memoHit ? "count end walk memo hit" : "count end walk memo miss");
                    }
                    if (!memoHit)
                        endPath = endNodePosition.GetPathTo(endPos, unit);

                    // 5 yd, not 1: a target a step off the mesh (npc in a doorway,
                    // on a bridge) refused the whole route. 395 of 453 nopath
                    // failures were these walk legs (live 2026-10-09); arrival is
                    // judged by interaction range anyway.
                    bool hasPath = memoHit ? memoHasPath : endPos.isPathTo(endPath, TRAVEL_WALK_LEG_REACH_YD);

                    if (!hasPath && !memoHit)
                    {
                        WaterSurface const& endNodeSurface = nodeSurface(endNode);
                        WorldPosition surfaceNode = endNodeSurface.position;
                        WorldPosition surfaceEnd = endPos;
                        bool moved = endNodeSurface.moved;
                        if (!moved)
                        {
                            if (!endPosSurface)
                                endPosSurface = toWaterSurface(endPos);
                            surfaceEnd = endPosSurface->position;
                            moved = endPosSurface->moved;
                        }

                        if (moved)
                        {
                            endPath = surfaceNode.GetPathTo(surfaceEnd, unit);
                            hasPath = surfaceEnd.isPathTo(endPath, TRAVEL_WALK_LEG_REACH_YD);
                        }
                    }

                    if (memoUsable && !memoHit && !TortoiseBots::T5::TurnSkippedTile()) // W2b: as the start memo
                    {
                        std::lock_guard<std::mutex> memoLock(EndWalkMemoMutex());
                        StoreWalk(EndWalkMemo(), walkRule, memoKey, EndWalkMemoEntry{ endPath, hasPath });
                    }
                    {
                        // Turn profile: the end walk by how far the last node is from the target, and
                        // whether it got there (empty scopes, only the call counts mean anything). About
                        // nine in ten end walks failed in the run of 2026-12-14 08:17 (2,079 walks of
                        // 1.2 ms for 55 routes built); these lines say whether the node was simply too far.
                        static uint16_t profEndWalkSlots[2][4] = {};
                        static char const* const profEndWalkNames[2][4] = {
                            { "count end walk failed under 100 yd", "count end walk failed 100 to 300 yd",
                              "count end walk failed 300 to 1000 yd", "count end walk failed over 1000 yd" },
                            { "count end walk reached under 100 yd", "count end walk reached 100 to 300 yd",
                              "count end walk reached 300 to 1000 yd", "count end walk reached over 1000 yd" } };
                        float const sqEndWalk = endNodePosition.sqDistance(endPos);
                        int const profEndBand = sqEndWalk < 100.0f * 100.0f ? 0 : sqEndWalk < 300.0f * 300.0f ? 1 :
                            sqEndWalk < 1000.0f * 1000.0f ? 2 : 3;
                        ai::turnprof::SectionScope profCount(profEndWalkSlots[hasPath ? 1 : 0][profEndBand],
                            profEndWalkNames[hasPath ? 1 : 0][profEndBand]);
                    }
                    {
                        std::uint64_t const nowUs = ai::slowturn::NowUs();
                        std::uint64_t const walkUs = nowUs - endWalkStartUs;
                        ai::slowturn::TurnNote& slowNote = ai::slowturn::Current();
                        ++slowNote.endWalks;
                        slowNote.endWalkUs += walkUs;
                        slowNote.endWalkMaxUs = std::max(slowNote.endWalkMaxUs, walkUs);
                        static std::atomic<std::uint64_t> lastSlowWalkUs{0};
                        if (walkUs >= ai::slowturn::kSlowEndWalkUs && ai::slowturn::LineDue(lastSlowWalkUs, nowUs))
                            sLog.outString("TortoiseBots: slow end walk: %s map %u: %u ms from node %s (%.1f %.1f %.1f) "
                                "to %.1f %.1f %.1f, %.0f yd straight, path %u points, %s, memo %s",
                                snap ? snap->name.c_str() : unit ? unit->GetName() : "-", endPos.getMapId(), uint32(walkUs / 1000),
                                endNode->getName().c_str(), endNodePosition.getX(), endNodePosition.getY(),
                                endNodePosition.getZ(), endPos.getX(), endPos.getY(), endPos.getZ(),
                                std::sqrt(endNodePosition.sqDistance(endPos)), uint32(endPath.size()),
                                hasPath ? "reached" : "no path", memoHit ? "hit" : (memoUsable ? "miss" : "not used"));
                    }
                    if (!hasPath)
                    {
                        endPath.clear();
                        badEndNodes.push_back(endNode);
                        break;
                    }
                }
                else
                    endPath = {*endNode->getPosition(), endPos};
            }

            //Check if the bot can actually walk to this start position.
            std::uint64_t const startWalkStartUs = ai::slowturn::NowUs(); // the slow turn line's split
            bool hasPath = false;
            {
                // "route start walk" was up to 224 ms a turn (round 2): its parts by name; what is left in it is the
                // loop over the node pairs itself.
                static uint16_t profStartCropSlot = 0;
                ai::turnprof::SectionScope profStartCrop(profStartCropSlot, "route start walk crop");
                newStartPath = startPath;
                hasPath = startNodePosition.cropPathTo(newStartPath, maxStartDistance);
            }

            // Turn profile: how the walk to the first node is found (empty scopes, only the call
            // counts mean anything). Taken from the direct path costs nothing; asked of the
            // navmesh is the dear way (1.6 ms a start walk in run R26, 0.6 in R25, with nothing
            // changed between them here but the length of the direct path over 3,000 yd).
            static uint16_t profStartWalkSlots[3] = { 0, 0, 0 };
            static char const* const profStartWalkNames[3] = { "count start walk from direct path",
                "count start walk asked reached", "count start walk asked failed" };
            int profStartWalk = 0;

            if (!hasPath)
            {
                static uint16_t profStartAskSlot = 0;
                ai::turnprof::SectionScope profStartAsk(profStartAskSlot, "route start walk asked");
                // Kept by the two places like the end walk, and by the same rule: a bot on the
                // ground and off a vehicle, for which the path depends on nothing else.
                uint32 const walkRule = WalkRuleNow();
                EndWalkMemoKey const startKey = MakeEndWalkMemoKey(startPos, startNodePosition);
                bool const startMemoUsable = snap ? snap->mapId == startPos.getMapId() && !snap->ignorePathfinding :
                    unit && unit->GetMapId() == startPos.getMapId() && !unit->IsFlying() &&
                    !unit->IsTaxiFlying() && !unit->GetTransport() && !unit->HasUnitState(UNIT_STAT_IGNORE_PATHFINDING);
                bool startMemoHit = false;
                if (startMemoUsable)
                {
                    std::lock_guard<std::mutex> memoLock(EndWalkMemoMutex());
                    auto& memo = StartWalkMemo();
                    auto found = memo.find(startKey);
                    if (found != memo.end())
                    {
                        newStartPath = found->second;
                        startMemoHit = true;
                    }
                }
                {
                    static uint16_t profStartMemoSlots[2] = { 0, 0 };
                    ai::turnprof::SectionScope profCount(profStartMemoSlots[startMemoHit ? 1 : 0],
                        startMemoHit ? "count start walk memo hit" : "count start walk memo miss");
                }
                if (!startMemoHit)
                {
                    newStartPath = startPos.GetPathTo(startNodePosition, unit);
                    if (startMemoUsable && !TortoiseBots::T5::TurnSkippedTile()) // W2b: no tile-less path in the memo
                    {
                        std::lock_guard<std::mutex> memoLock(EndWalkMemoMutex());
                        StoreWalk(StartWalkMemo(), walkRule, startKey, newStartPath);
                    }
                }
                hasPath = startNodePosition.isPathTo(newStartPath, maxStartDistance);
                profStartWalk = hasPath ? 1 : 2;
            }
            {
                ai::turnprof::SectionScope profCount(profStartWalkSlots[profStartWalk], profStartWalkNames[profStartWalk]);
            }

            if (!hasPath)
            {
                static uint16_t profStartWaterSlot = 0;
                ai::turnprof::SectionScope profStartWater(profStartWaterSlot, "route start walk water");
                if (!startPosSurface)
                    startPosSurface = toWaterSurface(startPos);
                WorldPosition surfaceStart = startPosSurface->position;
                WorldPosition surfaceNode = startNodePosition;
                bool moved = startPosSurface->moved;
                if (!moved)
                {
                    WaterSurface const& startNodeSurface = nodeSurface(startNode);
                    surfaceNode = startNodeSurface.position;
                    moved = startNodeSurface.moved;
                }

                if (moved)
                {
                    newStartPath = surfaceStart.GetPathTo(surfaceNode, unit);
                    hasPath = surfaceNode.isPathTo(newStartPath, maxStartDistance);
                }
            }
            {
                ai::slowturn::TurnNote& slowNote = ai::slowturn::Current();
                ++slowNote.startWalks;
                slowNote.startWalkUs += ai::slowturn::NowUs() - startWalkStartUs;
            }

            if (hasPath)
            {
                startPath = newStartPath;

                if (sPlayerbotAIConfig.hasLog("deadzone.csv"))
                {
                    PathFindResult fromResult = testPathToLoop(startPos, startNodePosition, unit, uid, {startPos, startNodePosition}, "start");

                    PathFindResult toResult = testPathToLoop(endNodePosition, endPos, unit, uid, {endNodePosition, endPos}, "end");

                    std::vector<WorldPosition> routePoints;
                    for (auto& p : route.GetNodes())
                        routePoints.push_back(*p->getPosition());
                    testPathToLoop(startPos, endPos, unit, uid, routePoints, "route");
                }

                return route;
            }

            badStartNodes.push_back(startNode);
        }
        if (deadlineHit)
            break;
    }

    // C1: no verdict and no hearthstone fallback for a search the deadline cut short (not a failure).
    if (deadlineHit)
    {
        LastRouteFail() = "deadline";
        ai::turndeadline::NoteAbort(ai::turndeadline::AbortSite::Route);
        return TravelNodeRoute();
    }

    profStretch.Next(profFallbackSlot, "route fallback");

    if (sPlayerbotAIConfig.hasLog("deadzone.csv"))
    {
        for (auto& startNode : badStartNodes)
        {
            PathFindResult result = testPathToLoop(startPos ,* startNode->getPosition(), unit, uid, {}, "start");
        }
        for (auto& endNode : badEndNodes)
        {
            PathFindResult result = testPathToLoop(*endNode->getPosition() , endPos, unit, uid, {}, "end");
        }
    }

    // A snapshot plan's unit is a Player (Wanted) and may run on a pool thread (AsyncMovePlan): no dynamic_cast
    // through it, only the pointer for identity.
    Player* bot = snap ? static_cast<Player*>(unit) : dynamic_cast<Player*>(unit);
    if (bot)
    {
        // A snapshot plan reads the hearthstone answer it took at the start (Take).
        bool hearthUseful;
        if (snap)
            hearthUseful = snap->hearthUseful;
        else
        {
            PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot);
            AiObjectContext* context = ai->GetAiObjectContext();
            hearthUseful = AI_VALUE2(bool, "action useful", "hearthstone");
        }
        if (hearthUseful)
        {
            startPath.clear();
            if (ai::turndeadline::Over())
            {
                LastRouteFail() = "deadline";
                ai::turndeadline::NoteAbort(ai::turndeadline::AbortSite::Route);
                return TravelNodeRoute();
            }
            TravelNode* botNode = new TravelNode(startPos, "Bot Pos", false);
            botNode->setPoint(startPos);

            for (auto& endNode : endNodes)
            {
                if (ai::turndeadline::Over())
                {
                    delete botNode;
                    LastRouteFail() = "deadline";
                    ai::turndeadline::NoteAbort(ai::turndeadline::AbortSite::Route);
                    return TravelNodeRoute();
                }
                TravelNodeRoute route = getRoute(botNode, endNode, bot);
                route.addTempNodes({botNode});

                if (!route.isEmpty())
                {
                    std::vector<WorldPosition> routePoints;
                    for (auto& p : route.GetNodes())
                        routePoints.push_back(*p->getPosition());
                    testPathToLoop(startPos, endPos, unit, uid, routePoints, "route");
                    return route;
                }
            }
        }
    }

    // Dominant cause over the tried combinations: node graph split, the last
    // walk from an end node to the target, or the first walk to a start node.
    // Turn profile: the same verdict as a count line (an empty scope, only its call count means
    // anything). 2148 of 2587 route plans ended here in the run of 2026-12-14 07:11.
    static uint16_t profFailSlots[3] = { 0, 0, 0 };
    static char const* const profFailNames[3] = { "count route failed end walk", "count route failed no link",
        "count route failed start walk" };
    int profFail = 2;
    if (!badEndNodes.empty() && badEndNodes.size() == endNodes.size())
    {
        LastRouteFail() = "endwalk";
        profFail = 0;
    }
    else if (noRouteCombos && badStartNodes.empty())
    {
        LastRouteFail() = "nolink";
        profFail = 1;
    }
    else
        LastRouteFail() = "startwalk";
    {
        ai::turnprof::SectionScope profCount(profFailSlots[profFail], profFailNames[profFail]);
    }

    sLog.outDetail("TortoiseBots: Travel route unreachable from (map %u, %.1f, %.1f, %.1f) to (map %u, %.1f, %.1f, %.1f): no navigable node combination",
        startPos.getMapId(), startPos.getX(), startPos.getY(), startPos.getZ(),
        endPos.getMapId(), endPos.getX(), endPos.getY(), endPos.getZ());

    return TravelNodeRoute();
}

// AiPlayerbot.TravelPlanSnapshot: whether the plan reads a snapshot of the bot (stage 2 step 1).
TravelPath TravelNodeMap::getFullPath(WorldPosition startPos, WorldPosition endPos, Unit* unit)
{
    int const mode = TravelPlanSnapshotMode();
    if (mode == 0 || !TravelPlanSnapshot::Wanted(unit))
        return getFullPathPlan(startPos, endPos, unit);

    Player* bot = static_cast<Player*>(unit); // Wanted: a player
    TravelPlanSnapshot const snap = [bot]()
    {
        // Turn profile: what taking the snapshot costs (it walks every teleport trigger).
        static uint16_t profTakeSlot = 0;
        ai::turnprof::SectionScope profTake(profTakeSlot, "route plan snapshot");
        return TravelPlanSnapshot::Take(bot);
    }();

    TravelPath path;
    std::string routeFail;
    {
        TravelPlanSnapshot::Scope scope(&snap);
        path = getFullPathPlan(startPos, endPos, unit);
        routeFail = LastRouteFail();
    }
    TravelTrigger::PlanNote const note = LastPlanNote();

    // Mode 2: one plan in 20 is also made the old way, twice. The walk memos and the random
    // uid can make two old-way plans differ on their own; oldSelfDiffer counts that, and differ
    // (snapshot vs old) should match it. The bot always gets the snapshot plan.
    static std::atomic<uint32> plans{ 0 }, sampled{ 0 }, differ{ 0 }, oldSelfDiffer{ 0 };
    // Not after a deadline abort (C1): the shadow plans would run the cut-short search twice more.
    if (mode == 2 && routeFail != "deadline" && !ai::turndeadline::Over() &&
        (plans.fetch_add(1, std::memory_order_relaxed) + 1) % kPlanSnapShadowEvery == 0)
    {
        uint32 const sample = sampled.fetch_add(1, std::memory_order_relaxed) + 1;

        TravelPath oldPath = getFullPathPlan(startPos, endPos, unit);
        std::string const oldFail = LastRouteFail();
        TravelPath oldAgain = getFullPathPlan(startPos, endPos, unit);
        std::string const oldAgainFail = LastRouteFail();
        LastRouteFail() = routeFail; // the caller reads the snapshot plan's verdict
        LastPlanNote() = note;

        if (oldAgain.GetPath() != oldPath.GetPath() || oldAgainFail != oldFail)
            oldSelfDiffer.fetch_add(1, std::memory_order_relaxed);

        if (oldPath.GetPath() != path.GetPath() || oldFail != routeFail)
        {
            differ.fetch_add(1, std::memory_order_relaxed);
            // Which reads moved since the start of the plan (empty: none did).
            std::string const fields = TravelPlanSnapshot::Differ(snap, TravelPlanSnapshot::Take(bot));
            sLog.outBasic("PLANSNAP differ bot=%s map=%u from=%.0f,%.0f to=%.0f,%.0f points=%u/%u/%u fail='%s'/'%s'/'%s' fields='%s'",
                bot->GetName(), startPos.GetMapId(), startPos.getX(), startPos.getY(), endPos.getX(), endPos.getY(),
                uint32(path.GetPath().size()), uint32(oldPath.GetPath().size()), uint32(oldAgain.GetPath().size()),
                routeFail.c_str(), oldFail.c_str(), oldAgainFail.c_str(), fields.c_str());
        }

        if (sample % kPlanSnapSummaryEvery == 0)
            sLog.outBasic("PLANSNAP summary plans=%u sampled=%u differ=%u oldSelfDiffer=%u",
                plans.load(std::memory_order_relaxed), sample, differ.load(std::memory_order_relaxed),
                oldSelfDiffer.load(std::memory_order_relaxed));
    }

    return path;
}

void TravelNodeMap::notePlanRoute(TravelNodeRoute& route) const
{
    auto const storeId = [this](TravelNode* node) -> uint32
    {
        auto const found = storeIds.find(node);
        return found != storeIds.end() ? found->second : 0;
    };
    TravelTrigger::PlanNote& note = LastPlanNote();
    TravelNode* prevNode = nullptr;
    for (TravelNode* node : route.GetNodes())
    {
        if (!prevNode)
        {
            note.fromNode = storeId(node);
            note.fromName = node->getName();
        }
        else if (prevNode->hasPathTo(node) && prevNode->getPathTo(node)->isStubTo(*node->getPosition()))
            note.stubs.emplace_back(storeId(prevNode), storeId(node));
        prevNode = node;
    }
}

std::string TravelNodeMap::savedLinksUnder(BlindWalk::Place const& place)
{
    std::vector<BlindWalk::Point> const& points = place.points;
    uint32 const mapId = place.map;
    if (points.size() < 2)
        return "links -";
    // Only this thread or a waiting map thread writes link paths, so no ReadHold: that is for the think pool.
    std::shared_lock<std::shared_timed_mutex> const lock(m_nMapMtx, std::try_to_lock);
    if (!lock.owns_lock())
        return "links busy";
    // A circle around the walk: a link whose two ends are farther from it than its length allows is passed over unread.
    WorldPosition const middle(mapId, points.front().x, points.front().y, points.front().z);
    float around = 0.0f;
    for (BlindWalk::Point const& p : points)
        around = std::max(around, middle.distance(WorldPosition(mapId, p.x, p.y, p.z)));

    auto const point = [](WorldPosition const& p) { return BlindWalk::Point{ p.getX(), p.getY(), p.getZ() }; };
    // Does a walk link that leaves `node` begin at p, as buildPath puts it into a route?
    auto const beginsAfter = [&point](TravelNode* node, BlindWalk::Point const& p)
    {
        std::size_t const skip = (node->isPortal() ? 1 : 0) + (node->isTransport() ? 1 : 0);
        for (auto const& next : *node->getLinks())
        {
            if (!next.second || next.second->getPathType() != TravelNodePathType::walk || next.second->PathPoints().empty())
                continue;
            std::vector<WorldPosition> const& way = next.second->PathPoints();
            BlindWalk::Point few[3];
            for (std::size_t i = 0; i < 3 && i < way.size(); ++i)
                few[i] = point(way[i]);
            if (BlindWalk::BeginsAt(p, way.size(), skip, few))
                return true;
        }
        return false;
    };

    struct Found { std::size_t first; bool climb; std::string name; };
    std::vector<Found> found;
    for (TravelNode* const node : m_nodes)
    {
        if (node->getPosition()->getMapId() != mapId)
            continue;
        float const fromYd = node->getPosition()->distance(middle);
        for (auto const& one : *node->getLinks())
        {
            TravelNode* const to = one.first;
            TravelNodePath* const link = one.second;
            if (!link || link->getPathType() != TravelNodePathType::walk || link->PathPoints().size() < 2)
                continue;
            float const longest = std::max(link->getDistance(), node->getPosition()->distance(*to->getPosition()));
            if (fromYd + to->getPosition()->distance(middle) > 1.5f * longest + 2.0f * around + 20.0f)
                continue;
            std::size_t first = points.size();
            bool climb = false;
            BlindWalk::StepsOnLink(points, place.standFirst, link->PathPoints().size(),
                [&](std::size_t k) { return point(link->PathPoints()[k]); },
                [&](BlindWalk::Point const& p) { return beginsAfter(to, p); },
                [&](std::size_t i)
                {
                    first = std::min(first, i);
                    climb = climb || (i >= place.climbFrom && i < place.climbTo && BlindWalk::Steep(points[i], points[i + 1]));
                });
            if (first == points.size())
                continue;
            auto const fromId = storeIds.find(node), toId = storeIds.find(to);
            found.push_back({ first, climb, " " + (fromId != storeIds.end() ? std::to_string(fromId->second) : "?") + ">" +
                (toId != storeIds.end() ? std::to_string(toId->second) : "?") });
        }
    }
    if (found.empty())
        return "links -";
    std::sort(found.begin(), found.end(), [](Found const& a, Found const& b) { return a.first != b.first ? a.first < b.first : a.name < b.name; });
    std::string all = "links", climbs;
    for (Found const& one : found)
    {
        all += one.name;
        if (one.climb)
            climbs += one.name;
    }
    return all + ", climb on" + (climbs.empty() ? " -" : climbs);
}

// The areas a place lies in, for a setting by area (AreaList.h). Safe on the think pool: its jobs run only while all ground
// is loaded and stays loaded (ThinkPool::TerrainSafe), and the building models are read under the core's shared lock.
static ai::AreaList::Place AreaPlace(WorldPosition const& pos)
{
    ai::AreaList::Place place;
    AreaTableEntry const* area = pos.GetArea();
    for (std::size_t i = 0; area && i < place.areas.size(); ++i)
    {
        place.areas[i] = area->Id;
        area = area->IsZone() ? nullptr : GetAreaEntryByAreaID(area->ZoneId);
    }
    return place;
}

// AiPlayerbot.LongSearchNodes (LongSearchPolicy.h): the direct way of a plan that began at directUs is counted, and when it
// ended short of the goal on the think pool it is planned once more, with more room. The way that arrives, else empty: the
// plan goes on as without it. With entries in AiPlayerbot.LongSearchAreas the zones and subzones of both ends decide.
static std::vector<WorldPosition> SecondDirectTry(WorldPosition const& startPos, WorldPosition const& endPos, Unit* unit,
    bool arrived, uint64 directUs)
{
    namespace LS = ai::LongSearch;
    if (startPos.GetMapId() > 1 || startPos.GetMapId() != endPos.GetMapId())
        return {};
    bool const onPool = TortoiseBots::GraphCache::InPool();
    LS::NoteWay(LS::Counters(), arrived, onPool, ai::turndeadline::InYieldScope(), startPos.distance(endPos));
    if (arrived || !onPool)
        return {};
    uint32 nodes = LS::Conf().nodes.load(std::memory_order_relaxed);
    ai::AreaList::Place from, to;
    std::shared_ptr<ai::AreaList::List const> const areas = LS::Areas().Get();
    if (areas)
    {
        from = AreaPlace(startPos);
        to = AreaPlace(endPos);
        nodes = ai::AreaList::ValueForWay(*areas, from, to, nodes);
        if (!nodes)
            LS::Counters().leftOutByZone.Add(from.Zone(), to.Zone());
    }
    if (!nodes)
        return {};
    uint64 const untilUs = directUs + uint64(LS::Conf().maxMs.load(std::memory_order_relaxed)) * 1000;
    uint64 const tryUs = LS::NowUs();
    if (tryUs >= untilUs)
    {
        LS::NoteNoTime(LS::Counters());
        return {};
    }

    uint32 const firstType = WorldPosition::LastPathStepType();
    std::vector<WorldPosition> path;
    bool outOfTime = false;
    {
        LS::Try longTry(nodes, LS::Conf().corners.load(std::memory_order_relaxed), untilUs);
        path = endPos.GetPathFromPath({ startPos }, unit, 40);
        outOfTime = longTry.outOfTime;
    }
    bool const won = endPos.isPathTo(path, sPlayerbotAIConfig.spellDistance); // near enough, as for the first try
    uint64 const doneUs = LS::NowUs();
    LS::NoteTry(LS::Counters(), won, outOfTime, doneUs - tryUs, doneUs - directUs);
    if (areas)
        LS::Counters().triesByZone.Add(from.Zone(), to.Zone());
    if (won)
        return path;
    WorldPosition::LastPathStepType() = firstType; // of the answer that stands
    return {};
}

TravelPath TravelNodeMap::getFullPathPlan(WorldPosition startPos, WorldPosition endPos, Unit* unit)
{
    ai::slowturn::RoutePlanTimer planTimer; // the slow turn line's "route plans"
    TravelPath movePath;
    std::vector<WorldPosition> beginPath, endPath;
    LastRouteFail().clear();
    LastPlanNote() = TravelTrigger::PlanNote();

    // C1: the turn deadline already passed (a yield scope of a capped pool turn): no plan this turn,
    // an empty path with LastRouteFail() "deadline", which the move reads as "go on next turn".
    if (ai::turndeadline::Over())
    {
        LastRouteFail() = "deadline";
        ai::turndeadline::NoteAbort(ai::turndeadline::AbortSite::Route);
        return TravelPath();
    }

    // AiPlayerbot.TravelRoads: the way over the road, when it is cheaper than the open country and can be walked. Before the
    // direct try, which takes any trip under 3,000 yd that it can walk. Every other answer plans as before.
    {
        static uint16_t profRoadSlot = 0;
        ai::turnprof::SectionScope profRoads(profRoadSlot, "route by roads");
        TravelPath roadPath;
        TravelRoads::Answer const roads = TravelRoads::Plan(startPos, endPos, unit, TravelPlanSnapshot::For(unit), roadPath);
        if (roads == TravelRoads::Answer::TurnOver)
        {
            LastRouteFail() = "deadline";
            ai::turndeadline::NoteAbort(ai::turndeadline::AbortSite::Route);
            return TravelPath();
        }
        if (roads == TravelRoads::Answer::Taken)
            return roadPath;
    }

    // Turn profile: the direct try by how far the target is, and how often it gets there. It asks
    // the navmesh for up to 40 legs towards the target before any node is looked at (2.7 ms a
    // call in the run of 2026-12-14 06:29, worst 78 ms). The time lines and the "reached" counts
    // (empty scopes: only their call counts mean anything) say at which distances it pays.
    static uint16_t profTrySlots[5] = { 0, 0, 0, 0, 0 };
    static uint16_t profReachedSlots[5] = { 0, 0, 0, 0, 0 };
    static char const* const profTryNames[5] = { "route direct try under 300 yd", "route direct try 300 to 1000 yd",
        "route direct try 1000 to 3000 yd", "route direct try over 3000 yd", "route direct try other map" };
    static char const* const profReachedNames[5] = { "count direct reached under 300 yd", "count direct reached 300 to 1000 yd",
        "count direct reached 1000 to 3000 yd", "count direct reached over 3000 yd", "count direct reached other map" };
    // Another map has a line of its own: no path is asked across maps, so those calls cost nothing
    // and used to pull the average of the over 3,000 yd line down (to run R25 they are in it).
    int profBand = 4;
    if (startPos.GetMapId() == endPos.GetMapId())
    {
        float const sqDirect = startPos.sqDistance(endPos);
        profBand = sqDirect < 300.0f * 300.0f ? 0 : sqDirect < 1000.0f * 1000.0f ? 1 : sqDirect < 3000.0f * 3000.0f ? 2 : 3;
    }

    // Over 3,000 yd the nodes are asked first and the direct try only when they give no route.
    // The try cost 13.9 ms a call there and reached the target 9 times in 183 (run R30,
    // 2026-12-14), 2.6% of all bot time; the route needs nothing from it since the walk to the
    // first node is asked on its own and kept (start walk memo).
    if (profBand == 3)
    {
        // The lock is held to the end of this block: a route holds pointers to nodes. (The old
        // order made the direct try before taking it; here the try is the rare case.)
        T4_SERIAL(); // T5-W W2: in the parallel phase, one route search at a time (RouteSearchScope)
        RouteSearchScope routeSearch;
        std::shared_lock<std::shared_timed_mutex> lock(sTravelNodeMap.m_nMapMtx);
        TortoiseBots::GraphCache::ReadHold cacheHold; // a pool job reads the caches under it (off the pool: nothing)
        TravelNodeRoute route = sTravelNodeMap.GetRoute(startPos, endPos, beginPath, endPath, unit);
        static uint16_t profFarSlots[2] = { 0, 0 };
        {
            ai::turnprof::SectionScope profFar(profFarSlots[route.isEmpty() ? 0 : 1],
                route.isEmpty() ? "count far route not found, direct try" : "count far route found without direct try");
        }
        if (route.isEmpty() && LastRouteFail() == "deadline")
        {
            route.cleanTempNodes();
            return TravelPath();
        }
        // A route that starts with the hearthstone (it begins at the temporary "Bot Pos" node) is
        // what getRoute falls back to when no node can be walked to. The old order walked to a
        // target it could reach before any hearthstone was thought of, so that route waits for
        // the direct try here too.
        bool const hearthRoute = !route.isEmpty() && !route.GetNodes().empty() && route.GetNodes().front()->getName() == "Bot Pos";
        if (!route.isEmpty() && !hearthRoute)
        {
            sTravelNodeMap.notePlanRoute(route);
            movePath = route.buildPath(beginPath, endPath);
            route.cleanTempNodes();
            return movePath;
        }
        // Turn profile: why a far plan falls to the direct try (empty scopes, only the call counts
        // mean anything). Think A/B 3 (2026-12-17): 338 far direct tries, 7.6 s, max 106 ms, none
        // reached the target; these say how many had no node route at all (nolink), which the
        // route check can refuse at pick time (AiPlayerbot.TravelRouteCheckFarNoRoute).
        {
            static uint16_t profWhySlots[5] = { 0, 0, 0, 0, 0 };
            static char const* const profWhyNames[5] = { "count far direct try after no link",
                "count far direct try after end walk", "count far direct try after start walk",
                "count far direct try after hearth route", "count far direct try after other" };
            std::string const& why = LastRouteFail();
            int const whyIndex = hearthRoute ? 3 : why == "nolink" ? 0 : why == "endwalk" ? 1 : why == "startwalk" ? 2 : 4;
            ai::turnprof::SectionScope profWhy(profWhySlots[whyIndex], profWhyNames[whyIndex]);
        }
        // No route over the nodes: the direct try as before.
        std::vector<WorldPosition> directPath;
        {
            ai::turnprof::SectionScope profSection(profTrySlots[profBand], profTryNames[profBand]);
            ai::slowturn::TurnNote& slowNote = ai::slowturn::Current();
            ai::slowturn::PartTimer directTimer(slowNote.directTries, slowNote.directUs);
            directPath = endPos.GetPathFromPath({ startPos }, unit, 8);
        }
        if (endPos.isPathTo(directPath, sPlayerbotAIConfig.spellDistance))
        {
            ai::turnprof::SectionScope profReached(profReachedSlots[profBand], profReachedNames[profBand]);
            // The target can be walked to, so the route's failure is not this plan's: a reason
            // left here would start the off-graph rescue for a bot that has a path.
            LastRouteFail().clear();
            route.cleanTempNodes();
            return TravelPath(directPath);
        }
        if (hearthRoute)
        {
            static uint16_t profHearthSlot = 0;
            {
                ai::turnprof::SectionScope profHearth(profHearthSlot, "count far route by hearthstone");
            }
            sTravelNodeMap.notePlanRoute(route);
            movePath = route.buildPath(beginPath, endPath);
            route.cleanTempNodes();
            return movePath;
        }
        route.cleanTempNodes();
        return TravelPath(directPath);
    }

    uint64 const directUs = ai::LongSearch::NowUs();
    {
        ai::turnprof::SectionScope profSection(profTrySlots[profBand], profTryNames[profBand]);
        // Over 3,000 yd the 40 legs cost 24 ms a call and got there once in
        // 177 calls (run R24b, 2026-12-14 14:24). Eight legs still give what the rest needs from
        // this path: the stretch that leads to the first node of a route, and somewhere to walk
        // to when no route is found.
        uint8 const directLegs = profBand == 3 ? 8 : 40;
        ai::slowturn::TurnNote& slowNote = ai::slowturn::Current();
        ai::slowturn::PartTimer directTimer(slowNote.directTries, slowNote.directUs);
        beginPath = endPos.GetPathFromPath({ startPos }, unit, directLegs);
    }

    bool const directArrived = endPos.isPathTo(beginPath, sPlayerbotAIConfig.spellDistance);
    std::vector<WorldPosition> const secondPath = SecondDirectTry(startPos, endPos, unit, directArrived, directUs);
    if (!secondPath.empty())
        return TravelPath(secondPath);

    if (directArrived) //If we can get within spell distance a longer route won't help.
    {
        ai::turnprof::SectionScope profReached(profReachedSlots[profBand], profReachedNames[profBand]);
        return TravelPath(beginPath);
    }

    //[[Node pathfinding system]]
                //We try to find nodes near the bot and near the end position that have a route between them.
                //Then bot has to move towards/along the route.
    T4_SERIAL(); // T5-W W2: in the parallel phase, one route search at a time (RouteSearchScope)
    RouteSearchScope routeSearch;
    std::shared_lock<std::shared_timed_mutex> lock(sTravelNodeMap.m_nMapMtx);
    TortoiseBots::GraphCache::ReadHold cacheHold; // a pool job reads the caches under it (off the pool: nothing)

    // GetRoute reuses beginPath for the leg to the first node; keep the direct navmesh
    // path so a failed route falls back to it instead of an empty path.
    std::vector<WorldPosition> directPath = beginPath;

    //Find the route of nodes starting at a node closest to the start position and ending at a node closest to the endposition.
    //Also returns longPath: The path from the start position to the first node in the route.
    TravelNodeRoute route = sTravelNodeMap.GetRoute(startPos, endPos, beginPath, endPath, unit);

    if (route.isEmpty())
    {
        route.cleanTempNodes();
        if (LastRouteFail() == "deadline")
            return TravelPath(); // C1: not a failed route; no fallback walk this turn
        return TravelPath(directPath);
    }

    sTravelNodeMap.notePlanRoute(route);
    movePath = route.buildPath(beginPath, endPath);

    route.cleanTempNodes();

    return movePath;
}

bool TravelNodeMap::cropUselessNode(TravelNode* startNode)
{
    if (!startNode->IsLinked() || startNode->IsImportant())
        return false;

    std::vector<TravelNode*> ignore = { startNode };

    for (auto& node : getNodes(*startNode->getPosition(), 5000))
    {
        if (startNode == node)
            continue;

        if (node->GetNodeMap(true).size() > node->GetNodeMap(true, ignore).size())
            return false;
    }

    removeNode(startNode);

    return true;
}

TravelNode* TravelNodeMap::addZoneLinkNode(TravelNode* startNode)
{
    for (auto& path : *startNode->GetPaths())
    {


        TravelNode* endNode = path.first;

        std::string zoneName = startNode->getPosition()->GetAreaName(true, true);
        for (auto& pos : path.second.GetPath())
        {
            std::string newZoneName = pos.GetAreaName(true, true);
            if (zoneName != newZoneName)
            {
                if (!getNode(pos, NULL, 100.0f))
                {
                    std::string nodeName = zoneName + " to " + newZoneName;
                    return sTravelNodeMap.addNode(pos, nodeName, false, true);
                }
                zoneName = newZoneName;
            }

        }
    }

    return NULL;
}

TravelNode* TravelNodeMap::addRandomExtNode(TravelNode* startNode)
{
    std::unordered_map<TravelNode*, TravelNodePath> paths = *startNode->GetPaths();

    if (paths.empty())
        return NULL;

    for (uint32 i = 0; i < 20; i++)
    {
        auto random_it = std::next(std::begin(paths), urand(0, paths.size() - 1));

        TravelNode* endNode = random_it->first;
        std::vector<WorldPosition> path = random_it->second.GetPath();

        if (path.empty())
            continue;

        //Prefer to skip complete links
        if (endNode->hasLinkTo(startNode) && startNode->hasLinkTo(endNode) && !urand(0, 20))
            continue;

        //Prefer to skip no links
        if (!startNode->hasLinkTo(endNode) && !urand(0, 20))
            continue;

        WorldPosition point = path[urand(0, path.size() - 1)];

        if (!getNode(point, NULL, 100.0f))
            return sTravelNodeMap.addNode(point, startNode->GetName(), false, true);
    }

    return NULL;
}

void TravelNodeMap::manageNodes(Unit* bot, bool mapFull)
{
    // T5-W W2 (coder 2's review): a graph mutator (crops, adds and deletes nodes under m_nMapMtx unique) reached from a
    // turn (CheckValuesAction, the "map" strategies): the phase lock first, so the lock order stays phase -> m_nMapMtx
    // and no runner reads a node it deletes.
    T4_SERIAL();
    RouteSearchScope routeSearch;
    bool rePrint = false;

    if (!bot->IsInWorld())
        return;

    // Move plan step 4 (A/B): how often graph upkeep skips a turn because the graph is busy (a pool plan holds
    // m_nMapMtx shared; so does a route search in a bot turn, so misses are not 0 with AsyncMovePlan 0).
    // Accept: AsyncMovePlan 1 near its AsyncMovePlan 0 baseline, and misses under half of the calls.
    TortoiseBots::GraphCache::Stats& gcStats = TortoiseBots::GraphCache::GetStats();
    gcStats.manageCalls.fetch_add(1, std::memory_order_relaxed);
    bool const gotGraph = m_nMapMtx.try_lock();
    if (!gotGraph)
        gcStats.manageMisses.fetch_add(1, std::memory_order_relaxed);

    if (gotGraph)
    {

        TravelNode* startNode;
        TravelNode* newNode;

        for (auto startNode : m_nodes)
        {
            cropUselessNode(startNode);
        }

        //Pick random Node
        for (uint32 i = 0; i < (mapFull ? (uint32)20 : (uint32)1); i++)
        {
            std::vector<TravelNode*> rnodes = getNodes(WorldPosition(bot));

            if (!rnodes.empty())
            {
                uint32 j = urand(0, rnodes.size() - 1);

                startNode = rnodes[j];
                newNode = NULL;

                bool nodeDone = false;

                if (!nodeDone)
                    nodeDone = cropUselessNode(startNode);

                if (!nodeDone && !urand(0, 20))
                    newNode = addZoneLinkNode(startNode);

                if (!nodeDone && !newNode && !urand(0, 20))
                    newNode = addRandomExtNode(startNode);

                rePrint = nodeDone || rePrint || newNode;
            }

        }

        if (rePrint && (mapFull || !urand(0, 20)))
            printMap();

        m_nMapMtx.unlock();
    }

    sTravelNodeMap.m_nMapMtx.lock_shared();

    if (!rePrint && mapFull)
        printMap();

    m_nMapMtx.unlock_shared();
}

void TravelNodeMap::LoadMaps()
{
    // Full-map node generation is disabled in the native module. Individual
    // path requests load only the required navmesh data through WorldPosition.
}

void TravelNodeMap::generateNpcNodes()
{
    std::unordered_map<uint32, GuidPosition> bossMap;

    for (auto& creaturePair : WorldPosition().GetCreaturesNear())
    {
        GuidPosition guidP(creaturePair);
        CreatureInfo const* cInfo = sObjectMgr.GetCreatureTemplate(guidP.GetEntry());

        if (!cInfo)
            continue;

        uint32 flagMask = UNIT_NPC_FLAG_INNKEEPER | UNIT_NPC_FLAG_FLIGHTMASTER | UNIT_NPC_FLAG_SPIRITHEALER | UNIT_NPC_FLAG_SPIRITGUIDE;

        if (cInfo->npc_flags & flagMask)
        {
            std::string nodeName = guidP.GetAreaName(false);

            if (cInfo->npc_flags & UNIT_NPC_FLAG_INNKEEPER)
                nodeName += " innkeeper";
            else if (cInfo->npc_flags & UNIT_NPC_FLAG_FLIGHTMASTER)
                nodeName += " flightMaster";
            else if (cInfo->npc_flags & UNIT_NPC_FLAG_SPIRITHEALER)
                nodeName += " spirithealer";
            else if (cInfo->npc_flags & UNIT_NPC_FLAG_SPIRITGUIDE)
                nodeName += " spiritguide";

            TravelNode* node = sTravelNodeMap.addNode(guidP, nodeName, true, true);
        }
        else if (cInfo->rank == 3)
        {
            std::string nodeName = cInfo->name;

            sTravelNodeMap.addNode(guidP, nodeName, true, true);
        }
        else if (cInfo->rank == 1 && !guidP.isOverworld())
        {
            if (bossMap.find(cInfo->entry) == bossMap.end())
                bossMap[cInfo->entry] = guidP;
            else if (bossMap[cInfo->entry])
                bossMap[cInfo->entry] = GuidPosition();
        }
    }

    for (auto boss : bossMap)
    {
        GuidPosition guidP = boss.second;

        if (!guidP)
            continue;

        CreatureInfo const* cInfo = sObjectMgr.GetCreatureTemplate(guidP.GetEntry());

        if (!cInfo)
            continue;

        std::string nodeName = cInfo->name;

        sTravelNodeMap.addNode(guidP, nodeName, true, true);
    }
}

void TravelNodeMap::generateStartNodes()
{
    std::map<uint8, std::string> startNames;
    startNames[RACE_HUMAN] = "Human";
    startNames[RACE_ORC] = "Orc and Troll";
    startNames[RACE_DWARF] = "Dwarf and Gnome";
    startNames[RACE_NIGHTELF] = "Night Elf";
    startNames[RACE_UNDEAD] = "Undead";
    startNames[RACE_TAUREN] = "Tauren";
    startNames[RACE_GNOME] = "Dwarf and Gnome";
    startNames[RACE_TROLL] = "Orc and Troll";
    startNames[RACE_GOBLIN] = "Goblin";
    startNames[RACE_HIGH_ELF] = "High Elf";

    for (uint32 i = 0; i < MAX_RACES; i++)
    {
        for (uint32 j = 0; j < MAX_CLASSES; j++)
        {
            PlayerInfo const* info = sObjectMgr.GetPlayerInfo(i, j);

            if (!info)
                continue;

             WorldPosition pos(info->mapId, info->positionX, info->positionY, info->positionZ, info->orientation);

            std::string nodeName = startNames[i] + " start";

            sTravelNodeMap.addNode(pos, nodeName, true, true);

            break;
        }
    }
}

void TravelNodeMap::generateAreaTriggerNodes()
{
    //Entrance nodes

    for (uint32 i = 0; i < sAreaTriggerStore.GetNumRows(); i++)
    {
        AreaTriggerEntry const* atEntry = sAreaTriggerStore.LookupEntry(i);
        if (!atEntry)
            continue;

        AreaTriggerTeleport const* at = sObjectMgr.GetAreaTriggerTeleport(i);
        if (!at)
            continue;

        WorldPosition inPos = WorldPosition(atEntry->mapid, atEntry->x, atEntry->y, atEntry->z - 4.0f, 0);

        WorldPosition outPos = WorldPosition(at->destination.mapId, at->destination.x, at->destination.y, at->destination.z, at->destination.o);

        std::string nodeName;

        if (!outPos.isOverworld())
            nodeName = outPos.GetAreaName(false) + " entrance";
        else if (!inPos.isOverworld())
            nodeName = inPos.GetAreaName(false) + " exit";
        else
            nodeName = inPos.GetAreaName(false) + " portal";

        sTravelNodeMap.addNode(inPos, nodeName, true, true);
    }

    //Exit nodes

    for (uint32 i = 0; i < sAreaTriggerStore.GetNumRows(); i++)
    {
        AreaTriggerEntry const* atEntry = sAreaTriggerStore.LookupEntry(i);
        if (!atEntry)
            continue;

        AreaTriggerTeleport const* at = sObjectMgr.GetAreaTriggerTeleport(i);
        if (!at)
            continue;

        WorldPosition inPos = WorldPosition(atEntry->mapid, atEntry->x, atEntry->y, atEntry->z - 4.0f, 0);

        WorldPosition outPos = WorldPosition(at->destination.mapId, at->destination.x, at->destination.y, at->destination.z, at->destination.o);

        std::string nodeName;

        if (!outPos.isOverworld())
            nodeName = outPos.GetAreaName(false) + " entrance";
        else if (!inPos.isOverworld())
            nodeName = inPos.GetAreaName(false) + " exit";
        else
            nodeName = inPos.GetAreaName(false) + " portal";

        TravelNode* outNode = sTravelNodeMap.addNode(outPos, nodeName, true, true); //Exit side, portal exit.

        TravelNode* inNode = sTravelNodeMap.GetNode(inPos, nullptr, 5.0f); //Entry side, portal center.

        //Portal link from area trigger to area trigger destination.
        if (outNode && inNode)
        {
            TravelNodePath travelPath(0.1f, 3.0f, (uint8)TravelNodePathType::areaTrigger, i, true);
            travelPath.setPath({ *inNode->getPosition(), *outNode->getPosition() });
            inNode->setPathTo(outNode, travelPath);
        }
    }
}

void TravelNodeMap::generatePortalNodes()
{
    //Static portals.
    for (auto goData : WorldPosition().GetGameObjectsNear(0, 0))
    {
        GuidPosition go(goData);

        auto data = sGOStorage.LookupEntry<GameObjectInfo>(go.GetEntry());

        if (!data)
            continue;

        if (data->type != GAMEOBJECT_TYPE_SPELLCASTER)
            continue;

        const SpellEntry* pSpellInfo = sServerFacade.LookupSpellInfo(data->spellcaster.spellId);

        if(pSpellInfo->EffectTriggerSpell[0])
            pSpellInfo = sServerFacade.LookupSpellInfo(pSpellInfo->EffectTriggerSpell[0]);

        if (pSpellInfo->Effect[0] != SPELL_EFFECT_TELEPORT_UNITS && pSpellInfo->Effect[1] != SPELL_EFFECT_TELEPORT_UNITS && pSpellInfo->Effect[2] != SPELL_EFFECT_TELEPORT_UNITS)
            continue;

        SpellTargetPosition const* pos = sSpellMgr.GetSpellTargetPosition(pSpellInfo->Id);

        if (!pos)
            continue;

        WorldPosition inPos(go);
        WorldPosition outPos(pos);

        TravelNode* inNode = sTravelNodeMap.addNode(inPos, data->name, true, true);
        TravelNode* outNode = sTravelNodeMap.addNode(outPos, data->name, true, true);

        TravelNodePath travelPath(0.1f, 3.0f, (uint8)TravelNodePathType::staticPortal, go.GetEntry(), true);
        travelPath.setPath({ *inNode->getPosition(), *outNode->getPosition() });
        inNode->setPathTo(outNode, travelPath);
    }

    //Portal spell destinations.
    for (uint32 i = 0; i < GetSpellStore()->GetMaxEntry(); ++i)
    {
        const SpellEntry* pSpellInfo = GetSpellStore()->LookupEntry<SpellEntry>(i);

        if (!pSpellInfo)
            continue;

        if (pSpellInfo->EffectTriggerSpell[0])
            pSpellInfo = sServerFacade.LookupSpellInfo(pSpellInfo->EffectTriggerSpell[0]);

        if (!pSpellInfo)
            continue;

        if (pSpellInfo->Effect[0] != SPELL_EFFECT_TELEPORT_UNITS && pSpellInfo->Effect[1] != SPELL_EFFECT_TELEPORT_UNITS && pSpellInfo->Effect[2] != SPELL_EFFECT_TELEPORT_UNITS)
            continue;

        SpellTargetPosition const* pos = sSpellMgr.GetSpellTargetPosition(pSpellInfo->Id);

        if (!pos)
            continue;

        WorldPosition outPos(pos);

        if (outPos.isOverworld() && outPos.currentHeight() > 0.5f && outPos.currentHeight() < 50.0f)
        {
            sLog.outError("%s adjusting height down from %f", pSpellInfo->SpellName[0].c_str(), outPos.currentHeight());
            outPos.setZ(outPos.getZ() - outPos.currentHeight() + 0.5f);
        }

        TravelNode* destNode = sTravelNodeMap.addNode(outPos, pSpellInfo->SpellName[0], true, true);
    }
}

void TravelNodeMap::makeDockNode(TravelNode* node, WorldPosition pos, std::string dockName, uint32 transportEntry)
{
    pos.loadMapAndVMap(0);
    WorldPosition exitPos = pos;

    if (exitPos.ClosestCorrectPoint(20.0f, 1.0f, 0))
    {
        TravelNode* exitNode = getNode(exitPos, nullptr, 1.0f);

        if (!exitNode) //Only add paths if we are adding a new node or
        {
            exitNode = sTravelNodeMap.addNode(exitPos, node->GetName() + dockName, true, false);

            //The path is part of the transport. pathObject used to be hardcoded to 0,
            //which left the dock hop unable to say which vehicle it meant: UseTransport
            //was then called with entry 0 and fell into getTransports(0), scanning every
            //gameobject spawn on the map instead of resolving the one vehicle. The Deeprun
            //Tram fails exactly there - the bot reaches the platform fine and only the last
            //step cannot decide which of the six cars to board.
            TravelNodePath travelPath(exitPos.distance(pos), 0.1f, (uint8)TravelNodePathType::transport, transportEntry, true);
            travelPath.setComplete(true);
            travelPath.setPath({ exitPos, pos });
            exitNode->setPathTo(node, travelPath, true);
            travelPath.setPath({ pos, exitPos });
            node->setPathTo(exitNode, travelPath, true);
            node->setLinked(true);
        }
    }
}

void TravelNodeMap::generateTransportNodes()
{
    for (uint32 entry = 1; entry <= sGOStorage.GetMaxEntry(); ++entry)
    {
        auto data = sGOStorage.LookupEntry<GameObjectInfo>(entry);

        if (data && (data->type == GAMEOBJECT_TYPE_TRANSPORT || data->type == GAMEOBJECT_TYPE_MO_TRANSPORT))
        {
            if (data->displayId == 808) //Remove plunger
                continue;

            uint32 pathId = data->moTransport.taxiPathId;
            float moveSpeed = data->moTransport.moveSpeed;
            if (pathId >= sTaxiPathNodesByPath.size())
                continue;

            TaxiPathNodeList const& path = sTaxiPathNodesByPath[pathId];

            std::vector<WorldPosition> ppath;
            TravelNode* prevNode = nullptr;

            if (path.empty())
            {
                sLog.outDebug("Skipping transport entry %u: the Tortoise core exposes no transport animation path.", entry);
                continue;
            }

            // Boats/Zepelins
            {
                //Loop over the path and connect stop locations.
                for (size_t pathIndex = 0; pathIndex < path.size(); ++pathIndex)
                {
                    auto& p = path[pathIndex];
                    WorldPosition pos = WorldPosition(p.mapid, p.x, p.y, p.z, 0);

                    if (prevNode)
                    {
                        ppath.push_back(pos);
                    }

                    if (p.delay > 0)
                    {
                        TravelNode* node = sTravelNodeMap.addNode(pos, data->name, true, true, true, entry);

                        WorldPosition exitPos = pos;

                        if (data->displayId == 3015)  //Boat
                            exitPos.setZ(exitPos.getZ() + 6.0f);
                        else if (data->displayId == 3031) //Zepelin
                            exitPos.setZ(exitPos.getZ() - 17.0f);
                        else if (data->displayId == 7087) //Moonspray
                            exitPos.setZ(exitPos.getZ() + 4.88f);

                        makeDockNode(node, exitPos, "dock", entry);

                        if (!prevNode)
                        {
                            ppath.push_back(pos);
                        }
                        else
                        {
                            TravelNodePath travelPath(0.1f, 0.0, (uint8)TravelNodePathType::transport, entry, true);
                            travelPath.setPathAndCost(ppath, moveSpeed);
                            prevNode->setPathTo(node, travelPath);
                            ppath.clear();
                            ppath.push_back(pos);
                        }

                        prevNode = node;
                    }
                }

                if (prevNode)
                {
                    //Continue from start until first stop and connect to end.
                    for (size_t pathIndex = 0; pathIndex < path.size(); ++pathIndex)
                    {
                        auto& p = path[pathIndex];
                        WorldPosition pos = WorldPosition(p.mapid, p.x, p.y, p.z, 0);

                        //if (data->displayId == 3015)
                        //    pos.setZ(pos.getZ() + 6.0f);
                        //else if (data->displayId == 3031)
                        //    pos.setZ(pos.getZ() - 17.0f);

                        ppath.push_back(pos);

                        if (p.delay > 0)
                        {
                            TravelNode* node = sTravelNodeMap.GetNode(pos, NULL, 5.0f);

                            if (node != prevNode) {
                                TravelNodePath travelPath(0.1f, 0.0, (uint8)TravelNodePathType::transport, entry, true);
                                travelPath.setPathAndCost(ppath, moveSpeed);

                                prevNode->setPathTo(node, travelPath);
                            }
                        }
                    }
                }
                ppath.clear();
            }
        }
    }
}

void TravelNodeMap::generateZoneMeanNodes()
{
    //Zone means
    for (auto& [entry, dests] :sTravelMgr.GetExploreLocs())
    {
        std::vector<WorldPosition*> points;
        for (auto& dest : dests)
        {
            for (auto p : dest->GetPoints())
                if (!p->IsUnderWater())
                    points.push_back(p);

            if (points.empty())
                points = dest->GetPoints();
        }

        WorldPosition  pos = WorldPosition(points, WP_MEAN_CENTROID);

        TravelNode* node = sTravelNodeMap.addNode(pos, pos.GetAreaName(), true, true, false);
    }
}

void TravelNodeMap::addManualNodes()
{
    TravelNode* node;
    node = sTravelNodeMap.addNode(WorldPosition(0, -10416.45f, -3832.53f, -36.92f), "c1-Sunken Temple", true, false);
    node = sTravelNodeMap.addNode(WorldPosition(0, -10408.70f, -3834.29f, -44.69f), "c2-Sunken Temple", true, false);
    node = sTravelNodeMap.addNode(WorldPosition(0, -10325.23f, -3865.86f, -44.45f), "c3-Sunken Temple", true, false);
    //otherNode = sTravelNodeMap.addNode(WorldPosition(0, -10319.19f, -3868.16f, -40.90f), "c4-Sunken temple", true, false);

    node = sTravelNodeMap.addNode(WorldPosition(0, -11367.45f, 1617.10f, 71.22f), "c1-Deadmine exit", true, false);
    node = sTravelNodeMap.addNode(WorldPosition(0, -11367.12f, 1610.48f, 76.63f), "c2-Deadmine exit", true, false);
    node = sTravelNodeMap.addNode(WorldPosition(0, -11381.49f, 1584.11f, 82.10f), "c3-Deadmine exit", true, false);
    node = sTravelNodeMap.addNode(WorldPosition(0, -11379.64f, 1578.79f, 87.84f), "c4-Deadmine exit", true, false);
    node = sTravelNodeMap.addNode(WorldPosition(0, -11340.23f, 1571.61f, 94.44f), "c5-Deadmine exit", true, false);

    node = sTravelNodeMap.addNode(WorldPosition(1, -3034.70f, 144.04f, 70.87f), "c-Tauren start", true, false);
    node = sTravelNodeMap.addNode(WorldPosition(1, -1424.04f, 2945.01f, 134.54f), "c-Maraudon", true, false);

    node = sTravelNodeMap.addNode(WorldPosition(1, 4158.01f, 877.60f, -20.68f), "c1-Blackfathom Deeps", true, false);
    node = sTravelNodeMap.addNode(WorldPosition(1, 4156.60f, 909.89f, -20.97f), "c2-Blackfathom Deeps", true, false);
    node = sTravelNodeMap.addNode(WorldPosition(1, 4157.46f, 916.44f, -17.40f), "c3-Blackfathom Deeps", true, false);

    node = sTravelNodeMap.addNode(WorldPosition(1, -3626.39f, 917.37f, 150.13f), "c1-Dire Maul", true, false);
    TravelNode* otherNode;
    otherNode = sTravelNodeMap.addNode(WorldPosition(1, -3628.08f, 919.55f, 137.84f), "c2-Dire Maul", true, false);
    node->setPathTo(otherNode);

    node = sTravelNodeMap.addNode(WorldPosition(1, -588.53f, -2037.69f, 57.60f), "c1-Wailing Caverns", true, false);

    node = sTravelNodeMap.addNode(WorldPosition(1, 7016.75f, -2153.84f, 595.09f), "c1-Timbermaw Hold", true, false);


}

void TravelNodeMap::generateNodes()
{
    sLog.outString("-Generating Start nodes");
    generateStartNodes();
    sLog.outString("-Generating npc nodes");
    generateNpcNodes();
    sLog.outString("-Generating area trigger nodes");
    generateAreaTriggerNodes();
    sLog.outString("-Generating transport nodes");
    generateTransportNodes();
    sLog.outString("-Generating zone mean nodes");
    generateZoneMeanNodes();
    sLog.outString("-Generating static portal nodes");
    generatePortalNodes();
    sLog.outString("-Adding manually defined nodes");
    addManualNodes();
}

namespace
{
// Startup walk-link pathfinder: Detour straight on the navmesh, no Unit, no
// Map. Per-pair corridor tiles stream in via MMapManager::loadMap (single
// thread at startup). Filter matches a walking player: include NAV_GROUND
// plus NAV_WATER; extents and 3 yd ceiling mirror PathInfo::FindWalkPoly.
struct TravelDetourPath
{
    PathType type = PATHFIND_BLANK;
    std::vector<WorldPosition> points;
    bool straight = false; // the navmesh's answer was one straight line (two points)
};

// How often a straight line was kept as its two points because the edge points did not fit the
// buffer or the second request failed. Shown in the bridge and road check summaries: such a link
// would be stored without the ground between its ends.
std::atomic<uint32>& TravelStraightWithoutEdgePoints()
{
    static std::atomic<uint32> count{ 0 };
    return count;
}

// edgePoints: when the answer is one straight line, ask for it again with a point at every
// polygon edge it crosses. Two points say nothing of the ground between them: a stored link's
// creature levels are read near its points, and a bot that falls back to the stored points would
// walk a line through the air over any dip. The generator does not ask for them (it refuses a
// two-point answer outright, see LinkTravelNodesDetour).
TravelDetourPath FindTravelWalkPath(uint32 mapId, WorldPosition const& start, WorldPosition const& end, bool edgePoints = false)
{
    TravelDetourPath out;

    MMAP::MMapManager* mmap = MMAP::MMapFactory::createOrGetMMapManager();
    if (!mmap)
        return out;

    start.loadMapAndVMaps(end, 0);

    dtNavMesh const* navMesh = mmap->GetNavMesh(mapId);
    dtNavMeshQuery const* query = mmap->GetNavMeshQuery(mapId);
    if (!navMesh || !query)
        return out;

    dtQueryFilter filter;
    filter.setIncludeFlags(NAV_GROUND | NAV_WATER);
    filter.setExcludeFlags(0);

    float startPt[VERTEX_SIZE] = { start.getY(), start.getZ(), start.getX() };
    float endPt[VERTEX_SIZE] = { end.getY(), end.getZ(), end.getX() };

    float extents[VERTEX_SIZE] = { 5.0f, 10.0f, 5.0f };
    float closestStart[VERTEX_SIZE] = { 0.0f, 0.0f, 0.0f };
    float closestEnd[VERTEX_SIZE] = { 0.0f, 0.0f, 0.0f };
    dtPolyRef startPoly = INVALID_POLYREF, endPoly = INVALID_POLYREF;
    if (dtStatusFailed(query->findNearestPoly(startPt, extents, &filter, &startPoly, closestStart)) || !startPoly)
        return out;
    if (!ai::TravelGenPolySnapAllowed(startPt[1], closestStart[1]))
        return out;
    if (dtStatusFailed(query->findNearestPoly(endPt, extents, &filter, &endPoly, closestEnd)) || !endPoly)
        return out;
    if (!ai::TravelGenPolySnapAllowed(endPt[1], closestEnd[1]))
        return out;

    int tx = 0, ty = 0;
    navMesh->calcTileLoc(startPt, &tx, &ty);
    if (!navMesh->getTileAt(tx, ty, 0))
        return out;
    navMesh->calcTileLoc(endPt, &tx, &ty);
    if (!navMesh->getTileAt(tx, ty, 0))
        return out;

    dtPolyRef polyPath[MAX_PATH_LENGTH];
    uint32 polyCount = 0;
    dtStatus pathStatus = query->findPath(startPoly, endPoly, closestStart, closestEnd, &filter, polyPath, (int*)&polyCount, MAX_PATH_LENGTH);
    if (dtStatusFailed(pathStatus) || !polyCount)
        return out;

    out.type = (polyPath[polyCount - 1] == endPoly) ? PATHFIND_NORMAL : PATHFIND_INCOMPLETE;

    float straight[MAX_POINT_PATH_LENGTH * VERTEX_SIZE];
    uint8 flags[MAX_POINT_PATH_LENGTH];
    dtPolyRef straightPolys[MAX_POINT_PATH_LENGTH];
    int straightCount = 0;
    if (dtStatusFailed(query->findStraightPath(closestStart, closestEnd, polyPath, polyCount, straight, flags, straightPolys, &straightCount, MAX_POINT_PATH_LENGTH)) || straightCount < 2)
        return out;

    out.straight = straightCount == 2;
    if (out.straight && edgePoints)
    {
        // Kept only when it is whole: a buffer too small would cut the line short of its end.
        float edge[MAX_POINT_PATH_LENGTH * VERTEX_SIZE];
        int edgeCount = 0;
        dtStatus const edgeStatus = query->findStraightPath(closestStart, closestEnd, polyPath, polyCount, edge, flags, straightPolys,
            &edgeCount, MAX_POINT_PATH_LENGTH, DT_STRAIGHTPATH_ALL_CROSSINGS);
        if (!dtStatusFailed(edgeStatus) && !dtStatusDetail(edgeStatus, DT_BUFFER_TOO_SMALL) && edgeCount >= 2)
        {
            // Thinned to about a point every 15 yd: closer points look at the same creatures
            // again and add rows for nothing. A point that lies over 2 yd above or below the
            // line from the last one kept to the one after it stays, so dips and crests do.
            int kept = 0; // the first point stays where it is
            for (int i = 1; i < edgeCount; ++i)
            {
                float const* last = &edge[kept * VERTEX_SIZE];
                float const* here = &edge[i * VERTEX_SIZE];
                bool keep = i == edgeCount - 1;
                if (!keep)
                {
                    float const dx = here[0] - last[0], dz = here[2] - last[2];
                    float const flat = sqrtf(dx * dx + dz * dz);
                    float const* next = &edge[(i + 1) * VERTEX_SIZE];
                    float const nx = next[0] - last[0], nz = next[2] - last[2];
                    float const flatNext = sqrtf(nx * nx + nz * nz);
                    float const lineHeight = flatNext > 0.0f ? last[1] + (next[1] - last[1]) * (flat / flatNext) : last[1];
                    keep = flat >= 15.0f || fabsf(here[1] - lineHeight) > 2.0f;
                }
                if (keep)
                {
                    ++kept;
                    if (kept != i)
                        memcpy(&edge[kept * VERTEX_SIZE], here, sizeof(float) * VERTEX_SIZE);
                }
            }
            edgeCount = kept + 1;
            memcpy(straight, edge, sizeof(float) * VERTEX_SIZE * edgeCount);
            straightCount = edgeCount;
        }
        else
            ++TravelStraightWithoutEdgePoints();
    }

    out.points.reserve(straightCount);
    for (int i = 0; i < straightCount; ++i)
        out.points.emplace_back(mapId, straight[i * VERTEX_SIZE + 2], straight[i * VERTEX_SIZE], straight[i * VERTEX_SIZE + 1]);

    return out;
}

// Why a node cannot start or end a walk path, by the rules of FindTravelWalkPath: 0 = it can,
// 1 = no navmesh for the map, 2 = no tile under it, 3 = no walkable polygon within the search
// box (5 yd sideways, 10 up and down), 4 = the nearest polygon is too far above it.
// nearest = how far away a walkable polygon is when looked for in a wide box (40 yd sideways,
// 60 up and down); -1 when there is none even there.
int TravelWalkSnapClass(WorldPosition const& pos, float& nearest, float& nearestDz)
{
    nearest = -1.0f;
    nearestDz = 0.0f;
    MMAP::MMapManager* mmap = MMAP::MMapFactory::createOrGetMMapManager();
    if (!mmap)
        return 1;
    pos.loadMapAndVMaps(pos, 0);
    dtNavMesh const* navMesh = mmap->GetNavMesh(pos.GetMapId());
    dtNavMeshQuery const* query = mmap->GetNavMeshQuery(pos.GetMapId());
    if (!navMesh || !query)
        return 1;
    dtQueryFilter filter;
    filter.setIncludeFlags(NAV_GROUND | NAV_WATER);
    filter.setExcludeFlags(0);
    float pt[VERTEX_SIZE] = { pos.getY(), pos.getZ(), pos.getX() };
    float wide[VERTEX_SIZE] = { 40.0f, 60.0f, 40.0f };
    float closest[VERTEX_SIZE] = { 0.0f, 0.0f, 0.0f };
    dtPolyRef poly = INVALID_POLYREF;
    if (!dtStatusFailed(query->findNearestPoly(pt, wide, &filter, &poly, closest)) && poly)
    {
        float const dx = closest[2] - pt[2], dy = closest[0] - pt[0];
        nearestDz = closest[1] - pt[1];
        nearest = sqrtf(dx * dx + dy * dy + nearestDz * nearestDz);
    }
    int tx = 0, ty = 0;
    navMesh->calcTileLoc(pt, &tx, &ty);
    if (!navMesh->getTileAt(tx, ty, 0))
        return 2;
    float extents[VERTEX_SIZE] = { 5.0f, 10.0f, 5.0f };
    poly = INVALID_POLYREF;
    if (dtStatusFailed(query->findNearestPoly(pt, extents, &filter, &poly, closest)) || !poly)
        return 3;
    if (!ai::TravelGenPolySnapAllowed(pt[1], closest[1]))
        return 4;
    return 0;
}

bool LinkTravelNodesDetour(TravelNode* startNode, TravelNode* endNode)
{
    TravelNodePath* forward = startNode->getPathTo(endNode);
    if (forward->getComplete())
        return startNode->hasLinkTo(endNode);

    std::vector<WorldPosition> path = forward->GetPath();
    WorldPosition startPos = *startNode->getPosition();
    WorldPosition endPos = *endNode->getPosition();
    if (path.empty())
        path = { startPos };

    std::vector<WorldPosition> fullPath = path;
    WorldPosition currentPos = fullPath.back();
    for (uint8 attempt = 0; attempt < 40; ++attempt)
    {
        if (currentPos.GetMapId() != endPos.GetMapId())
        {
            fullPath.clear();
            break;
        }
        TravelDetourPath step = FindTravelWalkPath(currentPos.GetMapId(), currentPos, endPos);
        if (step.points.empty() || (step.type != PATHFIND_NORMAL && step.type != PATHFIND_INCOMPLETE))
            break;
        if (currentPos.distance(step.points.back()) < sPlayerbotAIConfig.targetPosRecalcDistance)
            break;
        fullPath.insert(fullPath.end(), std::next(step.points.begin()), step.points.end());
        if (endPos.isPathTo(step.points))
            break;
        currentPos = step.points.back();
    }
    path = fullPath;

    bool canPath = endPos.isPathTo(path);

    if (!canPath && !startNode->isTransport() && !startNode->getAreaTriggerId() && (endNode->GetAreaTriggerId() || endNode->IsTransport()))
    {
        if (endPos.isPathTo(path, 20.0f))
        {
            if (path.back().distance(endPos) > 1.0f)
                path.push_back((endPos + path.back()) * 0.5f);
            path.push_back(endPos);
            canPath = true;
        }
    }

    if (canPath && ai::TravelGenIsTwoPointJump(path.size(), startNode->getDistance(endNode)))
        canPath = false;

    if (canPath && path.size() > 2)
    {
        WorldPosition firstPos = path.front();
        WorldPosition secondPos = path[1];
        float vDist = fabsf(firstPos.getZ() - secondPos.getZ());
        float hDist = firstPos.fDist(secondPos);
        if (ai::TravelGenEndpointStepTooSteep(vDist, hDist))
            canPath = false;
        else
        {
            WorldPosition lastPos = path.back();
            WorldPosition prevPos = path[path.size() - 2];
            float vEnd = fabsf(lastPos.getZ() - prevPos.getZ());
            float hEnd = lastPos.fDist(prevPos);
            if (ai::TravelGenEndpointStepTooSteep(vEnd, hEnd))
                canPath = false;
        }
    }

    forward->setPath(path);
    forward->setComplete(canPath);

    if (!endNode->hasPathTo(startNode))
    {
        TravelNodePath* back = endNode->setPathTo(startNode, TravelNodePath(), false);
        std::vector<WorldPosition> backPath = path;
        std::reverse(backPath.begin(), backPath.end());
        back->setPath(backPath);
        back->setComplete(canPath);
        if (canPath)
            endNode->setLinkTo(startNode);
    }
    TravelNodePath* backNodePath = endNode->GetPathTo(startNode);

    if (!canPath)
    {
        std::vector<WorldPosition> backPath = backNodePath->GetPath();
        if (!backPath.empty())
        {
            if (backNodePath->getComplete())
            {
                std::reverse(backPath.begin(), backPath.end());
                path = backPath;
                canPath = backNodePath->getComplete();
            }
            else if (path.back().distance(backPath.back()) < 5.0f)
            {
                std::reverse(backPath.begin(), backPath.end());
                path.insert(path.end(), backPath.begin(), backPath.end());
                canPath = true;
            }
        }
    }

    forward->setPath(path);
    forward->setComplete(canPath);

    if (canPath && !startNode->hasLinkTo(endNode))
        startNode->setLinkTo(endNode);

    if (!forward->GetCalculated())
        forward->calculateCost(true);

    return canPath;
}

// --- Bridge dry run (AiPlayerbot.TravelGraphBridge = 1) -------------------------------------
// The loaded graph is in pieces (TRAVELGRAPH log, 2026-12-14: on Kalimdor about 336 of 537
// nodes are in the main piece, whole zones are islands), so a bot in or bound for an island
// never gets a node route. The dry run says which walk links would join the pieces. It adds
// nothing to the graph and saves nothing: every line is a proposal to read first.

// The walk path from one position to another as LinkTravelNodesDetour finds it (navmesh over
// ground and water, up to 40 chained steps), with the same refusals: it must arrive, it is not
// a two-point jump, and its first and last step are not too steep. Touches no node.
// One straight line on the navmesh is a path here. The generator refuses a two-point answer as a
// jump, a rule from the time a failed path came back as a two-point shortcut; FindTravelWalkPath
// only answers with a real corridor of polygons, so two points mean a clear straight walk (Jeff's
// walked trail, 2026-12-14: T3 to T4, 108 yd along the road out of Hammerfall, was refused both
// ways by that rule). Such a line is taken with a point at every polygon edge it crosses.
// wasStraight says when the whole path was one such line.
bool ProbeTravelWalkLink(WorldPosition const& startPos, WorldPosition const& endPos, std::vector<WorldPosition>& path,
    bool* wasStraight = nullptr)
{
    if (wasStraight)
        *wasStraight = false;
    bool oneStraightStep = false;
    uint32 steps = 0;
    path = { startPos };
    if (startPos.GetMapId() != endPos.GetMapId())
        return false;
    WorldPosition currentPos = startPos;
    for (uint8 attempt = 0; attempt < 40; ++attempt)
    {
        TravelDetourPath step = FindTravelWalkPath(currentPos.GetMapId(), currentPos, endPos, true);
        if (step.points.empty() || (step.type != PATHFIND_NORMAL && step.type != PATHFIND_INCOMPLETE))
            break;
        if (currentPos.distance(step.points.back()) < sPlayerbotAIConfig.targetPosRecalcDistance)
            break;
        oneStraightStep = ++steps == 1 && step.straight;
        path.insert(path.end(), std::next(step.points.begin()), step.points.end());
        if (endPos.isPathTo(step.points))
            break;
        currentPos = step.points.back();
    }
    if (!endPos.isPathTo(path))
        return false;
    if (wasStraight)
        *wasStraight = oneStraightStep;
    if (path.size() == 2)
    {
        // Both ends in one polygon: the steep rule for the one segment there is.
        if (ai::TravelGenEndpointStepTooSteep(fabsf(path[0].getZ() - path[1].getZ()), path[0].fDist(path[1])))
            return false;
    }
    if (path.size() > 2)
    {
        if (ai::TravelGenEndpointStepTooSteep(fabsf(path[0].getZ() - path[1].getZ()), path[0].fDist(path[1])))
            return false;
        WorldPosition const& last = path.back();
        WorldPosition const& prev = path[path.size() - 2];
        if (ai::TravelGenEndpointStepTooSteep(fabsf(last.getZ() - prev.getZ()), last.fDist(prev)))
            return false;
    }
    return true;
}

// AiPlayerbot.TravelRoadCandidateFile: places that might become travel nodes (read off the
// painted zone maps by a script, or a player's recorded trail), tested against the navmesh. Log
// only: nothing is added to the graph and nothing is saved.
// A place's height in the file is terrain height, so on a bridge or a raised road it can lie far
// under the floor: the highest ground from 65 yd above to 25 yd below is taken, and the height it
// came to rest at is logged. A column z instead of z_ground means heights someone stood at.
void LogTravelRoadCandidates(std::vector<TravelNode*> const& allNodes, std::string const& fileName)
{
    constexpr float kLinkRange = 400.0f;   // how far a neighbour or a node may be
    constexpr uint32 kNeighbours = 4;      // nearest places tried from each place
    constexpr uint32 kNodes = 3;           // nearest travel nodes tried from each place
    constexpr uint32 kMaxPlaces = 2000;

    TravelStraightWithoutEdgePoints() = 0; // counted for this check alone
    std::ifstream in(fileName);
    if (!in)
    {
        sLog.outError("TRAVELROAD cannot open '%s'", fileName.c_str());
        return;
    }
    auto const split = [](std::string const& text)
    {
        std::vector<std::string> parts;
        std::string part;
        std::istringstream stream(text);
        while (std::getline(stream, part, '\t'))
        {
            while (!part.empty() && (part.back() == '\r' || part.back() == ' '))
                part.pop_back();
            parts.push_back(part);
        }
        return parts;
    };
    std::string line;
    std::getline(in, line);
    std::vector<std::string> const header = split(line);
    auto const column = [&header](char const* name)
    {
        for (size_t i = 0; i < header.size(); ++i)
            if (header[i] == name)
                return static_cast<int>(i);
        return -1;
    };
    // z_ground = terrain height read off map data: the road can lie above it (a bridge), so the
    // highest ground near it is taken. z = a height someone stood at: the nearest ground is taken.
    bool const exactZ = column("z_ground") < 0;
    int const colMap = column("map"), colX = column("x"), colY = column("y"), colZ = exactZ ? column("z") : column("z_ground");
    int const colName = column("cand"), colZone = column("zone");
    if (colMap < 0 || colX < 0 || colY < 0 || colZ < 0)
    {
        sLog.outError("TRAVELROAD '%s' needs the columns map, x, y and z_ground (or z) in its first line", fileName.c_str());
        return;
    }

    struct Place
    {
        std::string name;
        WorldPosition pos;
        bool onMesh = false;
    };
    std::vector<Place> places;
    uint32 badLines = 0, linesOverLimit = 0;
    auto const readNumber = [](std::string const& text, float& value)
    {
        char* end = nullptr;
        value = strtof(text.c_str(), &end);
        return end != text.c_str() && *end == 0;
    };
    while (std::getline(in, line))
    {
        if (places.size() >= kMaxPlaces)
        {
            ++linesOverLimit;
            continue;
        }
        std::vector<std::string> const parts = split(line);
        int const needed = std::max(std::max(colMap, colX), std::max(colY, colZ));
        if (static_cast<int>(parts.size()) <= needed)
        {
            if (!line.empty())
                ++badLines;
            continue;
        }
        Place place;
        place.name = colName >= 0 && colName < static_cast<int>(parts.size()) ? "c" + parts[colName] : "c" + std::to_string(places.size());
        if (colZone >= 0 && colZone < static_cast<int>(parts.size()))
            place.name = parts[colZone] + " " + place.name;
        float mapNumber = 0.0f, x = 0.0f, y = 0.0f, z = 0.0f;
        if (!readNumber(parts[colMap], mapNumber) || mapNumber < 0.0f || !readNumber(parts[colX], x) ||
            !readNumber(parts[colY], y) || !readNumber(parts[colZ], z))
        {
            ++badLines;
            continue;
        }
        uint32 const mapId = static_cast<uint32>(mapNumber);
        place.pos = WorldPosition(mapId, x, y, z);

        // Where the navmesh has ground for it.
        MMAP::MMapManager* mmap = MMAP::MMapFactory::createOrGetMMapManager();
        place.pos.loadMapAndVMaps(place.pos, 0);
        dtNavMeshQuery const* query = mmap ? mmap->GetNavMeshQuery(mapId) : nullptr;
        if (query)
        {
            dtQueryFilter filter;
            filter.setIncludeFlags(NAV_GROUND | NAV_WATER);
            filter.setExcludeFlags(0);
            // The nearest polygon to a terrain height under a bridge is the gorge floor or the
            // river, not the deck (review by the wow session). So for terrain heights the look
            // starts 60 yd above and comes down in slices 10 yd thick: the first ground met is the
            // highest. A height someone stood at is looked up as it is.
            float closest[VERTEX_SIZE] = { 0.0f, 0.0f, 0.0f };
            dtPolyRef poly = INVALID_POLYREF;
            if (exactZ)
            {
                float pt[VERTEX_SIZE] = { y, z, x };
                float box[VERTEX_SIZE] = { 5.0f, 5.0f, 5.0f };
                if (dtStatusFailed(query->findNearestPoly(pt, box, &filter, &poly, closest)))
                    poly = INVALID_POLYREF;
            }
            else
            {
                for (float above = 60.0f; above >= -20.0f && !poly; above -= 10.0f)
                {
                    float pt[VERTEX_SIZE] = { y, z + above, x };
                    float box[VERTEX_SIZE] = { 5.0f, 5.0f, 5.0f };
                    if (dtStatusFailed(query->findNearestPoly(pt, box, &filter, &poly, closest)))
                        poly = INVALID_POLYREF;
                }
            }
            if (poly)
            {
                place.onMesh = true;
                place.pos = WorldPosition(mapId, closest[2], closest[0], closest[1]);
                float const dx = closest[2] - x, dy = closest[0] - y;
                sLog.outString("TRAVELROAD place [%s] map=%u at %.1f %.1f: ground at z=%.1f (file z=%.1f, moved %.1f yd sideways)",
                    place.name.c_str(), mapId, x, y, closest[1], z, sqrtf(dx * dx + dy * dy));
            }
        }
        if (!place.onMesh)
            sLog.outString("TRAVELROAD place [%s] map=%u at %.1f %.1f z=%.1f: NO walkable ground within 5 yd sideways (looked from 65 yd above to 25 yd below a terrain height, 5 yd up and down of a height stood at)",
                place.name.c_str(), mapId, x, y, z);
        places.push_back(place);
    }

    auto const pathLength = [](std::vector<WorldPosition> const& path)
    {
        float length = 0.0f;
        for (size_t i = 1; i < path.size(); ++i)
            length += path[i - 1].distance(path[i]);
        return length;
    };
    uint32 straightLinks = 0;
    float lastWalked = 0.0f; // walked yards of the link tryLink found last
    // The links found, with their walked yards: place to place (both ways) and place to node.
    std::vector<std::vector<std::pair<uint32, float>>> placeLinks(places.size());
    std::vector<std::vector<std::pair<TravelNode*, float>>> nodeLinks(places.size());
    // One try, both ways; a link counts when either way has a path (ground is the same both
    // ways on these maps; a one-way result is the probe giving up).
    auto const tryLink = [&](WorldPosition const& from, WorldPosition const& to, char const* fromName, char const* toName)
    {
        std::vector<WorldPosition> there, back;
        bool straightThere = false, straightBack = false;
        bool const forward = ProbeTravelWalkLink(from, to, there, &straightThere);
        bool const reverse = ProbeTravelWalkLink(to, from, back, &straightBack);
        if ((forward && straightThere) || (reverse && straightBack))
            ++straightLinks;
        lastWalked = forward ? pathLength(there) : reverse ? pathLength(back) : 0.0f;
        sLog.outString("TRAVELROAD link [%s] to [%s]: straight=%.0f walked=%.0f points=%u/%u forward=%s reverse=%s%s",
            fromName, toName, from.distance(to), forward ? pathLength(there) : reverse ? pathLength(back) : 0.0f,
            uint32(there.size()), uint32(back.size()), forward ? "yes" : "no", reverse ? "yes" : "no",
            (forward && straightThere) || (reverse && straightBack) ? " (one straight line)" : "");
        return forward || reverse;
    };

    // Chains of places joined to each other, and the travel nodes each chain reaches.
    std::vector<uint32> chainOf(places.size());
    for (uint32 i = 0; i < places.size(); ++i)
        chainOf[i] = i;
    std::function<uint32(uint32)> const chainRoot = [&](uint32 i)
    {
        while (chainOf[i] != i)
            i = chainOf[i] = chainOf[chainOf[i]];
        return i;
    };
    std::vector<std::vector<TravelNode*>> nodesOf(places.size());
    uint32 linksTried = 0, linksFound = 0;
    for (uint32 i = 0; i < places.size(); ++i)
    {
        if (!places[i].onMesh)
            continue;
        std::vector<std::pair<float, uint32>> nearPlaces;
        for (uint32 j = i + 1; j < places.size(); ++j)
            if (places[j].onMesh && places[j].pos.GetMapId() == places[i].pos.GetMapId() &&
                places[i].pos.distance(places[j].pos) <= kLinkRange)
                nearPlaces.emplace_back(places[i].pos.distance(places[j].pos), j);
        std::sort(nearPlaces.begin(), nearPlaces.end());
        if (nearPlaces.size() > kNeighbours)
            nearPlaces.resize(kNeighbours);
        for (auto const& other : nearPlaces)
        {
            ++linksTried;
            if (tryLink(places[i].pos, places[other.second].pos, places[i].name.c_str(), places[other.second].name.c_str()))
            {
                ++linksFound;
                placeLinks[i].emplace_back(other.second, lastWalked);
                placeLinks[other.second].emplace_back(i, lastWalked);
                chainOf[chainRoot(i)] = chainRoot(other.second);
            }
        }
        std::vector<std::pair<float, TravelNode*>> nearNodes;
        for (TravelNode* node : allNodes)
            if (node->getMapId() == places[i].pos.GetMapId() && !node->isTransport() &&
                places[i].pos.distance(*node->getPosition()) <= kLinkRange)
                nearNodes.emplace_back(places[i].pos.distance(*node->getPosition()), node);
        std::sort(nearNodes.begin(), nearNodes.end());
        if (nearNodes.size() > kNodes)
            nearNodes.resize(kNodes);
        for (auto const& other : nearNodes)
        {
            ++linksTried;
            if (tryLink(places[i].pos, *other.second->getPosition(), places[i].name.c_str(), other.second->getName().c_str()))
            {
                ++linksFound;
                nodeLinks[i].emplace_back(other.second, lastWalked);
                nodesOf[i].push_back(other.second);
            }
        }
    }

    // Which travel nodes are one piece today: joined both ways on their map without flight
    // paths and spells (the bridge check's rule).
    std::unordered_map<TravelNode*, std::vector<TravelNode*>> cameFrom;
    auto const freeLink = [](TravelNode* from, TravelNode* to, TravelNodePath* path)
    {
        TravelNodePathType const type = path->getPathType();
        return type != TravelNodePathType::flightPath && type != TravelNodePathType::teleportSpell &&
            from->getMapId() == to->getMapId();
    };
    for (TravelNode* node : allNodes)
        for (auto& link : *node->getLinks())
            if (freeLink(node, link.first, link.second))
                cameFrom[link.first].push_back(node);
    auto const pieceOf = [&](TravelNode* start)
    {
        std::unordered_set<TravelNode*> forward = { start }, backward = { start };
        std::vector<TravelNode*> open = { start };
        while (!open.empty())
        {
            TravelNode* node = open.back();
            open.pop_back();
            for (auto& link : *node->getLinks())
                if (freeLink(node, link.first, link.second) && forward.insert(link.first).second)
                    open.push_back(link.first);
        }
        open = { start };
        while (!open.empty())
        {
            TravelNode* node = open.back();
            open.pop_back();
            for (TravelNode* from : cameFrom[node])
                if (backward.insert(from).second)
                    open.push_back(from);
        }
        std::unordered_set<TravelNode*> piece;
        for (TravelNode* node : forward)
            if (backward.count(node))
                piece.insert(node);
        return piece;
    };

    std::map<uint32, std::vector<uint32>> chains;
    for (uint32 i = 0; i < places.size(); ++i)
        if (places[i].onMesh)
            chains[chainRoot(i)].push_back(i);
    uint32 chainNumber = 0;
    for (auto const& chain : chains)
    {
        ++chainNumber;
        std::vector<TravelNode*> reached;
        for (uint32 i : chain.second)
            for (TravelNode* node : nodesOf[i])
                if (std::find(reached.begin(), reached.end(), node) == reached.end())
                    reached.push_back(node);
        // One line for each piece of the graph the chain touches.
        std::vector<std::unordered_set<TravelNode*>> pieces;
        std::vector<TravelNode*> pieceNode;
        for (TravelNode* node : reached)
        {
            bool known = false;
            for (auto const& piece : pieces)
                known = known || piece.count(node);
            if (known)
                continue;
            pieces.push_back(pieceOf(node));
            pieceNode.push_back(node);
        }
        std::ostringstream names;
        for (size_t i = 0; i < pieces.size(); ++i)
            names << (i ? "; " : "") << "[" << pieceNode[i]->getName() << "] (piece of " << pieces[i].size() << ")";
        sLog.outString("TRAVELROAD chain %u: %u places from [%s], linked to %u travel nodes in %u pieces%s%s%s",
            chainNumber, uint32(chain.second.size()), places[chain.second.front()].name.c_str(), uint32(reached.size()),
            uint32(pieces.size()), pieces.size() > 1 ? ", WOULD JOIN: " : pieces.empty() ? "" : ": ", names.str().c_str(),
            pieces.empty() ? " (reaches no travel node)" : "");
    }
    // Would the places make routes shorter? For every two travel nodes a chain touches: the
    // walk between them over the graph's walk links as it is, against the walk along the places
    // (node to place, place to place, place to node). Walked yards only: no flights, boats or
    // mob cost, and a bot under 3,000 yd from its target may walk straight without the graph.
    {
        constexpr float kFar = 1.0e9f;
        typedef std::pair<float, uint32> Open; // yards so far, vertex
        std::unordered_map<TravelNode*, uint32> nodeIndex;
        for (uint32 i = 0; i < allNodes.size(); ++i)
            nodeIndex[allNodes[i]] = i;
        // Over the graph: from one node to all others by walk links.
        auto const graphWalk = [&](TravelNode* start)
        {
            std::vector<float> yards(allNodes.size(), kFar);
            std::priority_queue<Open, std::vector<Open>, std::greater<Open>> open;
            yards[nodeIndex[start]] = 0.0f;
            open.emplace(0.0f, nodeIndex[start]);
            while (!open.empty())
            {
                Open const top = open.top();
                open.pop();
                if (top.first > yards[top.second])
                    continue;
                for (auto& link : *allNodes[top.second]->getLinks())
                {
                    if (link.second->getPathType() != TravelNodePathType::walk)
                        continue;
                    auto const to = nodeIndex.find(link.first);
                    if (to == nodeIndex.end())
                        continue;
                    float const next = top.first + link.second->getDistance();
                    if (next < yards[to->second])
                    {
                        yards[to->second] = next;
                        open.emplace(next, to->second);
                    }
                }
            }
            return yards;
        };
        // Along the places only: from one touched node to every place.
        auto const placeWalk = [&](TravelNode* start)
        {
            std::vector<float> yards(places.size(), kFar);
            std::priority_queue<Open, std::vector<Open>, std::greater<Open>> open;
            for (uint32 i = 0; i < places.size(); ++i)
                for (auto const& link : nodeLinks[i])
                    if (link.first == start && link.second < yards[i])
                    {
                        yards[i] = link.second;
                        open.emplace(link.second, i);
                    }
            while (!open.empty())
            {
                Open const top = open.top();
                open.pop();
                if (top.first > yards[top.second])
                    continue;
                for (auto const& link : placeLinks[top.second])
                    if (top.first + link.second < yards[link.first])
                    {
                        yards[link.first] = top.first + link.second;
                        open.emplace(yards[link.first], link.first);
                    }
            }
            return yards;
        };
        struct Shorter { float saved, today, along; TravelNode* from; TravelNode* to; };
        std::vector<Shorter> shorter;
        uint32 pairsCompared = 0, pairsNoWalkToday = 0, shorterAndFar = 0;
        std::vector<TravelNode*> touched;
        for (uint32 i = 0; i < places.size(); ++i)
            for (auto const& link : nodeLinks[i])
                if (std::find(touched.begin(), touched.end(), link.first) == touched.end())
                    touched.push_back(link.first);
        for (TravelNode* from : touched)
        {
            std::vector<float> const today = graphWalk(from);
            std::vector<float> const toPlace = placeWalk(from);
            for (TravelNode* to : touched)
            {
                if (to == from || nodeIndex[to] < nodeIndex[from])
                    continue; // each pair once
                float along = kFar;
                for (uint32 i = 0; i < places.size(); ++i)
                    for (auto const& link : nodeLinks[i])
                        if (link.first == to && toPlace[i] < kFar)
                            along = std::min(along, toPlace[i] + link.second);
                if (along >= kFar)
                    continue; // not on one chain
                ++pairsCompared;
                float const now = today[nodeIndex[to]];
                if (now >= kFar)
                    ++pairsNoWalkToday;
                if (along < now * 0.8f) // a pair with no walk today always counts
                {
                    shorter.push_back({ now >= kFar ? kFar : now - along, now, along, from, to });
                    if (from->getPosition()->distance(*to->getPosition()) >= 3000.0f)
                        ++shorterAndFar;
                }
            }
        }
        std::sort(shorter.begin(), shorter.end(), [](Shorter const& a, Shorter const& b) { return a.saved > b.saved; });
        for (size_t i = 0; i < shorter.size() && i < 25; ++i)
        {
            // Under 3,000 yd straight a bot tries the walk without the graph first, so a shorter
            // graph route there may be a saving bots already have (review by the wow session).
            float const straight = shorter[i].from->getPosition()->distance(*shorter[i].to->getPosition());
            char const* const directNote = straight < 3000.0f ? "; under 3,000 yd straight, a bot may already walk it direct" : "";
            if (shorter[i].today >= kFar)
                sLog.outString("TRAVELROAD shorter: [%s] to [%s] straight=%.0f: no walk over the graph today, %.0f yd along the places%s",
                    shorter[i].from->getName().c_str(), shorter[i].to->getName().c_str(), straight, shorter[i].along, directNote);
            else
                sLog.outString("TRAVELROAD shorter: [%s] to [%s] straight=%.0f: %.0f yd over the graph today, %.0f yd along the places (%.0f yd or %.0f%% less)%s",
                    shorter[i].from->getName().c_str(), shorter[i].to->getName().c_str(), straight, shorter[i].today, shorter[i].along,
                    shorter[i].saved, 100.0f * shorter[i].saved / shorter[i].today, directNote);
        }
        sLog.outString("TRAVELROAD route lengths: %u pairs of travel nodes joined by the places; for %u the walk along the places is over a fifth shorter than over the graph today (%u pairs have no walk over the graph at all; %u of the shorter ones are 3,000 yd or more apart straight, where a bot has to use the graph); the %u largest are listed above. Walked yards only.",
            pairsCompared, uint32(shorter.size()), pairsNoWalkToday, shorterAndFar, uint32(std::min<size_t>(shorter.size(), 25)));
    }

    sLog.outString("TRAVELROAD straight lines left as two points for want of edge points: %u", TravelStraightWithoutEdgePoints().load());
    uint32 offMesh = 0;
    for (Place const& place : places)
        offMesh += place.onMesh ? 0 : 1;
    sLog.outString("TRAVELROAD %u places read from '%s' (%u lines not understood, %u left out over the limit of %u), %u without ground on the navmesh; %u links tried, %u found (%u of them one straight line); %u chains. Nothing was added or saved.",
        uint32(places.size()), fileName.c_str(), badLines, linesOverLimit, kMaxPlaces, offMesh, linksTried, linksFound, straightLinks, uint32(chains.size()));
}

// --- Shortcut dry run (with AiPlayerbot.TravelGraphBridge = 1) ------------------------------
// Two nodes can lie a few hundred yards apart and still be thousands of yards apart over the
// graph's walk links, because no link runs between them (2026-12-14: Thoradin's Wall to Dun
// Garok, 495 yd apart, 11,372 yd over the graph). A bot under 3,000 yd from its goal tries the
// direct walk first; a bot farther off takes the graph's long way round.
// For every pair of nodes of one map within kNear yd, nearest pairs first: when the walk over
// the graph (walk links only, with the shortcuts already taken) is over kWorse times the
// straight distance, the navmesh is asked for the walk both ways, and a walk under half of the
// graph's is a shortcut. With save = false (AiPlayerbot.TravelGraphBridge = 1) log only.
// save = true (AiPlayerbot.TravelGraphBridge = 3): every shortcut is also made in the graph and
// inserted into ai_playerbot_travelnode_link and _path, by the rules of the bridge save: new
// rows only, never a node row, every link row with calculated = 1 (a row with calculated = 0
// would make the next start generate, crop and rewrite the whole store), one transaction a map,
// nothing at all when the store is marked for a rewrite, and a list of the rows in
// logs/travel_shortcuts_<day>.csv to take them out again. Returns the links made.
// applyOnly (AiPlayerbot.TravelGraphBridge = 4): only the pairs of the proved links file, and each
// one that passes is made in the graph for this run alone: no DB row, no file. For an A/B run of
// generated links before any save (Jeff, 2026-12-14).
// Set once TravelGraphBridge = 4 has made a link in memory: saveNodeStore then refuses, since a
// rewrite of the store would keep those links for good.
static bool sTravelInMemoryLinksMade = false;
// Set when the load priced walk links up to the straight line between their nodes (TravelLinkCostPolicy.h):
// the store then refuses to save, so the repricing stays in memory and never reaches the DB.
static uint32 sTravelLinksFloored = 0;

uint32 LogTravelShortcutDryRun(std::vector<TravelNode*> const& allNodes, bool save,
    std::unordered_map<TravelNode*, uint32> const& storeIds, bool storeRewritePending, bool applyOnly)
{
    if (applyOnly)
    {
        save = false;
        if (storeRewritePending)
        {
            sLog.outError("TRAVELSHORTCUT in memory refused: the node store is rewritten in this start (hasToSave)");
            return 0;
        }
    }
    constexpr float kMaxSwim = 300.0f;     // as in the bridge pass
    constexpr float kDoorClearance = 30.0f; // a shortcut's path keeps this far from a door or portal node
                                            // (area triggers reach up to about 30 yd)
    uint32 savedRows = 0, savedPoints = 0, madeLinks = 0;
    FILE* listFile = nullptr;
    std::set<std::pair<uint32, uint32>> storedKeys;
    if (save)
    {
        if (storeRewritePending)
        {
            sLog.outError("TRAVELSHORTCUT nothing is saved: the node store is marked for a full rewrite in this start (hasToSave). This start is a dry run.");
            save = false;
        }
        else if (storeIds.empty())
        {
            sLog.outError("TRAVELSHORTCUT nothing is saved: no node ids were loaded from the store. This start is a dry run.");
            save = false;
        }
    }
    if (save)
    {
        std::string logsDir = sConfig.GetStringDefault("LogsDir", "");
        if (!logsDir.empty() && logsDir.back() != '/' && logsDir.back() != '\\')
            logsDir += '/';
        char day[16];
        time_t const now = time(nullptr);
        strftime(day, sizeof(day), "%Y-%m-%d", localtime(&now));
        std::string const fileName = logsDir + "travel_shortcuts_" + day + ".csv";
        listFile = fopen(fileName.c_str(), "a");
        if (!listFile)
        {
            sLog.outError("TRAVELSHORTCUT cannot open %s: nothing is saved, this start is a dry run", fileName.c_str());
            save = false;
        }
        else
        {
            fseek(listFile, 0, SEEK_END);
            if (ftell(listFile) == 0)
                fprintf(listFile, "node_id,to_node_id,distance,swim_distance,points,from,to\n");
            for (char const* table : { "ai_playerbot_travelnode_link", "ai_playerbot_travelnode_path" })
            {
                T4_GUARD("db TravelNode.cpp:4712");
                auto result = WorldDatabase.PQuery("SELECT DISTINCT node_id, to_node_id FROM %s", table);
                if (result)
                {
                    do
                    {
                        Field* fields = result->Fetch();
                        storedKeys.insert({ fields[0].GetUInt32(), fields[1].GetUInt32() });
                    } while (result->NextRow());
                }
            }
            sLog.outString("TRAVELSHORTCUT SAVING (setting read as 3): shortcuts are added to the graph and inserted into ai_playerbot_travelnode_link and _path (new rows only); "
                "the store holds %u link keys before the save; list in %s", (uint32)storedKeys.size(), fileName.c_str());
        }
    }
    // Links the swarm walk test proved (a bot walked from one node to the other, clean and nearly
    // straight): LogsDir/travel_proved_links.tsv, tab-separated, first line naming the columns
    // map, ax, ay, az, bx, by, bz. A row is a pair of nodes by place (the node within 10 yd of
    // each end). Such a pair is asked of the navmesh like any other and held to every other rule
    // here (both ways, swimming, doors); only the bar is lower, since a bot has shown the walk:
    // the graph need only be kProvedWorse times longer, where an unproved pair needs kWorse times
    // the straight line and twice the walk.
    struct ProvedRow { uint32 mapId; float ax, ay, az, bx, by, bz; };
    std::vector<ProvedRow> provedRows;
    {
        std::string logsDir = sConfig.GetStringDefault("LogsDir", "");
        if (!logsDir.empty() && logsDir.back() != '/' && logsDir.back() != '\\')
            logsDir += '/';
        std::ifstream in(logsDir + "travel_proved_links.tsv");
        std::string line;
        if (in && std::getline(in, line))
        {
            std::vector<std::string> names;
            std::stringstream head(line);
            std::string cell;
            while (std::getline(head, cell, '\t'))
            {
                while (!cell.empty() && (cell.back() == '\r' || cell.back() == ' '))
                    cell.pop_back();
                names.push_back(cell);
            }
            auto column = [&](char const* name) { return static_cast<int>(std::find(names.begin(), names.end(), name) - names.begin()); };
            int const cols[7] = { column("map"), column("ax"), column("ay"), column("az"), column("bx"), column("by"), column("bz") };
            int const count = static_cast<int>(names.size());
            bool const headOk = std::all_of(cols, cols + 7, [&](int c) { return c < count; });
            uint32 bad = 0;
            while (headOk && std::getline(in, line))
            {
                std::vector<std::string> cells;
                std::stringstream row(line);
                while (std::getline(row, cell, '\t'))
                    cells.push_back(cell);
                if (static_cast<int>(cells.size()) <= *std::max_element(cols, cols + 7)) // an empty last column is dropped by getline
                {
                    bad += line.empty() ? 0 : 1;
                    continue;
                }
                try
                {
                    provedRows.push_back({ static_cast<uint32>(std::stoul(cells[cols[0]])), std::stof(cells[cols[1]]), std::stof(cells[cols[2]]),
                        std::stof(cells[cols[3]]), std::stof(cells[cols[4]]), std::stof(cells[cols[5]]), std::stof(cells[cols[6]]) });
                }
                catch (std::exception const&)
                {
                    ++bad;
                }
            }
            sLog.outString("TRAVELSHORTCUT proved links file: %u rows read, %u left out%s", (uint32)provedRows.size(), bad,
                headOk ? "" : " (the first line must name the columns map, ax, ay, az, bx, by, bz)");
        }
    }
    constexpr float kProvedWorse = 1.3f;
    constexpr float kProvedNodeYards = 10.0f;
    constexpr float kNear = 1500.0f; // as the bridge pass; 1,000 missed Brackwell Pumpkin Patch to Three Corners (1,033 yd)
    constexpr float kWorse = 3.0f;
    constexpr uint32 kMaxProbes = 5000; // for each map (the first run asked 1,500 in 3.5 s)
    constexpr uint32 kMaxSeconds = 150; // for each map: a start must not hang on this
    constexpr size_t kMinMapNodes = 100; // continents only, as in the bridge pass: inside an
                                         // instance floors and stairs make a long walk honest
    constexpr float kFar = 1.0e9f;
    typedef std::pair<float, uint32> Open;

    std::map<uint32, std::vector<TravelNode*>> byMap;
    for (TravelNode* node : allNodes)
        if (node)
            byMap[node->getMapId()].push_back(node);

    for (auto& mapNodes : byMap)
    {
        std::vector<TravelNode*> const& nodes = mapNodes.second;
        if (nodes.size() < kMinMapNodes)
            continue;
        uint32 const startedMs = WorldTimer::getMSTime();
        // Saved on the two continents only. A battleground (Alterac Valley has over 100 nodes)
        // has gates that are objects and not in the navmesh, and its bots move by their own rules.
        bool saveMap = save && (mapNodes.first == 0 || mapNodes.first == 1);
        if (save && !saveMap)
            sLog.outString("TRAVELSHORTCUT map=%u dry run only: shortcuts are saved on maps 0 and 1", mapNodes.first);
        if (saveMap && !WorldDatabase.BeginTransaction())
        {
            sLog.outError("TRAVELSHORTCUT map=%u NOT saved: a transaction is already open on this thread. This map is a dry run.", mapNodes.first);
            saveMap = false;
        }
        std::vector<std::string> mapCsvLines, mapSavedLines;
        uint32 mapRows = 0, mapPoints = 0, swimRefusals = 0, doorRefusals = 0, climbRefusals = 0;
        std::unordered_map<TravelNode*, uint32> indexOf;
        for (uint32 i = 0; i < nodes.size(); ++i)
            indexOf[nodes[i]] = i;
        std::vector<std::vector<Open>> walk(nodes.size()); // yards, other node
        // A node that sends whoever stands on it somewhere else (a dungeon door's trigger, a
        // portal) gets no shortcut: a route would then lead through it as if it were ground.
        // Nor a node on a vehicle or a placeholder ("[PH] ..."), as in the bridge pass.
        std::vector<bool> sendsAway(nodes.size(), false);
        uint32 sendsAwayPairs = 0;
        for (uint32 i = 0; i < nodes.size(); ++i)
            sendsAway[i] = nodes[i]->isTransport() || nodes[i]->getName().compare(0, 4, "[PH]") == 0;
        for (uint32 i = 0; i < nodes.size(); ++i)
            for (auto& link : *nodes[i]->getLinks())
            {
                if (link.second && (link.second->getPathType() == TravelNodePathType::areaTrigger ||
                    link.second->getPathType() == TravelNodePathType::staticPortal))
                    sendsAway[i] = true;
                auto const other = indexOf.find(link.first);
                if (other != indexOf.end() && link.second && link.second->getPathType() == TravelNodePathType::walk)
                    walk[i].push_back({ link.second->getDistance(), other->second });
            }

        // The proved rows of this map, as node pairs.
        std::set<std::pair<uint32, uint32>> provedPairs;
        uint32 provedUnmatched = 0;
        for (ProvedRow const& row : provedRows)
        {
            if (row.mapId != mapNodes.first)
                continue;
            WorldPosition const ends[2] = { WorldPosition(row.mapId, row.ax, row.ay, row.az), WorldPosition(row.mapId, row.bx, row.by, row.bz) };
            uint32 found[2] = { 0, 0 };
            bool ok = true;
            for (int e = 0; e < 2; ++e)
            {
                float best = kProvedNodeYards;
                bool any = false;
                for (uint32 i = 0; i < nodes.size(); ++i)
                {
                    float const d = nodes[i]->getPosition()->distance(ends[e]);
                    if (d <= best)
                    {
                        best = d;
                        found[e] = i;
                        any = true;
                    }
                }
                ok = ok && any;
            }
            if (!ok || found[0] == found[1])
            {
                ++provedUnmatched;
                continue;
            }
            provedPairs.insert({ std::min(found[0], found[1]), std::max(found[0], found[1]) });
        }
        if (!provedRows.empty())
            sLog.outString("TRAVELSHORTCUT map=%u: %u proved pairs from the file (%u rows of this map matched no two nodes within %.0f yd)",
                mapNodes.first, (uint32)provedPairs.size(), provedUnmatched, kProvedNodeYards);

        struct Pair { float straight; uint32 a, b; bool proved; };
        std::vector<Pair> pairs;
        for (uint32 a = 0; a < nodes.size(); ++a)
            for (uint32 b = a + 1; b < nodes.size(); ++b)
            {
                float const straight = nodes[a]->getPosition()->distance(*nodes[b]->getPosition());
                bool const proved = provedPairs.count({ a, b }) != 0;
                if (applyOnly && !proved)
                    continue;
                if (straight > 5.0f && (straight <= kNear || proved))
                    pairs.push_back({ straight, a, b, proved });
            }
        // Proved pairs first, so that the limits on asks and seconds never leave one out; then nearest first.
        std::sort(pairs.begin(), pairs.end(), [](Pair const& l, Pair const& r) { return l.proved != r.proved ? l.proved : l.straight < r.straight; });

        // The walk over the graph from one node to another, given up once it passes the limit.
        std::vector<float> yards(nodes.size());
        auto walkOver = [&](std::vector<std::vector<Open>> const& links, uint32 from, uint32 to, float limit)
        {
            std::fill(yards.begin(), yards.end(), kFar);
            std::priority_queue<Open, std::vector<Open>, std::greater<Open>> open;
            yards[from] = 0.0f;
            open.push({ 0.0f, from });
            while (!open.empty())
            {
                Open const top = open.top();
                open.pop();
                if (top.first > yards[top.second])
                    continue;
                if (top.second == to)
                    return top.first;
                if (top.first > limit)
                    break;
                for (Open const& link : links[top.second])
                {
                    float const next = top.first + link.first;
                    if (next < yards[link.second])
                    {
                        yards[link.second] = next;
                        open.push({ next, link.second });
                    }
                }
            }
            return kFar;
        };

        auto graphWalk = [&](uint32 from, uint32 to, float limit) { return walkOver(walk, from, to, limit); };
        // The graph as stored, without this pass's shortcuts: to say which big gaps an earlier
        // shortcut closed, so that no line for a pair does not read as a gap left open.
        std::vector<std::vector<Open>> const stored = walk;
        uint32 bigRefusals = 0, coveredGaps = 0;
        uint32 longWay = 0, probes = 0, noWalk = 0, walkTooLong = 0, shortcuts = 0, notProbed = 0;
        uint32 provedLinked = 0, provedCovered = 0, provedRefused = 0;
        // One line for each proved pair the pass refuses: a bot walked it, so the reason is worth reading.
        auto provedRefusal = [&](Pair const& pair, char const* why)
        {
            if (pair.proved)
                sLog.outString("TRAVELSHORTCUT map=%u proved pair refused: [%s / %s] and [%s / %s] straight=%.0f why=%s",
                    mapNodes.first, nodes[pair.a]->getName().c_str(), nodes[pair.a]->getPosition()->GetAreaName(true, true).c_str(),
                    nodes[pair.b]->getName().c_str(), nodes[pair.b]->getPosition()->GetAreaName(true, true).c_str(), pair.straight, why);
        };
        float savedYards = 0.0f;
        for (Pair const& pair : pairs)
        {
            float const limit = pair.straight * (pair.proved ? kProvedWorse : kWorse);
            float const today = graphWalk(pair.a, pair.b, limit);
            if (pair.proved && today <= limit)
                ++provedCovered;
            // Counted as refused until the link is made (the refusals below all leave by "continue").
            if (pair.proved && today > limit)
                ++provedRefused;
            if (today <= limit)
            {
                if (shortcuts && limit < 5000.0f && walkOver(stored, pair.a, pair.b, 5000.0f) >= 5000.0f && coveredGaps++ < 2000)
                    sLog.outString("TRAVELSHORTCUT map=%u covered by an earlier shortcut: [%s / %s] and [%s / %s] straight=%.0f, now %.0f yd over the graph (5,000 or more as stored)",
                        mapNodes.first, nodes[pair.a]->getName().c_str(), nodes[pair.a]->getPosition()->GetAreaName(true, true).c_str(),
                        nodes[pair.b]->getName().c_str(), nodes[pair.b]->getPosition()->GetAreaName(true, true).c_str(), pair.straight, today);
                continue;
            }
            ++longWay;
            if (sendsAway[pair.a] || sendsAway[pair.b])
            {
                provedRefusal(pair, "a door, portal, vehicle or placeholder node");
                ++sendsAwayPairs;
                continue;
            }
            if (probes >= kMaxProbes || (WorldTimer::getMSTime() - startedMs) / 1000 >= kMaxSeconds)
            {
                provedRefusal(pair, "not asked (limit of asks or seconds)");
                ++notProbed;
                continue;
            }
            ++probes;
            std::vector<WorldPosition> there, back;
            WorldPosition const from = *nodes[pair.a]->getPosition();
            WorldPosition const to = *nodes[pair.b]->getPosition();
            bool const walkThere = ProbeTravelWalkLink(from, to, there);
            bool const walkBack = walkThere && ProbeTravelWalkLink(to, from, back);
            if (!walkThere || !walkBack)
            {
                provedRefusal(pair, walkThere ? "the navmesh walk back failed" : "the navmesh walk there failed");
                ++noWalk;
                // The big gaps that stay open are worth a line: how far the navmesh got.
                float const detour = graphWalk(pair.a, pair.b, kFar);
                if (detour >= 5000.0f && bigRefusals++ < 2000)
                    sLog.outString("TRAVELSHORTCUT map=%u no walk: [%s / %s] and [%s / %s] straight=%.0f, %s over the graph today; %s: %u points, ends %.0f yd short",
                        mapNodes.first, nodes[pair.a]->getName().c_str(), nodes[pair.a]->getPosition()->GetAreaName(true, true).c_str(),
                        nodes[pair.b]->getName().c_str(), nodes[pair.b]->getPosition()->GetAreaName(true, true).c_str(), pair.straight,
                        detour >= kFar ? "no walk" : std::to_string(static_cast<int>(detour)).append(" yd").c_str(),
                        walkThere ? "the way back failed" : "the way there failed",
                        uint32(walkThere ? back.size() : there.size()),
                        walkThere ? back.back().distance(from) : there.back().distance(to)); // 0 yd short: it arrived and an end step was too steep
                continue;
            }
            float walked = 0.0f, walkedBack = 0.0f;
            for (size_t i = 1; i < there.size(); ++i)
                walked += there[i - 1].distance(there[i]);
            for (size_t i = 1; i < back.size(); ++i)
                walkedBack += back[i - 1].distance(back[i]);
            walked = std::max(walked, walkedBack);
            // The whole walk over the graph, for the line and for the half rule.
            float const whole = graphWalk(pair.a, pair.b, kFar);
            if (walked * (pair.proved ? kProvedWorse : 2.0f) > whole)
            {
                provedRefusal(pair, "the navmesh walk is too long against the graph");
                ++walkTooLong;
                continue;
            }
            {
                float swim = 0.0f, swimBack = 0.0f;
                for (size_t n = 1; n < there.size(); ++n)
                    if (there[n].isInWater())
                        swim += there[n - 1].distance(there[n]);
                for (size_t n = 1; n < back.size(); ++n)
                    if (back[n].isInWater())
                        swimBack += back[n - 1].distance(back[n]);
                // No climb a bot cannot walk: a step that rises or falls more than 10 yd at over
                // twice its flat length is a lift shaft or a cliff the navmesh joined, not a road.
                bool climbs = false;
                size_t climbStep = 0, climbSteps = 0;
                WorldPosition climbFrom, climbTo;
                for (std::vector<WorldPosition> const* way : { &there, &back })
                    for (size_t n = 1; n < way->size() && !climbs; ++n)
                    {
                        WorldPosition const& p0 = (*way)[n - 1];
                        WorldPosition const& p1 = (*way)[n];
                        float const dz = std::fabs(p1.getZ() - p0.getZ());
                        float const flat = std::hypot(p1.getX() - p0.getX(), p1.getY() - p0.getY());
                        climbs = dz > 10.0f && dz > 2.0f * flat;
                        if (climbs)
                        {
                            climbStep = n;
                            climbSteps = way->size();
                            climbFrom = p0;
                            climbTo = p1;
                        }
                    }
                if (climbs)
                {
                    if (climbRefusals < 400)
                        sLog.outString("TRAVELSHORTCUT map=%u climb refused: [%s / %s] and [%s / %s] straight=%.0f step %u of %u from (%.1f %.1f %.1f) to (%.1f %.1f %.1f)",
                            mapNodes.first, nodes[pair.a]->getName().c_str(), nodes[pair.a]->getPosition()->GetAreaName(true, true).c_str(),
                            nodes[pair.b]->getName().c_str(), nodes[pair.b]->getPosition()->GetAreaName(true, true).c_str(), pair.straight,
                            uint32(climbStep), uint32(climbSteps), climbFrom.getX(), climbFrom.getY(), climbFrom.getZ(), climbTo.getX(), climbTo.getY(), climbTo.getZ());
                    provedRefusal(pair, "a step of the walk climbs like a lift or a cliff");
                    ++climbRefusals;
                    continue;
                }
                if (std::max(swim, swimBack) > kMaxSwim)
                {
                    provedRefusal(pair, "too much swimming");
                    ++swimRefusals;
                    continue;
                }
                // Not past a door or portal node: the walk would set its trigger off.
                bool nearDoor = false;
                for (uint32 d = 0; d < nodes.size() && !nearDoor; ++d)
                {
                    if (!sendsAway[d] || nodes[d]->getPosition()->distance(from) > pair.straight + walked)
                        continue;
                    for (std::vector<WorldPosition> const* way : { &there, &back })
                        for (WorldPosition const& point : *way)
                            if (nodes[d]->getPosition()->distance(point) < kDoorClearance)
                                nearDoor = true;
                }
                if (nearDoor)
                {
                    provedRefusal(pair, "the walk passes a door or portal node");
                    ++doorRefusals;
                    continue;
                }
            }
            if (applyOnly)
            {
                // Each direction with its own navmesh path, in memory only.
                for (int direction = 0; direction < 2; ++direction)
                {
                    TravelNode* a = nodes[direction ? pair.b : pair.a];
                    TravelNode* b = nodes[direction ? pair.a : pair.b];
                    if (a->hasLinkTo(b))
                        continue;
                    TravelNodePath* path = a->setPathTo(b, TravelNodePath(), true);
                    path->setPath(direction ? back : there);
                    path->calculateCost(false);
                    path->setCalculated(true);
                    path->setComplete(true);
                    sTravelInMemoryLinksMade = true;
                    sLog.outString("TRAVELSHORTCUT in memory: [%s] to [%s] distance=%.0f swim=%.0f points=%u", a->getName().c_str(), b->getName().c_str(),
                        path->getDistance(), path->getSwimDistance(), (uint32)path->getPath().size());
                    ++madeLinks;
                }
            }
            if (saveMap)
            {
                // Each direction with its own navmesh path, and only where the graph has no link
                // and the store no rows for the key.
                for (int direction = 0; direction < 2; ++direction)
                {
                    TravelNode* a = nodes[direction ? pair.b : pair.a];
                    TravelNode* b = nodes[direction ? pair.a : pair.b];
                    auto aId = storeIds.find(a);
                    auto bId = storeIds.find(b);
                    if (aId == storeIds.end() || bId == storeIds.end() || a->hasLinkTo(b))
                        continue;
                    if (aId->second == bId->second || !storedKeys.insert({ aId->second, bId->second }).second)
                    {
                        sLog.outString("TRAVELSHORTCUT not saved, the store already has rows for %u -> %u [%s] to [%s]", aId->second, bId->second,
                            a->getName().c_str(), b->getName().c_str());
                        continue;
                    }
                    TravelNodePath* path = a->setPathTo(b, TravelNodePath(), true);
                    path->setPath(direction ? back : there);
                    path->calculateCost(false); // distance, swim distance and the creature levels along it
                    path->setCalculated(true);
                    path->setComplete(true);
                    std::vector<uint8> const levels = path->getMaxLevelCreature();
                    T4_GUARD("db TravelNode.cpp:5111");
                    WorldDatabase.PExecute("INSERT INTO `ai_playerbot_travelnode_link` (`node_id`, `to_node_id`, `type`, `object`, `distance`, `swim_distance`, `extra_cost`, `calculated`, `max_creature_0`, `max_creature_1`, `max_creature_2`) VALUES ('%u', '%u', '1', '0', '%f', '%f', '%f', '1', '%u', '%u', '%u')",
                        aId->second, bId->second, path->getDistance(), path->getSwimDistance(), path->getExtraCost(),
                        (uint32)levels[0], (uint32)levels[1], (uint32)levels[2]);
                    std::vector<WorldPosition> const saved = path->getPath();
                    for (uint32 nr = 0; nr < saved.size(); ++nr)
                        WorldDatabase.PExecute("INSERT INTO `ai_playerbot_travelnode_path` (`node_id`, `to_node_id`, `nr`, `map_id`, `x`, `y`, `z`) VALUES ('%u', '%u', '%u', '%u', '%f', '%f', '%f')",
                            aId->second, bId->second, nr, saved[nr].GetMapId(), saved[nr].getX(), saved[nr].getY(), saved[nr].getZ());
                    char line[768];
                    snprintf(line, sizeof(line), "%u,%u,%.1f,%.1f,%u,\"%s\",\"%s\"", aId->second, bId->second, path->getDistance(), path->getSwimDistance(),
                        (uint32)saved.size(), a->getName().c_str(), b->getName().c_str());
                    mapCsvLines.push_back(line);
                    snprintf(line, sizeof(line), "%u -> %u [%s] to [%s] distance=%.0f swim=%.0f points=%u creature levels=%u/%u/%u", aId->second, bId->second,
                        a->getName().c_str(), b->getName().c_str(), path->getDistance(), path->getSwimDistance(), (uint32)saved.size(),
                        (uint32)levels[0], (uint32)levels[1], (uint32)levels[2]);
                    mapSavedLines.push_back(line);
                    ++mapRows;
                    ++madeLinks;
                    mapPoints += static_cast<uint32>(saved.size());
                }
            }
            ++shortcuts;
            if (pair.proved)
            {
                ++provedLinked;
                --provedRefused;
            }
            if (whole < kFar)
                savedYards += whole - walked;
            walk[pair.a].push_back({ walked, pair.b });
            walk[pair.b].push_back({ walked, pair.a });
            if (whole >= kFar)
                sLog.outString("TRAVELSHORTCUT map=%u would link: [%s / %s] and [%s / %s] straight=%.0f walked=%.0f, no walk over the graph today",
                    mapNodes.first, nodes[pair.a]->getName().c_str(), nodes[pair.a]->getPosition()->GetAreaName(true, true).c_str(),
                    nodes[pair.b]->getName().c_str(), nodes[pair.b]->getPosition()->GetAreaName(true, true).c_str(), pair.straight, walked);
            else
                sLog.outString("TRAVELSHORTCUT map=%u would link: [%s / %s] and [%s / %s] straight=%.0f walked=%.0f, %.0f yd over the graph today (%.1f times)",
                    mapNodes.first, nodes[pair.a]->getName().c_str(), nodes[pair.a]->getPosition()->GetAreaName(true, true).c_str(),
                    nodes[pair.b]->getName().c_str(), nodes[pair.b]->getPosition()->GetAreaName(true, true).c_str(), pair.straight, walked,
                    whole, whole / walked);
        }
        if (climbRefusals)
            sLog.outString("TRAVELSHORTCUT map=%u: %u pairs refused for a step that climbs like a lift or a cliff", mapNodes.first, climbRefusals);
        if (!provedPairs.empty())
            sLog.outString("TRAVELSHORTCUT map=%u proved pairs: %u linked, %u already within %.1f times the straight line over the graph, %u refused (no walk both ways, walk too long, swimming, a door, or not asked)",
                mapNodes.first, provedLinked, provedCovered, kProvedWorse, provedRefused);
        sLog.outString("TRAVELSHORTCUT map=%u: %u nodes, %u pairs within %.0f yd; %u go over %.0f times the straight distance over the graph; "
            "%u left out for a door, portal, vehicle or placeholder node; %u asked of the navmesh (%u not asked, limits %u asks and %u s): %u have no walk both ways, %u walk over half the graph's way, %u would be shortcuts, %u gaps of 5,000 yd or more covered by an earlier shortcut "
            "(%.0f yd saved over those pairs alone); %u more left out for over %.0f yd of swimming, %u for passing within %.0f yd of a door or portal node. %u ms.%s",
            mapNodes.first, uint32(nodes.size()), uint32(pairs.size()), kNear, longWay, kWorse, sendsAwayPairs, probes, notProbed, kMaxProbes, kMaxSeconds, noWalk, walkTooLong,
            shortcuts, coveredGaps, savedYards, swimRefusals, kMaxSwim, doorRefusals, kDoorClearance, WorldTimer::getMSTime() - startedMs, save ? "" : " Log only.");
        if (saveMap)
        {
            if (WorldDatabase.CommitTransaction())
            {
                for (std::string const& line : mapCsvLines)
                    fprintf(listFile, "%s\n", line.c_str());
                fflush(listFile);
                for (std::string const& line : mapSavedLines)
                    sLog.outString("TRAVELSHORTCUT saved: %s", line.c_str());
                savedRows += mapRows;
                savedPoints += mapPoints;
                sLog.outString("TRAVELSHORTCUT map=%u SAVED %u link rows and %u path points", mapNodes.first, mapRows, mapPoints);
            }
            else
                sLog.outError("TRAVELSHORTCUT map=%u NOT saved: the transaction was rolled back (see the SQL error above). Its %u links exist in memory for this run only and are in no file.",
                    mapNodes.first, mapRows);
        }
    }
    if (listFile)
        fclose(listFile);
    if (save)
        sLog.outString("TRAVELSHORTCUT SAVED %u link rows and %u path points. Set AiPlayerbot.TravelGraphBridge back to 0.", savedRows, savedPoints);
    return madeLinks; // links now in the graph: the caller works the reach out again
}

// --- Navmesh graph generator (AiPlayerbot.TravelGraphBridge = 4 with AiPlayerbot.TravelNavGraphArea) ---
// HPA*-style (Jeff, 2026-12-14: "follow ... the industry standard for making our pathways using
// the navmap"). Each navmesh tile in the area is a cluster. Only the area's mainland counts: the
// largest piece of navmesh joined inside the area (rooftops, rocks and sealed rooms are left out).
// Where its polygons on two neighbouring tiles join, the joined border edges are merged into
// segments (gaps up to 5 yd, steps under 10 yd); segments under 4 yd are dropped, a border keeps
// its 4 longest, and an entrance goes at the middle of each (two, a quarter from each end, on 60 yd
// or more). Inside a cluster each entrance is linked to its 4 nearest entrances and each travel
// node (on the mainland) to its 3 nearest entrances, with the navmesh's walk (edge points kept),
// when that walk is whole, at most twice the straight line plus 30 yd, and climbs no step like a
// lift or a cliff. An entrance becomes a node only when it gets a link. Everything is made in
// memory for this run only (the store then refuses to save, see sTravelInMemoryLinksMade);
// LogsDir/travel_navgraph_map<N>.csv lists the nodes and links for a later save. The area is
// "map minX maxX minY maxY" in world coordinates. Round 1 linked every pair of a cluster: 2,677
// entrances, 199,927 walks asked, 86% not whole, stopped at 15 min (2026-12-15).
uint32 GenerateNavGraphInMemory(TravelNodeMap& graph, bool storeRewritePending, std::unordered_map<TravelNode*, uint32>* saveIds = nullptr)
{
    // From aiplayerbot.conf like every bot setting (read here, not as a PlayerbotAIConfig member, so
    // the header and its rebuild stay out of it); mangosd.conf as a fallback.
    std::string area;
    for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries("TravelNavGraphArea"))
        if (entry.first == "AiPlayerbot.TravelNavGraphArea")
            area = entry.second;
    if (area.empty())
        area = sConfig.GetStringDefault("AiPlayerbot.TravelNavGraphArea", "");
    if (area.empty())
    {
        sLog.outString("TRAVELNAVGRAPH not run: AiPlayerbot.TravelNavGraphArea is empty or not found (exact spelling) in aiplayerbot.conf");
        return 0;
    }
    sLog.outString("TRAVELNAVGRAPH area read: %s", area.c_str());
    if (storeRewritePending)
    {
        sLog.outError("TRAVELNAVGRAPH refused: the node store is rewritten in this start (hasToSave)");
        return 0;
    }
    uint32 mapId = 0;
    float minX = 0, maxX = 0, minY = 0, maxY = 0;
    {
        std::istringstream in(area);
        if (!(in >> mapId >> minX >> maxX >> minY >> maxY) || minX >= maxX || minY >= maxY)
        {
            sLog.outError("TRAVELNAVGRAPH AiPlayerbot.TravelNavGraphArea must be \"map minX maxX minY maxY\", not \"%s\"", area.c_str());
            return 0;
        }
    }
    constexpr float kWorse = 2.0f;         // a walk inside one cluster may bend round a hill, not more
    constexpr float kLongSegment = 60.0f;  // a border segment this long gets two entrances
    constexpr float kShortSegment = 4.0f;  // a segment shorter than this gets none
    constexpr float kMergeGap = 5.0f;      // border edges this close along the border are one segment
    constexpr float kMergeStep = 10.0f;    // ... unless their heights differ this much
    constexpr size_t kPerBorder = 4;       // segments kept per tile border, longest first
    constexpr size_t kEntranceNeighbours = 4;
    constexpr size_t kNodeNeighbours = 3;
    constexpr float kMinLink = 10.0f;      // closer than this: no link (the same spot)
    // The mmaps mesh the sea and lake floor as plain ground (flag NAV_GROUND), so a walk on the
    // mesh can run along the bottom; a bot there swims at the surface and loses the path (Balor
    // 2026-12-15: bridge 4 went from 91 to 78%, the bots ending in the sea all round the island).
    // No entrance under water this deep, and no link whose walk goes through it.
    constexpr float kWetDepth = 2.0f;
    constexpr float kWetSample = 10.0f;    // a long leg of a walk is also looked at every this many yd
    constexpr uint32 kMaxSeconds = 600;
    uint32 const startedMs = WorldTimer::getMSTime();

    // Tiles of the area into memory.
    for (float x = minX; x <= maxX + SIZE_OF_GRIDS; x += SIZE_OF_GRIDS / 2)
        for (float y = minY; y <= maxY + SIZE_OF_GRIDS; y += SIZE_OF_GRIDS / 2)
            WorldPosition(mapId, std::min(x, maxX), std::min(y, maxY), 0.0f).loadMapAndVMap(0);

    MMAP::MMapManager* mmap = MMAP::MMapFactory::createOrGetMMapManager();
    dtNavMesh const* mesh = mmap ? mmap->GetNavMesh(mapId) : nullptr;
    dtNavMeshQuery const* query = mmap ? mmap->GetNavMeshQuery(mapId) : nullptr;
    if (!mesh || !query)
    {
        sLog.outError("TRAVELNAVGRAPH map %u has no navmesh loaded", mapId);
        return 0;
    }
    auto inArea = [&](float const* bmin, float const* bmax)
    {
        // Recast x = world y, Recast z = world x
        return bmax[2] >= minX && bmin[2] <= maxX && bmax[0] >= minY && bmin[0] <= maxY;
    };

    // Pieces of the navmesh joined inside the area; the largest by area is the mainland.
    int const maxTiles = mesh->getMaxTiles();
    std::vector<std::vector<int32>> pieceOf(maxTiles);
    for (int t = 0; t < maxTiles; ++t)
    {
        dtMeshTile const* tile = mesh->getTile(t);
        if (!tile || !tile->header || !inArea(tile->header->bmin, tile->header->bmax))
            continue;
        pieceOf[t].assign(tile->header->polyCount, -1);
        for (int p = 0; p < tile->header->polyCount; ++p)
            if (!tile->polys[p].flags || tile->polys[p].getType() == DT_POLYTYPE_OFFMESH_CONNECTION)
                pieceOf[t][p] = -2;
    }
    std::vector<double> pieceArea;
    {
        std::vector<dtPolyRef> stack;
        for (int t = 0; t < maxTiles; ++t)
        {
            dtMeshTile const* tile = mesh->getTile(t);
            if (pieceOf[t].empty())
                continue;
            for (int p = 0; p < tile->header->polyCount; ++p)
            {
                if (pieceOf[t][p] != -1)
                    continue;
                int32 const id = static_cast<int32>(pieceArea.size());
                pieceArea.push_back(0.0);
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
                    double area2 = 0.0;
                    for (int i = 0; i < poly->vertCount; ++i)
                    {
                        float const* a = &at->verts[poly->verts[i] * 3];
                        float const* b = &at->verts[poly->verts[(i + 1) % poly->vertCount] * 3];
                        area2 += static_cast<double>(a[0]) * b[2] - static_cast<double>(b[0]) * a[2];
                    }
                    pieceArea[id] += std::fabs(area2) * 0.5;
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
    }
    if (pieceArea.empty())
    {
        sLog.outError("TRAVELNAVGRAPH map %u: no walkable navmesh in the area", mapId);
        return 0;
    }
    int32 const mainland = static_cast<int32>(std::max_element(pieceArea.begin(), pieceArea.end()) - pieceArea.begin());
    dtQueryFilter filter;
    filter.setIncludeFlags(NAV_GROUND | NAV_WATER);
    filter.setExcludeFlags(0);
    auto wet = [&](float x, float y, float z)
    {
        // GetWaterLevel gives VMAP_INVALID_HEIGHT_VALUE (far below) where there is no liquid.
        return WorldPosition(mapId, x, y, z).getWaterLevel() > z + kWetDepth;
    };
    auto onMainland = [&](WorldPosition const& pos)
    {
        float const point[3] = { pos.getY(), pos.getZ(), pos.getX() };
        float const extents[3] = { 5.0f, 10.0f, 5.0f };
        float nearest[3] = { 0.0f, 0.0f, 0.0f };
        dtPolyRef ref = 0;
        if (dtStatusFailed(query->findNearestPoly(point, extents, &filter, &ref, nearest)) || !ref)
            return false;
        unsigned int salt = 0, it = 0, ip = 0;
        mesh->decodePolyId(ref, salt, it, ip);
        return it < pieceOf.size() && ip < pieceOf[it].size() && pieceOf[it][ip] == mainland;
    };

    // Entrances on the borders between tiles (sides 0: +x Recast = +y world, 2: +z Recast = +x world).
    struct Edge { float from, to; float ya, yb; float fixed; std::vector<std::array<float, 4>> parts; }; // parts: from, to, ya, yb of the merged edges
    struct Member { WorldPosition pos; TravelNode* node = nullptr; bool entrance = false; };
    std::vector<Member> members;                       // entrances first, then travel nodes
    uint32 entrancesWet = 0;
    std::map<std::pair<int, int>, std::vector<uint32>> clusters;
    std::map<std::pair<int, int>, std::pair<std::pair<float, float>, std::pair<float, float>>> bounds; // world x,y min and max
    for (int t = 0; t < maxTiles; ++t)
    {
        dtMeshTile const* tile = mesh->getTile(t);
        if (pieceOf[t].empty())
            continue;
        std::pair<int, int> const key(tile->header->x, tile->header->y);
        bounds[key] = { { tile->header->bmin[2], tile->header->bmin[0] }, { tile->header->bmax[2], tile->header->bmax[0] } };
        for (int side : { 0, 2 })
        {
            int const nx = tile->header->x + (side == 0 ? 1 : 0), ny = tile->header->y + (side == 2 ? 1 : 0);
            dtMeshTile const* other = mesh->getTileAt(nx, ny, 0);
            if (!other || !other->header || !inArea(other->header->bmin, other->header->bmax))
                continue;
            std::vector<Edge> edges;
            for (int p = 0; p < tile->header->polyCount; ++p)
            {
                if (pieceOf[t][p] != mainland)
                    continue;
                dtPoly const& poly = tile->polys[p];
                for (int e = 0; e < poly.vertCount; ++e)
                {
                    if (!(poly.neis[e] & DT_EXT_LINK) || (poly.neis[e] & 0xff) != side)
                        continue;
                    bool joined = false;
                    for (unsigned int k = poly.firstLink; k != DT_NULL_LINK && !joined; k = tile->links[k].next)
                        joined = tile->links[k].edge == e && tile->links[k].ref;
                    if (!joined)
                        continue;
                    float const* va = &tile->verts[poly.verts[e] * 3];
                    float const* vb = &tile->verts[poly.verts[(e + 1) % poly.vertCount] * 3];
                    int const along = side == 0 ? 2 : 0; // Recast z on side 0, Recast x on side 2
                    Edge edge{ va[along], vb[along], va[1], vb[1], va[side == 0 ? 0 : 2] };
                    if (edge.from > edge.to)
                    {
                        std::swap(edge.from, edge.to);
                        std::swap(edge.ya, edge.yb);
                    }
                    edges.push_back(edge);
                }
            }
            std::sort(edges.begin(), edges.end(), [](Edge const& l, Edge const& r) { return l.from < r.from; });
            std::vector<Edge> segments;
            for (size_t i = 0; i < edges.size();)
            {
                Edge segment = edges[i];
                segment.parts.assign(1, { edges[i].from, edges[i].to, edges[i].ya, edges[i].yb });
                size_t j = i + 1;
                while (j < edges.size() && edges[j].from <= segment.to + kMergeGap && std::fabs(edges[j].ya - segment.yb) < kMergeStep)
                {
                    segment.parts.push_back({ edges[j].from, edges[j].to, edges[j].ya, edges[j].yb });
                    if (edges[j].to > segment.to)
                    {
                        segment.to = edges[j].to;
                        segment.yb = edges[j].yb;
                    }
                    ++j;
                }
                i = j;
                if (segment.to - segment.from >= kShortSegment)
                    segments.push_back(segment);
            }
            std::sort(segments.begin(), segments.end(), [](Edge const& l, Edge const& r) { return l.to - l.from > r.to - r.from; });
            if (segments.size() > kPerBorder)
                segments.resize(kPerBorder);
            for (Edge const& segment : segments)
            {
                float const length = segment.to - segment.from;
                std::vector<float> at = length < kLongSegment ? std::vector<float>{ 0.5f } : std::vector<float>{ 0.25f, 0.75f };
                for (float f : at)
                {
                    float const a = segment.from + length * f;
                    // The height of the merged edge under that point (a segment can run over a
                    // hill: its two ends say nothing of the middle); in a gap, the nearest edge end.
                    float h = segment.ya;
                    float bestGap = FLT_MAX;
                    for (auto const& part : segment.parts)
                    {
                        if (a >= part[0] && a <= part[1])
                        {
                            float const t = part[1] > part[0] ? (a - part[0]) / (part[1] - part[0]) : 0.0f;
                            h = part[2] + (part[3] - part[2]) * t;
                            break;
                        }
                        float const gapFrom = std::fabs(a - part[0]), gapTo = std::fabs(a - part[1]);
                        if (gapFrom < bestGap)
                        {
                            bestGap = gapFrom;
                            h = part[2];
                        }
                        if (gapTo < bestGap)
                        {
                            bestGap = gapTo;
                            h = part[3];
                        }
                    }
                    float const recastX = side == 0 ? segment.fixed : a, recastZ = side == 0 ? a : segment.fixed;
                    if (wet(recastZ, recastX, h + 0.5f))
                    {
                        ++entrancesWet;
                        continue;
                    }
                    Member entrance;
                    entrance.pos = WorldPosition(mapId, recastZ, recastX, h + 0.5f);
                    entrance.entrance = true;
                    uint32 const index = static_cast<uint32>(members.size());
                    members.push_back(entrance);
                    clusters[key].push_back(index);
                    clusters[{ nx, ny }].push_back(index);
                }
            }
        }
    }
    uint32 const entranceCount = static_cast<uint32>(members.size());

    // Travel nodes standing in a cluster, on the mainland.
    uint32 nodesOffMainland = 0;
    for (TravelNode* node : graph.getNodes())
    {
        if (!node || node->getMapId() != mapId || node->isTransport() || node->isPortal() || node->getName().rfind("[PH]", 0) == 0 ||
            node->getName().rfind("Nav entrance", 0) == 0)
            continue;
        float const x = node->getPosition()->getX(), y = node->getPosition()->getY();
        for (auto const& box : bounds)
        {
            if (x < box.second.first.first || x >= box.second.second.first || y < box.second.first.second || y >= box.second.second.second)
                continue;
            if (!onMainland(*node->getPosition()))
            {
                ++nodesOffMainland;
                break;
            }
            Member member;
            member.pos = *node->getPosition();
            member.node = node;
            uint32 const index = static_cast<uint32>(members.size());
            members.push_back(member);
            clusters[box.first].push_back(index);
            break;
        }
    }

    // Pairs to ask: in each cluster, every member's nearest entrances.
    std::set<std::pair<uint32, uint32>> pairs;
    for (auto const& cluster : clusters)
    {
        std::vector<uint32> const& list = cluster.second;
        for (uint32 a : list)
        {
            std::vector<std::pair<float, uint32>> closest;
            for (uint32 b : list)
                if (b != a && members[b].entrance)
                {
                    float const straight = members[a].pos.distance(members[b].pos);
                    if (straight >= kMinLink)
                        closest.push_back({ straight, b });
                }
            std::sort(closest.begin(), closest.end());
            size_t const keep = std::min(closest.size(), members[a].entrance ? kEntranceNeighbours : kNodeNeighbours);
            for (size_t i = 0; i < keep; ++i)
                pairs.insert({ std::min(a, closest[i].second), std::max(a, closest[i].second) });
        }
    }

    struct Link { uint32 a, b; float straight, walked; std::vector<WorldPosition> points; };
    std::vector<Link> links;
    uint32 asked = 0, noWalk = 0, tooLong = 0, climbs = 0, wets = 0;
    bool outOfTime = false;
    for (auto const& pair : pairs)
    {
        if (WorldTimer::getMSTime() - startedMs > kMaxSeconds * 1000)
        {
            outOfTime = true;
            break;
        }
        ++asked;
        Member const& a = members[pair.first];
        Member const& b = members[pair.second];
        float const straight = a.pos.distance(b.pos);
        TravelDetourPath walk = FindTravelWalkPath(mapId, a.pos, b.pos, true);
        if (walk.type != PATHFIND_NORMAL || walk.points.size() < 2)
        {
            ++noWalk;
            continue;
        }
        float walked = 0.0f;
        bool climb = false;
        bool swim = wet(walk.points[0].getX(), walk.points[0].getY(), walk.points[0].getZ());
        for (size_t k = 1; k < walk.points.size(); ++k)
        {
            WorldPosition const& p = walk.points[k - 1];
            WorldPosition const& q = walk.points[k];
            float const flat = std::sqrt((p.getX() - q.getX()) * (p.getX() - q.getX()) + (p.getY() - q.getY()) * (p.getY() - q.getY()));
            float const dz = std::fabs(p.getZ() - q.getZ());
            climb = climb || (dz > 10.0f && dz > 2.0f * flat);
            walked += p.distance(q);
            // q itself, and points along a long leg (the walk's points are its turns only)
            for (float along = kWetSample; !swim && along < flat; along += kWetSample)
            {
                float const t = along / flat;
                swim = wet(p.getX() + (q.getX() - p.getX()) * t, p.getY() + (q.getY() - p.getY()) * t, p.getZ() + (q.getZ() - p.getZ()) * t);
            }
            swim = swim || wet(q.getX(), q.getY(), q.getZ());
        }
        if (climb)
        {
            ++climbs;
            continue;
        }
        if (swim)
        {
            ++wets;
            continue;
        }
        if (walked > straight * kWorse + 30.0f)
        {
            ++tooLong;
            continue;
        }
        links.push_back({ pair.first, pair.second, straight, walked, walk.points });
    }

    // Entrances become nodes only for links whose two ends are both usable. An old node within
    // 5 yd stands in for an entrance, unless it is not a place to walk to (then the entrance and
    // its links are dropped).
    uint32 newNodes = 0, standIns = 0;
    std::vector<bool> dropped(members.size(), false);
    std::set<TravelNode*> created;
    auto standIn = [&](uint32 index)
    {
        Member& member = members[index];
        if (member.node || dropped[index] || !member.entrance)
            return;
        TravelNode* old = graph.getNode(member.pos, nullptr, 5.0f);
        if (!old)
            return;
        if (old->isTransport() || old->isPortal() || old->getName().rfind("[PH]", 0) == 0)
        {
            dropped[index] = true;
            ++standIns;
        }
        else
            member.node = old;
    };
    auto make = [&](uint32 index)
    {
        Member& member = members[index];
        if (member.node)
            return;
        size_t const before = graph.getNodes().size();
        member.node = graph.addNode(member.pos, "Nav entrance", false, true);
        if (graph.getNodes().size() > before)
        {
            ++newNodes;
            created.insert(member.node);
        }
    };
    std::string logsDir = sConfig.GetStringDefault("LogsDir", "");
    if (!logsDir.empty() && logsDir.back() != '/' && logsDir.back() != '\\')
        logsDir += '/';
    std::string const fileName = logsDir + "travel_navgraph_map" + std::to_string(mapId) + ".csv";
    FILE* file = fopen(fileName.c_str(), "w");
    if (file)
    {
        fprintf(file, "kind,a,ax,ay,az,b,bx,by,bz,straight,walked,points\n");
    }
    uint32 made = 0;
    std::vector<std::pair<TravelNode*, TravelNode*>> madeLinks; // in the order made, for a save
    for (Link const& link : links)
    {
        standIn(link.a);
        standIn(link.b);
        if (dropped[link.a] || dropped[link.b])
            continue;
        if (members[link.a].node && members[link.a].node == members[link.b].node)
            continue;
        make(link.a);
        make(link.b);
        TravelNode* a = members[link.a].node;
        TravelNode* b = members[link.b].node;
        if (!a || !b || a == b)
            continue;
        std::vector<WorldPosition> const back(link.points.rbegin(), link.points.rend());
        bool any = false;
        for (int direction = 0; direction < 2; ++direction)
        {
            TravelNode* from = direction ? b : a;
            TravelNode* to = direction ? a : b;
            if (from->hasLinkTo(to))
                continue;
            TravelNodePath* path = from->setPathTo(to, TravelNodePath(), true);
            path->setPath(direction ? back : link.points);
            path->calculateCost(false);
            path->setCalculated(true);
            path->setComplete(true);
            sTravelInMemoryLinksMade = true;
            from->setLinked(true); // a later save of these rows must not write linked = 0
            madeLinks.emplace_back(from, to);
            ++made;
            any = true;
        }
        if (file && any)
            fprintf(file, "link,\"%s\",%.1f,%.1f,%.1f,\"%s\",%.1f,%.1f,%.1f,%.0f,%.0f,%u\n", a->getName().c_str(), a->getPosition()->getX(),
                a->getPosition()->getY(), a->getPosition()->getZ(), b->getName().c_str(), b->getPosition()->getX(), b->getPosition()->getY(),
                b->getPosition()->getZ(), link.straight, link.walked, (uint32)link.points.size());
    }
    // A node made for a link that then was not made (two entrances within 5 yd became one node)
    // would be a dead end for a bot that starts or ends nearest to it: taken out again.
    uint32 orphans = 0;
    std::vector<TravelNode*> kept; // the made nodes left in the graph (the others are deleted)
    for (TravelNode* node : created)
    {
        if (!node->getLinks()->empty())
        {
            kept.push_back(node);
            if (file)
                fprintf(file, "node,\"%s\",%.1f,%.1f,%.1f,,,,,,,\n", node->getName().c_str(), node->getPosition()->getX(), node->getPosition()->getY(),
                    node->getPosition()->getZ());
            continue;
        }
        graph.removeNode(node);
        ++orphans;
    }
    if (file)
        fclose(file);
    sLog.outString("TRAVELNAVGRAPH map=%u area x %.0f..%.0f y %.0f..%.0f: %u clusters, mainland %.0f of %.0f sq yd in %u pieces; %u entrances (%u under water left out), "
        "%u travel nodes in clusters (%u off the mainland); %u walks asked: %u whole, %u no whole walk, %u too long, %u climb like a lift or cliff, "
        "%u through water over %.0f yd deep; "
        "%u entrance nodes made (%u taken out again without a link, %u stand-ins dropped), %u links made in memory (both ways counted); %u ms%s; list in %s",
        mapId, minX, maxX, minY, maxY, (uint32)bounds.size(), pieceArea[mainland],
        std::accumulate(pieceArea.begin(), pieceArea.end(), 0.0), (uint32)pieceArea.size(), entranceCount, entrancesWet,
        (uint32)members.size() - entranceCount, nodesOffMainland, asked, (uint32)links.size(), noWalk, tooLong, climbs, wets, kWetDepth, newNodes, orphans, standIns, made,
        WorldTimer::getMSTime() - startedMs, outOfTime ? " (stopped at the time limit)" : "", fileName.c_str());

    // AiPlayerbot.TravelGraphBridge = 5: the area's new nodes and links are also written to the world
    // database, as new rows only, in one transaction (Wetlands, 2026-12-15: the generated graph took
    // the zone from 88% to 97% of walks, where the saved graph has no node within 280 to 500 yd of
    // the basin's way north). New node ids follow the store's highest. Every row is listed in
    // LogsDir/travel_navgraph_saved_<date>.csv, the undo list: "node,<id>" rows from
    // ai_playerbot_travelnode, "link,<id>,<to id>" rows from _link and _path.
    if (saveIds && made)
    {
        if (saveIds->empty())
        {
            sLog.outError("TRAVELNAVGRAPH nothing is saved: no node ids were loaded from the store. The links are in memory for this run only.");
            return made;
        }
        uint32 nextId = 0;
        T4_GUARD("db TravelNode.cpp:5711");
        if (auto result = WorldDatabase.Query("SELECT MAX(`id`) FROM `ai_playerbot_travelnode`"))
            nextId = result->Fetch()[0].GetUInt32() + 1;
        if (!nextId)
        {
            sLog.outError("TRAVELNAVGRAPH nothing is saved: the node table's highest id could not be read.");
            return made;
        }
        std::set<std::pair<uint32, uint32>> storedKeys;
        T4_GUARD("db TravelNode.cpp:5719");
        if (auto result = WorldDatabase.Query("SELECT DISTINCT `node_id`, `to_node_id` FROM `ai_playerbot_travelnode_link`"))
        {
            do
            {
                Field* fields = result->Fetch();
                storedKeys.insert({ fields[0].GetUInt32(), fields[1].GetUInt32() });
            } while (result->NextRow());
        }
        if (!WorldDatabase.BeginTransaction())
        {
            sLog.outError("TRAVELNAVGRAPH nothing is saved: a transaction is already open on this thread.");
            return made;
        }
        std::vector<std::string> undo;
        std::unordered_map<TravelNode*, uint32> newIds;
        std::set<TravelNode*> const keptSet(kept.begin(), kept.end());
        uint32 const firstId = nextId;
        uint32 nodeRows = 0, linkRows = 0, pointRows = 0, skipped = 0;
        auto oldId = [&](TravelNode* node) -> uint32
        {
            auto old = saveIds->find(node);
            return old != saveIds->end() ? old->second : 0;
        };
        // A new node's row goes in with its first link that is saved, so no saved node is a dead end.
        auto idFor = [&](TravelNode* node) -> uint32
        {
            auto found = newIds.find(node);
            if (found != newIds.end())
                return found->second;
            if (!keptSet.count(node))
                return oldId(node);
            uint32 const id = nextId++;
            std::string name = node->getName();
            WorldDatabase.escape_string(name);
            T4_GUARD("db TravelNode.cpp:5753");
            WorldDatabase.PExecute("INSERT INTO `ai_playerbot_travelnode` (`id`, `name`, `map_id`, `x`, `y`, `z`, `linked`) VALUES ('%u', '%s', '%u', '%f', '%f', '%f', '1')",
                id, name.c_str(), node->GetMapId(), node->getPosition()->getX(), node->getPosition()->getY(), node->getPosition()->getZ());
            newIds[node] = id;
            undo.push_back("node," + std::to_string(id));
            ++nodeRows;
            return id;
        };
        for (auto const& [from, to] : madeLinks)
        {
            bool const fromNew = keptSet.count(from) > 0, toNew = keptSet.count(to) > 0;
            uint32 const fromOld = fromNew ? 0 : oldId(from), toOld = toNew ? 0 : oldId(to);
            if ((!fromNew && !fromOld) || (!toNew && !toOld) || from == to ||
                (!fromNew && !toNew && (fromOld == toOld || storedKeys.count({ fromOld, toOld }))))
            {
                ++skipped; // an end with no store id (made by another pass this start), or a key already stored
                continue;
            }
            uint32 const fromId = idFor(from), toId = idFor(to);
            storedKeys.insert({ fromId, toId });
            TravelNodePath* path = from->getPathTo(to);
            std::vector<uint8> const levels = path->getMaxLevelCreature();
            T4_GUARD("db TravelNode.cpp:5774");
            WorldDatabase.PExecute("INSERT INTO `ai_playerbot_travelnode_link` (`node_id`, `to_node_id`, `type`, `object`, `distance`, `swim_distance`, `extra_cost`, `calculated`, `max_creature_0`, `max_creature_1`, `max_creature_2`) VALUES ('%u', '%u', '1', '0', '%f', '%f', '%f', '1', '%u', '%u', '%u')",
                fromId, toId, path->getDistance(), path->getSwimDistance(), path->getExtraCost(), (uint32)levels[0], (uint32)levels[1], (uint32)levels[2]);
            std::vector<WorldPosition> const saved = path->getPath();
            for (uint32 nr = 0; nr < saved.size(); ++nr)
                WorldDatabase.PExecute("INSERT INTO `ai_playerbot_travelnode_path` (`node_id`, `to_node_id`, `nr`, `map_id`, `x`, `y`, `z`) VALUES ('%u', '%u', '%u', '%u', '%f', '%f', '%f')",
                    fromId, toId, nr, saved[nr].GetMapId(), saved[nr].getX(), saved[nr].getY(), saved[nr].getZ());
            undo.push_back("link," + std::to_string(fromId) + "," + std::to_string(toId));
            ++linkRows;
            pointRows += static_cast<uint32>(saved.size());
        }
        // Direct: at startup the database is not async yet, but a queued commit would report success
        // before anything is written (wow review).
        if (!WorldDatabase.CommitTransactionDirect())
        {
            sLog.outError("TRAVELNAVGRAPH NOT saved: the transaction was rolled back (see the SQL error above). The links are in memory for this run only.");
            return made;
        }
        for (auto const& [node, id] : newIds)
            (*saveIds)[node] = id;
        char day[16];
        time_t const now = time(nullptr);
        strftime(day, sizeof(day), "%Y-%m-%d", localtime(&now));
        std::string const undoName = logsDir + "travel_navgraph_saved_" + day + ".csv";
        if (FILE* undoFile = fopen(undoName.c_str(), "a"))
        {
            fseek(undoFile, 0, SEEK_END);
            if (ftell(undoFile) == 0)
                fprintf(undoFile, "kind,id,to_id\n");
            for (std::string const& line : undo)
                fprintf(undoFile, "%s\n", line.c_str());
            fclose(undoFile);
        }
        else
            sLog.outError("TRAVELNAVGRAPH the undo list %s could not be written", undoName.c_str());
        sLog.outString("TRAVELNAVGRAPH SAVED %u node rows (ids %u to %u), %u link rows and %u path points (%u links not saved: an end with no store id, or already stored); "
            "%u made nodes left out for want of a saved link; undo list %s. Set AiPlayerbot.TravelGraphBridge back to 0.",
            nodeRows, firstId, nextId - 1, linkRows, pointRows, skipped, (uint32)kept.size() - nodeRows, undoName.c_str());
    }
    return made;
}

// save = false: the dry run. save = true (AiPlayerbot.TravelGraphBridge = 2): every link the
// simulation makes is also made in the graph and inserted into the world database, as new rows
// only (the store is never rewritten here), and listed in LogsDir/travel_bridges_<date>.csv.
// Returns the number of link rows added.
uint32 LogTravelBridgeDryRun(std::vector<TravelNode*> const& allNodes, bool save, std::unordered_map<TravelNode*, uint32> const& storeIds, bool storeRewritePending)
{
    constexpr float kMaxSwim = 300.0f;       // a bridge with more swimming than this is left out
    TravelStraightWithoutEdgePoints() = 0;   // counted for this check alone (the road check runs first)
    uint32 savedRows = 0, savedPoints = 0, madeLinks = 0;
    FILE* bridgeFile = nullptr;
    if (save)
    {
        std::string logsDir = sConfig.GetStringDefault("LogsDir", "");
        if (!logsDir.empty() && logsDir.back() != '/' && logsDir.back() != '\\')
            logsDir += '/';
        char day[16];
        time_t const now = time(nullptr);
        strftime(day, sizeof(day), "%Y-%m-%d", localtime(&now));
        std::string const fileName = logsDir + "travel_bridges_" + day + ".csv";
        bridgeFile = fopen(fileName.c_str(), "a");
        if (!bridgeFile)
        {
            sLog.outError("TRAVELBRIDGE cannot open %s: nothing is saved, this start is a dry run", fileName.c_str());
            save = false;
        }
        else
        {
            // The file is added to when a day has more than one saving start: one header only.
            fseek(bridgeFile, 0, SEEK_END);
            if (ftell(bridgeFile) == 0)
                fprintf(bridgeFile, "node_id,to_node_id,distance,swim_distance,points,from,to\n");
            sLog.outString("TRAVELBRIDGE SAVING: links are added to the graph and inserted into ai_playerbot_travelnode_link and _path (new rows only); list in %s", fileName.c_str());
        }
    }
    // The keys the two tables hold now. A link can leave memory after the load while its rows
    // stay (removeLowNodes, the taxi passes), so "no link in memory" is not proof of a free key,
    // and one failing INSERT rolls the whole map back.
    std::set<std::pair<uint32, uint32>> storedKeys;
    if (save)
    {
        if (storeRewritePending)
        {
            sLog.outError("TRAVELBRIDGE nothing is saved: the node store is marked for a full rewrite in this start (hasToSave), which deletes and rewrites all three tables. This start is a dry run.");
            save = false;
        }
        else if (storeIds.empty())
        {
            sLog.outError("TRAVELBRIDGE nothing is saved: no node ids were loaded from the store (first-boot generation?). This start is a dry run.");
            save = false;
        }
        else
        {
            for (char const* table : { "ai_playerbot_travelnode_link", "ai_playerbot_travelnode_path" })
            {
                T4_GUARD("db TravelNode.cpp:5869");
                auto result = WorldDatabase.PQuery("SELECT DISTINCT node_id, to_node_id FROM %s", table);
                if (result)
                {
                    do
                    {
                        Field* fields = result->Fetch();
                        storedKeys.insert({ fields[0].GetUInt32(), fields[1].GetUInt32() });
                    } while (result->NextRow());
                }
            }
            sLog.outString("TRAVELBRIDGE the store holds %u link keys before the save", (uint32)storedKeys.size());
        }
    }
    constexpr float kBridgeRadius = 1500.0f; // straight yards between the two nodes of a bridge
    // A group with no node of another group within that is asked out to this far instead (the
    // simulation only). On Kalimdor 20 pieces stayed and not one bridge was found after the first
    // saves (2026-12-14): where the graph has no nodes along a road, the nearest partner is far.
    constexpr float kBridgeWideRadius = 3000.0f;
    constexpr uint32 kPairsPerPiece = 3;
    constexpr uint32 kMinMapNodes = 100;     // continents; instance maps are joined by portals
    constexpr uint32 kMaxSeconds = 300;      // the probing stops after this long, whatever is left
    uint32 const startMs = WorldTimer::getMSTime();
    bool outOfTime = false;

    // Reach by the links every bot can use: walking, boats and zeppelins, instance doors and
    // fixed portals. Flight paths (known paths, gold) and teleport spells are left out, so a zone
    // joined to the rest only by a flight master counts as cut off here. Such a zone is one piece
    // with the rest for the node search's own "can this route exist" test (all links), which is
    // why the pieces are counted both ways below.
    std::unordered_map<TravelNode*, uint32> indexOf;
    for (uint32 i = 0; i < allNodes.size(); ++i)
        indexOf[allNodes[i]] = i;
    std::vector<std::vector<uint8>> freeReach(allNodes.size());
    for (uint32 i = 0; i < allNodes.size(); ++i)
    {
        std::vector<uint8>& seen = freeReach[i];
        seen.assign(allNodes.size(), 0);
        std::vector<uint32> open = { i };
        seen[i] = 1;
        while (!open.empty())
        {
            TravelNode* node = allNodes[open.back()];
            open.pop_back();
            for (auto& link : *node->getLinks())
            {
                TravelNodePathType const type = link.second->getPathType();
                if (type == TravelNodePathType::flightPath || type == TravelNodePathType::teleportSpell)
                    continue;
                // Not by way of another map. After the first save (2026-12-14 14:03) Arathi and the
                // Hinterlands counted as joined to the rest of the Eastern Kingdoms, but only by the
                // Revantusk ship to Kalimdor and a zeppelin back (119 links to Loch Modan): they
                // were one piece, so no walk bridge to Hillsbrad or the Wetlands was ever asked.
                // A boat or lift that stays on the map still joins (Feathermoon, Thunder Bluff).
                if (link.first->getMapId() != allNodes[i]->getMapId())
                    continue;
                auto it = indexOf.find(link.first);
                if (it == indexOf.end() || seen[it->second])
                    continue;
                seen[it->second] = 1;
                open.push_back(it->second);
            }
        }
    }

    // Boats, zeppelins and trams: one line per vehicle and pair of zones it joins, with how many
    // nodes each end reaches and is reached by over the free links (a dock that only a handful
    // of nodes reach is a route most bots cannot use).
    {
        std::vector<uint32> mutual(allNodes.size(), 0);
        for (uint32 i = 0; i < allNodes.size(); ++i)
            for (uint32 j = 0; j < allNodes.size(); ++j)
                if (freeReach[i][j] && freeReach[j][i])
                    ++mutual[i];
        struct Route { uint32 links = 0; uint32 fromReach = 0; uint32 toReach = 0; };
        std::map<std::string, Route> routes;
        uint32 transportLinks = 0;
        for (uint32 i = 0; i < allNodes.size(); ++i)
        {
            for (auto& link : *allNodes[i]->getLinks())
            {
                if (link.second->getPathType() != TravelNodePathType::transport)
                    continue;
                auto it = indexOf.find(link.first);
                if (it == indexOf.end())
                    continue;
                ++transportLinks;
                uint32 const entry = static_cast<uint32>(link.second->getPathObject());
                GameObjectInfo const* info = sGOStorage.LookupEntry<GameObjectInfo>(entry);
                std::ostringstream key;
                key << "entry=" << entry << " [" << (info ? info->name : "?") << "] map " << allNodes[i]->getMapId() << " "
                    << allNodes[i]->getPosition()->GetAreaName(true, true) << " -> map " << link.first->getMapId() << " "
                    << link.first->getPosition()->GetAreaName(true, true);
                Route& route = routes[key.str()];
                ++route.links;
                route.fromReach = std::max(route.fromReach, mutual[i]);
                route.toReach = std::max(route.toReach, mutual[it->second]);
            }
        }
        sLog.outString("TRAVELTRANSPORT %u transport links in %u vehicle and zone pairs (reach = nodes of its own map joined both ways without flight paths and spells, of %u in all)",
            transportLinks, (uint32)routes.size(), (uint32)allNodes.size());
        for (auto& route : routes)
            sLog.outString("TRAVELTRANSPORT %s links=%u reach from=%u to=%u", route.first.c_str(), route.second.links,
                route.second.fromReach, route.second.toReach);
    }
    std::map<uint32, std::vector<TravelNode*>> byMap;
    for (TravelNode* node : allNodes)
        byMap[node->getMapId()].push_back(node);
    for (auto& mapNodes : byMap)
    {
        std::vector<TravelNode*> const& nodes = mapNodes.second;
        if (nodes.size() < kMinMapNodes)
            continue;
        // Not a bridge end: a node on a vehicle, and a placeholder ("[PH] Teleport to Booty Bay"),
        // which is no place to walk to and only uses up the pairs asked.
        std::vector<uint8> skipAsEnd(nodes.size(), 0);
        for (size_t i = 0; i < nodes.size(); ++i)
            skipAsEnd[i] = nodes[i]->isTransport() || nodes[i]->getName().compare(0, 4, "[PH]") == 0;
        // Nodes no walk path can start or end at, and why (see TravelWalkSnapClass). The
        // simulation does not ask pairs with such a node: the probe can only fail there, and
        // dozens of doors off the navmesh used up a group's pairs. The listing still shows them.
        std::vector<uint8> offMesh;
        {
            static char const* const kWhy[] = { "ok", "no navmesh", "no tile", "no polygon within 5 yd", "polygon too far above" };
            uint32 counts[5] = { 0, 0, 0, 0, 0 };
            offMesh.assign(nodes.size(), 0);
            uint32 listed = 0;
            for (size_t i = 0; i < nodes.size(); ++i)
            {
                if (skipAsEnd[i])
                    continue;
                float nearest = -1.0f, nearestDz = 0.0f;
                int const why = TravelWalkSnapClass(*nodes[i]->getPosition(), nearest, nearestDz);
                ++counts[why];
                offMesh[i] = why ? 1 : 0;
                if (!why || listed++ >= 150)
                    continue;
                sLog.outString("TRAVELSNAP map=%u [%s / %s] (%.0f %.0f %.0f) %s; nearest walkable polygon %.1f yd away (%.1f in height), links=%u", mapNodes.first,
                    nodes[i]->getName().c_str(), nodes[i]->getPosition()->GetAreaName(true, true).c_str(),
                    nodes[i]->getPosition()->getX(), nodes[i]->getPosition()->getY(), nodes[i]->getPosition()->getZ(),
                    kWhy[why], nearest, nearestDz, (uint32)nodes[i]->getLinks()->size());
            }
            sLog.outString("TRAVELSNAP map=%u nodes a walk path can start at=%u, cannot: no navmesh=%u, no tile=%u, no polygon within 5 yd=%u, polygon too far above=%u%s",
                mapNodes.first, counts[0], counts[1], counts[2], counts[3], counts[4], listed > 150 ? " (list stopped at 150)" : "");
        }
        // Pieces by every kind of link, counted only (the node search's own view).
        uint32 allLinkPieces = 0;
        {
            std::vector<uint8> placed(nodes.size(), 0);
            for (size_t i = 0; i < nodes.size(); ++i)
            {
                if (placed[i])
                    continue;
                ++allLinkPieces;
                for (size_t j = i; j < nodes.size(); ++j)
                    if (!placed[j] && nodes[i]->hasRouteTo(nodes[j]) && nodes[j]->hasRouteTo(nodes[i]))
                        placed[j] = 1;
            }
        }
        // Pieces: nodes that reach each other by the links every bot can use (so an island
        // joined by a boat is not a piece of its own, one joined only by a flight path is).
        std::vector<int> pieceOf(nodes.size(), -1);
        std::vector<uint32> pieceSize;
        for (size_t i = 0; i < nodes.size(); ++i)
        {
            if (pieceOf[i] >= 0)
                continue;
            int const piece = static_cast<int>(pieceSize.size());
            pieceOf[i] = piece;
            uint32 size = 1;
            for (size_t j = i + 1; j < nodes.size(); ++j)
            {
                if (pieceOf[j] < 0 && freeReach[indexOf[nodes[i]]][indexOf[nodes[j]]] && freeReach[indexOf[nodes[j]]][indexOf[nodes[i]]])
                {
                    pieceOf[j] = piece;
                    ++size;
                }
            }
            pieceSize.push_back(size);
        }
        int mainPiece = 0;
        for (size_t k = 0; k < pieceSize.size(); ++k)
            if (pieceSize[k] > pieceSize[mainPiece])
                mainPiece = static_cast<int>(k);
        sLog.outString("TRAVELBRIDGE map=%u nodes=%u pieces=%u without flight paths, spells and ways over another map (%u with every kind of link) main piece=%u nodes (the listing below adds nothing)",
            mapNodes.first, (uint32)nodes.size(), (uint32)pieceSize.size(), allLinkPieces, pieceSize[mainPiece]);

        uint32 piecesBridged = 0, piecesBridgedBothWays = 0, piecesNoBridge = 0;
        for (int piece = 0; piece < static_cast<int>(pieceSize.size()); ++piece)
        {
            if (piece == mainPiece)
                continue;
            if (outOfTime || (WorldTimer::getMSTime() - startMs) / 1000 >= kMaxSeconds)
            {
                if (!outOfTime)
                    sLog.outString("TRAVELBRIDGE stopped after %u s at map %u, piece %d of %u: the rest was not probed",
                        kMaxSeconds, mapNodes.first, piece, (uint32)pieceSize.size());
                outOfTime = true;
                break;
            }
            // The nearest pairs (a node of this piece, a node of another piece).
            struct Pair { float dist; size_t from, to; };
            std::vector<Pair> pairs;
            for (size_t i = 0; i < nodes.size(); ++i)
            {
                if (pieceOf[i] != piece || skipAsEnd[i])
                    continue;
                for (size_t j = 0; j < nodes.size(); ++j)
                {
                    if (pieceOf[j] == piece || skipAsEnd[j])
                        continue;
                    float const dist = nodes[i]->getPosition()->distance(*nodes[j]->getPosition());
                    if (dist <= kBridgeRadius)
                        pairs.push_back({ dist, i, j });
                }
            }
            std::sort(pairs.begin(), pairs.end(), [](Pair const& a, Pair const& b) { return a.dist < b.dist; });
            std::string const pieceName = nodes[std::find(pieceOf.begin(), pieceOf.end(), piece) - pieceOf.begin()]->getName();
            if (pairs.empty())
            {
                ++piecesNoBridge;
                sLog.outString("TRAVELBRIDGE map=%u piece of %u (%s): no node of another piece within %.0f yd", mapNodes.first,
                    pieceSize[piece], pieceName.c_str(), kBridgeRadius);
                continue;
            }
            bool anyWay = false, bothWays = false;
            uint32 tried = 0;
            for (Pair const& pair : pairs)
            {
                if (tried++ == kPairsPerPiece)
                    break;
                TravelNode* from = nodes[pair.from];
                TravelNode* to = nodes[pair.to];
                std::vector<WorldPosition> there, back;
                bool const forward = ProbeTravelWalkLink(*from->getPosition(), *to->getPosition(), there);
                bool const reverse = ProbeTravelWalkLink(*to->getPosition(), *from->getPosition(), back);
                std::vector<WorldPosition> const& shown = forward ? there : back;
                float walked = 0.0f, swim = 0.0f;
                if (forward || reverse)
                {
                    for (size_t n = 1; n < shown.size(); ++n)
                    {
                        float const leg = shown[n - 1].distance(shown[n]);
                        walked += leg;
                        if (shown[n].isInWater())
                            swim += leg;
                    }
                }
                // How far from its goal a refused path ended: a gap that grows with the straight
                // distance means the probe ran out of steps, a fixed one a real obstacle.
                float const gapThere = there.empty() ? pair.dist : there.back().distance(*to->getPosition());
                float const gapBack = back.empty() ? pair.dist : back.back().distance(*from->getPosition());
                anyWay = anyWay || forward || reverse;
                bothWays = bothWays || (forward && reverse);
                sLog.outString("TRAVELBRIDGE map=%u piece of %u -> piece of %u: [%s / %s] to [%s / %s] straight=%.0f walked=%.0f swim=%.0f points=%u forward=%s reverse=%s end gap=%.0f/%.0f",
                    mapNodes.first, pieceSize[piece], pieceSize[pieceOf[pair.to]],
                    from->getName().c_str(), from->getPosition()->GetAreaName(true, true).c_str(),
                    to->getName().c_str(), to->getPosition()->GetAreaName(true, true).c_str(),
                    pair.dist, walked, swim, (uint32)shown.size(), forward ? "yes" : "no", reverse ? "yes" : "no", gapThere, gapBack);
            }
            if (bothWays)
                ++piecesBridgedBothWays;
            if (anyWay)
                ++piecesBridged;
            else
                ++piecesNoBridge;
        }
        // What the graph would look like with the bridges in: simulated, nothing is linked. A
        // piece joins another when one of its 8 nearest node pairs has a walk path both ways;
        // joined pieces count as one in the next round, so a chain of islands closes up.
        {
            constexpr uint32 kSimPairs = 3;     // nearest pairs asked per neighbouring group
            constexpr uint32 kSimPairsMax = 60; // and per group in one round
            constexpr uint32 kSimRounds = 8;
            std::vector<int> group(pieceOf);
            uint32 bridges = 0, probes = 0, rounds = 0, oneWayRefusals = 0, swimRefusals = 0;
            // One transaction a map: all of its rows or none. Startup runs before the core allows
            // async transactions, so the commit below is synchronous and rolls back at the first
            // failing statement. The CSV and "saved" lines are held back until it has succeeded.
            bool saveMap = save;
            if (saveMap && !WorldDatabase.BeginTransaction())
            {
                sLog.outError("TRAVELBRIDGE map=%u NOT saved: a transaction is already open on this thread. Links of this map are simulated only.", mapNodes.first);
                saveMap = false;
            }
            std::vector<std::string> mapCsvLines, mapSavedLines;
            uint32 mapRows = 0, mapPoints = 0;
            uint32 const mapStartMs = WorldTimer::getMSTime();
            std::map<int, std::vector<std::string>> refused;
            bool changed = true;
            while (changed && rounds < kSimRounds && !outOfTime)
            {
                changed = false;
                ++rounds;
                std::vector<uint32> groupSize(pieceSize.size(), 0);
                for (int g : group)
                    ++groupSize[g];
                int mainGroup = 0;
                for (size_t k = 0; k < groupSize.size(); ++k)
                    if (groupSize[k] > groupSize[mainGroup])
                        mainGroup = static_cast<int>(k);
                for (int g = 0; g < static_cast<int>(groupSize.size()); ++g)
                {
                    if (!groupSize[g] || g == mainGroup)
                        continue;
                    if ((WorldTimer::getMSTime() - startMs) / 1000 >= kMaxSeconds)
                    {
                        outOfTime = true;
                        break;
                    }
                    refused[g].clear();
                    struct Pair { float dist; size_t from, to; };
                    std::vector<Pair> pairs, widePairs;
                    size_t groupNode = nodes.size();
                    for (size_t i = 0; i < nodes.size(); ++i)
                    {
                        if (group[i] != g || skipAsEnd[i] || offMesh[i])
                            continue;
                        groupNode = i;
                        for (size_t j = 0; j < nodes.size(); ++j)
                        {
                            if (group[j] == g || skipAsEnd[j] || offMesh[j])
                                continue;
                            float const dist = nodes[i]->getPosition()->distance(*nodes[j]->getPosition());
                            if (dist <= kBridgeRadius)
                                pairs.push_back({ dist, i, j });
                            else if (dist <= kBridgeWideRadius)
                                widePairs.push_back({ dist, i, j });
                        }
                    }
                    if (pairs.empty() && !widePairs.empty())
                    {
                        if (rounds == 1)
                            sLog.outString("TRAVELBRIDGE map=%u the group of [%s / %s] (%u nodes) has no node of another group within %.0f yd: asked out to %.0f yd",
                                mapNodes.first, nodes[groupNode]->getName().c_str(), nodes[groupNode]->getPosition()->GetAreaName(true, true).c_str(),
                                groupSize[g], kBridgeRadius, kBridgeWideRadius);
                        pairs.swap(widePairs);
                    }
                    std::sort(pairs.begin(), pairs.end(), [](Pair const& a, Pair const& b) { return a.dist < b.dist; });
                    // The nearest pairs to each neighbouring group, not the nearest pairs overall:
                    // a large group's nearest pairs all point at one small neighbour (first run,
                    // 2026-12-14: the Hinterlands group of 151 nodes stayed apart that way).
                    {
                        std::map<int, uint32> perGroup;
                        std::vector<Pair> kept;
                        for (Pair const& pair : pairs)
                            if (perGroup[group[pair.to]]++ < kSimPairs)
                                kept.push_back(pair);
                        // The largest neighbour first: a big group has dozens of one-node
                        // neighbours close by (instance doors, portals), and they used up the
                        // pairs before the group that matters was asked (third run, 2026-12-14:
                        // the Hinterlands group of 243 nodes never asked toward the main piece).
                        std::stable_sort(kept.begin(), kept.end(), [&](Pair const& a, Pair const& b)
                            { return groupSize[group[a.to]] > groupSize[group[b.to]]; });
                        if (kept.size() > kSimPairsMax)
                            kept.resize(kSimPairsMax);
                        pairs.swap(kept);
                    }
                    for (Pair const& pair : pairs)
                    {
                        std::vector<WorldPosition> there, back;
                        ++probes;
                        bool const forward = ProbeTravelWalkLink(*nodes[pair.from]->getPosition(), *nodes[pair.to]->getPosition(), there);
                        bool const reverse = ProbeTravelWalkLink(*nodes[pair.to]->getPosition(), *nodes[pair.from]->getPosition(), back);
                        // A path in one direction is enough: the navmesh is the same both ways on
                        // maps 0 and 1 (no off-mesh connections there; Alterac Valley has three; climb height is symmetric), so the
                        // other direction is the same points reversed, as the generator takes them.
                        // A probe that arrives one way only ran out of steps the other way.
                        if (forward != reverse)
                            ++oneWayRefusals;
                        if (!forward && !reverse)
                        {
                            // Kept for the "still apart" list: what this group last asked and how it ended.
                            std::vector<std::string>& lines = refused[g];
                            if (lines.size() < 6)
                            {
                                char line[512];
                                snprintf(line, sizeof(line), "[%s / %s] to [%s / %s] straight=%.0f points=%u/%u forward=%s reverse=%s end gap=%.0f/%.0f",
                                    nodes[pair.from]->getName().c_str(), nodes[pair.from]->getPosition()->GetAreaName(true, true).c_str(),
                                    nodes[pair.to]->getName().c_str(), nodes[pair.to]->getPosition()->GetAreaName(true, true).c_str(),
                                    pair.dist, (uint32)there.size(), (uint32)back.size(), forward ? "yes" : "no", reverse ? "yes" : "no",
                                    there.back().distance(*nodes[pair.to]->getPosition()), back.back().distance(*nodes[pair.from]->getPosition()));
                                lines.push_back(line);
                            }
                            continue;
                        }
                        // The points from the pair's first node to its second.
                        std::vector<WorldPosition> points = forward ? there : std::vector<WorldPosition>(back.rbegin(), back.rend());
                        float swim = 0.0f;
                        for (size_t n = 1; n < points.size(); ++n)
                            if (points[n].isInWater())
                                swim += points[n - 1].distance(points[n]);
                        if (swim > kMaxSwim)
                        {
                            std::vector<std::string>& lines = refused[g];
                            if (lines.size() < 6)
                            {
                                char line[512];
                                snprintf(line, sizeof(line), "[%s / %s] to [%s / %s] straight=%.0f has a path, left out for its swim of %.0f yd",
                                    nodes[pair.from]->getName().c_str(), nodes[pair.from]->getPosition()->GetAreaName(true, true).c_str(),
                                    nodes[pair.to]->getName().c_str(), nodes[pair.to]->getPosition()->GetAreaName(true, true).c_str(), pair.dist, swim);
                                lines.push_back(line);
                            }
                            ++swimRefusals;
                            continue;
                        }
                        if (saveMap)
                        {
                            // Both directions, each only where the graph has no link yet (the store
                            // holds one-way links). A loaded link always has its row, so a missing
                            // link means a free key in both tables.
                            for (int direction = 0; direction < 2; ++direction)
                            {
                                TravelNode* a = nodes[direction ? pair.to : pair.from];
                                TravelNode* b = nodes[direction ? pair.from : pair.to];
                                auto aId = storeIds.find(a);
                                auto bId = storeIds.find(b);
                                if (aId == storeIds.end() || bId == storeIds.end() || a->hasLinkTo(b))
                                    continue;
                                if (aId->second == bId->second || !storedKeys.insert({ aId->second, bId->second }).second)
                                {
                                    sLog.outString("TRAVELBRIDGE not saved, the store already has rows for %u -> %u [%s] to [%s]", aId->second, bId->second,
                                        a->getName().c_str(), b->getName().c_str());
                                    continue;
                                }
                                TravelNodePath* path = a->setPathTo(b, TravelNodePath(), true);
                                path->setPath(direction ? std::vector<WorldPosition>(points.rbegin(), points.rend()) : points);
                                path->calculateCost(false); // distance, swim distance and the creature levels along it
                                path->setCalculated(true);
                                path->setComplete(true);
                                std::vector<uint8> const levels = path->getMaxLevelCreature();
                                T4_GUARD("db TravelNode.cpp:6299");
                                WorldDatabase.PExecute("INSERT INTO `ai_playerbot_travelnode_link` (`node_id`, `to_node_id`, `type`, `object`, `distance`, `swim_distance`, `extra_cost`, `calculated`, `max_creature_0`, `max_creature_1`, `max_creature_2`) VALUES ('%u', '%u', '1', '0', '%f', '%f', '%f', '1', '%u', '%u', '%u')",
                                    aId->second, bId->second, path->getDistance(), path->getSwimDistance(), path->getExtraCost(),
                                    (uint32)levels[0], (uint32)levels[1], (uint32)levels[2]);
                                std::vector<WorldPosition> const saved = path->getPath();
                                for (uint32 nr = 0; nr < saved.size(); ++nr)
                                    WorldDatabase.PExecute("INSERT INTO `ai_playerbot_travelnode_path` (`node_id`, `to_node_id`, `nr`, `map_id`, `x`, `y`, `z`) VALUES ('%u', '%u', '%u', '%u', '%f', '%f', '%f')",
                                        aId->second, bId->second, nr, saved[nr].GetMapId(), saved[nr].getX(), saved[nr].getY(), saved[nr].getZ());
                                char line[768];
                                snprintf(line, sizeof(line), "%u,%u,%.1f,%.1f,%u,\"%s\",\"%s\"", aId->second, bId->second, path->getDistance(), path->getSwimDistance(),
                                    (uint32)saved.size(), a->getName().c_str(), b->getName().c_str());
                                mapCsvLines.push_back(line);
                                snprintf(line, sizeof(line), "%u -> %u [%s] to [%s] distance=%.0f swim=%.0f points=%u creature levels=%u/%u/%u", aId->second, bId->second,
                                    a->getName().c_str(), b->getName().c_str(), path->getDistance(), path->getSwimDistance(), (uint32)saved.size(),
                                    (uint32)levels[0], (uint32)levels[1], (uint32)levels[2]);
                                mapSavedLines.push_back(line);
                                ++mapRows;
                                ++madeLinks;
                                mapPoints += static_cast<uint32>(saved.size());
                            }
                        }
                        int const into = group[pair.to];
                        float walkedYards = 0.0f;
                        for (size_t n = 1; n < points.size(); ++n)
                            walkedYards += points[n - 1].distance(points[n]);
                        // walked against straight: a link that goes far round (over twice the straight line) is one to
                        // look at before it is saved.
                        sLog.outString("TRAVELBRIDGE map=%u would link: [%s / %s] and [%s / %s] straight=%.0f walked=%.0f (%.1f times) swim=%.0f (group of %u joins group of %u)", mapNodes.first,
                            nodes[pair.from]->getName().c_str(), nodes[pair.from]->getPosition()->GetAreaName(true, true).c_str(),
                            nodes[pair.to]->getName().c_str(), nodes[pair.to]->getPosition()->GetAreaName(true, true).c_str(),
                            pair.dist, walkedYards, pair.dist > 0.0f ? walkedYards / pair.dist : 0.0f, swim, groupSize[g], groupSize[into]);
                        groupSize[into] += groupSize[g];
                        groupSize[g] = 0;
                        for (int& member : group)
                            if (member == g)
                                member = into;
                        ++bridges;
                        changed = true;
                        break;
                    }
                }
            }
            std::vector<uint32> groupSize(pieceSize.size(), 0);
            for (int g : group)
                ++groupSize[g];
            uint32 left = 0, largest = 0;
            size_t largestGroup = 0;
            for (size_t k = 0; k < groupSize.size(); ++k)
            {
                if (groupSize[k])
                    ++left;
                if (groupSize[k] > largest)
                {
                    largest = groupSize[k];
                    largestGroup = k;
                }
            }
            sLog.outString("TRAVELBRIDGE map=%u simulated: with %u bridges (%u pairs asked, %u rounds, 3 nearest pairs to each neighbouring piece) the %u pieces become %u, the main piece %u of %u nodes%s",
                mapNodes.first, bridges, probes, rounds, (uint32)pieceSize.size(), left, largest, (uint32)nodes.size(), outOfTime ? " (stopped early)" : "");
            uint32 listed = 0;
            for (size_t k = 0; k < groupSize.size(); ++k)
            {
                if (!groupSize[k] || k == largestGroup)
                    continue;
                if (listed++ == 40)
                {
                    sLog.outString("TRAVELBRIDGE map=%u still apart: more than 40, list stopped", mapNodes.first);
                    break;
                }
                TravelNode* first = nodes[std::find(group.begin(), group.end(), static_cast<int>(k)) - group.begin()];
                sLog.outString("TRAVELBRIDGE map=%u still apart: %u nodes, e.g. [%s / %s] (%.0f %.0f %.0f)", mapNodes.first, groupSize[k],
                    first->getName().c_str(), first->getPosition()->GetAreaName(true, true).c_str(),
                    first->getPosition()->getX(), first->getPosition()->getY(), first->getPosition()->getZ());
                if (groupSize[k] >= 10)
                    for (std::string const& line : refused[static_cast<int>(k)])
                        sLog.outString("TRAVELBRIDGE map=%u   asked and refused: %s", mapNodes.first, line.c_str());
            }
            if (saveMap)
            {
                if (WorldDatabase.CommitTransaction())
                {
                    for (std::string const& line : mapCsvLines)
                        fprintf(bridgeFile, "%s\n", line.c_str());
                    fflush(bridgeFile);
                    for (std::string const& line : mapSavedLines)
                        sLog.outString("TRAVELBRIDGE saved: %s", line.c_str());
                    savedRows += mapRows;
                    savedPoints += mapPoints;
                    sLog.outString("TRAVELBRIDGE map=%u SAVED %u link rows and %u path points in %u s", mapNodes.first, mapRows, mapPoints,
                        (WorldTimer::getMSTime() - mapStartMs) / 1000);
                }
                else
                    sLog.outError("TRAVELBRIDGE map=%u NOT saved: the transaction was rolled back (see the SQL error above). Its %u links exist in memory for this run only and are in no file.",
                        mapNodes.first, mapRows);
            }
            sLog.outString("TRAVELBRIDGE map=%u pairs with a path left out for more than %.0f yd of swimming: %u", mapNodes.first, kMaxSwim, swimRefusals);
            sLog.outString("TRAVELBRIDGE map=%u pairs asked whose probe arrived one way only: %u (taken as links: the navmesh is the same in both directions, the other way is the same path reversed)",
                mapNodes.first, oneWayRefusals);
        }
        sLog.outString("TRAVELBRIDGE map=%u summary: %u pieces besides the main one; a walk bridge found for %u (both ways for %u), none for %u%s. "
            "A \"no\" is not final: the probe is a little stricter than the real link pass (no 20 yd allowance at doors and boats, no joining of two half paths)",
            mapNodes.first, (uint32)pieceSize.size() - 1, piecesBridged, piecesBridgedBothWays, piecesNoBridge, outOfTime ? " (stopped early)" : "");
    }
    if (bridgeFile)
        fclose(bridgeFile);
    if (save)
        sLog.outString("TRAVELBRIDGE SAVED %u link rows and %u path points. Set AiPlayerbot.TravelGraphBridge back to 0.", savedRows, savedPoints);
    sLog.outString("TRAVELBRIDGE %s took %u s", save ? "saving run" : "dry run", (WorldTimer::getMSTime() - startMs) / 1000);
    sLog.outString("TRAVELBRIDGE straight lines left as two points for want of edge points: %u", TravelStraightWithoutEdgePoints().load());
    return madeLinks; // links now in the graph, saved or not: the caller works the reach out again
}

// AiPlayerbot.UndercityLiftTops: the ruins over Undercity have no travel node at the lift doors, in
// the hall or in the courtyard, so the nodes nearest a bot that came up are all underground and its
// route never starts. One node at each door, linked both ways to the front gate's node, for this run
// alone: no DB row. The lift itself gets no link: TryMesaLift stages those trips before any route is
// made, and a walk link would send a bot through the air. Runs once at startup, before the coverage
// pass and before any plan reads the graph.
void AddUndercityLiftTopNodes(TravelNodeMap& graph, bool storeWillBeSaved)
{
    if (!ai::UndercityLiftTopsOn())
        return;
    uint32 const bridge = sPlayerbotAIConfig.travelGraphBridge;
    if (storeWillBeSaved || bridge == 2 || bridge == 3 || bridge == 5)
    {
        sLog.outError("UCLIFTTOP no door nodes: this start may write the travel store (TravelGraphBridge = %u, store to save %u) and they are for memory only.",
            bridge, uint32(storeWillBeSaved));
        return;
    }
    // "Tirisfal Glades Ruins of Lordaeron" (node 1951 in the store of 2026-12-21).
    TravelNode* const gate = graph.getNode(WorldPosition(0, 1864.67f, 339.81f, 61.63f), nullptr, 5.0f);
    if (!gate)
    {
        sLog.outError("UCLIFTTOP no door nodes: no travel node at the front gate of the Ruins of Lordaeron.");
        return;
    }
    uint32 nodes = 0, links = 0;
    for (ai::LiftDoor const& door : ai::kLiftDoors)
    {
        if (door.set != ai::LiftDoorSet::Undercity)
            continue;
        WorldPosition const doorPos(0, door.x, door.y, door.z);
        std::vector<WorldPosition> out, in;
        bool const canOut = ProbeTravelWalkLink(doorPos, *gate->getPosition(), out);
        bool const canIn = ProbeTravelWalkLink(*gate->getPosition(), doorPos, in);
        if (!canOut || !canIn)
        {
            sLog.outError("UCLIFTTOP %s: no node, the walk to the gate %s and the walk back %s.", door.name,
                canOut ? "is there" : "failed", canIn ? "is there" : "failed");
            continue;
        }
        TravelNode* const node = graph.addNode(doorPos, door.name, false, true);
        ++nodes;
        float yards[2] = { 0.0f, 0.0f };
        for (int direction = 0; direction < 2; ++direction)
        {
            TravelNode* const from = direction ? gate : node;
            TravelNode* const to = direction ? node : gate;
            if (from->hasLinkTo(to))
                continue;
            TravelNodePath* const path = from->setPathTo(to, TravelNodePath(), true);
            path->setPath(direction ? in : out);
            path->calculateCost(false);
            path->setCalculated(true);
            path->setComplete(true);
            sTravelInMemoryLinksMade = true;
            from->setLinked(true);
            yards[direction] = path->getDistance();
            ++links;
        }
        sLog.outString("UCLIFTTOP %s: to the gate %.0f yd, back %.0f yd.", door.name, yards[0], yards[1]);
    }
    sLog.outString("UCLIFTTOP done: %u door nodes, %u links, in memory only.", nodes, links);
}
} // namespace

void TravelNodeMap::generateWalkPathMapSync(uint32 mapId, uint32& donePairs, uint32& linkedPairs, uint32 logEvery, uint32& sinceLog, uint32 totalPairs, uint32 startMs)
{
    for (auto& startNode : sTravelNodeMap.GetNodes(WorldPosition(mapId, 1, 1)))
    {
        if (startNode->IsLinked())
            continue;

        std::vector<TravelNode*> candidates = sTravelNodeMap.GetNodes(*startNode->getPosition(), ai::kTravelGenLinkRadius);
        uint32 kept = 0;
        for (auto& endNode : candidates)
        {
            if (kept >= ai::kTravelGenMaxLinksPerNode)
                break;

            if (endNode->IsTransport() && endNode->IsLinked())
                continue;

            if (startNode == endNode)
                continue;

            if (startNode->hasCompletePathTo(endNode))
                continue;

            if (startNode->GetMapId() != endNode->GetMapId())
                continue;

            if (startNode->hasLinkTo(endNode))
                continue;
            if (startNode->hasRouteTo(endNode, true))
            {
                TravelNodeRoute existing = sTravelNodeMap.GetRoute(startNode, endNode, nullptr);
                if (!existing.isEmpty() && ai::TravelGenExistingRouteSufficient(existing.GetTotalDistance(), startNode->getDistance(endNode)))
                    continue;
            }

            uint32 linksBefore = (uint32)startNode->GetLinks()->size();
            if (LinkTravelNodesDetour(startNode, endNode))
                ++kept;
            ++donePairs;
            if (startNode->GetLinks()->size() > linksBefore)
                ++linkedPairs;

            if (logEvery && ++sinceLog >= logEvery)
            {
                sinceLog = 0;
                uint32 elapsedSec = (WorldTimer::getMSTime() - startMs) / 1000;
                uint32 leftPairs = totalPairs > donePairs ? totalPairs - donePairs : 0;
                uint32 etaMin = donePairs ? (uint32)((uint64)elapsedSec * leftPairs / donePairs / 60) : 0;
                sLog.outString("TortoiseBots: travel walk links %u/%u pairs, %u linked (%u min so far, about %u min left).",
                    donePairs, totalPairs, linkedPairs, elapsedSec / 60, etaMin);
            }
        }

        startNode->setLinked(true);
    }
}

void TravelNodeMap::generateWalkPathMap(uint32 mapId, BarGoLink* bar)
{
    for (auto& startNode : sTravelNodeMap.GetNodes(WorldPosition(mapId, 1, 1)))
    {
        if (bar)
        {
            m_nMapMtx.lock();
            bar->step();
            m_nMapMtx.unlock();
        }

        if (startNode->IsLinked())
            continue;

        for (auto& endNode : sTravelNodeMap.GetNodes(*startNode->getPosition(), 2000.0f))
        {
            if (endNode->IsTransport() && endNode->IsLinked())
                continue;

            if (startNode == endNode)
                continue;

            if (startNode->hasCompletePathTo(endNode))
                continue;

            if (startNode->GetMapId() != endNode->GetMapId())
                continue;

            startNode->buildPath(endNode, nullptr, false);
        }

        startNode->setLinked(true);
    }
}

void TravelNodeMap::generateWalkPaths()
{
    //Pathfinder
    std::vector<WorldPosition> ppath;

    std::map<uint32, bool> nodeMaps;

    uint32 nodes = 0;

    for (auto& startNode : sTravelNodeMap.GetNodes())
    {
        nodes++;
        nodeMaps[startNode->GetMapId()] = true;
    }

    BarGoLink bar(nodes);

    std::vector<std::future<void>> calculations;

    for (auto& map : nodeMaps)
    {
        uint32 mapId = map.first;
        calculations.push_back(std::async([this,mapId, &bar] { generateWalkPathMap(mapId, &bar); }));
    }

    for (uint32 i = 0; i < calculations.size(); i++)
    {
        calculations[i].wait();
    }

    sLog.outString(">> Generated paths for " SIZEFMTD " nodes.", sTravelNodeMap.GetNodes().size());
}

void TravelNodeMap::generateHelperNodes(uint32 mapId, BarGoLink* bar)
{
    std::vector<TravelNode*> startNodes = getNodes(WorldPosition(mapId, 1, 1));

    std::vector<std::pair<WorldPosition, std::string>> places_to_reach;

    //Find all places we might want to reach.
    for (auto& node : startNodes)
    {
        if (node->IsTransport())
            continue;

        if (node->GetAreaTriggerId())
            continue;

        if (node->GetRouteSize() > 1000)
            continue;

        places_to_reach.push_back(make_pair(GuidPosition(0, *node->getPosition()), node->GetName()));
    }

    if (places_to_reach.empty() || startNodes.empty())
        return;

    for (auto& pos : places_to_reach)
    {
        std::vector<TravelNode*> startNodes = getNodes(WorldPosition(mapId, 1, 1));
        //Find closest 5 nodes.
        std::partial_sort(startNodes.begin(), startNodes.begin() + std::min(int(startNodes.size()), 5), startNodes.end(), [pos](TravelNode* i, TravelNode* j) {return i->fDist(pos.first) < j->fDist(pos.first); });

        bool found = false;

        for (uint8 i = 0; i < std::min(int(startNodes.size()), 5); i++)
        {
            TravelNode* node = startNodes[i];

            if (node->IsTransport())
                continue;

            if (node->GetAreaTriggerId())
                continue;

            if (node->getPosition()->canPathTo(pos.first, nullptr))
                continue;

            TravelNode* otherNode = getNode(pos.first, nullptr, 1.0f);

            if (otherNode && node->hasLinkTo(otherNode))
                continue;

            for (auto& path : *node->GetPaths())
            {
                WorldPosition prevPoint;
                for (auto& ppoint : path.second.GetPath())
                {
                    if (prevPoint && ppoint.sqDistance2d(prevPoint) < 100.0f)
                        continue;

                    prevPoint = ppoint;

                    if (!ppoint.canPathTo(pos.first, nullptr))
                        continue;

                    std::string name = node->GetName() + " to " + pos.second;
                    sTravelNodeMap.addNode(ppoint, name, false, true);
                    found = true;

                    break;
                }

                if (found)
                    break;
            }

            if (found)
            {
                sTravelNodeMap.generateWalkPathMap(mapId, nullptr);
                break;
            }
        }

        if (!found) {
            std::string name = pos.second;
            sTravelNodeMap.addNode(pos.first, name, false, true);
        }

        m_nMapMtx.lock();
        bar->step();
        m_nMapMtx.unlock();
    }

    for (auto& node : startNodes)
    {
        if (!node->IsTransport())
            node->setLinked(false);
    }

    sTravelNodeMap.generateWalkPathMap(mapId, nullptr);
}

void TravelNodeMap::generateHelperNodes()
{
    //Pathfinder
    std::vector<WorldPosition> ppath;

    std::map<uint32, bool> nodeMaps;

    uint32 old = sTravelNodeMap.GetNodes().size();

    {
        BarGoLink bar(old);

        for (auto& startNode : sTravelNodeMap.GetNodes())
        {
            bar.step();
            nodeMaps[startNode->GetMapId()] = true;
        }
    }


    if (sTravelNodeMap.GetNodes().size() > old)
    {
        sLog.outString("-Calculating walkable paths for %d new nodes.", uint32(sTravelNodeMap.GetNodes().size() - old));
        generateWalkPaths();
    }

    uint32 places_to_reach = 0;

    for (auto& map : nodeMaps)
    {
        std::vector<TravelNode*> startNodes = getNodes(WorldPosition(map.first, 1, 1));
        //Find all places we might want to reach.
        for (auto& node : startNodes)
        {
            if (node->IsTransport())
                continue;

            if (node->GetAreaTriggerId())
                continue;

            if (node->GetRouteSize() > 1000)
                continue;

            places_to_reach++;
        }
    }

    sLog.outString("-Finding new nodes to reach %d nodes that can currently not be properly reached.", places_to_reach);

    BarGoLink bar(places_to_reach);

    std::vector<std::future<void>> calculations;

    for (auto& map : nodeMaps)
    {
        uint32 mapId = map.first;
        calculations.push_back(std::async([this, mapId, &bar] { generateHelperNodes(mapId, &bar); }));
    }

    for (uint32 i = 0; i < calculations.size(); i++)
    {
        calculations[i].wait();
    }

    sLog.outString(">> Generated " SIZEFMTD " helpdernodes.", sTravelNodeMap.GetNodes().size()-old);
}

void TravelNodeMap::generateTaxiPaths()
{
    for (uint32 i = 0; i < sTaxiPathStore.GetNumRows(); ++i)
    {
        TaxiPathEntry const* taxiPath = sTaxiPathStore.LookupEntry(i);

        if (!taxiPath)
            continue;

        TaxiNodesEntry const* startTaxiNode = sTaxiNodesStore.LookupEntry(taxiPath->from);

        if (!startTaxiNode)
            continue;

        TaxiNodesEntry const* endTaxiNode = sTaxiNodesStore.LookupEntry(taxiPath->to);

        if (!endTaxiNode)
            continue;

        if (taxiPath->ID >= sTaxiPathNodesByPath.size())
            continue;
        TaxiPathNodeList const& nodes = sTaxiPathNodesByPath[taxiPath->ID];

        if (nodes.empty())
            continue;

        WorldPosition startPos(startTaxiNode->map_id, startTaxiNode->x, startTaxiNode->y, startTaxiNode->z);
        WorldPosition endPos(endTaxiNode->map_id, endTaxiNode->x, endTaxiNode->y, endTaxiNode->z);
        if (!startPos.isValid() || !endPos.isValid())
            continue;

        TravelNode* startNode = sTravelNodeMap.GetNode(startPos, nullptr, 15.0f);
        if (!startNode)
            continue;
        TravelNode* endNode = sTravelNodeMap.GetNode(endPos, nullptr, 15.0f);
        if (!endNode)
            continue;
        if (!ai::TravelGenTaxiPathEligible(taxiPath->ID, sTaxiPathNodesByPath.size(), nodes.size(),
                startPos.GetMapId(), endPos.GetMapId(), startPos.IsOverworld(), endPos.IsOverworld(),
                startNode == endNode))
            continue;

        std::vector<WorldPosition> ppath;
        ppath.reserve(nodes.size() + 2);

        TaxiPathNodeEntry const* first = TaxiPathNodeListAccess::At(nodes, 0);
        if (!first)
            continue;

        WorldPosition firstLeg(first->mapid, first->x, first->y, first->z, 0.0);
        if (startNode->fDist(firstLeg) > 0.1f)
            ppath.push_back(*startNode->getPosition());

        for (size_t nodeIndex = 0; nodeIndex < nodes.size(); ++nodeIndex)
        {
            TaxiPathNodeEntry const* n = TaxiPathNodeListAccess::At(nodes, nodeIndex);
            if (!n)
                continue;
            WorldPosition leg(n->mapid, n->x, n->y, n->z, 0.0);
            if (!leg.isValid() || leg.GetMapId() != startPos.GetMapId())
                continue;
            ppath.push_back(leg);
        }

        if (ppath.empty())
            continue;

        if (endNode->fDist(ppath.back()) > 0.1f)
            ppath.push_back(*endNode->getPosition());

        float totalTime = GetTaxiRouteCost(startPos.GetPathLength(ppath));

        startNode = sTravelNodeMap.GetNode(startPos, nullptr, 15.0f);
        endNode = sTravelNodeMap.GetNode(endPos, nullptr, 15.0f);
        if (!startNode || !endNode || startNode == endNode)
            continue;
        TravelNodePath travelPath(0.1f, totalTime, (uint8)TravelNodePathType::flightPath, i, true);
        travelPath.setPath(ppath);

        startNode->setPathTo(endNode, travelPath);
    }
}

void TravelNodeMap::removeLowNodes()
{
    std::vector<TravelNode*> goodNodes;
    std::vector<TravelNode*> remNodes;
    for (auto& node : sTravelNodeMap.GetNodes())
    {
        if (!node->getPosition()->IsOverworld())
            continue;

        if (std::find(goodNodes.begin(), goodNodes.end(), node) != goodNodes.end())
            continue;

        if (std::find(remNodes.begin(), remNodes.end(), node) != remNodes.end())
            continue;

        std::vector<TravelNode*> nodes = node->GetNodeMap(true);

        if (nodes.size() < 5)
            ai::TravelGenAppendUniqueRemovals(remNodes, nodes);
        else
            goodNodes.insert(goodNodes.end(), nodes.begin(), nodes.end());
    }

    for (auto& node : remNodes)
        sTravelNodeMap.removeNode(node);

    sLog.outString("-Removed %d nodes had below 5 connections to other nodes.", (uint32)remNodes.size());
}

void TravelNodeMap::removeUselessPathMap(uint32 mapId)
{
    //Clean up node links
    for (auto& startNode : sTravelNodeMap.GetNodes(WorldPosition(mapId, 1, 1)))
    {
        for (auto& path : *startNode->GetPaths())
            if (path.second.getComplete() && startNode->hasLinkTo(path.first))
                MANGOS_ASSERT(true);
    }
    uint32 it = 0, rem = 0;
    while (true)
    {
        uint32 rem = 0;
        //Clean up node links
        for (auto& startNode : sTravelNodeMap.GetNodes(WorldPosition(mapId, 1, 1)))
        {
            if (startNode->cropUselessLinks())
                rem++;
        }

        for (auto& startNode : sTravelNodeMap.GetNodes(WorldPosition(mapId, 1, 1)))
        {
            startNode->clearRoutes();
        }

        if (!rem)
            break;

        hasToSave = true;

        it++;

        sLog.outDetail("MapId %d Iteration %d, removed %d", mapId, it, rem);
    }
}

void TravelNodeMap::removeUselessPaths()
{
    //Pathfinder
    std::vector<WorldPosition> ppath;

    std::map<uint32, bool> nodeMaps;

    for (auto& startNode : sTravelNodeMap.GetNodes())
    {
        nodeMaps[startNode->GetMapId()] = true;
    }

    std::vector<std::future<void>> calculations;

    BarGoLink bar(nodeMaps.size());
    for (auto& map : nodeMaps)
    {
        uint32 mapId = map.first;
        calculations.push_back(std::async([this, mapId] { removeUselessPathMap(mapId); }));
        bar.step();
    }

    BarGoLink bar2(calculations.size());
    for (uint32 i = 0; i < calculations.size(); i++)
    {
        calculations[i].wait();
        bar2.step();
    }
}

void TravelNodeMap::calculatePathCosts()
{
    BarGoLink bar(sTravelNodeMap.GetNodes().size());

    std::vector<std::future<void>> calculations;

    for (auto& startNode : sTravelNodeMap.GetNodes())
    {
        bar.step();

        for (auto& path : *startNode->GetLinks())
        {
            TravelNodePath* nodePath = path.second;

            if (path.second->getPathType() != TravelNodePathType::walk)
                continue;

            if (nodePath->GetCalculated())
                continue;

            calculations.push_back(std::async([nodePath] {nodePath->calculateCost(); }));
        }
    }

    BarGoLink bar2(calculations.size());
    for (uint32 i = 0; i < calculations.size(); i++)
    {
        bar2.step();
        calculations[i].wait();
    }

    sLog.outString(">> Calculated cost for " SIZEFMTD " paths.", calculations.size());

    if (calculations.size()) //Repeat until we have all paths calculated.
        calculatePathCosts();
}

void TravelNodeMap::calculatePathCostsSync()
{
    // Inline version of calculatePathCosts: no std::async fan-out (navmesh
    // tile loading is not thread-safe).
    uint32 calculated = 0;
    bool more = true;
    while (more)
    {
        more = false;
        for (auto& startNode : sTravelNodeMap.GetNodes())
        {
            for (auto& path : *startNode->GetLinks())
            {
                TravelNodePath* nodePath = path.second;
                if (nodePath->getPathType() != TravelNodePathType::walk)
                    continue;
                if (nodePath->GetCalculated())
                    continue;
                nodePath->calculateCost();
                ++calculated;
                more = true;
            }
        }
    }

    sLog.outString(">> Calculated cost for %u paths.", calculated);
}

void TravelNodeMap::generatePaths(bool helpers)
{
    (void)helpers;
    if (m_nodes.empty())
        return;

    std::map<uint32, bool> nodeMaps;
    for (auto& startNode : GetNodes())
        nodeMaps[startNode->GetMapId()] = true;

    uint32 totalPairs = 0;
    for (auto& entry : nodeMaps)
        for (auto& startNode : GetNodes(WorldPosition(entry.first, 1, 1)))
        {
            if (startNode->IsLinked())
                continue;
            uint32 kept = 0;
            for (auto& endNode : GetNodes(*startNode->getPosition(), ai::kTravelGenLinkRadius))
            {
                if (kept >= ai::kTravelGenMaxLinksPerNode)
                    break;
                if (startNode == endNode || startNode->GetMapId() != endNode->GetMapId())
                    continue;
                ++kept;
                ++totalPairs;
            }
        }

    uint32 logEvery = totalPairs / 25;
    if (logEvery < 1)
        logEvery = 1;

    uint32 donePairs = 0, linkedPairs = 0, sinceLog = 0;
    uint32 startMs = WorldTimer::getMSTime();
    sLog.outString("TortoiseBots: travel walk links started for %u nodes (%u candidate pairs).", (uint32)GetNodes().size(), totalPairs);

    std::vector<uint32> mapIds;
    for (auto& entry : nodeMaps)
        mapIds.push_back(entry.first);
    std::sort(mapIds.begin(), mapIds.end());

    // Single-threaded: navmesh tile loading is not thread-safe.
    for (uint32 mapId : mapIds)
        generateWalkPathMapSync(mapId, donePairs, linkedPairs, logEvery, sinceLog, totalPairs, startMs);

    sLog.outString("TortoiseBots: travel walk links done: %u nodes, %u pairs attempted, %u linked (%us).",
        (uint32)GetNodes().size(), donePairs, linkedPairs, (WorldTimer::getMSTime() - startMs) / 1000);

    // Taxi links run before removeLowNodes so flight-master nodes stay linked
    // when components are counted.
    sLog.outString("-Generating taxi paths");
    generateTaxiPaths();

    sLog.outString("-Removing useless nodes");
    removeLowNodes();
    sLog.outString("-Removing useless paths");
    for (uint32 mapId : mapIds)
        removeUselessPathMap(mapId);

    printMap();

    sLog.outString("-Calculating path costs");
    calculatePathCostsSync();

    hasToGen = false;
    hasToFullGen = false;
    hasToSave = true;
}

void TravelNodeMap::generateAll()
{
    if (m_nodes.empty())
    {
        if (!sPlayerbotAIConfig.generateTravelNodes)
        {
            sLog.outInfo("TortoiseBots: travel-node dataset is empty and AiPlayerbot.GenerateTravelNodes=0; using direct movement.");
            return;
        }

        sLog.outString("TortoiseBots: building the bot travel map. This happens once, on the first start only.");
        sLog.outString("TortoiseBots: it can take 10-40 minutes on slower PCs, with long quiet stretches. Do not stop the server;");
        sLog.outString("TortoiseBots: if you do, nothing is saved and the next start begins again. Later starts just load it.");
        sLog.outString("-Generating nodes");
        generateNodes();
        hasToFullGen = true;
        hasToGen = true;
        hasToSave = true;
    }
    else if (!sPlayerbotAIConfig.generateTravelNodes)
    {
        hasToGen = false;
        hasToFullGen = false;
    }

    if (hasToGen || hasToFullGen)
    {
        if (!sPlayerbotAIConfig.generateTravelNodes)
            sLog.outString("TortoiseBots: travel graph has unlinked nodes; generation is disabled, using direct movement.");
        else
            generatePaths(false);
    }

    sLog.outString("-Calculating mapoffset");
    calcMapOffset();

    sLog.outString("-Generating maptransfers");
    sTravelMgr.LoadMapTransfers();

    // The bundled graph can use flight IDs from a different DBC layout.
    // Refresh native IDs AND geometry before coverage/route queries, not
    // only when generating walking paths. This does not dirty the SQL cache
    // or reset bots; the small native flight pass runs once per startup.
    sLog.outString("-Generating taxi paths");
    generateTaxiPaths();

    AddUndercityLiftTopNodes(*this, hasToSave);
    // Read here, so that a later config reload changes neither. (A start with an empty travel graph and
    // no generation returns above: then they are read at their first use.)
    sLog.outString("LIFTDOORS UndercityLiftTops = %u, MesaLiftTops = %u.", uint32(ai::UndercityLiftTopsOn()), uint32(ai::MesaLiftTopsOn()));

    sLog.outString("-Calculating coverage"); // This prevents crashes when bots from multiple maps try to calculate this on the fly.
    for (auto& node : GetNodes())
        node->hasRouteTo(node);

    // Connectivity of the loaded graph, logged once at startup. In the run of 2026-12-14 09:02
    // only 102 of 5,893 node-route plans built a path; 55% of the node searches ended because
    // the start node's reachability set (filled just above) did not hold the goal. These lines
    // say whether the graph itself is in pieces: per map, how many nodes there are and how they
    // split by how many nodes each can reach, and which nodes reach far fewer than the best.
    {
        std::map<uint32, std::vector<TravelNode*>> byMap;
        uint32 linkTotal = 0;
        for (auto& node : GetNodes())
        {
            byMap[node->getMapId()].push_back(node);
            linkTotal += static_cast<uint32>(node->GetLinks()->size());
        }
        sLog.outString("TRAVELGRAPH nodes=%u links=%u maps=%u", (uint32)GetNodes().size(), linkTotal, (uint32)byMap.size());
        for (auto& mapNodes : byMap)
        {
            // reach size -> nodes with that reach (a group that can reach each other shares its size).
            std::map<uint32, uint32, std::greater<uint32>> byReach;
            uint32 noLinks = 0, best = 0;
            for (TravelNode* node : mapNodes.second)
            {
                uint32 const reach = node->getRouteSize();
                ++byReach[reach];
                best = std::max(best, reach);
                if (node->GetLinks()->empty())
                    ++noLinks;
            }
            std::ostringstream groups;
            uint32 shown = 0;
            for (auto& group : byReach)
            {
                if (shown++ < 8)
                    groups << " " << group.second << "x" << group.first;
            }
            if (shown > 8)
                groups << " ... (" << shown << " sizes)";
            // Nodes by how much of the map's best reach they have: the graph is one piece when
            // nearly all are in the first band.
            uint32 bands[4] = { 0, 0, 0, 0 };
            for (auto& group : byReach)
                bands[group.first * 10 >= best * 9 ? 0 : group.first * 2 >= best ? 1 : group.first >= 10 ? 2 : 3] += group.second;
            sLog.outString("TRAVELGRAPH map=%u nodes=%u noLinks=%u reach (nodes x reachable):%s", mapNodes.first,
                (uint32)mapNodes.second.size(), noLinks, groups.str().c_str());
            sLog.outString("TRAVELGRAPH map=%u best=%u nodes reaching 90%%+ of best=%u, 50-90%%=%u, under 50%% but 10+ nodes=%u, under 10 nodes=%u",
                mapNodes.first, best, bands[0], bands[1], bands[2], bands[3]);
            if (mapNodes.second.size() < 20)
                continue;
            uint32 listed = 0;
            for (TravelNode* node : mapNodes.second)
            {
                uint32 const reach = node->getRouteSize();
                if (reach * 2 >= best)
                    continue;
                if (listed++ == 40)
                {
                    sLog.outString("TRAVELGRAPH map=%u cut off: more than 40, list stopped", mapNodes.first);
                    break;
                }
                sLog.outString("TRAVELGRAPH map=%u cut off: reach=%u links=%u (%.0f %.0f %.0f) %s / %s", mapNodes.first, reach,
                    (uint32)node->GetLinks()->size(), node->getPosition()->getX(), node->getPosition()->getY(), node->getPosition()->getZ(),
                    node->getName().c_str(), node->getPosition()->GetAreaName(true, true).c_str());
            }
        }
    }

    // 1 = log which walk links would join the pieces of the graph (dry run); 2 = also make and
    // save them (see LogTravelBridgeDryRun). After a save the reach of every node is worked out
    // again, since it was filled in above for the graph without the new links.
    if (!sPlayerbotAIConfig.travelRoadCandidateFile.empty())
        LogTravelRoadCandidates(GetNodes(), sPlayerbotAIConfig.travelRoadCandidateFile);

    // 3 = make and save the shortcuts (the bridge pass then runs as a dry run after them).
    // 4 = make the pairs of the proved links file that pass, in memory for this run only.
    // 5 = generate the navmesh graph of AiPlayerbot.TravelNavGraphArea and save its new nodes and
    //     links (new rows only, undo list in LogsDir); no shortcut or bridge pass.
    if (sPlayerbotAIConfig.travelGraphBridge == 5)
    {
        if (GenerateNavGraphInMemory(*this, hasToSave, &storeIds))
        {
            for (auto& node : GetNodes())
                node->clearRoutes();
            for (auto& node : GetNodes())
                node->hasRouteTo(node);
        }
    }
    if (sPlayerbotAIConfig.travelGraphBridge == 1 || sPlayerbotAIConfig.travelGraphBridge == 3 || sPlayerbotAIConfig.travelGraphBridge == 4)
    {
        // Before the bridges, so it sees the graph as stored.
        uint32 made = LogTravelShortcutDryRun(GetNodes(), sPlayerbotAIConfig.travelGraphBridge == 3, storeIds, hasToSave,
            sPlayerbotAIConfig.travelGraphBridge == 4);
        if (sPlayerbotAIConfig.travelGraphBridge == 4)
            made += GenerateNavGraphInMemory(*this, hasToSave);
        if (made)
        {
            for (auto& node : GetNodes())
                node->clearRoutes();
            for (auto& node : GetNodes())
                node->hasRouteTo(node);
        }
    }

    if (sPlayerbotAIConfig.travelGraphBridge >= 1 && sPlayerbotAIConfig.travelGraphBridge <= 3)
    {
        if (LogTravelBridgeDryRun(GetNodes(), sPlayerbotAIConfig.travelGraphBridge == 2, storeIds, hasToSave))
        {
            for (auto& node : GetNodes())
                node->clearRoutes();
            for (auto& node : GetNodes())
                node->hasRouteTo(node);
        }
    }
}

void TravelNodeMap::printMap()
{
    if (!sPlayerbotAIConfig.hasLog("travelNodes.csv") && !sPlayerbotAIConfig.hasLog("travelPaths.csv"))
        return;

    printf("\r [Qgis] \r\x3D");
    fflush(stdout);

    sPlayerbotAIConfig.openLog("travelNodes.csv", "w");
    sPlayerbotAIConfig.openLog("travelPaths.csv", "w");

    std::vector<TravelNode*> anodes = getNodes();

    uint32 nr = 0;

    for (auto& node : anodes)
    {
        node->print(hasToSave);
    }
}

void TravelNodeMap::printNodeStore()
{
    std::string nodeStore = "TravelNodeStore.h";

    if (!sPlayerbotAIConfig.hasLog(nodeStore))
        return;

    printf("\r [Map] \r\x3D");
    fflush(stdout);

    sPlayerbotAIConfig.openLog(nodeStore, "w");

    std::unordered_map<TravelNode*, uint32> saveNodes;

    std::vector<TravelNode*> anodes = getNodes();

    sPlayerbotAIConfig.log(nodeStore, "#pragma once");
    sPlayerbotAIConfig.log(nodeStore, "#include \"TravelMgr.h\"");
    sPlayerbotAIConfig.log(nodeStore, "namespace ai");
    sPlayerbotAIConfig.log(nodeStore, "    {");
    sPlayerbotAIConfig.log(nodeStore, "    class TravelNodeStore");
    sPlayerbotAIConfig.log(nodeStore, "    {");
    sPlayerbotAIConfig.log(nodeStore, "    public:");
    sPlayerbotAIConfig.log(nodeStore, "    static void loadNodes()");
    sPlayerbotAIConfig.log(nodeStore, "    {");
    sPlayerbotAIConfig.logf(nodeStore, "        TravelNode** nodes = new TravelNode*[%d];", (int)anodes.size());

    for (uint32 i = 0; i < anodes.size(); i++)
    {
        TravelNode* node = anodes[i];

        std::ostringstream out;

        std::string name = node->GetName();
        name.erase(remove(name.begin(), name.end(), '\"'), name.end());

        //        struct addNode {uint32 node; WorldPosition point; std::string name; bool isPortal; bool isTransport; uint32 transportId; };
        out << std::fixed << std::setprecision(2) << "        addNodes.push_back(addNode{" << i << ",";
        out << "WorldPosition(" << node->GetMapId() << ", " << node->getX() << "f, " << node->getY() << "f, " << node->getZ() << "f, " << node->getO() << "f),";
        out << "\"" << name << "\"";
        if (node->IsTransport())
            out << "," << (node->IsTransport() ? "true" : "false") << "," << node->GetTransportId();
        out << "});";

        /*
                out << std::fixed << std::setprecision(2) << "        nodes[" << i << "] = sTravelNodeMap.addNode(&WorldPosition(" << node->GetMapId() << "," << node->getX() << "f," << node->getY() << "f," << node->getZ() << "f,"<< node->getO() <<"f), \""
                    << name << "\", " << (node->IsImportant() ? "true" : "false") << ", true";
                if (node->IsTransport())
                    out << "," << (node->IsTransport() ? "true" : "false") << "," << node->GetTransportId();

                out << ");";
                */
        sPlayerbotAIConfig.log(nodeStore, out.str().c_str());

        saveNodes.insert(std::make_pair(node, i));
    }

    for (uint32 i = 0; i < anodes.size(); i++)
    {
        TravelNode* node = anodes[i];

        for (auto& Link : *node->GetLinks())
        {
            std::ostringstream out;

            //        struct linkNode { uint32 node1; uint32 node2; float distance; float extraCost; bool isPortal; bool isTransport; uint32 maxLevelMob; uint32 maxLevelAlliance; uint32 maxLevelHorde; float swimDistance; };

            out << std::fixed << std::setprecision(2) << "        linkNodes3.push_back(linkNode3{" << i << "," << saveNodes.find(Link.first)->second << ",";
            out << Link.second->print() << "});";

            //out << std::fixed << std::setprecision(1) << "        nodes[" << i << "]->setPathTo(nodes[" << saveNodes.find(Link.first)->second << "],TravelNodePath(";
            //out << Link.second->print() << "), true);";
            sPlayerbotAIConfig.log(nodeStore, out.str().c_str());
        }
    }

    sPlayerbotAIConfig.log(nodeStore, "	}");
    sPlayerbotAIConfig.log(nodeStore, "};");
    sPlayerbotAIConfig.log(nodeStore, "}");

    printf("\r [Done] \r\x3D");
    fflush(stdout);
}

void TravelNodeMap::saveNodeStore(bool force)
{
    if (!hasToSave && !force)
        return;
    if (sTravelInMemoryLinksMade)
    {
        sLog.outError("TRAVELSHORTCUT node store NOT saved: this run has links made in memory only (TravelGraphBridge = 4 or UndercityLiftTops = 1). Restart with 0 first.");
        return;
    }
    if (sTravelLinksFloored)
    {
        sLog.outError("Travel node store NOT saved: %u walk links were priced at the straight line between their nodes in memory at load (TravelLinkCostPolicy.h); saving would write those costs to the DB. Set AiPlayerbot.TravelLinkFloor = 0 and restart to save.", sTravelLinksFloored);
        return;
    }

    hasToSave = false;

    std::unordered_map<TravelNode*, uint32> saveNodes;
    std::vector<TravelNode*> anodes = sTravelNodeMap.GetNodes();

    std::sort(anodes.begin(), anodes.end(), [](TravelNode* i, TravelNode* j) {return i->GetName() + std::to_string(i->GetMapId()) + std::to_string(i->getX()) < j->GetName() + std::to_string(j->GetMapId()) + std::to_string(j->getX()); });

    WorldDatabase.BeginTransaction();

    T4_GUARD("db TravelNode.cpp:7307");
    WorldDatabase.PExecute("DELETE FROM ai_playerbot_travelnode");
    T4_GUARD("db TravelNode.cpp:7308");
    WorldDatabase.PExecute("DELETE FROM ai_playerbot_travelnode_link");
    T4_GUARD("db TravelNode.cpp:7309");
    WorldDatabase.PExecute("DELETE FROM ai_playerbot_travelnode_path");

    BarGoLink bar(anodes.size());
    for (uint32 i = 0; i < anodes.size(); i++)
    {
        TravelNode* node = anodes[i];

        std::string name = node->GetName();
        name.erase(remove(name.begin(), name.end(), '\''), name.end());

        T4_GUARD("db TravelNode.cpp:7319");
        WorldDatabase.PExecute("INSERT INTO `ai_playerbot_travelnode` (`id`, `name`, `map_id`, `x`, `y`, `z`, `linked`) VALUES ('%u', '%s', '%d', '%f', '%f', '%f', '%d')"
            , i, name.c_str(), node->GetMapId(), node->getX(), node->getY(), node->getZ(), (node->IsLinked() ? 1 : 0));

        saveNodes.insert(std::make_pair(node, i));

        bar.step();
    }

    sLog.outString(">> Saved " SIZEFMTD " travelNodes.", anodes.size());

    {
        uint32 paths = 0, points = 0;
        BarGoLink bar(anodes.size());

        for (uint32 i = 0; i < anodes.size(); i++)
        {
            TravelNode* node = anodes[i];

            std::vector<std::pair<TravelNode*, TravelNodePath*>> links;

            for (auto& link : *node->GetLinks())
                links.push_back(std::make_pair(link.first, link.second));

            std::sort(links.begin(), links.end(), [](std::pair<TravelNode*, TravelNodePath*> i, std::pair<TravelNode*, TravelNodePath*> j) {return i.first->GetName() + std::to_string(i.first->GetMapId()) + std::to_string(i.first->getX()) < j.first->GetName() + std::to_string(j.first->GetMapId()) + std::to_string(j.first->getX()); });

            for (auto& link : links)
            {
                TravelNodePath* path = link.second;
                auto targetIt = saveNodes.find(link.first);
                if (targetIt == saveNodes.end())
                    continue;

                T4_GUARD("db TravelNode.cpp:7351");
                WorldDatabase.PExecute("INSERT INTO `ai_playerbot_travelnode_link` (`node_id`, `to_node_id`,`type`,`object`,`distance`,`swim_distance`, `extra_cost`,`calculated`, `max_creature_0`,`max_creature_1`,`max_creature_2`) VALUES ('%d','%d', '%d', '%llu', '%f', '%f', '%f', '%d', '%d', '%d', '%d')"
                    , i
                    , targetIt->second
                    , uint8(path->getPathType())
                    , static_cast<unsigned long long>(path->getPathObject())
                    , path->getDistance()
                    , path->GetSwimDistance()
                    , path->GetExtraCost()
                    , (path->GetCalculated() ? 1 : 0)
                    , path->GetMaxLevelCreature()[0]
                    , path->GetMaxLevelCreature()[1]
                    , path->GetMaxLevelCreature()[2]);

                paths++;

                std::vector<WorldPosition> ppath = path->GetPath();

                for (uint32 j = 0; j < ppath.size(); j++)
                {
                    WorldPosition point = ppath[j];
                    T4_GUARD("db TravelNode.cpp:7371");
                    WorldDatabase.PExecute("INSERT INTO `ai_playerbot_travelnode_path` (`node_id`, `to_node_id`, `nr`, `map_id`, `x`, `y`, `z`) VALUES ('%d', '%d', '%d','%d', '%f', '%f', '%f')"
                        , i
                        , targetIt->second
                        , j
                        , point.GetMapId()
                        , point.getX()
                        , point.getY()
                        , point.getZ());

                    points++;
                }
            }

            bar.step();
        }

        WorldDatabase.CommitTransaction();

        sLog.outString(">> Saved %d travelNode Paths, %d points.", paths,points);
    }
}

void TravelNodeMap::loadNodeStore()
{
    std::string query = "SELECT id, name, map_id, x, y, z, linked FROM ai_playerbot_travelnode";

    std::unordered_map<uint32, TravelNode*> saveNodes;

    {
        T4_GUARD("db TravelNode.cpp:7400");
        auto result = WorldDatabase.PQuery("%s", query.c_str());

        if (result)
        {
            BarGoLink bar(result->GetRowCount());
            do
            {
                Field* fields = result->Fetch();
                bar.step();

                TravelNode* node = addNode(WorldPosition(fields[2].GetUInt32(), fields[3].GetFloat(), fields[4].GetFloat(), fields[5].GetFloat()), fields[1].GetCppString(), true);

                if (fields[6].GetBool())
                    node->setLinked(true);
                else
                    hasToGen = true;

                saveNodes.insert(std::make_pair(fields[0].GetUInt32(), node));
                storeIds.emplace(node, fields[0].GetUInt32());

            } while (result->NextRow());

            sLog.outString(">> Loaded " SIZEFMTD " travelNodes.", saveNodes.size());
        }
        else
        {
            // Empty store: generateAll() seeds node locations and runs the
            // full sync pass below (or skips both when generation is
            // disabled). No early return: link/path loads below must still
            // run so a node-only dataset resumes cleanly.
            hasToFullGen = true;
            sLog.outInfo("TortoiseBots: travel-node dataset is empty; node seeding starts at startup, walk links follow synchronously");
        }
    }

    {
        //                     0        1          2    3      4         5              6          7          8               9             10
        std::string query = "SELECT node_id, to_node_id,type,object,distance,swim_distance, extra_cost,calculated, max_creature_0,max_creature_1,max_creature_2 FROM ai_playerbot_travelnode_link";

        T4_GUARD("db TravelNode.cpp:7439");
        auto result = WorldDatabase.PQuery("%s", query.c_str());

        uint32 flooredLinks = 0;
        // AiPlayerbot.TravelLinkFloor (default 1; 0 = off, the stored costs as they are and the store can save
        // again). Read here like TravelNavGraphArea, not as a PlayerbotAIConfig member.
        bool linkFloor = true;
        {
            std::string value;
            for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries("TravelLinkFloor"))
                if (entry.first == "AiPlayerbot.TravelLinkFloor")
                    value = entry.second;
            if (value.empty())
                value = sConfig.GetStringDefault("AiPlayerbot.TravelLinkFloor", "1");
            linkFloor = !value.empty() && std::atoi(value.c_str()) != 0;
        }
        if (result)
        {
            BarGoLink bar(result->GetRowCount());
            do
            {
                Field* fields = result->Fetch();
                bar.step();

                auto startIt = saveNodes.find(fields[0].GetUInt32());
                auto endIt = saveNodes.find(fields[1].GetUInt32());
                if (startIt == saveNodes.end() || endIt == saveNodes.end())
                    continue;

                TravelNode* startNode = startIt->second;
                TravelNode* endNode = endIt->second;

                // A walk link stored cheaper than the straight line between its nodes (TravelLinkCostPolicy.h).
                float linkDistance = fields[4].GetFloat();
                {
                    WorldPosition const* from = startNode->getPosition();
                    WorldPosition const* to = endNode->getPosition();
                    bool const sameMap = from->getMapId() == to->getMapId();
                    float const floored = !linkFloor ? linkDistance : ai::TravelLinkFloorDistance(fields[2].GetUInt8() == (uint8)TravelNodePathType::walk, sameMap,
                        linkDistance, sameMap ? from->distance(*to) : 0.0f);
                    if (floored != linkDistance)
                    {
                        linkDistance = floored;
                        ++flooredLinks;
                    }
                }
                startNode->setPathTo(endNode, TravelNodePath(linkDistance, fields[6].GetFloat(), fields[2].GetUInt8(), fields[3].GetUInt64(), fields[7].GetBool(), { fields[8].GetUInt8(),fields[9].GetUInt8(),fields[10].GetUInt8() }, fields[5].GetFloat()), true);

                if (!fields[7].GetBool())
                    hasToGen = true;

            } while (result->NextRow());

            sLog.outString(">> Loaded " SIZEFMTD " travelNode paths.", result->GetRowCount());
            if (linkFloor)
                sLog.outString(">> %u walk links stored cheaper than the straight line between their nodes, priced at that line (in memory only).", flooredLinks);
            else
                sLog.outString(">> Walk links at their stored costs (AiPlayerbot.TravelLinkFloor = 0).");
            sTravelLinksFloored = flooredLinks;
        }
        else
        {
            sLog.outString();
            sLog.outErrorDb(">> Error loading travelNode links.");
        }
    }

    {
        //                     0        1           2   3      4   5  6
        std::string query = "SELECT node_id, to_node_id, nr, map_id, x, y, z FROM ai_playerbot_travelnode_path order by node_id, to_node_id, nr";

        T4_GUARD("db TravelNode.cpp:7509");
        auto result = WorldDatabase.PQuery("%s", query.c_str());

        if (result)
        {
            BarGoLink bar(result->GetRowCount());
            do
            {
                Field* fields = result->Fetch();
                bar.step();

                auto startIt = saveNodes.find(fields[0].GetUInt32());
                auto endIt = saveNodes.find(fields[1].GetUInt32());
                if (startIt == saveNodes.end() || endIt == saveNodes.end())
                    continue;

                TravelNode* startNode = startIt->second;
                TravelNode* endNode = endIt->second;

                if (!startNode->hasPathTo(endNode))
                    continue;

                TravelNodePath* path = startNode->GetPathTo(endNode);

                std::vector<WorldPosition> ppath = path->GetPath();
                ppath.push_back(WorldPosition(fields[3].GetUInt32(), fields[4].GetFloat(), fields[5].GetFloat(), fields[6].GetFloat()));

                path->setPath(ppath);

                if (path->GetCalculated())
                    path->setComplete(true);

            } while (result->NextRow());

            sLog.outString(">> Loaded " SIZEFMTD " travelNode paths points.", result->GetRowCount());
        }
        else
        {
            sLog.outString();
            sLog.outErrorDb(">> Error loading travelNode paths.");
        }

        //Hotfix inverses transport paths. No longer needed if using db data after (todo date when refreshing next nodes)

        for (auto& node : getNodes())
        {
            for (auto& [endNode, path] : *node->GetPaths())
            {
                if (path.getPathType() != TravelNodePathType::transport)
                    continue;

                if (path.GetPath().empty())
                    continue;

                if (path.GetPath().front() == *node->getPosition() || path.GetPath().back() == *endNode->getPosition())
                    continue;

                if (path.GetPath().front() != *endNode->getPosition() || path.GetPath().back() != *node->getPosition())
                    continue;

                std::vector<WorldPosition> newPath = path.GetPath();
                std::reverse(newPath.begin(), newPath.end());
                path.setPath(newPath);
            }
        }

        //Hotfix taxipaths not starting at nodes. No longer needed if using db data after (todo date when refreshing next nodes)
        for (auto& node : getNodes())
        {
            for (auto& [endNode, path] : *node->GetPaths())
            {
                if (path.getPathType() != TravelNodePathType::flightPath)
                    continue;

                if (path.GetPath().empty())
                    continue;

                if (path.GetPath().front() == *node->getPosition() || path.GetPath().back() == *endNode->getPosition())
                    continue;

                std::vector<WorldPosition> oldPath = path.GetPath();
                std::vector<WorldPosition> newPath;

                newPath.push_back(*node->getPosition());

                newPath.insert(newPath.end(), oldPath.begin(), oldPath.end());

                newPath.push_back(*endNode->getPosition());

                path.setPath(newPath);
            }
        }

        // Walk links that were never measured. The world DB holds 507 walk links whose distance is
        // the constructor's 0.1 although their nodes are 50 to 399 yd apart (2026-12-15; 263 on map
        // 0). Walk cost is time from distance, so the planner took them as free: Dragonmaw Retreat
        // to Grim Batol went over a 381 yd hillside through an unusable raid-entrance node, and the
        // Gnomeregan flight master hopped to the cut-off entrance island. Give each its length along
        // its stored path (ends included), and never less than the straight line, so it costs what
        // walking it costs. Only the loaded graph changes; nothing is written.
        uint32 measured = 0;
        for (auto& node : getNodes())
        {
            for (auto& [endNode, path] : *node->GetPaths())
            {
                if (path.getPathType() != TravelNodePathType::walk || path.getDistance() >= 1.0f)
                    continue;
                if (node->GetMapId() != endNode->GetMapId())
                    continue;
                float const straight = node->getPosition()->distance(*endNode->getPosition());
                if (straight < 5.0f)
                    continue;

                float along = 0.0f;
                WorldPosition last = *node->getPosition();
                for (auto& point : path.GetPath())
                {
                    if (point.GetMapId() == last.GetMapId())
                        along += point.distance(last);
                    last = point;
                }
                if (last.GetMapId() == endNode->GetMapId())
                    along += last.distance(*endNode->getPosition());

                path.setDistance(std::max(along, straight));
                ++measured;
            }
        }
        sLog.outString(">> Measured %u walk links stored with no length (distance under 1 yd, nodes 5 yd or more apart).", measured);
    }
}

void TravelNodeMap::calcMapOffset()
{
    mapOffsets.push_back(std::make_pair(0, WorldPosition(0, 0, 0, 0, 0)));
    mapOffsets.push_back(std::make_pair(1, WorldPosition(1, -3680.0, 13670.0, 0, 0)));

    std::vector<uint32> mapIds;

    for (auto& node : m_nodes)
    {
        if (!node->getPosition()->IsOverworld())
            if (std::find(mapIds.begin(), mapIds.end(), node->GetMapId()) == mapIds.end())
                mapIds.push_back(node->GetMapId());
    }

    std::sort(mapIds.begin(), mapIds.end());

    std::vector<WorldPosition> min, max;

    for (auto& mapId : mapIds)
    {
        bool doPush = true;
        for (auto& node : m_nodes)
        {
            if (node->GetMapId() != mapId)
                continue;

            if (doPush)
            {
                min.push_back(*node->getPosition());
                max.push_back(*node->getPosition());
                doPush = false;
            }
            else
            {
                min.back().setX(std::min(min.back().getX(), node->getX()));
                min.back().setY(std::min(min.back().getY(), node->getY()));
                max.back().setX(std::max(max.back().getX(), node->getX()));
                max.back().setY(std::max(max.back().getY(), node->getY()));
            }
        }
    }

    WorldPosition curPos = WorldPosition(0, -13000, -13000, 0, 0);
    WorldPosition endPos = WorldPosition(0, 3000, -13000, 0, 0);

    uint32 i = 0;
    float maxY = 0;
    //+X -> -Y
    for (auto& mapId : mapIds)
    {
        mapOffsets.push_back(std::make_pair(mapId, WorldPosition(mapId, curPos.getX() - min[i].getX(), curPos.getY() - max[i].getY(), 0, 0)));

        maxY = std::max(maxY, (max[i].getY() - min[i].getY() + 500));
        curPos.setX(curPos.getX() + (max[i].getX() - min[i].getX() + 500));

        if (curPos.getX() > endPos.getX())
        {
            curPos.setY(curPos.getY() - maxY);
            curPos.setX(-13000);
        }
    }
}

#define PRINT_PATH(link, path)                                                                                                                                                                                                  \
    if (sPlayerbotAIConfig.hasLog("deadzone.csv"))                                                                                                                                                                              \
    {                                                                                                                                                                                                                           \
        std::ostringstream out;                                                                                                                                                                                                 \
        out << sPlayerbotAIConfig.GetTimestampStr() << "+00," << bot->GetName() << "," << type << "," << uid << "," << reason << "," << prevReason << "," << status << "," << startPos.print() << "," << endPos.print() << ","; \
        WorldPosition().printWKT(link, out, 1);                                                                                                                                                                                 \
        WorldPosition().printWKT(path, out, 1);                                                                                                                                                                                 \
        out << "type=0 points=" << route.size() << " reach=" << std::fixed << std::setprecision(1) << targetDist << " target=" << targetDist << " remain=" << endPos.distance(path.back()) << "," << path.back();               \
        sPlayerbotAIConfig.log("deadzone.csv", out.str().c_str());                                                                                                                                                              \
    }

TravelNodeMap::PathFindResult TravelNodeMap::testPathToLoop(const WorldPosition& startPos, const WorldPosition& endPos, const Unit* bot, uint64 uid, std::vector<WorldPosition> route, std::string type) const
{
    PathFindResult result = {PATHFIND_BLANK, {}};
    std::vector<WorldPosition> link = {startPos, endPos};

    if (!bot)
        return result;

    std::string reason = "none", prevReason = "none";

    Player* player = (Player*)bot;
    if (PlayerbotAIStorage::Instance().GetAI(player))
    {
        if (!PlayerbotAIStorage::Instance().GetAI(player)->GetLastEvent().GetSource().empty())
            reason = PlayerbotAIStorage::Instance().GetAI(player)->GetLastEvent().GetSource();

        AiObjectContext* context = PlayerbotAIStorage::Instance().GetAI(player)->GetAiObjectContext();
        if (context)
        {
            LastMovement& lastMove = context->GetValue<LastMovement&>("last movement")->Get();
            if (!(!lastMove.moveEvent) && !lastMove.moveEvent.GetSource().empty())
            {
                prevReason = lastMove.moveEvent.GetSource();
            }
        }
    }



    if (uid == 0)
        uid = urand(0, UINT32_MAX) * urand(0, UINT32_MAX);

    float targetDist = startPos.distance(endPos);
    std::string status = "ok";

    if (!route.empty())
    {
        if (type == "route")
            status = "route";

        PRINT_PATH(link, route)

        result.type = PATHFIND_NORMAL;
        result.path = route;

        return result;
    }

    std::vector<WorldPosition> fullPath = startPos.GetPathTo(endPos, bot);

    if (endPos.isPathTo(fullPath, 1.0f))
    {
        result.type = PATHFIND_NORMAL;
        result.path = fullPath;
        status = "ok";

        PRINT_PATH(link, fullPath)

        return result;
    }

    std::unique_ptr<PathFinder> strictFinder = std::make_unique<PathFinder>(bot);
    WorldPosition::ExcludeSteepSlopes(*strictFinder);
    std::unique_ptr<PathFinder> pathfinder = std::make_unique<PathFinder>(bot);
    PointsArray points;
    PathType pathType;
    WorldPosition currentPos = startPos;
    fullPath = {currentPos};

    for (uint8 i = 0; i < 40; i++)
    {
        strictFinder->calculate(currentPos.GetVector3(), endPos.GetVector3(), false);
        pathType = strictFinder->getPathType();
        points = strictFinder->getPath();
        // The flag over-marks stairs a player walks: when strict does not
        // reach, the permissive answer is graded and a climb a player could
        // take replaces the strict leg.
        if (WorldPosition::FellBackToPermissive(pathType))
        {
            pathfinder->calculate(currentPos.GetVector3(), endPos.GetVector3(), false);
            if (WorldPosition::PermissivePathWalkable(pathfinder->getPath()))
            {
                pathType = pathfinder->getPathType();
                points = pathfinder->getPath();
            }
        }

        std::vector<WorldPosition> subPath = currentPos.fromPointsArray(points);

        if (!(pathType & PathType::PATHFIND_INCOMPLETE) && !(pathType & PathType::PATHFIND_NORMAL))
            break;

        if (subPath.empty() || currentPos.distance(subPath.back()) < sPlayerbotAIConfig.targetPosRecalcDistance)
            break;

        fullPath.insert(fullPath.end(), std::next(subPath.begin(), 1), subPath.end());

        currentPos = subPath.back();

        if (endPos.isPathTo(subPath))
            break;
    }

    result.type = pathType;
    result.path = fullPath;

    if (fullPath.size() < 2) //No path at all.
    {
        status = "no path";
        PRINT_PATH(link, fullPath)
        return result;
    }

    if (fullPath.size() == 2 && fullPath.front().distance(fullPath.back()) > 5.0f)
    {
        status = "no path jump";
        PRINT_PATH(link, fullPath)
        return result;
    }

    if (endPos.isPathTo(fullPath)) //We reached the end correctly but only after it failed before?
    {
        status = "ok on debug";
        PRINT_PATH(link, fullPath)
        return result;
    }

    float distRemaining = fullPath.back().distance(endPos);
    float distRatio = distRemaining / targetDist;

    if (distRatio > 0.9f)
        status = "stuck at start";
    else if (distRemaining < 5.0f)     // tune this — close in absolute terms
        status = "near miss 5y";
    else if (distRemaining < 10.0f) // tune this — close in absolute terms
        status = "near miss 10y";
    if (distRatio <= 0.1f)
        status = "near miss 10%";
    if (distRatio <= 0.2f)
        status = "near miss 20%";
    else
        status = "partial";

    PRINT_PATH(link, fullPath)

    return result;
}

WorldPosition TravelNodeMap::getMapOffset(uint32 mapId)
{
    for (auto& offset : mapOffsets)
    {
        if (offset.first == mapId)
            return offset.second;
    }

    return WorldPosition(mapId, 0, 0, 0, 0);
}
