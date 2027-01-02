#include "BotHostAdapter.h"

#include "../behavior/PlayerConvenience.h"
#include "../runtime/BotSlices.h"
#include "../runtime/BotActivityLease.h"
#include "../runtime/BotManager.h"
#include "../runtime/BotOverrides.h"
#include "../runtime/HireLifecycle.h"
#include "../runtime/ClaimLifecycle.h"
#include "../runtime/GuildOrderAccess.h"
#include "../runtime/GuildOrderStore.h"
#include "../runtime/HireProvisionService.h"
#include "../runtime/BotOrderService.h"
#include "../runtime/HireGearCache.h"
#include "../runtime/RandomBotService.h"
#include "../runtime/AhBotService.h"
#include "../runtime/AhMarketService.h"
#include "../runtime/BattlegroundQueueService.h"
#include "../runtime/BotLfgService.h"
#include "../runtime/ObservabilityEmitter.h"
#include "../runtime/DashboardLauncher.h"
#include "../runtime/CombatMonitorService.h"
#include "../runtime/PassingBuffsService.h"
#include "../runtime/RunTrace.h"
#include "../runtime/WhyTrace.h"
#include "../runtime/DecisionCapture.h"
#include "../runtime/HostPerf.h"
#include "../ai/playerbot/policy/travel/TurnDeadlinePolicy.h"
#include "../ai/playerbot/policy/travel/EliteStepAwayPolicy.h"
#include "../ai/playerbot/policy/travel/FlightPlanGoalPolicy.h"
#include "../ai/playerbot/policy/travel/RoadNetworkPolicy.h"
#include "../ai/playerbot/TravelNode.h"
#include "../ai/playerbot/TravelRoads.h"
#include "../ai/playerbot/policy/travel/OldFightAnswerPolicy.h"
#include "../ai/playerbot/policy/travel/LandWalkFloorPolicy.h"
#include "../ai/playerbot/policy/travel/BlindWalkPolicy.h"
#include "../ai/playerbot/policy/travel/TripClockPolicy.h"
#include "../ai/playerbot/policy/gear/TrainerListPolicy.h"
#include "../ai/playerbot/policy/travel/GapCutPolicy.h"
#include "../ai/playerbot/policy/travel/RouteJoinPolicy.h"
#include "../ai/playerbot/policy/travel/SeaFloorLiftPolicy.h"
#include "../ai/playerbot/policy/travel/KeepPartPolicy.h"
#include "../ai/playerbot/policy/travel/LongSearchPolicy.h"
#include "../ai/playerbot/policy/travel/PathFloorLookPolicy.h"
#include "../runtime/policy/movement/MoveFreezePolicy.h"
#include "../runtime/CasterMoveStuckLog.h"
#include "../ai/playerbot/policy/combat/CasterMoveStuckPolicy.h"
#include "../ai/playerbot/policy/combat/CasterStopPolicy.h"
#include "../ai/playerbot/policy/combat/CutCastWaitPolicy.h"
#include "../ai/playerbot/policy/travel/TravelStandPolicy.h"
#include "../ai/playerbot/policy/travel/TravelTriggerPolicy.h"
#include "../ai/playerbot/policy/travel/MoveLegPolicy.h"
#include "../ai/playerbot/policy/rpg/CheapLookupsPolicy.h"
#include "../ai/playerbot/policy/engine/ActionPickPolicy.h"
#include "../ai/playerbot/policy/rpg/HoldObjectPolicy.h"
#include "../ai/playerbot/policy/travel/RouteReachPolicy.h"
#include "../ai/playerbot/policy/travel/RouteCheckKeys.h"
#include "../ai/playerbot/policy/travel/LowLevelMountKeys.h"
#include "../runtime/AsyncMovePlanPolicy.h"
#include "../runtime/LockWaitStats.h"
#include "../runtime/SafeSpotStats.h"
#include "../runtime/SpellEpochStats.h"
#include "../runtime/Cadence.h"
#include "../runtime/ShortWalkPolicy.h"
#include "../runtime/WorldPvpPolicy.h"
#include "../ai/playerbot/strategy/SerialOnlyActions.h"
#include "../ai/playerbot/WorldPosition.h"
#include "../ai/playerbot/RunTuningConfig.h"
#include "../ai/playerbot/SpellListCaches.h"
#include "../ai/playerbot/strategy/CustomStrategyWarm.h"
#include "BotChatAdapter.h"
#include "BotPacketAdapter.h"
#include "HireRecruiterScript.h"
#include "../commands/BotCommandQueue.h"
#include "../commands/BotCommands.h"
#include "../commands/BotCommandHandlers.h"
#include "../runtime/UpdateCheck.h"
#include "../ai/playerbot/PlayerbotAIConfig.h"
#include "../ai/playerbot/BotActionLog.h"
#include "../ai/playerbot/strategy/actions/TravelJump.h"
#include "../runtime/policy/movement/JumpSearchPolicy.h"
#include "Config/Config.h"
#include "ObjectMgr.h"
#include "World.h"
#include "Group.h"
#include "Log.h"
#include "ModuleLog.h"
#include "ModuleVersion.h"

#include <atomic>
#include <cctype>
#include <string>

namespace TortoiseBots {
// AiPlayerbot.CrashDumps (below, at the end of this file: it needs windows.h).
void InstallCrashDumps();

namespace
{
bool IsDisposableFixture(uint32 accountId, uint32 guidLow, char const* testName)
{
    PlayerCacheData* data = sObjectMgr.GetPlayerDataByGUID(guidLow);
    if (!data)
    {
        sLog.outError("TortoiseBots: %s fixture guid %u does not exist", testName, guidLow);
        return false;
    }

    if (data->uiAccount != accountId)
    {
        sLog.outError("TortoiseBots: %s fixture %s belongs to account %u, not configured account %u",
            testName, data->sName.c_str(), data->uiAccount, accountId);
        return false;
    }

    std::string name = data->sName;
    for (char& character : name)
        character = static_cast<char>(std::toupper(static_cast<unsigned char>(character)));

    bool disposableCharacter = name.rfind("TBPLAY", 0) == 0;
    bool disposableAccount = false;
    if (auto account = LoginDatabase.PQuery("SELECT username FROM account WHERE id = '%u'", accountId))
    {
        std::string accountName = account->Fetch()[0].GetCppString();
        for (char& character : accountName)
            character = static_cast<char>(std::toupper(static_cast<unsigned char>(character)));
        disposableAccount = accountName == "TBPLAY";
    }

    if (!disposableCharacter && !disposableAccount)
    {
        sLog.outError("TortoiseBots: %s fixture %s is not disposable; use the TBPLAY account or a TBPLAY-prefixed character",
            testName, data->sName.c_str());
        return false;
    }

    return true;
}
}

BotHostAdapter::BotHostAdapter()
    : WorldScript("tortoisebots_world", { WORLDHOOK_ON_STARTUP, WORLDHOOK_ON_UPDATE, WORLDHOOK_ON_SHUTDOWN,
        WORLDHOOK_ON_AFTER_CONFIG_LOAD })
{
}

// Set by a `.reload config` (OnAfterConfigLoad, on whichever thread ran the
// command); the next world tick reads the run leader's keys again (OnUpdate),
// on the thread that reads them.
static std::atomic<bool> s_dungeonRunKeysDue{false};
// The same for the dashboard's live stream keys: read on the world thread.
static std::atomic<bool> s_realtimeKeysDue{false};
// R7 travel jumps (AiPlayerbot.TravelJump*), JumpSearchSpots and ShowJumpsToPlayers: read on the first tick and on `.reload config`.
static std::atomic<bool> s_travelJumpKeysDue{true};
// Bot turn caps (AiPlayerbot.BotPerfSlowMs, the turn deadline keys and Cadence*): read on the first tick and on `.reload config`.
static std::atomic<bool> s_turnCapKeysDue{true};

// One aiplayerbot.conf key, read live: the module's conf first, then the core's (sConfig) as the fallback, then
// defaultValue when neither sets it. A key set to 0 stays 0 (off).
static uint32 ReadLiveConfUint(char const* shortName, char const* fullName, uint32 defaultValue = 0)
{
    std::string value;
    for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries(shortName))
        if (entry.first == fullName)
            value = entry.second;
    if (value.empty())
    {
        std::string const fallback = std::to_string(defaultValue);
        value = sConfig.GetStringDefault(fullName, fallback.c_str());
    }
    long const number = std::atol(value.c_str());
    return number > 0 ? static_cast<uint32>(number) : 0;
}

// The same for a key whose 0 is a value of its own: unset gives defaultValue, below 0 gives -1.
static int32 ReadLiveConfInt(char const* shortName, char const* fullName, int32 defaultValue)
{
    std::string value;
    for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries(shortName))
        if (entry.first == fullName)
            value = entry.second;
    if (value.empty())
        value = sConfig.GetStringDefault(fullName, "");
    if (value.empty())
        return defaultValue;
    long const number = std::atol(value.c_str());
    return number < 0 ? -1 : number > 1000000 ? 1000000 : static_cast<int32>(number);
}

// The same for a number with decimals: unset gives defaultValue, text that is no number gives 0.
static float ReadLiveConfFloat(char const* shortName, char const* fullName, float defaultValue)
{
    std::string value;
    for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries(shortName))
        if (entry.first == fullName)
            value = entry.second;
    if (value.empty())
        value = sConfig.GetStringDefault(fullName, "");
    return value.empty() ? defaultValue : static_cast<float>(std::atof(value.c_str()));
}

// The same for a text: unset gives an empty one.
static std::string ReadLiveConfText(char const* shortName, char const* fullName)
{
    std::string value;
    for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries(shortName))
        if (entry.first == fullName)
            value = entry.second;
    return value.empty() ? sConfig.GetStringDefault(fullName, "") : value;
}

// AiPlayerbot.LongSearchAreas: the second try's room for single zones and subzones. Read by the world thread only.
static void ReloadLongSearchAreas()
{
    namespace LS = ai::LongSearch;
    static std::string last; // T4: world-thread; the text read last
    std::string const text = ReadLiveConfText("LongSearchAreas", "AiPlayerbot.LongSearchAreas");
    if (text == last)
        return;
    last = text;
    std::vector<std::string> bad;
    ai::AreaList::List list;
    std::string shown, wrong;
    for (ai::AreaList::Entry const& entry : ai::AreaList::Parse(text, bad))
    {
        AreaEntry const* const area = AreaEntry::GetById(entry.area);
        if (!area)
        {
            bad.push_back(std::to_string(entry.area) + ":" + std::to_string(entry.value));
            continue;
        }
        list.push_back({ entry.area, LS::ClampNodes(entry.value) });
        shown += (shown.empty() ? "" : ", ") + std::to_string(entry.area) + " " + (area->Name ? area->Name : "?") + ": " +
            (list.back().value ? std::to_string(list.back().value) + " nodes" : "off");
    }
    for (std::string const& entry : bad)
        wrong += (wrong.empty() ? "; skipped (not area:nodes, listed twice or no such area): " : ", ") + entry;
    LS::Areas().Set(std::move(list));
    TB_LOG_BASIC("TortoiseBots: second try by area (AiPlayerbot.LongSearchAreas): %s%s", shown.empty() ? "none, LongSearchNodes everywhere" :
        shown.c_str(), wrong.c_str());
}

// Bots take the road (AiPlayerbot.TravelRoads*, RoadNetworkPolicy.h).
static void ReloadTravelRoadKeys()
{
    ai::Roads::Settings& live = ai::Roads::Live();
    bool const on = ReadLiveConfUint("TravelRoads", "AiPlayerbot.TravelRoads") != 0;
    live.offRoadCost = ai::Roads::ClampOffRoadCost(ReadLiveConfFloat("TravelRoadsOffRoadCost", "AiPlayerbot.TravelRoadsOffRoadCost", 1.5f));
    live.minTripYd = ReadLiveConfUint("TravelRoadsMinTripYd", "AiPlayerbot.TravelRoadsMinTripYd", 100);
    live.maxTripYd = ReadLiveConfUint("TravelRoadsMaxTripYd", "AiPlayerbot.TravelRoadsMaxTripYd", 3000);
    live.retrySec = std::min<uint32>(ReadLiveConfUint("TravelRoadsRetrySec", "AiPlayerbot.TravelRoadsRetrySec", 300), 86400);
    live.planMs = ReadLiveConfUint("TravelRoadsPlanMs", "AiPlayerbot.TravelRoadsPlanMs", 50);
    live.poolPlanMs = ai::Roads::ClampPoolPlanMs(ReadLiveConfUint("TravelRoadsPoolPlanMs", "AiPlayerbot.TravelRoadsPoolPlanMs", 250));
    // At the first look after the start also with TravelRoads 0, so that switching the roads on later does not hold the world up.
    static bool firstLook = true; // T4: world-thread
    std::string const file = ReadLiveConfText("TravelRoadsFile", "AiPlayerbot.TravelRoadsFile");
    if (on || (firstLook && !file.empty()))
        ai::TravelRoads::Load(file);
    firstLook = false;
    char const* const trouble = !on ? "" : !ai::TravelRoads::PointCount() ? " (no effect: no road lines loaded)" :
        live.minTripYd.load() > live.maxTripYd.load() ? " (no effect: the shortest trip is longer than the longest)" : "";
    if (on != live.on.exchange(on) || on)
        TB_LOG_BASIC("TortoiseBots: bots take the road (AiPlayerbot.TravelRoads): %u, a yard off it counts %.2f, trips of %u to %u yd, "
            "a failed trip waits %u s, a plan stops after %u ms%s, on the think pool after %u ms%s", on ? 1 : 0, live.offRoadCost.load(), live.minTripYd.load(), live.maxTripYd.load(),
            live.retrySec.load(), live.planMs.load(), live.planMs.load() ? "" : " (no limit)", live.poolPlanMs.load(), trouble);
}

// Whom a bot with the seek role attacks (AiPlayerbot.WorldPvpOdds*).
static void ReloadWorldPvpOddsKeys()
{
    using namespace TortoiseBots;
    WorldPvpOddsConfig& conf = WorldPvpOdds();
    int32 const same = WorldPvpClampSameLevel(ReadLiveConfInt("WorldPvpOddsSameLevel", "AiPlayerbot.WorldPvpOddsSameLevel", -1));
    int32 const perLevel = WorldPvpClampPoints(ReadLiveConfInt("WorldPvpOddsPerLevel", "AiPlayerbot.WorldPvpOddsPerLevel", 10));
    int32 const floor = WorldPvpClampPoints(ReadLiveConfInt("WorldPvpOddsFloor", "AiPlayerbot.WorldPvpOddsFloor", 5));
    int32 const keep = WorldPvpClampKeepMinutes(ReadLiveConfInt("WorldPvpOddsKeepMinutes", "AiPlayerbot.WorldPvpOddsKeepMinutes", 10));
    bool changed = perLevel != conf.perLevel.exchange(perLevel);
    changed |= floor != conf.floor.exchange(floor);
    changed |= keep != conf.keepMinutes.exchange(keep);
    changed |= same != conf.sameLevel.exchange(same);
    if (changed)
        TB_LOG_BASIC("TortoiseBots: pvp odds (AiPlayerbot.WorldPvpOdds*): same level %d%s, %d less per level, at least %d for lower targets, "
            "answer kept %d min", same, same < 0 ? " (off, the old odds)" : "", perLevel, floor, keep);
}

static void ReloadPvpStartsKeys()
{
    bool const on = ReadLiveConfUint("GrindSkipPlayers", "AiPlayerbot.GrindSkipPlayers") != 0;
    if (on != TortoiseBots::GrindSkipPlayers().exchange(on))
        TB_LOG_BASIC("TortoiseBots: the mob-killing pick starts no fight with a player or a player's pet outside battlegrounds "
            "(AiPlayerbot.GrindSkipPlayers): %d", on ? 1 : 0);
    uint32 const guardsYd = TortoiseBots::PvpClampGuardsYd(ReadLiveConfUint("PvpKeepFromGuardsYd", "AiPlayerbot.PvpKeepFromGuardsYd"));
    if (guardsYd != TortoiseBots::PvpKeepFromGuardsYd().exchange(guardsYd))
        TB_LOG_BASIC("TortoiseBots: bots with the seek role start no fight this near a neutral town's guard "
            "(AiPlayerbot.PvpKeepFromGuardsYd): %u yd%s", guardsYd, guardsYd ? "" : " (off)");
}

static void ReloadTurnCapKeys()
{
    uint32 const slowMs = ReadLiveConfUint("BotPerfSlowMs", "AiPlayerbot.BotPerfSlowMs");
    if (slowMs != HostPerf::SlowMs().exchange(slowMs))
        TB_LOG_BASIC("TortoiseBots: BOTPERF slow line (AiPlayerbot.BotPerfSlowMs): %u ms%s", slowMs,
            slowMs && !HostPerf::On() ? " (needs AiPlayerbot.BotPerfHost 1)" : "");
    // Default 20 ms (R158 A-B: world ticks >=200 ms 12 -> 1, no deadline reason in any failure); 0 = off.
    uint32 const deadlineMs = ReadLiveConfUint("BotTurnDeadlineMs", "AiPlayerbot.BotTurnDeadlineMs", 20);
    if (deadlineMs != ai::turndeadline::DeadlineMs().exchange(deadlineMs))
        TB_LOG_BASIC("TortoiseBots: pool bot turn deadline (AiPlayerbot.BotTurnDeadlineMs): %u ms%s", deadlineMs,
            deadlineMs && !HostPerf::On() ? " (its BOTPERF turnDeadline line needs AiPlayerbot.BotPerfHost 1)" : "");
    // The turn caps of "cap the longest bot turn": each 0 = off, as before.
    uint32 const graceMs = ReadLiveConfUint("BotTurnGraceMs", "AiPlayerbot.BotTurnGraceMs");
    if (graceMs != ai::turndeadline::GraceMs().exchange(graceMs))
        TB_LOG_BASIC("TortoiseBots: limit of a bot's grace turn (AiPlayerbot.BotTurnGraceMs): %u ms%s", graceMs,
            graceMs && !deadlineMs ? " (no effect while AiPlayerbot.BotTurnDeadlineMs is 0)" : "");
    uint32 const eliteRetry = ai::EliteStepAway::ClampRetrySec(ReadLiveConfUint("EliteAvoidRetrySec", "AiPlayerbot.EliteAvoidRetrySec"));
    if (eliteRetry != ai::EliteStepAway::RetrySec().exchange(eliteRetry))
        TB_LOG_BASIC("TortoiseBots: wait after a failed step away from an elite (AiPlayerbot.EliteAvoidRetrySec): %u s%s", eliteRetry,
            eliteRetry && !deadlineMs ? " (no stop within a turn while AiPlayerbot.BotTurnDeadlineMs is 0)" : "");
    uint32 const standSec = ai::TravelStand::ClampCountSec(ReadLiveConfUint("TravelStandCountSec", "AiPlayerbot.TravelStandCountSec"));
    if (standSec != ai::TravelStand::CountSec().exchange(standSec))
        TB_LOG_BASIC("TortoiseBots: standing that counts as one failed travel move (AiPlayerbot.TravelStandCountSec): %u s", standSec);
    uint32 const flightGoalYd = ReadLiveConfUint("FlightPlanGoalYd", "AiPlayerbot.FlightPlanGoalYd");
    if (flightGoalYd != ai::FlightPlanGoal::GoalYd().exchange(flightGoalYd))
        TB_LOG_BASIC("TortoiseBots: a flight plan counts within this many yards of its own goal (AiPlayerbot.FlightPlanGoalYd): %u yd%s",
            flightGoalYd, flightGoalYd ? "" : " (always)");
    uint32 const blindWalkSec = ai::BlindWalk::ClampLineSec(ReadLiveConfUint("BlindWalkLineSec", "AiPlayerbot.BlindWalkLineSec", 300));
    if (blindWalkSec != ai::BlindWalk::LineSec().exchange(blindWalkSec))
        TB_LOG_BASIC("TortoiseBots: walks on saved points are counted, one line every this many seconds (AiPlayerbot.BlindWalkLineSec): %u s%s",
            blindWalkSec, blindWalkSec ? "" : " (off)");
    uint32 const landFloorLines = ReadLiveConfUint("LandWalkFloorLines", "AiPlayerbot.LandWalkFloorLines") ? 1 : 0;
    if (landFloorLines != ai::LandWalkFloor::Lines().exchange(landFloorLines))
        TB_LOG_BASIC("TortoiseBots: a line for every stop on land (AiPlayerbot.LandWalkFloorLines): %u", landFloorLines);
    uint32 const landFloor = ReadLiveConfUint("LandWalkFloor", "AiPlayerbot.LandWalkFloor") ? 1 : 0;
    if (landFloor != ai::LandWalkFloor::On().exchange(landFloor))
        TB_LOG_BASIC("TortoiseBots: short walks go on the floor, not half a yard above it (AiPlayerbot.LandWalkFloor): %u", landFloor);
    float const floorLookUp = ai::PathFloorLook::ClampUpYd(ReadLiveConfFloat("PathFloorLookUpYd", "AiPlayerbot.PathFloorLookUpYd",
        ai::PathFloorLook::kCoreUpYd));
    if (floorLookUp != ai::PathFloorLook::UpYd().exchange(floorLookUp))
        TB_LOG_BASIC("TortoiseBots: the search for a path point's floor starts this far above it (AiPlayerbot.PathFloorLookUpYd): %.2f yd%s",
            floorLookUp, floorLookUp < ai::PathFloorLook::kCoreUpYd ? "" : " (the core's own)");
    float const floorMaxUp = ai::PathFloorLook::ClampMaxUpYd(ReadLiveConfFloat("PathFloorMaxUpYd", "AiPlayerbot.PathFloorMaxUpYd", 0.0f));
    if (floorMaxUp != ai::PathFloorLook::MaxUpYd().exchange(floorMaxUp))
        TB_LOG_BASIC("TortoiseBots: a path point takes no floor farther above it than this (AiPlayerbot.PathFloorMaxUpYd): %.2f yd%s",
            floorMaxUp, floorMaxUp > 0.0f ? "" : " (no limit)");
    float const gapCutYd = ai::GapCut::ClampYd(ReadLiveConfFloat("GapCutMinLegYd", "AiPlayerbot.GapCutMinLegYd", 0.0f));
    if (gapCutYd != ai::GapCut::MinLegYd().exchange(gapCutYd))
        TB_LOG_BASIC("TortoiseBots: a move goes on over a long step of its route that comes sooner than this (AiPlayerbot.GapCutMinLegYd): %.1f yd%s",
            gapCutYd, gapCutYd > 0.0f ? "" : " (off)");
    uint32 const routeKeep = ReadLiveConfUint("RouteKeepOnBadJoin", "AiPlayerbot.RouteKeepOnBadJoin") ? 1 : 0;
    if (routeKeep != ai::RouteJoin::On().exchange(routeKeep))
        TB_LOG_BASIC("TortoiseBots: a route with no path to its join point is taken up where the bot is on it (AiPlayerbot.RouteKeepOnBadJoin): %u", routeKeep);
    float const routeKeepMax = ai::RouteJoin::ClampMaxYd(ReadLiveConfFloat("RouteKeepMaxYd", "AiPlayerbot.RouteKeepMaxYd", ai::RouteJoin::kDefaultMaxYd));
    if (routeKeepMax != ai::RouteJoin::MaxYd().exchange(routeKeepMax))
        TB_LOG_BASIC("TortoiseBots: a route is kept only when its point the bot is at is at most this far off (AiPlayerbot.RouteKeepMaxYd): %.1f yd%s",
            routeKeepMax, routeKeepMax > 0.0f ? "" : " (no limit)");
    uint32 const keepPart = ReadLiveConfUint("KeepPartOverNoPath", "AiPlayerbot.KeepPartOverNoPath") ? 1 : 0;
    if (keepPart != ai::KeepPart::On().exchange(keepPart))
        TB_LOG_BASIC("TortoiseBots: a failed second path search does not replace the part found (AiPlayerbot.KeepPartOverNoPath): %u", keepPart);
    {
        namespace LS = ai::LongSearch;
        LS::Settings& conf = LS::Conf();
        uint32 const nodes = LS::ClampNodes(ReadLiveConfUint("LongSearchNodes", "AiPlayerbot.LongSearchNodes"));
        uint32 const corners = LS::ClampCorners(ReadLiveConfUint("LongSearchCorners", "AiPlayerbot.LongSearchCorners", 16));
        uint32 const maxMs = LS::ClampMaxMs(ReadLiveConfUint("LongSearchMaxMs", "AiPlayerbot.LongSearchMaxMs", 40));
        bool changed = corners != conf.corners.exchange(corners);
        changed = maxMs != conf.maxMs.exchange(maxMs) || changed;
        changed = nodes != conf.nodes.exchange(nodes) || changed;
        if (changed)
            TB_LOG_BASIC("TortoiseBots: second try for a travel plan whose direct way ends short (AiPlayerbot.LongSearchNodes): %u nodes%s, "
                "%u corners, both tries at most about %u ms", nodes, nodes ? "" : " (off)", corners, maxMs);
        ReloadLongSearchAreas();
    }
    uint32 const frozenSec = ai::MoveFreeze::ClampSec(ReadLiveConfUint("FrozenBotLogSec", "AiPlayerbot.FrozenBotLogSec",
        ai::MoveFreeze::kDefaultSec));
    if (frozenSec != ai::MoveFreeze::LimitSec().exchange(frozenSec))
        TB_LOG_BASIC("TortoiseBots: a bot that wants to move and cannot counts as frozen after (AiPlayerbot.FrozenBotLogSec): %u s%s",
            frozenSec, frozenSec ? "" : " (off)");
    {
        namespace CS = ai::CasterMoveStuck;
        CS::Settings& conf = CS::Conf();
        uint32 const on = ReadLiveConfUint("CasterMoveStuckLog", "AiPlayerbot.CasterMoveStuckLog") ? 1 : 0;
        uint32 const sec = CS::ClampSec(ReadLiveConfUint("CasterMoveStuckSeconds", "AiPlayerbot.CasterMoveStuckSeconds", CS::kDefaultSec));
        uint32 const every = CS::ClampLogEverySec(ReadLiveConfUint("CasterMoveStuckLogEverySeconds",
            "AiPlayerbot.CasterMoveStuckLogEverySeconds", CS::kDefaultLogEverySec));
        bool changed = sec != conf.sec.exchange(sec);
        changed = every != conf.logEverySec.exchange(every) || changed;
        changed = on != conf.on.exchange(on) || changed;
        if (changed)
            TB_LOG_BASIC("TortoiseBots: log casters that keep moving with the target in range (AiPlayerbot.CasterMoveStuckLog): %u%s, "
                "from %u s, a line a bot every %u s at most", on, on ? "" : " (off)", sec, every);
    }
    uint32 const casterStop = ai::CasterStop::ClampMode(ReadLiveConfUint("CasterStopsInRange", "AiPlayerbot.CasterStopsInRange"));
    if (casterStop != ai::CasterStop::Mode().exchange(casterStop))
        TB_LOG_BASIC("TortoiseBots: casters stop running once their target is in range and in sight (AiPlayerbot.CasterStopsInRange): %u%s",
            casterStop, casterStop == 2 ? " (even ids)" : casterStop == 3 ? " (odd ids)" : "");
    uint32 const cutWait = ai::CutCastWait::ClampMode(ReadLiveConfUint("CutCastEndsWait", "AiPlayerbot.CutCastEndsWait"));
    if (cutWait != ai::CutCastWait::Mode().exchange(cutWait))
        TB_LOG_BASIC("TortoiseBots: a cast the server breaks off ends the bot's wait for it (AiPlayerbot.CutCastEndsWait): %u%s",
            cutWait, cutWait == 2 ? " (id / 2 even)" : cutWait == 3 ? " (id / 2 odd)" : "");
    uint32 const holdSec = ai::HoldObject::ClampSec(ReadLiveConfUint("RpgSkipHoldSec", "AiPlayerbot.RpgSkipHoldSec"));
    if (holdSec != ai::HoldObject::LimitSec().exchange(holdSec))
        TB_LOG_BASIC("TortoiseBots: bots leave an object alone whose spell holds the user this long (AiPlayerbot.RpgSkipHoldSec): %u s%s",
            holdSec, holdSec ? "" : " (off)");
    uint32 const liftWalk = ReadLiveConfUint("LiftWalkIntoWater", "AiPlayerbot.LiftWalkIntoWater") ? 1 : 0;
    if (liftWalk != ai::SeaFloorLift::On().exchange(liftWalk))
        TB_LOG_BASIC("TortoiseBots: a walk from dry ground into deep water goes along the surface (AiPlayerbot.LiftWalkIntoWater): %u", liftWalk);
    uint32 const triggerCheck = ReadLiveConfUint("TravelTriggerCheck", "AiPlayerbot.TravelTriggerCheck") ? 1 : 0;
    if (triggerCheck != ai::TravelTrigger::Check().exchange(triggerCheck))
        TB_LOG_BASIC("TortoiseBots: ask every teleport trigger's condition with the bot's own map (AiPlayerbot.TravelTriggerCheck): %u", triggerCheck);
    uint32 const reachKeep = ReadLiveConfUint("RouteReachKeep", "AiPlayerbot.RouteReachKeep") ? 1 : 0;
    if (reachKeep != ai::routereach::Keep().exchange(reachKeep))
        TB_LOG_BASIC("TortoiseBots: keep the reachable nodes of a failed route search (AiPlayerbot.RouteReachKeep): %u", reachKeep);
    uint32 const relaunch = ReadLiveConfUint("AsyncMovePlanRelaunch", "AiPlayerbot.AsyncMovePlanRelaunch");
    if (relaunch != ai::asyncplan::RelaunchMax().exchange(relaunch))
        TB_LOG_BASIC("TortoiseBots: new tries of a move plan that came back unusable (AiPlayerbot.AsyncMovePlanRelaunch): %u", relaunch);
    uint32 const planWaitMs = ReadLiveConfUint("AsyncMovePlanWaitMs", "AiPlayerbot.AsyncMovePlanWaitMs");
    if (planWaitMs != ai::asyncplan::WaitMs().exchange(planWaitMs))
        TB_LOG_BASIC("TortoiseBots: wait after a travel move's turn without a route (AiPlayerbot.AsyncMovePlanWaitMs): %u ms", planWaitMs);
    uint32 const legMs = ReadLiveConfUint("MoveLegBudgetMs", "AiPlayerbot.MoveLegBudgetMs");
    if (legMs != ai::moveleg::BudgetMs().exchange(legMs))
        TB_LOG_BASIC("TortoiseBots: time limit of a short move's legs (AiPlayerbot.MoveLegBudgetMs): %u ms", legMs);
    uint32 const skipPlayers = ReadLiveConfUint("RpgTargetsSkipPlayers", "AiPlayerbot.RpgTargetsSkipPlayers") ? 1 : 0;
    if (skipPlayers != ai::cheaplookups::SkipPlayers().exchange(skipPlayers))
        TB_LOG_BASIC("TortoiseBots: a travel target without an entry lets no players into the rpg targets "
            "(AiPlayerbot.RpgTargetsSkipPlayers): %u", skipPlayers);
    uint32 const pickCache = ReadLiveConfUint("ActionPickCache", "AiPlayerbot.ActionPickCache") ? 1 : 0;
    if (pickCache != ai::actionpick::Cache().exchange(pickCache))
        TB_LOG_BASIC("TortoiseBots: cheaper queueing of a bot's actions (AiPlayerbot.ActionPickCache): %u", pickCache);
    uint32 const pickSkip = ReadLiveConfUint("ActionPickSkipTriggers", "AiPlayerbot.ActionPickSkipTriggers") ? 1 : 0;
    if (pickSkip != ai::actionpick::SkipTriggers().exchange(pickSkip))
        TB_LOG_BASIC("TortoiseBots: chat and packet triggers wait for their event "
            "(AiPlayerbot.ActionPickSkipTriggers): %u", pickSkip);
    uint32 pickCompare = ReadLiveConfUint("ActionPickCompare", "AiPlayerbot.ActionPickCompare");
    pickCompare = std::min<uint32>(pickCompare, 2);
    if (pickCompare != ai::actionpick::Compare().exchange(pickCompare))
        TB_LOG_BASIC("TortoiseBots: test only, 1 = compare the queue with the old way, 2 = time both (AiPlayerbot.ActionPickCompare): %u%s",
            pickCompare, pickCompare && !HostPerf::On() ? " (its BOTPERF actionPick lines need AiPlayerbot.BotPerfHost 1)" : "");
    uint32 const guardsFirst = ReadLiveConfUint("ShortWalkGuardsFirst", "AiPlayerbot.ShortWalkGuardsFirst") ? 1 : 0;
    if (guardsFirst != ShortWalk::GuardsFirst().exchange(guardsFirst))
        TB_LOG_BASIC("TortoiseBots: a short walk asks the guards before it plans the path (AiPlayerbot.ShortWalkGuardsFirst): %u",
            guardsFirst);
    uint32 const leaseScan = ReadLiveConfUint("LeaseScanWhenDue", "AiPlayerbot.LeaseScanWhenDue") ? 1 : 0;
    if (leaseScan != LeaseExpiry::ScanWhenDue().exchange(leaseScan))
        TB_LOG_BASIC("TortoiseBots: look for ended leases only when one is due (AiPlayerbot.LeaseScanWhenDue): %u", leaseScan);
    uint32 const settledSlices = BotSlices::Clean(ReadLiveConfUint("SettledBotSlices", "AiPlayerbot.SettledBotSlices"));
    if (settledSlices != BotSlices::Settled().exchange(settledSlices))
        TB_LOG_BASIC("TortoiseBots: slices of the look at every bot in each update (AiPlayerbot.SettledBotSlices): %u", settledSlices);
    uint32 const randomSlices = BotSlices::Clean(ReadLiveConfUint("RandomBotSlices", "AiPlayerbot.RandomBotSlices"));
    if (randomSlices != BotSlices::RandomBots().exchange(randomSlices))
        TB_LOG_BASIC("TortoiseBots: slices of the pool service's round over its bots (AiPlayerbot.RandomBotSlices): %u", randomSlices);
    uint32 const profileTop = std::min<uint32>(std::max<uint32>(
        ReadLiveConfUint("TurnProfileTop", "AiPlayerbot.TurnProfileTop", 40), 1), 5000);
    if (profileTop != sPlayerbotAIConfig.turnProfileTop)
    {
        sPlayerbotAIConfig.turnProfileTop = profileTop; // T4: world-thread, like its one reader (BotManager's BOTPROF lines)
        TB_LOG_BASIC("TortoiseBots: names per turn profile window (AiPlayerbot.TurnProfileTop): %u", profileTop);
    }
    ai::ReloadTravelRouteCheckKeys();
    ReloadPvpStartsKeys();
    ReloadWorldPvpOddsKeys();
}

void BotHostAdapter::OnAfterConfigLoad(bool reload)
{
    ModuleLog::Instance().ApplyConfig();
    if (reload)
    {
        s_dungeonRunKeysDue.store(true);
        s_realtimeKeysDue.store(true);
        s_travelJumpKeysDue.store(true);
        s_turnCapKeysDue.store(true);
    }
}

void BotHostAdapter::OnStartup()
{
    // World::LoadConfigSettings() runs before module scripts are constructed,
    // so the startup pass of OnAfterConfigLoad never reaches this script. Read
    // the level here; the hook then covers `.reload config`.
    ModuleLog::Instance().ApplyConfig();

    bool configured = sPlayerbotAIConfig.Initialize();
    Overrides::ReadSwitches(); // the override registry is on before the first bot turn (LivingWorld 1)
    // The dashboard's boss list: one pass over the creature spawns, here at start (the plans were just sealed), never in a 2 s snapshot.
    // Only for the dungeon features that read it; everyone else skips the scan and the readers fall back.
    if (sPlayerbotAIConfig.dungeonTactics || sPlayerbotAIConfig.dungeonSelfClear)
        BotCommands::BuildBossSpawnCache();
    HireRecruiterScript::SyncUnlockFees();
    HireRecruiterScript::SyncHireUnlockChain();
    // Issue #490: static hire-gear sets, one pass over the table rows.
    HireGearCache::Instance().Load();
    RandomBotService::Instance().Initialize();
    BattlegroundQueueService::Instance().Initialize();
    ClaimLifecycle::Instance().Initialize();
    GuildOrders::Initialize();
    GuildOrders::LoadBotRankManagementAtStartup();
    GuildOrders::OpenBotBankTabForNextStart();
    // Run trace: mark the summaries of runs the last server never finalised.
    RunTraceService::Instance().Initialize();
    // T4.1: the spell list's lookups at load, so no bot turn builds them (one world-DB read).
    ai::WarmSpellListCaches();
    // T4.1: the custom strategy lines too (one character-DB read), so a bot logging in mid-run reads no DB in its turn.
    ai::WarmCustomStrategies();
    // T4.2's stop rule needs a readable crash: the dump writer (AiPlayerbot.CrashDumps).
    InstallCrashDumps();
    // R9c: the patrol modes this build has (the training driver clamps a genome's patrolMode to them).
    TB_LOG_BASIC("TortoiseBots: run tuning: patrol modes built 0-%u (patrolMode; the config's is %u)",
        TortoiseBots::kPatrolModeBuilt, TortoiseBots::PatrolModeFromConfig());

    if (sConfig.GetBoolDefault("TortoiseBots.PendingAddRemoveTest", false))
    {
        uint32 accountId = sConfig.GetIntDefault("TortoiseBots.PendingAddRemoveTest.AccountId", 0);
        uint32 guidLow = sConfig.GetIntDefault("TortoiseBots.PendingAddRemoveTest.CharacterGuid", 0);
        if (accountId && guidLow && IsDisposableFixture(accountId, guidLow, "PendingAddRemoveTest"))
            BotManager::Instance().RunPendingAddRemoveTest(accountId, ObjectGuid(HIGHGUID_PLAYER, guidLow));
        else
            sLog.outError("TortoiseBots: PendingAddRemoveTest requires a valid disposable TBPLAY fixture");
    }

    if (sConfig.GetBoolDefault("TortoiseBots.AutoTest", false))
    {
        uint32 accountId = sConfig.GetIntDefault("TortoiseBots.AutoTest.AccountId", 0);
        uint32 guidLow = sConfig.GetIntDefault("TortoiseBots.AutoTest.CharacterGuid", 0);
        if (accountId && guidLow && IsDisposableFixture(accountId, guidLow, "AutoTest"))
            BotManager::Instance().SetAutoTestEnabled(true, accountId, ObjectGuid(HIGHGUID_PLAYER, guidLow));
        else
            sLog.outError("TortoiseBots: AutoTest requires a valid disposable TBPLAY fixture");
    }

    if (sConfig.GetBoolDefault("TortoiseBots.PacketBridgeTest", false))
    {
        uint32 accountId = sConfig.GetIntDefault("TortoiseBots.PacketBridgeTest.AccountId", 0);
        uint32 masterGuid = sConfig.GetIntDefault("TortoiseBots.PacketBridgeTest.MasterGuid", 0);
        uint32 botGuid = sConfig.GetIntDefault("TortoiseBots.PacketBridgeTest.BotGuid", 0);
        if (accountId && masterGuid && botGuid && masterGuid != botGuid &&
            IsDisposableFixture(accountId, masterGuid, "PacketBridgeTest master") &&
            IsDisposableFixture(accountId, botGuid, "PacketBridgeTest bot"))
            BotManager::Instance().SetPacketBridgeTestEnabled(true, accountId,
                ObjectGuid(HIGHGUID_PLAYER, masterGuid), ObjectGuid(HIGHGUID_PLAYER, botGuid));
        else
            sLog.outError("TortoiseBots: PacketBridgeTest requires two distinct disposable TBPLAY fixtures on one account");
    }

    TB_LOG_BASIC("TortoiseBots %s (AI %s)", BuildVersion().c_str(), configured ? "enabled" : "disabled");
    TB_LOG_BASIC("%s", AttributionLine().c_str());
    {
        // "BOTPERF host" (measurement only): the module's world-thread update cost by item, every ~30 s.
        std::string value;
        for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries("BotPerfHost"))
            if (entry.first == "AiPlayerbot.BotPerfHost")
                value = entry.second;
        if (value.empty())
            value = sConfig.GetStringDefault("AiPlayerbot.BotPerfHost", "0");
        HostPerf::On() = !value.empty() && std::atoi(value.c_str()) != 0;
        TB_LOG_BASIC("TortoiseBots: BOTPERF host line (AiPlayerbot.BotPerfHost): %s", HostPerf::On() ? "on" : "off");
    }
    if (sPlayerbotAIConfig.updateCheck)
        UpdateCheck::Instance().Start();
    ObservabilityEmitter::Instance().Initialize();
    DashboardLauncher::Instance().Start();
    // The dashboard's Commanders tab: the standing remote-commander bindings.
    ObservabilityEmitter::Instance().SetCommanderProvider(
        [](std::vector<CommanderTelemetry::BindingRef>& out) { BotCommands::CollectCommanderTelemetry(out); });
    // Finished combat fights: the monitor's TakePayloads fills the payloads, the emitter sends each one.
    // The monitor's flag follows its config key and the emitter only: ungated here, retaken on the 1 Hz tick below.
    CombatMonitorService::Instance().SyncConfig(sPlayerbotAIConfig.combatMonitor &&
        ObservabilityEmitter::Instance().IsEnabled());
    ObservabilityEmitter::Instance().SetCombatProvider(
        [](std::vector<std::string>& out) {
            ObservabilityEmitter& emitter = ObservabilityEmitter::Instance();
            CombatMonitorService::Instance().TakePayloads(out, emitter.ProtocolVersion(), emitter.SessionId(),
                [&emitter]() { return emitter.SessionId() ? emitter.NextSeq() : 0; }, emitter.NowUnix());
        });
    // The live fight stream (COMBAT_EVENTS) on its own 100 ms cadence, and the
    // elite/boss cast poller every 250 ms while a fight runs.
    ObservabilityEmitter::Instance().SetCombatEventProvider(
        [](std::vector<std::string>& out, uint32_t nowMs) {
            ObservabilityEmitter& emitter = ObservabilityEmitter::Instance();
            CombatMonitorService::Instance().TakeEventPayloads(out, emitter.ProtocolVersion(), emitter.SessionId(),
                [&emitter]() { return emitter.SessionId() ? emitter.NextSeq() : 0; }, emitter.NowUnix(),
                emitter.NowUnixMs(), nowMs, emitter.EventGapMs());
        });
    ObservabilityEmitter::Instance().SetEnemyCastPoller([]() { BotCommands::PollEnemyCasts(); });
    // The live positions (COMMANDER_POS, task S3): the bound groups' bots and the lead's last-reported enemies.
    ObservabilityEmitter::Instance().SetPositionProvider(
        [](std::vector<CommanderTelemetry::PosRef>& out, bool wantCombat, bool wantIdle) {
            BotCommands::CollectCommanderPositions(out, wantCombat, wantIdle);
        });
    // The Dungeons tab (issue #1101): the mobs of every dungeon run.
    ObservabilityEmitter::Instance().SetDungeonMobProvider(
        [](std::vector<DungeonMobTelemetry::RunRef>& runs) { BotCommands::CollectDungeonMobs(runs); });
    // The Raids tab (spec dash-raids-tab): the raid groups of every raid map copy, bound or not.
    ObservabilityEmitter::Instance().SetRaidProvider(
        [](std::vector<Player*> const& bots, std::vector<Player*> const& players,
           std::vector<RaidTelemetry::GroupInfo>& groups) { BotCommands::CollectObservedRaids(bots, players, groups); });
}
void BotHostAdapter::OnUpdate(uint32 diff)
{
    // Issue #844: before anything that can send packets to bots (the command
    // drain included: a `.bot hire` drops its level-up echo right after the
    // jump), so their packet hooks on this thread reach the AI inline.
    BotPacketAdapter::MarkWorldThread();
    // "BOTPERF host": this tick's start (0 while the line is off).
    uint64_t const hostStartUs = HostPerf::On() ? HostPerf::NowUs() : 0;

    // A `.reload config` came: the run leader's keys (AiPlayerbot.DungeonSelfClear,
    // AiPlayerbot.DungeonRun*) are read again from aiplayerbot.conf, only those.
    if (s_dungeonRunKeysDue.exchange(false))
        sPlayerbotAIConfig.ReloadDungeonRunKeys();
    // The dashboard's live stream keys: read on this thread, live on `.reload config`.
    if (s_realtimeKeysDue.exchange(false))
        ObservabilityEmitter::Instance().ReloadRealtimeKeys();
    // R7 travel jumps: the keys, live; and the "TRAVELJUMP bursts" minute line while on.
    if (s_travelJumpKeysDue.exchange(false))
    {
        ai::TravelJumpReloadConfig();
        ai::JumpSearchReloadConfig();
        ai::JumpShowReloadConfig();
        ai::JumpRunReloadConfig();
        ai::WalkPathReloadConfig();
        ai::IdleHopReloadConfig();
    }
    if (s_turnCapKeysDue.exchange(false))
    {
        ReloadTurnCapKeys();
        ReloadTravelRoadKeys();
        TortoiseBots::ReloadCadenceConf(); // R-cad: bots pick a new value up within 5 s
        PassingBuffsService::Instance().ReloadConfig(); // PassingBuffChance, PauseSeconds, RetrySeconds
        ai::ReloadLowLevelMountKeys(); // LowLevelMountShare, LowLevelMountList
    }
    // C0a "BOTPERF slow": diff is the last world tick's length, so the kept parts of that tick are printed now, under
    // its number.
    if (HostPerf::SlowOn())
    {
        HostPerf::SlowLine& last = HostPerf::LastSlow();
        if (last.tick && diff >= HostPerf::SlowMs().load(std::memory_order_relaxed))
        {
            char target[48] = "-";
            if (last.worstTargetEntry || last.worstTargetYd >= 0.0f)
                snprintf(target, sizeof(target), "%d@%.0f", last.worstTargetEntry, last.worstTargetYd);
            TB_LOG_BASIC("TortoiseBots: BOTPERF slow tick=%u worldMs=%u hostUs=%llu top3Items=%s passUs=%llu "
                "prePassUs=%llu turnsUs=%llu removalsUs=%llu reportUs=%llu turns=%u budgetUs=%llu budgetHit=%u "
                "worst=%u/%u/%u/%u/%u:%llu topCalls=%s target=%s",
                last.tick, diff, static_cast<unsigned long long>(last.hostUs), HostPerf::TopItems(last.itemUs).c_str(),
                static_cast<unsigned long long>(last.itemUs[HostPerf::Pass]),
                static_cast<unsigned long long>(last.prePassUs), static_cast<unsigned long long>(last.turnsUs),
                static_cast<unsigned long long>(last.removalsUs), static_cast<unsigned long long>(last.reportUs),
                last.turns, static_cast<unsigned long long>(last.budgetUs), last.budgetHit ? 1u : 0u,
                last.worstGuid, last.worstClass, last.worstLevel, last.worstMap, last.worstZone,
                static_cast<unsigned long long>(last.worstUs), last.worstTopCalls.c_str(), target);
        }
        last.tick = 0;
    }
    if (ai::TravelJumpPolicy::Cfg().on.load(std::memory_order_relaxed))
    {
        static uint32 s_travelJumpLineMs = 0;
        uint32 const nowMs = WorldTimer::getMSTime();
        if (!s_travelJumpLineMs)
            s_travelJumpLineMs = nowMs ? nowMs : 1;
        else if (WorldTimer::getMSTimeDiff(s_travelJumpLineMs, nowMs) >= 60000)
        {
            s_travelJumpLineMs = nowMs ? nowMs : 1;
            std::string const line = ai::TravelJumpPolicy::TakeLine(ai::TravelJumpPolicy::Counters());
            TB_LOG_BASIC("%s", line.c_str());
        }
    }
    // The "JUMPSHOW" minute line while AiPlayerbot.ShowJumpsToPlayers is on, also when all 0.
    if (ai::JumpShowPolicy::On().load(std::memory_order_relaxed))
    {
        static uint32 s_jumpShowLineMs = 0; // T4: world-thread
        uint32 const nowMs = WorldTimer::getMSTime();
        if (!s_jumpShowLineMs)
            s_jumpShowLineMs = nowMs ? nowMs : 1;
        else if (WorldTimer::getMSTimeDiff(s_jumpShowLineMs, nowMs) >= 60000)
        {
            s_jumpShowLineMs = nowMs ? nowMs : 1;
            std::string const line = ai::JumpShowPolicy::TakeLine(ai::JumpShowPolicy::Counters());
            TB_LOG_BASIC("%s", line.c_str());
            std::string const landings = ai::JumpArcPolicy::TakeLine(ai::JumpArcPolicy::Counters());
            TB_LOG_BASIC("%s", landings.c_str());
        }
    }
    // The "JUMPRUN" minute line once AiPlayerbot.ShowJumpRunStyle was above 0, also when all 0.
    if (ai::JumpRunPolicy::Cfg().used.load(std::memory_order_relaxed))
    {
        static uint32 s_jumpRunLineMs = 0; // T4: world-thread
        uint32 const nowMs = WorldTimer::getMSTime();
        if (!s_jumpRunLineMs)
            s_jumpRunLineMs = nowMs ? nowMs : 1;
        else if (WorldTimer::getMSTimeDiff(s_jumpRunLineMs, nowMs) >= 60000)
        {
            s_jumpRunLineMs = nowMs ? nowMs : 1;
            std::string const line = ai::JumpRunPolicy::TakeLine(ai::JumpRunPolicy::Counters(),
                ai::JumpRunPolicy::Cfg().style.load(std::memory_order_relaxed));
            TB_LOG_BASIC("%s", line.c_str());
        }
    }
    // The "WALKPATH" minute line while AiPlayerbot.ShowOnePathPerWalk is on, also when all 0.
    if (ai::WalkPathPolicy::On().load(std::memory_order_relaxed))
    {
        static uint32 s_walkPathLineMs = 0; // T4: world-thread
        uint32 const nowMs = WorldTimer::getMSTime();
        if (!s_walkPathLineMs)
            s_walkPathLineMs = nowMs ? nowMs : 1;
        else if (WorldTimer::getMSTimeDiff(s_walkPathLineMs, nowMs) >= 60000)
        {
            s_walkPathLineMs = nowMs ? nowMs : 1;
            std::string const line = ai::WalkPathPolicy::TakeLine(ai::WalkPathPolicy::Counters());
            TB_LOG_BASIC("%s", line.c_str());
        }
    }
    // The "IDLEHOP" minute line while AiPlayerbot.LivingWaitJumpShare is above 0, also when all 0.
    if (ai::IdleHopPolicy::Cfg().sharePer10k.load(std::memory_order_relaxed))
    {
        static uint32 s_idleHopLineMs = 0; // T4: world-thread
        uint32 const nowMs = WorldTimer::getMSTime();
        if (!s_idleHopLineMs)
            s_idleHopLineMs = nowMs ? nowMs : 1;
        else if (WorldTimer::getMSTimeDiff(s_idleHopLineMs, nowMs) >= 60000)
        {
            s_idleHopLineMs = nowMs ? nowMs : 1;
            std::string const line = ai::IdleHopPolicy::TakeLine(ai::IdleHopPolicy::Counters());
            TB_LOG_BASIC("%s", line.c_str());
        }
    }
    // The "pvp minute" line while AiPlayerbot.WorldPvpOddsSameLevel is set, also when all 0.
    if (sPlayerbotAIConfig.enabled && TortoiseBots::WorldPvpOdds().sameLevel.load(std::memory_order_relaxed) >= 0)
    {
        static uint32 s_pvpLineMs = 0;
        uint32 const nowMs = WorldTimer::getMSTime();
        if (!s_pvpLineMs)
            s_pvpLineMs = nowMs ? nowMs : 1;
        else if (WorldTimer::getMSTimeDiff(s_pvpLineMs, nowMs) >= 60000)
        {
            s_pvpLineMs = nowMs ? nowMs : 1;
            std::string const line = TortoiseBots::WorldPvpTakeLine(TortoiseBots::WorldPvpCounts(), TortoiseBots::WorldPvpOdds());
            TB_LOG_BASIC("TortoiseBots: %s", line.c_str());
        }
    }
    // The "pvp starts" line, whatever the settings say and also when all 0.
    if (sPlayerbotAIConfig.enabled)
    {
        static uint32 s_pvpStartsLineMs = 0; // T4: world-thread
        uint32 const nowMs = WorldTimer::getMSTime();
        if (!s_pvpStartsLineMs)
            s_pvpStartsLineMs = nowMs ? nowMs : 1;
        else if (WorldTimer::getMSTimeDiff(s_pvpStartsLineMs, nowMs) >= 60000)
        {
            s_pvpStartsLineMs = nowMs ? nowMs : 1;
            std::string const line = TortoiseBots::PvpStartsTakeLine(TortoiseBots::PvpStartsCounts(),
                TortoiseBots::GrindSkipPlayers().load(std::memory_order_relaxed),
                TortoiseBots::PvpKeepFromGuardsYd().load(std::memory_order_relaxed));
            TB_LOG_BASIC("TortoiseBots: %s", line.c_str());
        }
    }
    // The "walks on saved points" line every AiPlayerbot.BlindWalkLineSec seconds, also when all 0, and at most one "worst walk
    // on saved points" a minute, for the walk with the highest blind climb.
    {
        namespace BW = ai::BlindWalk;
        static uint32 s_blindWalkLineMs = 0, s_blindWalkPlaceMs = 0; // T4: world-thread
        uint32 const lineSec = sPlayerbotAIConfig.enabled ? BW::LineSec().load(std::memory_order_relaxed) : 0;
        uint32 const nowMs = WorldTimer::getMSTime();
        if (!lineSec)
            s_blindWalkLineMs = 0;
        else if (!s_blindWalkLineMs)
        {
            // Switched on just now: what is left from before belongs to no time.
            BW::TakeLine(0);
            BW::WorstWalk().Drop();
            s_blindWalkLineMs = s_blindWalkPlaceMs = nowMs ? nowMs : 1;
        }
        else
        {
            uint32 const sinceMs = WorldTimer::getMSTimeDiff(s_blindWalkLineMs, nowMs);
            if (sinceMs >= lineSec * 1000)
            {
                s_blindWalkLineMs = nowMs ? nowMs : 1;
                std::string const line = BW::TakeLine(sinceMs / 1000);
                TB_LOG_BASIC("TortoiseBots: %s", line.c_str());
            }
            BW::Place place;
            if (WorldTimer::getMSTimeDiff(s_blindWalkPlaceMs, nowMs) >= BW::kPlaceMs && BW::WorstWalk().Take(place))
            {
                s_blindWalkPlaceMs = nowMs;
                std::string const line = BW::PlaceLine(place, sTravelNodeMap.savedLinksUnder(place));
                TB_LOG_BASIC("TortoiseBots: %s", line.c_str());
            }
        }
    }
    // The "places of routes with a bad join" line once an hour, and when AiPlayerbot.RouteKeepOnBadJoin changes, for the time before.
    if (sPlayerbotAIConfig.enabled)
    {
        namespace RJ = ai::RouteJoin;
        static uint32 s_joinPlacesMs = 0, s_joinPlacesOn = 0; // T4: world-thread
        uint32 const nowMs = WorldTimer::getMSTime(), on = RJ::On().load(std::memory_order_relaxed);
        uint32 const sinceMs = s_joinPlacesMs ? WorldTimer::getMSTimeDiff(s_joinPlacesMs, nowMs) : 0;
        if (!s_joinPlacesMs || sinceMs >= RJ::kPlacesMs || on != s_joinPlacesOn)
        {
            if (s_joinPlacesMs)
            {
                std::string const line = RJ::BadPlaces().TakeLine(sinceMs / 1000, s_joinPlacesOn);
                TB_LOG_BASIC("TortoiseBots: %s", line.c_str());
            }
            s_joinPlacesMs = nowMs ? nowMs : 1;
            s_joinPlacesOn = on;
        }
    }
    // The "jump searches", "elite step away", "travel stands", "travel routes", "moves at a long step", "routes with a bad join", "flight plans", "old fight answers", "walks on the floor", "path floor lookups", "second path searches", "direct ways of travel plans", "travel roads", "trips out of time", "trainer lists", "ways into deep water" and "frozen bots" lines every five minutes, whatever their
    // settings say and also when all 0.
    if (sPlayerbotAIConfig.enabled)
    {
        static uint32 s_jumpSearchLineMs = 0;
        uint32 const nowMs = WorldTimer::getMSTime();
        uint32 const sinceMs = s_jumpSearchLineMs ? WorldTimer::getMSTimeDiff(s_jumpSearchLineMs, nowMs) : 0;
        if (!s_jumpSearchLineMs || sinceMs >= 300000)
        {
            if (s_jumpSearchLineMs)
            {
                namespace JS = ai::JumpSearchPolicy;
                std::string const line = JS::TakeLine(JS::Counters(), sinceMs / 1000, JS::Spots().load(std::memory_order_relaxed));
                TB_LOG_BASIC("TortoiseBots: %s", line.c_str());
                namespace SA = ai::EliteStepAway;
                std::string const eliteLine = SA::TakeLine(SA::Counters(), sinceMs / 1000, SA::RetrySec().load(std::memory_order_relaxed));
                TB_LOG_BASIC("TortoiseBots: %s", eliteLine.c_str());
                namespace TS = ai::TravelStand;
                std::string const standLine = TS::TakeLine(TS::Counters(), sinceMs / 1000, TS::CountSec().load(std::memory_order_relaxed));
                TB_LOG_BASIC("TortoiseBots: %s", standLine.c_str());
                namespace TT = ai::TravelTrigger;
                std::string const routeLine = TT::TakeLine(TT::Counters(), sinceMs / 1000, TT::Check().load(std::memory_order_relaxed));
                TB_LOG_BASIC("TortoiseBots: %s", routeLine.c_str());
                namespace GC = ai::GapCut;
                std::string const gapLine = GC::TakeLine(GC::Counters(), sinceMs / 1000, GC::MinLegYd().load(std::memory_order_relaxed));
                TB_LOG_BASIC("TortoiseBots: %s", gapLine.c_str());
                namespace RJ = ai::RouteJoin;
                std::string const joinLine = RJ::TakeLine(RJ::Counters(), sinceMs / 1000, RJ::On().load(std::memory_order_relaxed));
                TB_LOG_BASIC("TortoiseBots: %s", joinLine.c_str());
                namespace FP = ai::FlightPlanGoal;
                std::string const planLine = FP::TakeLine(FP::Counters(), sinceMs / 1000, FP::GoalYd().load(std::memory_order_relaxed));
                TB_LOG_BASIC("TortoiseBots: %s", planLine.c_str());
                std::string const roadLine = ai::Roads::TakeLine(ai::Roads::Counters(), sinceMs / 1000,
                    ai::Roads::Live().on.load(std::memory_order_relaxed), ai::TravelRoads::PointCount());
                TB_LOG_BASIC("TortoiseBots: %s", roadLine.c_str());
                std::string const tripLine = ai::TripClock::TakeLine(ai::TripClock::Counters(), sinceMs / 1000);
                TB_LOG_BASIC("TortoiseBots: %s", tripLine.c_str());
                std::string const trainerLine = ai::TrainerLists::TakeLine(ai::TrainerLists::Counters(), sinceMs / 1000);
                TB_LOG_BASIC("TortoiseBots: %s", trainerLine.c_str());
                std::string const liftLine = ai::SeaFloorLift::TakeLine(ai::SeaFloorLift::Counters(), sinceMs / 1000,
                    ai::SeaFloorLift::On().load(std::memory_order_relaxed));
                TB_LOG_BASIC("TortoiseBots: %s", liftLine.c_str());
                namespace OF = ai::OldFightAnswer;
                std::string const fightLine = OF::TakeLine(OF::Counters(), sinceMs / 1000);
                TB_LOG_BASIC("TortoiseBots: %s", fightLine.c_str());
                namespace LF = ai::LandWalkFloor;
                std::string const floorLine = LF::TakeLine(LF::Counters(), sinceMs / 1000, LF::On().load(std::memory_order_relaxed));
                TB_LOG_BASIC("TortoiseBots: %s", floorLine.c_str());
                namespace PF = ai::PathFloorLook;
                std::string const lookLine = PF::TakeLine(PF::Counters(), sinceMs / 1000, PF::UpYd().load(std::memory_order_relaxed),
                    PF::MaxUpYd().load(std::memory_order_relaxed));
                TB_LOG_BASIC("TortoiseBots: %s", lookLine.c_str());
                namespace KP = ai::KeepPart;
                std::string const partLine = KP::TakeLine(KP::Counters(), sinceMs / 1000, KP::On().load(std::memory_order_relaxed));
                TB_LOG_BASIC("TortoiseBots: %s", partLine.c_str());
                namespace LS = ai::LongSearch;
                std::string const wayLine = LS::TakeLine(LS::Counters(), sinceMs / 1000, LS::Conf().nodes.load(std::memory_order_relaxed),
                    LS::Areas().Size());
                TB_LOG_BASIC("TortoiseBots: %s", wayLine.c_str());
                namespace MF = ai::MoveFreeze;
                std::string const frozenLine = MF::TakeLine(MF::Counters(), sinceMs / 1000, MF::LimitSec().load(std::memory_order_relaxed));
                TB_LOG_BASIC("TortoiseBots: %s", frozenLine.c_str());
                for (uint32 group = 0; group < ai::CasterMoveStuck::kGroups; ++group)
                {
                    std::string const casterLine = CasterMoveStuckLog::TakeLine(sinceMs / 1000, group); // empty with the setting 0
                    if (!casterLine.empty())
                        TB_LOG_BASIC("TortoiseBots: %s", casterLine.c_str());
                }
            }
            s_jumpSearchLineMs = nowMs ? nowMs : 1;
        }
    }

    // Initialization stops before service configuration when AI is disabled.
    // Do not tick those services against an uninitialized registry/config.
    if (sPlayerbotAIConfig.enabled)
    {
        ++m_ticks;
        // Expire stale leases before services select candidates (issue #89).
        HostPerf::Scope timer(HostPerf::Leases);
        BotActivityLeaseManager::Instance().Update(diff);
    }

    // Issue #833: players' `.bot` / TBM commands arrive on map and
    // AsyncPackets threads and are queued; run them here, on the world thread
    // and before the bot update. This runs even with the AI disabled, so no
    // command ever executes off the world thread. Issue #846: before each
    // command it runs the bot chat and packets queued ahead of it.
    uint64_t deferredLimit = 0;
    {
        HostPerf::Scope timer(HostPerf::Drain);
        deferredLimit = BotChatAdapter::DrainQueuedCommands();
    }

    // Read again: a command may have reloaded the configuration.
    if (!sPlayerbotAIConfig.enabled)
    {
        // A run trace still going ends here ("disabled"); with none, this is
        // its usual one atomic load.
        RunTraceService::Instance().Update(diff);
        DecisionCaptureService::Instance().Update();
        WhyTraceService::Instance().Update(diff);
        return;
    }

    // Issue #839 / #844: the rest of the chat and packets that reached bots on
    // other threads (party / whisper commands included), before the bot update;
    // anything queued behind a command that arrived meanwhile waits for it
    // (issue #846).
    { HostPerf::Scope timer(HostPerf::DeferredPackets); BotPacketAdapter::DrainDeferredPackets(deferredLimit, true); }
    BotManager::Instance().OnWorldUpdate(diff); // its items time themselves
    // Issue #884: release remote-commander bindings whose commander logged
    // out or whose group broke up (nothing runs while none is bound).
    { HostPerf::Scope timer(HostPerf::RemoteCommanders); BotCommands::UpdateRemoteCommanders(diff); }
    // The Raids tab: the unbound raid groups' combat books. Outside the binding sweep, which returns early while nothing is
    // bound. One bool read per tick while AiPlayerbot.ObservabilityRaids is 0.
    { HostPerf::Scope timer(HostPerf::ObservedRaids); BotCommands::UpdateObservedRaids(diff); }
    { HostPerf::Scope timer(HostPerf::PlayerConvenience); PlayerConvenience::Instance().Update(diff); }
    { HostPerf::Scope timer(HostPerf::RandomBot); RandomBotService::Instance().Update(diff); }
    { HostPerf::Scope timer(HostPerf::WalkTest); BotCommands::UpdateWalkTest(diff); } // the swarm walk test, when one was started by command
    { HostPerf::Scope timer(HostPerf::BotOrder); BotOrderService::Instance().Update(diff); } // `.bot make`, when an order runs
    // Issue #192: complete queued hire provisions, then sweep grace timers.
    { HostPerf::Scope timer(HostPerf::HireProvision); HireProvisionService::Instance().Update(diff); }
    { HostPerf::Scope timer(HostPerf::HireLifecycle); HireLifecycle::Instance().Update(diff); }
    { HostPerf::Scope timer(HostPerf::GuildOrders); GuildOrders::Update(diff); }
    { HostPerf::Scope timer(HostPerf::AhMarket); AhMarketService::Instance().Update(diff); }
    { HostPerf::Scope timer(HostPerf::AhBot); AhBotService::Instance().Update(diff); }
    { HostPerf::Scope timer(HostPerf::BattlegroundQueue); BattlegroundQueueService::Instance().Update(diff); }
    { HostPerf::Scope timer(HostPerf::Observability); ObservabilityEmitter::Instance().Update(diff); }
    // Item-leg skip (spec D7): first world tick after startup: the crash
    // ledger cleanup for bots already in the world.
    {
        HostPerf::Scope timer(HostPerf::Traces);
        BotCommands::CleanupRunGivenItemsTick();
        // Opt-in run trace (one atomic load per tick while no run is active).
        RunTraceService::Instance().Update(diff);
        // `.bot why`: the timeout, a traced bot leaving, strategy-change lines.
        WhyTraceService::Instance().Update(diff);
        // Decision capture: reaps the segment writers a finished capture left.
        DecisionCaptureService::Instance().Update();
    }

    // "BOTPERF host": the tick's total (the Gear / Lfg / LftFill adapters' time since the last tick folds in), and
    // every ~30 s the line.
    if (hostStartUs)
    {
        HostPerf::Window& window = HostPerf::Current();
        uint64_t const hostUs = HostPerf::NowUs() - hostStartUs;
        // C0a: keep this tick's parts; the next tick prints them if this one turns out slow.
        if (HostPerf::SlowOn())
        {
            HostPerf::SlowLine& last = HostPerf::LastSlow();
            last.tick = World::m_worldLoopCounter ? World::m_worldLoopCounter : 1;
            last.hostUs = hostUs;
            for (int i = 0; i < HostPerf::Count; ++i)
                last.itemUs[i] = window.tickUs[i];
            HostPerf::Slow().TakeInto(last);
        }
        window.EndTick(hostUs);
        static uint32 s_hostLineMs = 0;
        uint32 const nowMs = WorldTimer::getMSTime();
        if (!s_hostLineMs)
            s_hostLineMs = nowMs ? nowMs : 1;
        else if (WorldTimer::getMSTimeDiff(s_hostLineMs, nowMs) >= 30000)
        {
            // getFirstInstanceId's calls since the last line (any thread; capacity rank 2).
            static uint64_t s_firstInstanceCalls = 0;
            uint64_t const firstInstanceCalls = ai::FirstInstanceIdCalls().load(std::memory_order_relaxed);
            // The global locks' waits since the last line (capacity rank 4).
            LockWait::Snapshot const locks = LockWait::TakeWindow();
            // The safe-distance search's slowest call and its searches that found no point (wait for attack).
            SafeSpot::Window const safeSpot = SafeSpot::TakeWindow();
            // C1: spell actions that read their spell again (the bot's spell facts changed), and of those, ids that were 0.
            SpellEpoch::Window const spellEpoch = SpellEpoch::TakeWindow();
            // W-b: serial-only actions a parallel phase deferred to a serial turn (AiPlayerbot.SerialOnlyActions).
            auto const serialDeferred = ai::SerialOnly::TakeWindow();
            // R-cad C-0: wake-ups that cut a wait, by reason, and the average next-think delay per cadence bucket; then
            // the wait from a wake the scheduler saw to the turn that answered it.
            std::string const cadence = TortoiseBots::Cadence::TakeWindow() + TortoiseBots::Cadence::TakeWakeWait();
            // P7: the core's group map (ObjectMgr::m_GroupMap; RemoveMember at <= 2 members disbands but never deletes):
            // its size and its empty and one-member groups, read here on the world thread between turns.
            uint32 groups = 0, groupsEmpty = 0, groupsSolo = 0;
            for (auto it = sObjectMgr.GetGroupMapBegin(); it != sObjectMgr.GetGroupMapEnd(); ++it)
            {
                ++groups;
                uint32 const members = it->second ? it->second->GetMembersCount() : 0;
                groupsEmpty += members == 0 ? 1 : 0;
                groupsSolo += members == 1 ? 1 : 0;
            }
            TB_LOG_BASIC("TortoiseBots: %s firstInstanceCalls=%llu valuesWaits=%llu valuesWaitUs=%llu storageWaits=%llu "
                "storageWaitUs=%llu groups=%u groupsEmpty=%u groupsSolo=%u safeSpotSearchUs=%llu safeSpotNone=%llu "
                "castRefresh=%llu castIdZero=%llu serialDeferred=%llu %s",
                window.Line().c_str(),
                static_cast<unsigned long long>(firstInstanceCalls - s_firstInstanceCalls),
                static_cast<unsigned long long>(locks.valuesWaits), static_cast<unsigned long long>(locks.valuesWaitUs),
                static_cast<unsigned long long>(locks.storageWaits), static_cast<unsigned long long>(locks.storageWaitUs),
                groups, groupsEmpty, groupsSolo, static_cast<unsigned long long>(safeSpot.searchMaxUs),
                static_cast<unsigned long long>(safeSpot.none), static_cast<unsigned long long>(spellEpoch.refreshes),
                static_cast<unsigned long long>(spellEpoch.idZero),
                static_cast<unsigned long long>(serialDeferred.first), cadence.c_str());
            if (!serialDeferred.second.empty())
                TB_LOG_BASIC("TortoiseBots: %s", serialDeferred.second.c_str());
            TB_LOG_BASIC("TortoiseBots: %s", ShortWalk::TakeWindow().c_str());
            TB_LOG_BASIC("TortoiseBots: %s", BotActivityLeaseManager::Instance().TakePerfLine().c_str());
            TB_LOG_BASIC("TortoiseBots: %s", BotSlices::TakeLine().c_str());
            s_firstInstanceCalls = firstInstanceCalls;
            window.Reset();
            s_hostLineMs = nowMs ? nowMs : 1;
        }
    }
}

void BotHostAdapter::OnShutdown()
{
    // Before the core's final bank save, while the guild roster is loaded.
    GuildOrders::OpenBotBankTabForNextStart();
    BotLfgService::Instance().Shutdown();
    RunTraceService::Instance().Shutdown();
    WhyTraceService::Instance().Shutdown();
    DecisionCaptureService::Instance().Shutdown();
    ObservabilityEmitter::Instance().Shutdown();
    DashboardLauncher::Instance().Stop();
    BattlegroundQueueService::Instance().Shutdown();
    BotCommandQueue::Instance().Clear();
    BotCommands::ClearRemoteCommanders();
    BotCommands::ClearObservedRaids();
    BotPacketAdapter::ClearDeferredPackets();
    // After the bots are gone: aura-strip/cast hooks during session teardown
    // reopen nothing once nothing is left to log.
    BotManager::Instance().Shutdown();
    RandomBotService::Instance().Shutdown();
    ai::botdiag::BotActionLog::CloseAll();
    BotActivityLeaseManager::Instance().Clear();
    TB_LOG_BASIC("TortoiseBots: native module shutting down after %u world ticks", m_ticks);
}

} // namespace TortoiseBots

// AiPlayerbot.CrashDumps (T4.2's stop rule: "the analyst reads the dump before any retry"). The core writes no dump of
// its own and WER keeps none for mangosd.exe, so a crash left nothing to read. 1: at startup the process gets an
// unhandled-exception filter, a terminate handler and a SIGABRT handler; the first of them to run writes one minidump
// (every thread's stack and registers, thread names, the data segments and the memory the stacks point at) to
// <exe folder>\..\Crashes\mangosd_<date>_<time>_<pid>_tb.dmp, then the crash goes on as before (WER, the console).
// The read is dump-tools in the shared notes; the pool threads are named "T4 pool N". 0: none (default).
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>
#include <csignal>
#include <exception>

// dbghelp from System32 only (a plain load searches the exe folder first; dep/lib ships an old one), resolved at
// install: no import of dbghelp.lib.
using MiniDumpWriteDumpFn = BOOL(WINAPI*)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE, PMINIDUMP_EXCEPTION_INFORMATION,
    PMINIDUMP_USER_STREAM_INFORMATION, PMINIDUMP_CALLBACK_INFORMATION);

namespace
{
char g_crashDir[MAX_PATH] = {};
volatile LONG g_crashWritten = 0;
MiniDumpWriteDumpFn g_writeDump = nullptr;
std::terminate_handler g_oldTerminate = nullptr;

// Async-signal tolerant: no allocation, no locks of ours, Win32 calls only. Once per process.
void WriteCrashDump(EXCEPTION_POINTERS* info)
{
    if (!g_writeDump || InterlockedExchange(&g_crashWritten, 1) != 0)
        return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    char path[MAX_PATH * 2];
    _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\mangosd_%04u-%02u-%02u_%02u-%02u-%02u_%lu_tb.dmp", g_crashDir,
        t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, GetCurrentProcessId());
    HANDLE const file = CreateFileA(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return;
    MINIDUMP_EXCEPTION_INFORMATION exception;
    exception.ThreadId = GetCurrentThreadId();
    exception.ExceptionPointers = info;
    exception.ClientPointers = FALSE;
    MINIDUMP_TYPE const type = static_cast<MINIDUMP_TYPE>(MiniDumpWithThreadInfo | MiniDumpWithDataSegs |
        MiniDumpWithIndirectlyReferencedMemory | MiniDumpWithUnloadedModules | MiniDumpWithHandleData);
    g_writeDump(GetCurrentProcess(), GetCurrentProcessId(), file, type, info ? &exception : nullptr, nullptr,
        nullptr);
    CloseHandle(file);
    char note[MAX_PATH * 2 + 64];
    _snprintf_s(note, sizeof(note), _TRUNCATE, "TortoiseBots: crash dump written: %s (thread %lu)\n", path,
        GetCurrentThreadId());
    DWORD written = 0;
    WriteFile(GetStdHandle(STD_ERROR_HANDLE), note, static_cast<DWORD>(strlen(note)), &written, nullptr);
}

LONG WINAPI OnUnhandledException(EXCEPTION_POINTERS* info)
{
    WriteCrashDump(info);
    return EXCEPTION_CONTINUE_SEARCH;
}

// abort() (an assert, std::terminate's default) and an exception that leaves a pool thread (std::terminate): no
// exception record; the dump's crashing thread is the one in here, its stack below this frame.
void OnAbortSignal(int)
{
    WriteCrashDump(nullptr);
}

// A CRT invalid parameter goes to _invoke_watson and __fastfail, past the filter and SIGABRT: dump, then abort as the
// CRT would have ended it.
void OnInvalidParameter(wchar_t const*, wchar_t const*, wchar_t const*, unsigned, uintptr_t)
{
    WriteCrashDump(nullptr);
    std::abort();
}

void OnTerminate()
{
    WriteCrashDump(nullptr);
    if (g_oldTerminate)
        g_oldTerminate();
    std::abort();
}
}

namespace TortoiseBots
{
void InstallCrashDumps()
{
    std::string value;
    for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries("CrashDumps"))
        if (entry.first == "AiPlayerbot.CrashDumps")
            value = entry.second;
    if (value.empty())
        value = sConfig.GetStringDefault("AiPlayerbot.CrashDumps", "0");
    if (value.empty() || std::atoi(value.c_str()) == 0)
    {
        TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.CrashDumps: off");
        return;
    }
    char exe[MAX_PATH] = {};
    DWORD const n = GetModuleFileNameA(nullptr, exe, MAX_PATH);
    std::string dir(exe, n);
    std::size_t const slash = dir.find_last_of("\\/");
    dir = slash == std::string::npos ? std::string(".") : dir.substr(0, slash);
    dir += "\\..\\Crashes";
    CreateDirectoryA(dir.c_str(), nullptr);
    char full[MAX_PATH] = {};
    if (!GetFullPathNameA(dir.c_str(), MAX_PATH, full, nullptr))
        strncpy_s(full, dir.c_str(), _TRUNCATE);
    strncpy_s(g_crashDir, full, _TRUNCATE);
    // dbghelp loaded now, from System32: a crash must not be the first to load it.
    HMODULE const dbghelp = LoadLibraryExA("dbghelp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    g_writeDump = dbghelp ? reinterpret_cast<MiniDumpWriteDumpFn>(GetProcAddress(dbghelp, "MiniDumpWriteDump")) : nullptr;
    if (!g_writeDump)
    {
        TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.CrashDumps: on, but no MiniDumpWriteDump in System32 "
            "dbghelp.dll: no dumps");
        return;
    }
    SetUnhandledExceptionFilter(OnUnhandledException);
    _set_invalid_parameter_handler(OnInvalidParameter);
    g_oldTerminate = std::set_terminate(OnTerminate);
    std::signal(SIGABRT, OnAbortSignal);
    TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.CrashDumps: on (a crash writes one minidump to %s)",
        g_crashDir);
}

// The calling thread's name for a dump (the analyst's R128 dump had no ThreadNames stream: the core's thread_name uses
// the old debugger exception, which only a live debugger sees). SetThreadDescription (Windows 10 1607+, resolved at
// run time) is what dbghelp writes into a minidump's ThreadNames stream; no MINIDUMP_TYPE flag is needed. Returns
// the thread id, for the log.
uint32_t NameThreadForDumps(const char* name)
{
    using SetThreadDescriptionFn = HRESULT(WINAPI*)(HANDLE, PCWSTR);
    static SetThreadDescriptionFn const setDescription = reinterpret_cast<SetThreadDescriptionFn>(
        GetProcAddress(GetModuleHandleA("kernel32.dll"), "SetThreadDescription"));
    if (setDescription && name)
    {
        wchar_t wide[64] = {};
        MultiByteToWideChar(CP_UTF8, 0, name, -1, wide, 63);
        setDescription(GetCurrentThread(), wide);
    }
    return static_cast<uint32_t>(GetCurrentThreadId());
}
} // namespace TortoiseBots
#else
namespace TortoiseBots
{
void InstallCrashDumps()
{
}

uint32_t NameThreadForDumps(const char*)
{
    return 0;
}
} // namespace TortoiseBots
#endif
