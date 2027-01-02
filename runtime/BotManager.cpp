#include "../ai/playerbot/GroupMembers.h"
#include "BotManager.h"
#include "OwnerCache.h"
#include "../ai/playerbot/policy/rpg/GroupHygienePolicy.h"
#include "AbandonedInstancePolicy.h"
#include "BotActivityLease.h"
#include "BotOverrides.h"
#include "BotGuidKey.h"
#include "PlayerBotClassification.h"
#include "HunterPetPolicy.h"
#include "PetSpawnPolicy.h"
#include "ProfessionGrantPolicy.h"
#include "HireLifecycle.h"
#include "GuildOrderPoolPolicy.h"
#include "GuildOrderStore.h"
#include "LineageStore.h"
#include "ClaimLifecycle.h"
#include "AltBotService.h"
#include "DowntimeService.h"
#include "PassingBuffsService.h"
#include "TownDuelService.h"
#include "OpenGroupService.h"
#include "EventHelpService.h"
#include "PlayerbotAIAdapter.h"
#include "PlayerbotAIStorage.h"
#include "RandomBotAccountRegistry.h"
#include "AhBotSellerAccount.h"
#include "StartZoneBalance.h"
#include "GearSeedingGuard.h"
#include "policy/provision/GearBlacklistPolicy.h"
#include "policy/pvp/WorldPvpSeekPolicy.h"
#include "../ai/playerbot/PlayerbotAI.h"
#include "../ai/playerbot/BotActionLog.h"
#include "../ai/playerbot/TurnProfile.h"
#include "WorldTurnPerf.h"
#include "T5Audit.h"
#include "GraphCacheLock.h"
#include "AsyncMovePlanPolicy.h"
#include "Maps/MoveMap.h"
#include "Maps/NavMeshSwap.h"
#include "../ai/playerbot/TakerReachabilityCache.h"
#include "WorldBalance.h"
#include "NearPerf.h"
#include "PopulationCensus.h"
#include "PopulationDirector.h"
#include "OpenTowns.h"
#include "TownCrowd.h"
#include "TestAnchor.h"
#include "WalkTestQuietPolicy.h"
#include "TravelHostileTown.h"
#include "../ai/playerbot/TravelNode.h"
#include "../ai/playerbot/TaxiRouteGuard.h"
#include "Cadence.h"
#include "../ai/playerbot/RunTuningConfig.h"
#include <array>
#include <cstring>
#include "HostPerf.h"
#include "BotSlices.h"
#include "CombatQueuePerf.h"
#include "BandWaitProof.h"
#include "TurnKind.h"
#include "StandingTurns.h"
#include "../host/WorldTurnPerfAdapter.h"
#include "GridDefines.h"
#include "ThinkPool.h"
#include "NearTeleportLoopPolicy.h"
#include "Transports/Transport.h"
#include "Spells/SpellAuras.h"
#include "../ai/playerbot/TravelAreaLevelFreeze.h"
#include "../ai/playerbot/strategy/actions/ChooseTravelTargetAction.h"
#include "../ai/playerbot/strategy/actions/MovementActions.h"
#include "../ai/playerbot/strategy/actions/CheckMountStateAction.h"
#include "../ai/playerbot/strategy/actions/TravelJump.h"
#include "../ai/playerbot/RandomBotFacade.h"
#include "../ai/playerbot/policy/rpg/ZoneMigratePolicy.h"
#include "../ai/playerbot/PlayerbotFactory.h"
#include "../host/BotSessionAdapter.h"
#include "../commands/BotCommands.h"
// pi-lens-ignore: clang:pp_file_not_found
#include "WorldSession.h"
// pi-lens-ignore: clang:pp_file_not_found
#include "ObjectAccessor.h"
// pi-lens-ignore: clang:pp_file_not_found
#include "Player.h"
// pi-lens-ignore: clang:pp_file_not_found
#include "Log.h"
#include "MapManager.h"
// pi-lens-ignore: clang:pp_file_not_found
#include "World.h"
#include "Timer.h"
// pi-lens-ignore: clang:pp_file_not_found
#include "ObjectMgr.h"
#include "AccountMgr.h"
#include "WorldPacket.h"
#include "Chat.h"
#include "Group/Group.h"
#include "Guild/Guild.h"
#include "Guild/GuildMgr.h"
#include "Maps/GridMap.h"
#include "Map.h"
#include "../commands/BotCommands.h"
#include "../ai/playerbot/PlayerbotAIConfig.h"
#include "../ai/playerbot/TravelMgr.h"
#include "../ai/playerbot/TravelRepickPolicy.h"
#include "../ai/playerbot/WorldPosition.h"
#include "../ai/playerbot/strategy/values/TravelValues.h"
#include "../ai/playerbot/strategy/values/PossibleTargetsValue.h"
#include "../ai/playerbot/LowbieGraveyardPolicy.h"
// Full Corpse type for SweepDeadBots (IsWithinDistInMap on the reclaim check).
#include "Objects/Corpse.h"
#include "Pet.h"
#include "Database/DatabaseEnv.h"
#include "Database/DBCStores.h"
#include "../host/ModuleLog.h"

#include <algorithm>
#include <mutex>
#include <fstream>
#include <cmath>
#include <chrono>
#include <ctime>
#include <map>
#include <set>
#include <tuple>
#include "MapNoAssert.h"
#include "RunReleaseHold.h"
#include "T4ParallelAudit.h"
#include "LockWaitStats.h"
#include "T4WorkerPool.h"
#include "MeleeFlankProbeGlue.h" // melee flank probe (temporary)
#include "DeathRecapGlue.h"
#include "BotParkPolicy.h"
#include "FarParkPolicy.h"
#include "AirArrivalPolicy.h"
#include "ArrivalSpots.h"
#include "EmptyTown.h"
#include "NearStay.h"
#include "ServiceTrip.h"
#include "TownVisitLog.h"
#include "JumpFloor.h"
#include "../ai/playerbot/policy/travel/TurnDeadlinePolicy.h"
#include "../ai/playerbot/policy/travel/MoveLegPolicy.h"
#include "../ai/playerbot/policy/rpg/CheapLookupsPolicy.h"
#include "../ai/playerbot/policy/engine/ActionPickPolicy.h"
#include "../ai/playerbot/policy/travel/RouteReachPolicy.h"
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <memory>
#include <optional>

namespace ai
{
void WarmRealPlayerGuids(); // PlayerbotAI.cpp
}

// Core Map.cpp (K-2, core ca24969f4): this character keeps only its own cell updating while asleep far away.
void SetPlayerCellSleep(uint32 guidLow, bool asleep);
// Core Map.cpp (K-5, MapUpdate.HeadlessCombatReach): each test anchor (index 0-7) counts as a
// real player for the combat reach.
void SetCellAnchorSpot(uint32 index, uint32 mapId, float x, float y);

namespace TortoiseBots {
// host/BotHostAdapter.cpp: the calling thread's name for a minidump (SetThreadDescription); its thread id.
uint32_t NameThreadForDumps(const char* name);

// TravelHostileTown.h: AiPlayerbot.TravelAvoidHostileTown, read once.
uint32_t TravelHostileTown::Mode()
{
    static uint32_t const mode = []()  // T4: read-only (magic static)
    {
        std::string value;
        for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries("TravelAvoidHostileTown"))
            if (entry.first == "AiPlayerbot.TravelAvoidHostileTown")
                value = entry.second;
        if (value.empty())
            value = sConfig.GetStringDefault("AiPlayerbot.TravelAvoidHostileTown", "0");
        int const v = std::atoi(value.c_str());
        uint32_t const m = v >= 2 ? 2u : v == 1 ? 1u : 0u;
        TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.TravelAvoidHostileTown: %u (H-2: travel and rpg picks refuse "
            "guarded towns: 1 enemy faction, 2 also neutral)", m);
        return m;
    }();
    return mode;
}

bool TravelHostileTown::BruiserByReputation()
{
    static bool const on = []()  // T4: read-only (magic static)
    {
        std::string value;
        for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries("BruiserByReputation"))
            if (entry.first == "AiPlayerbot.BruiserByReputation")
                value = entry.second;
        if (value.empty())
            value = sConfig.GetStringDefault("AiPlayerbot.BruiserByReputation", "0");
        bool const v = std::atoi(value.c_str()) != 0;
        TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.BruiserByReputation: %u (H-2: neutral-town bruisers count "
            "only against bots Hostile with the town)", v ? 1u : 0u);
        return v;
    }();
    return on;
}

// TestAnchor.h: AiPlayerbot.TestAnchor, read once. Diag (planner 2026-12-19, LOD acceptance item 5, "arrival burst
// cost under LOD"; also moves the director's demand): AiPlayerbot.TestAnchorHop = "<map> <x> <y> <z>" and
// AiPlayerbot.TestAnchorHopMin (default 0 = off): the anchor alternates between the two spots every N minutes
// (TestAnchorHopTick, world thread), logging "anchor hop to <n>: map= zone= x= y= z=" so a reader takes the minute
// after each hop. Both spots are read once and never change; readers on any thread get one of the two by an atomic.
// AiPlayerbot.TestAnchorList (read once) puts several anchors in the single one's place, and TestAnchorListHop (live)
// is their hop; without the list nothing here logs or acts for it.
namespace {
struct AnchorSet
{
    std::vector<TestAnchor::Entry> anchors; // the list, or the single anchor with no name
    bool listed = false;
    uint32_t hopMs = 0; // TestAnchorHopMin, 0: no hop
};
std::string ReadAnchorSetting(char const* key, char const* name, char const* fallback)
{
    std::string value;
    for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries(key))
        if (entry.first == name)
            value = entry.second;
    if (value.empty())
        value = sConfig.GetStringDefault(name, fallback);
    return value;
}
AnchorSet const& ReadAnchors()
{
    static AnchorSet const set = []()  // T4: read-only (magic static)
    {
        AnchorSet read;
        std::string const listText = ReadAnchorSetting("TestAnchorList", "AiPlayerbot.TestAnchorList", "");
        if (!listText.empty())
        {
            TestAnchor::List list = TestAnchor::ParseList(listText);
            if (list.error.empty())
            {
                std::string own;
                for (TestAnchor::Entry const& entry : list.entries)
                    if (entry.hopMin)
                        own += (own.empty() ? "" : ",") + entry.name + ":" + std::to_string(entry.hopMin);
                TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.TestAnchorList: %u anchors (TestAnchor and "
                    "TestAnchorHop are not used) ownHopMin=%s", static_cast<uint32_t>(list.entries.size()),
                    own.empty() ? "-" : own.c_str());
                read.anchors = std::move(list.entries);
                read.listed = true;
                for (size_t i = 0; i < read.anchors.size(); ++i)
                    ::SetCellAnchorSpot(static_cast<uint32_t>(i), read.anchors[i].spot[0].map, read.anchors[i].spot[0].x,
                        read.anchors[i].spot[0].y);
                return read;
            }
            TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.TestAnchorList: off, the whole list (%s)", list.error.c_str());
        }
        TestAnchor::Entry single;
        std::string const home = ReadAnchorSetting("TestAnchor", "AiPlayerbot.TestAnchor", "");
        single.spot[0] = TestAnchor::Parse(home);
        TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.TestAnchor: %s", single.spot[0].on ? home.c_str() : "off");
        std::string const hop = ReadAnchorSetting("TestAnchorHop", "AiPlayerbot.TestAnchorHop", "");
        long const minutes = std::atol(ReadAnchorSetting("TestAnchorHopMin", "AiPlayerbot.TestAnchorHopMin", "0").c_str());
        single.spot[1] = TestAnchor::Parse(hop);
        if (single.spot[0].on && single.spot[1].on && minutes > 0)
            read.hopMs = static_cast<uint32_t>(std::min<long>(minutes, 24 * 60)) * 60u * 1000u;
        else
            single.spot[1] = single.spot[0];
        TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.TestAnchorHop: %s every %u min (diag: arrival burst)",
            read.hopMs ? hop.c_str() : "off", read.hopMs / 60000u);
        if (single.spot[0].on)
        {
            ::SetCellAnchorSpot(0, single.spot[0].map, single.spot[0].x, single.spot[0].y); // K-5: core reach rule (no-op at 0)
            read.anchors.push_back(single);
        }
        return read;
    }();
    return set;
}
// Per anchor: its current spot (0 home, 1 hop); written on the world thread only.
std::atomic<uint8_t> s_anchorAt[TestAnchor::kMaxAnchors] = {};
uint32_t s_anchorHopMs = 0;                                  // the single anchor's last hop (world thread)
TestAnchor::HopClock s_anchorClock[TestAnchor::kMaxAnchors]; // the listed anchors' (world thread)

// In the MNEAR lines and the census.
std::string AnchorLabel(uint32_t index)
{
    AnchorSet const& set = ReadAnchors();
    return set.listed && index < set.anchors.size() ? "anchor-" + set.anchors[index].name : "anchor";
}
} // namespace

namespace { std::atomic<bool> s_anchorsAsleep{false}; } // TestAnchor::Sleep
uint32_t TestAnchor::Count()
{
    return s_anchorsAsleep.load(std::memory_order_relaxed) ? 0 : static_cast<uint32_t>(ReadAnchors().anchors.size());
}
void TestAnchor::Sleep(bool asleep)
{
    s_anchorsAsleep.store(asleep, std::memory_order_relaxed);
}
TestAnchor::Spot const& TestAnchor::Get(uint32_t index)
{
    return ReadAnchors().anchors[index].spot[s_anchorAt[index].load(std::memory_order_acquire) & 1u];
}

namespace {
// AiPlayerbot.PoolRunBotsFirst (default 0): bots bound to an active dungeon run
// go first in the pool's turn queue (BotTurnScheduler.h OrderDueTurns). Read
// like the run leader's switches (FindConfigEntries, else sConfig; no
// PlayerbotAIConfig member), again every 10 s so a conf reload takes.
// AiPlayerbot.NearTeleportLoopBreak (default 0; NearTeleportLoopPolicy.h): a bot whose near teleports keep landing
// on its own spot (R105: 15 min, 8 acks a second) has what could re-arm them cleared. The loop's line is written
// either way.
static bool NearTeleportLoopBreakOn()
{
    static uint32_t readAt = 0;
    static bool on = false;
    uint32_t const now = WorldTimer::getMSTime();
    if (readAt && WorldTimer::getMSTimeDiff(readAt, now) < 10000)
        return on;
    readAt = now ? now : 1;
    std::string value;
    for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries("NearTeleportLoopBreak"))
        if (entry.first == "AiPlayerbot.NearTeleportLoopBreak")
            value = entry.second;
    if (value.empty())
        value = sConfig.GetStringDefault("AiPlayerbot.NearTeleportLoopBreak", "0");
    on = !value.empty() && std::atoi(value.c_str()) != 0;
    return on;
}

// AiPlayerbot.PoolRunBotsAwake (default 0; BotTurnScheduler.h RunBotStaysAwake): a bot bound to an active run never
// gets the Passive turn cap. Read like the other pool switches, again every 10 s.
static bool PoolRunBotsAwakeOn()
{
    static uint32_t readAt = 0;
    static bool on = false;
    uint32_t const now = WorldTimer::getMSTime();
    if (readAt && WorldTimer::getMSTimeDiff(readAt, now) < 10000)
        return on;
    readAt = now ? now : 1;
    std::string value;
    for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries("PoolRunBotsAwake"))
        if (entry.first == "AiPlayerbot.PoolRunBotsAwake")
            value = entry.second;
    if (value.empty())
        value = sConfig.GetStringDefault("AiPlayerbot.PoolRunBotsAwake", "0");
    on = !value.empty() && std::atoi(value.c_str()) != 0;
    return on;
}

// The switch's minute line: passive verdicts of run-bound bots kept at the Normal cap, and the last such bot.
struct RunAwakePerf
{
    uint32_t kept = 0;
    std::string lastName;
    uint32_t lineMs = 0;
};
static RunAwakePerf s_runAwake;

// Per bot (registry key), the run of near acks on its own spot. World thread only (UpdateBots' bot visits).
static std::unordered_map<uint32_t, TortoiseBots::NearTeleportLoop::State>& NearTeleportLoops()
{
    // T4: world-thread (no bot-turn call chain; queued chat commands force a serial turn, b16c0113f)
    T4_WORLD_THREAD_ONLY("BotManager.cpp"); // T5-W W2 (race-hunt 9): the thread-role check
    static std::unordered_map<uint32_t, TortoiseBots::NearTeleportLoop::State> loops;
    return loops;
}

// A reported loop: one line with what could be re-arming the teleport, and with the break on, those cleared: a
// transport pointer the bot is not riding (the AI's off-transport branch near-teleports it to its own spot and the
// core keeps the pointer when the bot is not in the passenger set), the AI's walk path (a minimal-move hop) and
// the motion.
static void ReportNearTeleportLoop(::Player* p, PlayerbotAI* ai, TortoiseBots::NearTeleportLoop::State const& loop,
    uint32_t acks, uint32_t nowMs)
{
    bool const breakOn = NearTeleportLoopBreakOn();
    if (!TortoiseBots::NearTeleportLoop::LogLoop(loop.loops, breakOn))
        return;
    auto* transport = p->GetTransport();
    uint32_t pathSteps = 0;
    bool hopSet = false;
    if (ai)
    {
        ai::LastMovement& last = ai->GetAiObjectContext()->GetValue<ai::LastMovement&>("last movement")->Get();
        pathSteps = static_cast<uint32_t>(last.lastPath.GetPath().size());
        hopSet = last.lastHopSet;
    }
    uint32_t const motion = static_cast<uint32_t>(p->GetMotionMaster()->GetCurrentMovementGeneratorType());
    // wow's lead (the core): 8 acks a second is the player-update rate, so the re-arm may run inside Player::Update
    // (Unit::Update: a spell or an aura with a teleport effect, a motion generator, the player AI). Name those.
    ::Spell const* const generic = p->GetCurrentSpell(CURRENT_GENERIC_SPELL);
    ::Spell const* const channeled = p->GetCurrentSpell(CURRENT_CHANNELED_SPELL);
    uint32_t const genericId = generic && generic->m_spellInfo ? generic->m_spellInfo->Id : 0;
    uint32_t const channeledId = channeled && channeled->m_spellInfo ? channeled->m_spellInfo->Id : 0;
    uint32_t teleportAura = 0;
    for (auto const& held : p->GetSpellAuraHolderMap())
    {
        SpellEntry const* const proto = held.second ? held.second->GetSpellProto() : nullptr;
        for (uint32_t i = 0; proto && !teleportAura && i < MAX_EFFECT_INDEX; ++i)
            if (proto->Effect[i] == SPELL_EFFECT_TELEPORT_UNITS)
                teleportAura = proto->Id;
    }
    bool const playerAi = p->AI() != nullptr;
    if (breakOn)
    {
        if (transport)
        {
            transport->RemovePassenger(p);
            p->SetTransport(nullptr);
        }
        p->m_movementInfo.RemoveMovementFlag(MOVEFLAG_ONTRANSPORT);
        p->m_movementInfo.ClearTransportData();
        if (ai)
            ai->GetAiObjectContext()->GetValue<ai::LastMovement&>("last movement")->Get().clear();
        p->GetMotionMaster()->Clear();
        p->StopMoving();
    }
    TB_LOG_BASIC("TortoiseBots: near teleport loop: %s acked %u near teleports to its own spot (%.1f %.1f %.1f map %u) "
        "in %u ms (loop %u, %u acks in all); transport %u (entry %u), self mover %u, charmed %u, "
        "motion %u, walk path %u steps, hop set %u, combat %u, alive %u, spell %u, channel %u, teleport aura %u, "
        "player ai %u: %s",
        p->GetName(), TortoiseBots::NearTeleportLoop::kLoopAcks, loop.x, loop.y, loop.z, p->GetMapId(),
        nowMs - loop.firstMs, loop.loops, acks, transport ? 1u : 0u, transport ? transport->GetEntry() : 0u,
        p->IsSelfMover() ? 1u : 0u, p->GetCharmerGuid().IsEmpty() ? 0u : 1u, motion, pathSteps,
        hopSet ? 1u : 0u, p->IsInCombat() ? 1u : 0u, p->IsAlive() ? 1u : 0u, genericId, channeledId, teleportAura,
        playerAi ? 1u : 0u,
        breakOn ? "cleared (transport, walk path, motion)" : "left as is (AiPlayerbot.NearTeleportLoopBreak 0)");
}

bool PoolRunBotsFirstOn()
{
    static uint32_t readAt = 0;
    static bool on = false;
    uint32_t const now = WorldTimer::getMSTime();
    if (readAt && WorldTimer::getMSTimeDiff(readAt, now) < 10000)
        return on;
    readAt = now ? now : 1;
    std::string value;
    for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries("PoolRunBotsFirst"))
        if (entry.first == "AiPlayerbot.PoolRunBotsFirst")
            value = entry.second;
    if (value.empty())
        value = sConfig.GetStringDefault("AiPlayerbot.PoolRunBotsFirst", "0");
    bool const next = !value.empty() && std::atoi(value.c_str()) != 0;
    static bool logged = false;
    if (!logged || next != on)
        TB_LOG_BASIC("TortoiseBots: pool run bots first: %s", next ? "on (run-bound bots go first in the turn queue)" : "off");
    logged = true;
    on = next;
    return on;
}

// BOTPERF runFirst window (only counted with the switch on): run-bound turns
// served and their lateness, run-bound due turns the budget left unserved.
struct RunFirstPerf
{
    uint32_t served = 0;
    uint64_t lateMsSum = 0;
    uint32_t lateMsMax = 0;
    uint32_t unserved = 0;
    uint32_t starvedServed = 0;
};
RunFirstPerf s_runFirstPerf;

// T5.0, AiPlayerbot.BotPerfWorld (default 0; read once at the first pass, restart to change): the "BOTPERF world" line,
// world (non-instanced map) bot turns by continent and MTCells band (WorldTurnPerf.h). Measurement only.
bool BotPerfWorldOn()
{
    static bool const on = []()
    {
        std::string value;
        for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries("BotPerfWorld"))
            if (entry.first == "AiPlayerbot.BotPerfWorld")
                value = entry.second;
        if (value.empty())
            value = sConfig.GetStringDefault("AiPlayerbot.BotPerfWorld", "0");
        bool const read = !value.empty() && std::atoi(value.c_str()) != 0;
        TB_LOG_BASIC("TortoiseBots: BOTPERF world line (AiPlayerbot.BotPerfWorld): %s", read ? "on" : "off");
        return read;
    }();
    return on;
}
// Continent balance (WorldBalance.h), AiPlayerbot.WorldBalance (default 0; read once at the first use, restart to
// change): the level-fitting teleport picker weights the continent against its share of world bots.
bool WorldBalanceOn()
{
    static bool const on = []()  // T4: read-only (magic static)
    {
        std::string value;
        for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries("WorldBalance"))
            if (entry.first == "AiPlayerbot.WorldBalance")
                value = entry.second;
        if (value.empty())
            value = sConfig.GetStringDefault("AiPlayerbot.WorldBalance", "0");
        bool const read = !value.empty() && std::atoi(value.c_str()) != 0;
        TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.WorldBalance: %s (the level-fitting teleport weights the "
            "continent against its share of world bots)", read ? "1" : "0");
        return read;
    }();
    return on;
}
TortoiseBots::WorldTurnPerf::Window s_worldPerf;
// ... and the zone sample, once a minute (planner, T5.2's zone variant): its window and when it was taken.
TortoiseBots::WorldTurnPerf::ZoneWindow s_zoneWindow;
uint32_t s_zoneSampleMs = 0;
// "BOTPERF kinds" (on the BOTPERF host switch): each due turn's kind, set at the scan and read when it is served.
TortoiseBots::TurnKinds::Window s_turnKinds;
std::unordered_map<uint32_t, uint8_t> s_turnKindOf;
// "STANDING" and "STANDPROF" (StandingTurns.h): what the standing turns did, and their own turn profile.
TortoiseBots::StandingTurns::Window s_standingTurns;
TortoiseBots::StandingTurns::Profile s_standingProfile;
// What a standing turn is compared with afterwards. The route count is global: read only outside a parallel phase.
struct StandingBefore
{
    ai::TravelStatus trip = ai::TravelStatus::TRAVEL_STATUS_NONE;
    uint64_t visit = 0;
    uint32_t routes = 0;
    uint64_t planLaunchedUs = 0; // the plan in the bot's slot (0 = none) and how often a turn found it not ready
    uint32_t planWaits = 0;
};
StandingBefore StandingSpot(PlayerbotAI* ai)
{
    StandingBefore spot;
    auto* const context = ai ? ai->GetAiObjectContext() : nullptr;
    if (!context)
        return spot;
    if (ai::TravelTarget* const target = context->GetValue<ai::TravelTarget*>("travel target")->Get())
        spot.trip = target->GetStatus();
    spot.visit = context->GetValue<ai::GuidPosition>("rpg target")->Get().GetRawValue();
    if (auto const& plan = context->GetValue<ai::LastMovement&>("last movement")->Get().asyncPlan)
    {
        spot.planLaunchedUs = plan->launchedUs;
        spot.planWaits = plan->waitTurns;
    }
    if (!T4::InParallelBotPhase())
        spot.routes = ai::MovementAction::routeRebuildCount.load(std::memory_order_relaxed);
    return spot;
}
TortoiseBots::StandingTurns::Did StandingDid(StandingBefore const& before, StandingBefore const& after,
    ::Player const* bot, TortoiseBots::Cadence::TurnOutcome outcome, bool cut)
{
    TortoiseBots::StandingTurns::Facts facts;
    facts.inWorld = bot != nullptr;
    if (bot)
    {
        facts.fighting = bot->IsInCombat() || bot->GetVictim();
        facts.moving = bot->IsMoving();
        facts.casting = bot->IsNonMeleeSpellCasted(false);
    }
    facts.cut = cut;
    facts.routePlanned = after.routes != before.routes;
    facts.routeLaunched = after.planLaunchedUs && after.planLaunchedUs != before.planLaunchedUs;
    // Not "a plan is in the slot": a finished one that no move asks for any more stays there.
    facts.routePending = after.planLaunchedUs == before.planLaunchedUs && after.planWaits > before.planWaits;
    facts.tripChanged = after.trip != before.trip;
    facts.tripWasOpen = before.trip == ai::TravelStatus::TRAVEL_STATUS_READY ||
        before.trip == ai::TravelStatus::TRAVEL_STATUS_TRAVEL;
    facts.tripSearching = after.trip == ai::TravelStatus::TRAVEL_STATUS_PREPARE;
    facts.tripOpen = facts.tripSearching || after.trip == ai::TravelStatus::TRAVEL_STATUS_READY ||
        after.trip == ai::TravelStatus::TRAVEL_STATUS_TRAVEL;
    facts.visitChosen = after.visit && after.visit != before.visit;
    facts.thought = outcome == TortoiseBots::Cadence::TurnThought;
    facts.busy = outcome == TortoiseBots::Cadence::TurnBusy;
    return TortoiseBots::StandingTurns::DidOf(facts);
}
// C3 "BOTPERF bandWait" (on the BOTPERF host switch): per band (near / run / far), the latest served turn as a multiple
// of its situation cap, and the bots still due at pass end. World thread only (noteTurn and the pass end).
TortoiseBots::BandWait::Proof s_bandWait;

// M-near (NearPerf.h), AiPlayerbot.BotPerfNear (default 0; read once, restart to change): the "MNEAR" line per real
// player, once a minute. Measurement only.
bool BotPerfNearOn()
{
    static bool const on = []()  // T4: read-only (magic static)
    {
        std::string value;
        for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries("BotPerfNear"))
            if (entry.first == "AiPlayerbot.BotPerfNear")
                value = entry.second;
        if (value.empty())
            value = sConfig.GetStringDefault("AiPlayerbot.BotPerfNear", "0");
        bool const read = !value.empty() && std::atoi(value.c_str()) != 0;
        TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.BotPerfNear: %s (MNEAR line per real player)", read ? "on" : "off");
        return read;
    }();
    return on;
}
// AiPlayerbot.PerfNearYd (default 0 = unset; read once): when set, the BOTPERF near/far split and M-near's radius.
// Unset keeps BOTPERF's split as it was (PoolNearPlayerYd, else 80; comparable with R124-R137, wow) and M-near at 250.
float PerfNearYd()
{
    static float const yd = []()  // T4: read-only (magic static)
    {
        std::string value;
        for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries("PerfNearYd"))
            if (entry.first == "AiPlayerbot.PerfNearYd")
                value = entry.second;
        if (value.empty())
            value = sConfig.GetStringDefault("AiPlayerbot.PerfNearYd", "0");
        long const v = std::atol(value.c_str());
        float const read = v > 0 ? static_cast<float>(v) : 0.0f;
        TB_LOG_BASIC("TortoiseBots: AiPlayerbot.PerfNearYd: %.0f yd (0: BOTPERF split as before, MNEAR at %u)", read,
            TortoiseBots::NearPerf::kDefaultNearYd);
        return read;
    }();
    return yd;
}
TortoiseBots::NearPerf::Window s_nearPerf;
// M-near ring entry (world thread): bot guid low -> when it came within the ring of its player (NearPerf::NearLateMs)
// and the last pool scan that found it there; erased when a scan finds it out of the ring, and at the minute line
// when the last scan did not find it (logged out, left the world).
struct MnearRing
{
    uint32_t sinceMs = 0;
    uint32_t scan = 0;
};
std::unordered_map<uint32_t, MnearRing> s_mnearSinceMs;
uint32_t s_mnearScan = 0; // the pool scan count (world thread)
// Director phase 0 (PopulationCensus.h), AiPlayerbot.LivingCensusLogMinutes (default 0 = off; read once): the census
// lines every N minutes. Read-only.
uint32_t LivingCensusLogMinutes()
{
    static uint32_t const minutes = []()  // T4: read-only (magic static)
    {
        std::string value;
        for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries("LivingCensusLogMinutes"))
            if (entry.first == "AiPlayerbot.LivingCensusLogMinutes")
                value = entry.second;
        if (value.empty())
            value = sConfig.GetStringDefault("AiPlayerbot.LivingCensusLogMinutes", "0");
        long const v = std::atol(value.c_str());
        uint32_t const read = v > 0 ? static_cast<uint32_t>(v) : 0u;
        TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.LivingCensusLogMinutes: %u (0 = off; census lines)", read);
        return read;
    }();
    return minutes;
}
// The test anchors' zones (TestAnchor.h), per spot, read from the position on first use (world thread); 0 = not yet.
uint32_t s_anchorZones[TortoiseBots::TestAnchor::kMaxAnchors][2] = {};
uint32_t s_anchorAreas[TortoiseBots::TestAnchor::kMaxAnchors][2] = {}; // T4: world-thread (set with the zones)
uint32_t TestAnchorZone(uint32_t index)
{
    AnchorSet const& set = ReadAnchors();
    if (index >= set.anchors.size())
        return 0;
    TortoiseBots::TestAnchor::Spot const& anchor = TortoiseBots::TestAnchor::Get(index);
    uint8_t const at = s_anchorAt[index].load(std::memory_order_relaxed) & 1u;
    uint32_t& s_anchorZone = s_anchorZones[index][at];
    if (!s_anchorZone)
    {
        AreaTableEntry const* const area = ai::WorldPosition(anchor.map, anchor.x, anchor.y, anchor.z).GetArea();
        s_anchorZone = area ? (area->ZoneId ? area->ZoneId : area->Id) : 0;
        s_anchorAreas[index][at] = area ? area->Id : 0;
        // Cells: the anchor is no object on the map, so it keeps no cells active the way a real player does
        // (CellUpdateReach); bots standing near it are players and keep their own (planner's condition 1, logged).
        // A listed anchor has one start line, for its city; the hop line gives the town's zone.
        if (!set.listed || !at)
            TB_LOG_BASIC("TortoiseBots: test anchor on: map=%u zone=%u x=%.1f y=%.1f z=%.1f (cells around the anchor not "
                "counted: no pseudo-player; nearby bots keep their own cells active)%s%s", anchor.map, s_anchorZone,
                anchor.x, anchor.y, anchor.z, set.listed ? " name=" : "", set.anchors[index].name.c_str());
        if (!s_anchorZone)
            s_anchorZone = 0xFFFFFFFFu; // no area there: logged once, no zone (no director demand)
    }
    return s_anchorZone == 0xFFFFFFFFu ? 0 : s_anchorZone;
}
// The area it stands in, 0: none (world thread).
uint32_t TestAnchorArea(uint32_t index)
{
    return TestAnchorZone(index) ? s_anchorAreas[index][s_anchorAt[index].load(std::memory_order_relaxed) & 1u] : 0;
}
// The anchor moves to its other spot (world thread).
void HopTestAnchor(uint32_t index)
{
    AnchorSet const& set = ReadAnchors();
    uint8_t const to = static_cast<uint8_t>((s_anchorAt[index].load(std::memory_order_relaxed) ^ 1u) & 1u);
    s_anchorAt[index].store(to, std::memory_order_release);
    TortoiseBots::TestAnchor::Spot const& spot = set.anchors[index].spot[to];
    TB_LOG_BASIC("TortoiseBots: anchor hop to %u: map=%u zone=%u x=%.1f y=%.1f z=%.1f%s%s", static_cast<uint32_t>(to),
        spot.map, TestAnchorZone(index), spot.x, spot.y, spot.z, set.listed ? " name=" : "", set.anchors[index].name.c_str());
    ::SetCellAnchorSpot(index, spot.map, spot.x, spot.y); // K-5: the core's reach rule follows the hop
}
// AiPlayerbot.TestAnchorListHop (default 0), read again every 10 s: minutes per spot (world thread).
uint32_t TestAnchorListHopMin(uint32_t nowMs)
{
    static uint32_t s_listHopReadMs = 0; // T4: world thread
    static int s_listHopMin = -1;        // T4: world thread
    if (s_listHopMin < 0 || WorldTimer::getMSTimeDiff(s_listHopReadMs, nowMs) >= 10 * 1000)
    {
        s_listHopReadMs = nowMs;
        long const minutes = std::atol(ReadAnchorSetting("TestAnchorListHop", "AiPlayerbot.TestAnchorListHop", "0").c_str());
        int const asked = static_cast<int>(std::max<long>(0, std::min<long>(minutes, 24 * 60)));
        if (asked != s_listHopMin)
            TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.TestAnchorListHop: %d (minutes per spot, one anchor after "
                "another; 0 = all in their cities, each at its next hop)", asked);
        s_listHopMin = asked;
    }
    return static_cast<uint32_t>(s_listHopMin);
}
// World thread, the pool scan. The single anchor: every TestAnchorHopMin minutes to the other spot (TestAnchorHop).
void TestAnchorHopTick(uint32_t nowMs)
{
    AnchorSet const& set = ReadAnchors();
    if (set.listed)
    {
        uint32_t const minutes = TestAnchorListHopMin(nowMs);
        uint32_t const count = static_cast<uint32_t>(set.anchors.size());
        for (uint32_t i = 0; i < count; ++i)
            TestAnchorZone(i); // every start line comes before the first hop
        for (uint32_t i = 0; i < count; ++i)
            if (s_anchorClock[i].Due(nowMs, i, count, minutes, s_anchorAt[i].load(std::memory_order_relaxed) != 0,
                    set.anchors[i].hopMin))
                HopTestAnchor(i);
        return;
    }
    if (!set.hopMs)
        return;
    if (!s_anchorHopMs)
    {
        s_anchorHopMs = nowMs ? nowMs : 1;
        return;
    }
    if (WorldTimer::getMSTimeDiff(s_anchorHopMs, nowMs) < set.hopMs)
        return;
    s_anchorHopMs = nowMs ? nowMs : 1;
    HopTestAnchor(0);
}
uint32_t s_h2LineMs = 0;  // H-2's 10-minute line (world thread)
uint32_t s_censusMs = 0; // the last census (world thread)
bool s_censusLogOpen = false; // census.log opened (append) for this run (world thread)
std::string CensusZoneName(uint32_t zoneId)
{
    AreaTableEntry const* entry = zoneId ? AreaEntry::GetById(zoneId) : nullptr;
    AreaTableEntry const* zone = entry && entry->ZoneId ? AreaEntry::GetById(entry->ZoneId) : entry;
    return zone && zone->Name ? std::string(zone->Name) : std::string("-");
}
// Director phase 1, steering (PopulationDirector.h; living-world plan phase 1). AiPlayerbot.LivingWorld (default 0),
// LivingDirectorSec (10), LivingZoneTarget (60), LivingNeighbourTarget (25); read once. The numbers that set how many bots a
// player gets and how fast (LivingNearMin, LivingNearMax, LivingMovesPerSecond) are in NearStaySettings, read while running.
// Steering only: a free pool bot in a neighbour zone gets a forced travel target to a travel node of the zone that
// wants bots. No teleports, no logins. World thread (the pool scan) only.
struct LivingDirectorConf
{
    bool on = false;
    uint32_t sec = 10;
    uint32_t zoneTarget = 60;
    uint32_t neighbourTarget = 25;
    // N1 near density (living world near density plan): LivingNearRadiusYd (200).
    float nearRadiusYd = 200.0f;
    float nearPullMaxYd = 1500.0f; // LivingNearPullMaxYd: no near donor farther than this from the player
    float hiddenYd = 300.0f; // LivingHiddenYd: a woken bot lands at least this far from every player (nearer: LivingNearSightYd)
    bool stateGuard = false; // O2
};
std::string ReadLivingSetting(char const* shortName, char const* fullName, char const* fallback)
{
    std::string value;
    for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries(shortName))
        if (entry.first == fullName)
            value = entry.second;
    if (value.empty())
        value = sConfig.GetStringDefault(fullName, fallback);
    return value;
}
LivingDirectorConf const& LivingDirector()
{
    static LivingDirectorConf const conf = []()  // T4: read-only (magic static)
    {
        LivingDirectorConf c;
        c.on = std::atoi(ReadLivingSetting("LivingWorld", "AiPlayerbot.LivingWorld", "0").c_str()) != 0;
        long const sec = std::atol(ReadLivingSetting("LivingDirectorSec", "AiPlayerbot.LivingDirectorSec", "10").c_str());
        c.sec = sec >= 1 && sec <= 600 ? static_cast<uint32_t>(sec) : 10u;
        long const zt = std::atol(ReadLivingSetting("LivingZoneTarget", "AiPlayerbot.LivingZoneTarget", "60").c_str());
        c.zoneTarget = zt >= 0 && zt <= 1000 ? static_cast<uint32_t>(zt) : 60u;
        long const nt = std::atol(ReadLivingSetting("LivingNeighbourTarget", "AiPlayerbot.LivingNeighbourTarget", "25").c_str());
        c.neighbourTarget = nt >= 0 && nt <= 1000 ? static_cast<uint32_t>(nt) : 25u;
        auto readLong = [](char const* shortName, char const* fullName, char const* fallback, long lo, long hi, long dflt)
        {
            long const v = std::atol(ReadLivingSetting(shortName, fullName, fallback).c_str());
            return v >= lo && v <= hi ? v : dflt;
        };
        c.nearRadiusYd = static_cast<float>(readLong("LivingNearRadiusYd", "AiPlayerbot.LivingNearRadiusYd", "200", 10, 2000, 200));
        c.nearPullMaxYd = static_cast<float>(readLong("LivingNearPullMaxYd", "AiPlayerbot.LivingNearPullMaxYd", "1500", 100, 20000, 1500));
        c.hiddenYd = static_cast<float>(readLong("LivingHiddenYd", "AiPlayerbot.LivingHiddenYd", "300", 50, 5000, 300));
        c.stateGuard = readLong("StateGuard", "AiPlayerbot.StateGuard", "0", 0, 1, 0) != 0;
        if (c.stateGuard)
            TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.StateGuard: 1 (override sweeper and idle re-target, on the "
                "director pass%s)", c.on ? "" : "; LivingWorld is 0, so it does nothing");
        TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.LivingWorld: %u (director steering; sec=%u zoneTarget=%u "
            "neighbourTarget=%u)", c.on ? 1u : 0u, c.sec, c.zoneTarget, c.neighbourTarget);
        TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.LivingNearRadiusYd/PullMaxYd: near is within %.0f yd, "
            "donors within %.0f yd (near density), hiddenYd=%.0f", c.nearRadiusYd, c.nearPullMaxYd, c.hiddenYd);
        return c;
    }();
    return conf;
}
struct DirectorZone
{
    std::vector<ai::WorldPosition> points; // the zone's travel nodes (steering destinations)
    std::vector<std::string> names;        // ... and their names (N1's steer-near line)
    std::vector<uint32_t> index;           // ... and their place in flashNodes (LivingNearGuardYd's marks)
    int32 level = 0;
    bool levelKnown = false, capital = false, closed = false, enemyHomeA = false, enemyHomeH = false;
};
struct DirectorEnRoute
{
    uint32_t to = 0;
    uint32_t sinceMs = 0;
    ai::WorldPosition point;
    bool toPlayer = false;   // N1: a steer to a player; arrives within LivingNearRadiusYd of them
    uint32_t player = 0; // ... that player's guidLow (a test anchor: TestAnchor::DirectorId)
    bool travelOnce = false; // the steer added "travel once" (the director takes it back if it lets the trip go)
    uint32_t startMap = 0;        // where the bot stood at the steer (movedYd=; -1 on another map, e.g. a hearth)
    float startX = 0, startY = 0;
    std::string landNode;         // the travel node a woken bot landed at (node= on its stay's end line)
    int landIndex = -1;           // the same as an index into flashNodes; -1: it was awake (LivingNearSpotRecord)
    bool air = false;             // it came by gryphon (LivingAirArrive): not there before it is down
};
// A mob hostile to one side or both, where it spawns (LivingSpotExtra).
struct HostileSpawn
{
    ai::GuidPosition spawn;
    TortoiseBots::FarPark::CampMob mob;
    bool alliance = false, horde = false; // hostile to them
    float detectYd = 0, wanderYd = 0;     // LivingNearEliteReach, an elite only; detectYd 0: never attacks first
    bool worldBoss = false;
    bool service = false; // an elite that offers something (npc_flags): it reaches a place, but is no part of a camp there
};
struct DirectorState
{
    // Adjacency build, up to 100 nodes and 2 ms a pass (each node's zone reads the terrain, as the teleport point
    // cache does, and may load a vmap tile; wow).
    std::vector<ai::TravelNode*> nodes;
    uint64_t buildMaxStepUs = 0;
    uint32_t buildSteps = 0;
    std::unordered_map<ai::TravelNode*, uint32_t> zoneOf;
    size_t next = 0;
    bool started = false, built = false;
    TortoiseBots::Director::Adjacency adjacency;
    std::map<uint32_t, DirectorZone> zones;
    std::unordered_map<uint32_t, DirectorEnRoute> enRoute; // bot guid -> its trip
    std::unordered_map<uint32_t, std::pair<uint32_t, uint32_t>> watched; // arrived bot guid -> (zone, arrived ms)
    uint32_t lastMs = 0, lineMs = 0;
    double credit = 0.0;
    uint32_t steered = 0, arrived = 0, expired = 0, left = 0, stayed = 0;
    std::map<uint32_t, uint32_t> lastDemand, lastHave;
    uint32_t steerNear = 0;                                 // since the minute line
    std::vector<TortoiseBots::Director::NearCount> lastNear; // per player: bots within the radius and its band (last pass)
    // (player guidLow, zone) -> why pool bots were not steered to it, since the minute line (log only)
    std::map<std::pair<uint32_t, uint32_t>, TortoiseBots::Director::DonorTally> donors;
    TortoiseBots::Overrides::GuardCounts guard;             // O2 (StateGuard)
    std::unordered_map<uint32_t, TortoiseBots::Overrides::Retarget> retargets; // bot guid -> its idle re-targets
    // Flashlight (AiPlayerbot.LivingFarLod, FarParkPolicy.h): the travel graph as plain data, built with the adjacency.
    std::vector<TortoiseBots::FarPark::Node> flashNodes;
    std::vector<ai::WorldPosition> flashPos;
    std::vector<std::string> flashNames;
    std::vector<std::pair<uint32_t, TortoiseBots::FarPark::PaperKind>> flashPaper; // the nodes a bot can be parked at
    struct Wake
    {
        uint32_t bot = 0, player = 0; // guidLow
        bool horde = false;           // the bot
        uint32_t toss = 0;            // Director::SideToss::id; 0: none
    };
    std::vector<Wake> wakes;                          // the last pass's plan
    TortoiseBots::Director::SideTosses tosses;        // LivingNearNeutralSplit: whose bots come next
    TortoiseBots::FarPark::ClaimQueue claims;         // to wake where they stand: claimed, or the switch went off
    TortoiseBots::FarPark::Counts flash;              // since the minute line
    TortoiseBots::FarPark::PassTally flashPass;       // why the bots the park scan looks at stay awake (log only)
    // Brought back by a wake and not parked since (log only): when, and the viewer nearest to where it landed.
    struct FlashWoken
    {
        uint32_t ms = 0;
        std::optional<FarPark::Viewer> wokenFor;
        int anchor = -1; // the test anchor's index a near wake landed it for; -1: a real player, or no near wake
        bool arrived = false; // its walk to the player or anchor ended there (for the anchor's minute line)
    };
    std::unordered_map<uint32_t, FlashWoken> flashWoken;
    TortoiseBots::TestAnchor::Tally anchorTally[TortoiseBots::TestAnchor::kMaxAnchors]; // since the minute line
    bool farRepark = false;                           // AiPlayerbot.LivingFarRepark, as FarParkTick last read it
    bool farGuildAwake = false;                       // AiPlayerbot.LivingFarGuildAwake, likewise
    std::unordered_set<uint32_t> orderBots;           // with an unfinished guild order; empty unless farRepark
    std::unordered_set<uint32_t> awakeGuilds;         // a real player online or an unfinished order; empty unless farGuildAwake
    uint32_t orderBotsMs = 0;                         // when both were listed, 0: not yet
    // LivingNearSpotRecord: how the landings at each travel node went. Read and written by the director's pass only.
    TortoiseBots::FarPark::SpotRecord spotRecord;
    struct Landing
    {
        uint32_t node = 0, landMs = 0, walkSec = 0;
    };
    std::unordered_map<uint32_t, uint32_t> landedMs;  // node: when a parked bot last landed there (LivingNearSightYd)
    std::unordered_map<uint32_t, Landing> landings;   // arrived less than kDeathMs after landing: not judged yet
    // Its last walk to a player (or anchor) ended lost or over the limit, and it was not steered or parked since.
    std::unordered_set<uint32_t> failedWalk;
    // LivingAirArrive: the flight masters with the routes into them, and the bots in the air (guidLow).
    std::vector<TortoiseBots::AirArrive::Hub> airHubs;
    std::unordered_map<uint32_t, TortoiseBots::AirArrive::Flight> airFlights;
    TortoiseBots::AirArrive::Counts air; // since the minute line
    uint32_t airUsed = 0;                // flights started, for the route used longest ago
    // LivingSpotExtra: the places looked at for more landing points; the points themselves are at the end of flashNodes.
    std::vector<TortoiseBots::ArrivalSpots::Place> spotPlaces;
    TortoiseBots::EmptyTown::Pauses emptyPauses; // LivingEmptyTown: players whose nearer spots were all in view
    // LivingNearEliteReach: ... whose normal spots an elite reaches, all of them, and a wake found no other way in.
    TortoiseBots::EmptyTown::Pauses elitePauses;
    TortoiseBots::FarPark::NoLanding noLanding;  // LivingNearNeutralSplit: players no parked bot could land near
    TortoiseBots::ArrivalSpots::Counts spots; // since the minute line
    size_t spotPoints = 0;
    std::vector<HostileSpawn> hostiles; // listed with the travel nodes, for the mob levels of a point found later
    float mobRingYd = TortoiseBots::FarPark::kDangerYd; // LivingNearDangerYd and LivingNearEliteLevels as the mob levels of
    uint32_t eliteLevels = 0;                           // flashNodes were worked out with
    float aggroRate = 1.0f;                             // ... and Rate.Creature.Aggro, for the elites listed at them
    float guardYd = 0;                                  // LivingNearGuardYd, as flashNodes are marked now; 0: none is
    // The way of each walk link in flashNodes, to mark it again when the setting changes.
    struct LinkWay
    {
        uint32_t node = 0, link = 0; // flashNodes[node].from[link]
        std::vector<std::pair<float, float>> at;
    };
    std::vector<LinkWay> linkWays;
    // LivingNearTowns: the real players' last towns (guidLow), and what the log last said of each.
    struct TownOf
    {
        TortoiseBots::TownCrowd::Hold hold;
        std::string said;
    };
    std::unordered_map<uint32_t, TownOf> townOf;
    std::map<uint32_t, TortoiseBots::OpenTowns::Leaver> openLeavers; // bot guidLow; log only (OpenTowns.h)
};
DirectorState s_director; // world thread (the pool scan)
constexpr uint32_t kDirectorTripMs = 20 * 60 * 1000; // a steered bot not in the zone by then is let go

// The routes into each flight master, for LivingAirArrive: once, whatever the switch says, as it can go on at any time.
void BuildAirHubs(std::vector<TortoiseBots::AirArrive::Hub>& hubs)
{
    namespace A = TortoiseBots::AirArrive;
    uint64_t const startUs = TortoiseBots::HostPerf::NowUs();
    uint32_t faults[static_cast<size_t>(A::RouteFault::Count)] = {};
    uint32_t noSide = 0, routes = 0;
    hubs.clear();
    for (uint32 i = 0; i < sTaxiPathStore.GetNumRows(); ++i)
    {
        TaxiPathEntry const* const entry = sTaxiPathStore.LookupEntry(i);
        TaxiNodesEntry const* const from = entry ? sObjectMgr.GetTaxiNodeEntry(entry->from) : nullptr;
        TaxiNodesEntry const* const to = entry ? sObjectMgr.GetTaxiNodeEntry(entry->to) : nullptr;
        if (!from || !to)
            continue;
        A::Route route;
        route.path = entry->ID;
        route.from = entry->from;
        route.horde = from->MountCreatureID[0] && to->MountCreatureID[0];
        route.alliance = from->MountCreatureID[1] && to->MountCreatureID[1];
        if (!route.horde && !route.alliance) // boats, zeppelins, quest and spell flights
        {
            ++noSide;
            continue;
        }
        // First: the points of a route the guard refuses can be missing, and reading a missing one crashes.
        if (!ai::TaxiPathAllowed(entry->ID, sPlayerbotAIConfig.allowRepairedTaxiPaths) ||
            !ai::BotTaxiRouteAllowed({entry->from, entry->to}))
        {
            ++faults[static_cast<size_t>(A::RouteFault::Guard)];
            continue;
        }
        if (entry->ID < sTaxiPathNodesByPath.size())
        {
            TaxiPathNodeList const& list = sTaxiPathNodesByPath[entry->ID];
            for (size_t n = 0; n < list.size(); ++n)
            {
                TaxiPathNodeEntry const& point = list[n];
                route.points.push_back({point.mapid, point.x, point.y, point.z});
            }
        }
        A::Point const at{to->map_id, to->x, to->y, to->z};
        A::RouteFault const fault = A::FaultOf(route.points, at);
        if (fault != A::RouteFault::None)
        {
            ++faults[static_cast<size_t>(fault)];
            continue;
        }
        auto hub = std::find_if(hubs.begin(), hubs.end(), [&](A::Hub const& known) { return known.node == entry->to; });
        if (hub == hubs.end())
        {
            AreaTableEntry const* const area = ai::WorldPosition(at.map, at.x, at.y, at.z).GetArea();
            A::Hub added;
            added.node = entry->to;
            added.name = to->name[0];
            added.zone = area ? (area->ZoneId ? area->ZoneId : area->Id) : 0;
            added.at = at;
            hub = hubs.insert(hubs.end(), std::move(added));
        }
        hub->routes.push_back(std::move(route));
        ++routes;
    }
    std::sort(hubs.begin(), hubs.end(), [](A::Hub const& a, A::Hub const& b) { return a.node < b.node; });
    auto const count = [&](A::RouteFault fault) { return faults[static_cast<size_t>(fault)]; };
    TB_LOG_BASIC("TortoiseBots: air routes hubs=%u routes=%u noSide=%u points=%u maps=%u end=%u hole=%u guard=%u us=%llu",
        static_cast<uint32_t>(hubs.size()), routes, noSide, count(A::RouteFault::Points), count(A::RouteFault::Maps),
        count(A::RouteFault::End), count(A::RouteFault::Hole), count(A::RouteFault::Guard),
        static_cast<unsigned long long>(TortoiseBots::HostPerf::NowUs() - startUs));
    TB_LOG_BASIC("TortoiseBots: air routes alliance %s", A::HubsText(hubs, false).c_str());
    TB_LOG_BASIC("TortoiseBots: air routes horde %s", A::HubsText(hubs, true).c_str());
}

// The hostile elites of LivingNearEliteReach: a mob that never attacks first, or is not in the world, has no reach.
HostileSpawn ReadHostile(ai::GuidPosition const& spawn, CreatureData const& data, CreatureInfo const& info,
    TortoiseBots::FarPark::CampMob const& mob, bool alliance, bool horde)
{
    // Creature::CanInitiateAttack and CanHaveTarget. One immune to players attacks them all the same.
    constexpr uint32 kNeverFirst = UNIT_FLAG_SPAWNING | UNIT_FLAG_IMMUNE_TO_NPC | UNIT_FLAG_NOT_SELECTABLE;
    constexpr uint32 kNoAttack = CREATURE_FLAG_EXTRA_NO_AGGRO | CREATURE_FLAG_EXTRA_NO_TARGET;
    HostileSpawn hostile{spawn, mob, alliance, horde};
    hostile.service = info.npc_flags != 0;
    if (mob.elite && !(info.flags_extra & kNoAttack) && !(info.unit_flags & kNeverFirst) &&
        !(data.spawn_flags & SPAWN_FLAG_DISABLED))
    {
        hostile.detectYd = info.detection_range;
        hostile.wanderYd = data.movement_type == RANDOM_MOTION_TYPE ? data.wander_distance : 0.0f;
        hostile.worldBoss = info.rank == CREATURE_ELITE_WORLDBOSS;
    }
    return hostile;
}

// Lists the elite at the node if it can reach a bot there. True: listed. An event's is not.
bool ListElite(TortoiseBots::FarPark::Node& node, HostileSpawn const& mob, float aggroRate)
{
    if (mob.detectYd <= 0.0f || mob.spawn.getMapId() != node.map)
        return false;
    TortoiseBots::FarPark::EliteBy by{mob.mob.level, 0.0f, mob.detectYd, mob.alliance, mob.horde,
        mob.worldBoss ? static_cast<int>(sWorld.getConfig(CONFIG_UINT32_WORLD_BOSS_LEVEL_DIFF)) : -1};
    if (!TortoiseBots::FarPark::EliteMayReach(node, mob.spawn.getX(), mob.spawn.getY(), mob.spawn.getZ(), mob.wanderYd,
        aggroRate, by) || ai::GuidPosition(mob.spawn).GetGameEventId())
        return false;
    node.elites.push_back(by);
    return true;
}

// The elites that can reach each node, from the list FillMobLevels has just made. Returns how many nodes have one.
uint32_t FillElites(std::vector<TortoiseBots::FarPark::Node>& nodes, float aggroRate)
{
    static constexpr float kCellYd = 100.0f;
    auto const cellOf = [](float v) { return static_cast<int32_t>(std::floor(v / kCellYd)); };
    std::map<std::tuple<uint32_t, int32_t, int32_t>, std::vector<uint32_t>> cells;
    for (uint32_t i = 0; i < nodes.size(); ++i)
    {
        nodes[i].elites.clear();
        if (nodes[i].usable)
            cells[{nodes[i].map, cellOf(nodes[i].x), cellOf(nodes[i].y)}].push_back(i);
    }
    for (HostileSpawn const& mob : s_director.hostiles)
    {
        if (mob.detectYd <= 0.0f)
            continue;
        float const x = mob.spawn.getX(), y = mob.spawn.getY();
        // The widest reach of any level; ListElite asks exactly.
        float const yd = (mob.detectYd + TortoiseBots::FarPark::kMaxAggroLevels) * aggroRate + std::max(0.0f, mob.wanderYd);
        for (int32_t cx = cellOf(x - yd); cx <= cellOf(x + yd); ++cx)
            for (int32_t cy = cellOf(y - yd); cy <= cellOf(y + yd); ++cy)
                if (auto const cell = cells.find({mob.spawn.getMapId(), cx, cy}); cell != cells.end())
                    for (uint32_t const i : cell->second)
                        ListElite(nodes[i], mob, aggroRate);
    }
    return static_cast<uint32_t>(std::count_if(nodes.begin(), nodes.end(),
        [](TortoiseBots::FarPark::Node const& n) { return !n.elites.empty(); }));
}

// The level of the mobs around each node, for LivingNearDangerLevels: those that attack the Alliance and those that attack
// the Horde apart, else every city full of its own guards would be too strong for a low bot. Not an event's, and not the
// invisible triggers, nor whoever offers something. An elite counts eliteLevels higher. Then the elites that can reach
// each node, those that offer something too.
void FillMobLevels(std::vector<TortoiseBots::FarPark::Node>& nodes, float ringYd, uint32_t eliteLevels)
{
    namespace F = TortoiseBots::FarPark;
    uint32_t const startMs = WorldTimer::getMSTime();
    auto const cellOf = [ringYd](float v) { return static_cast<int32_t>(std::floor(v / ringYd)); };
    std::map<std::tuple<uint32_t, int32_t, int32_t>, std::vector<uint32_t>> cells;
    for (uint32_t i = 0; i < nodes.size(); ++i)
        if (nodes[i].usable)
            cells[{nodes[i].map, cellOf(nodes[i].x), cellOf(nodes[i].y)}].push_back(i);
    FactionTemplateEntry const* const alliance = sObjectMgr.GetFactionTemplateEntry(1); // the human player's
    FactionTemplateEntry const* const horde = sObjectMgr.GetFactionTemplateEntry(2);    // the orc player's
    std::vector<std::vector<F::CampMob>> campA(nodes.size()), campH(nodes.size());
    uint32_t elites = 0, serviceElites = 0;
    s_director.hostiles.clear();
    for (auto const* spawn : ai::WorldPosition().GetCreaturesNear())
    {
        CreatureInfo const* const info = spawn ? sObjectMgr.GetCreatureTemplate(spawn->second.creature_id[0]) : nullptr;
        if (!info || info->level_max <= 1 || (info->flags_extra & CREATURE_FLAG_EXTRA_INVISIBLE))
            continue;
        // As Creature::IsElite, which needs a creature in the world: a plain rare is none.
        F::CampMob const mob{info->level_max, info->rank != CREATURE_ELITE_NORMAL && info->rank != CREATURE_ELITE_RARE};
        if (info->npc_flags && !mob.elite)
            continue;
        FactionTemplateEntry const* const faction = sObjectMgr.GetFactionTemplateEntry(info->faction);
        bool const hostileA = faction && alliance && faction->IsHostileTo(*alliance);
        bool const hostileH = faction && horde && faction->IsHostileTo(*horde);
        if (!hostileA && !hostileH)
            continue;
        ai::WorldPosition const pos(spawn);
        s_director.hostiles.push_back(ReadHostile(ai::GuidPosition(spawn), spawn->second, *info, mob, hostileA, hostileH));
        if (s_director.hostiles.back().service)
        {
            serviceElites += s_director.hostiles.back().detectYd > 0.0f && !ai::GuidPosition(spawn).GetGameEventId();
            continue;
        }
        std::vector<uint32_t> spots;             // not "near": windows.h defines that away
        for (int32_t dx = -1; dx <= 1; ++dx)
            for (int32_t dy = -1; dy <= 1; ++dy)
            {
                auto const cell = cells.find({pos.getMapId(), cellOf(pos.getX()) + dx, cellOf(pos.getY()) + dy});
                if (cell == cells.end())
                    continue;
                for (uint32_t const i : cell->second)
                    if (F::InDangerRing(nodes[i], pos.getX(), pos.getY(), ringYd))
                        spots.push_back(i);
            }
        if (spots.empty() || ai::GuidPosition(spawn).GetGameEventId())
            continue;
        elites += mob.elite;
        for (uint32_t const i : spots)
        {
            if (hostileA)
                campA[i].push_back(mob);
            if (hostileH)
                campH[i].push_back(mob);
        }
    }
    uint32_t withA = 0, withH = 0, raised = 0;
    for (size_t i = 0; i < nodes.size(); ++i)
    {
        withA += (nodes[i].mobLevelA = F::CampLevel(campA[i], eliteLevels)) != 0;
        withH += (nodes[i].mobLevelH = F::CampLevel(campH[i], eliteLevels)) != 0;
        raised += eliteLevels && (nodes[i].mobLevelA != F::CampLevel(campA[i], 0) ||
            nodes[i].mobLevelH != F::CampLevel(campH[i], 0));
    }
    uint32_t const reached = FillElites(nodes, s_director.aggroRate);
    TB_LOG_BASIC("TortoiseBots: director mob levels nodes=%u alliance=%u horde=%u ms=%u yd=%.0f "
        "eliteLevels=%u elite=%u raised=%u reached=%u aggroRate=%.2f service=%u",
        static_cast<uint32_t>(nodes.size()), withA, withH, WorldTimer::getMSTimeDiff(startMs, WorldTimer::getMSTime()), ringYd,
        eliteLevels, elites, raised, reached, s_director.aggroRate, serviceElites);
}

// AiPlayerbot.LivingNearDangerYd: how far around a landing spot its hostile mobs count (0: kDangerYd). Read once, when the
// travel nodes are listed after a server start.
float NearDangerYd()
{
    return TortoiseBots::FarPark::DangerRingYd(
        std::atoi(ReadLivingSetting("LivingNearDangerYd", "AiPlayerbot.LivingNearDangerYd", "0").c_str()));
}

// AiPlayerbot.LivingNearEliteLevels: how many levels higher an elite counts there. NearStaySettings reads it again, and
// FarParkTick works the levels out again when it changed.
uint32_t NearEliteLevels()
{
    return static_cast<uint32_t>(std::clamp(
        std::atoi(ReadLivingSetting("LivingNearEliteLevels", "AiPlayerbot.LivingNearEliteLevels", "0").c_str()), 0, 60));
}

// AiPlayerbot.LivingNearGuardYd: a place this near a guard post hostile to a side is closed to that side (0: off).
float NearGuardYd()
{
    return static_cast<float>(std::clamp(
        std::atoi(ReadLivingSetting("LivingNearGuardYd", "AiPlayerbot.LivingNearGuardYd", "0").c_str()), 0, 500));
}

void MarkGuarded(TortoiseBots::FarPark::Node& n, float yd)
{
    ai::WorldPosition const at(n.map, n.x, n.y, n.z);
    n.closedA = yd > 0.0f && at.IsNearGuardPostAgainst(ALLIANCE, yd);
    n.closedH = yd > 0.0f && at.IsNearGuardPostAgainst(HORDE, yd);
}

bool GuardsOnWay(uint32_t map, std::vector<std::pair<float, float>> const& way, bool horde, float yd)
{
    return yd > 0.0f && std::any_of(way.begin(), way.end(), [&](std::pair<float, float> const& at)
        { return ai::WorldPosition(map, at.first, at.second, 0.0f).IsNearGuardPostAgainst(horde ? HORDE : ALLIANCE, yd); });
}

void MarkGuardedLink(DirectorState::LinkWay const& way, float yd)
{
    TortoiseBots::FarPark::Node& to = s_director.flashNodes[way.node];
    TortoiseBots::FarPark::Link& link = to.from[way.link];
    link.closedA = GuardsOnWay(to.map, way.at, false, yd);
    link.closedH = GuardsOnWay(to.map, way.at, true, yd);
}

constexpr float kLinkSampleYd = 32.0f; // how far apart a walk link's way is looked at for guards
constexpr float kWalkSampleYd = 64.0f; // ... and a walking bot's straight way to its goal, as RouteLegIsSurvivable does

// The last link into flashNodes[node], with its way: the points it leads through.
void ListLinkWay(uint32_t node, std::vector<std::pair<float, float>> const& points)
{
    DirectorState& d = s_director;
    d.linkWays.push_back({node, static_cast<uint32_t>(d.flashNodes[node].from.size() - 1),
        TortoiseBots::Director::WaySamples(points, kLinkSampleYd)});
}

// Every travel node, extra landing point and walk link: when they are listed after a server start, and when the setting changed.
void MarkGuardedNodes(float yd)
{
    DirectorState& d = s_director;
    uint32_t const startMs = WorldTimer::getMSTime();
    uint32_t closedA = 0, closedH = 0;
    d.guardYd = yd;
    for (TortoiseBots::FarPark::Node& n : d.flashNodes)
    {
        MarkGuarded(n, yd);
        closedA += n.closedA;
        closedH += n.closedH;
    }
    uint32_t linksA = 0, linksH = 0;
    for (DirectorState::LinkWay const& way : d.linkWays)
    {
        MarkGuardedLink(way, yd);
        linksA += d.flashNodes[way.node].from[way.link].closedA;
        linksH += d.flashNodes[way.node].from[way.link].closedH;
    }
    TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.LivingNearGuardYd: %.0f (a bot sent to a player gets no goal, no landing "
        "spot and no way through within this many yards of a guard post hostile to its side; 0: guards are not asked about) "
        "nodes=%u closedA=%u closedH=%u links=%u linksClosedA=%u linksClosedH=%u ms=%u", yd,
        static_cast<uint32_t>(d.flashNodes.size()), closedA, closedH, static_cast<uint32_t>(d.linkWays.size()), linksA, linksH,
        WorldTimer::getMSTimeDiff(startMs, WorldTimer::getMSTime()));
}

// TestAnchorList: the mob levels around the landing spots of every listed place, with the short and the long ring, once
// after a server start. Shows which spots LivingNearDangerYd would close before any bot is sent.
void LogAnchorSpotLevels(std::vector<TortoiseBots::FarPark::Node> const& nodes, std::vector<std::string> const& names)
{
    namespace F = TortoiseBots::FarPark;
    constexpr uint32_t kSpotsLogged = 16; // the nearest ones; a wake picks among the first few that are open
    std::vector<F::Node> narrow = nodes, wide = nodes;
    FillMobLevels(narrow, 60.0f, s_director.eliteLevels);
    FillMobLevels(wide, 100.0f, s_director.eliteLevels);
    float const maxHeightYd = static_cast<float>(
        std::atoi(ReadLivingSetting("LivingNearMaxHeight", "AiPlayerbot.LivingNearMaxHeight", "0").c_str()));
    for (auto const& anchor : ReadAnchors().anchors)
        for (uint32_t town = 0; town < 2; ++town)
        {
            auto const& at = anchor.spot[town];
            std::vector<F::Spot> const spots = F::HiddenSpots(nodes,
                F::Goals(nodes, at.map, at.x, at.y, LivingDirector().nearRadiusYd, at.z, maxHeightYd),
                {F::Viewer{at.map, at.x, at.y}}, at.map, at.x, at.y, LivingDirector().hiddenYd, at.z, maxHeightYd);
            for (uint32_t i = 0; i < spots.size() && i < kSpotsLogged; ++i)
            {
                uint32_t const n = spots[i].node;
                TB_LOG_BASIC("TortoiseBots: near spot levels name=%s at=%s spot=%u of=%u node=%u zone=%u yd=%.0f a60=%u h60=%u "
                    "a100=%u h100=%u nodeName=%s", anchor.name.c_str(), town ? "town" : "city", i + 1,
                    static_cast<uint32_t>(spots.size()), n, nodes[n].zone,
                    TortoiseBots::Director::Dist2D(nodes[n].x, nodes[n].y, at.x, at.y), narrow[n].mobLevelA,
                    narrow[n].mobLevelH, wide[n].mobLevelA, wide[n].mobLevelH, names[n].c_str());
            }
        }
}

void LogEmptyTowns(uint32_t nowMs);

void DirectorBuildStep()
{
    DirectorState& d = s_director;
    auto& nodeMap = MaNGOS::Singleton<ai::TravelNodeMap>::Instance();
    std::shared_lock<std::shared_timed_mutex> lock(nodeMap.m_nMapMtx, std::try_to_lock);
    if (!lock.owns_lock())
        return;
    std::vector<ai::TravelNode*> const nodes = nodeMap.getNodes();
    if (nodes.empty())
        return;
    if (!d.started || nodes.size() != d.nodes.size())
    {
        d.nodes = nodes;
        d.zoneOf.clear();
        d.zones.clear();
        d.next = 0;
        d.started = true;
    }
    auto& travelMgr = MaNGOS::Singleton<ai::TravelMgr>::Instance();
    size_t const end = std::min(d.next + 100, nodes.size());
    uint64_t const stepStartUs = TortoiseBots::HostPerf::NowUs();
    size_t const first = d.next;
    ++d.buildSteps;
    for (; d.next < end; ++d.next)
    {
        if (d.next > first && TortoiseBots::HostPerf::NowUs() - stepStartUs >= 2000)
            break; // 2 ms spent (at least one node a pass)
        ai::TravelNode* const node = nodes[d.next];
        ai::WorldPosition const& pos = *node->getPosition();
        AreaTableEntry const* const area = pos.GetArea();
        uint32_t const zone = area ? (area->ZoneId ? area->ZoneId : area->Id) : 0;
        d.zoneOf[node] = zone;
        if (!zone)
            continue;
        DirectorZone& z = d.zones[zone];
        if (z.points.empty())
        {
            int32 level = 0;
            z.levelKnown = travelMgr.TryGetValidatedAreaLevel(zone, level);
            z.level = level;
            AreaTableEntry const* const zoneEntry = AreaEntry::GetById(zone);
            z.capital = zoneEntry && (zoneEntry->Flags & AREA_FLAG_CAPITAL);
            z.closed = ai::IsNoLevellingZone(zone) ||
                (!sPlayerbotAIConfig.allowIsolatedCustomStartingZones && PlayerbotAIConfig::IsIsolatedCustomZone(zone));
            z.enemyHomeA = pos.IsEnemyHomeZoneFor(ALLIANCE);
            z.enemyHomeH = pos.IsEnemyHomeZoneFor(HORDE);
        }
        z.points.push_back(pos);
        z.names.push_back(node->getName());
        z.index.push_back(static_cast<uint32_t>(d.next));
    }
    d.buildMaxStepUs = std::max(d.buildMaxStepUs, TortoiseBots::HostPerf::NowUs() - stepStartUs);
    if (d.next < nodes.size())
        return;
    uint32_t crossings = 0;
    for (ai::TravelNode* const node : nodes)
    {
        uint32_t const from = d.zoneOf[node];
        if (!from)
            continue;
        for (auto const& link : *node->getLinks())
        {
            if (!link.second || link.second->getPathType() != ::TravelNodePathType::walk)
                continue;
            auto const other = d.zoneOf.find(link.first);
            if (other == d.zoneOf.end() || !other->second || other->second == from)
                continue;
            TortoiseBots::Director::AddLink(d.adjacency, from, other->second);
            ++crossings;
        }
    }
    {
        namespace F = TortoiseBots::FarPark;
        std::unordered_map<ai::TravelNode*, uint32_t> index;
        for (uint32_t i = 0; i < nodes.size(); ++i)
        {
            ai::TravelNode* const node = nodes[i];
            ai::WorldPosition const& pos = *node->getPosition();
            index[node] = i;
            F::Node n;
            n.map = pos.getMapId();
            n.x = pos.getX();
            n.y = pos.getY();
            n.z = pos.getZ();
            n.zone = d.zoneOf[node];
            n.usable = n.zone && !node->isPortal() && !node->isTransport();
            F::PaperKind const kind = F::PaperKindOf(node->getName());
            if (n.usable && n.map <= 1 && kind != F::PaperKind::None)
                d.flashPaper.emplace_back(i, kind);
            d.flashNodes.push_back(n);
            d.flashPos.push_back(pos);
            d.flashNames.push_back(node->getName());
        }
        d.mobRingYd = NearDangerYd();
        d.eliteLevels = NearEliteLevels();
        d.aggroRate = sWorld.getConfig(CONFIG_FLOAT_RATE_CREATURE_AGGRO);
        FillMobLevels(d.flashNodes, d.mobRingYd, d.eliteLevels);
        for (uint32_t i = 0; i < nodes.size(); ++i)
            for (auto const& link : *nodes[i]->getLinks())
            {
                if (!link.second || link.second->getPathType() != ::TravelNodePathType::walk)
                    continue;
                auto const other = index.find(link.first);
                if (other == index.end())
                    continue;
                F::Node& to = d.flashNodes[other->second];
                to.from.emplace_back(i, std::max(static_cast<float>(link.second->getDistance()),
                    TortoiseBots::Director::Dist2D(to.x, to.y, d.flashNodes[i].x, d.flashNodes[i].y)));
                std::vector<std::pair<float, float>> way = {{d.flashNodes[i].x, d.flashNodes[i].y}};
                for (ai::WorldPosition const& at : link.second->getPath())
                    if (at.getMapId() == to.map)
                        way.emplace_back(at.getX(), at.getY());
                way.emplace_back(to.x, to.y);
                ListLinkWay(other->second, way);
            }
        MarkGuardedNodes(NearGuardYd());
        if (ReadAnchors().listed)
            LogAnchorSpotLevels(d.flashNodes, d.flashNames);
    }
    d.built = true;
    d.zoneOf.clear();
    d.nodes.clear();
    BuildAirHubs(d.airHubs);
    LogEmptyTowns(WorldTimer::getMSTime());
    d.buildMaxStepUs = std::max(d.buildMaxStepUs, TortoiseBots::HostPerf::NowUs() - stepStartUs); // the last step in full
    TB_LOG_BASIC("TortoiseBots: director adjacency zones=%u links=%u crossings=%u nodes=%u steps=%u maxStepUs=%llu",
        static_cast<uint32_t>(d.adjacency.size()), TortoiseBots::Director::PairCount(d.adjacency), crossings,
        static_cast<uint32_t>(nodes.size()), d.buildSteps, static_cast<unsigned long long>(d.buildMaxStepUs));
}

// Is it the other side's home land for that bot, where it may not go? open: FarPark::HomeRefuses.
bool DirectorHomeRefuses(DirectorZone const& z, bool horde, bool open)
{
    return TortoiseBots::FarPark::HomeRefuses(horde ? z.enemyHomeH : z.enemyHomeA, z.capital, open);
}

// The check a bot fails in a zone; DonorOk: it fits. open: for a player in a neutral town, whose home land it is does not count.
TortoiseBots::Director::DonorCheck DirectorFitCheck(uint32_t zone, uint32_t level, bool horde, bool open = false)
{
    namespace D = TortoiseBots::Director;
    auto const it = s_director.zones.find(zone);
    if (it == s_director.zones.end())
        return D::DonorUnknown;
    DirectorZone const& z = it->second;
    if (z.capital)
        return D::DonorCapital;
    if (z.closed)
        return D::DonorClosed;
    if (DirectorHomeRefuses(z, horde, open))
        return D::DonorEnemy;
    if (!z.levelKnown)
        return D::DonorUnknown;
    return ai::LevelFittingTeleportAllowsZone(z.level, static_cast<int32>(level), z.capital) ? D::DonorOk : D::DonorLevel;
}

bool DirectorFits(uint32_t zone, uint32_t level, bool horde)
{
    return DirectorFitCheck(zone, level, horde) == TortoiseBots::Director::DonorOk;
}

// A capital or one side's home zone (or no known zone): LivingNearNeutralSplit leaves it alone. Not a neutral town there.
bool DirectorOwnLand(TortoiseBots::Director::NearPlayer const& p)
{
    auto const it = s_director.zones.find(p.zone);
    return it == s_director.zones.end() || it->second.capital || DirectorHomeRefuses(it->second, false, p.openTown != 0) ||
        DirectorHomeRefuses(it->second, true, p.openTown != 0);
}

// The near ring's fit under LivingFarLod: a capital takes any level of a faction at home there (FarParkPolicy.h).
TortoiseBots::Director::DonorCheck DirectorNearFitCheck(TortoiseBots::Director::NearPlayer const& p, uint32_t level, bool horde)
{
    auto const it = s_director.zones.find(p.zone);
    bool const known = it != s_director.zones.end();
    bool const open = p.openTown != 0;
    return TortoiseBots::FarPark::NearFit(known, known && it->second.capital, known && it->second.closed,
        known && DirectorHomeRefuses(it->second, horde, open), DirectorFitCheck(p.zone, level, horde, open));
}

bool DirectorNearFits(TortoiseBots::Director::NearPlayer const& p, uint32_t level, bool horde)
{
    return DirectorNearFitCheck(p, level, horde) == TortoiseBots::Director::DonorOk;
}

// May a woken bot land at (x, y) in zone on its way to p?
bool FlashSpotZoneOk(uint32_t zone, float x, float y, uint32_t level, bool horde, TortoiseBots::Director::NearPlayer const& p)
{
    namespace F = TortoiseBots::FarPark;
    auto const it = s_director.zones.find(zone);
    auto const target = s_director.zones.find(p.zone);
    bool const known = it != s_director.zones.end();
    bool const open = F::OpenSpot(p, zone, x, y, LivingDirector().hiddenYd);
    return F::SpotZoneOk(known, known && it->second.closed, known && DirectorHomeRefuses(it->second, horde, open),
        DirectorFitCheck(zone, level, horde, open) == TortoiseBots::Director::DonorOk,
        target != s_director.zones.end() && target->second.capital);
}

// A random paper spot that fits the bot, at least minViewerYd from every viewer (0: any). False: none.
bool FlashPaperNode(uint32_t level, bool horde, std::vector<TortoiseBots::FarPark::Viewer> const& viewers, float minViewerYd,
    uint32_t& node)
{
    namespace F = TortoiseBots::FarPark;
    DirectorState const& d = s_director;
    std::vector<uint32_t> fit;
    for (auto const& paper : d.flashPaper)
    {
        F::Node const& n = d.flashNodes[paper.first];
        if (F::Closed(n, F::SideOf(horde))) // LivingNearGuardYd
            continue;
        auto const zone = d.zones.find(n.zone);
        if (zone == d.zones.end())
            continue;
        DirectorZone const& z = zone->second;
        bool const ownHome = horde ? z.enemyHomeA && !z.enemyHomeH : z.enemyHomeH && !z.enemyHomeA;
        if (F::PaperSpotOk(paper.second, DirectorFits(n.zone, level, horde), ownHome) &&
            (minViewerYd <= 0.0f || F::NearestViewerYd(viewers, n.map, n.x, n.y) >= minViewerYd))
            fit.push_back(paper.first);
    }
    if (fit.empty())
        return false;
    node = fit[urand(0, static_cast<uint32>(fit.size() - 1))];
    return true;
}

// Who may see a bot come or go: every real player (one between maps counts where it is going too) and the test anchor.
std::vector<TortoiseBots::FarPark::Viewer> FlashViewers()
{
    std::vector<TortoiseBots::FarPark::Viewer> viewers;
    for (auto const& sessionPair : sWorld.GetAllSessions())
    {
        ::WorldSession* const session = sessionPair.second;
        ::Player* const player = session && session->HasNetworkTransport() ? session->GetPlayer() : nullptr;
        if (!player)
            continue;
        if (player->IsInWorld())
            viewers.push_back({player->GetMapId(), player->GetPositionX(), player->GetPositionY(), player->GetPositionZ(),
                player->IsTaxiFlying() || player->GetTransport() != nullptr});
        if (!player->IsInWorld() || player->IsBeingTeleported())
        {
            WorldLocation const& to = player->GetTeleportDest();
            viewers.push_back({to.mapId, to.x, to.y, to.z});
        }
    }
    for (uint32_t i = 0; i < TortoiseBots::TestAnchor::Count(); ++i)
    {
        TortoiseBots::TestAnchor::Spot const& anchor = TortoiseBots::TestAnchor::Get(i);
        viewers.push_back({anchor.map, anchor.x, anchor.y, anchor.z});
    }
    return viewers;
}

// Did a parked bot land at this node less than a minute ago, or does someone stand there now? map null: nobody does.
bool SpotTaken(Map const* map, uint32_t node, uint32_t nowMs)
{
    using Check = TortoiseBots::FarPark::SightCheck;
    auto const landed = s_director.landedMs.find(node);
    if (landed != s_director.landedMs.end() && WorldTimer::getMSTimeDiff(landed->second, nowMs) < Check::kStackMs)
        return true;
    if (!map)
        return false;
    ai::WorldPosition const& at = s_director.flashPos[node];
    for (auto const& ref : map->GetPlayers())
        if (::Player const* const there = ref.getSource())
            if (there->GetDistance(at.getX(), at.getY(), at.getZ()) <= Check::kStackYd)
                return true;
    return false;
}

// LivingNearSightYd: the sight check of one landing on this map. Doors count as they stand now. What the wall files do
// not hold (hills, a tile not loaded) blocks nothing, so it reads as seen. World thread; use it at once.
TortoiseBots::FarPark::SightCheck LandingSight(Map& map, std::vector<TortoiseBots::FarPark::Viewer> viewers, float hiddenYd,
    uint32_t nowMs)
{
    using TortoiseBots::FarPark::Point;
    using Check = TortoiseBots::FarPark::SightCheck;
    auto const valid = [](Point const& p) { return MaNGOS::IsValidMapCoord(p.x, p.y, p.z); }; // the core asserts it
    return Check(std::move(viewers), hiddenYd,
        [&map, valid](Point const& eye, Point const& to)
        {
            return !valid(eye) || !valid(to) || map.isInLineOfSight(eye.x, eye.y, eye.z, to.x, to.y, to.z, true);
        },
        [&map, valid](Point const& eye, Point const& to)
        {
            Point stop = to;
            if (valid(eye) && valid(to)) // stop also moves for a door, whatever the call returns
                map.GetLosHitPosition(eye.x, eye.y, eye.z, stop.x, stop.y, stop.z, -0.5f);
            return stop;
        },
        [&map, nowMs](uint32_t node) { return SpotTaken(&map, node, nowMs); });
}

// AiPlayerbot.LivingFarLod (default 0; needs LivingWorld 1), read again every 10 s: back to 0 wakes every parked bot.
bool FarLodOn(uint32_t nowMs)
{
    static uint32_t s_farLodReadMs = 0; // T4: world thread
    static int s_farLodAsked = -1;      // T4: world thread
    if (s_farLodAsked < 0 || WorldTimer::getMSTimeDiff(s_farLodReadMs, nowMs) >= 10 * 1000)
    {
        s_farLodReadMs = nowMs;
        int const asked = std::atoi(ReadLivingSetting("LivingFarLod", "AiPlayerbot.LivingFarLod", "0").c_str()) != 0 ? 1 : 0;
        if (asked != s_farLodAsked)
            TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.LivingFarLod: %d (free pool bots with no player within %.0f yd "
                "leave the world until one is short of bots%s)", asked, TortoiseBots::FarPark::kParkFromYd,
                asked && !LivingDirector().on ? "; LivingWorld is 0, so it does nothing" : "");
        s_farLodAsked = asked;
    }
    return s_farLodAsked == 1 && LivingDirector().on;
}

bool IsCapitalZone(uint32_t zone)
{
    AreaTableEntry const* const entry = AreaEntry::GetById(zone);
    return entry && (entry->Flags & AREA_FLAG_CAPITAL);
}

// Town visits (runtime/TownVisitPolicy.h): how long a bot near a player stays at a town place, and where it stands at a
// mailbox. For every bot, or only the even character ids (LivingVisitHalfOnly). Read with the near stay's settings, about
// every 10 s.
void ReadTownVisitRules()
{
    static char const* const keys[TownVisit::kPlaces][2] = { // in the order of TownVisit::Place
            {"AiPlayerbot.LivingVisitAuctionMinSec", "AiPlayerbot.LivingVisitAuctionMaxSec"}, // auction
            {"AiPlayerbot.LivingVisitBankMinSec", "AiPlayerbot.LivingVisitBankMaxSec"}, // bank
            {"AiPlayerbot.LivingVisitMailMinSec", "AiPlayerbot.LivingVisitMailMaxSec"}, // mail
            {"AiPlayerbot.LivingVisitVendorMinSec", "AiPlayerbot.LivingVisitVendorMaxSec"}, // vendor
            {"AiPlayerbot.LivingVisitTrainerMinSec", "AiPlayerbot.LivingVisitTrainerMaxSec"}, // trainer
            {"AiPlayerbot.LivingVisitInnMinSec", "AiPlayerbot.LivingVisitInnMaxSec"}, // inn
            {"AiPlayerbot.LivingVisitMinSec", "AiPlayerbot.LivingVisitMaxSec"}, // other
    };
    size_t const prefix = std::strlen("AiPlayerbot.");
    auto const seconds = [&](char const* key, char const* fallback, int low, int high)
    {
        return std::clamp(std::atoi(ReadLivingSetting(key + prefix, key, fallback).c_str()), low, high);
    };
    TownVisit::Rules rules;
    std::string said;
    for (size_t i = 0; i < TownVisit::kPlaces; ++i)
    {
        int const low = seconds(keys[i][0], "0", 0, 600);
        int const high = std::max(low, seconds(keys[i][1], "0", 0, 600));
        rules.stay[i] = TownVisit::ReadRange(low, high);
        said += std::string(TownVisit::PlaceName(static_cast<TownVisit::Place>(i))) + "=" + std::to_string(low) + "-" +
            std::to_string(high) + " ";
    }
    rules.hold = seconds("AiPlayerbot.LivingSpotHold", "0", 0, 1) == 1;
    int const holdMax = seconds("AiPlayerbot.LivingSpotHoldMaxSec", "180", 10, 900);
    rules.holdMaxMs = static_cast<uint32_t>(holdMax) * 1000;
    rules.objectStandYd = std::clamp(static_cast<float>(std::atof(ReadLivingSetting("LivingObjectStandYd",
        "AiPlayerbot.LivingObjectStandYd", "0").c_str())), 0.0f, TownVisit::kMaxStandYd);
    rules.idleShare = std::clamp(static_cast<float>(std::atof(ReadLivingSetting("LivingIdleStandShare",
        "AiPlayerbot.LivingIdleStandShare", "0").c_str())), 0.0f, 1.0f);
    int const idleMin = seconds("AiPlayerbot.LivingIdleStandMinSec", "15", 0, 600);
    int const idleMax = std::max(idleMin, seconds("AiPlayerbot.LivingIdleStandMaxSec", "60", 0, 600));
    rules.idle = TownVisit::ReadRange(idleMin, idleMax);
    rules.halfOnly = seconds("AiPlayerbot.LivingVisitHalfOnly", "0", 0, 1) == 1;
    char tail[160];
    std::snprintf(tail, sizeof(tail), "hold=%d holdMaxSec=%d objectStandYd=%.1f idleShare=%.2f idleSec=%d-%d halfOnly=%d",
        int(rules.hold), holdMax, rules.objectStandYd, rules.idleShare, idleMin, idleMax, int(rules.halfOnly));
    said += tail;
    static std::string s_said; // T4: world-thread
    if (said == s_said)
        return;
    s_said = said;
    TownVisit::Service::Instance().SetRules(rules);
    TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.LivingVisit*Sec/LivingSpotHold/LivingObjectStandYd/LivingIdleStand*: %s (seconds at a town "
        "place, 0-0: as before; halfOnly=1: even character ids only)", said.c_str());
}

ai::TravelTarget* DirectorTravelTarget(PlayerbotAI* ai);

// TOWNSTAND: every 10 s what the bots near a player do in each capital, a line a minute for each city and half. The same
// look closes the visits a bot left without a word (parked, logged off, walked away). World thread, the pool pass.
class TownStand
{
public:
    void Begin(uint32_t nowMs)
    {
        m_due = !m_sampleMs || WorldTimer::getMSTimeDiff(m_sampleMs, nowMs) >= 10000;
        if (!m_due)
            return;
        m_sampleMs = nowMs ? nowMs : 1;
        m_nowMs = nowMs;
        m_open = TownVisit::Service::Instance().Snapshot();
        m_seen.clear();
    }
    void See(::Player* bot, PlayerbotAI* ai, bool nearPlayer)
    {
        if (!m_due || !bot || !bot->IsInWorld())
            return;
        namespace TV = TownVisit;
        uint32_t const guidLow = bot->GetGUIDLow();
        m_seen.insert(guidLow);
        TV::Service& visits = TV::Service::Instance();
        auto const visit = m_open.visits.find(guidLow);
        bool atVisit = visit != m_open.visits.end();
        if (atVisit && Left(bot, visit->second))
        {
            atVisit = false;
            if (visits.IsAt(guidLow, visit->second.target))
                TV::LogEnd(ai, visits.Close(guidLow), TV::End::Away, m_nowMs);
        }
        auto const spot = m_open.spots.find(guidLow);
        bool const hasSpot = spot != m_open.spots.end();
        bool atSpot = hasSpot && spot->second.startMs;
        if (atSpot && Left(bot, spot->second))
        {
            atSpot = false;
            TV::LogEnd(ai, visits.CloseSpot(guidLow), TV::End::Away, m_nowMs);
        }
        if (!nearPlayer || !bot->IsAlive() || bot->IsInCombat() || bot->GetGroup() || !IsCapitalZone(bot->GetCachedZoneId()))
            return;
        TV::Seen seen;
        seen.level = bot->GetLevel();
        // A hop on the spot (LivingWaitJumpShare) is standing, though the core calls it moving.
        bool const hops = atSpot && bot->m_movementInfo.HasMovementFlag(MOVEFLAG_JUMPING) && bot->m_movementInfo.jump.xyspeed == 0.0f;
        seen.moving = bot->IsMoving() && !hops;
        seen.idle = atSpot && !atVisit && spot->second.held.idle;
        seen.atPlace = (atVisit || atSpot) && !seen.idle;
        if (!seen.moving && !seen.atPlace && !seen.idle)
            seen.still = StillFor(ai, hasSpot && !spot->second.startMs);
        if (seen.moving)
        {
            seen.outdoors = bot->GetTerrain()->IsOutdoors(bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ());
            seen.mounted = bot->IsMounted();
            seen.toSpot = hasSpot && !spot->second.startMs;
            if (ai && seen.outdoors && !seen.mounted && TV::LevelGroup(seen.level))
            {
                TV::FootFacts facts = ai::ReadFootFacts(ai);
                facts.toSpot = seen.toSpot;
                seen.why = TV::WhyFoot(facts);
            }
        }
        m_stands[{bot->GetCachedZoneId(), TV::TestHalf(guidLow)}].Add(seen);
    }
    // aiOf(guidLow): the AI of a bot the pass skipped, or null.
    template <typename AiOf>
    void End(AiOf const& aiOf)
    {
        if (!m_due)
            return;
        for (auto const* open : {&m_open.visits, &m_open.spots})
            for (auto const& entry : *open)
                if (!m_seen.count(entry.first))
                    TownVisit::EndAll(aiOf(entry.first), entry.first, TownVisit::End::Away, m_nowMs);
        m_open = {};
        if (m_lineMs && WorldTimer::getMSTimeDiff(m_lineMs, m_nowMs) < 60000)
            return;
        if (m_lineMs)
            for (auto const& stand : m_stands)
                TB_LOG_BASIC("TortoiseBots: TOWNSTAND city=%s half=%s %s", CensusZoneName(stand.first.first).c_str(),
                    stand.first.second ? "even" : "odd", stand.second.Text().c_str());
        m_stands.clear();
        m_lineMs = m_nowMs ? m_nowMs : 1;
        if (++m_lines % 10 == 0)
            TownVisit::Service::Instance().DropAims();
    }

private:
    static TownVisit::Still StillFor(PlayerbotAI* ai, bool toSpot)
    {
        using TownVisit::Still;
        if (toSpot)
            return Still::Stopped;
        ai::TravelTarget* const goal = DirectorTravelTarget(ai);
        if (!goal)
            return Still::Other;
        switch (goal->GetStatus())
        {
            case ai::TravelStatus::TRAVEL_STATUS_READY:
            case ai::TravelStatus::TRAVEL_STATUS_TRAVEL:
                return Still::GoalStill;
            case ai::TravelStatus::TRAVEL_STATUS_WORK:
                return Still::AtGoal;
            case ai::TravelStatus::TRAVEL_STATUS_NONE:
            case ai::TravelStatus::TRAVEL_STATUS_PREPARE:
            case ai::TravelStatus::TRAVEL_STATUS_COOLDOWN:
            case ai::TravelStatus::TRAVEL_STATUS_EXPIRED:
                return Still::NoGoal;
            default:
                return Still::Other;
        }
    }
    static bool Left(::Player* bot, TownVisit::Visit const& visit)
    {
        return bot->GetMapId() != visit.map ||
            bot->GetDistance2d(visit.x, visit.y) > 10.0f + std::max(0.0f, visit.yd);
    }
    bool m_due = false;
    uint32_t m_nowMs = 0, m_sampleMs = 0, m_lineMs = 0, m_lines = 0;
    TownVisit::Service::All m_open;
    std::unordered_set<uint32_t> m_seen;
    std::map<std::pair<uint32_t, bool>, TownVisit::Stand> m_stands;
};
TownStand s_townStand; // T4: world-thread

struct NearStayConf
{
    bool on = false;
    uint32_t minMin = 10, maxMin = 20;
    float yd = 250.0f;
    int keepBusy = 0; // 2: the city routine also steps in for a bot that stands without a goal
    bool stranded = false; // ... and for one outside the capital
    // Not the stay's own, they hold for the way to the player too, with or without LivingNearStay.
    float maxHeightYd = 0.0f;
    uint32_t dangerLevels = 0;
    uint32_t eliteLevels = 0; // how much higher an elite counts for it
    bool eliteReach = false;  // ... and one that can reach the landing spot is enough
    bool spotRecord = false;
    bool closedLast = false; // ... and a closed spot only when no open one is left, near or far (value 2)
    uint32_t tripMs = 0; // 0: kDirectorTripMs, and a bot that did not get there parks like any other
    float sightYd = 0.0f; // 0: no landing nearer than LivingHiddenYd
    TortoiseBots::Director::NearBand nearBand;   // how many bots near a player
    TortoiseBots::Director::CityCrowd cityCrowd; // ... and near one in a capital (only while `towns` is empty)
    TortoiseBots::TownCrowd::List towns;         // ... and near one in a listed town
    TortoiseBots::TownCrowd::Anchors townAnchors;
    float townHoldYd = 0.0f;
    uint32_t neutralSplit = 0;                   // odds of the Alliance in neutral places, percent; 0: whoever waited longest
    double movesPerSec = 1.0; // the director's budget: how fast a place fills
    uint32_t wakesPerTick = TortoiseBots::FarPark::kWakesPerTick;
    TortoiseBots::AirArrive::Conf air; // arrivals by gryphon
    TortoiseBots::ArrivalSpots::Conf spots; // more landing points, and how evenly they are used
    TortoiseBots::EmptyTown::Conf empty; // towns without a normal landing spot
};

// The danger rules for a bot that is to land. The planner of the wakes and the landing must both take it from here.
TortoiseBots::FarPark::Lander LanderOf(uint32_t level, bool horde, NearStayConf const& conf)
{
    return {level, horde, conf.dangerLevels, conf.eliteReach, conf.eliteLevels, s_director.aggroRate};
}

// The town list and its three companions (runtime/TownCrowd.h), read with the near stay's settings.
void ReadTownCrowdSettings(NearStayConf& conf)
{
    namespace T = TortoiseBots::TownCrowd;
    static std::vector<std::string> s_townsSaid; // T4: world-thread
    static std::string s_townAnchorsSaid;        // T4: world-thread
    static int s_townHoldAsked = -1;             // T4: world-thread
    conf.towns = T::ReadList(ReadLivingSetting("LivingNearTowns", "AiPlayerbot.LivingNearTowns", ""),
        [](uint32_t id) { return AreaEntry::GetById(id) != nullptr; });
    bool const citySet =
        std::atoi(ReadLivingSetting("LivingNearCityMin", "AiPlayerbot.LivingNearCityMin", "0").c_str()) > 0;
    std::vector<std::string> const towns = T::ListText(conf.towns, citySet, [](uint32_t id)
    {
        AreaTableEntry const* const area = AreaEntry::GetById(id);
        return std::string(area && area->Name ? area->Name : "?");
    });
    if (towns != s_townsSaid)
        for (std::string const& line : towns)
            TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.LivingNearTowns: %s", line.c_str());
    s_townsSaid = towns;
    char const* const idle = conf.towns.on ? "" : "; LivingNearTowns is empty, so it does nothing";

    int const holdYd = std::min(5000, std::max(0,
        std::atoi(ReadLivingSetting("LivingNearTownHoldYd", "AiPlayerbot.LivingNearTownHoldYd", "200").c_str())));
    conf.townHoldYd = static_cast<float>(holdYd);
    if (holdYd != s_townHoldAsked)
        TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.LivingNearTownHoldYd: %d (a town's number holds until a player is "
            "this many yards from where he was last in it; 0: it ends at the edge%s)", holdYd, idle);
    s_townHoldAsked = holdYd;

    AnchorSet const& set = ReadAnchors();
    std::vector<std::string> names;
    if (set.listed)
        for (TortoiseBots::TestAnchor::Entry const& anchor : set.anchors)
            names.push_back(anchor.name);
    conf.townAnchors =
        T::ReadAnchors(ReadLivingSetting("LivingNearTownAnchors", "AiPlayerbot.LivingNearTownAnchors", ""), names);
    std::string const anchors = T::AnchorsText(conf.townAnchors);
    if (anchors != s_townAnchorsSaid)
        TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.LivingNearTownAnchors: %s%s", anchors.c_str(), idle);
    s_townAnchorsSaid = anchors;

    static std::string s_splitSaid; // T4: world-thread
    conf.neutralSplit = static_cast<uint32_t>(std::min(100, std::max(0,
        std::atoi(ReadLivingSetting("LivingNearNeutralSplit", "AiPlayerbot.LivingNearNeutralSplit", "0").c_str()))));
    std::string const split = std::to_string(conf.neutralSplit) + " (odds in percent that the next bot for a player in a "
        "neutral town or in contested land is Alliance; a town with a side gets that side; 0: whoever waited longest)" + idle;
    if (split != s_splitSaid)
        TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.LivingNearNeutralSplit: %s", split.c_str());
    s_splitSaid = split;
    TortoiseBots::OpenTowns::Store::Instance().Set(T::OpenIds(conf.towns, conf.neutralSplit));
}

// AiPlayerbot.LivingNearStay (default 0; needs LivingWorld 1) and its three sizes, read again every 10 s. Back to 0 ends
// every stay. A stay keeps the size and length it began with. With them the three of the second city test, each default 0:
// LivingNearStayKeepBusy (a stay keeps the value it began with), LivingNearMaxHeight and LivingNearDangerLevels (with
// LivingNearEliteLevels and LivingNearEliteReach, both default 0); LivingNearGuardYd (default 0: off), which holds
// for walking bots too;
// of the third: LivingNearSpotRecord and LivingNearTripSec; and of the fourth: LivingNearStayStranded (kept like KeepBusy)
// and LivingNearSightYd. LivingNearStayNeutralTown (0) holds at once, for running stays too.
// And the crowd in a capital: LivingNearCityMin (default 0: off), LivingNearCityMax and
// LivingNearCityZones (temporary, to test one city beside the others; empty: every capital). LivingNearTowns (empty: off)
// takes their place, with LivingNearTownHoldYd (200) and LivingNearTownAnchors (empty: none).
// And the numbers with a value of their own at no setting: LivingNearMin (10) and LivingNearMax (15), LivingMovesPerSecond
// (1), LivingFarWakesPerTick (1), and for the city routine LivingNearStaySpotBots (3), LivingNearStaySpotMinSec (120) and
// LivingNearStaySpotMaxSec (240), LivingAirArrive (default 0: off), LivingAirPct (25), LivingAirStartYd (1500),
// LivingAirGapSec (60), LivingAirHubYd (300) and LivingAirHubs (empty: all).
// More landing points and an even use of them: LivingSpotExtra (0), LivingSpotKinds (empty: all), LivingSpotExtraYd (250),
// LivingSpotPickYd (400), LivingSpotServiceYd (100), LivingSpotRingCount (12), LivingSpotRingMinYd (60),
// LivingSpotRingMaxYd (150), LivingSpotGapMinMs (500) and LivingSpotGapMaxMs (3500).
// Towns without a normal landing spot: LivingEmptyTown (0), LivingEmptyTownHeight (80), LivingEmptyTownYd (900),
// LivingEmptyTownRouteYd (1500) and LivingEmptyTownRetrySec (45).
NearStayConf const& NearStaySettings(uint32_t nowMs)
{
    static NearStayConf s_nearStay;      // T4: world thread
    static uint32_t s_nearStayReadMs = 0; // T4: world thread
    static int s_nearStayAsked = -1;     // T4: world thread
    if (s_nearStayAsked < 0 || WorldTimer::getMSTimeDiff(s_nearStayReadMs, nowMs) >= 10 * 1000)
    {
        s_nearStayReadMs = nowMs;
        uint64_t const readStartUs = TortoiseBots::HostPerf::NowUs();
        auto const number = [](char const* key, char const* confKey, char const* def, int low, int high)
        {
            return std::min(high, std::max(low, std::atoi(ReadLivingSetting(key, confKey, def).c_str())));
        };
        int const asked = number("LivingNearStay", "AiPlayerbot.LivingNearStay", "0", 0, 1);
        s_nearStay.minMin = number("LivingNearStayMin", "AiPlayerbot.LivingNearStayMin", "10", 1, 240);
        s_nearStay.maxMin = std::max<uint32_t>(s_nearStay.minMin,
            number("LivingNearStayMax", "AiPlayerbot.LivingNearStayMax", "20", 1, 240));
        s_nearStay.yd = static_cast<float>(number("LivingNearStayYd", "AiPlayerbot.LivingNearStayYd", "250", 50, 5000));
        s_nearStay.on = asked == 1 && LivingDirector().on;
        if (asked != s_nearStayAsked)
            TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.LivingNearStay: %d (a bot sent to a player picks goals within "
                "%.0f yd of there for %u-%u min%s)", asked, s_nearStay.yd, s_nearStay.minMin, s_nearStay.maxMin,
                asked && !LivingDirector().on ? "; LivingWorld is 0, so it does nothing" : "");
        s_nearStayAsked = asked;

        static int s_keepBusyAsked = -1, s_maxHeightAsked = -1, s_dangerAsked = -1; // T4: world thread
        int const keepBusy = number("LivingNearStayKeepBusy", "AiPlayerbot.LivingNearStayKeepBusy", "0", 0, 2);
        int const maxHeight = number("LivingNearMaxHeight", "AiPlayerbot.LivingNearMaxHeight", "0", 0, 5000);
        int const danger = number("LivingNearDangerLevels", "AiPlayerbot.LivingNearDangerLevels", "0", 0, 60);
        s_nearStay.keepBusy = keepBusy;
        s_nearStay.maxHeightYd = static_cast<float>(maxHeight);
        s_nearStay.dangerLevels = static_cast<uint32_t>(danger);
        if (keepBusy != s_keepBusyAsked)
            TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.LivingNearStayKeepBusy: %d (a bot on a near stay %s%s%s)", keepBusy,
                keepBusy ? "skips places that had nothing for it and waits out no cooldown" : "waits as any other",
                keepBusy == 2 ? ", and in a city it goes to a city spot when it stands without a goal" : "",
                keepBusy && !asked ? "; LivingNearStay is 0, so it does nothing" : "");
        if (maxHeight != s_maxHeightAsked)
            TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.LivingNearMaxHeight: %d (yards above or below the player a bot "
                "may be sent to; 0: any)", maxHeight);
        if (danger != s_dangerAsked)
            TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.LivingNearDangerLevels: %d (a bot woken for a player lands "
                "nowhere the mobs are this many levels above it; 0: anywhere)", danger);
        s_keepBusyAsked = keepBusy;
        s_maxHeightAsked = maxHeight;
        s_dangerAsked = danger;
        static int s_eliteAsked = -1; // T4: world-thread
        s_nearStay.eliteLevels = NearEliteLevels();
        if (int const elite = static_cast<int>(s_nearStay.eliteLevels); elite != s_eliteAsked)
        {
            TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.LivingNearEliteLevels: %d (an elite, rare elite or boss near a "
                "landing spot counts this many levels higher%s)", elite,
                elite && !danger ? "; LivingNearDangerLevels is 0, so it does nothing" : "");
            s_eliteAsked = elite;
        }
        static int s_eliteReachAsked = -1; // T4: world-thread
        int const eliteReach = number("LivingNearEliteReach", "AiPlayerbot.LivingNearEliteReach", "0", 0, 1);
        s_nearStay.eliteReach = eliteReach == 1;
        if (eliteReach != s_eliteReachAsked)
            TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.LivingNearEliteReach: %d (a bot woken for a player %s%s)", eliteReach,
                eliteReach ? "does not land where one elite too strong for it can reach it" : "may land beside a single strong elite",
                eliteReach && !danger ? "; LivingNearDangerLevels is 0, so it does nothing" : "");
        s_eliteReachAsked = eliteReach;
        // With the setting go its marks, at once: they are all that is asked later. Before the nodes are listed,
        // DirectorBuildStep reads it itself.
        if (float const guardYd = NearGuardYd(); s_director.built && guardYd != s_director.guardYd)
            MarkGuardedNodes(guardYd);

        static int s_spotRecordAsked = -1, s_tripSecAsked = -1; // T4: world-thread
        int const spotRecord = number("LivingNearSpotRecord", "AiPlayerbot.LivingNearSpotRecord", "0", 0, 2);
        int const tripSec = number("LivingNearTripSec", "AiPlayerbot.LivingNearTripSec", "0", 0, 3600);
        s_nearStay.spotRecord = spotRecord != 0;
        s_nearStay.closedLast = spotRecord == 2;
        s_nearStay.tripMs = static_cast<uint32_t>(tripSec) * 1000;
        if (spotRecord != s_spotRecordAsked)
            TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.LivingNearSpotRecord: %d (a landing spot where %u of the last %u "
                "bots died or did not get to the player is %s%s)", spotRecord, TortoiseBots::FarPark::SpotRecord::kCloseAt,
                TortoiseBots::FarPark::SpotRecord::kLandings, spotRecord ? "left out for an hour" : "used like any other",
                spotRecord == 2 ? ", and then used only when no other is left, near or far" : "");
        if (tripSec != s_tripSecAsked)
            TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.LivingNearTripSec: %d (seconds a bot sent to a player may be on "
                "its way, and one that did not get there may park out of sight; 0: 20 min, and it parks like any other)", tripSec);
        if (!s_nearStay.spotRecord)
        {
            s_director.spotRecord.Clear();
            s_director.landings.clear();
        }
        s_spotRecordAsked = spotRecord;
        s_tripSecAsked = tripSec;

        static int s_strandedAsked = -1; // T4: world-thread
        int const stranded = number("LivingNearStayStranded", "AiPlayerbot.LivingNearStayStranded", "0", 0, 1);
        s_nearStay.stranded = stranded == 1;
        if (stranded != s_strandedAsked)
            TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.LivingNearStayStranded: %d (a bot on a near stay that stands "
                "outside the capital without a goal %s%s)", stranded, stranded ? "walks in to a city spot, or wanders when there "
                "is no way" : "is left there", stranded && (!asked || keepBusy != 2) ?
                "; it needs LivingNearStay 1 and LivingNearStayKeepBusy 2" : "");
        s_strandedAsked = stranded;

        static int s_neutralTownAsked = -1; // T4: world-thread
        int const neutralTown = number("LivingNearStayNeutralTown", "AiPlayerbot.LivingNearStayNeutralTown", "0", 0, 1);
        TravelHostileTown::StayNeutralTown().store(neutralTown == 1, std::memory_order_relaxed);
        if (neutralTown != s_neutralTownAsked)
            TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.LivingNearStayNeutralTown: %d (the guards of a neutral town close "
                "a city spot, an idle stand or a short walk to %s)", neutralTown, neutralTown ? "bots at war or Hostile with "
                "them only" : "every bot");
        s_neutralTownAsked = neutralTown;

        static int s_sightYdAsked = -1; // T4: world-thread
        int const sightYd = number("LivingNearSightYd", "AiPlayerbot.LivingNearSightYd", "0", 0, 1000);
        s_nearStay.sightYd = static_cast<float>(sightYd);
        if (sightYd != s_sightYdAsked)
            TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.LivingNearSightYd: %d (a bot woken for a player lands %s%s)", sightYd,
                sightYd ? "this many yards from every player or farther where none of them can see the spot, else no nearer than "
                    "LivingHiddenYd" : "no nearer than LivingHiddenYd to any player",
                sightYd && sightYd >= LivingDirector().hiddenYd ? "; LivingHiddenYd is not more, so it does nothing" : "");
        s_sightYdAsked = sightYd;

        static int s_nearMinAsked = -1, s_nearMaxAsked = -1; // T4: world-thread
        TortoiseBots::Director::NearBand const nearBand = TortoiseBots::Director::ReadNearBand(
            std::atol(ReadLivingSetting("LivingNearMin", "AiPlayerbot.LivingNearMin", "10").c_str()),
            std::atol(ReadLivingSetting("LivingNearMax", "AiPlayerbot.LivingNearMax", "15").c_str()));
        s_nearStay.nearBand = nearBand;
        if (static_cast<int>(nearBand.min) != s_nearMinAsked || static_cast<int>(nearBand.max) != s_nearMaxAsked)
            TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.LivingNearMin/Max: %u-%u (bots near a player; a town can have "
                "its own, LivingNearTowns, or with that empty a capital, LivingNearCityMin)", nearBand.min, nearBand.max);
        s_nearMinAsked = static_cast<int>(nearBand.min);
        s_nearMaxAsked = static_cast<int>(nearBand.max);

        static double s_movesPerSecAsked = -1.0; // T4: world-thread
        double const movesPerSec = TortoiseBots::Director::ReadMovesPerSec(
            std::atof(ReadLivingSetting("LivingMovesPerSecond", "AiPlayerbot.LivingMovesPerSecond", "1").c_str()));
        s_nearStay.movesPerSec = movesPerSec;
        if (movesPerSec != s_movesPerSecAsked)
            TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.LivingMovesPerSecond: %.2f (bots a second the director may send "
                "or wake, for all players together)", movesPerSec);
        s_movesPerSecAsked = movesPerSec;

        static int s_wakesPerTickAsked = -1; // T4: world-thread
        int const wakesPerTick = number("LivingFarWakesPerTick", "AiPlayerbot.LivingFarWakesPerTick", "1", 1,
            TortoiseBots::FarPark::kMaxWakesPerTick);
        s_nearStay.wakesPerTick = static_cast<uint32_t>(wakesPerTick);
        if (wakesPerTick != s_wakesPerTickAsked)
            TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.LivingFarWakesPerTick: %d (parked bots woken in one tick at most)",
                wakesPerTick);
        s_wakesPerTickAsked = wakesPerTick;

        static int s_spotBotsAsked = -1, s_spotMinAsked = -1, s_spotMaxAsked = -1; // T4: world-thread
        int const spotBots = number("LivingNearStaySpotBots", "AiPlayerbot.LivingNearStaySpotBots", "3", 1, 40);
        int const spotMin = number("LivingNearStaySpotMinSec", "AiPlayerbot.LivingNearStaySpotMinSec", "120", 10, 3600);
        int const spotMax = std::max(spotMin,
            number("LivingNearStaySpotMaxSec", "AiPlayerbot.LivingNearStaySpotMaxSec", "240", 10, 3600));
        if (spotBots != s_spotBotsAsked || spotMin != s_spotMinAsked || spotMax != s_spotMaxAsked)
        {
            NearStay::Service::Instance().SetRules(NearStay::ReadSpotRules(spotBots, spotMin, spotMax));
            TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.LivingNearStaySpotBots/MinSec/MaxSec: %d bots at one city spot at "
                "most, %d-%d s at each%s", spotBots, spotMin, spotMax, asked ? "" : "; LivingNearStay is 0, so it does nothing");
        }
        s_spotBotsAsked = spotBots;
        s_spotMinAsked = spotMin;
        s_spotMaxAsked = spotMax;

        ReadTownVisitRules();

        ReadTownCrowdSettings(s_nearStay);

        static std::string s_cityCrowdSaid; // T4: world-thread
        if (s_nearStay.towns.on)
        {
            s_nearStay.cityCrowd = TortoiseBots::Director::CityCrowd(); // LivingNearTowns decides
            s_cityCrowdSaid.clear(); // said again when they count again
        }
        else
        {
            s_nearStay.cityCrowd = TortoiseBots::Director::ReadCityCrowd(
                number("LivingNearCityMin", "AiPlayerbot.LivingNearCityMin", "0", 0, 200),
                number("LivingNearCityMax", "AiPlayerbot.LivingNearCityMax", "0", 0, 200),
                ReadLivingSetting("LivingNearCityZones", "AiPlayerbot.LivingNearCityZones", ""), IsCapitalZone);
            std::string const cityCrowd = TortoiseBots::Director::CityCrowdText(s_nearStay.cityCrowd, nearBand);
            if (cityCrowd != s_cityCrowdSaid)
                TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.LivingNearCityMin/Max/Zones: %s", cityCrowd.c_str());
            s_cityCrowdSaid = cityCrowd;
        }

        static std::string s_airSaid; // T4: world-thread
        s_nearStay.air = TortoiseBots::AirArrive::ReadConf(
            number("LivingAirArrive", "AiPlayerbot.LivingAirArrive", "0", 0, 1),
            number("LivingAirPct", "AiPlayerbot.LivingAirPct", "25", 0, 100),
            number("LivingAirStartYd", "AiPlayerbot.LivingAirStartYd", "1500", 100, 5000),
            number("LivingAirGapSec", "AiPlayerbot.LivingAirGapSec", "60", 0, 3600),
            number("LivingAirHubYd", "AiPlayerbot.LivingAirHubYd", "300", 10, 2000),
            ReadLivingSetting("LivingAirHubs", "AiPlayerbot.LivingAirHubs", ""));
        std::string const air = TortoiseBots::AirArrive::ConfText(s_nearStay.air);
        if (air != s_airSaid)
            TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.LivingAirArrive: %s", air.c_str());
        s_airSaid = air;

        static std::string s_spotsSaid; // T4: world-thread
        s_nearStay.spots = TortoiseBots::ArrivalSpots::ReadConf(
            number("LivingSpotExtra", "AiPlayerbot.LivingSpotExtra", "0", 0, 1),
            ReadLivingSetting("LivingSpotKinds", "AiPlayerbot.LivingSpotKinds", ""),
            number("LivingSpotExtraYd", "AiPlayerbot.LivingSpotExtraYd", "250", 20, 1000),
            number("LivingSpotPickYd", "AiPlayerbot.LivingSpotPickYd", "400", 50, 600),
            number("LivingSpotServiceYd", "AiPlayerbot.LivingSpotServiceYd", "100", 0, 600),
            number("LivingSpotRingCount", "AiPlayerbot.LivingSpotRingCount", "12", 0, 100),
            number("LivingSpotRingMinYd", "AiPlayerbot.LivingSpotRingMinYd", "60", 10, 500),
            number("LivingSpotRingMaxYd", "AiPlayerbot.LivingSpotRingMaxYd", "150", 20, 500),
            number("LivingSpotGapMinMs", "AiPlayerbot.LivingSpotGapMinMs", "500", 0, 60000),
            number("LivingSpotGapMaxMs", "AiPlayerbot.LivingSpotGapMaxMs", "3500", 0, 60000));
        std::string const spots = TortoiseBots::ArrivalSpots::ConfText(s_nearStay.spots);
        if (spots != s_spotsSaid)
            TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.LivingSpotExtra: %s", spots.c_str());
        s_spotsSaid = spots;

        static std::string s_emptySaid; // T4: world-thread
        s_nearStay.empty = TortoiseBots::EmptyTown::ReadConf(
            number("LivingEmptyTown", "AiPlayerbot.LivingEmptyTown", "0", 0, 1),
            number("LivingEmptyTownHeight", "AiPlayerbot.LivingEmptyTownHeight", "80", 0, 5000),
            number("LivingEmptyTownYd", "AiPlayerbot.LivingEmptyTownYd", "900", 600, 3000),
            number("LivingEmptyTownRouteYd", "AiPlayerbot.LivingEmptyTownRouteYd", "1500", 1000, 5000),
            number("LivingEmptyTownRetrySec", "AiPlayerbot.LivingEmptyTownRetrySec", "45", 0, 3600));
        std::string const empty = TortoiseBots::EmptyTown::ConfText(s_nearStay.empty);
        if (empty != s_emptySaid)
            TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.LivingEmptyTown: %s", empty.c_str());
        s_emptySaid = empty;

        uint64_t const readUs = TortoiseBots::HostPerf::NowUs() - readStartUs;
        if (readUs > 5 * 1000)
            TB_LOG_BASIC("TortoiseBots: near stay settings read again slowly us=%llu", static_cast<unsigned long long>(readUs));
    }
    return s_nearStay;
}

// Once at load, with the switch at 0 too: the inns and flight masters with no normal landing spot, and what
// AiPlayerbot.LivingEmptyTown would find for them. For a player standing at the node; it does not judge zones, levels or
// whether somebody would see a nearer spot.
void LogEmptyTowns(uint32_t nowMs)
{
    namespace F = TortoiseBots::FarPark;
    constexpr uint32_t kNamesLogged = 20;
    uint64_t const startUs = TortoiseBots::HostPerf::NowUs();
    DirectorState& d = s_director;
    NearStayConf const& conf = NearStaySettings(nowMs);
    uint32_t nodes = 0, noGoal = 0, empty = 0, wide = 0, nearer = 0, air = 0, none = 0;
    std::string left;
    for (auto const& paper : d.flashPaper)
    {
        F::Node const& n = d.flashNodes[paper.first];
        if ((paper.second != F::PaperKind::Inn && paper.second != F::PaperKind::FlightMaster) || n.map > 1)
            continue;
        ++nodes;
        std::vector<uint32_t> const goals =
            F::Goals(d.flashNodes, n.map, n.x, n.y, LivingDirector().nearRadiusYd, n.z, conf.maxHeightYd);
        if (goals.empty())
        {
            ++noGoal;
            continue;
        }
        TortoiseBots::EmptyTown::Town const town = TortoiseBots::EmptyTown::Look(d.flashNodes, goals,
            {F::Viewer{n.map, n.x, n.y}}, n.map, n.x, n.y, n.z, LivingDirector().hiddenYd, conf.sightYd, conf.maxHeightYd,
            conf.empty, conf.tripMs, false, nullptr); // at load no spot has a record yet
        if (!town.empty)
            continue;
        ++empty;
        if (!town.wide.empty())
            ++wide;
        else if (!town.nearer.empty())
            ++nearer;
        else if (conf.air.on && (TortoiseBots::AirArrive::HubNear(d.airHubs, conf.air, false, n.map, n.x, n.y) ||
            TortoiseBots::AirArrive::HubNear(d.airHubs, conf.air, true, n.map, n.x, n.y)))
            ++air;
        else if (++none <= kNamesLogged)
            left += (left.empty() ? "" : ", ") + d.flashNames[paper.first];
    }
    TB_LOG_BASIC("TortoiseBots: empty towns switch=%u nodes=%u noGoal=%u empty=%u wide=%u near=%u air=%u none=%u us=%llu left=%s",
        conf.empty.on ? 1u : 0u, nodes, noGoal, empty, wide, nearer, air, none,
        static_cast<unsigned long long>(TortoiseBots::HostPerf::NowUs() - startUs), left.empty() ? "-" : left.c_str());
}

// AiPlayerbot.JumpFloorGuard (default 0), read again every 10 s. Bot turns read it through JumpFloor::Guard().
void JumpFloorSettings(uint32_t nowMs)
{
    static uint32_t s_jumpFloorReadMs = 0; // T4: world-thread
    static int s_jumpFloorAsked = -1;      // T4: world-thread
    if (s_jumpFloorAsked >= 0 && WorldTimer::getMSTimeDiff(s_jumpFloorReadMs, nowMs) < 10 * 1000)
        return;
    s_jumpFloorReadMs = nowMs;
    int const asked = std::atoi(ReadLivingSetting("JumpFloorGuard", "AiPlayerbot.JumpFloorGuard", "0").c_str()) == 1 ? 1 : 0;
    if (asked != s_jumpFloorAsked)
        TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.JumpFloorGuard: %d (a jump or knockback that would end under the "
            "floor it began on lands on that floor, or goes back)", asked);
    s_jumpFloorAsked = asked;
    JumpFloor::Guard().store(asked == 1, std::memory_order_relaxed);
}

// The places the city routine goes to: the NPCs and mailboxes a player uses in a city, from the loaded world data. Listed once,
// when the first stay begins. Not one that walks a route or belongs to an event: it may not be there.
std::vector<NearStay::Spot> const& NearStaySpots()
{
    static std::vector<NearStay::Spot> s_nearStaySpots; // T4: world-thread
    static bool s_nearStaySpotsListed = false;          // T4: world-thread
    if (s_nearStaySpotsListed)
        return s_nearStaySpots;
    s_nearStaySpotsListed = true;
    uint32_t const startMs = WorldTimer::getMSTime();
    auto const add = [](uint32_t entry, char const* kind, ai::WorldPosition const& pos)
    {
        if (pos.isValid() && pos.isOverworld())
            s_nearStaySpots.push_back({static_cast<uint32_t>(s_nearStaySpots.size()) + 1, entry, kind, pos.getMapId(),
                pos.getX(), pos.getY(), pos.getZ(), pos.getO()});
    };
    static std::pair<uint32_t, char const*> const kinds[] = {{UNIT_NPC_FLAG_AUCTIONEER, "auctioneer"},
        {UNIT_NPC_FLAG_BANKER, "banker"}, {UNIT_NPC_FLAG_INNKEEPER, "innkeeper"}, {UNIT_NPC_FLAG_TRAINER, "trainer"},
        {UNIT_NPC_FLAG_QUESTGIVER, "quest"}};
    for (auto const* spawn : ai::WorldPosition().GetCreaturesNear())
    {
        CreatureInfo const* const info = spawn ? sObjectMgr.GetCreatureTemplate(spawn->second.creature_id[0]) : nullptr;
        if (!info || (info->flags_extra & CREATURE_FLAG_EXTRA_INVISIBLE) || spawn->second.movement_type == WAYPOINT_MOTION_TYPE)
            continue;
        auto const kind = std::find_if(std::begin(kinds), std::end(kinds),
            [info](auto const& row) { return (info->npc_flags & row.first) != 0; });
        if (kind != std::end(kinds) && !ai::GuidPosition(spawn).GetGameEventId())
            add(info->entry, kind->second, ai::WorldPosition(spawn));
    }
    for (auto const* spawn : ai::WorldPosition().GetGameObjectsNear())
    {
        GameObjectInfo const* const info = spawn ? sObjectMgr.GetGameObjectInfo(spawn->second.id) : nullptr;
        if (info && info->type == GAMEOBJECT_TYPE_MAILBOX && !ai::GuidPosition(spawn).GetGameEventId())
            add(spawn->second.id, "mailbox", ai::WorldPosition(spawn));
    }
    TB_LOG_BASIC("TortoiseBots: near stay lists %u service spots, %u ms", static_cast<uint32_t>(s_nearStaySpots.size()),
        WorldTimer::getMSTimeDiff(startMs, WorldTimer::getMSTime()));
    return s_nearStaySpots;
}

// The player (or test anchor) a parked bot is due at, as it stands now. False: gone, or nowhere to land bots. map is null
// for an anchor with no bot or player there yet: only spots LivingHiddenYd off then.
bool NearPlayerNow(uint32_t playerGuid, TortoiseBots::Director::NearPlayer& p, Map*& map)
{
    using namespace TortoiseBots;
    map = nullptr;
    if (!TestAnchor::IsAnchorId(playerGuid))
    {
        ::Player* const player = sObjectAccessor.FindPlayer(ObjectGuid(HIGHGUID_PLAYER, playerGuid));
        map = player && player->IsInWorld() ? player->FindMap() : nullptr;
        if (!map || map->Instanceable() || !player->GetCachedZoneId())
            return false;
        p = {playerGuid, player->GetMapId(), player->GetPositionX(), player->GetPositionY(), player->GetCachedZoneId(), 0,
            player->GetPositionZ()};
        if (!player->IsTaxiFlying())
            p.openTown = OpenTowns::Store::Instance().Of(player->GetCachedAreaId(), p.zone);
        return true;
    }
    uint32_t const index = TestAnchor::IndexOf(playerGuid);
    if (index >= TestAnchor::Count())
        return false; // asleep: a wake planned before that is let go
    uint32_t const zone = TestAnchorZone(index);
    if (!zone)
        return false;
    TestAnchor::Spot const& anchor = TestAnchor::Get(index);
    p = {playerGuid, anchor.map, anchor.x, anchor.y, zone, 0, anchor.z};
    p.openTown = OpenTowns::Store::Instance().Of(TestAnchorArea(index), zone);
    map = sMapMgr.FindMap(anchor.map, sMapMgr.GetContinentInstanceId(anchor.map, anchor.x, anchor.y));
    return true;
}

// AiPlayerbot.LivingSpotExtra: the place a player stands in, listed the first time bots are due there. size(): no room.
size_t ArrivalPlaceFor(TortoiseBots::Director::NearPlayer const& p, TortoiseBots::ArrivalSpots::Conf const& conf,
    uint32_t nowMs)
{
    namespace Spots = TortoiseBots::ArrivalSpots;
    std::vector<Spots::Place>& places = s_director.spotPlaces;
    size_t const at = Spots::PlaceAt(places, p.map, p.x, p.y);
    if (at < places.size())
        return at;
    if (places.size() >= Spots::kMaxPlaces) // out in the wild a player passes many that have no point of their own
    {
        auto const bare = std::find_if(places.begin(), places.end(),
            [](Spots::Place const& place) { return place.done && !place.tally.Kept(); });
        if (bare == places.end())
            return places.size();
        places.erase(bare);
    }
    Spots::Place place;
    place.map = p.map;
    place.x = p.x;
    place.y = p.y;
    place.z = p.z;
    place.name = ai::WorldPosition(p.map, p.x, p.y, p.z).GetAreaName();
    place.sinceMs = nowMs;
    for (NearStay::Spot const& spot : NearStaySpots())
        if (Spots::Kind const kind = Spots::KindOf(spot.kind); kind != Spots::Kind::None && spot.map == p.map &&
            TortoiseBots::Director::Dist2D(spot.x, spot.y, p.x, p.y) <= conf.extraYd)
            place.todo.push_back({kind, spot.x, spot.y, spot.z, spot.o});
    if (!place.todo.empty() && !IsCapitalZone(p.zone)) // a ring for a small town only: not in a city, not in the wild
    {
        place.ringWanted = conf.ringCount;
        place.ringTries = conf.ringCount * Spots::kRingTries;
    }
    place.done = place.todo.empty();
    places.push_back(std::move(place));
    return places.size() - 1;
}

// The length of the whole walk from a point to a travel node. 0: there is none, or only part of the way.
float ArrivalWalkYd(Map const& map, ai::WorldPosition const& from, AreaTableEntry const* area, ai::WorldPosition const& to)
{
    PathSource source;
    source.map = &map;
    source.terrain = map.GetTerrain();
    source.mapId = from.getMapId();
    source.areaId = area->Id;
    source.zoneId = area->ZoneId ? area->ZoneId : area->Id;
    source.x = from.getX();
    source.y = from.getY();
    source.z = from.getZ();
    source.boundingRadius = 0.4f; // about a player's
    source.canWalk = true;
    source.isPlayer = true;
    PathFinder finder(source);
    ai::WorldPosition::ExcludeSteepSlopes(finder);
    finder.calculate(from.getVector3(), to.getVector3(), false);
    auto const& points = finder.getPath();
    if (finder.getPathType() != PATHFIND_NORMAL || points.size() < 2 ||
        (points.back() - to.getVector3()).magnitude() > TortoiseBots::ArrivalSpots::kPathEndYd)
        return 0.0f;
    float yd = 0.0f;
    for (size_t i = 1; i < points.size(); ++i)
        yd += (points[i] - points[i - 1]).magnitude();
    return std::max(yd, 1.0f);
}

// One point of a place: beside a service (null: in the ring). None: kept, it is a landing point from now on.
TortoiseBots::ArrivalSpots::Drop TryArrivalPoint(TortoiseBots::ArrivalSpots::Place const& place,
    TortoiseBots::ArrivalSpots::Candidate const* service, TortoiseBots::ArrivalSpots::Conf const& conf, Map& map)
{
    namespace F = TortoiseBots::FarPark;
    namespace Spots = TortoiseBots::ArrivalSpots;
    using Drop = Spots::Drop;
    using TortoiseBots::Director::Dist2D;
    DirectorState& d = s_director;
    // In front of the service first, then all round it; the same as FindSpotStand.
    float const angle = !service ? rand_norm_f() * 2.0f * M_PI_F : service->o + (service->tries < 4 ? rand_norm_f() - 0.5f :
        static_cast<float>(service->tries - 4) + rand_norm_f()) * M_PI_F / 2.0f;
    float const reach = service ? 4.0f + rand_norm_f() * 3.0f :
        conf.ringMinYd + rand_norm_f() * (conf.ringMaxYd - conf.ringMinYd);
    float const x = (service ? service->x : place.x) + std::cos(angle) * reach;
    float const y = (service ? service->y : place.y) + std::sin(angle) * reach;
    if (!MaNGOS::IsValidMapCoord(x, y, place.z)) // the core asserts it
        return Drop::Mesh;
    ai::WorldPosition stand(place.map, x, y, service ? service->z : place.z, 0.0f);
    if (!stand.loadMapAndVMap(map.GetInstanceId()))
        return Drop::Mesh;
    if (!service)
    {
        float ground = map.GetHeight(x, y, place.z + 10.0f, true, 50.0f);
        if (ground <= INVALID_HEIGHT) // uphill
            ground = map.GetHeight(x, y, place.z + 40.0f, true, 50.0f);
        if (ground <= INVALID_HEIGHT)
            return Drop::Floor;
        stand.setZ(ground);
    }
    if (!stand.ClosestCorrectPoint(3.0f, 5.0f, map.GetInstanceId()))
        return Drop::Mesh;
    // The nearest mesh can lie outside the search box.
    float const offYd = service ? Dist2D(stand.getX(), stand.getY(), service->x, service->y) :
        Dist2D(stand.getX(), stand.getY(), place.x, place.y);
    if (service ? offYd < Spots::kStandMinYd || offYd > Spots::kStandMaxYd :
        offYd < conf.ringMinYd || offYd > conf.ringMaxYd || Dist2D(stand.getX(), stand.getY(), x, y) > 3.0f)
        return Drop::Moved;
    if (stand.isInWater())
        return Drop::Water;
    float const floor = map.GetHeight(stand.getX(), stand.getY(), stand.getZ() + 1.0f, true, 5.0f);
    if (floor <= INVALID_HEIGHT || std::fabs(stand.getZ() - floor) > Spots::kFloorYd)
        return Drop::Floor;
    if (service && !map.isInLineOfSight(stand.getX(), stand.getY(), stand.getZ() + 2.0f, service->x, service->y,
        service->z + 2.0f, true))
        return Drop::Wall;
    if (Spots::TooClose(d.flashNodes, place.map, stand.getX(), stand.getY(), stand.getZ()))
        return Drop::Close;
    AreaTableEntry const* const area = stand.GetArea();
    if (!area)
        return Drop::Zone;
    std::vector<uint32_t> const links =
        Spots::LinkNodes(d.flashNodes, place.map, stand.getX(), stand.getY(), stand.getZ());
    if (links.empty())
        return Drop::NoNode;
    for (uint32_t const link : links)
    {
        float const walkYd = ArrivalWalkYd(map, stand, area, d.flashPos[link]);
        if (walkYd <= 0.0f)
            continue;
        F::Node n;
        n.map = place.map;
        n.x = stand.getX();
        n.y = stand.getY();
        n.z = stand.getZ();
        n.zone = area->ZoneId ? area->ZoneId : area->Id;
        n.usable = true;
        Spots::Kind const kind = service ? service->kind : Spots::Kind::Ring;
        n.extra = static_cast<uint8_t>(kind);
        std::vector<F::CampMob> campA, campH; // as FillMobLevels does for the travel nodes
        for (HostileSpawn const& mob : d.hostiles)
        {
            if (mob.service || mob.spawn.getMapId() != n.map ||
                !F::InDangerRing(n, mob.spawn.getX(), mob.spawn.getY(), d.mobRingYd) || ai::GuidPosition(mob.spawn).GetGameEventId())
                continue;
            if (mob.alliance)
                campA.push_back(mob.mob);
            if (mob.horde)
                campH.push_back(mob.mob);
        }
        n.mobLevelA = F::CampLevel(campA, d.eliteLevels);
        n.mobLevelH = F::CampLevel(campH, d.eliteLevels);
        for (HostileSpawn const& mob : d.hostiles)
            ListElite(n, mob, d.aggroRate);
        MarkGuarded(n, d.guardYd);
        uint32_t const index = static_cast<uint32_t>(d.flashNodes.size());
        float const straightYd = Dist2D(n.x, n.y, d.flashNodes[link].x, d.flashNodes[link].y);
        d.flashNames.push_back(d.flashNames[link] + " (" + Spots::KindName(kind) + " #" + std::to_string(index) + ")");
        d.flashNodes.push_back(std::move(n));
        d.flashPos.push_back(stand);
        d.flashNodes[link].from.emplace_back(index, std::max(walkYd, straightYd));
        ListLinkWay(link, {{stand.getX(), stand.getY()}, {d.flashNodes[link].x, d.flashNodes[link].y}});
        MarkGuardedLink(d.linkWays.back(), d.guardYd);
        ++d.spotPoints;
        return Drop::None;
    }
    return Drop::Path;
}

// AiPlayerbot.LivingSpotExtra: looks for the landing points of the places listed, one point a tick, the oldest place first.
void ArrivalPlaceStep(TortoiseBots::ArrivalSpots::Conf const& conf, uint32_t nowMs)
{
    namespace Spots = TortoiseBots::ArrivalSpots;
    DirectorState& d = s_director;
    for (Spots::Place& place : d.spotPlaces)
    {
        if (place.done)
            continue;
        Map* const map = sMapMgr.FindMap(place.map, sMapMgr.GetContinentInstanceId(place.map, place.x, place.y));
        if (!map)
            continue; // nobody there yet
        uint64_t const startUs = TortoiseBots::HostPerf::NowUs();
        bool const room = d.spotPoints < Spots::kMaxPoints;
        if (room && !place.todo.empty())
        {
            Spots::Candidate& service = place.todo.back();
            Spots::Drop const drop = TryArrivalPoint(place, &service, conf, *map);
            if (drop == Spots::Drop::None || ++service.tries >= Spots::kStandTries)
            {
                place.tally.Note(service.kind, drop);
                place.todo.pop_back();
            }
        }
        else if (room && place.RingLeft())
        {
            --place.ringTries;
            place.tally.Note(Spots::Kind::Ring, TryArrivalPoint(place, nullptr, conf, *map));
        }
        place.maxStepUs = std::max(place.maxStepUs, TortoiseBots::HostPerf::NowUs() - startUs);
        if (room && (!place.todo.empty() || place.RingLeft()))
            return;
        place.done = true;
        TB_LOG_BASIC("TortoiseBots: arrival place map=%u at=%.0f,%.0f name=%s %s sec=%u maxStepUs=%llu%s", place.map, place.x,
            place.y, place.name.c_str(), place.tally.Text().c_str(), WorldTimer::getMSTimeDiff(place.sinceMs, nowMs) / 1000,
            static_cast<unsigned long long>(place.maxStepUs), room ? "" : " FULL: no more points until a server restart");
        place.todo.clear();
        return;
    }
}

// The next wake to do: at LivingSpotExtra 0 the first, else the first whose place is not in its wait. size(): all wait.
// A wake that waits stays in the list.
size_t NextWake(TortoiseBots::ArrivalSpots::Conf const& conf, uint32_t nowMs)
{
    DirectorState& d = s_director;
    if (!conf.on)
        return 0;
    std::unordered_map<uint32_t, bool> readyOf; // player or anchor
    for (size_t i = 0; i < d.wakes.size(); ++i)
    {
        auto const [answer, first] = readyOf.try_emplace(d.wakes[i].player, true);
        if (first)
        {
            TortoiseBots::Director::NearPlayer p;
            Map* map = nullptr;
            if (NearPlayerNow(d.wakes[i].player, p, map))
                if (size_t const place = ArrivalPlaceFor(p, conf, nowMs); place < d.spotPlaces.size())
                    answer->second = d.spotPlaces[place].Ready(nowMs);
        }
        if (answer->second)
            return i;
    }
    return d.wakes.size();
}

// Is the crowd of this player (or anchor) under half its minimum, by the director's last count?
bool CrowdUnderHalf(uint32_t playerGuid)
{
    for (TortoiseBots::Director::NearCount const& count : s_director.lastNear)
        if (count.guid == playerGuid)
            return count.bots * 2 < count.band.min;
    return false;
}

// AiPlayerbot.LivingSpotExtra: no more wakes for a place than its waits let land before the next plan, so that the rest of
// the budget goes to the other places. A place not listed yet counts by itself; nothing is listed here.
TortoiseBots::FarPark::WakeRoom ArrivalWakeRoom(std::vector<TortoiseBots::Director::NearPlayer> const& players,
    TortoiseBots::ArrivalSpots::Conf const& conf, uint32_t passMs)
{
    TortoiseBots::FarPark::WakeRoom room;
    if (!conf.on)
        return room;
    std::vector<TortoiseBots::ArrivalSpots::Place> const& places = s_director.spotPlaces;
    for (size_t i = 0; i < players.size(); ++i)
    {
        size_t const at = TortoiseBots::ArrivalSpots::PlaceAt(places, players[i].map, players[i].x, players[i].y);
        size_t const place = at < places.size() ? at : places.size() + i;
        room.placeOf.push_back(place);
        uint32_t& left = room.left[place];
        left = std::max(left, TortoiseBots::ArrivalSpots::LandingsIn(conf, passMs, CrowdUnderHalf(players[i].guid)));
    }
    return room;
}

// AiPlayerbot.LivingFarRepark (default 0; needs LivingFarLod 1), read again every 10 s. Nothing to undo at 0: a bot it
// parked is parked like any other.
bool FarReparkOn(uint32_t nowMs)
{
    static uint32_t s_farReparkReadMs = 0; // T4: world thread
    static int s_farReparkAsked = -1;      // T4: world thread
    if (s_farReparkAsked < 0 || WorldTimer::getMSTimeDiff(s_farReparkReadMs, nowMs) >= 10 * 1000)
    {
        s_farReparkReadMs = nowMs;
        int const asked =
            std::atoi(ReadLivingSetting("LivingFarRepark", "AiPlayerbot.LivingFarRepark", "0").c_str()) != 0 ? 1 : 0;
        if (asked != s_farReparkAsked)
            TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.LivingFarRepark: %d (a travel target %s a far bot awake%s)", asked,
                asked ? "no longer keeps" : "keeps", asked && !FarLodOn(nowMs) ? "; LivingFarLod is off, so it does nothing" : "");
        s_farReparkAsked = asked;
    }
    return s_farReparkAsked == 1;
}

// AiPlayerbot.LivingFarGuildAwake (default 0; needs LivingFarLod 1, not LivingFarRepark), read again every 10 s.
bool FarGuildAwakeOn(uint32_t nowMs)
{
    static uint32_t s_farGuildReadMs = 0; // T4: world thread
    static int s_farGuildAsked = -1;      // T4: world thread
    if (s_farGuildAsked < 0 || WorldTimer::getMSTimeDiff(s_farGuildReadMs, nowMs) >= 10 * 1000)
    {
        s_farGuildReadMs = nowMs;
        int const asked =
            std::atoi(ReadLivingSetting("LivingFarGuildAwake", "AiPlayerbot.LivingFarGuildAwake", "0").c_str()) != 0 ? 1 : 0;
        if (asked != s_farGuildAsked)
            TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.LivingFarGuildAwake: %d (a real player online or an open guild "
                "order %s its guild's bots awake%s)", asked, asked ? "keeps" : "does not keep",
                asked && !FarLodOn(nowMs) ? "; LivingFarLod is off, so it does nothing" : "");
        s_farGuildAsked = asked;
    }
    return s_farGuildAsked == 1;
}

// The guilds of the real players online, one between maps too. The test anchor has none.
void AddPlayerGuilds(std::unordered_set<uint32_t>& guilds)
{
    for (auto const& sessionPair : sWorld.GetAllSessions())
    {
        ::WorldSession* const session = sessionPair.second;
        ::Player* const player = session && session->HasNetworkTransport() ? session->GetPlayer() : nullptr;
        if (player && player->GetGuildId())
            guilds.insert(player->GetGuildId());
    }
}

ai::TravelTarget* DirectorTravelTarget(PlayerbotAI* ai)
{
    return ai && ai->GetAiObjectContext() ? ai->GetAiObjectContext()->GetValue<ai::TravelTarget*>("travel target")->Get() : nullptr;
}

// Hand a bot a forced trip to point (SetTarget owns a temporary destination from here). Null: it could not be steered.
::Player* DirectorSteer(::Player* bot, PlayerbotAI* ai, uint32_t guid, ai::WorldPosition const& point, DirectorEnRoute const& trip)
{
    ai::TravelTarget* const target = DirectorTravelTarget(ai);
    if (!bot || !target)
        return nullptr;
    auto* const destination = new ai::TemporaryTravelDestination(point);
    target->SetTarget(destination, destination->getPosition());
    target->SetForced(true); // a temporary destination is only kept while forced; the trip timer lets it go
    // SetTarget keeps the old trip's flight plan and errand: the walk would go to the flight master, or stop up to 10 yd
    // short. Every steer goes to a point, never to an errand, so there is no purpose of its own to keep.
    ServiceTrip::DropOld(ai, target);
    ServiceTrip::ForgetFlags(ai);
    // R153 (no steered bot ever arrived in 42 min): a pool bot away from players is "alone" and
    // only botActiveAlone percent of them run their AI (activity priorities), so most steered bots
    // never walked. "travel once" makes a bot IS_ALWAYS_ACTIVE while it travels, as GoAction and
    // DowntimeService do. The director takes it back when the trip arrives, expires or is lost
    // (CheckStatus never sees a temporary destination arrive).
    DirectorEnRoute entry = trip;
    entry.startMap = bot->GetMapId();
    entry.startX = bot->GetPositionX();
    entry.startY = bot->GetPositionY();
    if (!ai->HasStrategy("travel once", BotState::BOT_STATE_NON_COMBAT))
    {
        ai->ChangeStrategy("+travel once", BotState::BOT_STATE_NON_COMBAT);
        entry.travelOnce = true;
    }
    s_director.enRoute[guid] = entry;
    s_director.failedWalk.erase(guid);
    Overrides::Service::Instance().Register(guid, bot->GetName(), Overrides::Owner::Director,
        entry.toPlayer ? "steer-near" : "steer", entry.sinceMs, kDirectorTripMs, false, entry.travelOnce);
    ++s_director.steered;
    return bot;
}

// Is the bot's travel target still the director's trip to point?
bool DirectorTripIsOurs(ai::TravelTarget* target, ai::WorldPosition const& point)
{
    if (!target || !target->IsForced())
        return false;
    auto* const temp = dynamic_cast<ai::TemporaryTravelDestination*>(target->GetDestination());
    if (!temp)
        return false;
    ai::WorldPosition const* const p = temp->getPosition();
    return p->getMapId() == point.getMapId() && p->getX() == point.getX() && p->getY() == point.getY();
}

// What a bot holds of the things an override sets (BotOverridePolicy.h).
Overrides::Held OverrideHeld(PlayerbotAI* ai)
{
    Overrides::Held held;
    held.travelOnce = ai->HasStrategy("travel once", BotState::BOT_STATE_NON_COMBAT);
    if (ai::TravelTarget* const target = DirectorTravelTarget(ai))
    {
        held.forced = target->IsForced();
        held.active = target->IsActive();
    }
    return held;
}

// Is what the record's owner set over? (The owner itself lets go first where it can.)
bool OverrideIsOver(Overrides::Record const& record, ::Player* bot, PlayerbotAI* ai, bool enRoute)
{
    switch (record.owner)
    {
        case Overrides::Owner::Director:
            return !enRoute;
        case Overrides::Owner::WalkTest:
            return BotActivityLeaseManager::Instance().GetActivity(bot->GetGUIDLow()) != BotActivity::Dungeon;
        case Overrides::Owner::Cmd:
            return !RunReleaseHold::HeldByRun(bot) && !BotCommands::KeepsRunGroup(bot);
        case Overrides::Owner::Downtime:
            return !DowntimeService::IsDowntimeActive(ai);
        default:
        {
            Overrides::Held const held = OverrideHeld(ai);
            return !held.forced || !held.active;
        }
    }
}

// StateGuard: the bot is in its default routine's hands, so what is left on it may be taken back now. A group, a
// fight, a flight, an instance, a run, a hire, a lease and an errand all keep what they have.
bool FreeForRestore(::Player* bot, PlayerbotAI* ai)
{
    if (!bot || !ai || !bot->IsInWorld() || !bot->IsAlive() || bot->IsInCombat() || bot->IsTaxiFlying() ||
        bot->IsBeingTeleported() || bot->GetGroup())
        return false;
    Map* const map = bot->FindMap();
    uint32_t const guidLow = bot->GetGUIDLow();
    return map && !map->Instanceable() && !HireLifecycle::Instance().IsHired(bot->GetObjectGuid()) &&
        !sRandomBotFacade.IsPinnedBot(guidLow) && BotActivityLeaseManager::Instance().IsAvailableForBackground(guidLow) &&
        !RunReleaseHold::HeldByRun(bot) && !BotCommands::KeepsRunGroup(bot) && !DowntimeService::IsDowntimeActive(ai);
}

// S2: a bot on its own travel with no goal. Cheap, so the sweep asks this first.
bool HasNoGoal(PlayerbotAI* ai)
{
    ai::TravelTarget* const target = DirectorTravelTarget(ai);
    return target && (target->GetStatus() == ai::TravelStatus::TRAVEL_STATUS_NONE ||
        target->GetStatus() == ai::TravelStatus::TRAVEL_STATUS_EXPIRED) &&
        ai->HasStrategy("travel", BotState::BOT_STATE_NON_COMBAT);
}

// ... and no move tried, about to be counted stuck (asked of a bot with no goal). Idle seconds, 0: not one.
uint32_t IdleSeconds(PlayerbotAI* ai)
{
    // "move stuck"'s own clock.
    uint32_t const idleSec = ai->GetAiObjectContext()->GetUntypedValue("current position")->LastChangeDelay();
    if (idleSec < Overrides::kIdleRetargetSec ||
        Overrides::TriedToMove(ai->RecentMoverOutcomes(), static_cast<uint32_t>(time(0) / 60)) ||
        !ai->AllowActivity(ALL_ACTIVITY))
        return 0;
    return idleSec;
}

// Opens one parked travel search, unless Unstuck parked it on purpose.
bool OpenTravelPark(ai::AiObjectContext* context, std::string const& key, time_t now)
{
    auto* const park = context->GetValue<time_t>("manual time", key);
    if (park->Get() <= now || Overrides::IsUnstuckPark(park->Get(),
        context->GetValue<time_t>("manual time", ai::UnstuckParkMarkKey(key))->Get()))
        return false;
    park->Set(now);
    return true;
}

// The bot asks for a travel target every turn; it stands because the searches that came back empty are parked. Opens
// them, except those Unstuck parked on purpose. The stuck clock runs on: only a move stops it. Returns the parks opened.
uint32_t OpenTravelSearches(PlayerbotAI* ai)
{
    ai::AiObjectContext* const context = ai->GetAiObjectContext();
    time_t const now = time(0);
    uint32_t opened = 0;
    for (std::string const& key : ai::TravelStarvedParkKeys())
        opened += OpenTravelPark(context, key, now);
    return opened;
}

uint32_t s_nearSampleMs = 0; // the last once-a-second M-near sample
uint32_t s_nearLineMs = 0;   // the window's start
// LOD go/no-go (planner 2026-12-19): the window's pool turn time by band (near/mid/far), and its combat part, on BOTPERF.
uint64_t s_lodUs[3] = {};
uint64_t s_lodCombatUs[3] = {};
uint64_t s_lodRunUs[3] = {}; // ... and its dungeon-run part out of combat
} // namespace

// The override registry's switches and its restore (BotOverrides.h), the latter reusable per bot.
namespace Overrides {
void ReadSwitches()
{
    LivingDirectorConf const& conf = LivingDirector();
    if (!conf.on)
        return; // no director pass to end what is registered
    Service::Instance().SetGuard(conf.stateGuard);
    Service::Instance().Enable();
}

Undo UndoNow(PlayerbotAI* ai, Record const* record, How how)
{
    ai::TravelTarget* const target = DirectorTravelTarget(ai);
    return UndoOf(OverrideHeld(ai), target && target->GetStatus() == ai::TravelStatus::TRAVEL_STATUS_PREPARE, record, how);
}

bool Restore(PlayerbotAI* ai, Undo const& undo)
{
    if (!ai || !undo.Any())
        return false;
    if (undo.travelOnce)
        ai->ChangeStrategy("-travel once", BotState::BOT_STATE_NON_COMBAT);
    if (ai::TravelTarget* const target = undo.target || undo.flags ? DirectorTravelTarget(ai) : nullptr)
    {
        if (undo.target)
            MaNGOS::Singleton<ai::TravelMgr>::Instance().SetNullTravelTarget(target);
        if (undo.flags) // SetNullTravelTarget keeps both
        {
            target->SetForced(false);
            target->SetConditions({});
        }
        ai->GetAiObjectContext()->GetValue<bool>("travel target active")->Reset();
        ai->GetAiObjectContext()->GetValue<bool>("travel target traveling")->Reset();
    }
    return true;
}
} // namespace Overrides

// T4.0, the parallel-turns audit (T4ParallelAudit.h). AiPlayerbot.ParallelInstanceTurns (default 0) is read once, at
// the first pass (restart to change it): 1 runs the eligible dungeon turns serially, batched by instance, under the
// phase flag, so every T4 guard their code reaches is logged.
// T4.2: 2 runs the eligible turns' batches on AiPlayerbot.ParallelInstanceThreads runners at once (T4Pool: the world
// thread and ParallelInstanceThreads - 1 pool threads), still under the guards.
namespace {
std::string ReadT4Setting(char const* shortName, char const* fullName, char const* fallback)
{
    std::string value;
    for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries(shortName))
        if (entry.first == fullName)
            value = entry.second;
    if (value.empty())
        value = sConfig.GetStringDefault(fullName, fallback);
    return value;
}

uint32_t ParallelInstanceThreads()
{
    static uint32_t const threads = []
    {
        int const v = std::atoi(ReadT4Setting("ParallelInstanceThreads", "AiPlayerbot.ParallelInstanceThreads", "4").c_str());
        return static_cast<uint32_t>(std::clamp(v, 1, 16));
    }();
    return threads;
}

uint32_t ParallelInstanceTurnsMode()
{
    static uint32_t const mode = []
    {
        int const v = std::atoi(ReadT4Setting("ParallelInstanceTurns", "AiPlayerbot.ParallelInstanceTurns", "0").c_str());
        uint32_t const m = static_cast<uint32_t>(std::clamp(v, 0, 2));
        if (m == 2)
            sLog.outString("TortoiseBots: run switch AiPlayerbot.ParallelInstanceTurns: 2 (T4.2, read at load: eligible "
                "dungeon turns run in parallel, batched by instance, on %u runners (AiPlayerbot.ParallelInstanceThreads), "
                "under the T4 guards)", ParallelInstanceThreads());
        else
            sLog.outString("TortoiseBots: run switch AiPlayerbot.ParallelInstanceTurns: %s (T4.0 audit, read at load: "
                "eligible dungeon turns run serially, batched by instance, under the T4 guards)", m ? "on" : "off");
        return m;
    }();
    return mode;
}

bool ParallelInstanceTurnsOn()
{
    return ParallelInstanceTurnsMode() != 0;
}

// T5-W W1 (T5Audit.h): AiPlayerbot.ParallelWorldReach (default 533 yd, 100-533), the R of the P1 interior test.
float ParallelWorldReach()
{
    static float const reach = []
    {
        int const v = std::atoi(ReadT4Setting("ParallelWorldReach", "AiPlayerbot.ParallelWorldReach", "533").c_str());
        return static_cast<float>(std::clamp(v, 100, 533));
    }();
    return reach;
}

// T5-W: AiPlayerbot.ParallelWorldTurns (default 0), read once at the first pass (restart to change it).
// 1 = the audit (W1): every due world bot gets a tier each pass, and the P1 and P2 turns run as before (world thread,
// queue order) under the observe-only flag, so the guards log "T5 unsafe:" lines and the deferral sites count the asks
// they would make, with no change in behaviour.
// 2 = parallel (W2, W3's run): the P1 batches, then the P2 batches, each tier one phase on the T4 pool
// (AiPlayerbot.ParallelInstanceThreads runners), after T4's dungeon phase; P3 serially after them, as every turn ran
// before. The grids within 250 yd of a P1/P2 bot are loaded before the phases (2 a pass).
uint32_t ParallelWorldTurnsMode()
{
    static uint32_t const mode = []
    {
        int const v = std::atoi(ReadT4Setting("ParallelWorldTurns", "AiPlayerbot.ParallelWorldTurns", "0").c_str());
        uint32_t const m = static_cast<uint32_t>(std::clamp(v, 0, 2));
        if (m == 2 && sWorld.getConfig(CONFIG_BOOL_GRID_UNLOAD))
            sLog.outError("TortoiseBots: ParallelWorldTurns 2 with GridUnload 1: the pre-loaded grids are not marked "
                "active (Map::LoadGrid), so an idle one may unload in a map update and load again before the next "
                "phase (churn, not a load in a turn); the pre-load is planned for GridUnload 0");
        if (m == 2)
            sLog.outString("TortoiseBots: run switch AiPlayerbot.ParallelWorldTurns: 2 (T5-W parallel, read at load: "
                "world turns tiered P1/P2/P3 each pass at R %.0f yd (AiPlayerbot.ParallelWorldReach); P1 batches by "
                "Map and zone, then P2 by Map, on %u runners; grids pre-loaded; serial-only actions deferred in world turns "
                "whatever AiPlayerbot.SerialOnlyActions says; BOTPERF t5 par=)",
                ParallelWorldReach(), ParallelInstanceThreads());
        else if (m == 1)
            sLog.outString("TortoiseBots: run switch AiPlayerbot.ParallelWorldTurns: 1 (T5-W W1 audit, read at load: "
                "world turns tiered P1/P2/P3 each pass at R %.0f yd (AiPlayerbot.ParallelWorldReach); P1 and P2 turns "
                "run as before under the observe-only flag: \"T5 unsafe:\" lines, would-ask counts, BOTPERF t5)",
                ParallelWorldReach());
        else
            sLog.outString("TortoiseBots: run switch AiPlayerbot.ParallelWorldTurns: 0 (T5-W, read at load: off)");
        return m;
    }();
    return mode;
}

// T4s S-b 5: a pool thread's MySQL client state. A turn that still reaches a synchronous query (the "T4 unsafe: db"
// sites, under the phase lock since S-b 3) runs it on a pool thread, and libmysql wants mysql_thread_init on each thread
// that uses it (the world thread's is WorldRunnable's; one call covers every connection, as there). Ended when the
// thread exits: the pool's join in BotManager::Shutdown (StopT4Pool), while the databases are still up (wow's review:
// not at static destruction, which runs after Master has closed them and ended the MySQL library).
struct T4PoolDbThread
{
    T4PoolDbThread() { WorldDatabase.ThreadStart(); }
    ~T4PoolDbThread() { WorldDatabase.ThreadEnd(); }
};

// Built at the first parallel pass (world thread only), joined by StopT4Pool in BotManager::Shutdown. A pass after
// the stop (none is expected: the bots are gone) gets a pool of no threads, the caller alone.
std::unique_ptr<T4::WorkerPool> s_t4Pool;
bool s_t4PoolStopped = false;

T4::WorkerPool& T4Pool()
{
    if (!s_t4Pool)
        // Named "T4 pool N" (a crash dump's thread list, AiPlayerbot.CrashDumps).
        s_t4Pool.reset(new T4::WorkerPool(s_t4PoolStopped ? 0u : ParallelInstanceThreads() - 1, [](unsigned slot)
        {
            std::string const name = "T4 pool " + std::to_string(slot);
            thread_name(name.c_str());
            uint32_t const tid = NameThreadForDumps(name.c_str());
            sLog.outString("TortoiseBots: %s is thread %u (a dump's thread list)", name.c_str(), tid);
            thread_local T4PoolDbThread dbThread;
            (void)dbThread;
        }));
    return *s_t4Pool;
}

void StopT4Pool()
{
    s_t4PoolStopped = true;
    s_t4Pool.reset(); // joins: each pool thread's T4PoolDbThread ends its MySQL state on the way out
}

std::mutex s_t4Lock;
// T4s S-b: bots whose next turn runs in the serial rest (T4::RequestSerialTurn), and the asks' lines by why.
std::mutex s_t4SerialAskLock;
std::unordered_set<uint32_t> s_t4SerialAsks;
std::unordered_map<std::string, T4::SiteLog> s_t4SerialAskLog;
std::atomic<uint64_t> s_t4SerialAsksTaken{0};

// The pool scan (world thread): true once for a bot that asked, which then stays out of this pass's phase.
bool T4TakeSerialAsk(uint32_t guidLow)
{
    std::lock_guard<std::mutex> guard(s_t4SerialAskLock);
    if (s_t4SerialAsks.erase(guidLow) == 0)
        return false;
    s_t4SerialAsksTaken.fetch_add(1, std::memory_order_relaxed);
    return true;
}
// T4.2: RemoveBot's queue for a removal asked inside a turn, which may be on a pool thread.
std::mutex s_t4RemovalLock;
std::unordered_map<std::string, T4::SiteLog>& T4Sites()
{
    // T4: world-thread (no bot-turn call chain; queued chat commands force a serial turn, b16c0113f)
    static std::unordered_map<std::string, T4::SiteLog> sites;
    return sites;
}

// The audit's own numbers, one line a minute while it runs.
struct T4AuditPerf
{
    std::atomic<uint64_t> turns{0}; // eligible turns run under the flag (counted on the runners at 2)
    uint64_t batches = 0;    // instances whose batch opened
    uint64_t ineligible = 0; // due turns of the pool that were not eligible
    uint64_t masterPending = 0; // of those, turns that would change the bot's master (T4::MasterChangePending)
    uint64_t lifeState = 0;     // of those, a dead or ghost bot, or one asked to resurrect (T4s S-a)
    uint64_t commands = 0;      // of those, a bot with chat commands queued (T4s S-a 2)
    uint64_t mayLeave = 0;      // of those, a grouped bot free to leave its group on its own (T4s S-a 4)
    uint32_t lineMs = 0;
};
T4AuditPerf s_t4Perf;

// T4.2's own numbers for the "T4 parallel:" line, the last minute's, kept on the world thread.
struct T4ParallelPerf
{
    uint64_t passes = 0;     // passes with a parallel phase
    uint64_t batches = 0;    // batches run
    uint64_t cut = 0;        // batches the budget left for a later pass
    uint64_t turns = 0;      // turns run in the phase
    uint64_t wallUs = 0;     // the phases' wall time
    uint64_t busyUs = 0;     // the runners' time in batches, summed
    uint64_t maxBatchUs = 0; // the slowest batch
    // ... and what it was: its map/instance (T4BatchKey), turns run, this runner's waits on the counted locks
    // (LockWait::ThreadWaitUs) and the phase lock's waits by every runner while it ran (T4::PhaseLockWaitUs delta).
    uint64_t maxBatchKey = 0;
    uint32_t maxBatchTurns = 0;
    uint64_t maxBatchLockUs = 0;
    uint64_t maxBatchPhaseUs = 0;
    uint32_t lineMs = 0;
};
T4ParallelPerf s_t4Par;

// One runner's slowest batch of a phase (written by that runner only).
struct T4SlowBatch
{
    uint64_t us = 0;
    uint64_t key = 0;
    uint32_t turns = 0;
    uint64_t lockUs = 0;
    uint64_t phaseUs = 0;
};

// T4::MasterChangePending for a live bot (a group member that is no module bot counts as a real player).
bool T4MasterPending(::Player* bot, PlayerbotAI* ai)
{
    if (!bot || !ai)
        return false;
    ::Player* const master = ai->GetMaster();
    bool const hasMaster = master && master != bot;
    Group* const group = bot->GetGroup();
    ObjectGuid const leader = group ? group->GetLeaderGuid() : ObjectGuid();
    bool human = false;
    if (group)
        for (Group::MemberSlot const& slot : group->GetMemberSlots())
            human = human || !BotManager::Instance().IsBot(slot.guid);
    return T4::MasterChangePending(hasMaster, hasMaster && master->GetObjectGuid() == leader, group != nullptr,
        group && leader == bot->GetObjectGuid(), human);
}

// The batch of a due pool bot's turn under T4.0's phase-1 rule: in a dungeon copy, in the world, not teleporting, not
// on a taxi or transport, every group member in the same copy (or offline), and no master in another copy; and (T4.2)
// no master change due in the turn (T4MasterPending); (T4s S-a) alive and not asked to resurrect, as a release, a
// corpse run or a resurrect changes the group, teleports far and saves synchronously; and (S-b) no serial turn asked.
// 0: the turn stays in the serial rest.
bool T4LifeStatePending(::Player* bot)
{
    return !bot->IsAlive() || bot->IsRessurectRequested();
}

// T4s S-a 4 (R135 23:32:37, Mathan, map 36 instance 915: "group write in its turn (diff)" with ClearBotMaster and
// ReleaseMaster in the same turn). A grouped bot that is not hired, not in a commanded or run-kept group and not on a
// dungeon crew's lease may leave the group on its own: LeaveFarAwayAction (and the "master left the party" roll, the
// same gate, ai::FarAwayLeaveAllowed) runs HandleGroupDisbandOpcode and clears its durable master in its turn. That is
// a bot whose run was released (the driver's STOPNOW teardown, a capacity step-down's unbind, a first-wave cut) while
// it is still in the copy. It runs serially until it is out of the group; a bound run's bots never match.
bool T4MayLeaveGroup(::Player* bot)
{
    return bot->GetGroup() && ::ai::FarAwayLeaveAllowed(
        HireLifecycle::Instance().IsHired(bot->GetObjectGuid()), BotCommands::KeepsRunGroup(bot),
        KeepsGroup(BotActivityLeaseManager::Instance().GetActivity(bot->GetGUIDLow())));
}

uint64_t T4BatchKey(::Player* bot, PlayerbotAI* ai)
{
    if (!bot || !bot->IsInWorld() || bot->IsBeingTeleported() || bot->IsTaxiFlying() || bot->GetTransport())
        return 0;
    if (T4LifeStatePending(bot))
        return 0;
    // T4s S-a 2: a queued chat command (a whisper, `.bot party <cmd>`: the driver's reset, leave or logout on a reused
    // group) runs in the bot's turn and may reset its AI from the DB, leave the group or log it out. R128 18:31:59
    // instance 666: "left the world in its turn", "group write in its turn", "db ResetAiAction.cpp:39". Run orders
    // do not use the queue, so a dungeon turn stays parallel; the commands run serially, as before T4.
    if (ai && ai->QueuedChatCommandCount())
        return 0;
    Map* const map = bot->FindMap();
    if (!map || !map->IsDungeon())
        return 0;
    if (T4MayLeaveGroup(bot))
        return 0;
    uint32_t const mapId = map->GetId();
    uint32_t const instanceId = map->GetInstanceId();
    if (Group* const group = bot->GetGroup())
        for (Group::MemberSlot const& slot : group->GetMemberSlots())
        {
            ::Player* const member = sObjectAccessor.FindPlayerNotInWorld(slot.guid);
            if (member && (!member->IsInWorld() || member->IsBeingTeleported() || member->GetMapId() != mapId ||
                    member->GetInstanceId() != instanceId))
                return 0;
        }
    if (ai)
        if (::Player* const master = ai->GetMaster())
            if (master != bot && (master->GetMapId() != mapId || master->GetInstanceId() != instanceId))
                return 0;
    if (T4MasterPending(bot, ai))
        return 0;
    if (T4TakeSerialAsk(bot->GetGUIDLow()))
        return 0;
    return (static_cast<uint64_t>(mapId) << 32) | instanceId;
}

// T5-W W1 (T5Audit.h): the world turns' audit numbers, the minute's, for the BOTPERF t5 line. World thread (the pool
// scan, the observe-only turns and the line), except the locked part below.
struct T5Perf
{
    uint64_t passes = 0;            // passes with due world turns
    T5::PassShape sum;              // the passes' due world turns by tier, and batches, summed
    uint64_t maxBatch = 0;          // the largest P1 batch of any pass (turns) ...
    uint64_t maxBatchPassTotal = 0; // ... and that pass's due world turns
    double planTime = 0.0;          // the passes' parallel time by the plan's rule (turns), summed
    double balancedTime = 0.0;      // ... with each tier's floor at its largest batch
    uint64_t rest[static_cast<std::size_t>(T5::Rest::Count)] = {}; // P3 by why
    uint64_t served = 0;            // P1 and P2 turns run under the observe-only flag
    uint64_t maxBatchUs = 0;        // the largest batch's served time in one pass ...
    uint64_t maxBatchKey = 0;       // ... and its batch
    uint64_t reprobes = 0;          // interior probes run (cache misses) ...
    uint64_t probes = 0;            // ... the points they read ...
    uint64_t probeUs = 0;           // ... and their time
    uint64_t preloads = 0;          // W2: grids pre-loaded before the phases (at 1: counted as if loaded) ...
    uint64_t preloadUs = 0;         // ... and their time (0 at 1)
    // W2, ParallelWorldTurns 2: the world phases (P1 and P2 each one a pass).
    uint64_t parPhases = 0;
    uint64_t parBatches = 0;        // batches run ...
    uint64_t parCut = 0;            // ... and left by the budget (their turns stay due)
    uint64_t parTurnCut = 0;        // turns of a started batch left by the per-turn budget check (stay due)
    uint64_t parTurns = 0;
    uint64_t parWallUs = 0;
    uint64_t parBusyUs = 0;         // the runners' batch time summed: busy / wall = runners at work on average
    uint64_t parLockUs = 0;         // the phase lock's wait inside the world phases
    uint32_t lineMs = 0;
};
T5Perf s_t5Perf;
uint32_t s_t5PreloadLeft = 0;          // this pass's pre-loads left (T5::kPreloadGridsPerPass); world thread
std::set<uint64_t> s_t5VirtualGrids;   // at 1, the grids counted as pre-loaded (they never load): kept, as at 2
std::unordered_map<uint32_t, T5::Interior> s_t5Interior; // by guid low; world thread (the pool scan)
std::set<uint64_t> s_t5WouldPreload; // the minute's unloaded grids within 250 yd of a probed bot (map << 32 | x << 16 | y)
// Written from inside a turn under the flag (the would-ask counts, the reach probe): locked, a leaf lock.
std::mutex s_t5Lock;
std::map<std::string, uint64_t> s_t5WouldAsk;
T5::ReachHist s_t5Reach;
uint64_t s_t5BeyondR = 0;
// The "T5 unsafe:" sites, apart from T4's (s_t4Lock): a transparent comparator finds a hit by its literal with no
// string built; only a site's first hit inserts.
std::map<std::string, T4::SiteLog, std::less<>> s_t5Sites;
uint64_t s_t5AuditUs = 0; // the pool scan's T5 work (classify, probes, the pass shape), the minute's; world thread

// The bot's P1 zone at R: all 8 compass points at R + kProbeMarginYd loaded and in its zone; 0 = not interior. Cached
// per bot (T5Audit.h). The probe never loads terrain: an unloaded point is an edge. A probe also notes the unloaded
// grids within 250 yd (the would-preload count). World thread.
uint32_t T5InteriorZone(::Player* bot, Map* map, uint32_t nowMs)
{
    float const x = bot->GetPositionX(), y = bot->GetPositionY();
    T5::Interior& cached = s_t5Interior[bot->GetGUIDLow()];
    if (!T5::NeedsProbe(cached, map->GetId(), map->GetInstanceId(), x, y, nowMs))
        return cached.zone;
    uint64_t const startUs = TortoiseBots::HostPerf::NowUs();
    cached.valid = true;
    cached.mapId = map->GetId();
    cached.instanceId = map->GetInstanceId();
    cached.x = x;
    cached.y = y;
    cached.atMs = nowMs;
    uint32_t const zone = bot->GetCachedZoneId();
    TerrainInfo const* const terrain = map->GetTerrain();
    float const z = bot->GetPositionZ();
    float const r = ParallelWorldReach() + T5::kProbeMarginYd;
    bool interior = zone != 0 && terrain != nullptr;
    for (int i = 0; i < 8 && interior; ++i)
    {
        float const a = static_cast<float>(i) * 0.78539816f; // i * 45 degrees
        float const px = x + r * std::cos(a), py = y + r * std::sin(a);
        ++s_t5Perf.probes;
        interior = MaNGOS::IsValidMapCoord(px, py) && map->IsLoaded(px, py) && terrain->GetZoneId(px, py, z) == zone;
    }
    cached.zone = interior ? zone : 0;
    for (int i = -1; i < 8; ++i)
    {
        float const a = static_cast<float>(i) * 0.78539816f;
        float const px = i < 0 ? x : x + 250.0f * std::cos(a), py = i < 0 ? y : y + 250.0f * std::sin(a);
        if (!MaNGOS::IsValidMapCoord(px, py) || map->IsLoaded(px, py))
            continue;
        GridPair const grid = MaNGOS::ComputeGridPair(px, py);
        s_t5WouldPreload.insert((static_cast<uint64_t>(map->GetId()) << 32) |
            (static_cast<uint64_t>(grid.x_coord & 0xFFFFu) << 16) | (grid.y_coord & 0xFFFFu));
    }
    ++s_t5Perf.reprobes;
    s_t5Perf.probeUs += TortoiseBots::HostPerf::NowUs() - startUs;
    return cached.zone;
}

// W2 (coder 2's review): calls f(px, py) at the sample points of the box the core loads around (x, y) on map
// (T5::PreloadHalfSide, PreloadSteps: one point in every grid the box touches); stops and returns false when f does.
template <class F>
bool T5ForGridBox(Map* map, float x, float y, F&& f)
{
    float const half = T5::PreloadHalfSide(map->GetGridActivationDistance());
    uint32_t const steps = T5::PreloadSteps(half);
    float const step = 2.0f * half / static_cast<float>(steps);
    for (uint32_t i = 0; i <= steps; ++i)
        for (uint32_t j = 0; j <= steps; ++j)
        {
            float const px = x - half + step * static_cast<float>(i);
            float const py = y - half + step * static_cast<float>(j);
            if (MaNGOS::IsValidMapCoord(px, py) && !f(px, py))
                return false;
        }
    return true;
}

// W2 (race-hunt 1): Map::EnsureGridLoaded takes no lock, and a grid's load also loads its terrain and navmesh tile
// (Map::EnsureGridCreated -> LoadMapAndVMap -> MMapManager::loadMap: dtNavMesh::addTile, which races another runner's
// path query). So before the phases every object grid of the box the core loads around a P1/P2 bot (T5ForGridBox) is
// loaded here, on the world thread, at most kPreloadGridsPerPass a pass; true when all are loaded. At 1 nothing loads:
// a grid is counted as if it were (s_t5VirtualGrids, kept, as a real load is with GridUnload 0), so the P3 "grids"
// share matches 2's. Map::LoadGrid does not mark the grid active or reset its expiry (EnsureGridLoadedAtEnter does):
// with GridUnload 0 (this server) nothing unloads; with 1 an idle grid may unload in a map update and load again here
// (the load line warns). A load inside a turn is still reported ("grid load" / "navmesh tile load").
bool T5EnsureGrids(::Player* bot, Map* map)
{
    bool const load = ParallelWorldTurnsMode() == 2;
    return T5ForGridBox(map, bot->GetPositionX(), bot->GetPositionY(), [&](float px, float py)
    {
        if (map->IsLoaded(px, py))
            return true;
        GridPair const grid = MaNGOS::ComputeGridPair(px, py);
        uint64_t const key = (static_cast<uint64_t>(map->GetId()) << 32) |
            (static_cast<uint64_t>(grid.x_coord & 0xFFFFu) << 16) | (grid.y_coord & 0xFFFFu);
        if (!load && s_t5VirtualGrids.count(key))
            return true;
        if (!s_t5PreloadLeft)
            return false;
        --s_t5PreloadLeft;
        ++s_t5Perf.preloads;
        if (!load)
        {
            s_t5VirtualGrids.insert(key);
            return true;
        }
        uint64_t const startUs = TortoiseBots::HostPerf::NowUs();
        map->LoadGrid(Cell(MaNGOS::ComputeCellPair(px, py)));
        s_t5Perf.preloadUs += TortoiseBots::HostPerf::NowUs() - startUs;
        return true;
    });
}

struct T5Turn
{
    T5::Tier tier = T5::Tier::None;
    uint64_t key = 0;
    T5::Rest rest = T5::Rest::None;
    std::vector<uint32_t> related; // W2b: a P1/P2 bot's group members and master (guid lows), for ReportOtherPlayer
};

// A due bot's tier (T5Audit.h): None off the continents; P3 with its why (T4BatchKey's rules, then the group and master
// on another Map object, then a serial-turn ask, taken last); else P1 by (Map, zone) when it, its group's members and
// its master are interior to the same zone, or P2 by Map. World thread (the pool scan).
T5Turn T5Classify(::Player* bot, PlayerbotAI* ai, uint32_t nowMs)
{
    T5Turn turn;
    if (!bot || !bot->IsInWorld())
        return turn;
    Map* const map = bot->FindMap();
    if (!map || map->Instanceable())
        return turn;
    turn.tier = T5::Tier::P3;
    auto rest = [&turn](T5::Rest why) { turn.rest = why; return turn; };
    if (bot->IsBeingTeleported() || bot->IsTaxiFlying() || bot->GetTransport())
        return rest(T5::Rest::Moving);
    if (T4LifeStatePending(bot))
        return rest(T5::Rest::LifeState);
    if (ai && ai->QueuedChatCommandCount())
        return rest(T5::Rest::Commands);
    if (T4MayLeaveGroup(bot))
        return rest(T5::Rest::MayLeave);
    // A real player in the group, or as the master: serial, as in T4 (T4MasterPending says the same; named apart).
    // So two bots of one group never act on the same human from two runners (invites, trades, whispers).
    {
        bool human = false;
        if (Group* const group = bot->GetGroup())
            for (Group::MemberSlot const& slot : group->GetMemberSlots())
                human = human || !BotManager::Instance().IsBot(slot.guid);
        if (ai)
            if (::Player* const master = ai->GetMaster())
                human = human || (master != bot && !BotManager::Instance().IsBot(master->GetObjectGuid()));
        if (human)
            return rest(T5::Rest::Human);
    }
    if (T4MasterPending(bot, ai))
        return rest(T5::Rest::MasterPending);
    uint32_t const mapId = map->GetId();
    uint32_t const instanceId = map->GetInstanceId();
    uint32_t const zone = T5InteriorZone(bot, map, nowMs);
    T5::Tier tier = zone ? T5::Tier::P1 : T5::Tier::P2;
    if (Group* const group = bot->GetGroup())
        for (Group::MemberSlot const& slot : group->GetMemberSlots())
        {
            ::Player* const member = sObjectAccessor.FindPlayerNotInWorld(slot.guid);
            if (!member || member == bot)
                continue;
            if (!member->IsInWorld() || member->IsBeingTeleported() || member->GetMapId() != mapId ||
                member->GetInstanceId() != instanceId)
                return rest(T5::Rest::GroupMaps);
            if (tier == T5::Tier::P1 && T5InteriorZone(member, map, nowMs) != zone)
                tier = T5::Tier::P2;
        }
    if (ai)
        if (::Player* const master = ai->GetMaster())
            if (master != bot)
            {
                if (!master->IsInWorld() || master->GetMapId() != mapId || master->GetInstanceId() != instanceId)
                    return rest(T5::Rest::MasterMap);
                if (tier == T5::Tier::P1 && T5InteriorZone(master, map, nowMs) != zone)
                    tier = T5::Tier::P2;
            }
    // The serial ask first (coder 2's review): a bot going to P3 anyway spends none of the pass's pre-loads.
    if (T4TakeSerialAsk(bot->GetGUIDLow()))
        return rest(T5::Rest::SerialAsk);
    if (!T5EnsureGrids(bot, map))
        return rest(T5::Rest::Grids);
    turn.tier = tier;
    turn.key = T5::PackKey(tier, mapId, instanceId, zone);
    if (Group* const group = bot->GetGroup())
        for (Group::MemberSlot const& slot : group->GetMemberSlots())
            if (slot.guid.GetCounter() != bot->GetGUIDLow())
                turn.related.push_back(slot.guid.GetCounter());
    if (ai)
        if (::Player* const master = ai->GetMaster())
            if (master != bot)
                turn.related.push_back(master->GetGUIDLow());
    return turn;
}
} // namespace

// make park's one line per wave (telemetry register row 12: it was one line per bot, ~600 an hour): parks and
// releases are summed and logged once the wave has been quiet for kParkWaveQuietMs, from the pool scan.
namespace {
constexpr uint32_t kParkWaveQuietMs = 5000;
struct ParkWave
{
    uint32_t parked = 0;
    uint32_t parkedNotInWorld = 0;
    uint32_t notParked = 0;
    std::string notParkedNames; // the first few, for the run logs (wow review of 1f45a5248)
    std::map<std::string, uint32_t> released; // by reason
    uint64_t releasedSecs = 0;
    uint32_t releasedCount = 0;
    uint32_t lastEventMs = 0;
};
ParkWave s_parkWave;

void NoteParkEvent()
{
    s_parkWave.lastEventMs = WorldTimer::getMSTime();
    if (!s_parkWave.lastEventMs)
        s_parkWave.lastEventMs = 1;
}

void NoteParkRelease(char const* why, uint32_t heldMs)
{
    ++s_parkWave.released[why];
    ++s_parkWave.releasedCount;
    s_parkWave.releasedSecs += heldMs / 1000;
    NoteParkEvent();
}

void FlushParkWave(uint32_t nowMs)
{
    if (!s_parkWave.lastEventMs || WorldTimer::getMSTimeDiff(s_parkWave.lastEventMs, nowMs) < kParkWaveQuietMs)
        return;
    std::string line = "TortoiseBots: make park: " + std::to_string(s_parkWave.parked) + " parked (" +
        std::to_string(s_parkWave.parkedNotInWorld) + " not in the world yet), " +
        std::to_string(s_parkWave.notParked) + " not (not registered" +
        (s_parkWave.notParkedNames.empty() ? std::string() : ": " + s_parkWave.notParkedNames) + "); released " +
        std::to_string(s_parkWave.releasedCount);
    if (s_parkWave.releasedCount)
    {
        line += " (";
        bool first = true;
        for (auto const& why : s_parkWave.released)
        {
            line += (first ? "" : ", ") + std::to_string(why.second) + " " + why.first;
            first = false;
        }
        line += ", held " + std::to_string(s_parkWave.releasedSecs / s_parkWave.releasedCount) + " s on average)";
    }
    sLog.outString("%s", line.c_str());
    s_parkWave = ParkWave{};
}
} // namespace

bool BotManager::IsParked(ObjectGuid guid) const
{
    uint32_t key = 0;
    return BotRegistryKey(guid.GetRawValue(), key) && m_parked.count(key);
}

void BotManager::ParkBot(ObjectGuid guid)
{
    uint32_t key = 0;
    ::Player* const bot = sObjectAccessor.FindPlayerNotInWorld(guid);
    if (!BotRegistryKey(guid.GetRawValue(), key) || !m_bots.count(key))
    {
        // A park that did not take shows in the run logs (wow review of 1f45a5248): in the wave's line, by name.
        if (s_parkWave.notParked < 5)
            s_parkWave.notParkedNames += (s_parkWave.notParkedNames.empty() ? "" : ", ") +
                (bot ? std::string(bot->GetName()) : std::to_string(guid.GetCounter()));
        ++s_parkWave.notParked;
        NoteParkEvent();
        return;
    }
    ParkedBot& parked = m_parked[key];
    parked.sinceMs = WorldTimer::getMSTime();
    if (!parked.sinceMs)
        parked.sinceMs = 1;
    parked.held = 0;
    parked.name = bot ? bot->GetName() : std::to_string(key);
    if (bot && bot->IsInWorld())
    {
        bot->StopMoving();
        bot->GetMotionMaster()->Clear();
    }
    else
        ++s_parkWave.parkedNotInWorld;
    ++s_parkWave.parked;
    NoteParkEvent();
}

// W2b (planner, from coder 2's triage of "player GuidPosition::GetPlayer (beyond R)"): this pass's P1/P2 batch keys by
// bot, and each P1/P2 bot's group members and master. Written by the pool scan (world thread) before the phases and
// only read in them.
std::unordered_map<uint32_t, uint64_t> s_t5PassKey;                   // T4: world-thread writes, read-only in the phase
std::unordered_map<uint32_t, std::vector<uint32_t>> s_t5PassRelated; // T4: world-thread writes, read-only in the phase
// The world turn's own batch key and AI (the runner's thread; runTurn sets them before the turn and clears them after).
thread_local uint64_t t_turnKey = 0;
thread_local PlayerbotAI* t_turnAi = nullptr;

namespace T4 {
void ReportUnsafe(const char* site)
{
    BotInPhase const bot = PhaseBot();
    char const* const name = site ? site : "?";
    uint32_t const nowMs = WorldTimer::getMSTime();
    uint32_t since = 0;
    uint32_t hits = 0;
    {
        std::lock_guard<std::mutex> guard(s_t4Lock);
        // T5-W W1: a world turn's hits are counted apart from a dungeon turn's at the same site, without building a
        // key string per hit (they come from nearly every world turn in the audit).
        SiteLog* found = nullptr;
        if (bot.tier)
        {
            auto it = s_t5Sites.find(name);
            if (it == s_t5Sites.end())
                it = s_t5Sites.emplace(name, SiteLog{}).first;
            found = &it->second;
        }
        else
            found = &T4Sites()[name];
        SiteLog& log = *found;
        if (!NoteHit(log, nowMs))
            return;
        since = log.sinceLine;
        hits = log.hits;
        log.sinceLine = 0;
    }
    if (bot.tier)
        sLog.outString("TortoiseBots: T5 unsafe: %s bot=%s map=%u zone=%u tier=P%u (%u since its last line, %u in all)",
            name, bot.name ? bot.name : "?", bot.mapId, bot.zone, static_cast<uint32_t>(bot.tier), since, hits);
    else
        sLog.outString("TortoiseBots: T4 unsafe: %s bot=%s map=%u instance=%u (%u since its last line, %u in all)", name,
            bot.name ? bot.name : "?", bot.mapId, bot.instanceId, since, hits);
}

void ReportOtherMap(const char* site, uint32_t mapId, uint32_t instanceId)
{
    BotInPhase const& bot = PhaseBot();
    if (mapId == bot.mapId && instanceId == bot.instanceId)
        return;
    ReportUnsafe(site);
}

void ReportOtherPlayer(const char* site, uint32_t guidLow, uint32_t mapId, uint32_t instanceId, float x, float y)
{
    BotInPhase const& bot = PhaseBot();
    // W2b: a world turn's line names its last executed action ("<site> last=<action>"), as refusedBy does.
    auto named = [&](std::string line)
    {
        if (bot.tier && t_turnAi)
            line += " last=" + t_turnAi->LastActionName();
        return line;
    };
    if (mapId != bot.mapId || instanceId != bot.instanceId)
    {
        ReportUnsafe(named(site ? site : "?").c_str());
        return;
    }
    // T5-W W1: in a P1 turn a player beyond R from the bot stands on another batch's ground.
    if (bot.tier != static_cast<uint8_t>(T5::Tier::P1))
        return;
    float const dx = x - bot.x, dy = y - bot.y;
    float const reach = ParallelWorldReach();
    if (dx * dx + dy * dy <= reach * reach)
        return;
    // W2b: unless it runs in this turn's batch (its key this pass is the turn's), or is the bot's group member or
    // master (T5Classify keeps those with the bot): what remains is a reach into another batch.
    if (guidLow == bot.guidLow)
        return;
    auto const key = s_t5PassKey.find(guidLow);
    if (key != s_t5PassKey.end() && t_turnKey && key->second == t_turnKey)
        return;
    auto const related = s_t5PassRelated.find(bot.guidLow);
    if (related != s_t5PassRelated.end() &&
        std::find(related->second.begin(), related->second.end(), guidLow) != related->second.end())
        return;
    ReportUnsafe(named(std::string(site ? site : "?") + " (beyond R)").c_str());
}

bool NoteStaticInit(const char* site)
{
    if (ReportingPhase())
        ReportUnsafe(site);
    return true;
}

void NoteWouldAsk(const char* why)
{
    std::lock_guard<std::mutex> guard(s_t5Lock);
    ++s_t5WouldAsk[why ? why : "?"];
}

void RequestSerialTurn(uint32_t guidLow, const char* why)
{
    if (!guidLow)
        return;
    char const* const name = why ? why : "?";
    BotInPhase const bot = PhaseBot();
    uint32_t const nowMs = WorldTimer::getMSTime();
    uint32_t since = 0;
    uint32_t hits = 0;
    {
        std::lock_guard<std::mutex> guard(s_t4SerialAskLock);
        s_t4SerialAsks.insert(guidLow);
        SiteLog& log = s_t4SerialAskLog[name];
        if (!NoteHit(log, nowMs))
            return;
        since = log.sinceLine;
        hits = log.hits;
        log.sinceLine = 0;
    }
    sLog.outString("TortoiseBots: T4 serial turn asked: %s bot=%s map=%u instance=%u (%u since its last line, %u in "
        "all, %llu taken since start)", name, bot.name ? bot.name : "?", bot.mapId, bot.instanceId, since, hits,
        static_cast<unsigned long long>(s_t4SerialAsksTaken.load(std::memory_order_relaxed)));
}
} // namespace T4

uint64_t TakeAmmoInitRuns();    // PlayerbotAI.cpp: BOTPERF t5 ammoInit=[ran=]
uint64_t TakeAmmoThrownSkips(); // PlayerbotAI.cpp: BOTPERF t5 ammoInit=[thrownSkip=]

namespace T5 {
uint32_t WorldTurnsMode()
{
    return ParallelWorldTurnsMode();
}

void NoteTurnWrite(char const* kind, uint32_t mapId, float x, float y)
{
    if (!T4::ReportingPhase())
        return;
    T4::BotInPhase const& bot = T4::PhaseBot();
    if (!bot.tier || mapId != bot.mapId)
        return;
    float const dx = x - bot.x, dy = y - bot.y;
    float const yd = std::sqrt(dx * dx + dy * dy);
    bool const beyond = bot.tier == static_cast<uint8_t>(Tier::P1) && yd > ParallelWorldReach();
    {
        std::lock_guard<std::mutex> guard(s_t5Lock);
        s_t5Reach.Add(yd);
        if (beyond)
            ++s_t5BeyondR;
    }
    if (beyond)
        T4::ReportUnsafe((std::string("write beyond R (") + (kind ? kind : "?") + ")").c_str());
}

namespace {
// The world turn's bot (T5Audit.h AllowTeleport): null off a world turn, and for another player (reported).
T4::BotInPhase const* WorldTurnBotOf(::Player* player, char const* otherSite)
{
    if (!player || !T4::ReportingPhase())
        return nullptr;
    T4::BotInPhase const& bot = T4::PhaseBot();
    if (!bot.tier)
        return nullptr; // a dungeon turn: T4's rules
    if (bot.guidLow != player->GetGUIDLow())
    {
        T4::ReportUnsafe(otherSite);
        return nullptr;
    }
    return &bot;
}
}

// W2 (wow's review): the gate's refusals by the turn's last action, "<why>:<action>" (at 1: the ones mode 2 would
// refuse), for BOTPERF t5 refusedBy=; so the soak shows which paths hit it. Rare: a lock and a map.
std::mutex s_refusedByLock;
std::map<std::string, uint64_t> s_refusedBy; // T4: locked (s_refusedByLock)

// W2b: the turn's own teleports as AllowTeleport judged them (the runner's thread; runTurn clears it before the turn and
// reads it after): 0 none, 1 every one allowed in the batch (inside R, into a loaded box), 2 one it would refuse.
thread_local uint8_t t_turnTeleport = 0;
// W2b (planner's follow-up): the turn acknowledged a near teleport asked before it (updateOneBot's headless ack: a spell
// or an earlier turn's request); the move lands in this turn with no hook call in it.
thread_local bool t_turnTeleportAck = false;

void NoteRefusal(::Player* player, char const* why)
{
    if (!T4::InParallelBotPhase() && !T4::ObservingPhase())
        return;
    // W2b: the action running now (PlayerbotAI's executed-action ring), not Engine::GetLastAction (the action log's
    // text, which also arms the log for the bot).
    std::string action = "-";
    if (::PlayerbotAI* const ai = PlayerbotAIStorage::Instance().GetAI(player))
        action = ai->LastActionName();
    std::string key = std::string(why) + ":" + action;
    std::replace(key.begin(), key.end(), ' ', '_');
    std::lock_guard<std::mutex> lock(s_refusedByLock);
    ++s_refusedBy[key];
}

// The window's refusals, "a=n,b=n" (most first), and a reset.
std::string TakeRefusedBy()
{
    std::vector<std::pair<std::string, uint64_t>> rows;
    {
        std::lock_guard<std::mutex> lock(s_refusedByLock);
        rows.assign(s_refusedBy.begin(), s_refusedBy.end());
        s_refusedBy.clear();
    }
    std::sort(rows.begin(), rows.end(), [](auto const& a, auto const& b) { return a.second > b.second; });
    std::string out;
    for (auto const& row : rows)
        out += (out.empty() ? "" : ",") + row.first + "=" + std::to_string(row.second);
    return out;
}

// The gate's rule for a move of the turn's bot to (mapId, x, y): the why it waits for a serial turn, null if the move
// stays in its batch (another map; past R in a P1 turn; a destination box not all loaded).
char const* TeleportRefusal(T4::BotInPhase const& bot, ::Player* player, uint32_t mapId, float x, float y)
{
    if (mapId != player->GetMapId())
        return "teleport far";
    float const dx = x - bot.x, dy = y - bot.y;
    float const reach = ParallelWorldReach();
    Map* const map = player->FindMap();
    if (bot.tier == static_cast<uint8_t>(Tier::P1) && dx * dx + dy * dy > reach * reach)
        return "teleport near past R";
    // The core loads its whole box around the destination (SetPosition: LoadMapCellsAround), not just its grid.
    if (!map || !MaNGOS::IsValidMapCoord(x, y) ||
        !T5ForGridBox(map, x, y, [map](float px, float py) { return map->IsLoaded(px, py); }))
        return "teleport near to an unloaded grid";
    return nullptr;
}

bool AllowTeleport(::Player* player, uint32_t mapId, float x, float y)
{
    T4::BotInPhase const* const bot = WorldTurnBotOf(player, "teleport of another player in its turn");
    if (!bot)
        return true;
    char const* const why = TeleportRefusal(*bot, player, mapId, x, y);
    if (why)
        NoteRefusal(player, why);
    t_turnTeleport = std::max<uint8_t>(t_turnTeleport, why ? 2 : 1);
    return !why || !T4::DeferToSerialTurn(bot->guidLow, why);
}

// W2b (planner's ruling): updateOneBot's headless ack completes a near teleport asked before the turn (a spell effect,
// an earlier turn), so the move lands in this turn without a hook call. In a world turn the ack meets the same rule
// on its destination: true = the ack waits for the bot's serial turn (mode 2); mode 1 counts the would-ask.
// Mode-2 gate (planner, from wow's review of W2b): a deferred ack leaves the teleport pending, so the next pass's
// T5Classify sends the bot to P3 (Rest::Moving) and its serial turn acks it. A second deferral of the same pending ack
// would mean that did not happen (a loop). Deferred acks by bot, cleared when the ack runs; any thread, a leaf lock.
std::mutex s_ackDeferLock;
// Per bot: deferrals of its pending ack and when the last one was. One over a minute old is stale (the bot left the
// world while deferred; coder 2's review): pruned at the next deferral, so a re-login never reads as "twice". A loop
// defers each pass, far inside the minute.
struct AckDeferral
{
    uint32_t times = 0;
    uint32_t lastMs = 0;
};
constexpr uint32_t kAckDeferStaleMs = 60 * 1000;
std::unordered_map<uint32_t, AckDeferral> s_ackDeferred; // T4: locked (s_ackDeferLock)
std::atomic<bool> s_ackDeferPending{false};
std::atomic<uint64_t> s_ackDeferredTwice{0}; // BOTPERF t5 ackTwice=, cleared per line

bool DeferTeleportAck(::Player* player)
{
    T4::BotInPhase const* const bot = WorldTurnBotOf(player, "teleport ack of another player in its turn");
    if (!bot)
        return false;
    WorldLocation const& dest = player->GetTeleportDest();
    char const* const why = TeleportRefusal(*bot, player, dest.mapId, dest.x, dest.y);
    t_turnTeleport = std::max<uint8_t>(t_turnTeleport, why ? 2 : 1);
    if (!why)
        return false;
    NoteRefusal(player, "teleport ack");
    if (!T4::DeferToSerialTurn(bot->guidLow, "teleport ack"))
        return false;
    uint32_t times = 0;
    {
        uint32_t const nowMs = WorldTimer::getMSTime();
        std::lock_guard<std::mutex> guard(s_ackDeferLock);
        for (auto it = s_ackDeferred.begin(); it != s_ackDeferred.end();)
            it = WorldTimer::getMSTimeDiff(it->second.lastMs, nowMs) > kAckDeferStaleMs ? s_ackDeferred.erase(it) :
                std::next(it);
        AckDeferral& deferral = s_ackDeferred[bot->guidLow];
        times = ++deferral.times;
        deferral.lastMs = nowMs;
        s_ackDeferPending.store(true, std::memory_order_relaxed);
    }
    if (times >= 2)
    {
        s_ackDeferredTwice.fetch_add(1, std::memory_order_relaxed);
        std::string action = "-";
        if (::PlayerbotAI* const ai = PlayerbotAIStorage::Instance().GetAI(player))
            action = ai->LastActionName();
        sLog.outString("TortoiseBots: T5 teleport ack deferred twice bot=%s guid=%u times=%u tier=P%u dest=(%u %.1f %.1f) "
            "from=(%.1f %.1f) why=%s last=%s", player->GetName(), bot->guidLow, times, static_cast<uint32_t>(bot->tier),
            dest.mapId, dest.x, dest.y, player->GetPositionX(), player->GetPositionY(), why, action.c_str());
    }
    return true;
}

// The ack ran (or the bot left): its deferrals start over.
void NoteTeleportAckDone(uint32_t guidLow)
{
    if (!s_ackDeferPending.load(std::memory_order_relaxed))
        return;
    std::lock_guard<std::mutex> guard(s_ackDeferLock);
    s_ackDeferred.erase(guidLow);
    if (s_ackDeferred.empty())
        s_ackDeferPending.store(false, std::memory_order_relaxed);
}

bool AllowTaxi(::Player* player)
{
    T4::BotInPhase const* const bot = WorldTurnBotOf(player, "taxi of another player in its turn");
    if (bot)
        NoteRefusal(player, "taxi");
    return !bot || !T4::DeferToSerialTurn(bot->guidLow, "taxi");
}
} // namespace T5

namespace {
// Upper bound on the elapsed time one AI update may consume; a bot parked
// for minutes (teleport, load) resumes as if 10 s passed.
constexpr uint32_t kMaxAiElapsedMs = 10000;
// A single bot update at least this long is logged as SLOWBOT.
constexpr uint32_t kSlowBotUpdateMs = 50;
// Travel-pipeline follow-ups: a pool bot gets at most this many immediate
// turns in a row (due again next tick) while a travel step waits on it.
constexpr uint8_t kMaxFollowUps = 4;

// C1 (AiPlayerbot.BotTurnDeadlineMs): per pool bot, its deadline-aborted turns in a row. Touched only while the
// switch is on; an entry is erased when its streak goes back to 0. updateOneBot runs on runner threads too.
std::mutex s_deadlineStreakLock;
std::unordered_map<uint32_t, uint8_t> s_deadlineStreak; // T4: locked (s_deadlineStreakLock)

// A travel target waiting on the bot's next decision: a search to pick up
// (PREPARE) or a chosen destination to start walking to (READY). Each step used
// to cost a full rotation visit (15-25 s with 2000 bots), so a bot stood for
// minutes before its first step. Read the fresh status, not the last executed
// action: that one is not cleared by a visit that executed nothing.
bool AwaitsTravelStep(PlayerbotAI* ai)
{
    ai::TravelTarget* target = ai->GetAiObjectContext()->GetValue<ai::TravelTarget*>("travel target")->Get();
    if (!target)
        return false;

    ai::TravelStatus const status = target->GetStatus();
    return status == ai::TravelStatus::TRAVEL_STATUS_PREPARE || status == ai::TravelStatus::TRAVEL_STATUS_READY;
}
// Which edge the turn's AI crossed on its travel target, read before and
// after the update through the same context the walk itself uses. EXPIRED is
// kept apart from a drop (SetNullTravelTarget nulls to NONE with the purpose
// parked) and from COOLDOWN/PREPARE: only the EXPIRED edge below may wake
// the bot, so a failed move, Unstuck reset or re-pick never does.
enum class TravelTurnEdge : uint8_t
{
    Other,
    EnRoute,
    Working,
    Expired,
};
struct TravelTurnSpot
{
    TravelTurnEdge edge = TravelTurnEdge::Other;
    ai::TravelTarget const* target = nullptr;
};
TravelTurnSpot TravelTurnStatus(PlayerbotAI* ai)
{
    if (!ai || !ai->GetAiObjectContext())
        return {};
    ai::TravelTarget* target = ai->GetAiObjectContext()->GetValue<ai::TravelTarget*>("travel target")->Get();
    if (!target)
        return {};
    TravelTurnEdge edge = TravelTurnEdge::Other;
    switch (target->GetStatus())
    {
        case ai::TravelStatus::TRAVEL_STATUS_READY:
        case ai::TravelStatus::TRAVEL_STATUS_TRAVEL:
            edge = TravelTurnEdge::EnRoute;
            break;
        case ai::TravelStatus::TRAVEL_STATUS_WORK:
            edge = TravelTurnEdge::Working;
            break;
        case ai::TravelStatus::TRAVEL_STATUS_EXPIRED:
            edge = TravelTurnEdge::Expired;
            break;
        case ai::TravelStatus::TRAVEL_STATUS_NONE:
        case ai::TravelStatus::TRAVEL_STATUS_PREPARE:
        case ai::TravelStatus::TRAVEL_STATUS_COOLDOWN:
        default:
            break;
    }
    return {edge, target};
}




// The situation that caps how long a pool bot may wait for its next turn
// (BotTurnScheduler.h). Takes the FindPlayerNotInWorld lookup, so a bot
// mid-teleport is still seen; no player at all (logging in/out) waits as Normal.
// The AI's combat state counts as combat too (one member read; ai may be null).
// passiveAllowed: passive sleep is on and no real player is within wake range;
// the bot is then passive when the activity gate ran its last turn as minimal.
TurnSituation TurnSituationOf(::Player* player, PlayerbotAI* ai, bool passiveAllowed)
{
    if (!player)
        return TurnSituation::Normal;
    TurnFacts facts;
    facts.teleporting = player->IsBeingTeleported();
    facts.alive = player->IsAlive();
    facts.coreCombat = player->IsInCombat();
    facts.aiCombat = ai && ai->GetState() == BotState::BOT_STATE_COMBAT;
    facts.battleground = player->InBattleGround();
    facts.passive = passiveAllowed && ai && ai->LastTurnWasMinimal();
    // Sleeping through a travel leg only while that leg is being walked: a
    // spline ended early (knockback, root, a fall, arrival) or a flag left by
    // a path that set it and never ran a turn drops the bot to Normal on this
    // scan, and that change of situation makes it due at once.
    facts.cruising = passiveAllowed && ai && ai->IsCruisingLeg() &&
        player->movespline->Initialized() && !player->movespline->Finalized();
    // On a flight path the core moves the bot and its engine only runs
    // stunned-safe actions: sleep until it lands, whoever is watching.
    facts.flying = sPlayerbotAIConfig.poolPassiveSleep && player->IsTaxiFlying();
    return TurnSituationFrom(facts);
}

// One-shot headless RNDBOT scatter using persisted GenericRpg destinations.
// Fail-closed: any validation miss retains original position. No DB scan,
// no GenerateTravelNodes, no homebind update.
// True when the navmesh tile under the point exists on disk. Called after
// loadMapAndVMap, so an existing tile is loaded by then. Same file name as
// MMapManager::loadMap: mmaps/<map><gridY><gridX>.mmtile.
bool HasNavmeshTileFile(ai::WorldPosition const& point)
{
    ai::mGridPair const grid = point.getmGridPair();
    char tile[40];
    snprintf(tile, sizeof(tile), "mmaps/%03u%02i%02i.mmtile", point.getMapId(), grid.second, grid.first);
    std::ifstream file(sWorld.GetDataPath() + tile, std::ios::binary);
    return file.good();
}

bool IsUsableTeleportPoint(ai::WorldPosition const& point)
{
    if (!point.isOverworld() || !point.isValid())
        return false;
    // Local fix 2026-12-13: MMapManager::loadMap returns false both when a
    // tile has no navmesh and when the tile is already loaded, and
    // loadMapAndVMap passes that through when its own "already loaded" probe
    // misses. That rejected about 95% of otherwise good points, so only
    // points in tiles nobody had loaded yet could pass. Accept the point when
    // its tile file exists.
    if (!point.loadMapAndVMap(0) && !HasNavmeshTileFile(point))
        return false;

    // loadMapAndVMap above validates the navmesh; getTerrain and
    // GetWaterOrGroundLevel load the map grid/VMAP and resolve terrain height.
    // Reject stale spawn Z instead of teleporting a bot into the ground or air.
    TerrainInfo const* terrain = point.getTerrain();
    if (!terrain)
        return false;

    float groundZ = INVALID_HEIGHT;
    float maxZ = terrain->GetWaterOrGroundLevel(point.getX(), point.getY(), point.getZ(), &groundZ, false);
    return groundZ > INVALID_HEIGHT && maxZ > INVALID_HEIGHT &&
        point.getZ() >= groundZ && point.getZ() <= maxZ + 2.0f;
}

// H-1 (planner 2026-12-19, analyst high_area_2026-12-19): AiPlayerbot.LoginAreaFit (default 0; read once). 1: the
// level-fitting picker reads each point's area the way a bot standing there reads it (the live terrain lookup, not a
// travel point's stored area flag), and refuses a point whose zone level does not fit the bot (a sub-area island in a
// harder zone: the bot walks out into the zone and is stranded) or that lies in a guarded town hostile to the bot (the
// relocate's own hostile-town test, which logs as "area level 55").
bool LoginAreaFitOn()
{
    static bool const on = []()  // T4: read-only (magic static)
    {
        bool const v = std::atoi(ReadT4Setting("LoginAreaFit", "AiPlayerbot.LoginAreaFit", "0").c_str()) != 0;
        TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.LoginAreaFit: %u (H-1: live area read, zone level and hostile "
            "town checks in the level-fitting picker)", v ? 1u : 0u);
        return v;
    }();
    return on;
}

// The area id a bot standing at the spot reads (WorldObject::GetAreaId: the terrain's area flag, WMO first, then the
// map grid), with the spot's vmap tile loaded first (WorldPosition::getAreaFlag). A plain WorldPosition: a travel
// point's GuidPosition keeps the flag it stored at load instead.
uint32 LiveAreaIdAt(uint32 mapId, float x, float y, float z)
{
    uint16 const flag = ai::WorldPosition(mapId, x, y, z).getAreaFlag();
    return flag ? TerrainManager::GetAreaIdByAreaFlag(flag, mapId) : 0;
}

// " area=<id>(<name>) areaLevel=<n> dbcLevel=<n> zone=<id>(<name>) zoneLevel=<n>" (n/a when unknown): the level the
// relocate and the picker use (TryGetValidatedAreaLevel: zone_level row, then the zone's row, then the DBC levels),
// next to the area's own DBC level and its zone's level, so a line names the area and where its level came from.
std::string AreaLevelDiag(uint32 areaId)
{
    auto& travelMgr = MaNGOS::Singleton<ai::TravelMgr>::Instance();
    auto nameOf = [](AreaTableEntry const* a)
    {
        std::string n = a && a->Name ? a->Name : "-";
        std::replace(n.begin(), n.end(), ' ', '_');
        return n;
    };
    auto levelOf = [&travelMgr](uint32 id)
    {
        int32 level = 0;
        return id && travelMgr.TryGetValidatedAreaLevel(id, level) ? std::to_string(level) : std::string("n/a");
    };
    AreaTableEntry const* const area = areaId ? AreaEntry::GetById(areaId) : nullptr;
    uint32 const zoneId = area ? (area->ZoneId ? area->ZoneId : area->Id) : 0;
    AreaTableEntry const* const zone = zoneId ? AreaEntry::GetById(zoneId) : nullptr;
    return " area=" + std::to_string(areaId) + "(" + nameOf(area) + ") areaLevel=" + levelOf(areaId) + " dbcLevel=" +
        std::to_string(area ? area->AreaLevel : 0) + " zone=" + std::to_string(zoneId) + "(" + nameOf(zone) +
        ") zoneLevel=" + levelOf(zoneId);
}

// Shared level-fitting picker for login scatter and post-rez rescue.
// Probes GenericRpg destinations in the bot's ±5 validated level window and
// returns a terrain-validated point. Destinations stay TravelMgr-owned.
// Returns nullptr on any miss (fail-closed, original position retained).
ai::WorldPosition const* PickLevelFittingPoint(::Player* bot)
{
    if (!bot)
        return nullptr;
    auto& travelMgr = MaNGOS::Singleton<ai::TravelMgr>::Instance();
    // Use bounded validated levels: persisted ai_playerbot_zone_level first (with
    // parent-zone cached fallback), then immutable DBC AreaTable AreaLevel / parent
    // AreaLevel. No creature scan, no DB write, no lazy GetAreaLevel mutation.
    // An empty stock-install table therefore still allows DBC-validated scatter
    // while an entirely unvalidated point/area still fails closed.
    ai::PlayerTravelInfo info(bot);
    // Fetch without level filtering (onlyPossible=false) and without distance bias (maxDistance=0)
    // to avoid lazy IsPossible scans and to scatter across all level-appropriate zones, not just near logout pos.
    auto dests = travelMgr.GetDestinations(info, (uint32)ai::TravelDestinationPurpose::GenericRpg, {}, false, 0);
    if (dests.empty())
    {
        TB_LOG_DETAIL("TortoiseBots: random teleport no GenericRpg destinations for bot %s level %u", bot->GetName(), bot->GetLevel());
        return nullptr;
    }

    // Filter first, then pick (local fix 2026-12-13). The old picker sampled 32
    // random destinations from the whole world (about 34 points, since most
    // destinations have one or two). Only about 1 point in 300 fits a bot's ±5
    // level band and its own side, so about 89% of bots found nothing.
    // Now every point's bot-independent facts (area, level, capital, enemy-home
    // per team) are worked out once, a bounded number per call, and cached for
    // the server run. Each bot then picks from the cached points that fit it,
    // and only the few picked points get the expensive terrain check.
    struct CachedPoint
    {
        ai::WorldPosition* point = nullptr;
        int32 areaLevel = 0;
        int32 zoneLevel = 0;     // H-1: the area's zone level (0 = unknown)
        bool usable = false;     // passed the static checks
        bool capital = false;
        bool enemyHomeForAlliance = false;
        bool enemyHomeForHorde = false;
    };
    static std::mutex cacheMutex;
    // T4: locked (cacheMutex, held for the whole function)
    static std::vector<CachedPoint> cache;
    static size_t nextUnchecked = 0;
    static bool cacheBuilt = false;
    constexpr size_t maxNewPointChecksPerCall = 256;
    constexpr uint32 maxTerrainChecks = 8;
    // H-1 counters (cacheMutex): points whose stored area flag differs from the live read, of those checked; picks;
    // candidates refused for their zone level or a hostile town; the line every 10 minutes.
    static uint32 h1Checked = 0, h1FlagMismatch = 0, h1Picks = 0, h1RefusedZone = 0, h1RefusedTown = 0;
    static uint32 h1LineMs = 0;
    static uint32 h1MismatchLogged = 0;
    // Per 5-level band (1-5 ... 56-59, 60): candidates the old rules passed, of those refused by H-1, and picks left
    // with no candidate (the bot keeps its place: fail closed); the cache fill's longest step.
    static uint32 h1BandPassed[13] = {}, h1BandRefused[13] = {}, h1BandEmpty[13] = {};
    static uint64_t h1FillMaxUs = 0;
    uint64_t const h1FillStartUs = TortoiseBots::HostPerf::NowUs();

    std::lock_guard<std::mutex> lock(cacheMutex);
    if (!cacheBuilt)
    {
        for (ai::TravelDestination* destination : dests)
        {
            if (!destination)
                continue;
            for (ai::WorldPosition* point : destination->GetPoints())
                if (point)
                    cache.push_back(CachedPoint{ point });
        }
        // Shuffle once so the bounded per-call checks cover the world evenly.
        for (size_t i = cache.size(); i > 1; --i)
            std::swap(cache[i - 1], cache[urand(0, static_cast<uint32>(i - 1))]);
        cacheBuilt = true;
        TB_LOG_DETAIL("TortoiseBots: random teleport point cache: %u points from %u destinations",
            (uint32)cache.size(), (uint32)dests.size());
    }

    for (size_t checked = 0; nextUnchecked < cache.size() && checked < maxNewPointChecksPerCall; ++nextUnchecked, ++checked)
    {
        CachedPoint& c = cache[nextUnchecked];
        // Reject unresolved area flag rather than silently using linkedZone fallback.
        uint16 const storedFlag = c.point->getAreaFlag();
        if (storedFlag == 0)
            continue;
        AreaTableEntry const* area = c.point->GetArea();
        // H-1: the area a bot standing on the point reads; with LoginAreaFit it decides.
        uint32 const liveAreaId = LiveAreaIdAt(c.point->getMapId(), c.point->getX(), c.point->getY(), c.point->getZ());
        ++h1Checked;
        if (area && liveAreaId && liveAreaId != area->Id)
        {
            ++h1FlagMismatch;
            if (h1MismatchLogged < 30)
            {
                ++h1MismatchLogged;
                TB_LOG_BASIC("TortoiseBots: login picker area mismatch map=%u (%.0f %.0f %.0f) stored%s | live%s",
                    c.point->getMapId(), c.point->getX(), c.point->getY(), c.point->getZ(), AreaLevelDiag(area->Id).c_str(),
                    AreaLevelDiag(liveAreaId).c_str());
            }
        }
        if (LoginAreaFitOn())
            area = liveAreaId ? AreaEntry::GetById(liveAreaId) : nullptr;
        if (!area)
            continue;
        uint32 zoneId = area->ZoneId ? area->ZoneId : area->Id;
        if (!sPlayerbotAIConfig.allowIsolatedCustomStartingZones &&
            (PlayerbotAIConfig::IsIsolatedCustomZone(zoneId) || PlayerbotAIConfig::IsIsolatedCustomZone(area->Id)))
            continue;
        if (ai::IsNoLevellingZone(zoneId))
            continue;
        if (!travelMgr.TryGetValidatedAreaLevel(area->Id, c.areaLevel))
            continue;
        if (!travelMgr.TryGetValidatedAreaLevel(zoneId, c.zoneLevel) || c.zoneLevel <= 0)
            c.zoneLevel = 0;
        c.capital = c.point->HasAreaFlag(AREA_FLAG_CAPITAL);
        c.enemyHomeForAlliance = c.point->IsEnemyHomeZoneFor(ALLIANCE);
        c.enemyHomeForHorde = c.point->IsEnemyHomeZoneFor(HORDE);
        c.usable = true;
    }
    h1FillMaxUs = std::max<uint64_t>(h1FillMaxUs, TortoiseBots::HostPerf::NowUs() - h1FillStartUs);

    int32 botLevel = (int32)bot->GetLevel();
    Team const team = info.GetTeam();
    std::vector<ai::WorldPosition*> candidates;
    uint32 const h1Band = botLevel >= 60 ? 12u : static_cast<uint32>(std::max<int32>(botLevel, 1) - 1) / 5;
    for (size_t i = 0; i < nextUnchecked; ++i)
    {
        CachedPoint const& c = cache[i];
        if (!c.usable)
            continue;
        if ((team == ALLIANCE && c.enemyHomeForAlliance) || (team == HORDE && c.enemyHomeForHorde))
            continue;
        if (!ai::LevelFittingTeleportAllowsZone(c.areaLevel, botLevel, c.capital))
            continue;
        if (LoginAreaFitOn())
        {
            ++h1BandPassed[h1Band];
            // H-1: the zone around the area must fit too, and no guarded town hostile to the bot (the relocate's test).
            if (c.zoneLevel > 0 && !ai::LevelFittingTeleportAllowsZone(c.zoneLevel, botLevel, false))
            {
                ++h1RefusedZone;
                ++h1BandRefused[h1Band];
                continue;
            }
            if (sPlayerbotAIConfig.avoidHostileTowns && c.point->IsGuardedHostileTownFor(bot))
            {
                ++h1RefusedTown;
                ++h1BandRefused[h1Band];
                continue;
            }
        }
        candidates.push_back(c.point);
    }
    ++h1Picks;
    if (candidates.empty() && LoginAreaFitOn())
        ++h1BandEmpty[h1Band]; // no fallback to the unfiltered set: the caller keeps the bot where it is
    uint32 const h1NowMs = WorldTimer::getMSTime();
    if (!h1LineMs)
        h1LineMs = h1NowMs ? h1NowMs : 1;
    else if (WorldTimer::getMSTimeDiff(h1LineMs, h1NowMs) >= 10 * 60 * 1000)
    {
        // bands=<band>:<refused>/<passed>(<pct>%) empty=<n>, bands with candidates or empty picks only.
        std::string bands;
        for (uint32 b = 0; b < 13; ++b)
        {
            if (!h1BandPassed[b] && !h1BandEmpty[b])
                continue;
            std::string const name = b == 12 ? "60" : std::to_string(b * 5 + 1) + "-" + std::to_string(b == 11 ? 59 : b * 5 + 5);
            bands += (bands.empty() ? "" : ",") + name + ":" + std::to_string(h1BandRefused[b]) + "/" +
                std::to_string(h1BandPassed[b]) + "(" + std::to_string(h1BandPassed[b] ? h1BandRefused[b] * 100 / h1BandPassed[b] : 0) +
                "%) empty=" + std::to_string(h1BandEmpty[b]);
            h1BandPassed[b] = h1BandRefused[b] = h1BandEmpty[b] = 0;
        }
        TB_LOG_BASIC("TortoiseBots: login picker H-1 picks=%u refusedZoneLevel=%u refusedHostileTown=%u areaMismatch=%u "
            "of %u checked points fillMaxUs=%llu bands=%s (LoginAreaFit %s)", h1Picks, h1RefusedZone, h1RefusedTown,
            h1FlagMismatch, h1Checked, static_cast<unsigned long long>(h1FillMaxUs), bands.empty() ? "-" : bands.c_str(),
            LoginAreaFitOn() ? "on" : "off");
        h1Picks = h1RefusedZone = h1RefusedTown = 0;
        h1FillMaxUs = 0;
        h1LineMs = h1NowMs ? h1NowMs : 1;
    }

    // Continent balance (AiPlayerbot.WorldBalance): with fitting points on both continents, the preferred one's points
    // are tried first (the rest stay as the fallback, so a terrain miss there does not lose the teleport).
    bool balanceSingle = true;
    size_t preferredCount = candidates.size();
    if (WorldBalanceOn())
    {
        namespace WB = TortoiseBots::WorldBalance;
        bool hasEk = false, hasKal = false;
        for (ai::WorldPosition const* point : candidates)
        {
            hasEk = hasEk || point->getMapId() == WB::kEasternKingdoms;
            hasKal = hasKal || point->getMapId() == WB::kKalimdor;
        }
        if (hasEk && hasKal)
        {
            balanceSingle = false;
            uint32 const preferred = WB::PreferredMap(WB::TheState().ek.load(std::memory_order_relaxed),
                WB::TheState().kal.load(std::memory_order_relaxed), urand(0, 9999) / 10000.0);
            auto const split = std::stable_partition(candidates.begin(), candidates.end(),
                [preferred](ai::WorldPosition const* point) { return point->getMapId() == preferred; });
            preferredCount = static_cast<size_t>(split - candidates.begin());
        }
    }

    ai::WorldPosition* chosen = nullptr;
    uint32 terrainChecks = 0;
    while (!candidates.empty() && terrainChecks < maxTerrainChecks)
    {
        // The preferred continent's points sit at the front [0, preferredCount): draw from them while any are left.
        if (preferredCount > candidates.size())
            preferredCount = candidates.size();
        if (preferredCount && preferredCount < candidates.size())
        {
            size_t const pick = urand(0, static_cast<uint32>(preferredCount - 1));
            ai::WorldPosition* const point = candidates[pick];
            candidates[pick] = candidates[preferredCount - 1];
            candidates.erase(candidates.begin() + (preferredCount - 1));
            --preferredCount;
            if (sPlayerbotAIConfig.avoidHostileTowns && point->IsGuardedHostileTownFor(bot, 120.0f, false))
                continue;
            ++terrainChecks;
            if (IsUsableTeleportPoint(*point))
            {
                chosen = point;
                break;
            }
            continue;
        }
        preferredCount = 0;
        size_t pick = urand(0, static_cast<uint32>(candidates.size() - 1));
        ai::WorldPosition* point = candidates[pick];
        candidates[pick] = candidates.back();
        candidates.pop_back();
        // Never land a bot among hostile town guards: the hostile-town
        // death-loop rescue below would otherwise move it into another one.
        if (sPlayerbotAIConfig.avoidHostileTowns && point->IsGuardedHostileTownFor(bot, 120.0f, false))
            continue;
        ++terrainChecks;
        if (IsUsableTeleportPoint(*point))
            chosen = point;
        if (chosen)
            break;
    }

    if (!chosen)
    {
        TB_LOG_DETAIL("TortoiseBots: random teleport no valid overworld point for bot %s level %u (%u/%u points checked)",
            bot->GetName(), bot->GetLevel(), (uint32)nextUnchecked, (uint32)cache.size());
        return nullptr;
    }
    if (WorldBalanceOn())
        TortoiseBots::WorldBalance::NotePick(chosen->getMapId(), balanceSingle);
    return chosen;
}

bool TryRandomTeleport(::Player* bot, BotRecord const& record)
{
    if (!sPlayerbotAIConfig.enableRandomTeleports)
        return false;
    if (!bot || !bot->GetSession() || !bot->GetSession()->IsHeadless())
        return false;
    if (!record.random)
        return false;
    // Low-level bots are not scattered at all: below level 10 their quests are in the
    // starting area and a level-fitting inn elsewhere (a capital, say) puts zones they
    // cannot cross between them and their work.
    if (bot->GetLevel() < 10)
        return false;
    // A bot that logs in dead or as a ghost stays with its corpse: scattering it would
    // leave the corpse behind, possibly on another continent.
    if (!bot->IsAlive())
        return false;
    if (bot->IsBeingTeleported())
        return false;
    if (!bot->IsInWorld())
        return false;
    if (sRandomBotFacade.IsPinnedBot(bot->GetGUIDLow()))
    {
        TB_LOG_DEBUG("TortoiseBots: random teleport skipped pinned bot %s", bot->GetName());
        return false;
    }
    ::PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot);
    if (!ai)
    {
        TB_LOG_DETAIL("TortoiseBots: random teleport no AI for bot %s, retaining position", bot->GetName());
        return false;
    }
    // Keep a bot where it logged out when that zone already fits its level, or
    // it is in a capital (local fix 2026-12-13). The docs promise "bots resume
    // at their saved position on login" and a scatter only for fresh bots, but
    // this ran on every login; with the picker fixed it would move nearly every
    // level 10+ bot to a random zone at each restart. Now only bots that are
    // out of place (new seeds, or a bot that outlevelled its zone) are moved.
    if (AreaTableEntry const* here = AreaEntry::GetById(bot->GetAreaId()))
    {
        AreaTableEntry const* hereZone = here->ZoneId ? AreaEntry::GetById(here->ZoneId) : here;
        bool const inCapital = (here->Flags & AREA_FLAG_CAPITAL) || (hereZone && (hereZone->Flags & AREA_FLAG_CAPITAL));
        int32 hereLevel = 0;
        auto& travelMgr = MaNGOS::Singleton<ai::TravelMgr>::Instance();
        if (inCapital ||
            (travelMgr.TryGetValidatedAreaLevel(here->Id, hereLevel) &&
             ai::LevelFittingTeleportAllowsZone(hereLevel, (int32)bot->GetLevel(), false)))
        {
            TB_LOG_DEBUG("TortoiseBots: random teleport skipped, bot %s level %u already fits area %u", bot->GetName(), bot->GetLevel(), here->Id);
            return false;
        }
    }
    ai::WorldPosition const* chosen = PickLevelFittingPoint(bot);
    if (!chosen)
        return false;

    bool ok = bot->TeleportTo(chosen->getMapId(), chosen->getX(), chosen->getY(), chosen->getZ(), bot->GetOrientation(), 0);
    if (ok)
        TB_LOG_DETAIL("TortoiseBots: random teleport bot %s level %u to map %u %.1f %.1f %.1f%s", bot->GetName(), bot->GetLevel(),
            chosen->getMapId(), chosen->getX(), chosen->getY(), chosen->getZ(),
            AreaLevelDiag(LiveAreaIdAt(chosen->getMapId(), chosen->getX(), chosen->getY(), chosen->getZ())).c_str());
    else
        sLog.outError("TortoiseBots: random teleport TeleportTo failed for bot %s to map %u %.1f %.1f %.1f, retaining position", bot->GetName(), chosen->getMapId(), chosen->getX(), chosen->getY(), chosen->getZ());
    return ok;
}
} // namespace

bool BotManager::TeleportToLevelFittingZone(::Player* bot)
{
    if (!bot || !bot->IsInWorld() || bot->IsBeingTeleported() || !bot->IsAlive() || bot->GetLevel() < 10)
        return false;
    ai::WorldPosition const* chosen = PickLevelFittingPoint(bot);
    if (!chosen)
        return false;
    bool ok = bot->TeleportTo(chosen->getMapId(), chosen->getX(), chosen->getY(), chosen->getZ(), bot->GetOrientation(), 0);
    TB_LOG_DETAIL("TortoiseBots: level-zone teleport bot %s level %u to map %u %.1f %.1f %.1f: %s", bot->GetName(),
        bot->GetLevel(), chosen->getMapId(), chosen->getX(), chosen->getY(), chosen->getZ(), ok ? "ok" : "failed");
    return ok;
}

namespace {
// Fail-closed eligibility shared by death-driven and time-driven rescue: a
// random masterless ungrouped headless bot standing in a zone its level
// cannot survive (same +5 tolerance the travel and quest gates use).
// Unknown area levels fail closed. Pure predicates, no side effects.
// `why` (optional) receives the reason for a "no", for the post-revive diagnostic line.
bool GroupHasRealPlayer(::Player* bot)
{
    Group* group = bot ? bot->GetGroup() : nullptr;
    if (!group)
        return false;
    for (Player* member : LiveGroupMembers(group))
        if (member != bot && member->GetSession() && !member->GetSession()->IsHeadless())
            return true;
    return false;
}

bool MisplacedBotEligible(::Player* bot, int32& areaLevelOut, std::string* why = nullptr)
{
    areaLevelOut = 0;
    auto no = [&](std::string const& reason) { if (why) *why = reason; return false; };
    if (!sPlayerbotAIConfig.relocateHopelessDeaths)
        return no("relocation disabled");
    if (!bot || !bot->GetSession() || !bot->GetSession()->IsHeadless())
        return no("no headless session");
    if (!bot->IsInWorld() || bot->IsBeingTeleported() || bot->InBattleGround())
        return no(!bot->IsInWorld() ? "not in world" : bot->IsBeingTeleported() ? "being teleported" : "in a battleground");
    // A group with a real player in it is that player's business. A group of bots only is
    // not: the diagnostic showed 21 of 31 post-revive checks refused with "in a group" while
    // the bots kept dying in the same spot (bots group up among themselves all the time).
    // The misplaced bot leaves the group when it is moved (TeleportMisplacedBot).
    if (GroupHasRealPlayer(bot))
        return no("in a group with a player");
    BotRecord* record = BotManager::Instance().FindBot(bot->GetObjectGuid());
    // Issue #872: autonomous alts get stuck-recovery like the pool.
    if (!record || (!record->random && !AltBotService::Instance().IsAutonomous(bot->GetObjectGuid())) ||
        record->lifecycle != BotLifecycle::InWorld)
        return no(!record ? "no bot record" :
            record->lifecycle != BotLifecycle::InWorld ? "record not in world" : "not a random bot");
    if (!record->masterGuid.IsEmpty())
        return no("has a master");
    if (sRandomBotFacade.IsPinnedBot(bot->GetGUIDLow()))
        return no("pinned bot");
    if (KeepsGroup(BotActivityLeaseManager::Instance().GetActivity(bot->GetGUIDLow())))
        return no("dungeon crew or open group");

    // Isolated custom starting zones (Alah'Thalas 2040, Thalassian Highlands 5225, Blackstone Island 5536)
    // lack walking paths/transports to the mainland; random bots here are always hopelessly misplaced.
    if (!sPlayerbotAIConfig.allowIsolatedCustomStartingZones &&
        (PlayerbotAIConfig::IsIsolatedCustomZone(bot->GetAreaId()) || PlayerbotAIConfig::IsIsolatedCustomZone(bot->GetZoneId())))
    {
        areaLevelOut = 50;
        return true;
    }

    // Bots caught in hostile guarded towns (Grom'gol, Southshore, Brackenwall, Feathermoon, Revantusk, etc.)
    // are hopelessly misplaced and camped by level 55 guards.
    if (sPlayerbotAIConfig.avoidHostileTowns && ai::WorldPosition(bot).IsGuardedHostileTownFor(bot))
    {
        areaLevelOut = 55;
        return true;
    }

    // Bots those guards keep killing revive outside the town - the spirit
    // healer often stands just beyond them (Horde at the Redridge graveyard
    // beside Lakeshire) - and their travel target walks them straight back in.
    // Two such deaths in half an hour count as hopeless too (PlayerbotAI::OnDeath).
    if (sPlayerbotAIConfig.avoidHostileTowns)
    {
        ::PlayerbotAI* townAi = PlayerbotAIStorage::Instance().GetAI(bot);
        if (townAi && townAi->GetRecentHostileTownDeaths() >= ::PlayerbotAI::kHostileTownLoopDeaths)
        {
            // The bot's real area level when the cache knows it, else 0 (logged as
            // n/a). RelocateHopelessBot skips its death minimum for a town loop, so
            // the number only feeds the log line.
            int32 loopAreaLevel = 0;
            if (!MaNGOS::Singleton<ai::TravelMgr>::Instance().TryGetValidatedAreaLevel(bot->GetAreaId(), loopAreaLevel) || loopAreaLevel < 0)
                loopAreaLevel = 0;
            areaLevelOut = loopAreaLevel;
            return true;
        }
    }

    auto& travelMgr = MaNGOS::Singleton<ai::TravelMgr>::Instance();
    int32 areaLevel = 0;
    if (!travelMgr.TryGetValidatedAreaLevel(bot->GetAreaId(), areaLevel) || areaLevel <= 0)
        return no("area " + std::to_string(bot->GetAreaId()) + " has no validated level");
    if (areaLevel <= (int32)bot->GetLevel() + 5)
        return no("area " + std::to_string(bot->GetAreaId()) + " level " + std::to_string(areaLevel) + " fits level " + std::to_string(bot->GetLevel()) + "+5");
    areaLevelOut = areaLevel;
    return true;
}

// Sweep cadence and patience: a check every few minutes, relocation only
// after uninterrupted stranding, so briefly passing through is never caught.
constexpr uint32_t STRANDED_SWEEP_INTERVAL_MS = 5 * 60 * 1000;
constexpr time_t STRANDED_GRACE_SEC = 15 * 60;
constexpr uint32_t INSTANCE_SWEEP_INTERVAL_MS = 15 * 1000;

// Dead-bot sweep cadence and patience: release a stuck corpse quickly (its AI
// may be starved by the pool budget), revive a stalled ghost only after it sat
// through the whole grace window. Own sweep clock so neither depends on an AI
// tick of the dead bot itself.
constexpr uint32_t DEAD_SWEEP_INTERVAL_MS = 30 * 1000;
constexpr time_t DEAD_RELEASE_GRACE_SEC = 30;
constexpr time_t DEAD_REVIVE_GRACE_SEC = 90;

// Shared destination leg: below level 10 the bot belongs at its race start
// (a capital the picker would choose lies behind zones it cannot cross
// alive, and the home bind may sit in another race's zone). Home bind stays
// as fallback. Otherwise a validated level-fitting point. Resets the death
// count on success so the fresh start is not mistaken for a loop.
bool TeleportMisplacedBot(::Player* bot, int32 areaLevel, const std::string& cause)
{
    // H-1: where the bot is moved from (its live area, the level sources) and whether the hostile-town test holds
    // there (MisplacedBotEligible reports that case as area level 55).
    std::string const fromDiag = AreaLevelDiag(bot->GetAreaId()) + " hostileTown=" +
        (sPlayerbotAIConfig.avoidHostileTowns && ai::WorldPosition(bot).IsGuardedHostileTownFor(bot) ? "1" : "0");
    // Leave a bot-only group first: the others stay where they are, the moved bot must not
    // be pulled back or keep them as "attackers" context from another zone.
    if (bot->GetGroup() && bot->GetSession())
    {
        WorldPacket leave;
        bot->GetSession()->HandleGroupDisbandOpcode(leave);
    }
    if (bot->GetLevel() < 10)
    {
        // Goblin and High Elf bots are spawned in Durotar/Elwynn with their homebind
        // set accordingly. GetPlayerInfo() returns the DBC island coordinates
        // (Blackstone Island 5536 and Thalassian Highlands 5225) which are bot-excluded,
        // so route these two races directly through homebind.
        bool useHomebindOverride = bot->GetRace() == RACE_GOBLIN || bot->GetRace() == RACE_HIGH_ELF;
        PlayerInfo const* info = useHomebindOverride ? nullptr : sObjectMgr.GetPlayerInfo(bot->GetRace(), bot->GetClass());
        bool moved = info && bot->TeleportTo(info->mapId, info->positionX, info->positionY, info->positionZ, info->orientation);
        if (!moved)
            moved = bot->TeleportToHomebind(0, false);
        if (!moved)
        {
            sLog.outError("TortoiseBots: misplaced-bot relocation to the starting area failed for bot %s, retaining position", bot->GetName());
            return false;
        }
        bot->SaveToDB();
    }
    else
    {
        ai::WorldPosition const* chosen = PickLevelFittingPoint(bot);
        if (!chosen)
            return false;
        if (!bot->TeleportTo(chosen->getMapId(), chosen->getX(), chosen->getY(), chosen->getZ(), bot->GetOrientation(), 0))
        {
            sLog.outError("TortoiseBots: misplaced-bot relocation TeleportTo failed for bot %s, retaining position", bot->GetName());
            return false;
        }
        bot->SaveToDB();
    }
    ::PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot);
    if (ai && ai->GetAiObjectContext())
    {
        if (auto* deathCountValue = ai->GetAiObjectContext()->GetValue<uint32>("death count"))
            deathCountValue->Reset();
        ai->ClearHostileTownDeaths();
    }
    if (areaLevel > 0)
        sLog.outString("TortoiseBots: relocated %s %s level %u from area level %d%s",
            cause.c_str(), bot->GetName(), bot->GetLevel(), areaLevel, fromDiag.c_str());
    else
        sLog.outString("TortoiseBots: relocated %s %s level %u from area level n/a%s",
            cause.c_str(), bot->GetName(), bot->GetLevel(), fromDiag.c_str());
    return true;
}
} // namespace

void BotManager::QueuePublicNote(uint64_t botGuidRaw, std::string text)
{
    T4_GUARD_SERIAL("call BotManager::QueuePublicNote");
    if (botGuidRaw == 0 || text.empty())
        return;
    std::lock_guard<std::mutex> lock(m_publicNoteMutex);
    m_pendingPublicNotes[botGuidRaw] = std::move(text);
}

void BotManager::DrainPublicNoteQueue()
{
    std::unordered_map<uint64_t, std::string> pending;
    {
        std::lock_guard<std::mutex> lock(m_publicNoteMutex);
        pending.swap(m_pendingPublicNotes);
    }
    for (auto const& entry : pending)
    {
        ::Player* bot = sObjectAccessor.FindPlayer(ObjectGuid(entry.first));
        if (!bot || !bot->IsInWorld())
            continue;
        uint32_t guildId = bot->GetGuildId();
        if (!guildId)
            continue;
        Guild* guild = sGuildMgr.GetGuildById(guildId);
        if (!guild)
            continue;
        MemberSlot* member = guild->GetMemberSlot(bot->getObjectGuid());
        if (!member)
            continue;
        // The bot's own public note is a server feature: no rank right
        // needed. SetPublicNote skips the DB write when unchanged.
        if (member->PublicNote != entry.second)
            member->SetPublicNote(entry.second);
    }
}

void BotManager::SweepDeadBots(uint32_t diff)
{
    m_deadSweepElapsedMs += diff;
    if (m_deadSweepElapsedMs < DEAD_SWEEP_INTERVAL_MS)
        return;
    m_deadSweepElapsedMs = 0;
    // At most a handful of releases/revives per sweep: a sweep that revived
    // 189 in one tick is the freeze this cap exists to prevent. The rest keep
    // their timers for the next 30s sweep.
    // Releases and in-place revives are cheap; teleports (corpse moves) keep
    // the small cap so a sweep never moves a batch.
    constexpr uint32_t kMaxReleasesPerSweep = 30;
    constexpr uint32_t kMaxRevivesPerSweep = 30;
    constexpr uint32_t kMaxMovesPerSweep = 8;
    uint32_t released = 0, revived = 0, watched = 0, moved = 0;
    uint32_t skipNotRandom = 0, skipHasMaster = 0, skipNoPlayer = 0, skipNotHeadless = 0;
    uint32_t skipNotInWorld = 0, skipTeleport = 0, skipBattleground = 0, skipGrouped = 0;
    uint32_t skipHired = 0, skipDungeon = 0, skipPinned = 0, skipAlive = 0;
    uint32_t stuckTeleport = 0;
    std::vector<std::string> stuckSamples;
    time_t now = time(nullptr);
    for (auto& [key, entry] : m_bots)
    {
        if (m_farParked.count(key))
            continue; // on paper, its teleport held on purpose (LivingFarLod)
        BotRecord& rec = entry.record;
        // Issue #872: autonomous alts get the dead sweep like the pool.
        if (!rec.random && !AltBotService::Instance().IsAutonomous(key))
        {
            ++skipNotRandom;
            m_deadSince.erase(key);
            continue;
        }
        if (rec.lifecycle != BotLifecycle::InWorld)
        {
            // Transient: a bot logging in or draining removal keeps its timer.
            ++skipNotInWorld;
            continue;
        }
        if (!rec.masterGuid.IsEmpty())
        {
            ++skipHasMaster;
            m_deadSince.erase(key);
            continue;
        }
        ::Player* p = sObjectAccessor.FindPlayer(rec.characterGuid);
        if (!p)
        {
            // Transient: roster flicker must not reset the 30s/90s timers.
            ++skipNoPlayer;
            continue;
        }
        if (!p->GetSession() || !p->GetSession()->IsHeadless())
        {
            ++skipNotHeadless;
            m_deadSince.erase(key);
            continue;
        }
        if (!p->IsInWorld())
        {
            // Transient: same as no_player, the timer survives.
            ++skipNotInWorld;
            continue;
        }
        if (p->IsBeingTeleported())
        {
            // Transient: a bot flickering through teleport keeps its timer.
            ++skipTeleport;
            auto [since, fresh] = m_teleportSince.emplace(key, now);
            if (!fresh && now - since->second >= 60)
            {
                ++stuckTeleport;
                if (stuckSamples.size() < 3)
                {
                    char buf[256];
                    WorldLocation const& dest = p->GetTeleportDest();
                    snprintf(buf, sizeof(buf), "%s(%lds near=%d far=%d alive=%d ghost=%d map=%u acks=%u ignored=%u "
                        "pos=%.0f,%.0f dest=%u:%.0f,%.0f)", p->GetName(),
                        static_cast<long>(now - since->second), p->IsBeingTeleportedNear() ? 1 : 0,
                        p->IsBeingTeleportedFar() ? 1 : 0, p->IsAlive() ? 1 : 0,
                        p->HasFlag(PLAYER_FLAGS, PLAYER_FLAGS_GHOST) ? 1 : 0, p->GetMapId(),
                        entry.teleportAcks, entry.teleportAcksIgnored, p->GetPositionX(), p->GetPositionY(),
                        dest.mapId, dest.x, dest.y);
                    stuckSamples.push_back(buf);
                }
            }
            continue;
        }
        m_teleportSince.erase(key);
        if (p->InBattleGround())
        {
            ++skipBattleground;
            m_deadSince.erase(key);
            continue;
        }
        if (GroupHasRealPlayer(p))
        {
            ++skipGrouped;
            m_deadSince.erase(key);
            continue;
        }
        if (HireLifecycle::Instance().IsHired(rec.characterGuid))
        {
            ++skipHired;
            m_deadSince.erase(key);
            continue;
        }
        if (BotActivityLeaseManager::Instance().GetActivity(key) == BotActivity::Dungeon)
        {
            ++skipDungeon;
            m_deadSince.erase(key);
            continue;
        }
        if (sRandomBotFacade.IsPinnedBot(key))
        {
            ++skipPinned;
            m_deadSince.erase(key);
            continue;
        }
        if (p->IsAlive())
        {
            ++skipAlive;
            m_deadSince.erase(key);
            continue;
        }
        auto it = m_deadSince.find(key);
        if (it == m_deadSince.end())
        {
            m_deadSince.emplace(key, now);
            continue;
        }
        time_t deadFor = now - it->second;
        if (deadFor < 0)
        {
            m_deadSince.erase(it);
            continue;
        }
        // A running or paused dungeon run holds its dead (its own rez wait and regroup): the sweep's
        // release at 30 s sent a dead run bot to the graveyard under the run. A server-owned run
        // takes no Dungeon lease, so the lease check above does not cover it. Asked for dead bots
        // only. A bound party with no run keeps the sweep.
        if (BotCommands::BoundRunPlanMap(p) != 0)
        {
            ++skipDungeon;
            m_deadSince.erase(it);
            continue;
        }
        ++watched;
        bool const isGhost = p->HasFlag(PLAYER_FLAGS, PLAYER_FLAGS_GHOST);
        // Stuck corpse (ghost or not): the AI release never ran, e.g. its tick
        // was starved by the pool budget. HandleRepopRequestOpcode needs only
        // "dead and not a ghost", a corpse object may well exist, so no
        // GetCorpse() precondition here (that hole stranded the 11:50 wave).
        // Mirror AutoReleaseSpiritAction (dungeon crew waits for its own rez).
        if (!isGhost)
        {
            if (deadFor < DEAD_RELEASE_GRACE_SEC)
                continue;
            // Capped: the rest keep their timers for the next sweep.
            if (released >= kMaxReleasesPerSweep)
                continue;
            m_deadSince.erase(it);
            WorldPacket packet(CMSG_REPOP_REQUEST);
            packet << uint8(0);
            p->GetSession()->HandleRepopRequestOpcode(packet);
            if (p->HasFlag(PLAYER_FLAGS, PLAYER_FLAGS_GHOST))
                ++released;
            continue;
        }
        // Ghost standing on its corpse: the reclaim never fires (starved AI
        // tick or a dropped reclaim). Same rescue the AI spirit-healer path
        // runs, without needing the AI: resurrect at half health, spawn bones,
        // clear the corpse run so the next death starts clean.
        if (p->GetCorpse() &&
            p->GetCorpse()->IsWithinDistInMap(p, (float)CORPSE_RECLAIM_RADIUS, true))
        {
            if (deadFor < DEAD_REVIVE_GRACE_SEC)
                continue;
            // Capped: the rest keep their timers for the next sweep.
            if (revived >= kMaxRevivesPerSweep)
                continue;
            m_deadSince.erase(it);
            p->ResurrectPlayer(0.5f, false);
            p->SpawnCorpseBones();
            p->SaveToDB();
            ++revived;
            continue;
        }
        // Ghost not on its corpse after 3 minutes is not walking the run:
        // the AI tick that would walk it is starved. Move one bot onto its
        // corpse and let the next sweep revive it. No corpse: only the
        // existing hopeless/lowbie relocate, never a resurrect in place.
        // Own small cap (kMaxMovesPerSweep) so a sweep cannot teleport a batch.
        constexpr time_t kGhostMoveGraceSec = 180;
        if (deadFor >= kGhostMoveGraceSec && moved < kMaxMovesPerSweep)
        {
            if (Corpse* corpse = p->GetCorpse())
            {
                if (p->TeleportTo(corpse->GetMapId(), corpse->GetPositionX(), corpse->GetPositionY(),
                        corpse->GetPositionZ(), p->GetOrientation(), 0))
                    ++moved;
                continue;
            }
            if (RelocateHopelessBot(p) || SendStrandedLowbieHome(p))
            {
                m_deadSince.erase(it);
                ++revived;
            }
        }
    }
    for (auto it = m_deadSince.begin(); it != m_deadSince.end();)
    {
        if (m_bots.find(it->first) == m_bots.end())
            it = m_deadSince.erase(it);
        else
            ++it;
    }
    for (auto it = m_teleportSince.begin(); it != m_teleportSince.end();)
    {
        if (m_bots.find(it->first) == m_bots.end())
            it = m_teleportSince.erase(it);
        else
            ++it;
    }
    // One counted line per sweep (outString is visible at default log level;
    // outDetail is not, which left the first version of this sweep blind).
    // The skip counters explain a 0-watched sweep instead of hiding it.
    sLog.outString("TortoiseBots: dead sweep: watching %u dead, released %u, revived %u, moved %u, "
        "skip not_random=%u has_master=%u no_player=%u not_headless=%u not_in_world=%u teleport=%u "
        "battleground=%u grouped=%u hired=%u dungeon=%u pinned=%u alive=%u",
        watched, released, revived, moved,
        skipNotRandom, skipHasMaster, skipNoPlayer, skipNotHeadless, skipNotInWorld, skipTeleport,
        skipBattleground, skipGrouped, skipHired, skipDungeon, skipPinned, skipAlive);
    // A teleport should end within a few seconds; one still open after a
    // minute leaves the bot without AI (UpdateBots only acks it).
    if (stuckTeleport)
    {
        std::string samples;
        for (std::string const& sample : stuckSamples)
            samples += " " + sample;
        sLog.outString("TortoiseBots: dead sweep: %u bots in teleport for 60s+:%s", stuckTeleport, samples.c_str());
    }
}

bool BotManager::RelocateHopelessBot(::Player* bot)
{
    T4_GUARD_SERIAL("call BotManager::RelocateHopelessBot");
    // #404: both negatives below used TB_LOG_BASIC, i.e. one line per revive for every bot that is
    // correctly NOT relocated (~4k lines in one measurement, 24/min). Staying put needs no attention,
    // so these are TB_LOG_DEBUG; only the relocation itself stays loud (TeleportMisplacedBot, outString).
    ::PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot);
    auto* deathCountValue = (ai && ai->GetAiObjectContext()) ? ai->GetAiObjectContext()->GetValue<uint32>("death count") : nullptr;
    uint32 deathCount = deathCountValue ? deathCountValue->Get() : 0;
    int32 areaLevel = 0;
    std::string why;
    if (!MisplacedBotEligible(bot, areaLevel, &why))
    {
        if (bot && deathCount)
            TB_LOG_DEBUG("TortoiseBots: hopeless check %s level %u zone %u area %u deaths %u: not eligible - %s",
                bot->GetName(), bot->GetLevel(), bot->GetZoneId(), bot->GetAreaId(), deathCount, why.c_str());
        return false;
    }
    if (!ai || !ai->GetAiObjectContext())
        return false;
    uint32 minDeaths = ((bot->GetLevel() < 10 && areaLevel >= 20) ||
        (!sPlayerbotAIConfig.allowIsolatedCustomStartingZones &&
         (PlayerbotAIConfig::IsIsolatedCustomZone(bot->GetAreaId()) || PlayerbotAIConfig::IsIsolatedCustomZone(bot->GetZoneId())))) ? 1 : 2;
    // A hostile-town loop counts its own deaths: an XP tick between two guard
    // deaths resets "death count" but not the loop.
    bool const townLoop = sPlayerbotAIConfig.avoidHostileTowns &&
        ai->GetRecentHostileTownDeaths() >= ::PlayerbotAI::kHostileTownLoopDeaths;
    if (deathCount < minDeaths && !townLoop)
    {
        TB_LOG_DEBUG("TortoiseBots: hopeless check %s level %u zone %u area %u (level %d) deaths %u: below %u, not yet",
            bot->GetName(), bot->GetLevel(), bot->GetZoneId(), bot->GetAreaId(), areaLevel, deathCount, minDeaths);
        return false;
    }
    if (!TeleportMisplacedBot(bot, areaLevel, townLoop ? std::string("hostile-town death loop") :
            "hopeless bot (" + std::to_string(deathCount) + " deaths)"))
        return false;
    // The travel target that led the bot through the guards would walk it back
    // from wherever it lands: drop it so the next pick starts from the new spot.
    if (townLoop)
    {
        auto* travelHolder = ai->GetAiObjectContext()->GetValue<ai::TravelTarget*>("travel target");
        if (ai::TravelTarget* target = travelHolder ? travelHolder->Get() : nullptr)
        {
            MaNGOS::Singleton<ai::TravelMgr>::Instance().SetNullTravelTarget(target);
            target->SetStatus(ai::TravelStatus::TRAVEL_STATUS_EXPIRED);
            target->SetExpireIn(1000);
        }
    }
    return true;
}

bool BotManager::RelocateStrandedBot(::Player* bot)
{
    int32 areaLevel = 0;
    if (!MisplacedBotEligible(bot, areaLevel))
        return false;
    return TeleportMisplacedBot(bot, areaLevel, "stranded bot");
}

// W2b: bots whose lowbie-home step waited for a serial turn (SendStrandedLowbieHome), run by updateOneBot off the phase.
std::mutex s_lowbieHomeLock;
std::unordered_set<uint32_t> s_lowbieHomeAsked; // T4: locked (s_lowbieHomeLock)
std::atomic<bool> s_lowbieHomePending{false};

bool TakeLowbieHomeAsk(uint32_t guidLow)
{
    if (!s_lowbieHomePending.load(std::memory_order_relaxed))
        return false;
    std::lock_guard<std::mutex> guard(s_lowbieHomeLock);
    bool const taken = s_lowbieHomeAsked.erase(guidLow) != 0;
    if (s_lowbieHomeAsked.empty())
        s_lowbieHomePending.store(false, std::memory_order_relaxed);
    return taken;
}

bool BotManager::SendStrandedLowbieHome(::Player* bot)
{
    T4_GUARD_SERIAL("call BotManager::SendStrandedLowbieHome");
    if (!sPlayerbotAIConfig.relocateHopelessDeaths)
        return false;
    if (!bot || !bot->GetSession() || !bot->GetSession()->IsHeadless())
        return false;
    if (!bot->IsInWorld() || bot->IsBeingTeleported() || bot->InBattleGround())
        return false;
    if (GroupHasRealPlayer(bot))
        return false;
    BotRecord* record = BotManager::Instance().FindBot(bot->GetObjectGuid());
    // Issue #872: autonomous alts get stuck-recovery like the pool.
    if (!record || (!record->random && !AltBotService::Instance().IsAutonomous(bot->GetObjectGuid())) ||
        record->lifecycle != BotLifecycle::InWorld)
        return false;
    if (!record->masterGuid.IsEmpty())
        return false;
    if (sRandomBotFacade.IsPinnedBot(bot->GetGUIDLow()))
        return false;
    if (KeepsGroup(BotActivityLeaseManager::Instance().GetActivity(bot->GetGUIDLow())))
        return false;
    if (bot->GetLevel() >= ai::LOWBIE_GRAVEYARD_MAX_LEVEL)
        return false;

    auto& travelMgr = MaNGOS::Singleton<ai::TravelMgr>::Instance();
    int32 areaLevel = 0;
    if (!travelMgr.TryGetValidatedAreaLevel(bot->GetAreaId(), areaLevel) || areaLevel <= 0)
        return false;
    int32 homeLevel = 0;
    if (!travelMgr.TryGetValidatedAreaLevel(bot->GetHomeBindAreaId(), homeLevel) || homeLevel <= 0)
        return false;
    if (!ai::ShouldSendLowbieHome(bot->GetLevel(), true, areaLevel, homeLevel))
        return false;

    // W2b (coder 2's triage): the group leave below and the teleport are the world thread's: in a world phase the bot
    // waits for its serial turn, which runs this again (updateOneBot); before the leave, so a refusal cannot leave a
    // bot out of its group and still in place. Observe-only (mode 1) counts the ask and goes on.
    if (T4::DeferToSerialTurn(bot->GetGUIDLow(), "lowbie home"))
    {
        std::lock_guard<std::mutex> guard(s_lowbieHomeLock);
        s_lowbieHomeAsked.insert(bot->GetGUIDLow());
        s_lowbieHomePending.store(true, std::memory_order_relaxed);
        return false;
    }

    // A rescue, not a hearth: TeleportToHomebind without the hearthstone
    // cooldown, like LongStuckFallbackTeleport. Leave a bot-only group first
    // so the moved bot is not pulled back (mirrors TeleportMisplacedBot).
    if (bot->GetGroup() && bot->GetSession())
    {
        WorldPacket leave;
        bot->GetSession()->HandleGroupDisbandOpcode(leave);
    }
    if (!bot->TeleportToHomebind(0, false))
    {
        // W2b: a refusal by the teleport gate (a world phase) is not a failure; the deferral above makes it rare.
        if (!T4::InParallelBotPhase())
            sLog.outError("TortoiseBots: lowbie-home teleport failed for bot %s, retaining position", bot->GetName());
        return false;
    }
    bot->SaveToDB();
    ::PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot);
    if (ai && ai->GetAiObjectContext())
    {
        auto* travelHolder = ai->GetAiObjectContext()->GetValue<ai::TravelTarget*>("travel target");
        ai::TravelTarget* target = travelHolder ? travelHolder->Get() : nullptr;
        if (target)
        {
            MaNGOS::Singleton<ai::TravelMgr>::Instance().SetNullTravelTarget(target);
            target->SetStatus(ai::TravelStatus::TRAVEL_STATUS_EXPIRED);
            target->SetExpireIn(1000);
        }
        if (auto* deathCountValue = ai->GetAiObjectContext()->GetValue<uint32>("death count"))
            deathCountValue->Reset();
    }
    sLog.outString("TortoiseBots: sent stranded lowbie %s level %u home from area level %d",
        bot->GetName(), bot->GetLevel(), areaLevel);
    return true;
}

void BotManager::SweepStrandedBots(uint32_t diff)
{
    m_strandedSweepElapsedMs += diff;
    if (m_strandedSweepElapsedMs < STRANDED_SWEEP_INTERVAL_MS)
        return;
    m_strandedSweepElapsedMs = 0;
    if (!sPlayerbotAIConfig.relocateHopelessDeaths)
    {
        m_strandedSince.clear();
        return;
    }
    time_t now = time(nullptr);
    for (auto& [key, entry] : m_bots)
    {
        BotRecord& rec = entry.record;
        ::Player* p = nullptr;
        bool stranded = (rec.random || AltBotService::Instance().IsAutonomous(key)) &&
            rec.lifecycle == BotLifecycle::InWorld && rec.masterGuid.IsEmpty() &&
            (p = sObjectAccessor.FindPlayer(rec.characterGuid)) != nullptr &&
            p->GetSession() && p->GetSession()->IsHeadless() && p->IsInWorld() &&
            !GroupHasRealPlayer(p) && !p->InBattleGround() && !p->IsBeingTeleported() &&
            !sRandomBotFacade.IsPinnedBot(key);
        int32 areaLevel = 0;
        if (stranded)
        {
            if (!sPlayerbotAIConfig.allowIsolatedCustomStartingZones &&
                (PlayerbotAIConfig::IsIsolatedCustomZone(p->GetAreaId()) || PlayerbotAIConfig::IsIsolatedCustomZone(p->GetZoneId())))
            {
                RelocateStrandedBot(p);
                m_strandedSince.erase(key);
                continue;
            }

            auto& travelMgr = MaNGOS::Singleton<ai::TravelMgr>::Instance();
            stranded = travelMgr.TryGetValidatedAreaLevel(p->GetAreaId(), areaLevel) && areaLevel > 0 &&
                areaLevel > (int32)p->GetLevel() + 5;
        }
        if (!stranded)
        {
            m_strandedSince.erase(key);
            continue;
        }
        time_t grace = (p->GetLevel() < 10 && areaLevel >= 20) ? 60 : STRANDED_GRACE_SEC;
        auto it = m_strandedSince.find(key);
        if (it == m_strandedSince.end())
        {
            m_strandedSince.emplace(key, now);
            // Diag (planner 2026-12-19, temp; the mover split): what brought the bot here. The last action is "-"
            // unless something read the bot's action log in the last minute (reading it arms the log); the travel
            // destination says which mover sent it.
            ::PlayerbotAI* const strandedAi = PlayerbotAIStorage::Instance().GetAI(p);
            std::string lastAction = "-";
            std::string state = "-";
            if (strandedAi)
            {
                state = ::PlayerbotAI::BotStateToString(strandedAi->GetState());
                if (strandedAi->GetCurrentEngine())
                {
                    std::string const action = strandedAi->GetCurrentEngine()->GetLastAction();
                    if (!action.empty())
                        lastAction = action;
                }
            }
            ai::TravelTarget* const travel = DirectorTravelTarget(strandedAi);
            std::string const travelTo = travel && travel->GetDestination() ? travel->GetDestination()->GetTitle() : "none";
            sLog.outString("TortoiseBots: stranded stamp %s level %u: area %u areaLevel %d (grace %u s) state %s, last action %s, travel %s",
                p->GetName(), p->GetLevel(), p->GetAreaId(), areaLevel, uint32(grace), state.c_str(), lastAction.c_str(),
                travelTo.c_str());
            continue;
        }
        if (now - it->second < grace)
            continue;
        m_strandedSince.erase(it);
        RelocateStrandedBot(p);
    }
    for (auto it = m_strandedSince.begin(); it != m_strandedSince.end();)
    {
        if (m_bots.find(it->first) == m_bots.end())
            it = m_strandedSince.erase(it);
        else
            ++it;
    }
}

void BotManager::SweepAbandonedInstanceBots(uint32_t diff)
{
    m_instanceSweepElapsedMs += diff;
    if (m_instanceSweepElapsedMs < INSTANCE_SWEEP_INTERVAL_MS)
        return;
    m_instanceSweepElapsedMs = 0;

    uint32 const graceSec = sPlayerbotAIConfig.abandonedInstanceGraceSec;
    if (graceSec == 0)
    {
        m_abandonedInstanceSince.clear();
        return;
    }

    time_t const now = time(nullptr);
    for (auto& [key, entry] : m_bots)
    {
        BotRecord& rec = entry.record;
        ::Player* p = sObjectAccessor.FindPlayer(rec.characterGuid);
        AbandonedInstanceFacts facts;
        facts.isHeadless = p && p->GetSession() && p->GetSession()->IsHeadless();
        facts.inWorld = p && p->IsInWorld();
        facts.beingTeleported = p && p->IsBeingTeleported();
        facts.inBattleground = p && p->InBattleGround();
        facts.onInstanceMap = p && p->FindMap() && (p->GetMap()->IsDungeon() || p->GetMap()->IsRaid());
        facts.randomOrAutonomous = rec.random || AltBotService::Instance().IsAutonomous(key);
        facts.inWorldLifecycle = rec.lifecycle == BotLifecycle::InWorld;
        facts.hired = HireLifecycle::Instance().IsHired(rec.characterGuid);
        facts.pinned = sRandomBotFacade.IsPinnedBot(key);
        // A bot of a commanded group counts as crew too, as in the orphaned-group sweep below: a
        // server-owned run (.bot run system) takes no Dungeon lease, so its bot-only party was
        // "abandoned" here and evacuated mid-pull (Deadmines 2026-12-17 13:18: the tank sent
        // home, the group disbanded, the run unbound). The binding's own release ends it.
        facts.dungeonCrew = BotActivityLeaseManager::Instance().GetActivity(key) == BotActivity::Dungeon ||
            (p && BotCommands::KeepsRunGroup(p));
        facts.groupHasRealPlayer = p && GroupHasRealPlayer(p);
        facts.hasMaster = !rec.masterGuid.IsEmpty();
        if (facts.hasMaster && p)
        {
            ::Player* master = sObjectAccessor.FindPlayer(rec.masterGuid);
            // A bot that took over as group leader is no master here: only a
            // real player in the instance keeps the bot there.
            facts.masterInSameInstance = master && master->IsInWorld() &&
                !(master->GetSession() && master->GetSession()->IsHeadless()) &&
                master->GetMapId() == p->GetMapId() &&
                master->GetInstanceId() == p->GetInstanceId();
        }

        if (!IsAbandonedInInstance(facts))
        {
            m_abandonedInstanceSince.erase(key);
            continue;
        }

        auto it = m_abandonedInstanceSince.find(key);
        if (it == m_abandonedInstanceSince.end())
        {
            m_abandonedInstanceSince.emplace(key, now);
            continue;
        }
        if (!AbandonedInstanceGraceElapsed(it->second, now, graceSec))
            continue;
        m_abandonedInstanceSince.erase(it);

        // Leave any bot-only group first so the evacuated bot is not pulled back.
        if (p->GetGroup() && p->GetSession())
        {
            WorldPacket leave;
            p->GetSession()->HandleGroupDisbandOpcode(leave);
        }
        uint32 const fromMapId = p->GetMapId();
        if (!p->IsAlive())
        {
            p->ResurrectPlayer(0.5f, false);
            p->SpawnCorpseBones();
        }
        p->GetMotionMaster()->Clear();
        if (!p->TeleportToHomebind(0, false))
        {
            sLog.outError("TortoiseBots: abandoned-instance homebind teleport failed for bot %s on map %u",
                p->GetName(), fromMapId);
            continue;
        }
        p->SaveToDB();
        if (::PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(p))
        {
            if (ai->GetAiObjectContext())
            {
                auto* travelHolder = ai->GetAiObjectContext()->GetValue<ai::TravelTarget*>("travel target");
                if (ai::TravelTarget* target = travelHolder ? travelHolder->Get() : nullptr)
                {
                    MaNGOS::Singleton<ai::TravelMgr>::Instance().SetNullTravelTarget(target);
                    target->SetStatus(ai::TravelStatus::TRAVEL_STATUS_EXPIRED);
                    target->SetExpireIn(1000);
                }
            }
        }
        sLog.outString("TortoiseBots: evacuated abandoned instance bot %s (level %u) from map %u to homebind",
            p->GetName(), p->GetLevel(), fromMapId);
    }

    for (auto it = m_abandonedInstanceSince.begin(); it != m_abandonedInstanceSince.end();)
    {
        if (m_bots.find(it->first) == m_bots.end())
            it = m_abandonedInstanceSince.erase(it);
        else
            ++it;
    }
}

namespace {
// AiPlayerbot.ReapEmptyGroups (default 0): free the groups the module's own RemoveMember calls left empty (see
// SweepEmptyGroups). Read once like the pool switches (FindConfigEntries, else sConfig), with its start line (switch
// audit 2026-12-19: it was re-read each sweep and had no start line).
bool ReapEmptyGroupsOn()
{
    static bool const on = []()  // T4: read-only (magic static)
    {
        std::string value;
        for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries("ReapEmptyGroups"))
            if (entry.first == "AiPlayerbot.ReapEmptyGroups")
                value = entry.second;
        if (value.empty())
            value = sConfig.GetStringDefault("AiPlayerbot.ReapEmptyGroups", "0");
        bool const read = !value.empty() && std::atoi(value.c_str()) != 0;
        TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.ReapEmptyGroups: %s (free empty groups in the minute sweep)",
            read ? "on" : "off");
        return read;
    }();
    return on;
}
}

// Groups left empty (WOW Desktop's lens, 2026-12-18). Group::RemoveMember at 2 members or fewer disbands the group,
// and the core's callers then take it out of the group map and delete it (Player::RemoveFromGroup). The module's
// direct RemoveMember calls (about 15 sites: Commander, Party, BotLfgService, HireLifecycle, HireProvisionService,
// ReleaseSpiritAction) skip that step, so each such group stays in sObjectMgr's map with no members until restart.
// Counted once a minute here, on the world thread after the turns. A group in the map always has members from
// Group::Create on (GroupHandler, LFG and LFT add it only after Create), so 0 members means disbanded. With
// AiPlayerbot.ReapEmptyGroups = 1 the empty ones are freed the core's way (RemoveGroup, then delete). A
// battleground's raid groups are left alone: their BattleGround owns them.
void BotManager::SweepEmptyGroups(uint32_t diff)
{
    m_emptyGroupSweepElapsedMs += diff;
    if (m_emptyGroupSweepElapsedMs < 60000)
        return;
    ReapEmptyGroupsOn(); // read (and its start line) at the first sweep, empty groups or not
    m_emptyGroupSweepElapsedMs = 0;
    if (T4::InParallelBotPhase())
        return;

    std::vector<Group*> empty;
    uint32 total = 0;
    for (auto it = sObjectMgr.GetGroupMapBegin(); it != sObjectMgr.GetGroupMapEnd(); ++it)
    {
        ++total;
        Group* group = it->second;
        if (group && group->GetMembersCount() == 0 && !group->isBGGroup())
            empty.push_back(group);
    }
    if (empty.empty())
        return;

    std::string ids;
    for (size_t i = 0; i < empty.size() && i < 8; ++i)
        ids += (i ? " " : "") + std::to_string(empty[i]->GetId());
    bool const reap = ReapEmptyGroupsOn();
    sLog.outString("TortoiseBots: empty groups: %u of %u in the group map have no members (disbanded, never freed; "
        "ids %s%s)%s", uint32(empty.size()), total, ids.c_str(), empty.size() > 8 ? " ..." : "",
        reap ? ", freed now (ReapEmptyGroups)" : "");
    if (!reap)
        return;

    for (Group* group : empty)
    {
        sObjectMgr.RemoveGroup(group);
        delete group;
    }
}

void BotManager::SweepOrphanedBotGroups(uint32_t diff)
{
    m_orphanedGroupSweepElapsedMs += diff;
    if (m_orphanedGroupSweepElapsedMs < INSTANCE_SWEEP_INTERVAL_MS)
        return;
    m_orphanedGroupSweepElapsedMs = 0;

    uint32 const graceSec = sPlayerbotAIConfig.abandonedInstanceGraceSec;
    if (graceSec == 0)
    {
        m_orphanedGroupSince.clear();
        return;
    }

    time_t const now = time(nullptr);
    for (auto& [key, entry] : m_bots)
    {
        BotRecord& rec = entry.record;
        ::Player* p = sObjectAccessor.FindPlayer(rec.characterGuid);
        Group* group = p ? p->GetGroup() : nullptr;

        bool hasRealPlayer = p && GroupHasRealPlayer(p);
        if (!hasRealPlayer && group)
        {
            for (Group::MemberSlot const& slot : group->GetMemberSlots())
            {
                if (!IsBot(slot.guid))
                {
                    hasRealPlayer = true;
                    break;
                }
            }
        }

        OrphanedBotGroupFacts facts;
        facts.isHeadless = p && p->GetSession() && p->GetSession()->IsHeadless();
        facts.inWorld = p && p->IsInWorld();
        facts.beingTeleported = p && p->IsBeingTeleported();
        facts.inBattleground = p && p->InBattleGround();
        facts.randomBot = rec.random;
        facts.inWorldLifecycle = rec.lifecycle == BotLifecycle::InWorld;
        facts.hasMaster = !rec.masterGuid.IsEmpty();
        facts.hired = HireLifecycle::Instance().IsHired(rec.characterGuid);
        facts.pinned = sRandomBotFacade.IsPinnedBot(key);
        facts.dungeonCrew = KeepsGroup(BotActivityLeaseManager::Instance().GetActivity(key));
        facts.commandedGroup = p && BotCommands::KeepsRunGroup(p);
        facts.inGroup = group != nullptr;
        facts.groupHasRealPlayer = hasRealPlayer;

        if (!IsOrphanedInBotGroup(facts))
        {
            m_orphanedGroupSince.erase(key);
            continue;
        }

        auto it = m_orphanedGroupSince.find(key);
        if (it == m_orphanedGroupSince.end())
        {
            m_orphanedGroupSince.emplace(key, now);
            continue;
        }
        if (!AbandonedInstanceGraceElapsed(it->second, now, graceSec))
            continue;
        m_orphanedGroupSince.erase(it);

        WorldPacket leave;
        p->GetSession()->HandleGroupDisbandOpcode(leave);
        sLog.outString("TortoiseBots: random bot %s left orphaned bot-only group", p->GetName());
    }

    for (auto it = m_orphanedGroupSince.begin(); it != m_orphanedGroupSince.end();)
    {
        if (m_bots.find(it->first) == m_bots.end())
            it = m_orphanedGroupSince.erase(it);
        else
            ++it;
    }
}

// A Headless session must never render an owned bot as an account-level GM.
// Its Network owner retains all account privileges; this only normalizes the
// separately logged-in bot character after the core restores saved GM flags.
bool NormalizeHeadlessGmPresentation(::Player* bot)
{
    if (!bot || !bot->GetSession() || !bot->GetSession()->IsHeadless())
        return false;

    uint32 const gmFlags = PLAYER_EXTRA_GM_ON | PLAYER_EXTRA_GM_ACCEPT_TICKETS |
        PLAYER_EXTRA_GM_INVISIBLE | PLAYER_EXTRA_GM_CHAT |
        PLAYER_EXTRA_GM_DISABLE_SOCIAL;
    uint32 const flags = bot->GetExtraFlags();
    if (!(flags & gmFlags) && (flags & PLAYER_EXTRA_ACCEPT_WHISPERS) &&
        bot->IsGMVisible() && !bot->IsGameMaster() && bot->GetInvincibilityHpThreshold() == 0)
    {
        return false;
    }

    bot->SetInvincibilityHpThreshold(0);
    bot->SetGameMaster(false);
    if (flags & PLAYER_EXTRA_GM_CHAT)
        bot->SetGMChat(false);
    if (flags & PLAYER_EXTRA_GM_ACCEPT_TICKETS)
        bot->SetAcceptTicket(false);
    if (flags & PLAYER_EXTRA_GM_DISABLE_SOCIAL)
        bot->SetGMSocials(true);
    if (!(flags & PLAYER_EXTRA_ACCEPT_WHISPERS))
        bot->SetAcceptWhispers(true);

    // Persist only the bot's presentation flags. The owner's account rank and
    // its Network session are untouched.
    bot->SetGMVisible(true);
    return true;
}

BotEntry::~BotEntry() = default;

BotManager& BotManager::Instance()
{
    static BotManager instance;
    return instance;
}

// A character with any primary profession has been through the skill initialisation
// (or learned one on its own) - either way it must not be re-rolled.
static bool HasPrimaryProfession(::Player* player)
{
    static uint16 const kPrimary[] = { SKILL_ALCHEMY, SKILL_BLACKSMITHING, SKILL_ENCHANTING, SKILL_ENGINEERING,
                                       SKILL_HERBALISM, SKILL_LEATHERWORKING, SKILL_MINING, SKILL_SKINNING, SKILL_TAILORING };
    for (uint16 id : kPrimary)
        if (player->HasSkill(id))
            return true;
    return false;
}

namespace
{
// Defined below with the pool/pass classification it shares: a bot counts as
// player-owned when a live real player masters it or its account is not a
// registered RNDBOT pool account.
PlayerBotClassificationInputs ClassifyBot(BotEntry const& entry);

// The registry entry of a guid, by its registry key (BotGuidKey.h): end() for
// a guid that is not a player's, whatever its counter.
template <typename Map>
auto FindByGuid(Map& bots, ::ObjectGuid const& guid) -> decltype(bots.end())
{
    uint32_t key = 0;
    if (!BotRegistryKey(guid.GetRawValue(), key))
        return bots.end();
    return bots.find(key);
}
} // namespace

void BotManager::OnPlayerLogin(::Player* player)
{
    if (!player)
        return;

    auto it = m_bots.find(player->GetObjectGuid().GetCounter());
    ::WorldSession* session = player->GetSession();
    if (it != m_bots.end())
    {
        // The owner cache (OwnerCache.h): the bot's own row, read here on the world thread so its turns in the
        // parallel phase answer IsBotOwnerOrGm without a DB read.
        OwnedCharacter owned;
        GetOwnedCharacter(player->GetObjectGuid(), owned);
    }
    if (!session || session->HasNetworkTransport())
    {
        if (it != m_bots.end())
            ReleaseToClient(player);
        RebindOwnedBots(player);
        AltBotService::Instance().OnOwnerLogin(player);
        return;
    }

    if (it == m_bots.end())
        return;

    NormalizeHeadlessGmPresentation(player);

    // A character's first login on a player-rank account starts its race intro
    // (WorldSession::HandlePlayerLogin). Only the client's CMSG_COMPLETE_CINEMATIC
    // or a disconnect ends it, and until then Unit::IsTargetable refuses the
    // character as an attack target: a creature the bot hits finds no victim in
    // its threat list and evades at once, healing back to full. A Headless
    // session has no client to finish the intro, so finish it here.
    if (player->watching_cinematic_entry)
        player->CinematicEnd();

    BotEntry& entry = it->second;
    BotRecord& record = entry.record;
    if (record.enteredWorld)
        return;

    if (!entry.aiAdapter)
    {
        ::Player* masterPlayer = nullptr;
        if (record.masterGuid && !record.masterGuid.IsEmpty())
            masterPlayer = sObjectAccessor.FindPlayer(record.masterGuid);

        entry.aiAdapter = std::make_unique<PlayerbotAIAdapter>(player, masterPlayer);
    }

    if (!entry.aiAdapter->IsInitialized() && !entry.aiAdapter->Initialize())
    {
        sLog.outError("TortoiseBots: PlayerbotAI attach failed for %s; stopping the Headless session",
            player->GetName());
        record.enteredWorld = false;
        record.lifecycle = BotLifecycle::Removing;
        record.syncedInWorld = false;
        sRandomBotFacade.MarkNativePlayersDirty();
        entry.aiAdapter->Shutdown();
        BotSessionAdapter::StopHeadlessSession(record.characterGuid, true);
        return;
    }

    // Do not publish an in-world/controllable record until the adapter has
    // registered the exact AI instance that owns this live Player.
    if (!entry.aiAdapter->IsUsable())
    {
        sLog.outError("TortoiseBots: PlayerbotAI attach for %s is not usable; stopping the Headless session",
            player->GetName());
        record.enteredWorld = false;
        record.lifecycle = BotLifecycle::Removing;
        record.syncedInWorld = false;
        sRandomBotFacade.MarkNativePlayersDirty();
        entry.aiAdapter->Shutdown();
        BotSessionAdapter::StopHeadlessSession(record.characterGuid, true);
        return;
    }

    record.enteredWorld = true;
    record.lifecycle = BotLifecycle::InWorld;
    record.syncedInWorld = true;
    sRandomBotFacade.MarkNativePlayersDirty();

    // Bots created before an ability was granted (or whose provisioning never
    // reached the skill-reward pass) would be missing the spell the core gates
    // the ability on: no shoot ability for a bow, no spell 674 for Dual Wield.
    // Idempotent: it learns only what the skills the bot already has teach, and
    // restores the per-session equip flags those spells carry.
    PlayerbotFactory::EnsureSkillRewardedSpells(player);

    // The same spellbook invariant for talents: a talent rank spell the core
    // marked dependent is never written to character_spell. The load path
    // re-derives that flag on every login (a known trainer rank of the same
    // spell chain teaches the talent rank below it as dependent), so without
    // this the talent row would be deleted by the first save after the login
    // while the live spellbook keeps the spell - a 51-point shaman tank read
    // 15/35 in the armory instead of 15/36. Idempotent and O(spellbook).
    PlayerbotFactory::EnsureTalentSpellsSaved(player);

    // Helmet and cloak display on pool bots (RandomBotShowHelmet/ShowCloak):
    // the flags live in PLAYER_FLAGS, so re-applying them each login keeps
    // existing characters in step after a config change. Hired companions and
    // claimed bots read their visibility settings on the master's login path;
    // their characters are never touched here.
    if (record.random && !HireLifecycle::Instance().IsHired(player->GetObjectGuid()) &&
        !ClaimLifecycle::Instance().IsClaimed(player->GetGUIDLow()))
    {
        if (sPlayerbotAIConfig.randomBotShowHelmet)
            player->RemoveFlag(PLAYER_FLAGS, PLAYER_FLAGS_HIDE_HELM);
        else
            player->SetFlag(PLAYER_FLAGS, PLAYER_FLAGS_HIDE_HELM);

        if (sPlayerbotAIConfig.randomBotShowCloak)
            player->RemoveFlag(PLAYER_FLAGS, PLAYER_FLAGS_HIDE_CLOAK);
        else
            player->SetFlag(PLAYER_FLAGS, PLAYER_FLAGS_HIDE_CLOAK);
    }

    // Normalize Goblin and High Elf (and any random bot in custom isolated
    // starting zones lacking navmesh/transport to mainland) to standard faction
    // starting zones: Valley of Trials and Northshire. RandomBotEvenStartZones
    // counts goblins toward Durotar and high elves toward Elwynn when it picks
    // the race, so landing them anywhere else unbalanced the spread it made
    // (live 2026-10-09: the high elves sent to Dun Morogh/Teldrassil left
    // Elwynn with humans only).
    if (record.random && !sPlayerbotAIConfig.allowIsolatedCustomStartingZones)
    {
        uint32 zoneId = player->GetZoneId();
        uint32 areaId = player->GetAreaId();
        if (PlayerbotAIConfig::IsIsolatedCustomZone(zoneId) || PlayerbotAIConfig::IsIsolatedCustomZone(areaId))
        {
            bool horde = player->GetTeam() == HORDE;
            StartZoneSpawn const* spawn = horde ? &kStartZoneSpawns[0] : &kStartZoneSpawns[3];
            player->TeleportTo(spawn->map, spawn->x, spawn->y, spawn->z, spawn->o);
            player->SetHomebindToLocation(WorldLocation(spawn->map, spawn->x, spawn->y, spawn->z, spawn->o), spawn->area);
            player->SaveToDB();
            TB_LOG_DETAIL("TortoiseBots: normalized %s bot %s spawn from isolated zone %u to %s",
                horde ? "Horde" : "Alliance", player->GetName(), zoneId, spawn->name);
        }
    }

    // tw_world.spell_template: Tame Beast (1515) and the Call/Revive/Feed pet
    // kit it unlocks are baseLevel = spellLevel = 10, so a hunter cannot own a
    // pet below that level. The pool seeded one anyway (the pet strategy's
    // "initialize pet" action had no level gate), leaving level-1 pets on
    // level-1 hunters. Give it up here, before the level seed: a bot the seed
    // raises past the threshold then gets a fresh, level-fitting pet from the
    // same action instead of keeping a stale level-1 one. Owner-account
    // characters, hired companions and adopted party bots are never touched -
    // see runtime/HunterPetPolicy.h.
    if (record.random && player->GetClass() == CLASS_HUNTER &&
        player->GetLevel() < HUNTER_PET_MIN_LEVEL)
    {
        // A seeded pet usually has no live object: InitPet leaves it dead, a
        // dead current pet is saved as NOT_IN_SLOT, and login loads only the
        // current slot. So "owns a pet" is a row question, not an
        // IsLoaded question. Stabled pets stay: they are not in play.
        std::unique_ptr<QueryResult> petRows(CharacterDatabase.PQuery(
            "SELECT id FROM character_pet WHERE owner = '%u' AND (slot = '%u' OR slot > '%u')",
            player->GetGUIDLow(), uint32(PET_SAVE_AS_CURRENT), uint32(PET_SAVE_LAST_STABLE_SLOT)));

        PlayerBotClassificationInputs const classification = ClassifyBot(entry);
        HunterPetLoginInputs petInputs;
        petInputs.isPoolBot = !IsPlayerOwnedBot(classification);
        petInputs.isHiredCompanion = HireLifecycle::Instance().IsHired(player->GetObjectGuid());
        petInputs.isHunter = player->GetClass() == CLASS_HUNTER;
        petInputs.level = player->GetLevel();
        petInputs.hasPet = player->GetPet() != nullptr || petRows != nullptr;

        if (DecideHunterPetOnLogin(petInputs) == HunterPetLoginDecision::DropPetBelowThreshold)
        {
            // A loaded pet goes through Unsummon: deleting only its row would
            // leave the live object on the player, and that re-saves itself on
            // the way out.
            if (Pet* pet = player->GetPet())
                pet->Unsummon(PET_SAVE_AS_DELETED, player);

            // Pet::DeleteFromDB is the core's own removal and the only one that
            // clears character_pet together with its aura/spell/cooldown rows
            // and the character-DB pet cache entry - a bare DELETE would leave
            // the cache to re-load and re-insert the pet on the next login.
            if (petRows)
            {
                do
                {
                    Pet::DeleteFromDB(petRows->Fetch()[0].GetUInt32());
                } while (petRows->NextRow());
            }

            TB_LOG_DETAIL("TortoiseBots: dropped the below-level-%u pet of pool hunter %s",
                HUNTER_PET_MIN_LEVEL, player->GetName());
        }
    }

    // A hired companion is flagged random too, but the hire provisions its
    // level and gear itself (the master's level). Seeding it like a pool bot
    // first rolled a random start level (1-60 by default) and gear for that
    // level; the hire then lowered the level and the gear stayed on, so a
    // level 9 companion arrived in level 47 gear.
    bool const hired = HireLifecycle::Instance().IsHired(player->GetObjectGuid());
    // A lineage alt starts at level 1 like a new player; the start-level range
    // only populates a fresh world.
    bool const lineageAlt = LineageStore::Instance().IsAlt(player->GetGUIDLow());

    // Level seeding runs before the login scatter so PickLevelFittingPoint sees
    // the seeded level (the scatter itself is gated on level >= 10).
    if (record.random && !hired && !lineageAlt &&
        TortoiseBots::NeedsInitialGearSeeding(player->GetTotalPlayedTime(), sRandomBotFacade.GetValue(player->GetGUIDLow(), "levelSeeded")))
    {
        uint32 seedLevel = urand(sPlayerbotAIConfig.randomBotStartLevelMin,
            std::max(sPlayerbotAIConfig.randomBotStartLevelMin, sPlayerbotAIConfig.randomBotStartLevelMax));
        if (player->GetLevel() < seedLevel)
        {
            player->GiveLevel(seedLevel);
            // A bot born at level N never walked levels 1..N-1, so it never
            // bought their spells: pool mages seeded at 50+ knew no Fireball or
            // Frostbolt and went 0.3 kills to 8.4 deaths (Oct 2026 pool). Give
            // the seeded level's spells once, like a hired companion gets them;
            // every later level is still trained at a trainer.
            size_t const spellsBefore = player->GetSpellMap().size();
            PlayerbotFactory(player, seedLevel).LearnSeedLevelSpells();
            sRandomBotFacade.SetValue(player->GetGUIDLow(), "levelSeeded", 1);
            TB_LOG_DETAIL("TortoiseBots: seeded fresh bot %s to level %u (+%u spells).", player->GetName(), seedLevel,
                uint32(player->GetSpellMap().size() - spellsBefore));
        }
    }

    // Note: m_canDualWield is not persisted (the Player ctor clears it). The
    // flag is owned by the Dual Wield spell this login's ability pass above
    // learns and re-applies, so no class list is needed here.

    // Initial gear seeding is for fresh pool bots only, never earned progression.
    // See GearSeedingGuard.h for the dual-heuristic rule. Stamp after the
    // attempt, not before: a crash between stamp and equip must not matter, and
    // a bot that received no enrichment simply progresses on earned drops.
    // CharacterCreation creates level 1 starter kit; factory's InitEquipment
    // intentionally no-ops for <5. For any auto-created level >=5 (future
    // higher-level pool or manual leveling), trigger gear enrichment immediately
    // on world-thread login rather than waiting ~6h for RandomBotService's
    // randomize interval. Safe and synchronous; the existing
    // randomGearUpgradeEnabled setting controls this (default enabled).
    uint32 botGuidLow = player->GetGUIDLow();

    bool freshBot = TortoiseBots::NeedsInitialGearSeeding(
        player->GetTotalPlayedTime(), sRandomBotFacade.GetValue(botGuidLow, "seeded"));
    bool const claimed = ClaimLifecycle::Instance().IsClaimed(botGuidLow);
    if (record.random && !hired && !claimed && sPlayerbotAIConfig.randomGearUpgradeEnabled && player->GetLevel() >= 5 && freshBot)
    {
        sRandomBotFacade.UpdateGearSpells(player);
        sRandomBotFacade.SetValue(botGuidLow, "seeded", 1);
        TB_LOG_DETAIL("TortoiseBots: seeded starter gear for fresh bot %s.", player->GetName());
    }

    // Skills are separate from gear seeding. A level-1 pool bot never passes
    // through a level pipeline: it would keep weapon
    // skill 1 for good and never get a profession, so grind, craft and gather have
    // nothing to work with. Give such a bot the level-bound skill set once, at any
    // level; from then on it trains and skills up on its own. "Once" is decided from
    // the character itself - a bot that already has a primary profession is left
    // alone - because the facade values live in memory only and would not survive a
    // restart (which would re-roll professions every time). Pool eligibility uses
    // the same tested policy helper as the seed path (DecideProfessionGrant):
    // SecondariesOnly at 1-4 still enters (InitTradeSkills grants secondaries at
    // any level), LeaveAlone never enters. Primaries land from level
    // PRIMARY_PROFESSION_MIN_LEVEL (5): a level-1..4 bot on login gets weapon
    // skills plus First Aid/Cooking/Fishing and earns its pair on the ding
    // (AutoLearnSpellAction) or the next login at 5+.
    TortoiseBots::ProfessionGrantInputs skillInputs{ player->GetLevel(), record.random, HasPrimaryProfession(player) };
    if (TortoiseBots::DecideProfessionGrant(skillInputs) != TortoiseBots::ProfessionGrantDecision::LeaveAlone)
    {
        PlayerbotFactory skills(player, player->GetLevel());
        skills.InitAllSkills();
        TB_LOG_DETAIL("TortoiseBots: bot %s received its level-bound skills and professions.", player->GetName());
    }

    // Idempotent kit top-up for a bot that already had a profession when it logged
    // in: InitAllSkills granted professions without the profession tools until this
    // change, so such a bot can hold the skill and still be refused by
    // LootObject::IsLootPossible, which requires the knife/pick. StoreItem skips
    // anything the bot already owns, so this is a no-op for a bot that has its kit.
    if (record.random)
    {
        PlayerbotFactory tools(player, player->GetLevel());
        tools.AddTools();
        if (player->GetLevel() >= 18)
            tools.InitMounts();
        // A bot that already had its profession never re-enters InitAllSkills
        // above, so the specialization gate is checked here on every login.
        tools.EnsureSpecializations();
        if (sPlayerbotAIConfig.professionsGrowWithLevel)
            tools.LearnSpecializationRecipes();
        // Issue #401 backstop for the live pool: free bots created before the
        // starter set get it on login, not only at creation. Hired companions
        // and owned alts are never touched: their kit is the player's business
        // (see PlayerBotClassification.h). Every helper checks current state
        // first; nothing earned is ever moved.
        PlayerBotClassificationInputs const kitClassification = ClassifyBot(entry);
        if (!IsPlayerOwnedBot(kitClassification) &&
            !HireLifecycle::Instance().IsHired(player->GetObjectGuid()))
            tools.EnsureStarterKit();
    }

    // An alt that was already past its class quests when the setting was turned
    // on would otherwise wait for its next level-up to get their spells.
    if (!record.random && sPlayerbotAIConfig.autoLearnQuestSpellsAlts)
    {
        if (PlayerbotAI* ai = entry.aiAdapter->GetAI())
            ai->DoSpecificAction("auto learn spell");
    }

    // Pool and hired bots seeded before an item joined the gear blacklist still
    // wear it; their slot is not re-geared until a level-up, so strip it here
    // and let the normal gear pass fill the slot with a fitting piece.
    // Destroyed for good: the equip audit does not check the blacklist, so a
    // stripped piece left in the bags would just be worn again.
    if (record.random)
    {
        bool stripped = false;
        for (uint8 slot = EQUIPMENT_SLOT_START; slot < EQUIPMENT_SLOT_END; ++slot)
        {
            Item* worn = player->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
            if (worn && worn->GetProto() &&
                TortoiseBots::GearBlacklistBlocks(sPlayerbotAIConfig.randomGearBlacklist, worn->GetProto()->ItemId))
            {
                player->DestroyItem(INVENTORY_SLOT_BAG_0, slot, true);
                stripped = true;
            }
        }
        if (stripped && !hired && sPlayerbotAIConfig.randomGearUpgradeEnabled && player->GetLevel() >= 5)
            sRandomBotFacade.UpdateGearSpells(player);
    }

    // One-shot random scatter on headless login only; fail-closed, no DB mutation, no homebind.
    // Must run AFTER gear seeding and skills so the bot is fully initialized before any map transfer.
    TryRandomTeleport(player, record);

    // Pool bots opt into PvP everywhere: the /pvp preference survives the
    // server's PvP flag timer, a plain SetPvP does not. Re-applied on every
    // login because relog clears the preference. Owned and hired bots stay
    // untouched. War Mode is not used, so no XP bonus rides along.
    if (record.random && ::sPlayerbotAIConfig.randomBotForcePvp &&
        PoolBotInPvpFlaggedShare(player->GetGUIDLow(), ::sPlayerbotAIConfig.randomBotForcePvpPercent) &&
        !HireLifecycle::Instance().IsHired(player->GetObjectGuid()) &&
        !player->HasFlag(PLAYER_FLAGS, PLAYER_FLAGS_PVP_DESIRED))
    {
        player->SetFlag(PLAYER_FLAGS, PLAYER_FLAGS_PVP_DESIRED);
        player->UpdatePvP(true);
    }

    TB_LOG_DETAIL("TortoiseBots: bot %s entered world through native PlayerScript", player->GetName());
}

void BotManager::OnPlayerBeforeLogout(::Player* player)
{
    if (!player)
        return;

    // A bot's held master pointer to this player, owner or not (DetachOwnedBots below covers owned bots only; a
    // group-set master is not one): cleared before the player is freed. GetLiveMaster re-checks most reads, but
    // PlayerbotAI still dereferences `master` directly in places. Logout runs from the session update, off the phase.
    T4_GUARD("m_bots walk (BotManager::OnPlayerBeforeLogout)");
    for (auto& kv : m_bots)
        if (kv.second.aiAdapter)
            if (::PlayerbotAI* ai = kv.second.aiAdapter->GetAI())
                if (ai->MasterPointerIs(player))
                    ai->ClearMasterPointer();

    ::WorldSession* session = player->GetSession();
    if (!session || !session->IsHeadless())
    {
        AltBotService::Instance().OnOwnerLogout(player);
        TortoiseBots::DowntimeService::OnOwnerLogout(player);
        DetachOwnedBots(player);
    }
    else
    {
        if (::PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(player))
            ai->AbandonCamp("logout");
        auto saved = m_bots.find(player->GetObjectGuid().GetCounter());
        if (saved != m_bots.end() && saved->second.aiAdapter)
            saved->second.aiAdapter->SavePlayerSnapshot();
        // The `.bot gear` pin survives logout/relog (it ends on a new
        // `.bot gear` pass, dismiss, or character deletion).
        AltBotService::Instance().OnBotLogout(player);
    }
    if (::PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(player))
        ai->EndMoveFreeze("logout");
    TortoiseBots::DowntimeService::OnBotLogout(player);
    auto it = m_bots.find(player->GetObjectGuid().GetCounter());
    if (it == m_bots.end())
        return;

    if (it->second.aiAdapter)
        it->second.aiAdapter->Shutdown();

    if (it->second.record.lifecycle != BotLifecycle::Removing)
        it->second.record.lifecycle = BotLifecycle::Removing;
    it->second.record.syncedInWorld = false;
    sRandomBotFacade.MarkNativePlayersDirty();
}

void BotManager::OnPlayerLogout(::Player* player)
{
    if (!player)
        return;

    auto it = m_bots.find(player->GetObjectGuid().GetCounter());
    if (it != m_bots.end() && it->second.aiAdapter)
        it->second.aiAdapter->Shutdown();
    if (it != m_bots.end())
        it->second.record.syncedInWorld = false;
    // The owner cache: read again at the next login (an owner change while offline is seen then).
    OwnerCache::Forget(player->GetObjectGuid().GetCounter());
    sRandomBotFacade.MarkNativePlayersDirty();
}

void BotManager::DetachOwnedBots(::Player* master)
{
    if (!master)
        return;

    ObjectGuid masterGuid = master->GetObjectGuid();
    for (auto& kv : m_bots)
    {
        BotEntry& entry = kv.second;
        if (entry.record.masterGuid != masterGuid)
            continue;

        ::Player* bot = sObjectAccessor.FindPlayer(entry.record.characterGuid);
        if (!bot || !bot->GetSession() || !bot->GetSession()->IsHeadless())
            continue;

        if (entry.aiAdapter && entry.aiAdapter->IsInitialized())
            entry.aiAdapter->DetachMaster();
        else if (PlayerbotAIStorage::Instance().GetAI(bot))
            sLog.outError("TortoiseBots: cannot detach master for %s because the module AI adapter is unavailable",
                bot->GetName());

        TB_LOG_DEBUG("TortoiseBots: detached live master pointer %s from bot %s; ownership GUID retained",
            master->GetName(), bot->GetName());
    }
}

void BotManager::RebindOwnedBots(::Player* master)
{
    if (!master || !master->GetSession() || !master->GetSession()->HasNetworkTransport())
        return;

    ObjectGuid masterGuid = master->GetObjectGuid();
    uint32 masterAccountId = master->GetSession()->GetAccountId();
    Group* masterGroup = master->GetGroup();

    if (masterGroup && !masterGroup->IsLeader(masterGuid))
    {
        // If the current leader is a headless bot, transfer leadership to the live human player.
        Player* currentLeader = sObjectMgr.GetPlayer(masterGroup->GetLeaderGuid());
        if (currentLeader && currentLeader->GetSession() && currentLeader->GetSession()->IsHeadless())
        {
            masterGroup->ChangeLeader(masterGuid);
        }
    }

    for (auto& kv : m_bots)
    {
        BotEntry& entry = kv.second;
        if (entry.record.lifecycle != BotLifecycle::InWorld)
            continue;

        uint32 botOwner = entry.record.ownerAccountId ? entry.record.ownerAccountId : entry.record.accountId;
        bool isOwner = botOwner == masterAccountId;
        bool isGm = master->GetSession()->GetSecurity() >= SEC_GAMEMASTER;

        // An alt-bot keeps playing on its own; `.bot add` takes it back.
        if (AltBotService::Instance().IsAutonomous(entry.record.characterGuid))
            continue;

        // A GM takes over bots of his own group only: every masterless pool
        // bot would otherwise follow and whisper to him on login.
        bool shouldRebind = (entry.record.masterGuid == masterGuid);
        if (!shouldRebind && (isOwner || isGm) && masterGroup && masterGroup->IsMember(entry.record.characterGuid))
            shouldRebind = true;
        else if (!shouldRebind && isOwner &&
                 (entry.record.masterGuid.IsEmpty() || !sObjectAccessor.FindPlayer(entry.record.masterGuid)))
            shouldRebind = true;

        if (!shouldRebind)
            continue;

        ::Player* bot = sObjectAccessor.FindPlayer(entry.record.characterGuid);
        if (!bot || !bot->GetSession() || !bot->GetSession()->IsHeadless())
            continue;

        entry.record.masterGuid = masterGuid;
        if (entry.aiAdapter && entry.aiAdapter->IsInitialized())
        {
            entry.aiAdapter->RebindMaster(master);
            if (PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot))
            {
                if (ai->HasStrategy("follow", BotState::BOT_STATE_NON_COMBAT))
                {
                    ai::Event followEvent("follow", "", master);
                    ai->DoSpecificAction("follow chat shortcut", followEvent, true);
                }
            }
        }
        else if (PlayerbotAIStorage::Instance().GetAI(bot))
            sLog.outError("TortoiseBots: cannot rebind master for %s because the module AI adapter is unavailable",
                bot->GetName());
        BotActivityLeaseManager::Instance().ClaimForMaster(entry.record.characterGuid.GetCounter());

        TB_LOG_DETAIL("TortoiseBots: rebound master %s to existing Headless bot %s; mature movement preserved",
            master->GetName(), bot->GetName());
    }
}

void BotManager::ReleaseToClient(::Player* player)
{
    if (!player)
        return;

    auto it = m_bots.find(player->GetObjectGuid().GetCounter());
    if (it == m_bots.end())
        return;

    if (it->second.aiAdapter)
    {
        it->second.aiAdapter->SavePlayerSnapshot();
        it->second.aiAdapter->Shutdown();
    }

    TB_LOG_DETAIL("TortoiseBots: releasing module control of %s to a network client", player->GetName());
    AltBotService::Instance().OnReclaimed(player);
    uint32_t guidLow = player->GetObjectGuid().GetCounter();
    T4_GUARD("m_bots erase (BotManager)");
    m_bots.erase(it);
    sRandomBotFacade.MarkNativePlayersDirty();
    // Human reclaim owns the character now: evict any background lease with
    // active cleanup, then drop the master lock so no ghost lease lingers.
    BotActivityLeaseManager::Instance().ClaimForMaster(guidLow);
    BotActivityLeaseManager::Instance().ReleaseMaster(guidLow);
}

namespace {
bool& LioOff(); // L-io, defined before RemoveBot
} // namespace

void BotManager::Shutdown()
{
    // L-io (wow review): no logout budget from here, and the removals still queued go first, each with its own save
    // flag, so every one gets its LogoutPlayer before the teardown.
    LioOff() = true;
    if (!m_pendingBotRemovals.empty())
    {
        std::vector<PendingBotRemoval> pending;
        pending.swap(m_pendingBotRemovals);
        for (auto const& removal : pending)
            RemoveBot(removal.characterGuid, removal.save);
    }

    std::vector<::ObjectGuid> guids;
    guids.reserve(m_bots.size());
    for (auto const& pair : m_bots)
        guids.push_back(pair.second.record.characterGuid);

    for (auto const& guid : guids)
        RemoveBot(guid, true);

    // Think pool last: the bots that held its futures are gone, and a job
    // still running finishes before the travel data it reads is torn down.
    ThinkPool::Instance().Stop();
    // T4s S-b 5: the parallel-turn threads end here, while the databases are up (OnShutdown runs before the core's
    // final saves), not at static destruction.
    StopT4Pool();
}

namespace
{
// Think pool start (AiPlayerbot.ThinkThreads, runtime/ThinkPool.h). Read here,
// not in PlayerbotAIConfig.h, so the switch costs no module-wide rebuild.
// Restart-only: read once, on the first bot pass. World thread.
bool gThinkPoolStartTried = false;

void StartThinkPoolOnce()
{
    if (gThinkPoolStartTried)
        return;
    gThinkPoolStartTried = true;

    // From aiplayerbot.conf (exact key), not a PlayerbotAIConfig member;
    // the world config (tortoise_bots.conf) as a fallback.
    int wanted = -1;
    for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries("ThinkThreads"))
        if (entry.first == "AiPlayerbot.ThinkThreads")
            wanted = std::atoi(entry.second.c_str());
    if (wanted < 0)
        wanted = sConfig.GetIntDefault("AiPlayerbot.ThinkThreads", 0);
    if (wanted <= 0)
        return;
    unsigned const threads = static_cast<unsigned>(std::min(wanted, 8));
    // Terrain may be read off the world thread only when the core loaded all
    // of it at startup and never unloads it: then no map, vmap or mmap tile
    // is ever loaded while a worker reads (ThinkPool::TerrainSafe).
    bool const terrainSafe = sWorld.getConfig(CONFIG_BOOL_TERRAIN_PRELOAD_CONTINENTS) &&
        sWorld.getConfig(CONFIG_BOOL_TERRAIN_PRELOAD_INSTANCES) && !sWorld.getConfig(CONFIG_BOOL_GRID_UNLOAD);
    // Shared caches the jobs read must be read-only before any worker runs:
    // the area level cache fills lazily, so fill all of it now (world thread).
    auto const freezeStart = std::chrono::steady_clock::now();
    ai::FreezeTravelAreaLevels();
    uint32_t const freezeMs = static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - freezeStart).count());
    // Queue room: a few searches per worker; past that a request runs the old way.
    ThinkPool::Instance().Start(threads, threads * 16, terrainSafe);
    TB_LOG_BASIC("TortoiseBots: think pool started, %u worker threads (area levels frozen in %u ms), terrain %s", threads, freezeMs,
        terrainSafe ? "preloaded (terrain jobs allowed)" :
        "not preloaded (terrain jobs stay on the world thread; set Terrain.Preload.Continents = 1, "
        "Terrain.Preload.Instances = 1 and GridUnload = 0 in mangosd.conf to allow them)");
}
} // namespace

bool BotManager::RunPendingAddRemoveTest(uint32_t accountId, ::ObjectGuid guid)
{
    HeadlessSessionState st = BotSessionAdapter::GetHeadlessSessionState(guid);
    if (st != HeadlessSessionState::NotFound ||
        sObjectAccessor.FindPlayer(guid) || FindBot(guid))
    {
        sLog.outError("TortoiseBots: PendingAddRemoveTest precondition failed for acct %u guid %s",
            accountId, guid.GetString().c_str());
        return false;
    }

    bool queued = AddBot(accountId, guid);
    bool removed = RemoveBot(guid, false);
    bool noSession = BotSessionAdapter::GetHeadlessSessionState(guid) == HeadlessSessionState::NotFound;
    bool noPlayer = !sObjectAccessor.FindPlayer(guid);
    bool noRecord = !FindBot(guid);

    bool passed = queued && removed && noSession && noPlayer && noRecord;
    TB_LOG_BASIC("TortoiseBots: PendingAddRemoveTest %s acct %u queued %u session %u player %u record %u",
        passed ? "PASSED" : "FAILED", accountId, queued, !noSession, !noPlayer, !noRecord);
    return passed;
}

bool BotManager::AddBot(uint32_t accountId, ::ObjectGuid guid, ::ObjectGuid masterGuid)
{
    return AddBotWithMaster(accountId, guid, masterGuid);
}

bool BotManager::AddRandomBot(uint32_t accountId, ::ObjectGuid guid)
{
    bool ok = AddBotWithMaster(accountId, guid, ::ObjectGuid());
    if (ok)
        if (BotRecord* record = FindBot(guid))
            record->random = true;
    return ok;
}

bool BotManager::AddBotWithMaster(uint32_t accountId, ::ObjectGuid guid, ::ObjectGuid masterGuid)
{
    uint32_t key = 0;
    if (!BotRegistryKey(guid.GetRawValue(), key))
    {
        TB_LOG_DETAIL("TortoiseBots: AddBot guid %s is not a player guid", guid.GetString().c_str());
        return false;
    }
    if (AhBotSellerAccount::Instance().IsSellerGuid(key) ||
        AhBotSellerAccount::Instance().IsSellerAccount(accountId))
    {
        sLog.outError("TortoiseBots: AddBot %s on acct %u rejected (AH bot seller characters never log in)",
            guid.GetString().c_str(), accountId);
        return false;
    }
    auto it = m_bots.find(key);
    if (it != m_bots.end())
    {
        TB_LOG_DETAIL("TortoiseBots: AddBot guid %s already tracked (state %u enteredWorld %u)",
            guid.GetString().c_str(), static_cast<uint32_t>(it->second.record.lifecycle), it->second.record.enteredWorld);
        return false;
    }

    HeadlessSessionState state = BotSessionAdapter::GetHeadlessSessionState(guid);
    if (sObjectAccessor.FindPlayer(guid) ||
        state != HeadlessSessionState::NotFound)
    {
        sLog.outError("TortoiseBots: AddBot guid %s rejected because the character already has a live or pending session (state %u)",
            guid.GetString().c_str(), static_cast<uint32>(state));
        return false;
    }

    if (!BotSessionAdapter::StartHeadlessSession(accountId, guid))
        return false;

    BotEntry entry;
    entry.record.accountId = accountId;
    entry.record.characterGuid = guid;
    entry.record.masterGuid = masterGuid;
    entry.record.lifecycle = BotLifecycle::PendingAdd;
    T4_GUARD("m_bots insert (BotManager::AddBot)");
    m_bots.emplace(key, std::move(entry));
    sRandomBotFacade.MarkNativePlayersDirty();
    if (!masterGuid.IsEmpty())
        BotActivityLeaseManager::Instance().ClaimForMaster(key);
    TB_LOG_DETAIL("TortoiseBots: AddBot %s on acct %u master %s (PendingAdd, StartHeadlessSession)",
        guid.GetString().c_str(), accountId, masterGuid.GetString().c_str());
    return true;
}

namespace
{
// The owner cache (OwnerCache.h). rows: character guid low -> its owner row, or nullopt for "no row" (cached too, so
// a bot nobody owns is answered in the phase). Every find, insert and erase under `lock` (a leaf lock: the DB read
// and RequestSerialTurn run outside it).
struct OwnerCacheState
{
    std::mutex lock;
    std::unordered_map<uint32_t, std::optional<OwnedCharacter>> rows;
    uint32_t phaseHits = 0;
    uint32_t phaseMisses = 0;
    uint32_t lineMs = 0;
};

OwnerCacheState& Owners()
{
    static OwnerCacheState state; // T4: locked: a struct, its map under state.lock
    return state;
}

bool QueryOwnedCharacter(uint32_t characterGuidLow, OwnedCharacter& result)
{
    std::unique_ptr<QueryResult> query(CharacterDatabase.PQuery(
        "SELECT `owner_account_id`, `character_account_id`, `character_guid`, `master_guid` "
        "FROM `tortoise_bots_owned_character` WHERE `character_guid` = '%u' LIMIT 1",
        characterGuidLow));
    if (!query)
        return false;

    Field* fields = query->Fetch();
    result.ownerAccountId = fields[0].GetUInt32();
    result.characterAccountId = fields[1].GetUInt32();
    result.characterGuid = ::ObjectGuid(HIGHGUID_PLAYER, fields[2].GetUInt32());
    result.masterGuid = ::ObjectGuid(HIGHGUID_PLAYER, fields[3].GetUInt32());
    return true;
}

// World thread, from OnWorldUpdate: the minute's line, only when the phase read the cache.
void NoteOwnerCacheMinute(uint32_t diff)
{
    OwnerCacheState& cache = Owners();
    std::lock_guard<std::mutex> guard(cache.lock);
    cache.lineMs += diff;
    if (cache.lineMs < 60000)
        return;
    cache.lineMs = 0;
    if (cache.phaseHits || cache.phaseMisses)
        TB_LOG_BASIC("TortoiseBots: owner cache: %u phase hits, %u misses (serial turn asked) in the last minute "
            "(%u characters cached)", cache.phaseHits, cache.phaseMisses, static_cast<uint32_t>(cache.rows.size()));
    cache.phaseHits = 0;
    cache.phaseMisses = 0;
}
} // namespace

namespace OwnerCache
{
bool LookupWouldDefer(uint32_t characterGuidLow)
{
    if (!T4::InParallelBotPhase())
    {
        // T5-W W1: an observe-only turn counts the ask a miss would make, and reads on as before.
        if (T4::ObservingPhase())
        {
            OwnerCacheState& cache = Owners();
            bool miss = false;
            {
                std::lock_guard<std::mutex> guard(cache.lock);
                miss = !cache.rows.count(characterGuidLow);
            }
            if (miss)
                T4::NoteWouldAsk("owner lookup");
        }
        return false;
    }
    OwnerCacheState& cache = Owners();
    {
        std::lock_guard<std::mutex> guard(cache.lock);
        if (cache.rows.count(characterGuidLow))
            return false;
        ++cache.phaseMisses;
    }
    if (uint32_t const guidLow = T4::PhaseBot().guidLow)
        T4::RequestSerialTurn(guidLow, "owner lookup");
    return true;
}

void Forget(uint32_t characterGuidLow)
{
    OwnerCacheState& cache = Owners();
    std::lock_guard<std::mutex> guard(cache.lock);
    cache.rows.erase(characterGuidLow);
}
} // namespace OwnerCache

bool BotManager::RegisterOwnedCharacter(uint32_t ownerAccountId, uint32_t characterAccountId,
    ::ObjectGuid characterGuid, ::ObjectGuid masterGuid)
{
    if (!ownerAccountId || characterGuid.IsEmpty())
        return false;
    if (AhBotSellerAccount::Instance().IsSellerGuid(characterGuid.GetCounter()) ||
        AhBotSellerAccount::Instance().IsSellerAccount(characterAccountId))
        return false;

    bool stored = CharacterDatabase.PExecute(
        "REPLACE INTO `tortoise_bots_owned_character` "
        "(`character_guid`, `owner_account_id`, `character_account_id`, `master_guid`) "
        "VALUES ('%u', '%u', '%u', '%u')",
        characterGuid.GetCounter(), ownerAccountId, characterAccountId,
        masterGuid.IsEmpty() ? 0 : masterGuid.GetCounter());
    if (!stored)
    {
        sLog.outError("TortoiseBots: could not persist ownership for character %s (owner account %u)",
            characterGuid.GetString().c_str(), ownerAccountId);
        return false;
    }

    if (BotRecord* record = FindBot(characterGuid))
        record->ownerAccountId = ownerAccountId;
    {
        OwnedCharacter row;
        row.ownerAccountId = ownerAccountId;
        row.characterAccountId = characterAccountId;
        row.characterGuid = characterGuid;
        row.masterGuid = masterGuid;
        OwnerCacheState& cache = Owners();
        std::lock_guard<std::mutex> guard(cache.lock);
        cache.rows[characterGuid.GetCounter()] = row;
    }
    return true;
}

// In the parallel phase: the cached row only (OwnerCache.h). A miss answers "no owner" for this turn and asks a
// serial turn, where the read runs; a queued command's auth defers instead (PlayerbotAI::HandleCommands, S1).
bool BotManager::GetOwnedCharacter(::ObjectGuid characterGuid, OwnedCharacter& result)
{
    uint32_t const guidLow = characterGuid.GetCounter();
    OwnerCacheState& cache = Owners();
    if (T4::InParallelBotPhase())
    {
        {
            std::lock_guard<std::mutex> guard(cache.lock);
            auto it = cache.rows.find(guidLow);
            if (it != cache.rows.end())
            {
                ++cache.phaseHits;
                if (!it->second)
                    return false;
                result = *it->second;
                return true;
            }
        }
        OwnerCache::LookupWouldDefer(guidLow);
        return false;
    }
    if (T4::ObservingPhase())
        OwnerCache::LookupWouldDefer(guidLow); // T5-W W1: counts a miss's ask; the read runs below as before
    OwnedCharacter row;
    bool const found = QueryOwnedCharacter(guidLow, row);
    std::lock_guard<std::mutex> guard(cache.lock);
    if (found)
    {
        cache.rows[guidLow] = row;
        result = row;
    }
    else
        cache.rows[guidLow] = std::nullopt;
    return found;
}

std::vector<OwnedCharacter> BotManager::GetOwnedCharacters(uint32_t ownerAccountId)
{
    std::vector<OwnedCharacter> result;
    if (!ownerAccountId)
        return result;

    // Same-account characters are owned candidates even before their first
    // Headless login; explicit rows extend the roster to GM-owned accounts.
    std::unique_ptr<QueryResult> query(CharacterDatabase.PQuery(
        "SELECT COALESCE(o.`owner_account_id`, c.`account`), c.`account`, c.`guid`, "
        "COALESCE(o.`master_guid`, 0), c.`name`, c.`class`, c.`online`, c.`map`, "
        "c.`zone`, c.`position_x`, c.`position_y`, c.`position_z` "
        "FROM `characters` c "
        "LEFT JOIN `tortoise_bots_owned_character` o "
        "ON o.`character_guid` = c.`guid` AND o.`owner_account_id` = '%u' "
        "WHERE c.`deleteDate` IS NULL "
        "AND (c.`account` = '%u' OR o.`character_guid` IS NOT NULL) "
        "ORDER BY c.`name`, c.`guid`",
        ownerAccountId, ownerAccountId));
    if (!query)
        return result;

    do
    {
        Field* fields = query->Fetch();
        OwnedCharacter row;
        row.ownerAccountId = fields[0].GetUInt32();
        row.characterAccountId = fields[1].GetUInt32();
        row.characterGuid = ::ObjectGuid(HIGHGUID_PLAYER, fields[2].GetUInt32());
        row.masterGuid = ::ObjectGuid(HIGHGUID_PLAYER, fields[3].GetUInt32());
        row.name = fields[4].GetString();
        row.classId = static_cast<uint8_t>(fields[5].GetUInt32());
        row.characterOnline = fields[6].GetUInt32() != 0;
        row.mapId = fields[7].GetUInt32();
        row.zoneId = fields[8].GetUInt32();
        row.positionX = fields[9].GetFloat();
        row.positionY = fields[10].GetFloat();
        row.positionZ = fields[11].GetFloat();
        if (AhBotSellerAccount::Instance().IsSellerGuid(row.characterGuid.GetCounter()) ||
            AhBotSellerAccount::Instance().IsSellerAccount(row.characterAccountId))
            continue;
        result.push_back(std::move(row));
    } while (query->NextRow());
    return result;
}

// L-io: bulk login and logout throttle (WOW Desktop, 2026-12-19). R136 ramp: p95 tick 1952 ms at 2000 bots and 983 ms
// at 1500, COREPROF results 492 ms (the login holders' callbacks run HandlePlayerLogin on the world thread); a 700-bot
// logout burst (`.bot make remove` of a roster: one RemoveBot each, LogoutPlayer(save) inline) gave 4.3-8.9 s turns.
// Three switches, all 0 = as before (FindConfigEntries + sConfig, read every 10 s):
//   AiPlayerbot.LogoutsPerTick N: the first N removals of a world tick stop their session at once, as today; later ones
//     are queued (Removing, no AI turn: UpdateBots serves InWorld only) and the post-update drain stops N a tick, in
//     order. Never at shutdown.
//   AiPlayerbot.PoolLoginsInFlight N: a pool pass starts logins only while fewer than N bots are PendingAdd (holder
//     queued or loading), so the callbacks arrive spread instead of in one tick.
//   AiPlayerbot.PoolLoginTickCeilingMs T: a pool pass starts no login when the last world tick took more than T ms.
// The core's own per-tick budget for those callbacks is mangosd.conf AsyncQueriesTickTimeout (ms; the rest wait for
// the next tick, in order). A line a minute while any is on: "L-io logouts ... | logins ...". World thread only.
namespace {
struct LioState
{
    uint32_t logoutsThisTick = 0;
    uint32_t pendingAdd = 0;   // PendingAdd records at the last OnWorldUpdate
    uint32_t lastDiffMs = 0;   // the last world tick's diff
    uint32_t windowMs = 0;
    uint32_t immediate = 0, deferred = 0, queueMax = 0;
    uint32_t passes = 0, paused = 0, capped = 0, inFlightMax = 0, tickMsMax = 0;
    uint32_t pausedRun = 0;    // consecutive paused passes now (kept across windows)
    uint32_t pausedRunMax = 0; // the longest run in the window
};

// BotManager::Shutdown sets it before its logouts: from then on no budget, whatever IsShutdowning says.
bool& LioOff()
{
    // T4: world-thread
    T4_WORLD_THREAD_ONLY("BotManager.cpp"); // T5-W W2 (race-hunt 9): the thread-role check
    static bool off = false;
    return off;
}

LioState& Lio()
{
    // T4: world-thread (OnWorldUpdate, RemoveBot's serial path, the pool pass)
    T4_WORLD_THREAD_ONLY("BotManager.cpp"); // T5-W W2 (race-hunt 9): the thread-role check
    static LioState state;
    return state;
}

uint32_t LioSwitch(char const* shortKey, char const* key, uint32_t& value, uint32_t& readAt, bool& logged)
{
    uint32_t const now = WorldTimer::getMSTime();
    if (readAt && WorldTimer::getMSTimeDiff(readAt, now) < 10000)
        return value;
    readAt = now ? now : 1;
    std::string text;
    for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries(shortKey))
        if (entry.first == key)
            text = entry.second;
    if (text.empty())
        text = sConfig.GetStringDefault(key, "0");
    int const parsed = std::atoi(text.c_str());
    uint32_t const next = parsed > 0 ? uint32_t(parsed) : 0;
    if (!logged || next != value)
        TB_LOG_BASIC("TortoiseBots: run switch %s = %u", key, next);
    logged = true;
    value = next;
    return value;
}

// K-2 (planner 2026-12-19; core ca24969f4 Map.cpp): AiPlayerbot.CellSleep 1 lets a pool bot asleep far from every real
// player keep only its own cell updating. Re-read every 10 s like the L-io switches; default 0.
uint32_t CellSleepSwitch()
{
    static uint32_t value = 0, readAt = 0;
    static bool logged = false;
    return LioSwitch("CellSleep", "AiPlayerbot.CellSleep", value, readAt, logged);
}

uint32_t LogoutsPerTick()
{
    static uint32_t value = 0, readAt = 0;
    static bool logged = false;
    return LioSwitch("LogoutsPerTick", "AiPlayerbot.LogoutsPerTick", value, readAt, logged);
}

uint32_t PoolLoginsInFlight()
{
    static uint32_t value = 0, readAt = 0;
    static bool logged = false;
    return LioSwitch("PoolLoginsInFlight", "AiPlayerbot.PoolLoginsInFlight", value, readAt, logged);
}

uint32_t PoolLoginTickCeilingMs()
{
    static uint32_t value = 0, readAt = 0;
    static bool logged = false;
    return LioSwitch("PoolLoginTickCeilingMs", "AiPlayerbot.PoolLoginTickCeilingMs", value, readAt, logged);
}

// RemoveBot's serial path: true when this removal waits for the drain (the tick's budget is spent).
bool LioDeferLogout()
{
    uint32_t const perTick = LogoutsPerTick();
    if (!perTick || LioOff() || sWorld.IsShutdowning())
        return false;
    LioState& lio = Lio();
    if (lio.logoutsThisTick < perTick)
    {
        ++lio.logoutsThisTick;
        ++lio.immediate;
        return false;
    }
    ++lio.deferred;
    return true;
}

// OnWorldUpdate, at its start: a new tick's budget, and the minute line.
void LioTick(uint32_t diff)
{
    LioState& lio = Lio();
    lio.logoutsThisTick = 0;
    lio.lastDiffMs = diff;
    lio.tickMsMax = std::max(lio.tickMsMax, diff);
    lio.windowMs += diff;
    if (lio.windowMs < 60000)
        return;
    if (LogoutsPerTick() || PoolLoginsInFlight() || PoolLoginTickCeilingMs())
        TB_LOG_BASIC("TortoiseBots: L-io logouts immediate=%u deferred=%u queueMax=%u | logins passes=%u paused=%u capped=%u inFlightMax=%u pausedRunNow=%u pausedRunMax=%u | tickMsMax=%u (%.0f s)",
            lio.immediate, lio.deferred, lio.queueMax, lio.passes, lio.paused, lio.capped, lio.inFlightMax, lio.pausedRun,
            lio.pausedRunMax, lio.tickMsMax, lio.windowMs / 1000.0);
    uint32_t const keepTick = lio.logoutsThisTick, keepPending = lio.pendingAdd, keepDiff = lio.lastDiffMs;
    uint32_t const keepRun = lio.pausedRun;
    lio = LioState();
    lio.logoutsThisTick = keepTick;
    lio.pendingAdd = keepPending;
    lio.lastDiffMs = keepDiff;
    lio.pausedRun = keepRun;
}
} // namespace

// RandomBotService::MaintainOnlinePool (declared there): the logins this pass may start, from its per-interval cap.
uint32_t LioPoolLoginBudget(uint32_t perInterval)
{
    LioState& lio = Lio();
    uint32_t const inFlightCap = PoolLoginsInFlight();
    uint32_t const ceilingMs = PoolLoginTickCeilingMs();
    if (!inFlightCap && !ceilingMs)
        return perInterval;
    ++lio.passes;
    lio.inFlightMax = std::max(lio.inFlightMax, lio.pendingAdd);
    if (ceilingMs && lio.lastDiffMs > ceilingMs)
    {
        // Back-pressure, not a fault: the pool holds its size while ticks stay long. pausedRunNow/Max on the line.
        ++lio.paused;
        ++lio.pausedRun;
        lio.pausedRunMax = std::max(lio.pausedRunMax, lio.pausedRun);
        return 0;
    }
    lio.pausedRun = 0;
    if (inFlightCap)
    {
        uint32_t const room = inFlightCap > lio.pendingAdd ? inFlightCap - lio.pendingAdd : 0;
        if (room < perInterval)
        {
            ++lio.capped;
            return room;
        }
    }
    return perInterval;
}

bool BotManager::RemoveBot(::ObjectGuid guid, bool save)
{
    T4_GUARD_SERIAL("call BotManager::RemoveBot");
    {
        // A pending serial-turn ask dies with the bot (T4::RequestSerialTurn; the ask lock is a leaf).
        std::lock_guard<std::mutex> askGuard(s_t4SerialAskLock);
        s_t4SerialAsks.erase(guid.GetCounter());
    }
    uint32_t key = 0;
    if (!BotRegistryKey(guid.GetRawValue(), key))
        return false;
    auto it = m_bots.find(key);
    if (it == m_bots.end())
        return false;

    BotRecord& rec = it->second.record;
    // Reentrant removal from inside an AI update (UpdateBots sets
    // m_inBotUpdate): stopping the session now would run the logout hooks
    // synchronously, delete the updating PlayerbotAI out from under its own
    // UpdateAI stack, and erase this entry. Mark Removing, queue the stop for
    // the post-update drain, and return while every object is still alive.
    if (m_inBotUpdate)
    {
        // T4.2: a turn on a pool thread may land here. The phase lock (T4_GUARD_SERIAL above) covers the record,
        // the dirty flag and the lease; the queue's own lock is taken last and alone (runTurn reads its size).
        rec.lifecycle = BotLifecycle::Removing;
        sRandomBotFacade.MarkNativePlayersDirty();
        BotActivityLeaseManager::Instance().Release(key, BotActivity::Grinding);
        std::lock_guard<std::mutex> removalGuard(s_t4RemovalLock);
        bool queued = false;
        for (auto const& pending : m_pendingBotRemovals)
            if (pending.characterGuid.GetCounter() == key)
            {
                queued = true;
                break;
            }
        if (!queued)
        {
            PendingBotRemoval pending;
            pending.characterGuid = guid;
            pending.save = save;
            m_pendingBotRemovals.push_back(pending);
        }
        TB_LOG_DETAIL("TortoiseBots: RemoveBot %s deferred until AI update completes (Removing)",
            guid.GetString().c_str());
        return true;
    }

    // L-io (AiPlayerbot.LogoutsPerTick): past this tick's budget the removal waits for the drain, like the reentrant
    // case above (Removing now: no AI turn, the lease released, the pool sees it leaving).
    if (LioDeferLogout())
    {
        rec.lifecycle = BotLifecycle::Removing;
        sRandomBotFacade.MarkNativePlayersDirty();
        BotActivityLeaseManager::Instance().Release(key, BotActivity::Grinding);
        std::lock_guard<std::mutex> removalGuard(s_t4RemovalLock);
        bool queued = false;
        for (auto const& pending : m_pendingBotRemovals)
            if (pending.characterGuid.GetCounter() == key)
            {
                queued = true;
                break;
            }
        if (!queued)
        {
            PendingBotRemoval pending;
            pending.characterGuid = guid;
            pending.save = save;
            m_pendingBotRemovals.push_back(pending);
            Lio().queueMax = std::max(Lio().queueMax, uint32_t(m_pendingBotRemovals.size()));
        }
        TB_LOG_DETAIL("TortoiseBots: RemoveBot %s queued (AiPlayerbot.LogoutsPerTick)", guid.GetString().c_str());
        return true;
    }

    rec.lifecycle = BotLifecycle::Removing;
    sRandomBotFacade.MarkNativePlayersDirty();
    // Grinding is indefinite with no timeout: clear it on logout so no ghost
    // lease lingers. Other activities are service-owned (LFT/BG/Trading via
    // Reconcile/Prune, PlayerMaster via Clear/ReleaseToClient).
    BotActivityLeaseManager::Instance().Release(key, BotActivity::Grinding);

    // Request core to stop the headless session while record remains so
    // PlayerScript logout hooks can shut down AI.
    BotSessionAdapter::StopHeadlessSession(guid, save);

    // If core already reports NotFound, erase immediately.
    if (BotSessionAdapter::GetHeadlessSessionState(guid) == HeadlessSessionState::NotFound)
    {
        // Check human reclaim: if player now has Network transport, core owns transfer.
        if (::Player* p = sObjectAccessor.FindPlayer(guid))
        {
            ::WorldSession* s = p->GetSession();
            if (s && s->HasNetworkTransport())
                TB_LOG_DETAIL("TortoiseBots: RemoveBot %s reclaimed by network — releasing", guid.GetString().c_str());
        }
        T4_GUARD("m_bots erase (BotManager::RemoveBot)");
        m_bots.erase(it);
        sRandomBotFacade.MarkNativePlayersDirty();
        TB_LOG_DETAIL("TortoiseBots: RemoveBot %s immediate NotFound — erased", guid.GetString().c_str());
        return true;
    }

    TB_LOG_DETAIL("TortoiseBots: RemoveBot %s (Removing; erasure deferred until NotFound)", guid.GetString().c_str());
    return true;
}

// Every lookup by an ObjectGuid goes through the registry key (BotGuidKey.h):
// a guid that is not a player's (a creature, a charmed summon's pet guid) is
// never a bot, though its counter may equal a bot character's.
BotRecord* BotManager::FindBot(::ObjectGuid guid)
{
    uint32_t key = 0;
    if (!BotRegistryKey(guid.GetRawValue(), key))
        return nullptr;
    auto it = m_bots.find(key);
    if (it == m_bots.end())
        return nullptr;
    return &it->second.record;
}

bool BotManager::IsBot(::ObjectGuid guid) const
{
    uint32_t key = 0;
    return BotRegistryKey(guid.GetRawValue(), key) && m_bots.find(key) != m_bots.end();
}

bool BotManager::IsRandomBot(::ObjectGuid guid) const
{
    uint32_t key = 0;
    if (!BotRegistryKey(guid.GetRawValue(), key))
        return false;
    auto it = m_bots.find(key);
    return it != m_bots.end() && it->second.record.random;
}

uint32_t BotManager::PoolTurnLateMs(::ObjectGuid guid, uint32_t nowMs) const
{
    uint32_t key = 0;
    if (!BotRegistryKey(guid.GetRawValue(), key))
        return 0;
    auto it = m_bots.find(key);
    if (it == m_bots.end() || it->second.turnDueMs == 0 || !TurnIsDue(nowMs, it->second.turnDueMs))
        return 0;
    return nowMs - it->second.turnDueMs;
}

std::vector<::Player*> BotManager::GetBotsForMaster(::ObjectGuid masterGuid) const
{
    T4_SERIAL(); // reads every record's master, which BindBotMaster/ClearBotMaster write under the same lock
    std::vector<::Player*> result;
    for (auto const& entry : m_bots)
    {
        if (entry.second.record.masterGuid != masterGuid)
            continue;

        ::Player* player = sObjectAccessor.FindPlayer(entry.second.record.characterGuid);
        if (IsLiveHeadlessBot(entry.second, player))
            result.push_back(player);
    }
    return result;
}

std::vector<::Player*> BotManager::GetAllBots() const
{
    std::vector<::Player*> result;
    result.reserve(m_bots.size());
    for (auto const& entry : m_bots)
    {
        ::Player* player = sObjectAccessor.FindPlayer(entry.second.record.characterGuid);
        if (IsLiveHeadlessBot(entry.second, player))
            result.push_back(player);
    }
    return result;
}

std::vector<::Player*> BotManager::GetFarParkedBots() const
{
    std::vector<::Player*> result;
    result.reserve(m_farParked.size());
    for (auto const& parked : m_farParked)
    {
        auto const it = m_bots.find(parked.first);
        ::Player* const bot = it != m_bots.end() && it->second.record.lifecycle == BotLifecycle::InWorld ?
            sObjectAccessor.FindPlayerNotInWorld(it->second.record.characterGuid) : nullptr;
        if (bot && !bot->IsInWorld())
            result.push_back(bot);
    }
    return result;
}

bool BotManager::IsLiveHeadlessBot(BotEntry const& entry, ::Player* player) const
{
    if (!player || entry.record.lifecycle != BotLifecycle::InWorld || !player->IsInWorld())
        return false;

    ::WorldSession* session = player->GetSession();
    if (!session || !session->IsHeadless() || session->HasNetworkTransport())
        return false;
    if (!entry.aiAdapter || !entry.aiAdapter->IsUsable())
        return false;

    // Core owns Headless session; module bookkeeping is via BotRecord + AI.
    HeadlessSessionState state = BotSessionAdapter::GetHeadlessSessionState(entry.record.characterGuid);
    return state == HeadlessSessionState::Active || state == HeadlessSessionState::Loading;
}

bool BotManager::IsControllableBot(::Player* player) const
{
    if (!player)
        return false;

    auto it = m_bots.find(player->GetObjectGuid().GetCounter());
    if (it == m_bots.end() || !IsLiveHeadlessBot(it->second, player))
        return false;

    return BotSessionAdapter::GetHeadlessSessionState(it->second.record.characterGuid) ==
        HeadlessSessionState::Active;
}

bool BotManager::BindBotMaster(::ObjectGuid botGuid, ::ObjectGuid masterGuid)
{
    T4_GUARD_SERIAL("call BotManager::BindBotMaster");
    if (masterGuid.IsEmpty() || botGuid == masterGuid)
        return false;

    auto it = FindByGuid(m_bots, botGuid);
    if (it == m_bots.end())
        return false;

    ::Player* master = sObjectAccessor.FindPlayer(masterGuid);
    auto masterEntry = FindByGuid(m_bots, masterGuid);
    bool moduleHeadlessMaster = master && masterEntry != m_bots.end() &&
        IsLiveHeadlessBot(masterEntry->second, master);
    if (!master || !master->IsInWorld() || !master->GetSession() ||
        (master->GetSession()->IsHeadless() && !moduleHeadlessMaster))
    {
        sLog.outError("TortoiseBots: cannot bind bot %s to missing or unsupported master %s",
            botGuid.GetString().c_str(), masterGuid.GetString().c_str());
        return false;
    }

    // LivingFarLod: a master wants it, so it comes back first (still on its way out: only the mark goes).
    if (m_farParked.count(it->first))
    {
        uint32_t const parkedLow = it->first;
        if (sObjectAccessor.FindPlayer(botGuid))
            DropFarPark(parkedLow);
        else
            WakeFarParkedAtPaper(parkedLow, "claim", WorldTimer::getMSTime());
    }
    ::Player* bot = sObjectAccessor.FindPlayer(botGuid);
    PlayerbotAI* ai = nullptr;
    if (bot)
    {
        if (!IsLiveHeadlessBot(it->second, bot))
        {
            sLog.outError("TortoiseBots: cannot bind bot %s because its live session is not module-owned Headless",
                botGuid.GetString().c_str());
            return false;
        }

        ai = PlayerbotAIStorage::Instance().GetAI(bot);
        if (!ai)
        {
            sLog.outError("TortoiseBots: cannot bind bot %s because mature PlayerbotAI is unavailable",
                botGuid.GetString().c_str());
            return false;
        }
        if (!it->second.aiAdapter || !it->second.aiAdapter->IsInitialized())
        {
            sLog.outError("TortoiseBots: cannot bind bot %s because its module AI adapter is unavailable",
                botGuid.GetString().c_str());
            return false;
        }
    }

    it->second.record.masterGuid = masterGuid;
    if (ai)
        it->second.aiAdapter->RebindMaster(master);
    AltBotService::Instance().OnMasterBound(bot, master);
    // Human claim wins (issue #89): evict any background lease with active
    // cleanup, then lock to PlayerMaster. Non-binding whispers never reach
    // here; only master-binding paths (.bot add, invite, follow) do.
    BotActivityLeaseManager::Instance().ClaimForMaster(botGuid.GetCounter());

    return true;
}

bool BotManager::ClearBotMaster(::ObjectGuid botGuid)
{
    T4_GUARD_SERIAL("call BotManager::ClearBotMaster");
    auto it = FindByGuid(m_bots, botGuid);
    if (it == m_bots.end())
        return false;

    ::Player* bot = sObjectAccessor.FindPlayer(botGuid);
    PlayerbotAI* ai = nullptr;
    if (bot)
    {
        if (!IsLiveHeadlessBot(it->second, bot))
        {
            sLog.outError("TortoiseBots: cannot clear master for bot %s because its live session is not module-owned Headless",
                botGuid.GetString().c_str());
            return false;
        }

        ai = PlayerbotAIStorage::Instance().GetAI(bot);
        if (!ai)
        {
            sLog.outError("TortoiseBots: cannot clear master for bot %s because mature PlayerbotAI is unavailable",
                botGuid.GetString().c_str());
            return false;
        }
        if (!it->second.aiAdapter || !it->second.aiAdapter->IsInitialized())
        {
            sLog.outError("TortoiseBots: cannot clear master for bot %s because its module AI adapter is unavailable",
                botGuid.GetString().c_str());
            return false;
        }
    }

    it->second.record.masterGuid = ObjectGuid();
    if (ai)
        it->second.aiAdapter->DetachMaster();
    BotActivityLeaseManager::Instance().ReleaseMaster(botGuid.GetCounter());

    return true;
}

bool BotManager::SetBotFollow(::ObjectGuid botGuid, ::ObjectGuid masterGuid)
{
    if (!BindBotMaster(botGuid, masterGuid))
        return false;

    auto it = FindByGuid(m_bots, botGuid);
    if (it == m_bots.end())
        return false;

    ::Player* bot = sObjectAccessor.FindPlayer(botGuid);
    PlayerbotAI* ai = bot ? PlayerbotAIStorage::Instance().GetAI(bot) : nullptr;
    if (!bot || !IsLiveHeadlessBot(it->second, bot) || !ai)
    {
        sLog.outError("TortoiseBots: SetBotFollow bot %s rejected because Headless bot or mature AI is unavailable",
            botGuid.GetString().c_str());
        return false;
    }

    ::Player* master = sObjectAccessor.FindPlayer(masterGuid);
    ai::Event followEvent("follow", "", master);
    if (!ai->DoSpecificAction("follow chat shortcut", followEvent, true))
    {
        sLog.outError("TortoiseBots: mature follow action failed for bot %s",
            botGuid.GetString().c_str());
        return false;
    }

    TB_LOG_DETAIL("TortoiseBots: SetBotFollow bot %s -> master %s",
        botGuid.GetString().c_str(), masterGuid.GetString().c_str());
    return true;
}

void BotManager::SetAutoTestEnabled(bool enable, uint32_t accountId, ::ObjectGuid guid)
{
    m_autoTestEnabled = enable;
    m_autoTestAccount = accountId;
    m_autoTestGuid = guid;
    m_autoTestTicks = 0;
    m_autoState = AutoState::Idle;
    m_autoTestPassed = false;
    TB_LOG_BASIC("TortoiseBots: AutoTest %s acct %u guid %s",
        enable ? "enabled" : "disabled", accountId, guid.GetString().c_str());
}

void BotManager::SetPacketBridgeTestEnabled(bool enable, uint32_t accountId,
    ::ObjectGuid masterGuid, ::ObjectGuid botGuid)
{
    m_packetTestEnabled = enable;
    m_packetTestAccount = accountId;
    m_packetTestMasterGuid = masterGuid;
    m_packetTestBotGuid = botGuid;
    m_packetTestTicks = 0;
    m_packetTestStage = 0;
    TB_LOG_BASIC("TortoiseBots: PacketBridgeTest %s acct %u master %s bot %s",
        enable ? "enabled" : "disabled", accountId,
        masterGuid.GetString().c_str(), botGuid.GetString().c_str());
}

namespace
{
// Live master lookup: a network transport means a real player, headless
// sessions have none. Masterless bots skip the lookup entirely.
bool HasLiveRealPlayerMaster(::ObjectGuid masterGuid)
{
    if (masterGuid.IsEmpty())
        return false;

    ::Player* master = sObjectAccessor.FindPlayer(masterGuid);
    if (!master || !master->IsInWorld())
        return false;

    ::WorldSession* session = master->GetSession();
    return session && session->HasNetworkTransport();
}

// Classification inputs for one bot: the managed-pool account registry says
// whether the character belongs to the random pool, the master says whether a
// real player is driving it right now (see PlayerBotClassification.h for why
// record.random, masterGuid alone and the PlayerMaster lease are not used).
PlayerBotClassificationInputs ClassifyBot(BotEntry const& entry)
{
    RandomBotAccountRegistry& registry = RandomBotAccountRegistry::Instance();
    PlayerBotClassificationInputs inputs;
    // Without a validated registry the module cannot tell its own accounts from
    // anybody else's: keep the bot in the pool instead of prioritizing it.
    // An unset account (0) says nothing about ownership: keep it in the pool.
    inputs.accountIsPool = entry.record.accountId == 0 ||
        AccountIsPool(registry.IsValidated(), registry.IsRegistered(entry.record.accountId));
    inputs.hasLiveRealPlayerMaster = HasLiveRealPlayerMaster(entry.record.masterGuid);
    return inputs;
}
} // namespace

void BotManager::CheckNewPetSpawn(::Player* bot, ::PlayerbotAI* ai)
{
    if (!bot || !ai || !bot->IsInWorld() || bot->IsBeingTeleported() || bot->GetTransport())
        return;
    ObjectGuid const petGuid = bot->GetPetGuid();
    if (!IsUncheckedPet(petGuid.GetRawValue(), ai->lastSpawnCheckedPetGuid))
        return;
    // Map lookup, not Player::GetPet: that one clears the owner's pet guid
    // when the pet is not on the map yet.
    Pet* pet = bot->GetMap()->GetPet(petGuid);
    if (!pet || !pet->IsInWorld() || !SameMapNoAssert(pet, bot))
        return; // not placed yet: checked on a later turn
    ai->lastSpawnCheckedPetGuid = petGuid.GetRawValue();

    PetSpawnCheckInputs inputs;
    inputs.dx = pet->GetPositionX() - bot->GetPositionX();
    inputs.dy = pet->GetPositionY() - bot->GetPositionY();
    inputs.dz = pet->GetPositionZ() - bot->GetPositionZ();
    inputs.ownerSeesPet = bot->IsWithinLOSInMap(pet);
    if (!ShouldPullNewPetToOwner(inputs))
        return;

    TB_LOG_DETAIL("TortoiseBots: pet of %s appeared %.1f yd off (dz %.1f, los %u); moved to its owner",
        bot->GetName(), std::sqrt(inputs.dx * inputs.dx + inputs.dy * inputs.dy + inputs.dz * inputs.dz),
        inputs.dz, inputs.ownerSeesPet ? 1u : 0u);
    pet->NearTeleportTo(bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(), bot->GetOrientation());
}

bool BotManager::DropFarParkedPacket(uint32_t guidLow)
{
    if (!m_farParked.count(guidLow))
        return false;
    ++s_director.flash.dropped;
    return true;
}

void BotManager::DropFarPark(uint32_t guidLow)
{
    m_farParked.erase(guidLow);
    s_director.claims.Forget(guidLow);
    BotActivityLeaseManager::Instance().Release(guidLow, BotActivity::Parked);
}

// Park one bot if it is free and no viewer is near: a far teleport to its paper spot, whose ack is held until a wake.
bool BotManager::TryFarPark(uint32_t guidLow, std::vector<FarPark::Viewer> const& viewers, uint32_t nowMs)
{
    DirectorState& d = s_director;
    auto const it = m_bots.find(guidLow);
    if (it == m_bots.end() || it->second.record.lifecycle != BotLifecycle::InWorld || m_farParked.count(guidLow) ||
        m_parked.count(guidLow) || d.enRoute.count(guidLow))
        return false;
    ::Player* const bot = sObjectAccessor.FindPlayer(it->second.record.characterGuid);
    PlayerbotAI* const ai = it->second.aiAdapter ? it->second.aiAdapter->GetAI() : nullptr;
    if (!FreeForRestore(bot, ai) || bot->GetTransport() || bot->GetGroupInvite() || bot->InBattleGroundQueue() ||
        (ai->GetMaster() && ai->GetMaster() != bot) || IsPlayerOwnedBot(ClassifyBot(it->second)) ||
        !ai->HasStrategy("travel", BotState::BOT_STATE_NON_COMBAT) ||
        FarPark::NearestViewerYd(viewers, bot->GetMapId(), bot->GetPositionX(), bot->GetPositionY()) <
            FarParkFromYd(guidLow, nowMs))
        return false;
    {
        std::lock_guard<std::mutex> guard(s_lowbieHomeLock);
        if (s_lowbieHomeAsked.count(guidLow))
            return false;
    }
    if (FarAlwaysAwake(guidLow) != FarPark::Always::None)
        return false;
    // An override's owner may keep its bot, and without LivingFarRepark so may its travel target (TargetLetsPark).
    ai::TravelTarget* const target = DirectorTravelTarget(ai);
    if (!target)
        return false;
    Overrides::Service& overrides = Overrides::Service::Instance();
    Overrides::Record record;
    bool const owned = overrides.Find(guidLow, record);
    FarPark::TargetFacts steer;
    steer.conditions = !target->GetConditions().empty();
    steer.forced = target->IsForced();
    if (owned)
        steer.owner = record.owner;
    if (!FarPark::TargetLetsPark(d.farRepark, steer))
        return false;
    uint32_t node = 0;
    if (!FlashPaperNode(bot->GetLevel(), bot->GetTeam() == HORDE, viewers, 0.0f, node))
    {
        ++d.flash.noPaper;
        return false;
    }
    if (!BotActivityLeaseManager::Instance().TryAcquire(guidLow, BotActivity::Parked))
    {
        ++d.flash.refused;
        return false;
    }
    Overrides::Undo undo = Overrides::UndoNow(ai, owned ? &record : nullptr, Overrides::How::Timeout);
    if (d.farRepark)
    {
        undo.target = undo.flags = true; // whatever it was headed for: it comes back somewhere else
        // ... and a search under way: its result finds no target being prepared, and the next request replaces it. A
        // pick already half through that result would go on where it stopped, with the goals around the old place.
        ai::ChooseTravelTargetAction::ForgetPick(guidLow);
    }
    Overrides::Restore(ai, undo);
    if (owned)
        overrides.Release(guidLow, record.owner, Overrides::How::Timeout, nowMs);
    uint32_t const fromMap = bot->GetMapId();
    float const fromX = bot->GetPositionX(), fromY = bot->GetPositionY();
    // Marked first: the packets of the teleport itself have no one to act on them either.
    FarParkedBot& mark = m_farParked[guidLow];
    mark.sinceMs = nowMs ? nowMs : 1;
    mark.node = node;
    mark.name = bot->GetName();
    ai::WorldPosition const& to = d.flashPos[node];
    if (!bot->TeleportTo(to.getMapId(), to.getX(), to.getY(), to.getZ(), bot->GetOrientation(), TELE_TO_FORCE_MAP_CHANGE))
    {
        DropFarPark(guidLow);
        ++d.flash.refused;
        return false;
    }
    ++d.flash.parks;
    TB_LOG_DETAIL("TortoiseBots: flash park bot=%s level=%u from=%u (%.0f %.0f) paper=%s map=%u", bot->GetName(), bot->GetLevel(),
        fromMap, fromX, fromY, d.flashNames[node].c_str(), to.getMapId());
    return true;
}

// How far the nearest viewer must be before this bot may park. LivingNearTripSec: one that did not get to its player only has
// to be out of sight, as far as a landing is. The park and the log both ask here.
float BotManager::FarParkFromYd(uint32_t guidLow, uint32_t nowMs) const
{
    return NearStaySettings(nowMs).tripMs && s_director.failedWalk.count(guidLow) ? LivingDirector().hiddenYd :
        FarPark::kParkFromYd;
}

// Is this bot meant to stay awake wherever it is? The park, the claim wake and the log all ask here.
FarPark::Always BotManager::FarAlwaysAwake(uint32_t guidLow) const
{
    FarPark::AlwaysFacts facts;
    if (!s_director.awakeGuilds.empty())
    {
        auto const it = m_bots.find(guidLow);
        // Not only in the world: the claim wake asks about parked bots.
        ::Player* const bot = it != m_bots.end() ? sObjectAccessor.FindPlayerNotInWorld(it->second.record.characterGuid) : nullptr;
        facts.guild = bot && FarPark::GuildAwake(s_director.farGuildAwake, bot->GetGuildId(), s_director.awakeGuilds);
    }
    facts.order = s_director.orderBots.count(guidLow) != 0;
    return FarPark::AlwaysAwake(facts);
}

// Why TryFarPark left this bot awake: the same facts, read after it said no. For the minute line, nothing acts on it.
FarPark::Awake BotManager::FarAwakeReason(uint32_t guidLow, std::vector<FarPark::Viewer> const& viewers)
{
    auto const it = m_bots.find(guidLow);
    ::Player* const bot = it != m_bots.end() && it->second.record.lifecycle == BotLifecycle::InWorld ?
        sObjectAccessor.FindPlayer(it->second.record.characterGuid) : nullptr;
    PlayerbotAI* const ai = bot && it->second.aiAdapter ? it->second.aiAdapter->GetAI() : nullptr;
    if (!ai || !bot->IsInWorld())
        return FarPark::Awake::Other;
    Map* const map = bot->FindMap();
    FarPark::AwakeFacts facts;
    facts.viewerNear = FarPark::NearestViewerYd(viewers, bot->GetMapId(), bot->GetPositionX(), bot->GetPositionY()) <
        FarParkFromYd(guidLow, WorldTimer::getMSTime());
    facts.always = FarAlwaysAwake(guidLow);
    facts.enRoute = s_director.enRoute.count(guidLow) != 0;
    facts.dead = !bot->IsAlive();
    facts.combat = bot->IsInCombat();
    facts.group = bot->GetGroup() || bot->GetGroupInvite();
    facts.bg = (map && map->Instanceable()) || bot->InBattleGround() || bot->InBattleGroundQueue();
    facts.owned = (ai->GetMaster() && ai->GetMaster() != bot) || IsPlayerOwnedBot(ClassifyBot(it->second)) ||
        HireLifecycle::Instance().IsHired(bot->GetObjectGuid());
    facts.lease = sRandomBotFacade.IsPinnedBot(guidLow) ||
        !BotActivityLeaseManager::Instance().IsAvailableForBackground(guidLow) || RunReleaseHold::HeldByRun(bot) ||
        BotCommands::KeepsRunGroup(bot);
    Overrides::Record record;
    bool const owned = Overrides::Service::Instance().Find(guidLow, record);
    facts.hold = owned && FarPark::OwnerHolds(s_director.farRepark, record.owner);
    facts.busy = bot->IsTaxiFlying() || bot->GetTransport() || bot->IsBeingTeleported() || !map ||
        DowntimeService::IsDowntimeActive(ai) || !ai->HasStrategy("travel", BotState::BOT_STATE_NON_COMBAT);
    if (!facts.busy)
    {
        std::lock_guard<std::mutex> guard(s_lowbieHomeLock);
        facts.busy = s_lowbieHomeAsked.count(guidLow) != 0;
    }
    ai::TravelTarget* const target = DirectorTravelTarget(ai);
    facts.preparing = s_director.farRepark && target && target->GetStatus() == ai::TravelStatus::TRAVEL_STATUS_PREPARE;
    facts.forced = !owned && target && target->IsForced();
    facts.targetActive = target && target->IsActive();
    return FarPark::AwakeReason(facts, target ? target->GetConditions() : std::vector<std::string>());
}

// The bots a wake brought back that are awake now, and what still holds them. Forgets the ones that left.
FarPark::Woken BotManager::CountFarWoken()
{
    DirectorState& d = s_director;
    FarPark::Woken woken;
    for (auto it = d.flashWoken.begin(); it != d.flashWoken.end();)
    {
        uint32_t const guidLow = it->first;
        auto const bot = m_bots.find(guidLow);
        if (bot == m_bots.end() || bot->second.record.lifecycle != BotLifecycle::InWorld || m_farParked.count(guidLow))
        {
            it = d.flashWoken.erase(it);
            continue;
        }
        ++it;
        ++woken.now;
        Overrides::Record record;
        if (Overrides::Service::Instance().Find(guidLow, record))
        {
            woken.director += record.owner == Overrides::Owner::Director;
            woken.go += record.owner == Overrides::Owner::Go;
        }
        woken.enRoute += d.enRoute.count(guidLow) != 0;
    }
    return woken;
}

// Back into the world at a node: the held teleport is sent there and acknowledged now.
bool BotManager::LandFarParked(uint32_t guidLow, uint32_t node, char const* how, uint32_t playerGuid, uint32_t nowMs,
    float const* placeZ, std::string const& sight, std::string const& pick)
{
    DirectorState& d = s_director;
    auto const it = m_bots.find(guidLow);
    auto const mark = m_farParked.find(guidLow);
    if (it == m_bots.end() || mark == m_farParked.end() || node >= d.flashPos.size())
        return false;
    ::Player* const bot = sObjectAccessor.FindPlayerNotInWorld(it->second.record.characterGuid);
    PlayerbotAI* const ai = it->second.aiAdapter ? it->second.aiAdapter->GetAI() : nullptr;
    if (!bot || !ai || bot->IsInWorld() || !bot->IsBeingTeleportedFar())
        return false;
    ai::WorldPosition const& at = d.flashPos[node];
    std::vector<FarPark::Viewer> const viewers = FlashViewers();
    float const landYd = FarPark::NearestViewerYd(viewers, at.getMapId(), at.getX(), at.getY());
    std::optional<FarPark::Viewer> const wokenFor = FarPark::NearestViewer(viewers, at.getMapId(), at.getX(), at.getY());
    uint32_t const heldSec = WorldTimer::getMSTimeDiff(mark->second.sinceMs, nowMs) / 1000;
    WorldLocation& to = bot->GetTeleportDest();
    to.mapId = at.getMapId();
    to.x = at.getX();
    to.y = at.getY();
    to.z = at.getZ();
    m_farParked.erase(mark);
    s_director.claims.Forget(guidLow);
    uint64_t const startUs = TortoiseBots::HostPerf::NowUs();
    ai->HandleTeleportAck();
    if (!bot->IsBeingTeleported())
        T5::NoteTeleportAckDone(guidLow);
    ++it->second.teleportAcks;
    uint64_t const us = TortoiseBots::HostPerf::NowUs() - startUs;
    BotActivityLeaseManager::Instance().Release(guidLow, BotActivity::Parked);
    d.flash.Woke(us);
    d.landedMs[node] = nowMs;
    int const anchor = TestAnchor::OfWake(how, playerGuid);
    d.flashWoken[guidLow] = {nowMs, wokenFor, anchor};
    if (anchor >= 0)
        ++d.anchorTally[anchor].wakes;
    it->second.turnSituation = TurnSituation::Normal;
    it->second.turnDueMs = nowMs;
    std::string const dz = placeZ ? std::to_string(std::lround(at.getZ() - *placeZ)) : "-";
    TB_LOG_BASIC("TortoiseBots: flash wake bot=%s level=%u player=%u how=%s landYd=%.0f map=%u node=%s heldSec=%u dz=%s us=%llu%s%s%s",
        bot->GetName(), bot->GetLevel(), playerGuid, how, landYd, at.getMapId(), d.flashNames[node].c_str(), heldSec, dz.c_str(),
        static_cast<unsigned long long>(us), sight.empty() ? FarPark::SightText(nullptr, nullptr, d.flashNodes, 0).c_str() :
            sight.c_str(), pick.c_str(), bot->IsInWorld() ? "" : " FAILED: not in the world, its own turn goes on with it");
    return bot->IsInWorld();
}

// For a player near a flight master: into the world on a taxi route, LivingAirStartYd before its end and out of sight, and
// the flight starts in the same call, or the bot falls. False: nothing was touched, it lands on the ground as usual. True:
// it is in the world, also when no flight began (it then goes back to its paper spot, "FAILED" in the log).
bool BotManager::WakeFarParkedByAir(uint32_t guidLow, Director::NearPlayer const& p, std::vector<uint32_t> const& goals,
    std::vector<FarPark::Viewer> const& viewers, uint32_t nowMs)
{
    DirectorState& d = s_director;
    AirArrive::Conf const& conf = NearStaySettings(nowMs).air;
    auto const it = m_bots.find(guidLow);
    auto const mark = m_farParked.find(guidLow);
    if (it == m_bots.end() || mark == m_farParked.end() || goals.empty())
        return false;
    ::Player* const bot = sObjectAccessor.FindPlayerNotInWorld(it->second.record.characterGuid);
    PlayerbotAI* const ai = it->second.aiAdapter ? it->second.aiAdapter->GetAI() : nullptr;
    if (!bot || !ai || bot->IsInWorld() || !bot->IsBeingTeleportedFar())
        return false;
    bool const horde = bot->GetTeam() == HORDE;
    AirArrive::Hub* const hub = AirArrive::HubNear(d.airHubs, conf, horde, p.map, p.x, p.y);
    if (!hub)
    {
        d.air.Refused(AirArrive::Refusal::NoHub);
        return false;
    }
    ++d.air.due;
    if (static_cast<int>(urand(0, 99)) >= conf.pct)
        return false;
    ++d.air.tried;
    if (!FlashSpotZoneOk(hub->zone, hub->at.x, hub->at.y, bot->GetLevel(), horde, p))
    {
        d.air.Refused(AirArrive::Refusal::Zone);
        return false;
    }
    if (!bot->IsAlive() || bot->GetSession()->isLogingOut() || bot->HasFlag(UNIT_FIELD_FLAGS, UNIT_FLAG_DISABLE_MOVE))
    {
        d.air.Refused(AirArrive::Refusal::Unfit);
        return false;
    }
    AirArrive::Choice const choice = AirArrive::PickRoute(*hub, conf, horde, viewers, LivingDirector().hiddenYd, nowMs,
        urand(0, 1000000));
    if (!choice.route)
    {
        d.air.Refused(choice.why);
        return false;
    }
    uint32 const mount = sObjectMgr.GetTaxiMountDisplayId(choice.route->from, bot->GetTeam());
    if (!mount)
    {
        d.air.Refused(AirArrive::Refusal::Unfit);
        return false;
    }

    AirArrive::Point const& at = choice.start.at;
    float const landYd = FarPark::NearestViewerYd(viewers, at.map, at.x, at.y);
    std::optional<FarPark::Viewer> const wokenFor = FarPark::NearestViewer(viewers, at.map, at.x, at.y);
    uint32_t const heldSec = WorldTimer::getMSTimeDiff(mark->second.sinceMs, nowMs) / 1000;
    WorldLocation& to = bot->GetTeleportDest();
    WorldLocation const paper = to;
    to.mapId = at.map;
    to.x = at.x;
    to.y = at.y;
    to.z = at.z;
    m_farParked.erase(mark);
    d.claims.Forget(guidLow);
    uint64_t const startUs = TortoiseBots::HostPerf::NowUs();
    ai->HandleTeleportAck();
    if (!bot->IsBeingTeleported())
        T5::NoteTeleportAckDone(guidLow);
    ++it->second.teleportAcks;
    // From here to SendDoFlight nothing may leave: the bot hangs in the air until its flight begins.
    bool const there = bot->IsInWorld() && bot->GetMapId() == at.map &&
        AirArrive::Dist3D({at.map, bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ()}, at) <= 5.0f;
    if (there)
    {
        // What Player::ActivateTaxiPathTo clears before a flight.
        bot->RemoveSpellsCausingAura(SPELL_AURA_MOUNTED);
        if (bot->IsInDisallowedMountForm())
            bot->RemoveSpellsCausingAura(SPELL_AURA_MOD_SHAPESHIFT);
        bot->InterruptSpell(CURRENT_GENERIC_SPELL, false);
        bot->InterruptSpell(CURRENT_AUTOREPEAT_SPELL, false);
        bot->InterruptSpell(CURRENT_CHANNELED_SPELL, true);
        bot->CombatStop();
        bot->TradeCancel(true);
        if (ObjectGuid const loot = bot->GetLootGuid())
            bot->GetSession()->DoLootRelease(loot);
        // One leg only: from the route's first flight master to this one, started on the way.
        bot->GetTaxi().ClearTaxiDestinations();
        bot->GetTaxi().AddTaxiDestination(choice.route->from);
        bot->GetTaxi().AddTaxiDestination(hub->node);
        bot->GetSession()->SendDoFlight(mount, choice.route->path, choice.start.segment);
    }
    bool const flying = there && bot->IsTaxiFlying();
    char const* failed = flying && !bot->IsMounted() ? " NO MOUNT: it flies without a gryphon" : "";
    if (!bot->IsInWorld())
    {
        bot->GetTeleportDest() = paper; // its own turn goes on with the teleport: to the ground, not up here
        failed = " FAILED: not in the world, its own turn goes on to its paper spot";
    }
    else if (!flying)
    {
        if (there)
        {
            bot->GetTaxi().ClearTaxiDestinations();
            bot->CleanupFlagsOnTaxiPathFinished();
            bot->GetMotionMaster()->MovementExpired();
        }
        failed = bot->TeleportTo(paper.mapId, paper.x, paper.y, paper.z, bot->GetOrientation()) ?
            " FAILED: no flight began, sent to its paper spot" : " FAILED: no flight began and no teleport to its paper spot";
    }
    uint64_t const us = TortoiseBots::HostPerf::NowUs() - startUs;
    BotActivityLeaseManager::Instance().Release(guidLow, BotActivity::Parked);
    d.flash.Woke(us);
    int const anchor = TestAnchor::OfWake("air", p.guid);
    d.flashWoken[guidLow] = {nowMs, wokenFor, anchor};
    if (anchor >= 0)
    {
        ++d.anchorTally[anchor].wakes;
        d.anchorTally[anchor].viaAir += flying ? 1 : 0;
    }
    it->second.turnSituation = TurnSituation::Normal;
    it->second.turnDueMs = nowMs;
    TB_LOG_BASIC("TortoiseBots: flash wake bot=%s level=%u player=%u how=air landYd=%.0f map=%u node=%s path=%u hub=%u from=%u "
        "heightYd=%.0f leftYd=%.0f planSec=%u heldSec=%u us=%llu kind=- gapMs=- via=air%s", bot->GetName(), bot->GetLevel(), p.guid, landYd, at.map,
        hub->name.c_str(), choice.route->path, hub->node, choice.route->from, at.z - hub->at.z, choice.start.leftYd,
        choice.flightMs / 1000, heldSec, static_cast<unsigned long long>(us), failed);
    if (!flying)
    {
        ++d.air.failed;
        return true;
    }
    hub->planned = true;
    hub->landMs = nowMs + choice.flightMs;
    choice.route->used = ++d.airUsed;
    ++d.air.started;
    AirArrive::Flight flight;
    flight.hub = hub->name;
    flight.at = hub->at;
    flight.path = choice.route->path;
    flight.startMs = nowMs;
    flight.plannedMs = choice.flightMs;
    d.airFlights[guidLow] = flight;

    // From the flight master it walks to the node near the player that is nearest to it.
    auto const hubYd = [&](uint32_t node)
    {
        ai::WorldPosition const& pos = d.flashPos[node];
        return AirArrive::Dist3D({pos.getMapId(), pos.getX(), pos.getY(), pos.getZ()}, hub->at);
    };
    uint32_t const goal = *std::min_element(goals.begin(), goals.end(),
        [&](uint32_t a, uint32_t b) { return hubYd(a) < hubYd(b); });
    ai::WorldPosition const point = d.flashPos[goal];
    DirectorEnRoute trip{p.zone, nowMs ? nowMs : 1, point};
    trip.toPlayer = true;
    trip.player = p.guid;
    trip.landNode = hub->name;
    trip.air = true; // landIndex stays -1: no spot's record
    if (!DirectorSteer(bot, ai, guidLow, point, trip))
    {
        TB_LOG_BASIC("TortoiseBots: air noSteer bot=%s hub=%s path=%u: it flies on and lands with no walk to the player",
            bot->GetName(), hub->name.c_str(), choice.route->path);
        return true;
    }
    ++d.steerNear;
    TB_LOG_DETAIL("TortoiseBots: director steer-near bot=%s player=%u fromYd=%.0f toNode=%s map=%u nodeYd=%.0f (%.0f %.0f) "
        "woken routeYd=%.0f spot=-", bot->GetName(), p.guid, Director::Dist2D(bot->GetPositionX(), bot->GetPositionY(), p.x, p.y),
        d.flashNames[goal].c_str(), point.getMapId(), Director::Dist2D(point.getX(), point.getY(), p.x, p.y),
        point.getX(), point.getY(), choice.start.leftYd);
    return true;
}

// The flights WakeFarParkedByAir started: one log line when the bot is down, or gone before that.
void BotManager::AirFlightsTick(uint32_t nowMs)
{
    DirectorState& d = s_director;
    for (auto it = d.airFlights.begin(); it != d.airFlights.end();)
    {
        AirArrive::Flight& flight = it->second;
        uint32_t const flownMs = WorldTimer::getMSTimeDiff(flight.startMs, nowMs);
        auto const known = m_bots.find(it->first);
        ::Player* const bot = known != m_bots.end() ? sObjectAccessor.FindPlayer(known->second.record.characterGuid) : nullptr;
        if (!bot || !bot->IsInWorld())
        {
            TB_LOG_BASIC("TortoiseBots: air gone bot=%u hub=%s path=%u sec=%u planSec=%u", it->first, flight.hub.c_str(),
                flight.path, flownMs / 1000, flight.plannedMs / 1000);
            ++d.air.lost;
            it = d.airFlights.erase(it);
            continue;
        }
        bool const flying = bot->IsTaxiFlying();
        if (!flying && !flight.downMs)
            flight.downMs = nowMs ? nowMs : 1;
        if (flying || bot->IsBeingTeleported())
        {
            if (!flight.overdue && flownMs > flight.plannedMs + AirArrive::kOverdueMs)
            {
                flight.overdue = true;
                TB_LOG_BASIC("TortoiseBots: air overdue bot=%s hub=%s path=%u sec=%u planSec=%u flying=%u at=%.0f,%.0f,%.0f",
                    bot->GetName(), flight.hub.c_str(), flight.path, flownMs / 1000, flight.plannedMs / 1000, flying ? 1u : 0u,
                    bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ());
            }
            ++it;
            continue;
        }
        bool const sameMap = bot->GetMapId() == flight.at.map;
        TB_LOG_BASIC("TortoiseBots: air landed bot=%s hub=%s path=%u sec=%u planSec=%u hubYd=%.1f dz=%s", bot->GetName(),
            flight.hub.c_str(), flight.path, WorldTimer::getMSTimeDiff(flight.startMs, flight.downMs) / 1000,
            flight.plannedMs / 1000, sameMap ? Director::Dist2D(bot->GetPositionX(), bot->GetPositionY(), flight.at.x,
                flight.at.y) : -1.0f, sameMap ? std::to_string(std::lround(bot->GetPositionZ() - flight.at.z)).c_str() : "-");
        ++d.air.landed;
        known->second.turnDueMs = nowMs; // or it stands at the flight master until its sleeping turn is due
        it = d.airFlights.erase(it);
    }
}

bool BotManager::IsArrivingByAir(uint32_t guidLow) const
{
    if (s_director.airFlights.count(guidLow))
        return true;
    auto const trip = s_director.enRoute.find(guidLow);
    return trip != s_director.enRoute.end() && trip->second.air;
}

// For a player short of bots: land out of sight with a walk in, then steer. False: it stays parked.
bool BotManager::WakeFarParkedNear(uint32_t guidLow, uint32_t playerGuid, uint32_t nowMs)
{
    DirectorState& d = s_director;
    auto const it = m_bots.find(guidLow);
    ::Player* const bot = it != m_bots.end() ? sObjectAccessor.FindPlayerNotInWorld(it->second.record.characterGuid) : nullptr;
    PlayerbotAI* const ai = it != m_bots.end() && it->second.aiAdapter ? it->second.aiAdapter->GetAI() : nullptr;
    if (!bot || !ai)
        return false;
    Director::NearPlayer p;
    Map* map = nullptr;
    if (!NearPlayerNow(playerGuid, p, map))
        return false;
    LivingDirectorConf const& conf = LivingDirector();
    NearStayConf const& nearConf = NearStaySettings(nowMs);
    uint32_t const level = bot->GetLevel();
    bool const horde = bot->GetTeam() == HORDE;
    FarPark::Side const side = FarPark::SideOf(horde);
    std::vector<uint32_t> const goals =
        FarPark::Goals(d.flashNodes, p.map, p.x, p.y, conf.nearRadiusYd, p.z, nearConf.maxHeightYd, side);
    if (goals.empty())
    {
        if (FarPark::Goals(d.flashNodes, p.map, p.x, p.y, conf.nearRadiusYd, p.z, nearConf.maxHeightYd).empty())
            ++d.flash.noGoal;
        else // the player moved on since the plan
        {
            Director::DonorTally& tally = d.donors[{p.guid, p.zone}];
            tally.bySide = true;
            tally.Refuse(horde, Director::RefusedGuards);
        }
        return false;
    }
    std::vector<FarPark::Viewer> const viewers = FlashViewers();
    float const hiddenYd = conf.hiddenYd;
    if (nearConf.air.on && WakeFarParkedByAir(guidLow, p, goals, viewers, nowMs))
        return true;
    std::optional<FarPark::SightCheck> sight; // LivingNearSightYd: nearer spots too, if nobody can see them
    if (map && nearConf.sightYd > 0.0f && nearConf.sightYd < hiddenYd)
        sight.emplace(LandingSight(*map, viewers, hiddenYd, nowMs));
    std::vector<FarPark::Spot> const spots = FarPark::HiddenSpots(d.flashNodes, goals, viewers, p.map, p.x, p.y,
        sight ? nearConf.sightYd : hiddenYd, p.z, nearConf.maxHeightYd, nearConf.spots.on, {}, side);
    // LivingEmptyTown: asks as the planner did. A town with a normal spot goes on as without the switch.
    EmptyTown::Town town;
    FarPark::SpotRecord const* const record = nearConf.spotRecord ? &d.spotRecord : nullptr;
    if (nearConf.empty.on && !EmptyTown::HasNormal(spots, d.flashNodes, hiddenYd))
        town = EmptyTown::Look(d.flashNodes, goals, viewers, p.map, p.x, p.y, p.z, hiddenYd, sight ? nearConf.sightYd : 0.0f,
            nearConf.maxHeightYd, nearConf.empty, nearConf.tripMs, nearConf.spots.on, record, side);
    uint64_t const sightStartUs = TortoiseBots::HostPerf::NowUs();
    auto const placeOk = [&](FarPark::Node const& n) { return FlashSpotZoneOk(n.zone, n.x, n.y, level, horde, p); };
    FarPark::Lander const who = LanderOf(level, horde, nearConf);
    // LivingNearEliteReach: only an elite shuts this town to the bot, and a wake of its side has just found no other way in.
    // This one was planned before that. Not a second search, and not in noSpot.
    bool const eliteShut = !town.empty && FarPark::OnlyEliteShuts(spots, d.flashNodes, placeOk, who, hiddenYd);
    if (eliteShut && d.elitePauses.Paused(playerGuid, horde, p.map, p.x, p.y, nowMs, nearConf.empty.retryMs))
        return ++d.flash.eliteDropped, false;
    auto const pickFrom = [&](std::vector<FarPark::Spot> const& list)
    {
        return ArrivalSpots::Pick(list, d.flashNodes, nearConf.spots,
            {p.x, p.y, placeOk, [map, nowMs](uint32_t node) { return SpotTaken(map, node, nowMs); },
                [](uint32_t n) { return urand(0, n - 1); }, who, record, sight ? &*sight : nullptr}, nearConf.closedLast, d.spots);
    };
    EmptyTown::Via via = EmptyTown::Via::Normal;
    FarPark::Spot const* spot = nullptr;
    // The planner may have meant a gryphon, so the pause and the bot are asked again here.
    bool const paused = d.emptyPauses.Paused(playerGuid, horde, p.map, p.x, p.y, nowMs, nearConf.empty.retryMs);
    bool const tryNearer = EmptyTown::TryNearer(town, d.flashNodes, placeOk, who, paused);
    if (!town.empty)
        spot = pickFrom(spots);
    else if (!town.wide.empty() && (spot = pickFrom(town.wide)) != nullptr) // LivingHiddenYd off: no sight check needed
        via = EmptyTown::Via::Wide;
    else if (tryNearer && (spot = pickFrom(town.nearer)) != nullptr) // none without a sight check
        via = EmptyTown::Via::Nearer;
    uint64_t const sightUs = sight ? TortoiseBots::HostPerf::NowUs() - sightStartUs : 0;
    if (sight)
        d.flash.Sight(sight->Refused(), sightUs);
    d.flash.eliteRefused += FarPark::EliteRefused(!town.empty ? spots : town.nearer.empty() ? town.wide : town.nearer,
        d.flashNodes, placeOk, who);
    int const anchor = TestAnchor::OfWake("near", playerGuid);
    if (!spot)
    {
        ++d.flash.noSpot;
        ++d.flash.nearMiss;
        if (anchor >= 0)
            ++d.anchorTally[anchor].viaNone;
        if (tryNearer || EmptyTown::TryWideExtra(town, d.flashNodes, placeOk, who, paused))
            d.emptyPauses.Fail(playerGuid, horde, p.map, p.x, p.y, nowMs);
        if (eliteShut) // the planner counted on an extra point or a gryphon, and there was none
            d.elitePauses.Fail(playerGuid, horde, p.map, p.x, p.y, nowMs);
        return false;
    }
    std::string pick = " kind=- gapMs=-";
    size_t place = 0;
    uint32_t gapMs = 0;
    bool waits = false;
    if (nearConf.spots.on)
    {
        gapMs = ArrivalSpots::GapMs(nearConf.spots, urand(0, 1000000), CrowdUnderHalf(playerGuid));
        place = ArrivalPlaceFor(p, nearConf.spots, nowMs);
        waits = place < d.spotPlaces.size(); // no room for the place: no wait
        pick = std::string(" kind=") + ArrivalSpots::KindName(static_cast<ArrivalSpots::Kind>(d.flashNodes[spot->node].extra)) +
            " gapMs=" + (waits ? std::to_string(gapMs) : "-");
    }
    pick += std::string(" via=") + EmptyTown::ViaName(via) + " elite=" +
        (FarPark::EliteReaches(d.flashNodes[spot->node], who) ? "1" : "0");
    if (!LandFarParked(guidLow, spot->node, "near", playerGuid, nowMs, &p.z,
        FarPark::SightText(sight ? &*sight : nullptr, spot, d.flashNodes, sightUs), pick))
        return false;
    if (record && record->StateOf(spot->node) == FarPark::SpotRecord::State::Closed)
    {
        ++d.flash.closedTaken;
        d.flash.closedEarly += FarPark::OpenLeft(spots, d.flashNodes, placeOk, who, *record, hiddenYd);
    }
    if (anchor >= 0)
    {
        TestAnchor::Tally& tally = d.anchorTally[anchor];
        ++(via == EmptyTown::Via::Wide ? tally.viaWide : via == EmptyTown::Via::Nearer ? tally.viaNear : tally.viaNormal);
    }
    if (waits)
    {
        d.spotPlaces[place].Wait(nowMs, gapMs);
        ++d.spots.waits;
    }
    ai::WorldPosition const point = d.flashPos[spot->goal];
    DirectorEnRoute trip{p.zone, nowMs ? nowMs : 1, point};
    trip.toPlayer = true;
    trip.player = playerGuid;
    trip.landNode = d.flashNames[spot->node];
    trip.landIndex = static_cast<int>(spot->node);
    if (!DirectorSteer(bot, ai, guidLow, point, trip))
        return false;
    ++d.steerNear;
    TB_LOG_DETAIL("TortoiseBots: director steer-near bot=%s player=%u fromYd=%.0f toNode=%s map=%u nodeYd=%.0f (%.0f %.0f) woken routeYd=%.0f spot=%s",
        bot->GetName(), playerGuid, Director::Dist2D(bot->GetPositionX(), bot->GetPositionY(), p.x, p.y),
        d.flashNames[spot->goal].c_str(), point.getMapId(), Director::Dist2D(point.getX(), point.getY(), p.x, p.y),
        point.getX(), point.getY(), spot->routeYd,
        nearConf.spotRecord ? FarPark::StateName(d.spotRecord.StateOf(spot->node)) : "-");
    return true;
}

bool BotManager::LandFarParkedAround(uint32_t guidLow, uint32_t mapId, float x, float y, float z, float minYd, float maxYd, uint32_t nowMs)
{
    DirectorState& d = s_director;
    auto const it = m_bots.find(guidLow);
    ::Player* const bot = it != m_bots.end() ? sObjectAccessor.FindPlayerNotInWorld(it->second.record.characterGuid) : nullptr;
    if (!bot || !d.built || !MaNGOS::IsValidMapCoord(x, y))
        return false;
    LivingDirectorConf const& conf = LivingDirector();
    NearStayConf const& nearConf = NearStaySettings(nowMs);
    bool const horde = bot->GetTeam() == HORDE;
    FarPark::Side const side = FarPark::SideOf(horde);
    std::vector<uint32_t> const goals = FarPark::Goals(d.flashNodes, mapId, x, y, maxYd, z, nearConf.maxHeightYd, side);
    if (goals.empty())
        return false;
    std::vector<FarPark::Viewer> const viewers = FlashViewers();
    ::Map* const map = sMapMgr.FindMap(mapId, sMapMgr.GetContinentInstanceId(mapId, x, y));
    std::optional<FarPark::SightCheck> sight; // LivingNearSightYd, as for a landing near a player
    if (map && nearConf.sightYd > 0.0f && nearConf.sightYd < conf.hiddenYd)
        sight.emplace(LandingSight(*map, viewers, conf.hiddenYd, nowMs));
    std::vector<FarPark::Spot> const spots = FarPark::SpotsInRing(FarPark::HiddenSpots(d.flashNodes, goals, viewers, mapId, x, y,
        sight ? nearConf.sightYd : conf.hiddenYd, z, nearConf.maxHeightYd, false, {}, side), d.flashNodes, x, y, minYd, maxYd);
    // The event chose its levels itself, so the zone's own do not count; a closed zone or the other side's home still does.
    auto const placeOk = [&d, horde](FarPark::Node const& n)
    {
        auto const found = d.zones.find(n.zone);
        bool const known = found != d.zones.end();
        return FarPark::SpotZoneOk(known, known && found->second.closed,
            known && (horde ? found->second.enemyHomeH : found->second.enemyHomeA), true, false);
    };
    uint64_t const startUs = TortoiseBots::HostPerf::NowUs();
    FarPark::Spot const* const spot = FarPark::PickSpot(spots, d.flashNodes, placeOk, urand(0, 1000000),
        LanderOf(bot->GetLevel(), horde, nearConf), nearConf.spotRecord ? &d.spotRecord : nullptr,
        sight ? &*sight : nullptr);
    uint64_t const us = sight ? TortoiseBots::HostPerf::NowUs() - startUs : 0;
    if (sight)
        d.flash.Sight(sight->Refused(), us);
    if (!spot)
        return false;
    return LandFarParked(guidLow, spot->node, "event", 0, nowMs, &z,
        FarPark::SightText(sight ? &*sight : nullptr, spot, d.flashNodes, us));
}

// For the walk test's quiet world: the parked bot that fits best, woken at its paper spot.
::Player* BotManager::LendFarParked(uint32_t mapId, bool avoidAlliance, bool avoidHorde, std::vector<uint32_t> const& passedOver,
    uint32_t nowMs, uint32_t& tried)
{
    namespace Q = TortoiseBots::WalkTestQuiet;
    tried = 0;
    std::vector<FarPark::Node> const& nodes = s_director.flashNodes;
    uint32_t best = 0, bestRank = Q::kNoRank, looks = 0;
    for (auto const& [guidLow, mark] : m_farParked)
    {
        if (mark.node >= nodes.size() || Q::BestRankOnMap(nodes[mark.node].map == mapId) >= bestRank)
            continue;
        if (Q::SideFits(bestRank) && ++looks > Q::kLendLooks)
            break; // one on the right map is rare by now. For one of the right side it looks at them all
        auto const it = m_bots.find(guidLow);
        ::Player* const bot = it != m_bots.end() && it->second.record.lifecycle == BotLifecycle::InWorld ?
            sObjectAccessor.FindPlayerNotInWorld(it->second.record.characterGuid) : nullptr;
        if (!bot || bot->IsInWorld() || !bot->IsBeingTeleportedFar() || !bot->IsAlive())
            continue; // still on its way out, or its mark is about to go
        uint32_t const rank = Q::LendRank(nodes[mark.node].map == mapId, bot->GetTeam() == HORDE ? avoidHorde : avoidAlliance);
        if (rank >= bestRank)
            continue;
        // Claimed by something else, or meant to stay awake for it: as in the sweep of the marks (FarParkTick).
        if (BotActivityLeaseManager::Instance().GetActivity(guidLow) != BotActivity::Parked || bot->GetGroup() ||
            HireLifecycle::Instance().IsHired(bot->GetObjectGuid()) || IsPlayerOwnedBot(ClassifyBot(it->second)) ||
            FarAlwaysAwake(guidLow) != FarPark::Always::None ||
            std::find(passedOver.begin(), passedOver.end(), guidLow) != passedOver.end())
            continue;
        best = guidLow;
        bestRank = rank;
        if (rank == Q::kBestRank)
            break;
    }
    if (bestRank == Q::kNoRank)
        return nullptr;
    tried = best;
    ObjectGuid const guid = m_bots.find(best)->second.record.characterGuid;
    return WakeFarParkedAtPaper(best, "walktest", nowMs) ? sObjectAccessor.FindPlayer(guid) : nullptr;
}

bool BotManager::FarParkOn(uint32_t nowMs) const
{
    return s_director.built && FarLodOn(nowMs);
}

// Straight back to paper, by the rules of every park. False: it stays where it is.
bool BotManager::ParkLentBot(uint32_t guidLow, uint32_t nowMs)
{
    DirectorState& d = s_director;
    if (!FarParkOn(nowMs) || !TryFarPark(guidLow, FlashViewers(), nowMs))
        return false;
    d.failedWalk.erase(guidLow);
    d.flashWoken.erase(guidLow); // not a bounce: it was woken for a walk, not for a player
    return true;
}

// For a claim, or the switch going off: at its paper spot, or out of sight of a viewer there. False: it stays parked.
bool BotManager::WakeFarParkedAtPaper(uint32_t guidLow, char const* how, uint32_t nowMs)
{
    DirectorState& d = s_director;
    auto const it = m_bots.find(guidLow);
    auto const mark = m_farParked.find(guidLow);
    ::Player* const bot = it != m_bots.end() ? sObjectAccessor.FindPlayerNotInWorld(it->second.record.characterGuid) : nullptr;
    if (!bot || mark == m_farParked.end() || mark->second.node >= d.flashNodes.size())
        return false;
    uint32_t node = mark->second.node;
    FarPark::Node const& n = d.flashNodes[node];
    float const hiddenYd = LivingDirector().hiddenYd;
    std::vector<FarPark::Viewer> const viewers = FlashViewers();
    bool const horde = bot->GetTeam() == HORDE;
    bool const seen = FarPark::NearestViewerYd(viewers, n.map, n.x, n.y) < hiddenYd;
    if (seen || FarPark::Closed(n, FarPark::SideOf(horde)))
    {
        uint32_t const level = bot->GetLevel();
        Director::NearPlayer home; // nobody it is due at: the zone it is parked in is what counts
        home.zone = n.zone;
        std::vector<FarPark::Spot> const spots = FarPark::HiddenSpots(d.flashNodes, {node}, viewers, n.map, n.x, n.y, hiddenYd,
            0, 0, false, {}, FarPark::SideOf(horde));
        if (FarPark::Spot const* const spot = FarPark::PickSpot(spots, d.flashNodes,
            [&](FarPark::Node const& at) { return FlashSpotZoneOk(at.zone, at.x, at.y, level, horde, home); }, urand(0, 1000000)))
            node = spot->node;
        else if (!FlashPaperNode(level, horde, viewers, hiddenYd, node) && seen) // guards alone hold no bot back for good
        {
            ++d.flash.noSpot;
            return false;
        }
    }
    return LandFarParked(guidLow, node, how, 0, nowMs);
}

namespace
{
// Ends the stay: its line, and the kinds of goal it blocked are open again. ai: null for a bot that is offline.
void EndNearStay(uint32_t guidLow, ::Player* bot, PlayerbotAI* ai, NearStay::End why, uint32_t nowMs)
{
    NearStay::Mark mark;
    if (!NearStay::Service::Instance().Take(guidLow, mark))
        return;
    NearStay::EndDetail detail;
    detail.ms = WorldTimer::getMSTimeDiff(mark.startMs, nowMs);
    detail.goals = mark.goals;
    detail.farYd = mark.farYd;
    detail.work = mark.lastWork;
    detail.workMs = NearStay::SinceMs(mark.lastWorkMs, nowMs);
    detail.goal = mark.lastGoal;
    detail.spots = mark.spotsSeen;
    detail.spotFails = static_cast<uint32_t>(mark.failedSpots.size());
    detail.seen = mark.goal;
    detail.seenMs = NearStay::SinceMs(mark.goal.pickMs, nowMs);
    detail.lease = BotActivityName(BotActivityLeaseManager::Instance().GetActivity(guidLow));
    detail.moves = mark.moves;
    detail.skips = mark.skips;
    detail.empties = uint32(mark.emptyPlaces.size());
    detail.node = mark.landNode;
    detail.quiet = mark.quiet;
    detail.outside = mark.outside;
    detail.citySec = mark.citySec;
    TB_LOG_BASIC("TortoiseBots: %s", NearStay::EndLine(mark.name.c_str(), bot ? bot->GetLevel() : 0,
        bot ? bot->GetCachedZoneId() : 0, why, detail).c_str());
    TownVisit::LogEnd(ai, TownVisit::Service::Instance().CloseSpot(guidLow), TownVisit::End::Stay, nowMs);
    // A stay in the other side's home land (Ratchet for the Alliance): how does the bot get out of there?
    if (bot && bot->IsInWorld() && OpenTowns::Store::Instance().Any() &&
        ai::WorldPosition(bot).IsEnemyHomeZoneFor(bot->GetTeam()))
    {
        float const x = bot->GetPositionX(), y = bot->GetPositionY();
        s_director.openLeavers[guidLow] = {mark.name, bot->GetTeam() == HORDE, bot->GetMapId(), x, y, nowMs, x, y, nowMs};
    }
    if (!ai)
        return;
    ai::AiObjectContext* const context = ai->GetAiObjectContext();
    time_t const now = time(0);
    for (std::string const& key : mark.blocks)
        OpenTravelPark(context, key, now);
    // The 2 minutes without a goal that send a bot out of its zone (ZoneMigratePolicy.h) count from here.
    for (char const* key : {"targetless since", "targetless reset at", "targetless leave until"})
        context->GetValue<time_t>("manual time", key)->Set(0);
    context->GetValue<bool>("manual bool", "targetless leave trip")->Set(false);
}

// Every director pass: the bots whose stay ended in the other side's home land, one line when it is known how each left.
void WatchOpenTownLeavers(uint32_t nowMs)
{
    auto& leavers = s_director.openLeavers;
    for (auto it = leavers.begin(); it != leavers.end();)
    {
        OpenTowns::Leaver& leaver = it->second;
        ::Player* const bot = sObjectAccessor.FindPlayer(ObjectGuid(HIGHGUID_PLAYER, it->first));
        OpenTowns::Seen seen;
        seen.parked = BotManager::Instance().IsFarParked(it->first);
        if (bot && bot->IsInWorld())
            seen = {true, seen.parked, bot->IsAlive(), bot->IsTaxiFlying(), bot->GetTransport() != nullptr, bot->GetMapId(),
                bot->GetPositionX(), bot->GetPositionY()};
        NearStay::Mark stay;
        if (seen.found && NearStay::Service::Instance().Find(it->first, stay)) // it stays on; the next end begins anew
        {
            it = leavers.erase(it);
            continue;
        }
        OpenTowns::Way const way = OpenTowns::Look(leaver, seen, nowMs);
        if (way == OpenTowns::Way::Here)
        {
            ++it;
            continue;
        }
        TB_LOG_BASIC("TortoiseBots: open town left bot=%s side=%s how=%s sec=%u yd=%.0f map=%u zone=%u", leaver.name.c_str(),
            leaver.horde ? "H" : "A", OpenTowns::WayName(way), WorldTimer::getMSTimeDiff(leaver.startMs, nowMs) / 1000,
            seen.found && seen.map == leaver.map ? TortoiseBots::Director::Dist2D(seen.x, seen.y, leaver.x, leaver.y) : -1.0f,
            seen.map, seen.found ? bot->GetCachedZoneId() : 0);
        it = leavers.erase(it);
    }
}

// The bot's travel target for the stay's idle clock. Not GetTravelState(): that is IDLE for fishing, mining and grinding.
NearStay::GoalSeen NearStaySeen(::Player* bot, ai::TravelTarget* target)
{
    static char const* const names[] = {"none", "prepare", "ready", "travel", "work", "cooldown", "expired"};
    static_assert(sizeof(names) / sizeof(names[0]) == static_cast<size_t>(ai::TravelStatus::MAX_TRAVEL_STATUS), "a name for every status");
    NearStay::GoalSeen seen;
    if (!target)
        return seen;
    ai::TravelStatus const status = target->GetStatus();
    if (status < ai::TravelStatus::MAX_TRAVEL_STATUS)
        seen.status = names[static_cast<size_t>(status)];
    ai::WorldPosition* const position = target->getPosition();
    ai::TravelDestination* const destination = target->GetDestination();
    if (!target->IsActive() || !position || !destination)
        return seen;
    seen.map = position->getMapId();
    seen.x = position->getX();
    seen.y = position->getY();
    auto const kind = ai::TravelDestinationPurposeName.find(destination->GetPurpose());
    seen.kind = destination->GetPurpose() == ai::TravelDestinationPurpose::None || kind == ai::TravelDestinationPurposeName.end() ?
        destination->GetShortName() : kind->second;
    seen.phase = NearStay::GoalPhase::Other;
    if (seen.map != bot->GetMapId())
        return seen;
    seen.leftYd = target->Distance(bot);
    if (status == ai::TravelStatus::TRAVEL_STATUS_TRAVEL)
        seen.phase = NearStay::GoalPhase::Travel;
    else if (status == ai::TravelStatus::TRAVEL_STATUS_WORK)
        seen.phase = NearStay::GoalPhase::Work;
    return seen;
}
// The same for a bot that holds a spot of the city routine.
NearStay::GoalSeen NearStaySeenSpot(::Player* bot, NearStay::Mark const& mark)
{
    NearStay::GoalSeen seen;
    seen.phase = NearStay::GoalPhase::Other;
    seen.map = mark.spot.map;
    seen.x = mark.standX;
    seen.y = mark.standY;
    seen.kind = "spot";
    seen.status = "travel";
    if (seen.map != bot->GetMapId())
        return seen;
    seen.leftYd = bot->GetDistance3dToCenter(mark.standX, mark.standY, mark.standZ);
    seen.phase = NearStay::GoalPhase::Travel;
    if (mark.atSpot || seen.leftYd <= NearStay::kSpotNearYd)
    {
        seen.phase = NearStay::GoalPhase::There;
        seen.status = "there";
    }
    return seen;
}
} // namespace

// LivingNearStay: a bot has arrived at the player (or test anchor) at x, y. Until the stay ends its goals are near there.
// landNode: the travel node it landed at, "" for a bot that was awake.
void BotManager::MarkNearStay(uint32_t guidLow, uint32_t map, float x, float y, std::string const& landNode, uint32_t nowMs)
{
    NearStayConf const& conf = NearStaySettings(nowMs);
    auto const it = m_bots.find(guidLow);
    ::Player* const bot = it != m_bots.end() ? sObjectAccessor.FindPlayer(it->second.record.characterGuid) : nullptr;
    PlayerbotAI* const ai = bot && it->second.aiAdapter ? it->second.aiAdapter->GetAI() : nullptr;
    if (!conf.on || !ai)
        return;
    NearStay::MarkFacts facts = NearStayFacts(guidLow, bot, ai);
    facts.toPlayer = true;
    if (!NearStay::MayMark(facts))
        return;
    NearStay::Service& stays = NearStay::Service::Instance();
    NearStay::Mark mark;
    if (stays.Find(guidLow, mark))
    {
        // Sent to the same place again: the stay runs on, so it never lasts longer than it was given.
        if (mark.Limits() && mark.Allows(map, x, y))
            return;
        EndNearStay(guidLow, bot, ai, mark.Limits() ? NearStay::End::Moved : mark.asked, nowMs);
        mark = NearStay::Mark();
    }
    mark.name = bot->GetName();
    mark.centre = {map, x, y};
    mark.radiusYd = conf.yd;
    mark.startMs = mark.lastGoalMs = mark.lastWorkMs = nowMs;
    mark.stayMs = NearStay::StayMs(conf.minMin, conf.maxMin, rand_norm_f());
    mark.keepBusy = conf.keepBusy;
    mark.stranded = conf.stranded && conf.keepBusy == 2;
    mark.landNode = landNode;
    mark.moves.Add({nowMs, bot->GetMapId(), bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ()});
    mark.spots = std::make_shared<std::vector<NearStay::Spot> const>(
        NearStay::SpotsNear(NearStaySpots(), mark.centre, mark.radiusYd));
    stays.Set(guidLow, mark);
}

void BotManager::NearStayTick(uint32_t nowMs)
{
    static uint32_t s_nearStayCheckMs = 0; // T4: world thread
    NearStay::Service& stays = NearStay::Service::Instance();
    bool const on = NearStaySettings(nowMs).on;
    if (!stays.Size() || WorldTimer::getMSTimeDiff(s_nearStayCheckMs, nowMs) < NearStay::kCheckMs)
        return;
    s_nearStayCheckMs = nowMs;
    std::vector<FarPark::Viewer> const viewers = FlashViewers();
    for (auto const& [guidLow, mark] : stays.Snapshot())
    {
        NearStay::EndFacts facts;
        facts.on = on;
        facts.parked = m_farParked.count(guidLow) != 0;
        auto const it = m_bots.find(guidLow);
        ::Player* bot = nullptr;
        if (it != m_bots.end())
            bot = facts.parked ? sObjectAccessor.FindPlayerNotInWorld(it->second.record.characterGuid) :
                sObjectAccessor.FindPlayer(it->second.record.characterGuid);
        PlayerbotAI* const ai = bot && it->second.aiAdapter ? it->second.aiAdapter->GetAI() : nullptr;
        facts.inWorld = ai && bot->IsInWorld();
        facts.asked = mark.asked;
        facts.viewerYd = FarPark::NearestViewerYd(viewers, mark.centre.map, mark.centre.x, mark.centre.y);
        facts.timeUp = WorldTimer::getMSTimeDiff(mark.startMs, nowMs) >= mark.stayMs;
        if (facts.inWorld)
        {
            NearStay::MarkFacts const bound = NearStayFacts(guidLow, bot, ai);
            facts.sameMap = bot->GetMapId() == mark.centre.map;
            facts.taken = NearStay::TakenBy(bound);
            stays.Moved(guidLow, {nowMs, bot->GetMapId(), bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ()});
            facts.botYd = NearStay::Yd(mark.centre, bot->GetMapId(), bot->GetPositionX(), bot->GetPositionY());
            if (bound.order && facts.asked == NearStay::End::None)
                facts.asked = NearStay::End::Order;
            if (mark.spot.id && !mark.atSpot && facts.sameMap && bot->IsAlive() && !bot->IsInCombat() && !bot->IsMoving() &&
                bot->GetDistance3dToCenter(mark.standX, mark.standY, mark.standZ) <= NearStay::kSpotNearYd &&
                stays.AtSpot(guidLow, mark.spot.id))
            {
                sServerFacade.SetFacingTo(bot, mark.spot.id == NearStay::kIdleSpotId ? mark.spot.o :
                    bot->GetAngle(mark.spot.x, mark.spot.y));
                uint32_t const idleMs = TownVisit::Service::Instance().Arrive(guidLow, mark.spot.id, nowMs,
                    bot->GetDistance2d(mark.spot.x, mark.spot.y), bot->GetPositionX(), bot->GetPositionY());
                if (idleMs)
                    stays.SpotUntil(guidLow, mark.spot.id, nowMs + idleMs);
            }
            if (mark.outside != NearStay::OutsideAct::None && mark.citySec < 0 && ai->IsInCapitalCity())
                stays.InCity(guidLow, nowMs);
            // Getting nearer to a goal or a city spot, at one, dead, fighting or at the auctioneer is not idle.
            bool const onSpot = NearStay::OnSpot(mark.spot.id, mark.spotUntilMs, nowMs);
            NearStay::GoalSeen const goal = NearStaySeen(bot, DirectorTravelTarget(ai));
            bool const nearer = bot->IsAlive() && stays.LookAtGoal(guidLow, onSpot ? NearStaySeenSpot(bot, mark) : goal, nowMs);
            // So is one held at its city spot, or in a long first pause at a town place (runtime/TownVisitPolicy.h).
            TownVisit::Service const& visits = TownVisit::Service::Instance();
            bool const busy = nearer ||
                (bot->IsAlive() && (visits.Holding(guidLow, nowMs) || visits.LongPauseRuns(guidLow, nowMs)));
            if (busy || !bot->IsAlive() || bot->IsInCombat() || bound.trading)
                stays.SawGoal(guidLow, nowMs);
            else
            {
                facts.noGoalMs = WorldTimer::getMSTimeDiff(mark.lastGoalMs, nowMs);
                facts.noWorkMs = NearStay::SinceMs(mark.lastWorkMs, nowMs);
                NearStay::StepInFacts step;
                step.keepBusy = mark.keepBusy;
                step.idleMs = facts.noGoalMs;
                // An idle stand that is over: the next pick at once, not after 20 s idle.
                if (mark.spot.id == NearStay::kIdleSpotId && mark.atSpot && !onSpot)
                    step.idleMs = std::max<uint32_t>(facts.noGoalMs, NearStay::kStepInMs);
                step.phase = goal.phase;
                step.cooldown = !std::strcmp(goal.status, "cooldown") || !std::strcmp(goal.status, "expired");
                step.moving = bot->IsMoving();
                step.atSpot = onSpot && mark.atSpot;
                stays.Quieted(guidLow, NearStay::StepInQuiet(step));
                if (NearStay::MayStepIn(step))
                {
                    if (mark.stepIn)
                        stays.Quieted(guidLow, NearStay::Quiet::NoTurn);
                    stays.StepIn(guidLow);
                }
            }
        }
        NearStay::End const why = NearStay::EndReason(facts);
        if (why != NearStay::End::None)
            EndNearStay(guidLow, bot, ai, why, nowMs);
    }
}

// What the bot belongs to besides itself.
NearStay::MarkFacts BotManager::NearStayFacts(uint32_t guidLow, ::Player* bot, PlayerbotAI* ai) const
{
    auto const it = m_bots.find(guidLow);
    Map* const map = bot->FindMap();
    NearStay::MarkFacts facts;
    facts.group = bot->GetGroup() != nullptr;
    facts.invite = bot->GetGroupInvite() != nullptr;
    facts.battleground = bot->InBattleGround() || bot->InBattleGroundQueue();
    facts.instance = map && map->Instanceable();
    facts.owned = (ai->GetMaster() && ai->GetMaster() != bot) ||
        (it != m_bots.end() && IsPlayerOwnedBot(ClassifyBot(it->second))) ||
        HireLifecycle::Instance().IsHired(bot->GetObjectGuid());
    facts.run = sRandomBotFacade.IsPinnedBot(guidLow) || RunReleaseHold::HeldByRun(bot) || BotCommands::KeepsRunGroup(bot);
    NearStay::AddLease(facts, BotActivityLeaseManager::Instance().GetActivity(guidLow));
    facts.order = GuildOrders::IsAvailable() && GuildOrders::KeepOrderBotOnline(GuildOrders::Find(guidLow));
    return facts;
}

void BotManager::FarParkTick(std::vector<uint32_t> const& poolGuids, uint32_t nowMs)
{
    DirectorState& d = s_director;
    bool const on = FarLodOn(nowMs);
    bool const repark = FarReparkOn(nowMs) && on;
    AirFlightsTick(nowMs); // before any return: a flight goes on when the switches go off
    bool const guildAwake = FarGuildAwakeOn(nowMs) && on;
    if (!on)
        d.flashPass.Stop();
    if (repark != d.farRepark || guildAwake != d.farGuildAwake)
    {
        d.farRepark = repark;
        d.farGuildAwake = guildAwake;
        d.orderBots.clear();
        d.awakeGuilds.clear();
        d.orderBotsMs = 0; // listed again below, before anything asks
    }
    if ((!on && m_farParked.empty()) || !d.built)
        return;
    // Before any wake: LivingNearEliteLevels or the server's aggro rate changed. Every landing spot again, the extra points too
    // (about 130 ms, once).
    uint32_t const eliteLevels = NearStaySettings(nowMs).eliteLevels;
    float const aggroRate = sWorld.getConfig(CONFIG_FLOAT_RATE_CREATURE_AGGRO);
    if (eliteLevels != d.eliteLevels || aggroRate != d.aggroRate)
    {
        d.eliteLevels = eliteLevels;
        d.aggroRate = aggroRate;
        FillMobLevels(d.flashNodes, d.mobRingYd, eliteLevels);
    }
    // One list for the park scan and the claim wake (orders and players are few, parked bots are not).
    if ((repark || guildAwake) && (!d.orderBotsMs || WorldTimer::getMSTimeDiff(d.orderBotsMs, nowMs) >= FarPark::kOrderSetMs))
    {
        d.orderBotsMs = nowMs ? nowMs : 1;
        d.orderBots.clear();
        d.awakeGuilds.clear();
        if (guildAwake)
            AddPlayerGuilds(d.awakeGuilds);
        if (GuildOrders::IsAvailable())
            for (GuildOrders::OrderRecord const& order : GuildOrders::All())
                if (GuildOrders::KeepOrderBotOnline(order))
                {
                    if (repark)
                        d.orderBots.insert(order.botGuidLow);
                    if (guildAwake && order.guildId) // the helper search goes on after the player logs off
                        d.awakeGuilds.insert(order.guildId);
                }
    }
    // The marks: gone, brought back by something else, or claimed.
    if (m_farSweep.empty())
        for (auto const& kv : m_farParked)
            m_farSweep.push_back(kv.first);
    for (uint32_t n = 0; n < FarPark::kSweepPerTick && !m_farSweep.empty(); ++n)
    {
        uint32_t const guidLow = m_farSweep.back();
        m_farSweep.pop_back();
        auto const mark = m_farParked.find(guidLow);
        if (mark == m_farParked.end())
            continue;
        auto const it = m_bots.find(guidLow);
        ::Player* const bot = it != m_bots.end() && it->second.record.lifecycle == BotLifecycle::InWorld ?
            sObjectAccessor.FindPlayerNotInWorld(it->second.record.characterGuid) : nullptr;
        if (!bot)
        {
            DropFarPark(guidLow); // logged out or removed
            continue;
        }
        if (bot->IsInWorld() || !bot->IsBeingTeleportedFar())
        {
            // On its way out for a moment; after that something else brought it back, and its own turns take over.
            if (WorldTimer::getMSTimeDiff(mark->second.sinceMs, nowMs) >= FarPark::kSettleMs)
            {
                TB_LOG_BASIC("TortoiseBots: flash mark dropped bot=%s inWorld=%u: not parked any more", mark->second.name.c_str(),
                    bot->IsInWorld() ? 1u : 0u);
                DropFarPark(guidLow);
            }
            continue;
        }
        bool const claimed = BotActivityLeaseManager::Instance().GetActivity(guidLow) != BotActivity::Parked || bot->GetGroup() ||
            HireLifecycle::Instance().IsHired(bot->GetObjectGuid()) || IsPlayerOwnedBot(ClassifyBot(it->second)) ||
            FarAlwaysAwake(guidLow) != FarPark::Always::None;
        if (claimed || !on)
            d.claims.Add(guidLow, nowMs);
    }
    if (!on)
        d.wakes.clear();
    uint32_t const wakesPerTick = NearStaySettings(nowMs).wakesPerTick;
    uint32_t woke = d.claims.Run(nowMs, wakesPerTick, [&](uint32_t guidLow)
    {
        auto const mark = m_farParked.find(guidLow);
        if (mark == m_farParked.end())
            return FarPark::ClaimQueue::Result::Gone;
        std::string const name = mark->second.name; // a landing drops the mark
        WakeFarParkedAtPaper(guidLow, on ? "claim" : "off", nowMs);
        if (!m_farParked.count(guidLow))
            return FarPark::ClaimQueue::Result::Woke;
        TB_LOG_DETAIL("TortoiseBots: flash claim waits bot=%s how=%s retrySec=%u", name.c_str(), on ? "claim" : "off",
            FarPark::kClaimRetryMs / 1000);
        return FarPark::ClaimQueue::Result::Missed;
    });
    while (woke < wakesPerTick && !d.wakes.empty())
    {
        Map* map = nullptr;
        size_t const next = NextWake(NearStaySettings(nowMs).spots, nowMs);
        if (next >= d.wakes.size())
            break;
        DirectorState::Wake const wake = d.wakes[next];
        d.wakes.erase(d.wakes.begin() + next);
        if (!m_farParked.count(wake.bot))
            continue; // not tried: its toss stays open
        // The plan only guessed that it can land: here it is known.
        if (WakeFarParkedNear(wake.bot, wake.player, nowMs))
        {
            d.noLanding.Clear(wake.player);
            d.tosses.Came(wake.player, wake.toss, wake.horde);
        }
        else if (Director::NearPlayer p; NearPlayerNow(wake.player, p, map))
        {
            d.noLanding.Set(p);
            d.tosses.Failed(wake.player, wake.toss);
        }
        ++woke;
    }
    if (ArrivalSpots::Conf const& spots = NearStaySettings(nowMs).spots; spots.on)
        ArrivalPlaceStep(spots, nowMs);
    if (!on || poolGuids.empty())
        return;
    std::vector<FarPark::Viewer> const viewers = FlashViewers();
    uint32_t parks = 0;
    for (uint32_t n = 0; n < FarPark::kParkScanPerTick && n < poolGuids.size() && parks < FarPark::kParksPerTick; ++n)
    {
        if (m_farParkNext >= poolGuids.size())
        {
            m_farParkNext = 0;
            d.flashPass.Close();
        }
        uint32_t const guidLow = poolGuids[m_farParkNext++];
        if (TryFarPark(guidLow, viewers, nowMs))
        {
            ++parks;
            d.flashPass.running.Parked();
            d.failedWalk.erase(guidLow);
            auto const woken = d.flashWoken.find(guidLow);
            if (woken != d.flashWoken.end())
            {
                bool const bounce = FarPark::Bounced(woken->second.ms, nowMs);
                bool const bounceMoved = FarPark::BouncedMoved(woken->second.ms, nowMs, woken->second.wokenFor, viewers);
                d.flash.bounce += bounce;
                d.flash.bounceMoved += bounceMoved;
                if (woken->second.anchor >= 0)
                {
                    TestAnchor::Tally& tally = d.anchorTally[woken->second.anchor];
                    ++tally.parks;
                    tally.bounce += bounce;
                    tally.bounceMoved += bounceMoved;
                }
                d.flashWoken.erase(woken);
            }
        }
        else if (!m_farParked.count(guidLow))
            d.flashPass.running.Stays(FarAwakeReason(guidLow, viewers), FarAlwaysAwake(guidLow));
    }
}

namespace
{
    // Log only: a bot that was aboard a boat when a navmesh square was replaced, until it leaves the boat. Its route must
    // last until the stop, also asleep.
    struct SwapRider
    {
        uint32_t boat = 0;     // entry
        uint32_t sinceMs = 0;  // the first swap of this ride
        uint32_t swaps = 0;    // during this ride
    };
}

void BotManager::UpdateBots(uint32_t diff)
{
    // Per-bot action log retention (AiPlayerbot.ActionLogMaxAgeDays/MaxTotalMB):
    // one clock compare per world update; the folder is listed at startup, then
    // hourly. Runs before the pass timer so BOTPERF stays the pass's own cost.
    bool const slowOn = TortoiseBots::HostPerf::SlowOn(); // C0a "BOTPERF slow": AiPlayerbot.BotPerfSlowMs
    uint64_t const prePassStartUs = slowOn ? TortoiseBots::HostPerf::NowUs() : 0;
    ai::botdiag::BotActionLog::Maintain();

    // Navmesh squares were replaced (core "mmaps reload"): what all bots remember as "nobody can walk there" was the old
    // one's answer. World thread, before any turn of this pass. What one bot or guild order remembers runs out by itself (5 to 30 minutes).
    static uint32_t navSwapSeen = 0; // T4: world-thread
    uint32_t const navSwaps = MMAP::NavMeshSwap::Instance().Count();
    bool const swapped = navSwapSeen != navSwaps;
    if (swapped)
    {
        navSwapSeen = navSwaps;
        sTravelMgr.ForgetUnreachablePoints();
        ai::TakerReachabilityCache::Instance().ClearAll();
    }
    static std::unordered_map<uint32_t, SwapRider> swapRiders; // T4: world-thread
    for (auto rider = swapRiders.begin(); rider != swapRiders.end();)
    {
        auto const it = m_bots.find(rider->first);
        ::Player* const bot = it != m_bots.end() ?
            sObjectAccessor.FindPlayerNotInWorld(it->second.record.characterGuid) : nullptr;
        // On its way between two maps, with the boat or off it: the next pass that finds it in the world tells.
        if (bot && (!bot->IsInWorld() || bot->IsBeingTeleported() ||
            (bot->GetTransport() && bot->GetTransport()->GetEntry() == rider->second.boat)))
        {
            ++rider;
            continue;
        }
        uint32_t const sec = WorldTimer::getMSTimeDiff(rider->second.sinceMs, WorldTimer::getMSTime()) / 1000;
        if (bot)
        {
            PlayerbotAI* const ai = it->second.aiAdapter ? it->second.aiAdapter->GetAI() : nullptr;
            TB_LOG_BASIC("TortoiseBots: NAVSWAP left boat bot=%s boat=%u map=%u at=%.1f %.1f %.1f water=%u asleep=%u sec=%u swaps=%u",
                bot->GetName(), rider->second.boat, bot->GetMapId(), bot->GetPositionX(), bot->GetPositionY(),
                bot->GetPositionZ(), bot->IsInWater() ? 1u : 0u, ai && ai->LastTurnWasMinimal() ? 1u : 0u, sec,
                rider->second.swaps);
        }
        else
            TB_LOG_BASIC("TortoiseBots: NAVSWAP left boat bot=%u boat=%u gone sec=%u swaps=%u", rider->first,
                rider->second.boat, sec, rider->second.swaps);
        rider = swapRiders.erase(rider);
    }
    if (swapped)
    {
        uint32_t aboard = 0;
        for (auto const& [guidLow, entry] : m_bots)
        {
            ::Player* const bot = entry.record.lifecycle == BotLifecycle::InWorld ?
                sObjectAccessor.FindPlayerNotInWorld(entry.record.characterGuid) : nullptr;
            if (!bot || !bot->GetTransport())
                continue;
            ++aboard;
            SwapRider& rider = swapRiders[guidLow];
            if (!rider.swaps++)
            {
                rider.boat = bot->GetTransport()->GetEntry();
                rider.sinceMs = WorldTimer::getMSTime();
            }
        }
        TB_LOG_BASIC("TortoiseBots: NAVSWAP number=%u aboard=%u", navSwaps, aboard);
    }

    // Think pool (AiPlayerbot.ThinkThreads): started once, before any turn can
    // ask it for work.
    StartThinkPoolOnce();
    if (slowOn)
        TortoiseBots::HostPerf::Slow().prePassUs = TortoiseBots::HostPerf::NowUs() - prePassStartUs;

    // Module-side pass cost. Left in permanently: with a large pool the
    // periodic BOTPERF line is the only direct measure of how much of the
    // world tick this pass owns.
    auto const passStart = std::chrono::steady_clock::now();

    // Self-tuning tick budget: feed the measured previous world tick (diff)
    // and the previous pool turn loop inside it before the passes read their
    // budgets (the controller only cuts when the pool is what keeps the tick
    // over target, see AdaptiveBudget.h). Re-sync when the operator's
    // target or ceilings change (restart-only keys). When the controller is
    // off (target 0) it holds the ceilings, which is the old static path.
    if (sPlayerbotAIConfig.targetWorldTickMs != m_adaptiveTargetMs ||
        sPlayerbotAIConfig.poolTickBudgetUs != m_adaptivePoolCeilingUs ||
        sPlayerbotAIConfig.combatTickBudgetUs != m_adaptiveCombatCeilingUs)
    {
        m_adaptiveTargetMs = sPlayerbotAIConfig.targetWorldTickMs;
        m_adaptivePoolCeilingUs = sPlayerbotAIConfig.poolTickBudgetUs;
        m_adaptiveCombatCeilingUs = sPlayerbotAIConfig.combatTickBudgetUs;
        m_adaptiveBudget = AdaptiveBudget(m_adaptiveTargetMs,
            static_cast<uint32_t>(m_adaptivePoolCeilingUs), static_cast<uint32_t>(m_adaptiveCombatCeilingUs));
    }
    m_adaptiveBudget.Update(diff, m_lastPoolTurnsMs);

    // Guard: AI updates below can request (their own or another bot's) removal.
    // RemoveBot defers the session stop while this is set; the queue drains
    // after the loop, when no PlayerbotAI Update remains on the stack.
    // RAII so an unexpected unwind still clears the flag; anything queued
    // drains at the end of the next successful pass.
    struct BotUpdateGuard
    {
        BotManager* manager;
        explicit BotUpdateGuard(BotManager* m) : manager(m) { manager->m_inBotUpdate = true; }
        ~BotUpdateGuard() { manager->m_inBotUpdate = false; }
    };
    BotUpdateGuard botUpdateGuard(this);

    // One scan builds both candidate lists: player-owned bots are separated
    // out so they can never queue behind the pool, and the pool is what the
    // later budget may cut.
    std::vector<uint32_t> playerGuids;
    std::vector<uint32_t> poolGuids;
    playerGuids.reserve(m_bots.size());
    poolGuids.reserve(m_bots.size());
    uint32_t masterBots = 0;       // player bots with a live real-player master
    uint32_t ownedAccountBots = 0; // player bots on the owner's own account
    for (auto& kv : m_bots)
    {
        if (kv.second.record.lifecycle != BotLifecycle::InWorld)
        {
            kv.second.wakeSeenMs = 0;
            continue;
        }

        PlayerBotClassificationInputs const classification = ClassifyBot(kv.second);
        if (IsPlayerOwnedBot(classification))
        {
            // Out of the pool: never carry a passive verdict from its last pool scan.
            kv.second.passiveAllowed = false;
            kv.second.wakeSeenMs = 0;
            if (kv.second.aiAdapter)
                if (PlayerbotAI* ownedAi = kv.second.aiAdapter->GetAI())
                    ownedAi->SetPoolSleepAllowed(false);
            playerGuids.push_back(kv.first);
            if (classification.hasLiveRealPlayerMaster)
                ++masterBots;
            else
                ++ownedAccountBots;
        }
        else
            poolGuids.push_back(kv.first);
    }

    auto updateOneBot = [this, diff, slowOn](uint32_t guidLow, bool pool = false)
    {
        auto it = m_bots.find(guidLow);
        if (it == m_bots.end())
            return;

        BotEntry& entry = it->second;
        // A removal queued earlier in this same loop only takes effect at the
        // drain below, but the record is already Removing: never drive AI for
        // a bot whose session stop is pending.
        if (entry.record.lifecycle != BotLifecycle::InWorld)
            return;

        // LivingFarLod: a bot on paper has no turns (its turn would acknowledge the held teleport).
        if (m_farParked.count(guidLow))
        {
            entry.turnDueMs = WorldTimer::getMSTime() + TurnMaxWaitMs(TurnSituation::Normal);
            return;
        }

        // W2b: a lowbie-home step deferred out of a world phase runs in this, its serial turn.
        if (!T4::InParallelBotPhase() && TakeLowbieHomeAsk(guidLow))
            if (::Player* const lowbie = sObjectAccessor.FindPlayer(entry.record.characterGuid))
                SendStrandedLowbieHome(lowbie);

        // Next pool turn for every path below that returns before the AI runs
        // (teleport still pending, adapter not usable yet): retry at the cap.
        entry.turnDueMs = WorldTimer::getMSTime() + TurnMaxWaitMs(entry.turnSituation);

        // Headless players have no client to acknowledge a core near/far
        // teleport. The donor PlayerbotMgr drove this acknowledgement from its
        // session loop; this module owns that loop now, so do the same before
        // the normal AI usability gate. FindPlayer() intentionally excludes a
        // far-teleporting player, while the public NotInWorld lookup retains
        // the object long enough for HandleTeleportAck() to finish the move.
        ::Player* player = sObjectAccessor.FindPlayerNotInWorld(entry.record.characterGuid);
        if (player && player->GetSession() && player->GetSession()->IsHeadless() &&
            player->IsBeingTeleported() && entry.aiAdapter && entry.aiAdapter->IsInitialized())
        {
            // A far teleport can spend one tick in the core's pending queue
            // before ExecuteTeleportFar raises the ACK semaphore. Keep the
            // AI paused for that tick, but only acknowledge an actual near/far
            // transfer; acknowledging the pending marker would reset state
            // before the destination has been installed.
            PlayerbotAI* ai = entry.aiAdapter->GetAI();
            bool const nearTeleport = player->IsBeingTeleportedNear();
            // W2b: in a world phase a near teleport's ack whose destination fails the gate's rule waits for the bot's
            // serial turn (due at once; the ask keeps it out of the next phase).
            if (nearTeleport && ai && T5::DeferTeleportAck(player))
            {
                entry.turnDueMs = WorldTimer::getMSTime();
                return;
            }
            if ((nearTeleport || player->IsBeingTeleportedFar()) && ai)
            {
                // A near teleport to the bot's own spot, again and again (NearTeleportLoopPolicy.h): read before the
                // ack moves it.
                TortoiseBots::NearTeleportLoop::Ack loopAck{};
                if (nearTeleport)
                {
                    WorldLocation const& dest = player->GetTeleportDest();
                    loopAck = TortoiseBots::NearTeleportLoop::Ack{player->GetPositionX(), player->GetPositionY(),
                        player->GetPositionZ(), dest.x, dest.y, dest.z, WorldTimer::getMSTime()};
                }
                ai->HandleTeleportAck();
                if (nearTeleport && !player->IsBeingTeleportedNear()) // an ignored ack moved nothing (coder 2)
                    T5::t_turnTeleportAck = true;
                if (!player->IsBeingTeleported())
                    T5::NoteTeleportAckDone(player->GetGUIDLow());
                ++entry.teleportAcks;
                if (player->IsBeingTeleportedNear())
                    ++entry.teleportAcksIgnored;
                if (nearTeleport)
                {
                    auto& loop = NearTeleportLoops()[it->first];
                    if (TortoiseBots::NearTeleportLoop::Note(loop, loopAck) == TortoiseBots::NearTeleportLoop::Step::Report)
                        ReportNearTeleportLoop(player, ai, loop, entry.teleportAcks, loopAck.nowMs);
                }
            }
            // A near teleport completes inside the ack, so the bot may act in
            // this same visit. Returning here let anything that re-arms a
            // teleport between visits keep the bot's AI off for good (the
            // per-second graveyard repop did that to ~700 ghosts).
            if (!nearTeleport || player->IsBeingTeleported() || !player->IsInWorld())
                return;
        }

        if (entry.aiAdapter && entry.aiAdapter->IsUsable())
        {
            // The AI counts its delays (GCD, react, rpg, sit...) down by the
            // elapsed time it is given. A budgeted pool bot is visited once
            // every N ticks, so it must get the time since ITS last update,
            // not one world tick, or every delay stretches N times.
            uint32_t const nowMs = WorldTimer::getMSTime();
            uint32_t const elapsed = entry.lastAiUpdateMs
                ? std::min(WorldTimer::getMSTimeDiff(entry.lastAiUpdateMs, nowMs), kMaxAiElapsedMs)
                : diff;
            entry.lastAiUpdateMs = nowMs ? nowMs : 1;
            ++entry.aiVisits;
            TravelTurnSpot const travelBefore = entry.aiAdapter->GetAI()
                ? TravelTurnStatus(entry.aiAdapter->GetAI()) : TravelTurnSpot{};
            // C1 (AiPlayerbot.BotTurnDeadlineMs): a pool bot's turn gets a deadline. Work in a yield scope (the
            // travel pick, the travel moves) stops when it passes and goes on next turn; nothing else does. After
            // kGraceAfter aborted turns in a row the next turn runs without one, so a long search still ends.
            uint32_t const deadlineMs = pool ? ai::turndeadline::DeadlineMs().load(std::memory_order_relaxed) : 0;
            uint8_t deadlineStreak = 0;
            bool deadlineCapped = false;
            if (deadlineMs)
            {
                {
                    std::lock_guard<std::mutex> guard(s_deadlineStreakLock);
                    auto const streakIt = s_deadlineStreak.find(guidLow);
                    if (streakIt != s_deadlineStreak.end())
                        deadlineStreak = streakIt->second;
                }
                deadlineCapped = !ai::turndeadline::GraceTurn(deadlineStreak);
                ai::turndeadline::Stats& deadlineStats = ai::turndeadline::TheStats();
                (deadlineCapped ? deadlineStats.cappedTurns : deadlineStats.graceTurns).fetch_add(1, std::memory_order_relaxed);
            }
            // A pool bot the scan saw standing (the map is only read between the scans).
            bool standing = false;
            if (pool && TortoiseBots::HostPerf::On())
            {
                auto const kind = s_turnKindOf.find(guidLow);
                standing = kind != s_turnKindOf.end() && kind->second == TortoiseBots::TurnKinds::Idle;
            }
            StandingBefore const standingBefore = standing ? StandingSpot(entry.aiAdapter->GetAI()) : StandingBefore{};
            TortoiseBots::Cadence::TurnOutcome turnOutcome = TortoiseBots::Cadence::TurnNone;
            bool const timeTurn = slowOn || deadlineMs || standing;
            uint64_t const turnStartUs = timeTurn ? TortoiseBots::HostPerf::NowUs() : 0;
            bool deadlineAborted = false;
            {
                // A grace turn has its own limit (AiPlayerbot.BotTurnGraceMs; 0 = none, as before).
                ai::turndeadline::TurnScope deadlineTurn(ai::turndeadline::StopAtUs(turnStartUs, deadlineMs,
                    ai::turndeadline::GraceMs().load(std::memory_order_relaxed), deadlineCapped));
                ai::turndeadline::GraceScope graceTurn(deadlineMs != 0 && !deadlineCapped); // "grace=1" on a slow turn line
                static uint16_t turnSlot = 0;
                TortoiseBots::StandingTurns::ProfileScope standingProfile(s_standingProfile, standing);
                ai::turnprof::SectionScope profile(turnSlot, "turn");
                TortoiseBots::Cadence::TheTurn() = TortoiseBots::Cadence::TurnNone;
                entry.aiAdapter->Update(elapsed);
                turnOutcome = TortoiseBots::Cadence::TheTurn();
                TortoiseBots::Cadence::AnswerWake(entry.wakeSeenMs, nowMs, turnOutcome);
                deadlineAborted = deadlineTurn.Finish().aborted;
            }
            uint64_t const turnUs = timeTurn ? TortoiseBots::HostPerf::NowUs() - turnStartUs : 0;
            if (standing)
            {
                s_standingTurns.Add(StandingDid(standingBefore, StandingSpot(entry.aiAdapter->GetAI()),
                    sObjectAccessor.FindPlayer(entry.record.characterGuid), turnOutcome, deadlineAborted), turnUs);
                if (T4::InParallelBotPhase())
                    s_standingTurns.routeUnread.fetch_add(1, std::memory_order_relaxed);
            }
            bool const deadlineOverrun = ai::turndeadline::Overran(deadlineMs, turnUs);
            if (deadlineMs)
            {
                ai::turndeadline::Stats& deadlineStats = ai::turndeadline::TheStats();
                if (deadlineAborted)
                    (deadlineCapped ? deadlineStats.abortedTurns : deadlineStats.graceRanOut).fetch_add(1, std::memory_order_relaxed);
                if (deadlineOverrun)
                    deadlineStats.overrunTurns.fetch_add(1, std::memory_order_relaxed);
                uint8_t const nextStreak = ai::turndeadline::NextStreak(deadlineStreak, deadlineCapped, deadlineAborted);
                if (nextStreak != deadlineStreak)
                {
                    std::lock_guard<std::mutex> guard(s_deadlineStreakLock);
                    if (nextStreak)
                        s_deadlineStreak[guidLow] = nextStreak;
                    else
                        s_deadlineStreak.erase(guidLow);
                }
            }
            // Issue #1043: a pet the AI turn just brought back (the resummon
            // after a teleport ack) is checked before the maps update, so its
            // own first update cannot unsummon it for being out of range. An
            // idle bot on a continent may skip Player::Update entirely.
            if (PlayerbotAI* petAi = entry.aiAdapter->GetAI())
                CheckNewPetSpawn(petAi->GetBot(), petAi);

            // Next pool turn: when the AI asked to think again, capped by the
            // bot's situation after this turn. A travel-pipeline step (pick a
            // destination, then start walking) goes again next tick, up to
            // kMaxFollowUps times in a row, so it does not wait a full turn.
            if (PlayerbotAI* stepAi = entry.aiAdapter->GetAI())
            {
                uint32_t aiDelayMs = stepAi->GetAIInternalUpdateDelay();
                // C2: a pool turn that stopped at the deadline or overran it gets no step this same tick.
                bool const followUpOk = !deadlineMs || ai::turndeadline::FollowUpAllowed(deadlineAborted, deadlineOverrun);
                bool followUpRefused = false;
                if (!AwaitsTravelStep(stepAi))
                    entry.followUps = 0;
                else if (entry.followUps < kMaxFollowUps)
                {
                    if (followUpOk)
                    {
                        ++entry.followUps;
                        aiDelayMs = 0;
                    }
                    else
                        followUpRefused = true;
                }
                TravelTurnSpot const travelAfter = TravelTurnStatus(stepAi);
                if (TravelArrivalMakesDueAtOnce(travelBefore.edge == TravelTurnEdge::EnRoute,
                        travelAfter.edge == TravelTurnEdge::Working) ||
                    TravelCompletionMakesDueAtOnce(travelBefore.edge == TravelTurnEdge::Working &&
                        travelBefore.target == travelAfter.target,
                        travelAfter.edge == TravelTurnEdge::Expired))
                {
                    if (followUpOk)
                        aiDelayMs = 0;
                    else
                        followUpRefused = true;
                }
                if (followUpRefused)
                    ai::turndeadline::TheStats().overrunNoFollowUp.fetch_add(1, std::memory_order_relaxed);
                // R7: a jump burst holds the engine with a long AI delay; its turns come at each landing and jump.
                aiDelayMs = ai::IdleHopTurnWaitMs(stepAi, ai::TravelJumpTurnWaitMs(stepAi, aiDelayMs));
                aiDelayMs = ai::JumpRunTurnWaitMs(stepAi, aiDelayMs);
                ::Player* const turnBot = sObjectAccessor.FindPlayerNotInWorld(entry.record.characterGuid);
                entry.turnSituation = TurnSituationOf(turnBot, stepAi, entry.passiveAllowed);
                // A fight this turn started is not a wake (wakeWait).
                entry.scanAttacked = turnBot && (turnBot->IsInCombat() || !turnBot->GetAttackers().empty());
                entry.turnDueMs = TurnNextDueMs(WorldTimer::getMSTime(), aiDelayMs, entry.turnSituation);
            }

            // C0a: count the turn; the tick's longest one is named on the "BOTPERF slow" line. Runner threads may
            // get here too: the count is atomic and a new worst turn takes the lock (rare). topCalls needs
            // AiPlayerbot.TurnProfile (world thread only), else "-".
            if (slowOn)
            {
                TortoiseBots::HostPerf::SlowTick& slow = TortoiseBots::HostPerf::Slow();
                slow.turns.fetch_add(1, std::memory_order_relaxed);
                if (turnUs > slow.worstUs.load(std::memory_order_relaxed))
                {
                    std::lock_guard<std::mutex> guard(slow.worstLock);
                    if (turnUs > slow.worstUs.load(std::memory_order_relaxed))
                    {
                        slow.worstUs.store(turnUs, std::memory_order_relaxed);
                        slow.worstGuid = guidLow;
                        ::Player* worst = sObjectAccessor.FindPlayer(entry.record.characterGuid);
                        slow.worstClass = worst ? worst->GetClass() : 0;
                        slow.worstLevel = worst ? worst->GetLevel() : 0;
                        slow.worstMap = worst ? worst->GetMapId() : 0;
                        slow.worstZone = worst ? worst->GetCachedZoneId() : 0;
                        slow.worstTopCalls = ai::turnprof::Active() ? ai::turnprof::TurnTopCalls() : std::string("-");
                        slow.worstTargetEntry = 0;
                        slow.worstTargetYd = -1.0f;
                        PlayerbotAI* worstAi = worst && entry.aiAdapter ? entry.aiAdapter->GetAI() : nullptr;
                        if (ai::TravelTarget const* target = worstAi ? TravelTurnStatus(worstAi).target : nullptr)
                        {
                            slow.worstTargetEntry = target->GetEntry();
                            if (target->getPosition())
                                slow.worstTargetYd = target->Distance(worst);
                        }
                    }
                }
            }

            // One bot's update is never cut by the budget, so a single slow
            // one lands whole in the tick every player waits on. Name it, at
            // most once a minute per bot. Re-resolve the player: the update
            // just ran arbitrary AI code.
            uint32_t const doneMs = WorldTimer::getMSTime();
            uint32_t const tookMs = WorldTimer::getMSTimeDiff(nowMs, doneMs);
            if (tookMs >= kSlowBotUpdateMs &&
                (!entry.lastSlowLogMs || WorldTimer::getMSTimeDiff(entry.lastSlowLogMs, doneMs) >= 60000))
            {
                ::Player* slow = sObjectAccessor.FindPlayer(entry.record.characterGuid);
                PlayerbotAI* botAi = slow && entry.aiAdapter ? entry.aiAdapter->GetAI() : nullptr;
                if (slow && botAi)
                {
                    entry.lastSlowLogMs = doneMs ? doneMs : 1;
                    ai::Action const* last = botAi->GetLastExecutedAction(botAi->GetState());
                    TB_LOG_BASIC("TortoiseBots: SLOWBOT %s took %u ms (state %u, last action %s, map %u)",
                        slow->GetName(), tookMs, static_cast<uint32_t>(botAi->GetState()),
                        last ? const_cast<ai::Action*>(last)->getName().c_str() : "-", slow->GetMapId());
                }
            }
        }
    };

    // Turn profile (AiPlayerbot.TurnProfile): times values, triggers and
    // actions of the turns below, on this thread only.
    ai::turnprof::Begin(sPlayerbotAIConfig.turnProfile);

    // Pass 1: bots under a real player, always, first, with no budget.
    for (uint32_t guidLow : playerGuids)
        updateOneBot(guidLow);

    // Pass 2: the random pool, one turn queue (BotTurnScheduler.h). A bot is
    // due when its AI asked to think again, capped by its situation (combat,
    // dead, battleground, teleport or anything else), and a change of
    // situation makes it due at once. Due bots run most overdue first relative
    // to that cap until the budget is spent; whoever is left is later still on
    // the next tick and so runs first. The budget is checked before starting
    // each bot, so a pass never starts new work over budget. PoolTickBudgetUs
    // and CombatTickBudgetUs add up to the one budget (0 in either: no budget).
    uint32_t const playerBots = static_cast<uint32_t>(playerGuids.size());
    uint32_t const poolBots = static_cast<uint32_t>(poolGuids.size());
    uint64_t const budgetUs = (m_adaptiveBudget.PoolUs() == 0 || m_adaptiveBudget.CombatUs() == 0)
        ? 0 : m_adaptiveBudget.PoolUs() + m_adaptiveBudget.CombatUs();
    uint32 const gateMs = sPlayerbotAIConfig.poolBudgetWhenTickOverMs;
    bool const budgetActive = budgetUs > 0 && (gateMs == 0 || diff > gateMs);
    // Near-first: real (network) players per map, rebuilt once per pass from
    // positions the server already tracks (same shape as RealPlayerGuids in
    // PlayerbotAI.cpp: sessions enter the network map, headless never does,
    // so a bot can never count as a player). The radius check below is
    // squared distance, one pass over the pool times one short map list.
    struct NearPlayerSpot
    {
        uint32_t mapId;
        uint32_t instanceId;
        float x;
        float y;
        uint32_t guidLow; // M-near (NearPerf.h): who, and its zone
        uint32_t zone;
    };
    float const nearYd = sPlayerbotAIConfig.poolNearPlayerYd;
    // BOTPERF splits turn waits into near / far from a real player. With
    // near-first off the split still uses a fixed radius, so the two settings
    // can be compared; only the ordering flag depends on the setting.
    // AiPlayerbot.PerfNearYd, when set, replaces both (M-near); unset, M-near alone uses 250.
    constexpr float kPerfNearYd = 80.0f;
    float const perfNearYd = PerfNearYd();
    float const statYd = perfNearYd > 0.0f ? perfNearYd : (nearYd > 0.0f ? nearYd : kPerfNearYd);
    float const nearSq = statYd * statYd;
    float const mnearYd = perfNearYd > 0.0f ? perfNearYd : static_cast<float>(TortoiseBots::NearPerf::kDefaultNearYd);
    float const mnearSq = mnearYd * mnearYd;
    uint32_t realPlayers = 0;
    // Passive sleep: a real player within this range keeps a bot out of it,
    // and walking into range wakes a sleeping bot at once.
    bool const passiveSleep = sPlayerbotAIConfig.poolPassiveSleep;
    float const wakeYd = sPlayerbotAIConfig.poolPassiveWakeYd;
    float const wakeSq = wakeYd * wakeYd;
    std::unordered_map<uint32_t, std::vector<NearPlayerSpot>> nearByMap;
    {
        for (auto const& sessionPair : sWorld.GetAllSessions())
        {
            ::WorldSession* session = sessionPair.second;
            if (!session || !session->HasNetworkTransport())
                continue;
            ::Player* observer = session->GetPlayer();
            if (!observer || !observer->IsInWorld() || observer->IsBeingTeleported())
                continue;
            NearPlayerSpot spot{observer->GetMapId(), observer->GetInstanceId(),
                observer->GetPositionX(), observer->GetPositionY(), observer->GetGUIDLow(), observer->GetCachedZoneId()};
            nearByMap[spot.mapId].push_back(spot);
            ++realPlayers;
        }
        // Each test anchor: one more player spot (not counted in realPlayers=); a hop may move it first.
        TestAnchorHopTick(WorldTimer::getMSTime());
        for (uint32_t i = 0; i < TortoiseBots::TestAnchor::Count(); ++i)
        {
            TortoiseBots::TestAnchor::Spot const& anchor = TortoiseBots::TestAnchor::Get(i);
            nearByMap[anchor.map].push_back(NearPlayerSpot{anchor.map, 0, anchor.x, anchor.y,
                TortoiseBots::TestAnchor::SpotId(i), TestAnchorZone(i)});
        }
    }
    auto BotNearRealPlayer = [&nearByMap](::Player* bot, float nearSq) -> bool
    {
        if (!bot || !bot->IsInWorld() || nearSq <= 0.0f)
            return false;
        auto it = nearByMap.find(bot->GetMapId());
        if (it == nearByMap.end())
            return false;
        uint32_t const instance = bot->GetInstanceId();
        float const bx = bot->GetPositionX();
        float const by = bot->GetPositionY();
        for (NearPlayerSpot const& spot : it->second)
        {
            if (spot.instanceId != instance)
                continue;
            float const dx = bx - spot.x;
            float const dy = by - spot.y;
            if (dx * dx + dy * dy < nearSq)
                return true;
        }
        return false;
    };
    // LOD (Cadence::BandOf): near within mnearSq of a real player on its map and copy, or any real player in its dungeon
    // copy; mid within Cadence::kMidYd; else far.
    auto CadenceBandOf = [&nearByMap](::Player* bot, float nearSq) -> uint8_t
    {
        namespace C = TortoiseBots::Cadence;
        if (!bot || !bot->IsInWorld())
            return C::BandUnknown;
        auto it = nearByMap.find(bot->GetMapId());
        if (it == nearByMap.end())
            return C::BandFar;
        Map* const map = bot->FindMap();
        bool const instanced = map && map->Instanceable();
        uint32_t const instance = bot->GetInstanceId();
        float const bx = bot->GetPositionX();
        float const by = bot->GetPositionY();
        bool any = false;
        float nearest = 0.0f;
        for (NearPlayerSpot const& spot : it->second)
        {
            if (spot.instanceId != instance)
                continue;
            if (instanced)
                return C::BandNear;
            float const dx = bx - spot.x;
            float const dy = by - spot.y;
            float const d = dx * dx + dy * dy;
            nearest = any ? std::min(nearest, d) : d;
            any = true;
        }
        return C::BandOf(any, false, nearest, nearSq);
    };
    // M-near: the first real player within nearSq of the bot and in its zone (its guid low), 0 = none.
    auto NearPlayerOf = [&nearByMap](::Player* bot, float nearSq) -> uint32_t
    {
        if (!bot || !bot->IsInWorld())
            return 0;
        auto it = nearByMap.find(bot->GetMapId());
        if (it == nearByMap.end())
            return 0;
        uint32_t const instance = bot->GetInstanceId();
        uint32_t const zone = bot->GetCachedZoneId();
        float const bx = bot->GetPositionX();
        float const by = bot->GetPositionY();
        for (NearPlayerSpot const& spot : it->second)
        {
            if (spot.instanceId != instance || spot.zone != zone)
                continue;
            float const dx = bx - spot.x;
            float const dy = by - spot.y;
            if (dx * dx + dy * dy < nearSq)
                return spot.guidLow;
        }
        return 0;
    };


    uint32_t const turnNowMs = WorldTimer::getMSTime();
    bool const nearPerfOn = BotPerfNearOn();
    // M-near: a bot-count sample once a second; the line once a minute.
    bool const nearSampleDue = nearPerfOn &&
        (!s_nearSampleMs || WorldTimer::getMSTimeDiff(s_nearSampleMs, turnNowMs) >= 1000);
    if (nearPerfOn)
    {
        if (!s_nearLineMs)
            s_nearLineMs = turnNowMs ? turnNowMs : 1;
        uint32_t const windowMs = WorldTimer::getMSTimeDiff(s_nearLineMs, turnNowMs);
        if (windowMs >= 60000)
        {
            for (std::string const& line : s_nearPerf.Lines(windowMs, static_cast<uint32_t>(mnearYd)))
                TB_LOG_BASIC("TortoiseBots: %s", line.c_str());
            s_nearPerf.Reset();
            for (auto ring = s_mnearSinceMs.begin(); ring != s_mnearSinceMs.end();)
                ring = ring->second.scan != s_mnearScan ? s_mnearSinceMs.erase(ring) : std::next(ring);
            s_nearLineMs = turnNowMs ? turnNowMs : 1;
        }
    }
    ++s_mnearScan; // M-near: this pass's scan; the minute line above kept only entries the previous scan saw
    if (nearSampleDue)
    {
        s_nearSampleMs = turnNowMs ? turnNowMs : 1;
        for (auto const& mapSpots : nearByMap)
            for (NearPlayerSpot const& spot : mapSpots.second)
            {
                ::Player* const observer = sObjectAccessor.FindPlayer(ObjectGuid(HIGHGUID_PLAYER, spot.guidLow));
                s_nearPerf.Seen(spot.guidLow, TortoiseBots::TestAnchor::IsAnchorId(spot.guidLow) ?
                    AnchorLabel(TortoiseBots::TestAnchor::IndexOf(spot.guidLow)) :
                    std::string(observer ? observer->GetName() : "?"), spot.mapId, spot.zone);
            }
    }
    bool const runFirst = PoolRunBotsFirstOn();
    bool const t4On = ParallelInstanceTurnsOn();
    uint32_t const t4Mode = ParallelInstanceTurnsMode();
    uint32_t const t5Mode = ParallelWorldTurnsMode(); // T5-W (T5Audit.h)
    bool const t5On = t5Mode != 0;
    bool const t5Par = t5Mode == 2;
    s_t5PreloadLeft = T5::kPreloadGridsPerPass;
    // T4.2: the loop's real-player list built here, on the world thread, so the phase's turns only read it.
    if (t4On || t5On)
        ai::WarmRealPlayerGuids();
    bool const runAwake = PoolRunBotsAwakeOn();
    uint32_t passiveBots = 0;
    uint32_t cruisingBots = 0;
    // T5.0's zone sample (AiPlayerbot.BotPerfWorld): once a minute the last minute's line goes out and every world bot
    // of this pass is sampled again (its zone, its rings at 250 and 533 yd: WorldTurnPerf::RingAt).
    bool const zoneSampleDue = BotPerfWorldOn() &&
        (!s_zoneSampleMs || WorldTimer::getMSTimeDiff(s_zoneSampleMs, turnNowMs) >= 60000);
    if (zoneSampleDue)
    {
        if (s_zoneSampleMs)
        {
            WorldTurnEvents& events = WorldTurnEventCounts();
            s_zoneWindow.kills = WorldBotKillCount().exchange(0, std::memory_order_relaxed);
            s_zoneWindow.addCreature = events.addCreature;
            s_zoneWindow.addObject = events.addObject;
            s_zoneWindow.tpFar = events.tpFar;
            s_zoneWindow.tpNearFar = events.tpNearFar;
            TB_LOG_BASIC("TortoiseBots: %s", s_zoneWindow.Line().c_str());
        }
        WorldTurnEventCounts().Reset();
        if (!s_zoneSampleMs)
            WorldBotKillCount().store(0, std::memory_order_relaxed);
        s_zoneWindow.StartSample();
        s_zoneSampleMs = turnNowMs ? turnNowMs : 1;
    }
    s_townStand.Begin(turnNowMs);
    m_dueTurns.clear();
    s_t5PassKey.clear(); // W2b: this pass's batch keys (filled with the tiers below)
    s_t5PassRelated.clear();
    // K-2 (AiPlayerbot.CellSleep): this pass's own-cell sleepers and why far sleeping bots stayed awake; the minute
    // line reports the last full pass. Turned off at run time: one pass clears every pool bot's flag.
    // T4: world-thread (the pool pass)
    T4_WORLD_THREAD_ONLY("BotManager.cpp"); // T5-W W2 (race-hunt 9): the thread-role check
    static uint32_t s_cellSleepLineMs = 0;
    static bool s_cellSleepWasOn = false;
    static uint32_t s_cellSleepLast[6] = {};
    bool const cellSleepOn = CellSleepSwitch() != 0;
    bool const cellSleepClear = !cellSleepOn && s_cellSleepWasOn;
    s_cellSleepWasOn = cellSleepOn;
    uint32_t cellSleep[6] = {}; // asleep, combat, grouped, master or hired, run, order
    uint32_t balanceEk = 0, balanceKal = 0; // world bots per continent (WorldBalance.h), this pass
    for (uint32_t guidLow : poolGuids)
    {
        auto it = m_bots.find(guidLow);
        if (it == m_bots.end() || it->second.record.lifecycle != BotLifecycle::InWorld)
            continue;
        if (m_farParked.count(guidLow))
        {
            it->second.wakeSeenMs = 0;
            continue; // on paper (LivingFarLod): no turn, no count
        }
        BotEntry& entry = it->second;
        ::Player* poolBot = sObjectAccessor.FindPlayerNotInWorld(entry.record.characterGuid);
        PlayerbotAI* poolAi = entry.aiAdapter ? entry.aiAdapter->GetAI() : nullptr;
        if (poolBot && poolBot->IsInWorld())
        {
            uint32_t const mapId = poolBot->GetMapId();
            balanceEk += mapId == TortoiseBots::WorldBalance::kEasternKingdoms ? 1 : 0;
            balanceKal += mapId == TortoiseBots::WorldBalance::kKalimdor ? 1 : 0;
        }
        // A bot not in the world yet (logging in, mid-teleport) is never
        // passive: nothing is known about who can see it.
        entry.passiveAllowed = passiveSleep && poolBot && poolBot->IsInWorld() &&
            !BotNearRealPlayer(poolBot, wakeSq);
        TurnSituation situation = TurnSituationOf(poolBot, poolAi, entry.passiveAllowed);
        // PoolRunBotsAwake: a run-bound bot is not let sleep (the Normal cap); asked only for a Passive verdict.
        if (runAwake && situation == TurnSituation::Passive && poolBot &&
            RunBotStaysAwake(situation, runAwake, poolBot->IsTaxiFlying(), RunReleaseHold::HeldByRun(poolBot)))
        {
            entry.passiveAllowed = false;
            situation = TurnSituationOf(poolBot, poolAi, false);
            ++s_runAwake.kept;
            s_runAwake.lastName = poolBot->GetName();
        }
        // LOD: the bot's distance band (Cadence.h).
        uint8_t const lodBand = CadenceBandOf(poolBot, mnearSq);
        // LOD ring wake (planner 2026-12-19): SetCadenceBand's near wake resets only the AI's own delay; a turn the
        // scheduler holds for later under a floor would still wait it out in view. On the far/mid -> near edge, with any
        // of the bot's floors on (Cadence*, its run's or the conf's; the same rule as the AI's own wake), the turn is
        // due now.
        bool ringPromote = false;
        if (poolAi && poolBot && lodBand == TortoiseBots::Cadence::BandNear)
        {
            // Cadence::BandName's strings (pinned by tools/test_cadence.cpp; the AI's band is not public otherwise).
            char const* const before = poolAi->CadenceBandName();
            if (before && (!std::strcmp(before, "mid") || !std::strcmp(before, "far")))
            {
                TortoiseBots::RunTuning const tuning = TortoiseBots::RunTuningFor(poolBot->GetObjectGuid().GetRawValue());
                TortoiseBots::Cadence::Tiers const tiers{tuning.cadCombatMs, tuning.cadRunMs, tuning.cadTravelMs,
                    tuning.cadIdleMs, tuning.cadJitterPct};
                if (tiers.On())
                {
                    TortoiseBots::Cadence::StampWake(entry.wakeSeenMs, turnNowMs);
                    if (!TurnIsDue(turnNowMs, entry.turnDueMs))
                    {
                        entry.turnDueMs = turnNowMs;
                        ringPromote = true;
                    }
                }
            }
        }
        if (poolAi)
            poolAi->SetCadenceBand(lodBand);
        s_townStand.See(poolBot, poolAi, lodBand == TortoiseBots::Cadence::BandNear);
        // M-near: the real player this bot is near (in its zone), and the once-a-second count of near bots by kind.
        uint32_t const mnearPlayer = nearPerfOn ? NearPlayerOf(poolBot, mnearSq) : 0;
        if (mnearPlayer)
        {
            auto const ring = s_mnearSinceMs.emplace(guidLow, MnearRing{turnNowMs, s_mnearScan});
            if (ring.second)
                s_nearPerf.RingEntry(mnearPlayer);
            else
                ring.first->second.scan = s_mnearScan;
            if (ringPromote)
                s_nearPerf.RingPromote(mnearPlayer);
        }
        else if (nearPerfOn)
            s_mnearSinceMs.erase(guidLow);
        if (nearSampleDue && mnearPlayer)
        {
            namespace TK = TortoiseBots::TurnKinds;
            TK::Facts facts;
            facts.combat = situation == TurnSituation::Combat;
            facts.passive = situation == TurnSituation::Passive;
            facts.other = situation == TurnSituation::Dead || situation == TurnSituation::Teleport ||
                situation == TurnSituation::Battleground;
            if (!facts.other)
            {
                facts.heldByRun = RunReleaseHold::HeldByRun(poolBot);
                facts.moving = poolBot->IsMoving();
                facts.taxi = poolBot->IsTaxiFlying();
                facts.hasMaster = poolAi && poolAi->GetMaster() != nullptr;
            }
            s_nearPerf.SampleBot(mnearPlayer, TK::StateOf(TK::KindOf(facts)) != TK::StateIdle);
        }
        if (poolAi)
            poolAi->SetPoolSleepAllowed(entry.passiveAllowed);
        // K-2: asleep (Passive), LOD far, not in combat, not grouped, no master and not hired, not held by a run, no
        // unfinished guild order. Set every pass while on (a relog or map change clears the core's flag).
        if (cellSleepOn && poolBot && poolBot->IsInWorld())
        {
            bool asleep = false;
            if (situation == TurnSituation::Passive && lodBand == TortoiseBots::Cadence::BandFar)
            {
                int reason = 0;
                if (poolBot->IsInCombat())
                    reason = 1;
                else if (poolBot->GetGroup())
                    reason = 2;
                else if ((poolAi && poolAi->GetMaster()) || HireLifecycle::Instance().IsHired(poolBot->GetObjectGuid()))
                    reason = 3;
                else if (RunReleaseHold::HeldByRun(poolBot))
                    reason = 4;
                else if (TortoiseBots::GuildOrders::IsAvailable() &&
                    TortoiseBots::GuildOrders::KeepOrderBotOnline(TortoiseBots::GuildOrders::Find(guidLow)))
                    reason = 5;
                asleep = reason == 0;
                ++cellSleep[reason];
            }
            SetPlayerCellSleep(guidLow, asleep);
        }
        else if (cellSleepClear)
            SetPlayerCellSleep(guidLow, false);
        if (situation != entry.turnSituation || entry.turnDueMs == 0)
        {
            // Going passive only lengthens the wait; every other change
            // (and a bot never scheduled yet) is due at once.
            if (entry.turnDueMs == 0 || TurnSituationChangeMakesDue(entry.turnSituation, situation))
                entry.turnDueMs = turnNowMs;
            entry.turnSituation = situation;
        }
        if (situation == TurnSituation::Passive)
        {
            ++passiveBots;
            // Passive for the leg alone (not idle, not flying): the leg sleep.
            if (poolAi && poolAi->IsCruisingLeg() && !poolAi->LastTurnWasMinimal() &&
                !poolBot->IsTaxiFlying())
                ++cruisingBots;
        }
        // A chat order or a request (invite, trade, duel, resurrection,
        // summon) wakes a sleeping bot. Consumed every pass, so one to a bot
        // that was due anyway leaves nothing behind.
        if (poolAi && poolAi->ConsumeTurnWake())
        {
            TortoiseBots::Cadence::StampWake(entry.wakeSeenMs, turnNowMs);
            if (!TurnIsDue(turnNowMs, entry.turnDueMs))
            {
                entry.turnDueMs = turnNowMs;
                ++m_perfWakeRequests;
            }
        }
        // The wake wait's own look at the fight, apart from the situation above, so it shows a turn that comes late.
        bool const attackedNow = poolBot && (poolBot->IsInCombat() || !poolBot->GetAttackers().empty());
        if (attackedNow && !entry.scanAttacked)
            TortoiseBots::Cadence::StampWake(entry.wakeSeenMs, turnNowMs);
        entry.scanAttacked = attackedNow;
        if (situation == TurnSituation::Dead || situation == TurnSituation::Teleport)
            entry.wakeSeenMs = 0; // no think to wait for
        // BOTINST: the dungeon copy this bot is in, counted every pass.
        uint64_t instanceKey = 0;
        if (sPlayerbotAIConfig.turnProfile && poolBot && poolBot->IsInWorld())
        {
            Map* const poolMap = poolBot->FindMap();
            if (poolMap && poolMap->IsDungeon())
            {
                instanceKey = (static_cast<uint64_t>(poolMap->GetId()) << 32) | poolMap->GetInstanceId();
                InstanceTurnPerf& perf = m_perfInstance[instanceKey];
                ++perf.botPasses;
                perf.anyGuidLow = guidLow;
            }
        }
        // T5.0 (AiPlayerbot.BotPerfWorld): a bot on a world map, by continent and the core's MTCells band, counted every
        // pass (Map::UpdateActiveCellsCallback's maths, WorldTurnPerf.h).
        // ComputeCellPair's y_coord is the row the core bands by (its CellPair takes the world x there).
        uint32_t worldKey = 0;
        uint32_t worldInstance = 0;
        if (BotPerfWorldOn() && poolBot && poolBot->IsInWorld())
        {
            Map* const worldMap = poolBot->FindMap();
            if (worldMap && !worldMap->Instanceable())
            {
                CellPair const cell = MaNGOS::ComputeCellPair(poolBot->GetPositionX(), poolBot->GetPositionY());
                worldKey = TortoiseBots::WorldTurnPerf::PackKey(worldMap->GetId(),
                    TortoiseBots::WorldTurnPerf::MtCellsBand(cell.y_coord,
                        sWorld.getConfig(CONFIG_UINT32_MTCELLS_SAFEDISTANCE), SIZE_OF_GRID_CELL));
                worldInstance = worldMap->GetInstanceId(); // the continent part (MapManager GetContinentInstanceId)
                ++s_worldPerf.botPasses;
                if (zoneSampleDue)
                {
                    namespace WTP = TortoiseBots::WorldTurnPerf;
                    WTP::BotZone zone;
                    zone.mapId = worldMap->GetId();
                    zone.zone = poolBot->GetCachedZoneId();
                    float const bx = poolBot->GetPositionX(), by = poolBot->GetPositionY(), bz = poolBot->GetPositionZ();
                    TerrainInfo const* const terrain = worldMap->GetTerrain();
                    // An unloaded point reads kUnloadedZone: the probe never loads terrain.
                    auto probeAt = [&](float r)
                    {
                        return [&, r](int i) -> uint32_t
                        {
                            float const a = static_cast<float>(i) * 0.78539816f; // i * 45 degrees
                            float const px = bx + r * std::cos(a), py = by + r * std::sin(a);
                            if (!MaNGOS::IsValidMapCoord(px, py))
                                return 0u; // off the map: an edge
                            if (!terrain || !worldMap->IsLoaded(px, py))
                                return WTP::kUnloadedZone;
                            return terrain->GetZoneId(px, py, bz);
                        };
                    };
                    zone.nearRing = WTP::RingAt(zone.zone, probeAt(WTP::kInteriorNearYd), s_zoneWindow.probes);
                    zone.farRing = WTP::FarRingAt(zone.nearRing, zone.zone, probeAt(WTP::kInteriorFarYd),
                        s_zoneWindow.probes);
                    s_zoneWindow.AddBot(guidLow, zone);
                }
            }
        }
        // `.bot make ... park` (BotParkPolicy.h): no AI turn until bound, except in a fight, dead or teleporting.
        if (!m_parked.empty())
        {
            auto const parkIt = m_parked.find(guidLow);
            if (parkIt != m_parked.end())
            {
                BotPark::Verdict const verdict = BotPark::Decide(poolBot && poolBot->GetGroup(),
                    poolBot && RunReleaseHold::HeldByRun(poolBot),
                    WorldTimer::getMSTimeDiff(parkIt->second.sinceMs, turnNowMs), situation);
                if (verdict == BotPark::Verdict::Hold)
                {
                    ++parkIt->second.held;
                    entry.wakeSeenMs = 0; // held on purpose
                    if (TortoiseBots::HostPerf::On())
                        ++s_turnKinds.parkHolds;
                    if (TurnIsDue(turnNowMs, entry.turnDueMs))
                        entry.turnDueMs = turnNowMs + TurnMaxWaitMs(TurnSituation::Normal);
                    continue;
                }
                if (verdict != BotPark::Verdict::RunTurn)
                {
                    NoteParkRelease(BotPark::ReleaseWhy(verdict),
                        WorldTimer::getMSTimeDiff(parkIt->second.sinceMs, turnNowMs));
                    m_parked.erase(parkIt);
                    entry.turnDueMs = turnNowMs; // its first free turn now
                }
            }
        }
        if (TurnIsDue(turnNowMs, entry.turnDueMs))
        {
            bool const nearNow = BotNearRealPlayer(poolBot, nearSq);
            m_dueTurns.push_back({guidLow, entry.turnDueMs, situation, nearYd > 0.0f && nearNow, nearNow, instanceKey});
            m_dueTurns.back().worldKey = worldKey;
            m_dueTurns.back().worldInstance = worldInstance;
            m_dueTurns.back().mnearPlayer = mnearPlayer;
            m_dueTurns.back().lodBand = lodBand;
            m_dueTurns.back().lodRun = situation != TurnSituation::Combat && poolBot && poolBot->IsInWorld() &&
                RunReleaseHold::HeldByRun(poolBot);
            if (TortoiseBots::HostPerf::On())
            {
                namespace TK = TortoiseBots::TurnKinds;
                TK::Facts facts;
                facts.combat = situation == TurnSituation::Combat;
                facts.passive = situation == TurnSituation::Passive;
                facts.other = situation == TurnSituation::Dead || situation == TurnSituation::Teleport ||
                    situation == TurnSituation::Battleground || !poolBot || !poolBot->IsInWorld();
                if (poolBot && !facts.other)
                {
                    facts.heldByRun = RunReleaseHold::HeldByRun(poolBot);
                    facts.moving = poolBot->IsMoving();
                    facts.taxi = poolBot->IsTaxiFlying();
                    facts.hasMaster = poolAi && poolAi->GetMaster() != nullptr;
                }
                s_turnKindOf[guidLow] = TK::KindOf(facts);
            }
            if (t4On)
            {
                m_dueTurns.back().t4Key = T4BatchKey(poolBot, poolAi);
                if (!m_dueTurns.back().t4Key)
                {
                    ++s_t4Perf.ineligible;
                    if (T4MasterPending(poolBot, poolAi))
                        ++s_t4Perf.masterPending;
                    if (poolBot && T4LifeStatePending(poolBot))
                        ++s_t4Perf.lifeState;
                    if (poolAi && poolAi->QueuedChatCommandCount())
                        ++s_t4Perf.commands;
                    if (poolBot && poolBot->IsInWorld() && poolBot->FindMap() && poolBot->FindMap()->IsDungeon() &&
                        T4MayLeaveGroup(poolBot))
                        ++s_t4Perf.mayLeave;
                }
            }
            // T5-W W1: the world bot's tier and batch (T5Classify), after T4's key: T4BatchKey leaves a world bot's
            // serial-turn ask for this.
            if (t5On)
            {
                uint64_t const classifyStartUs = TortoiseBots::HostPerf::NowUs();
                T5Turn t5 = T5Classify(poolBot, poolAi, turnNowMs);
                s_t5AuditUs += TortoiseBots::HostPerf::NowUs() - classifyStartUs;
                m_dueTurns.back().t5Tier = static_cast<uint8_t>(t5.tier);
                m_dueTurns.back().t5Key = t5.key;
                if (t5.key)
                {
                    s_t5PassKey[guidLow] = t5.key;
                    if (!t5.related.empty())
                        s_t5PassRelated[guidLow] = std::move(t5.related);
                }
                if (t5.tier == T5::Tier::P3)
                    ++s_t5Perf.rest[static_cast<std::size_t>(t5.rest)];
            }
            // Asked only with the switch on: one group lookup (RunSlotOf) per due bot.
            if (runFirst && poolBot && poolBot->IsInWorld())
                m_dueTurns.back().runBound = RunReleaseHold::HeldByRun(poolBot);
            // melee flank probe (temporary): what the bot is this turn, for the swing hook on the map threads.
            if (MeleeFlankProbe::On() && poolBot && poolBot->IsInWorld() && poolAi)
            {
                bool const held = m_dueTurns.back().runBound || (!runFirst && RunReleaseHold::HeldByRun(poolBot));
                bool const tank = held && PlayerbotAI::IsTank(poolBot);
                MeleeFlankProbe::MarkMember(poolBot, held, tank,
                    held && !tank && !PlayerbotAI::IsHeal(poolBot) && !poolAi->IsRanged(poolBot));
            }
            // H0b: the death recap counts only the bots a dungeon run holds.
            if (DeathRecap::On() && poolBot && poolBot->IsInWorld())
                DeathRecap::MarkMember(poolBot,
                    m_dueTurns.back().runBound || (!runFirst && RunReleaseHold::HeldByRun(poolBot)));
        }
    }
    s_townStand.End([this](uint32_t guidLow) -> PlayerbotAI*
    {
        auto const it = m_bots.find(guidLow);
        if (it == m_bots.end() || !it->second.aiAdapter)
            return nullptr;
        // Only while the character is still loaded: the log row reads its name and place.
        PlayerbotAI* const ai = it->second.aiAdapter->GetAI();
        ::Player* const bot = sObjectAccessor.FindPlayerNotInWorld(it->second.record.characterGuid);
        return ai && bot && ai->GetBot() == bot ? ai : nullptr;
    });
    // K-2: the minute line, from this pass.
    if (cellSleepOn)
    {
        std::copy(std::begin(cellSleep), std::end(cellSleep), std::begin(s_cellSleepLast));
        if (!s_cellSleepLineMs || WorldTimer::getMSTimeDiff(s_cellSleepLineMs, turnNowMs) >= 60 * 1000)
        {
            s_cellSleepLineMs = turnNowMs ? turnNowMs : 1;
            TB_LOG_BASIC("TortoiseBots: CellSleep own-cell bots %u | far asleep but awake for: combat %u, group %u, master or hire %u, run %u, guild order %u",
                s_cellSleepLast[0], s_cellSleepLast[1], s_cellSleepLast[2], s_cellSleepLast[3], s_cellSleepLast[4], s_cellSleepLast[5]);
        }
    }
    else
        s_cellSleepLineMs = 0;
    // Continent balance: the counts for the picker, and with the switch on the minute's line (world thread).
    TortoiseBots::WorldBalance::SetCounts(balanceEk, balanceKal);
    if (WorldBalanceOn())
    {
        static uint32_t s_balanceLineMs = 0;  // T4: world-thread (the pool scan)
        if (!s_balanceLineMs || turnNowMs - s_balanceLineMs >= 60 * 1000)
        {
            if (s_balanceLineMs)
                TB_LOG_BASIC("TortoiseBots: %s", TortoiseBots::WorldBalance::TakeLine().c_str());
            s_balanceLineMs = turnNowMs ? turnNowMs : 1;
        }
    }
    // H-2: the refused travel and rpg picks, every 10 minutes (TravelHostileTown.h).
    if (TortoiseBots::TravelHostileTown::On())
    {
        if (!s_h2LineMs)
            s_h2LineMs = turnNowMs ? turnNowMs : 1;
        else if (WorldTimer::getMSTimeDiff(s_h2LineMs, turnNowMs) >= 10 * 60 * 1000)
        {
            s_h2LineMs = turnNowMs ? turnNowMs : 1;
            auto& counts = TortoiseBots::TravelHostileTown::TheCounts();
            uint32_t const travel = counts.travel.exchange(0, std::memory_order_relaxed);
            uint32_t const neutral = counts.neutral.exchange(0, std::memory_order_relaxed);
            uint32_t const rpg = counts.rpg.exchange(0, std::memory_order_relaxed);
            TB_LOG_BASIC("TortoiseBots: travel hostile-town refused travel=%u (neutral=%u of them) rpg=%u mode=%u", travel,
                neutral, rpg, TortoiseBots::TravelHostileTown::Mode());
        }
    }
    // Director phase 0: the census every LivingCensusLogMinutes, all bots in the world (pool, owned, hired) and the
    // real players, read from the positions the server tracks. One pass over m_bots every N minutes.
    if (uint32_t const censusMin = LivingCensusLogMinutes())
    {
        if (!s_censusMs)
            s_censusMs = turnNowMs ? turnNowMs : 1;
        else if (WorldTimer::getMSTimeDiff(s_censusMs, turnNowMs) >= censusMin * 60 * 1000)
        {
            s_censusMs = turnNowMs ? turnNowMs : 1;
            TortoiseBots::Census::Snapshot census;
            for (auto const& botPair : m_bots)
            {
                if (botPair.second.record.lifecycle != BotLifecycle::InWorld)
                    continue;
                ::Player* const bot = sObjectAccessor.FindPlayerNotInWorld(botPair.second.record.characterGuid);
                if (!bot || !bot->IsInWorld())
                    continue;
                census.AddBot(bot->GetCachedZoneId(), bot->GetTeam() == HORDE, bot->GetLevel());
            }
            for (auto const& sessionPair : sWorld.GetAllSessions())
            {
                ::WorldSession* const session = sessionPair.second;
                ::Player* const player = session && session->HasNetworkTransport() ? session->GetPlayer() : nullptr;
                if (player && player->IsInWorld())
                    census.AddPlayer(player->GetName(), player->GetCachedZoneId());
            }
            for (uint32_t i = 0; i < TortoiseBots::TestAnchor::Count(); ++i)
                if (uint32_t const anchorZone = TestAnchorZone(i))
                    census.AddPlayer(AnchorLabel(i), anchorZone);
            // The summary to the server log; every line (summary and zones, ~150 at 2000 bots) to census.log, so the
            // zone lines do not drown the lines the analyst greps there (wow). Each census.log line starts with the time.
            std::vector<std::string> const lines = census.Lines(CensusZoneName);
            TB_LOG_BASIC("TortoiseBots: %s", lines.front().c_str());
            if (!s_censusLogOpen)
                s_censusLogOpen = sPlayerbotAIConfig.openLog("census.log", "a", true);
            if (s_censusLogOpen)
            {
                std::string const stamp = sPlayerbotAIConfig.GetTimestampStr() + " ";
                for (std::string const& line : lines)
                    sPlayerbotAIConfig.log("census.log", (stamp + line).c_str());
            }
            else
                for (size_t i = 1; i < lines.size(); ++i)
                    TB_LOG_BASIC("TortoiseBots: %s", lines[i].c_str());
        }
    }
    // Director phase 1 (AiPlayerbot.LivingWorld): build the zone adjacency (100 travel nodes a pass), then every
    // LivingDirectorSec steer free pool bots from the neighbour zones toward the real players' zones.
    if (LivingDirector().on)
    {
        LivingDirectorConf const& conf = LivingDirector();
        DirectorState& d = s_director;
        if (!d.built)
            DirectorBuildStep();
        else if (!d.lastMs)
            d.lastMs = turnNowMs ? turnNowMs : 1;
        else if (WorldTimer::getMSTimeDiff(d.lastMs, turnNowMs) >= conf.sec * 1000)
        {
            uint32_t const elapsedMs = WorldTimer::getMSTimeDiff(d.lastMs, turnNowMs);
            d.lastMs = turnNowMs ? turnNowMs : 1;
            namespace D = TortoiseBots::Director;
            namespace O = Overrides;
            O::Service& overrides = O::Service::Instance();
            // The real players' open-world zones.
            std::vector<uint32_t> playerZones;
            std::vector<D::NearPlayer> nearPlayers; // N1: the same players, with their positions
            std::vector<TownCrowd::Where> nearWhere; // ... and where they are, for LivingNearTowns
            for (auto const& sessionPair : sWorld.GetAllSessions())
            {
                ::WorldSession* const session = sessionPair.second;
                ::Player* const player = session && session->HasNetworkTransport() ? session->GetPlayer() : nullptr;
                Map* const map = player && player->IsInWorld() ? player->FindMap() : nullptr;
                if (map && !map->Instanceable() && player->GetCachedZoneId())
                {
                    playerZones.push_back(player->GetCachedZoneId());
                    nearPlayers.push_back({player->GetGUIDLow(), player->GetMapId(), player->GetPositionX(),
                        player->GetPositionY(), player->GetCachedZoneId(), 0, player->GetPositionZ()});
                    nearWhere.push_back({player->GetCachedAreaId(), player->GetCachedZoneId(), player->GetMapId(),
                        player->GetPositionX(), player->GetPositionY(), player->IsTaxiFlying()});
                }
            }
            for (uint32_t i = 0; i < TortoiseBots::TestAnchor::Count(); ++i)
                if (uint32_t const anchorZone = TestAnchorZone(i))
                {
                    playerZones.push_back(anchorZone); // a test anchor stands in for a player
                    TortoiseBots::TestAnchor::Spot const& anchor = TortoiseBots::TestAnchor::Get(i);
                    nearPlayers.push_back({TortoiseBots::TestAnchor::DirectorId(i), anchor.map, anchor.x, anchor.y,
                        anchorZone, 0, anchor.z});
                    nearWhere.push_back({TestAnchorArea(i), anchorZone, anchor.map, anchor.x, anchor.y, false});
                }
            float const radiusYd = conf.nearRadiusYd;
            NearStayConf const& nearConf = NearStaySettings(turnNowMs);
            bool const farLod = FarLodOn(turnNowMs);
            d.wakes.clear(); // planned anew below
            for (size_t i = 0; i < nearPlayers.size(); ++i)
                if (!nearWhere[i].flying)
                    nearPlayers[i].openTown = TortoiseBots::OpenTowns::Store::Instance().Of(nearWhere[i].area, nearWhere[i].zone);
            WatchOpenTownLeavers(turnNowMs);
            auto nearPlayerOf = [&nearPlayers](uint32_t guid) -> D::NearPlayer const*
            {
                for (D::NearPlayer const& p : nearPlayers)
                    if (p.guid == guid)
                        return &p;
                return nullptr;
            };
            std::set<uint32_t> const playerSet(playerZones.begin(), playerZones.end());
            // LivingNearSpotRecord: one result for each landing, by travel node (names are not unique).
            auto const noteLanding = [&](uint32_t node, FarPark::SpotRecord::End end, uint32_t walkSec)
            {
                if (nearConf.spotRecord && node < d.flashNames.size() && d.spotRecord.Note(node, end, walkSec, turnNowMs))
                    TB_LOG_BASIC("TortoiseBots: near spot closed node=%u %s name=%s", node, d.spotRecord.Text(node).c_str(),
                        d.flashNames[node].c_str());
            };
            for (uint32_t const node : d.spotRecord.Reopen(turnNowMs))
                TB_LOG_BASIC("TortoiseBots: near spot open again node=%u %s name=%s", node, d.spotRecord.Text(node).c_str(),
                    d.flashNames[node].c_str());
            // Arrived within the first 2 minutes: the landing was good if the bot lives through them.
            for (auto it = d.landings.begin(); it != d.landings.end();)
            {
                ::Player* const bot = sObjectAccessor.FindPlayer(ObjectGuid(HIGHGUID_PLAYER, it->first));
                bool const dead = bot && !bot->IsAlive();
                bool const over = WorldTimer::getMSTimeDiff(it->second.landMs, turnNowMs) >= FarPark::SpotRecord::kDeathMs;
                if (bot && !dead && !over)
                {
                    ++it;
                    continue;
                }
                if (bot) // offline or parked says nothing about the spot
                    noteLanding(it->second.node, dead ? FarPark::SpotRecord::End::Died : FarPark::SpotRecord::End::Arrived,
                        it->second.walkSec);
                it = d.landings.erase(it);
            }
            for (auto it = d.failedWalk.begin(); it != d.failedWalk.end();)
            {
                auto const bot = m_bots.find(*it);
                it = bot == m_bots.end() || bot->second.record.lifecycle != BotLifecycle::InWorld || m_farParked.count(*it) ?
                    d.failedWalk.erase(it) : std::next(it);
            }
            // The trips: arrived, let go, or no longer the director's.
            for (auto it = d.enRoute.begin(); it != d.enRoute.end();)
            {
                ::Player* const bot = sObjectAccessor.FindPlayer(ObjectGuid(HIGHGUID_PLAYER, it->first));
                PlayerbotAI* const ai = bot ? PlayerbotAIStorage::Instance().GetAI(bot) : nullptr;
                ai::TravelTarget* const target = DirectorTravelTarget(ai);
                // N1: a steer to a player arrives within the radius of them; it is let go if they left (logged out,
                // or another map).
                D::NearPlayer const* const nearTo = it->second.toPlayer ? nearPlayerOf(it->second.player) : nullptr;
                bool const nearLost = it->second.toPlayer && bot && (!nearTo || nearTo->map != bot->GetMapId());
                // LivingFarLod: or if they moved on along the same map, which frees the bot and its place in the count.
                bool const playerMoved = nearTo && !nearLost && FarPark::PlayerMoved(farLod,
                    {it->second.point.getMapId(), it->second.point.getX(), it->second.point.getY()},
                    {nearTo->map, nearTo->x, nearTo->y}, radiusYd);
                bool const died = bot && !bot->IsAlive();
                uint32_t const tripMs = it->second.toPlayer && nearConf.tripMs ? nearConf.tripMs : kDirectorTripMs;
                uint32_t const onWayMs = WorldTimer::getMSTimeDiff(it->second.sinceMs, turnNowMs);
                bool const countsAsFailed = FarPark::WalkCountsAsFailed(it->second.toPlayer, nearTo != nullptr, nearLost, playerMoved);
                auto const walkFailed = [&](FarPark::SpotRecord::End end)
                {
                    if (!countsAsFailed)
                        return;
                    d.failedWalk.insert(it->first);
                    if (it->second.landIndex >= 0)
                        noteLanding(static_cast<uint32_t>(it->second.landIndex), end, 0);
                };
                // LivingNearMaxHeight: on the mountain above the city is not at the player. Nor is a bot still
                // in the air (LivingAirArrive), whose route can pass low over them.
                bool const arrivedHere = !it->second.toPlayer ? bot && bot->GetCachedZoneId() == it->second.to :
                    bot && !nearLost && !(it->second.air && bot->IsTaxiFlying()) &&
                        D::Dist2D(bot->GetPositionX(), bot->GetPositionY(), nearTo->x, nearTo->y) <= radiusYd &&
                        FarPark::HeightOk(bot->GetPositionZ(), nearTo->z, nearConf.maxHeightYd);
                // movedYd/leftYd: -1 when the bot is on another map than the steer start / the node.
                auto movedYd = [&]() -> float
                {
                    return bot->GetMapId() == it->second.startMap ? D::Dist2D(bot->GetPositionX(), bot->GetPositionY(),
                        it->second.startX, it->second.startY) : -1.0f;
                };
                auto leftYd = [&]() -> float
                {
                    return bot->GetMapId() == it->second.point.getMapId() ? D::Dist2D(bot->GetPositionX(),
                        bot->GetPositionY(), it->second.point.getX(), it->second.point.getY()) : -1.0f;
                };
                // The director lets its own trip go: no forced target left behind, and the "travel once" it added
                // taken back (a TemporaryTravelDestination never reads IsIn, so CheckStatus never ends the trip).
                // StateGuard: not when a later owner added its own, nor from an errand that found it on the bot.
                auto mayTakeBack = [&]()
                {
                    O::Record current;
                    return !conf.stateGuard || (!DowntimeService::IsDowntimeActive(ai) && O::MayTakeBackTravelOnce(
                        O::Owner::Director, overrides.Find(it->first, current) ? &current : nullptr));
                };
                auto release = [&]()
                {
                    if (DirectorTripIsOurs(target, it->second.point))
                    {
                        MaNGOS::Singleton<ai::TravelMgr>::Instance().SetNullTravelTarget(target);
                        if (conf.stateGuard || farLod)
                            target->SetForced(false); // else the bot stays off the director's free list, and never parks
                    }
                    if (it->second.travelOnce && ai->HasStrategy("travel once", BotState::BOT_STATE_NON_COMBAT) && mayTakeBack())
                        ai->ChangeStrategy("-travel once", BotState::BOT_STATE_NON_COMBAT);
                };
                // Between two maps (a boat, a portal): not offline. The trip waits for the bot, up to its longest time.
                bool const betweenMaps = !bot &&
                    sObjectAccessor.FindPlayerNotInWorld(ObjectGuid(HIGHGUID_PLAYER, it->first)) != nullptr;
                if (betweenMaps && onWayMs < tripMs)
                    ++it;
                else if (!bot || !bot->IsInWorld() || !ai)
                {
                    TB_LOG_DETAIL("TortoiseBots: director trip lost bot=%u why=%s near=%d", it->first,
                        betweenMaps ? "betweenMaps" : "offline", it->second.toPlayer ? 1 : 0);
                    if (betweenMaps)
                        walkFailed(FarPark::SpotRecord::End::Expired);
                    overrides.Release(it->first, O::Owner::Director, O::How::Exit, turnNowMs);
                    it = d.enRoute.erase(it);
                }
                else if (died)
                {
                    // Dead is not there, even within the radius: its ghost may run off, and the count would hold a corpse.
                    TB_LOG_DETAIL("TortoiseBots: director trip lost bot=%s why=died near=%d movedYd=%.0f leftYd=%.0f",
                        bot->GetName(), it->second.toPlayer ? 1 : 0, movedYd(), leftYd());
                    walkFailed(FarPark::SpotRecord::End::Died);
                    release();
                    overrides.Release(it->first, O::Owner::Director, O::How::Exit, turnNowMs);
                    it = d.enRoute.erase(it);
                }
                else if (arrivedHere)
                {
                    // Per trip, so the near acceptance (share arrived within 10 min) reads off the log.
                    TB_LOG_DETAIL("TortoiseBots: director trip arrived bot=%s to=%u near=%d sec=%u movedYd=%.0f",
                        bot->GetName(), it->second.to, it->second.toPlayer ? 1 : 0,
                        onWayMs / 1000, movedYd());
                    if (nearConf.spotRecord && it->second.landIndex >= 0)
                    {
                        uint32_t const node = static_cast<uint32_t>(it->second.landIndex);
                        if (onWayMs >= FarPark::SpotRecord::kDeathMs)
                            noteLanding(node, FarPark::SpotRecord::End::Arrived, onWayMs / 1000);
                        else
                            d.landings[it->first] = {node, it->second.sinceMs, onWayMs / 1000};
                    }
                    auto const woken = d.flashWoken.find(it->first);
                    if (woken != d.flashWoken.end())
                        woken->second.arrived = true;
                    // Before release(): the bot looks for its next goal about two seconds after it.
                    if (it->second.toPlayer && nearTo)
                        MarkNearStay(it->first, nearTo->map, nearTo->x, nearTo->y, it->second.landNode, turnNowMs);
                    release(); // review (coder 2): arrived bots stayed forced and always-active for good
                    overrides.Release(it->first, O::Owner::Director, O::How::Exit, turnNowMs);
                    ++d.arrived;
                    d.watched[it->first] = {it->second.to, turnNowMs ? turnNowMs : 1};
                    it = d.enRoute.erase(it);
                }
                else if (!DirectorTripIsOurs(target, it->second.point))
                {
                    // Someone else's target now (read before anything changes it).
                    std::string const lastAction = ai->LastActionNames();
                    TB_LOG_DETAIL("TortoiseBots: director trip lost bot=%s why=notOurs near=%d forced=%d travelState=%d "
                        "movedYd=%.0f lastAction=%s", bot->GetName(), it->second.toPlayer ? 1 : 0,
                        target && target->IsForced() ? 1 : 0, target ? static_cast<int>(target->GetStatus()) : -1,
                        movedYd(), lastAction.empty() ? "-" : lastAction.c_str());
                    walkFailed(FarPark::SpotRecord::End::Lost);
                    // With nothing else active, take back the "travel once" the steer added (StateGuard: also with
                    // another's target active, as long as that owner did not add its own).
                    if (it->second.travelOnce && target && (conf.stateGuard || !target->IsActive()) &&
                        ai->HasStrategy("travel once", BotState::BOT_STATE_NON_COMBAT) && mayTakeBack())
                        ai->ChangeStrategy("-travel once", BotState::BOT_STATE_NON_COMBAT);
                    overrides.Release(it->first, O::Owner::Director, O::How::Exit, turnNowMs);
                    it = d.enRoute.erase(it);
                }
                else if (nearLost || playerMoved || onWayMs >= tripMs)
                {
                    // leftYd: how far from the node it still was; movedYd: from where the steer started (0: it never
                    // walked). Both read before the release.
                    std::string const lastAction = ai->LastActionNames();
                    TB_LOG_DETAIL("TortoiseBots: director trip expired bot=%s to=%u leftYd=%.0f movedYd=%.0f lost=%d "
                        "%s%slastAction=%s", bot->GetName(), it->second.to, leftYd(), movedYd(), nearLost ? 1 : 0,
                        playerMoved ? "why=playerMoved " : "",
                        !it->second.air ? "" : bot->IsTaxiFlying() ? "air=flying " : "air=down ",
                        lastAction.empty() ? "-" : lastAction.c_str());
                    walkFailed(FarPark::SpotRecord::End::Expired);
                    release();
                    overrides.Release(it->first, O::Owner::Director, nearLost || playerMoved ? O::How::Exit : O::How::Timeout,
                        turnNowMs);
                    ++d.expired;
                    it = d.enRoute.erase(it);
                }
                else
                    ++it;
            }
            // The override records that are over or too old (the director's own trips ended above). Telemetry: the
            // bot keeps what it holds, and then shows as an orphan on the minute line.
            // StateGuard: a pool bot gives back what the owner set first; one that is not free yet keeps its record and
            // is asked again next pass.
            uint64_t const sweepStartUs = conf.stateGuard ? TortoiseBots::HostPerf::NowUs() : 0;
            std::unordered_set<uint32_t> pool;
            if (conf.stateGuard)
            {
                pool.insert(poolGuids.begin(), poolGuids.end());
                d.guard.held = d.guard.idleLeft = 0;
            }
            auto restoreFirst = [&](uint32_t guid, O::Record const& record, O::How how, ::Player* bot, PlayerbotAI* ai) -> bool
            {
                // Player-owned, hired and pinned bots are not the guard's: the record ends as without it.
                if (!conf.stateGuard || !bot || !ai || !pool.count(guid) ||
                    HireLifecycle::Instance().IsHired(bot->GetObjectGuid()) || sRandomBotFacade.IsPinnedBot(guid))
                    return true;
                O::Undo const undo = O::UndoNow(ai, &record, how);
                if (!undo.Any())
                    return true;
                if (!FreeForRestore(bot, ai))
                {
                    if (O::IsHold(record.owner))
                        return true; // an ended hold must not keep the bot: what is left is an orphan, swept once free
                    ++d.guard.held;
                    return false;
                }
                O::Restore(ai, undo);
                ++d.guard.restored;
                TB_LOG_DETAIL("TortoiseBots: state guard bot=%s what=restore owner=%s how=%s travelOnce=%d target=%d flags=%d",
                    bot->GetName(), O::Name(record.owner), O::Name(how), undo.travelOnce ? 1 : 0, undo.target ? 1 : 0,
                    undo.flags ? 1 : 0);
                return true;
            };
            for (auto const& entry : overrides.All())
            {
                auto const it = m_bots.find(entry.first);
                if (it == m_bots.end() || it->second.record.lifecycle != BotLifecycle::InWorld)
                {
                    overrides.Release(entry.first, entry.second.owner, O::How::Exit, turnNowMs);
                    continue;
                }
                ::Player* const bot = sObjectAccessor.FindPlayerNotInWorld(it->second.record.characterGuid);
                PlayerbotAI* const ai = it->second.aiAdapter ? it->second.aiAdapter->GetAI() : nullptr;
                if (!bot || !ai || !bot->IsInWorld())
                    continue; // between two maps: asked again next pass
                if (OverrideIsOver(entry.second, bot, ai, d.enRoute.count(entry.first) != 0))
                {
                    if (restoreFirst(entry.first, entry.second, O::How::Exit, bot, ai))
                        overrides.Release(entry.first, entry.second.owner, O::How::Exit, turnNowMs);
                }
                else if (O::TimedOut(entry.second, turnNowMs) &&
                    restoreFirst(entry.first, entry.second, O::How::Timeout, bot, ai))
                    overrides.Release(entry.first, entry.second.owner, O::How::Timeout, turnNowMs);
            }
            // StateGuard: did the last re-targets work (a goal or a move within a minute)? Whoever owns the bot by now.
            if (conf.stateGuard)
                for (auto& entry : d.retargets)
                {
                    if (!entry.second.pending)
                        continue;
                    ::Player* const bot = sObjectAccessor.FindPlayer(ObjectGuid(HIGHGUID_PLAYER, entry.first));
                    ai::TravelTarget* const target = bot ?
                        DirectorTravelTarget(PlayerbotAIStorage::Instance().GetAI(bot)) : nullptr;
                    // Off the world: the place it left, so only the time settles it.
                    if (O::RetargetWorked(entry.second, turnNowMs, target && target->IsActive(),
                        bot ? bot->GetMapId() : entry.second.map, bot ? bot->GetPositionX() : entry.second.x,
                        bot ? bot->GetPositionY() : entry.second.y))
                    {
                        ++d.guard.retargetOk;
                        TB_LOG_DETAIL("TortoiseBots: state guard bot=%u what=retargetOk target=%d try=%u", entry.first,
                            target && target->IsActive() ? 1 : 0, entry.second.count);
                    }
                }
            // ... what no owner answers for, and (S2) the bots with no override, no goal and no move tried. The cheap
            // tests come first: most bots hold nothing and have a goal.
            for (uint32_t guidLow : pool)
            {
                auto const it = m_bots.find(guidLow);
                if (it == m_bots.end() || it->second.record.lifecycle != BotLifecycle::InWorld || !it->second.aiAdapter)
                    continue;
                PlayerbotAI* const ai = it->second.aiAdapter->GetAI();
                if (!ai)
                    continue;
                O::Held const held = OverrideHeld(ai);
                if (!held.travelOnce && !held.forced && (held.active || !HasNoGoal(ai)))
                    continue;
                ::Player* const bot = sObjectAccessor.FindPlayerNotInWorld(it->second.record.characterGuid);
                if (!bot || !bot->IsInWorld())
                    continue;
                O::Record record;
                bool const owned = overrides.Find(guidLow, record);
                if (held.travelOnce || held.forced)
                {
                    O::Undo undo;
                    if (!owned)
                        undo = O::UndoNow(ai, nullptr, O::How::Exit);
                    else
                        undo.travelOnce = O::OrphanTravelOnce(held, &record); // the target is the owner's
                    if (!undo.Any() || DowntimeService::IsDowntimeActive(ai)) // an errand sets both, and ends them itself
                        continue;
                    if (!FreeForRestore(bot, ai))
                    {
                        ++d.guard.held;
                        continue;
                    }
                    O::Restore(ai, undo);
                    bool const leftover = !undo.travelOnce && !undo.target; // only the flag, on a target already let go
                    ++(leftover ? d.guard.leftovers : d.guard.orphans);
                    TB_LOG_DETAIL("TortoiseBots: state guard bot=%s what=%s owner=%s travelOnce=%d target=%d flags=%d",
                        bot->GetName(), leftover ? "leftover" : "orphan", owned ? O::Name(record.owner) : "none",
                        undo.travelOnce ? 1 : 0, undo.target ? 1 : 0, undo.flags ? 1 : 0);
                    continue;
                }
                if (owned || m_parked.count(guidLow))
                    continue;
                uint32_t const idleSec = IdleSeconds(ai);
                if (!idleSec || !FreeForRestore(bot, ai))
                    continue;
                auto const former = d.retargets.find(guidLow);
                if (former != d.retargets.end() && O::RetargetTooSoon(former->second, turnNowMs))
                    continue;
                // Searched again and again for nothing, or nothing to open: "move stuck" may have it.
                uint32_t const opened = former != d.retargets.end() && O::RetargetsUsedUp(former->second, turnNowMs) ?
                    0 : OpenTravelSearches(ai);
                if (!opened)
                {
                    ++d.guard.idleLeft;
                    continue;
                }
                O::Retarget& retarget = d.retargets[guidLow];
                O::CountRetarget(retarget, turnNowMs, bot->GetMapId(), bot->GetPositionX(), bot->GetPositionY());
                ++d.guard.retargeted;
                TB_LOG_DETAIL("TortoiseBots: state guard bot=%s what=retarget idleSec=%u parksOpened=%u try=%u", bot->GetName(),
                    idleSec, opened, retarget.count);
            }
            if (conf.stateGuard)
                d.guard.Swept(TortoiseBots::HostPerf::NowUs() - sweepStartUs);
            // Arrivals watched for kWatchMs: left the zone (or the world) before, or stayed (phase 1b gate).
            for (auto it = d.watched.begin(); it != d.watched.end();)
            {
                ::Player* const bot = sObjectAccessor.FindPlayer(ObjectGuid(HIGHGUID_PLAYER, it->first));
                if (!bot || !bot->IsInWorld() || d.enRoute.count(it->first))
                    it = d.watched.erase(it); // logged out, or steered again: neither
                else if (bot->GetCachedZoneId() != it->second.first)
                {
                    ++d.left;
                    it = d.watched.erase(it);
                }
                else if (WorldTimer::getMSTimeDiff(it->second.second, turnNowMs) >= TortoiseBots::Director::kWatchMs)
                {
                    ++d.stayed;
                    it = d.watched.erase(it);
                }
                else
                    ++it;
            }
            // Bots per zone (every bot in the world; a bot on its way counts in the zone it goes to).
            std::map<uint32_t, uint32_t> have;
            std::vector<uint32_t> nearCount(nearPlayers.size(), 0), nearHorde(nearPlayers.size(), 0);
            std::vector<bool> nearFull(nearPlayers.size(), false);
            for (auto const& botPair : m_bots)
            {
                if (botPair.second.record.lifecycle != BotLifecycle::InWorld)
                    continue;
                ::Player* const bot = sObjectAccessor.FindPlayerNotInWorld(botPair.second.record.characterGuid);
                if (!bot || !bot->IsInWorld())
                    continue;
                // In the world with a Parked lease and no mark: a park that ended without its release.
                if (!m_farParked.count(botPair.first) &&
                    BotActivityLeaseManager::Instance().GetActivity(botPair.first) == BotActivity::Parked)
                {
                    BotActivityLeaseManager::Instance().Release(botPair.first, BotActivity::Parked);
                    ++d.flash.orphans;
                }
                auto const trip = d.enRoute.find(botPair.first);
                ++have[trip != d.enRoute.end() ? trip->second.to : bot->GetCachedZoneId()];
                // A commanded group (dungeon runner, hired party) is an override with the run's own hold as its end.
                O::Record record;
                if ((BotCommands::KeepsRunGroup(bot) || RunReleaseHold::HeldByRun(bot)) &&
                    (!overrides.Find(botPair.first, record) || !O::IsHold(record.owner)) &&
                    overrides.Register(botPair.first, bot->GetName(), O::Owner::Cmd, "run", turnNowMs, 0))
                {
                    // StateGuard: the former owner's.
                    if (PlayerbotAI* const ai = botPair.second.aiAdapter ? botPair.second.aiAdapter->GetAI() : nullptr)
                        ai->ChangeStrategy("-travel once", BotState::BOT_STATE_NON_COMBAT);
                }
                // N1: near count, 2D on the player's map (every bot in the world, as the zone count). One on
                // its way in by gryphon (LivingAirArrive) is counted by its trip, if by anything, until it is down.
                bool const inAir = bot->IsTaxiFlying() && d.airFlights.count(botPair.first);
                for (size_t i = 0; !inAir && i < nearPlayers.size(); ++i)
                    if (bot->GetMapId() == nearPlayers[i].map && D::Dist2D(bot->GetPositionX(), bot->GetPositionY(),
                        nearPlayers[i].x, nearPlayers[i].y) <= radiusYd)
                    {
                        ++nearCount[i];
                        nearHorde[i] += bot->GetTeam() == HORDE;
                    }
            }
            // LivingNearTowns: the town that counts for each player. One who logged out loses his hold.
            for (auto it = d.townOf.begin(); it != d.townOf.end();)
                it = nearConf.towns.on && nearPlayerOf(it->first) ? std::next(it) : d.townOf.erase(it);
            std::vector<TownCrowd::Answer> townNow(nearPlayers.size()); // filled by townBand
            auto const townBand = [&](size_t i) -> D::NearBand
            {
                uint32_t const guid = nearPlayers[i].guid;
                if (TortoiseBots::TestAnchor::IsAnchorId(guid))
                {
                    TownCrowd::Hold none; // an anchor hops, it does not walk out of a town
                    townNow[i] = TownCrowd::TownFor(nearConf.towns, nearWhere[i], none, 0.0f);
                    return nearConf.townAnchors.Has(ReadAnchors().anchors[TortoiseBots::TestAnchor::IndexOf(guid)].name) ?
                        townNow[i].Band(nearConf.nearBand) : nearConf.nearBand;
                }
                DirectorState::TownOf& his = d.townOf[guid];
                TownCrowd::Answer const answer = townNow[i] =
                    TownCrowd::TownFor(nearConf.towns, nearWhere[i], his.hold, nearConf.townHoldYd);
                std::string const now = TownCrowd::TownLine(guid, 0, answer, nearConf.nearBand); // his area alone is no change
                if (now != his.said && (answer.town || !his.said.empty()))
                    TB_LOG_BASIC("TortoiseBots: %s",
                        TownCrowd::TownLine(guid, nearWhere[i].area, answer, nearConf.nearBand).c_str());
                his.said = now;
                return answer.Band(nearConf.nearBand);
            };
            // Near demand: min - near - (steers on their way to that player); none at or above max. A listed town has a
            // multiplier (LivingNearTowns); with no list a capital may have a band of its own (LivingNearCityMin).
            d.lastNear.clear();
            bool anyNearShort = false;
            for (size_t i = 0; i < nearPlayers.size(); ++i)
            {
                uint32_t enRouteNear = 0;
                for (auto const& trip : d.enRoute)
                    if (trip.second.toPlayer && trip.second.player == nearPlayers[i].guid)
                        ++enRouteNear;
                D::NearBand const band = nearConf.towns.on ? townBand(i) : D::BandFor(nearPlayers[i].zone,
                    IsCapitalZone(nearPlayers[i].zone), nearConf.nearBand, nearConf.cityCrowd);
                nearPlayers[i].ofMin = nearConf.towns.on ? band.min : 0;
                nearPlayers[i].shortBy = D::NearShort(nearCount[i], enRouteNear, band);
                anyNearShort = anyNearShort || nearPlayers[i].shortBy;
                nearFull[i] = nearCount[i] + enRouteNear >= band.max;
                d.lastNear.push_back({nearPlayers[i].guid, nearCount[i], band, nearHorde[i]});
                nearPlayers[i].wish = TownCrowd::WishFor(nearConf.neutralSplit, nearConf.towns.on, townNow[i],
                    DirectorOwnLand(nearPlayers[i]));
            }
            if (farLod)
            {
                FarPark::AnchorYields(nearPlayers);
                anyNearShort = std::any_of(nearPlayers.begin(), nearPlayers.end(),
                    [](D::NearPlayer const& p) { return p.shortBy != 0; });
            }
            d.tosses.Fill(nearPlayers, [] { return urand(0, 99); }); // LivingNearNeutralSplit: whose bots come next
            // LivingFarLod: no zone steering; far bots are on paper, and the budget is for the players' own rings.
            std::map<uint32_t, uint32_t> const demand = farLod ? std::map<uint32_t, uint32_t>() :
                D::Demand(playerZones, d.adjacency, D::Targets{conf.zoneTarget, conf.neighbourTarget});
            uint32_t const budget = D::TakeBudget(d.credit, nearConf.movesPerSec, elapsedMs,
                nearConf.movesPerSec * conf.sec * 2.0);
            if (anyNearShort && !budget)
                for (D::NearPlayer const& p : nearPlayers)
                    if (p.shortBy)
                    {
                        ++d.donors[{p.guid, p.zone}].noBudget;
                        if (TortoiseBots::TestAnchor::IsAnchorId(p.guid))
                            ++d.anchorTally[TortoiseBots::TestAnchor::IndexOf(p.guid)].noBudget;
                    }
            if ((!demand.empty() || anyNearShort) && budget)
            {
                // Free: a pool bot alive in the open world, out of combat, ungrouped, not hired, pinned, on a run,
                // in a lease other than idle/grinding or in downtime, on its own travel (no forced or conditioned
                // target: guild orders, errands and tests keep theirs), and not already on a trip.
                // N1 widens the list to every map the players are on (bots in a player's zone too); the zone plan
                // keeps phase 1's own (a neighbour zone of the adjacency, no player zone).
                std::vector<D::FreeBot> free;
                std::vector<D::NearBot> nearFree;
                std::vector<FarPark::Donor> parkedDonors; // LivingFarLod
                // Log only: the check each bot fails, per short player (PlanNear counts on from nearFree).
                std::vector<D::DonorTally> tallies(nearPlayers.size());
                for (size_t i = 0; i < nearPlayers.size(); ++i)
                    tallies[i].bySide = d.guardYd > 0.0f || nearPlayers[i].wish.rule != D::SideWish::Rule::None;
                auto countAll = [&](D::DonorCheck check)
                {
                    for (size_t i = 0; i < nearPlayers.size(); ++i)
                        if (nearPlayers[i].shortBy)
                            tallies[i].Add(check);
                };
                auto countOnMap = [&](uint32_t map, D::DonorCheck check)
                {
                    for (size_t i = 0; i < nearPlayers.size(); ++i)
                        if (nearPlayers[i].shortBy && nearPlayers[i].map == map)
                            tallies[i].Add(check);
                };
                for (uint32_t guidLow : poolGuids)
                {
                    auto const it = m_bots.find(guidLow);
                    if (it == m_bots.end() || it->second.record.lifecycle != BotLifecycle::InWorld)
                    {
                        countAll(D::DonorOffworld);
                        continue;
                    }
                    auto const farParked = m_farParked.find(guidLow);
                    if (farParked != m_farParked.end())
                    {
                        countAll(D::DonorParked); // not steered, but it can be woken (PlanWakes below)
                        ::Player* const paperBot = sObjectAccessor.FindPlayerNotInWorld(it->second.record.characterGuid);
                        if (farLod && paperBot && !paperBot->IsInWorld())
                            parkedDonors.push_back({guidLow, paperBot->GetLevel(), paperBot->GetTeam() == HORDE,
                                WorldTimer::getMSTimeDiff(farParked->second.sinceMs, turnNowMs)});
                        continue;
                    }
                    if (d.enRoute.count(guidLow))
                    {
                        countAll(D::DonorEnRoute);
                        continue;
                    }
                    ::Player* const bot = sObjectAccessor.FindPlayerNotInWorld(it->second.record.characterGuid);
                    PlayerbotAI* const ai = it->second.aiAdapter ? it->second.aiAdapter->GetAI() : nullptr;
                    if (!bot || !ai || !bot->IsInWorld())
                    {
                        countAll(D::DonorOffworld);
                        continue;
                    }
                    if (!bot->IsAlive() || bot->IsInCombat() || bot->IsTaxiFlying() || bot->IsBeingTeleported() ||
                        bot->GetGroup())
                    {
                        countAll(D::DonorState);
                        continue;
                    }
                    Map* const map = bot->FindMap();
                    uint32_t const zone = bot->GetCachedZoneId();
                    if (!map || map->Instanceable() || !zone)
                    {
                        countAll(D::DonorMap);
                        continue;
                    }
                    for (size_t i = 0; i < nearPlayers.size(); ++i)
                        if (nearPlayers[i].shortBy && nearPlayers[i].map != bot->GetMapId())
                            tallies[i].Add(D::DonorMap);
                    bool const zoneDonor = !playerSet.count(zone) && d.adjacency.count(zone);
                    bool const nearDonor = anyNearShort && std::any_of(nearPlayers.begin(), nearPlayers.end(),
                        [bot](D::NearPlayer const& p) { return p.shortBy && p.map == bot->GetMapId(); });
                    if (!zoneDonor && !nearDonor)
                        continue;
                    if (HireLifecycle::Instance().IsHired(bot->GetObjectGuid()) || sRandomBotFacade.IsPinnedBot(guidLow) ||
                        !BotActivityLeaseManager::Instance().IsAvailableForBackground(guidLow) ||
                        RunReleaseHold::HeldByRun(bot) || BotCommands::KeepsRunGroup(bot))
                    {
                        countOnMap(bot->GetMapId(), D::DonorLease);
                        continue;
                    }
                    if (!ai->HasStrategy("travel", BotState::BOT_STATE_NON_COMBAT) || DowntimeService::IsDowntimeActive(ai))
                    {
                        countOnMap(bot->GetMapId(), D::DonorRoutine);
                        continue;
                    }
                    ai::TravelTarget* const target = DirectorTravelTarget(ai);
                    if (!target || target->IsForced() || !target->GetConditions().empty())
                    {
                        countOnMap(bot->GetMapId(), D::DonorTarget);
                        continue;
                    }
                    // A bot on a near stay is not sent to another zone (LivingNearStay).
                    NearStay::Mark stay;
                    if (zoneDonor && !NearStay::Service::Instance().FindLimit(guidLow, stay))
                        free.push_back({guidLow, zone, bot->GetLevel(), bot->GetTeam() == HORDE});
                    if (nearDonor)
                        nearFree.push_back({guidLow, bot->GetMapId(), bot->GetPositionX(), bot->GetPositionY(),
                            bot->GetLevel(), bot->GetTeam() == HORDE});
                }
                // Hand a bot a forced trip to point (SetTarget owns a temporary destination from here).
                auto steer = [&](uint32_t guid, ai::WorldPosition const& point, DirectorEnRoute const& trip) -> ::Player*
                {
                    auto const it = m_bots.find(guid);
                    if (it == m_bots.end())
                        return nullptr;
                    return DirectorSteer(sObjectAccessor.FindPlayerNotInWorld(it->second.record.characterGuid),
                        it->second.aiAdapter ? it->second.aiAdapter->GetAI() : nullptr, guid, point, trip);
                };
                // N1 first in the budget: free bots on the player's map, nearest first, to one of the 3 travel nodes
                // nearest the player within the radius (at random, against ganging; none: the nearest node).
                std::set<uint32_t> nearUsed;
                uint32_t nearSteered = 0, wakesPlanned = 0;
                std::vector<uint32_t> steeredOf(nearPlayers.size(), 0), wakesOf(nearPlayers.size(), 0);
                std::vector<std::array<uint32_t, 2>> walkersLeft(nearPlayers.size(), {0, 0}); // Alliance, Horde
                if (anyNearShort)
                {
                    // Per player: the nodes on its map and each side's pick near it, built once (the pick is the same p).
                    struct SteerGoals
                    {
                        std::vector<std::pair<ai::WorldPosition const*, std::string const*>> nodes;
                        std::vector<size_t> pick[2]; // Alliance, Horde: the same unless LivingNearGuardYd closes some
                        bool any = false;            // a goal for some bot, guards or not
                    };
                    std::map<size_t, SteerGoals> goalsOf;
                    auto const steerGoals = [&](size_t playerIndex) -> SteerGoals const&
                    {
                        auto const known = goalsOf.find(playerIndex);
                        if (known != goalsOf.end())
                            return known->second;
                        SteerGoals& goals = goalsOf[playerIndex];
                        D::NearPlayer const& p = nearPlayers[playerIndex];
                        std::vector<std::pair<float, float>> xy;
                        std::vector<bool> closed[2];
                        for (auto const& zoneKv : d.zones)
                            for (size_t i = 0; i < zoneKv.second.points.size(); ++i)
                            {
                                ai::WorldPosition const& at = zoneKv.second.points[i];
                                if (at.getMapId() != p.map || !FarPark::HeightOk(at.getZ(), p.z, nearConf.maxHeightYd))
                                    continue;
                                FarPark::Node const& node = d.flashNodes[zoneKv.second.index[i]];
                                goals.nodes.emplace_back(&at, &zoneKv.second.names[i]);
                                xy.emplace_back(at.getX(), at.getY());
                                closed[0].push_back(node.closedA);
                                closed[1].push_back(node.closedH);
                            }
                        for (size_t side = 0; side < 2; ++side)
                            goals.pick[side] = D::NearOpenNodes(xy, closed[side], p.x, p.y, radiusYd, !farLod);
                        goals.any = !D::NearNodes(xy, p.x, p.y, radiusYd, !farLod).empty();
                        return goals;
                    };
                    // LivingNearGuardYd: a side whose goals there are all closed sends nobody. No goal for anyone is noGoal, below.
                    auto const sideOk = [&](size_t playerIndex, bool horde)
                    {
                        if (d.guardYd <= 0.0f)
                            return true;
                        SteerGoals const& goals = steerGoals(playerIndex);
                        return !goals.any || !goals.pick[horde ? 1 : 0].empty();
                    };
                    // ... and a walking bot goes only where the straight way there is clear of them too: (player, bot) -> its goals.
                    std::map<std::pair<size_t, uint32_t>, std::vector<size_t>> clearGoals;
                    auto const wayOk = [&](size_t playerIndex, D::NearBot const& bot)
                    {
                        if (d.guardYd <= 0.0f)
                            return true;
                        SteerGoals const& goals = steerGoals(playerIndex);
                        std::vector<size_t>& clear = clearGoals[{playerIndex, bot.guid}];
                        for (size_t const goal : goals.pick[bot.horde ? 1 : 0])
                        {
                            ai::WorldPosition const& at = *goals.nodes[goal].first;
                            if (!GuardsOnWay(bot.map, D::WaySamples({{bot.x, bot.y}, {at.getX(), at.getY()}}, kWalkSampleYd),
                                bot.horde, d.guardYd))
                                clear.push_back(goal);
                        }
                        return !goals.any || !clear.empty();
                    };
                    // LivingNearNeutralSplit: walking bots of the other side wait while a parked one of the wanted side fits,
                    // but not where none could land the last time.
                    auto const otherOk = [&](size_t playerIndex, bool wantedHorde)
                    {
                        return !farLod || !sideOk(playerIndex, wantedHorde) || d.noLanding.Holds(nearPlayers[playerIndex]) ||
                            std::none_of(parkedDonors.begin(), parkedDonors.end(), [&](FarPark::Donor const& donor)
                                { return donor.horde == wantedHorde &&
                                    DirectorNearFits(nearPlayers[playerIndex], donor.level, donor.horde); });
                    };
                    auto const fitCheck = [farLod](D::NearPlayer const& p, uint32_t level, bool horde)
                    {
                        return farLod ? DirectorNearFitCheck(p, level, horde) :
                            DirectorFitCheck(p.zone, level, horde, p.openTown != 0);
                    };
                    std::vector<D::NearMove> const nearMoves = D::PlanNear(nearPlayers, nearFree, radiusYd,
                        [&fitCheck](D::NearPlayer const& p, uint32_t level, bool horde)
                            { return fitCheck(p, level, horde) == D::DonorOk; }, budget, conf.nearPullMaxYd, &tallies,
                        fitCheck, sideOk, wayOk, otherOk, &walkersLeft);
                    for (D::NearMove const& move : nearMoves)
                    {
                        D::NearPlayer const& p = nearPlayers[move.playerIndex];
                        SteerGoals const& goals = steerGoals(move.playerIndex);
                        std::vector<size_t> const& pick = d.guardYd > 0.0f ? clearGoals[{move.playerIndex, move.guid}] :
                            goals.pick[move.horde ? 1 : 0];
                        if (pick.empty())
                        {
                            D::WalkFailed(walkersLeft); // the parked ones need not wait
                            tallies[move.playerIndex].Recount(D::DonorOk, D::DonorNoGoal);
                            continue;
                        }
                        auto const& node = goals.nodes[pick[urand(0, static_cast<uint32>(pick.size() - 1))]];
                        ai::WorldPosition const point = *node.first;
                        DirectorEnRoute trip{p.zone, turnNowMs ? turnNowMs : 1, point};
                        trip.toPlayer = true;
                        trip.player = p.guid;
                        ::Player* const bot = steer(move.guid, point, trip);
                        if (!bot)
                        {
                            D::WalkFailed(walkersLeft);
                            tallies[move.playerIndex].Recount(D::DonorOk, D::DonorSteerNull);
                            continue;
                        }
                        nearUsed.insert(move.guid);
                        ++nearSteered;
                        ++steeredOf[move.playerIndex];
                        d.tosses.Came(p.guid, move.toss, move.horde);
                        ++d.steerNear;
                        TB_LOG_DETAIL("TortoiseBots: director steer-near bot=%s player=%u fromYd=%.0f toNode=%s map=%u "
                            "nodeYd=%.0f (%.0f %.0f)", bot->GetName(), p.guid, move.fromYd, node.second->c_str(),
                            point.getMapId(), D::Dist2D(point.getX(), point.getY(), p.x, p.y), point.getX(), point.getY());
                    }
                }
                // LivingFarLod: parked bots for what the lit ones in walking range left short; FarParkTick wakes them.
                if (farLod)
                    d.flash.donors = static_cast<uint32_t>(parkedDonors.size());
                std::vector<D::NearPlayer> rest = nearPlayers;
                for (size_t i = 0; i < rest.size(); ++i)
                {
                    rest[i].shortBy -= std::min(rest[i].shortBy, steeredOf[i]);
                    rest[i].wish.tosses = d.tosses.Open(rest[i].guid);
                }
                FarPark::WakePlan plan;
                if (farLod && !parkedDonors.empty() && nearSteered < budget)
                {
                    std::vector<FarPark::Viewer> const viewers = FlashViewers();
                    // Each player's goals and hidden spots, by side. LivingNearGuardYd 0: one search for both sides, as before.
                    std::map<std::pair<size_t, FarPark::Side>, FarPark::SideView> viewOf;
                    auto const sideOf = [&](FarPark::Donor const& donor)
                        { return d.guardYd > 0.0f ? FarPark::SideOf(donor.horde) : FarPark::Side::Any; };
                    // LivingEmptyTown: a town with a goal but no normal spot, asked once a pass.
                    struct EmptyAsk
                    {
                        std::map<FarPark::Side, EmptyTown::Town> towns;
                        bool refused[2] = {false, false}; // counted already: Alliance, Horde
                        int route[2] = {-1, -1};          // a gryphon route out of view: -1 not asked
                        EmptyTown::Answers answers;       // one a side and level; LivingAirPct and the gap still decide on Air
                    };
                    std::map<size_t, EmptyAsk> emptyOf;
                    auto const emptySpotFor = [&](size_t playerIndex, FarPark::Donor const& donor,
                        std::vector<uint32_t> const& goals) -> int
                    {
                        D::NearPlayer const& p = rest[playerIndex];
                        auto found = emptyOf.find(playerIndex);
                        if (found == emptyOf.end())
                        {
                            found = emptyOf.emplace(playerIndex, EmptyAsk()).first;
                            if (nearConf.spots.on) // lists the town: otherwise its extra points are never looked for
                                ArrivalPlaceFor(p, nearConf.spots, turnNowMs);
                        }
                        EmptyAsk& ask = found->second;
                        auto town = ask.towns.find(sideOf(donor));
                        if (town == ask.towns.end())
                            town = ask.towns.emplace(sideOf(donor), EmptyTown::Look(d.flashNodes, goals, viewers, p.map,
                                p.x, p.y, p.z, conf.hiddenYd, nearConf.sightYd, nearConf.maxHeightYd, nearConf.empty,
                                nearConf.tripMs, nearConf.spots.on, nearConf.spotRecord ? &d.spotRecord : nullptr,
                                sideOf(donor))).first;
                        size_t const side = donor.horde ? 1 : 0;
                        auto const spotOk = [&](uint32_t zone, float x, float y)
                            { return FlashSpotZoneOk(zone, x, y, donor.level, donor.horde, p); };
                        auto const placeOk = [&](FarPark::Node const& n) { return spotOk(n.zone, n.x, n.y); };
                        bool const paused =
                            d.emptyPauses.Paused(p.guid, donor.horde, p.map, p.x, p.y, turnNowMs, nearConf.empty.retryMs);
                        auto const airOk = [&]()
                        {
                            if (!nearConf.air.on)
                                return false;
                            AirArrive::Hub* const hub =
                                AirArrive::HubNear(d.airHubs, nearConf.air, donor.horde, p.map, p.x, p.y);
                            if (!hub || !spotOk(hub->zone, hub->at.x, hub->at.y))
                                return false;
                            if (ask.route[side] < 0)
                                ask.route[side] = AirArrive::PickRoute(*hub, nearConf.air, donor.horde, viewers, conf.hiddenYd,
                                    turnNowMs, 0).route ? 1 : 0;
                            return ask.route[side] == 1;
                        };
                        EmptyTown::Via const via = ask.answers.For(donor.horde, donor.level, [&]()
                        {
                            return EmptyTown::ViaFor(town->second, d.flashNodes, placeOk,
                                LanderOf(donor.level, donor.horde, nearConf), paused, airOk);
                        });
                        if (via != EmptyTown::Via::None)
                            return 1;
                        if (paused || ask.refused[side])
                            return -2;
                        ask.refused[side] = true;
                        if (TestAnchor::IsAnchorId(p.guid))
                            ++d.anchorTally[TestAnchor::IndexOf(p.guid)].viaNone;
                        return 0;
                    };
                    // A normal spot depends on the player, the side and the level only: looked for once a pass, not once a bot.
                    std::map<std::tuple<size_t, bool, uint32_t>, std::pair<int, D::Refusal>> normalSpot;
                    auto const spotFor = [&](size_t playerIndex, FarPark::Donor const& donor) -> int
                    {
                        D::NearPlayer const& p = rest[playerIndex];
                        auto found = viewOf.find({playerIndex, sideOf(donor)});
                        if (found == viewOf.end())
                            found = viewOf.emplace(std::make_pair(playerIndex, sideOf(donor)), FarPark::ViewFor(d.flashNodes,
                                viewers, p.map, p.x, p.y, p.z, radiusYd, conf.hiddenYd, nearConf.maxHeightYd, sideOf(donor))).first;
                        FarPark::SideView const& view = found->second;
                        int answer = 0;
                        D::Refusal why = D::RefusedSpot; // log only
                        if (view.goals.empty())
                            answer = view.guarded ? -2 : -1; // guards: the other side's bots behind this one may still come
                        else if (nearConf.empty.on && view.spots.empty())
                            answer = emptySpotFor(playerIndex, donor, view.goals);
                        else
                        {
                            auto const [known, first] = normalSpot.try_emplace(
                                std::make_tuple(playerIndex, donor.horde, donor.level), 0, D::RefusedSpot);
                            if (first)
                            {
                                FarPark::Lander const lander = LanderOf(donor.level, donor.horde, nearConf);
                                auto const placeOk = [&](FarPark::Node const& n)
                                    { return FlashSpotZoneOk(n.zone, n.x, n.y, donor.level, donor.horde, p); };
                                auto const spotUnder = [&](FarPark::Lander const& who)
                                    { return FarPark::PickSpot(view.spots, d.flashNodes, placeOk, 0, who) != nullptr; };
                                known->second.first = spotUnder(lander) ? 1 : 0;
                                // An elite reaches all of them: the bot may still come to an extra point or by gryphon. The
                                // landing looks for one, and this side pauses here when it finds none.
                                if (!known->second.first && (nearConf.spots.on || nearConf.air.on) &&
                                    FarPark::OnlyEliteShuts(view.spots, d.flashNodes, placeOk, lander, conf.hiddenYd))
                                {
                                    if (nearConf.spots.on) // lists the town: otherwise its extra points are never looked for
                                        ArrivalPlaceFor(p, nearConf.spots, turnNowMs);
                                    known->second.first = d.elitePauses.Paused(p.guid, donor.horde, p.map, p.x, p.y, turnNowMs,
                                        nearConf.empty.retryMs) ? 0 : 1;
                                }
                                if (!known->second.first && nearConf.dangerLevels && tallies[playerIndex].bySide && spotUnder({}))
                                    known->second.second = D::RefusedDanger;
                            }
                            answer = known->second.first;
                            why = known->second.second;
                        }
                        if (answer != 1 && answer != -1)
                            tallies[playerIndex].Refuse(donor.horde, view.guarded ? D::RefusedGuards : why);
                        return answer;
                    };
                    auto const unfit = [&](size_t playerIndex, FarPark::Donor const& donor)
                    {
                        if (tallies[playerIndex].bySide)
                            tallies[playerIndex].Refuse(donor.horde,
                                D::RefusalOf(DirectorNearFitCheck(rest[playerIndex], donor.level, donor.horde)));
                    };
                    plan = FarPark::PlanWakes(rest, parkedDonors, DirectorNearFits, spotFor, budget - nearSteered,
                        ArrivalWakeRoom(rest, nearConf.spots, conf.sec * 1000), unfit,
                        [&walkersLeft](size_t playerIndex, bool horde) { return walkersLeft[playerIndex][horde ? 1 : 0] != 0; });
                    d.flash.noGoal += plan.noGoal;
                    d.flash.noSpot += plan.noSpot;
                    for (FarPark::WakeMove const& wake : plan.moves)
                    {
                        d.wakes.push_back({wake.guid, rest[wake.playerIndex].guid, wake.horde, wake.toss});
                        ++wakesOf[wake.playerIndex];
                        ++wakesPlanned;
                    }
                }
                d.noLanding.Judge(rest, plan);
                for (size_t i = 0; i < nearPlayers.size(); ++i)
                    if (TortoiseBots::TestAnchor::IsAnchorId(nearPlayers[i].guid) && TortoiseBots::TestAnchor::Starved(
                        nearPlayers[i].shortBy, steeredOf[i] + wakesOf[i], nearSteered + wakesPlanned, budget))
                        ++d.anchorTally[TortoiseBots::TestAnchor::IndexOf(nearPlayers[i].guid)].starved;
                for (size_t i = 0; i < nearPlayers.size(); ++i)
                    if (nearPlayers[i].shortBy)
                    {
                        ++tallies[i].passes;
                        d.donors[{nearPlayers[i].guid, nearPlayers[i].zone}].Merge(tallies[i]);
                    }
                // Phase 1's zone plan with what is left: no bot twice, and no node in reach of a player at max.
                if (!nearUsed.empty())
                    free.erase(std::remove_if(free.begin(), free.end(),
                        [&nearUsed](D::FreeBot const& b) { return nearUsed.count(b.guid) != 0; }), free.end());
                std::vector<D::Move> const moves = demand.empty() || nearSteered >= budget ? std::vector<D::Move>() :
                    D::Plan(demand, playerSet, have, free, d.adjacency, DirectorFits, budget - nearSteered);
                for (D::Move const& move : moves)
                {
                    auto const it = m_bots.find(move.guid);
                    ::Player* const bot = it != m_bots.end() ? sObjectAccessor.FindPlayerNotInWorld(it->second.record.characterGuid) : nullptr;
                    PlayerbotAI* const ai = it != m_bots.end() && it->second.aiAdapter ? it->second.aiAdapter->GetAI() : nullptr;
                    ai::TravelTarget* const target = DirectorTravelTarget(ai);
                    auto const zoneIt = d.zones.find(move.to);
                    if (!bot || !target || zoneIt == d.zones.end())
                        continue;
                    // A travel node of the zone on the bot's map (walk links keep neighbours on one map).
                    std::vector<ai::WorldPosition const*> points;
                    FarPark::Side const side = FarPark::SideOf(bot->GetTeam() == HORDE);
                    for (size_t n = 0; n < zoneIt->second.points.size(); ++n)
                    {
                        ai::WorldPosition const& p = zoneIt->second.points[n];
                        if (p.getMapId() != bot->GetMapId() ||
                            FarPark::Closed(d.flashNodes[zoneIt->second.index[n]], side)) // LivingNearGuardYd
                            continue;
                        bool inFullReach = false; // N1: never pull a player over LivingNearMax
                        for (size_t i = 0; i < nearPlayers.size() && !inFullReach; ++i)
                            inFullReach = nearFull[i] && nearPlayers[i].map == p.getMapId() &&
                                D::Dist2D(p.getX(), p.getY(), nearPlayers[i].x, nearPlayers[i].y) <= radiusYd;
                        if (!inFullReach)
                            points.push_back(&p);
                    }
                    if (points.empty())
                        continue;
                    ai::WorldPosition const point = *points[urand(0, static_cast<uint32>(points.size() - 1))];
                    if (!steer(move.guid, point, DirectorEnRoute{move.to, turnNowMs ? turnNowMs : 1, point}))
                        continue;
                    TB_LOG_DETAIL("TortoiseBots: director steer bot=%s level=%u from=%u to=%u map=%u (%.0f %.0f)",
                        bot->GetName(), bot->GetLevel(), move.from, move.to, point.getMapId(), point.getX(), point.getY());
                }
            }
            d.lastDemand = demand;
            d.lastHave = have;
        }
        if (d.built)
        {
            if (!d.lineMs)
                d.lineMs = turnNowMs ? turnNowMs : 1;
            else if (WorldTimer::getMSTimeDiff(d.lineMs, turnNowMs) >= 60 * 1000)
            {
                d.lineMs = turnNowMs ? turnNowMs : 1;
                // travelOnce=: trips on which the steer added "travel once" (always-active bots), now.
                // travelOnceOut=: bots in the world holding "travel once" outside a director trip (go commands,
                // downtime errands, and any the director failed to take back: a leak grows here).
                uint32_t travelOnceNow = 0, travelOnceOut = 0;
                uint32_t forcedLeftover = 0;
                Overrides::OrphanCounts orphans;
                std::unordered_set<uint32_t> const pool(poolGuids.begin(), poolGuids.end());
                Overrides::Service& overrides = Overrides::Service::Instance();
                for (auto const& trip : d.enRoute)
                    travelOnceNow += trip.second.travelOnce ? 1u : 0u;
                for (auto const& botPair : m_bots)
                {
                    if (botPair.second.record.lifecycle != BotLifecycle::InWorld || !botPair.second.aiAdapter)
                        continue;
                    PlayerbotAI* const botAi = botPair.second.aiAdapter->GetAI();
                    if (!botAi)
                        continue;
                    Overrides::Held const held = OverrideHeld(botAi);
                    if (held.travelOnce && !d.enRoute.count(botPair.first))
                        ++travelOnceOut;
                    if (!held.travelOnce && !held.forced)
                        continue;
                    // Orphans: holding what an override sets, with no owner on record.
                    Overrides::Record record;
                    bool owned = overrides.Find(botPair.first, record);
                    ::Player* const bot = owned ? nullptr : sObjectAccessor.FindPlayerNotInWorld(botPair.second.record.characterGuid);
                    if (bot && DowntimeService::IsDowntimeActive(botAi))
                    {
                        // Its errands set both, and it ends them itself (IsDowntimeActive).
                        overrides.Register(botPair.first, bot->GetName(), Overrides::Owner::Downtime, "errand", turnNowMs, 0);
                        owned = overrides.Find(botPair.first, record);
                    }
                    Overrides::Record const* const holder = owned ? &record : nullptr;
                    bool const orphanTravelOnce = Overrides::OrphanTravelOnce(held, holder);
                    bool const orphanForced = Overrides::OrphanForced(held, holder);
                    if (orphanTravelOnce || orphanForced)
                    {
                        ::Player* const holderBot =
                            sObjectAccessor.FindPlayerNotInWorld(botPair.second.record.characterGuid);
                        orphans.Add(orphanTravelOnce, orphanForced, pool.count(botPair.first) && holderBot &&
                            holderBot->IsInWorld() && FreeForRestore(holderBot, botAi));
                    }
                    forcedLeftover += Overrides::ForcedLeftover(held) ? 1u : 0u;
                }
                TB_LOG_BASIC("TortoiseBots: %s%s travelOnce=%u travelOnceOut=%u%s%s%s", TortoiseBots::Director::Line(
                    d.lastDemand, d.lastHave, d.steered, d.arrived, d.expired, static_cast<uint32_t>(d.enRoute.size()),
                    d.left, d.stayed).c_str(), TortoiseBots::Director::NearPart(d.lastNear,
                    d.steerNear).c_str(), travelOnceNow, travelOnceOut, Overrides::LinePart(overrides.Count(),
                    orphans, forcedLeftover).c_str(),
                    conf.stateGuard ? Overrides::GuardPart(d.guard).c_str() : "", d.tosses.Part().c_str());
                d.tosses.NextLine();
                // Why the short players' pool bots were not steered to them (one line per player and zone).
                for (auto const& kv : d.donors)
                    TB_LOG_BASIC("TortoiseBots: %s",
                        TortoiseBots::Director::DonorLine(kv.first.first, kv.first.second, kv.second).c_str());
                d.donors.clear();
                d.guard.NextLine();
                for (auto it = d.retargets.begin(); it != d.retargets.end();)
                    it = Overrides::RetargetForgettable(it->second, turnNowMs) ? d.retargets.erase(it) : std::next(it);
                d.steered = d.arrived = d.expired = d.left = d.stayed = d.steerNear = 0;
                if (FarLodOn(turnNowMs) || !m_farParked.empty())
                {
                    uint32_t heldMaxMs = 0;
                    for (auto const& kv : m_farParked)
                        heldMaxMs = std::max(heldMaxMs, WorldTimer::getMSTimeDiff(kv.second.sinceMs, turnNowMs));
                    uint32_t const parked = static_cast<uint32_t>(m_farParked.size());
                    uint32_t const all = static_cast<uint32_t>(poolGuids.size());
                    TB_LOG_BASIC("TortoiseBots: %s", FarPark::Line(all > parked ? all - parked : 0, parked, heldMaxMs / 1000,
                        d.flash, d.flashPass.last, CountFarWoken(),
                        static_cast<uint32_t>(NearStay::Service::Instance().Size())).c_str());
                }
                d.flash = FarPark::Counts();
                if (NearStaySettings(turnNowMs).air.on || !d.airFlights.empty() || d.air.started || d.air.landed ||
                    d.air.lost || d.air.failed)
                    TB_LOG_BASIC("TortoiseBots: %s", AirArrive::Line(d.air, static_cast<uint32_t>(d.airFlights.size())).c_str());
                d.air = AirArrive::Counts();
                if (NearStaySettings(turnNowMs).spots.on || d.spots.Any())
                    TB_LOG_BASIC("TortoiseBots: arrival spots %s", ArrivalSpots::CountsText(d.spots, d.spotPoints,
                        d.spotPlaces.size(), static_cast<size_t>(std::count_if(d.spotPlaces.begin(), d.spotPlaces.end(),
                            [](ArrivalSpots::Place const& place) { return !place.done; }))).c_str());
                d.spots = ArrivalSpots::Counts();
                if (ReadAnchors().listed)
                {
                    CountFarWoken(); // forgets the bots that left the world or parked, for lit=
                    std::vector<TortoiseBots::TestAnchor::Awake> awake(TortoiseBots::TestAnchor::Count());
                    std::vector<TortoiseBots::TestAnchor::Doing> doing(TortoiseBots::TestAnchor::Count());
                    auto inWorld = [this](uint32_t guid) -> ::Player*
                    {
                        auto const it = m_bots.find(guid);
                        return it == m_bots.end() ? nullptr : sObjectAccessor.FindPlayer(it->second.record.characterGuid);
                    };
                    auto within = [radiusYd = conf.nearRadiusYd](::Player* bot, uint32_t i)
                    {
                        TortoiseBots::TestAnchor::Spot const& at = TortoiseBots::TestAnchor::Get(i);
                        return bot->GetMapId() == at.map &&
                            TortoiseBots::Director::Dist2D(bot->GetPositionX(), bot->GetPositionY(), at.x, at.y) <= radiusYd;
                    };
                    for (auto const& kv : d.flashWoken)
                    {
                        ::Player* const bot = kv.second.anchor < 0 ? nullptr : inWorld(kv.first);
                        if (bot && static_cast<size_t>(kv.second.anchor) < awake.size() && !within(bot, kv.second.anchor))
                            TortoiseBots::TestAnchor::CountAwake(awake[kv.second.anchor], d.enRoute.count(kv.first) != 0,
                                d.failedWalk.count(kv.first) != 0, kv.second.arrived);
                    }
                    for (auto const& kv : m_bots) // as the near count: every bot in the world
                    {
                        ::Player* const bot = kv.second.record.lifecycle == BotLifecycle::InWorld ? inWorld(kv.first) : nullptr;
                        for (uint32_t i = 0; bot && i < doing.size(); ++i)
                        {
                            if (!within(bot, i))
                                continue;
                            NearStay::Mark mark;
                            if (NearStay::Service::Instance().Find(kv.first, mark) && mark.spot.id)
                                TortoiseBots::TestAnchor::CountDoing(doing[i], true, mark.spot.kind);
                            else
                            {
                                NearStay::GoalSeen const seen = NearStaySeen(bot,
                                    DirectorTravelTarget(kv.second.aiAdapter ? kv.second.aiAdapter->GetAI() : nullptr));
                                TortoiseBots::TestAnchor::CountDoing(doing[i], seen.phase != NearStay::GoalPhase::None, seen.kind);
                            }
                            break; // the anchors stand apart
                        }
                    }
                    for (uint32_t i = 0; i < TortoiseBots::TestAnchor::Count(); ++i)
                    {
                        uint32_t const* bots = nullptr;
                        for (TortoiseBots::Director::NearCount const& seen : d.lastNear)
                            if (seen.guid == TortoiseBots::TestAnchor::DirectorId(i))
                                bots = &seen.bots;
                        uint32_t lit = 0;
                        for (auto const& kv : d.flashWoken)
                            lit += kv.second.anchor == static_cast<int>(i);
                        TB_LOG_BASIC("TortoiseBots: %s", TortoiseBots::TestAnchor::MinuteLine(ReadAnchors().anchors[i].name,
                            s_anchorAt[i].load(std::memory_order_relaxed) != 0, bots, lit, d.anchorTally[i],
                            awake[i], doing[i]).c_str());
                    }
                }
                for (TortoiseBots::TestAnchor::Tally& tally : d.anchorTally)
                    tally = {};
            }
        }
    }
    // A parked bot no longer in the pool (logged out, removed; or owned by a player, which keeps it in m_bots and in
    // the world but out of the pool scan: wow review of 1f45a5248): its park is gone.
    for (auto it = m_parked.begin(); it != m_parked.end();)
    {
        auto const bot = m_bots.find(it->first);
        // A bot still logging in (`.bot make login ... park`: parked as it is registered) keeps its park.
        bool const gone = bot == m_bots.end() || bot->second.record.lifecycle == BotLifecycle::Removing;
        bool const inWorld = !gone && bot->second.record.lifecycle == BotLifecycle::InWorld;
        // A login that hangs (PendingAdd, never scanned) still ends its park at the cap (wow review of 826234025).
        bool const stale = !gone && !inWorld &&
            WorldTimer::getMSTimeDiff(it->second.sinceMs, turnNowMs) >= BotPark::kParkMaxMs;
        if (gone || stale || (inWorld && IsPlayerOwnedBot(ClassifyBot(bot->second))))
        {
            NoteParkRelease(gone ? "gone" : (stale ? "timed out" : "owned"),
                WorldTimer::getMSTimeDiff(it->second.sinceMs, turnNowMs));
            it = m_parked.erase(it);
        }
        else
            ++it;
    }
    FlushParkWave(turnNowMs);
    FarParkTick(poolGuids, turnNowMs); // LivingFarLod
    NearStayTick(turnNowMs);           // LivingNearStay
    JumpFloorSettings(turnNowMs);      // JumpFloorGuard
    static uint32 s_jumpFloorLineMs = 0; // T4: world-thread
    if (!s_jumpFloorLineMs || WorldTimer::getMSTimeDiff(s_jumpFloorLineMs, turnNowMs) >= 60000)
    {
        JumpFloor::Counters& jumps = JumpFloor::Count();
        uint32 const landings = jumps.landings.exchange(0, std::memory_order_relaxed);
        uint32 const noPolygon = jumps.noPolygon.exchange(0, std::memory_order_relaxed);
        uint32 const noTile = jumps.noTile.exchange(0, std::memory_order_relaxed);
        uint32 const toFloor = jumps.toFloor.exchange(0, std::memory_order_relaxed);
        uint32 const back = jumps.back.exchange(0, std::memory_order_relaxed);
        uint32 const notStarted = jumps.notStarted.exchange(0, std::memory_order_relaxed);
        if (s_jumpFloorLineMs)
            sLog.outString("TortoiseBots: jump landings in the last minute: landings=%u nopoly=%u notile=%u guard=%d tofloor=%u back=%u nostart=%u",
                landings, noPolygon, noTile, JumpFloor::Guard().load(std::memory_order_relaxed) ? 1 : 0, toFloor, back, notStarted);
        s_jumpFloorLineMs = turnNowMs ? turnNowMs : 1;
    }
    if (runAwake && (!s_runAwake.lineMs || WorldTimer::getMSTimeDiff(s_runAwake.lineMs, turnNowMs) >= 60000))
    {
        if (s_runAwake.lineMs && s_runAwake.kept)
            sLog.outString("TortoiseBots: run bots awake: %u passive verdicts of run-bound bots kept at the normal "
                "turn cap in the last minute (last: %s)", s_runAwake.kept, s_runAwake.lastName.c_str());
        s_runAwake.kept = 0;
        s_runAwake.lineMs = turnNowMs ? turnNowMs : 1;
    }
    // T5-W W1: this pass's due world turns by tier and batch (the shares and the expected factor of BOTPERF t5).
    if (t5On)
    {
        uint64_t const shapeStartUs = TortoiseBots::HostPerf::NowUs();
        T5::PassShape shape;
        std::unordered_map<uint64_t, uint64_t> batchTurns;
        for (DueTurn const& due : m_dueTurns)
        {
            T5::Tier const tier = static_cast<T5::Tier>(due.t5Tier);
            if (tier == T5::Tier::P3)
                ++shape.p3;
            else if (tier == T5::Tier::P1 || tier == T5::Tier::P2)
            {
                ++(tier == T5::Tier::P1 ? shape.p1 : shape.p2);
                ++batchTurns[due.t5Key];
            }
        }
        for (auto const& batch : batchTurns)
            if (T5::KeyTier(batch.first) == T5::Tier::P1)
            {
                ++shape.p1Batches;
                shape.maxP1Batch = std::max(shape.maxP1Batch, batch.second);
            }
            else
            {
                ++shape.p2Batches;
                shape.maxP2Batch = std::max(shape.maxP2Batch, batch.second);
            }
        if (shape.Total())
        {
            unsigned const runners = ParallelInstanceThreads();
            ++s_t5Perf.passes;
            s_t5Perf.sum.p1 += shape.p1;
            s_t5Perf.sum.p2 += shape.p2;
            s_t5Perf.sum.p3 += shape.p3;
            s_t5Perf.sum.p1Batches += shape.p1Batches;
            s_t5Perf.sum.p2Batches += shape.p2Batches;
            s_t5Perf.planTime += shape.PlanTime(runners);
            s_t5Perf.balancedTime += shape.BalancedTime(runners);
            if (shape.maxP1Batch > s_t5Perf.maxBatch)
            {
                s_t5Perf.maxBatch = shape.maxP1Batch;
                s_t5Perf.maxBatchPassTotal = shape.Total();
            }
        }
        s_t5AuditUs += TortoiseBots::HostPerf::NowUs() - shapeStartUs;
    }
    OrderDueTurns(m_dueTurns, turnNowMs, runFirst);

    auto const nowUs = []()
    {
        return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
    };
    uint64_t const turnsStartUs = nowUs();
    uint32_t poolProcessed = 0;
    bool budgetHit = false;
    uint64_t const turnLoopStartUs = nowUs();
    // T4.0: an eligible turn runs under the phase flag; the bot's map, copy, group and the registries are compared
    // around it (a far teleport, a group write, a bot added or removed by the turn: "(diff)" sites).
    // T5-W W1: a P1 or P2 world turn runs the same way under the observe-only flag (its tier and zone on the lines),
    // with the world diffs (a near teleport, a taxi, a grid or navmesh tile load in the turn) named by its last action.
    // inPool (W2, ParallelWorldTurns 2): a P1/P2 turn run in a world phase, under the real flag; any other world turn
    // (the audit, or one the phase left to the serial loop) runs under the observe-only flag.
    auto runTurn = [&](DueTurn const& turn, bool inPool = false)
    {
        bool const t4Turn = t4On && turn.t4Key;
        T5::Tier const t5Tier = static_cast<T5::Tier>(turn.t5Tier);
        bool const t5Turn = !t4Turn && t5On && (t5Tier == T5::Tier::P1 || t5Tier == T5::Tier::P2);
        if (!t4Turn && !t5Turn)
        {
            updateOneBot(turn.guidLow, true);
            return;
        }
        auto const found = m_bots.find(turn.guidLow);
        ::Player* const before = found == m_bots.end() ? nullptr :
            sObjectAccessor.FindPlayerNotInWorld(found->second.record.characterGuid);
        if (!before)
        {
            updateOneBot(turn.guidLow, true);
            return;
        }
        ::ObjectGuid const guid = before->GetObjectGuid();
        std::string const name = before->GetName();
        uint32_t const mapId = t4Turn ? static_cast<uint32_t>(turn.t4Key >> 32) : T5::KeyMap(turn.t5Key);
        uint32_t const instanceId = t4Turn ? static_cast<uint32_t>(turn.t4Key & 0xFFFFFFFFu) : T5::KeyInstance(turn.t5Key);
        Group const* const groupBefore = before->GetGroup();
        uint32_t const groupId = groupBefore ? groupBefore->GetId() : 0;
        ::ObjectGuid const leader = groupBefore ? groupBefore->GetLeaderGuid() : ::ObjectGuid();
        uint32_t const members = groupBefore ? groupBefore->GetMembersCount() : 0;
        std::size_t const bots = m_bots.size();
        std::size_t removals = 0;
        {
            std::lock_guard<std::mutex> removalGuard(s_t4RemovalLock);
            removals = m_pendingBotRemovals.size();
        }
        T4::BotInPhase inPhase{name.c_str(), mapId, instanceId, turn.guidLow};
        // T5-W W1: before the turn, what the world diffs compare: where the bot stands, its taxi, the navmesh tiles
        // loaded, and which of the grids within 250 yd (its own and 8 points) are loaded.
        bool taxiBefore = false;
        uint32_t tilesBefore = 0;
        // The box's grids not loaded before the turn (T5ForGridBox; at most 16 kept: after the pre-load, none).
        float gridPx[16] = {}, gridPy[16] = {};
        int gridsUnloaded = 0;
        Map* const mapBefore = t5Turn ? before->FindMap() : nullptr;
        if (t5Turn)
        {
            inPhase.tier = turn.t5Tier;
            inPhase.zone = T5::KeyZone(turn.t5Key);
            inPhase.x = before->GetPositionX();
            inPhase.y = before->GetPositionY();
            taxiBefore = before->IsTaxiFlying();
            tilesBefore = MMAP::MMapFactory::createOrGetMMapManager()->getLoadedTilesCount();
            if (mapBefore)
                T5ForGridBox(mapBefore, inPhase.x, inPhase.y, [&](float px, float py)
                {
                    if (!mapBefore->IsLoaded(px, py) && gridsUnloaded < 16)
                    {
                        gridPx[gridsUnloaded] = px;
                        gridPy[gridsUnloaded] = py;
                        ++gridsUnloaded;
                    }
                    return true;
                });
        }
        T4::PhaseScope phase(inPhase, t5Turn && !inPool); // observe-only for a world turn off the pool (W1)
        T5::t_turnTeleport = 0;
        T5::t_turnTeleportAck = false;
        T5::TurnTileState() = 0;
        t_turnKey = t5Turn ? turn.t5Key : 0;
        t_turnAi = t5Turn ? PlayerbotAIStorage::Instance().GetAI(before) : nullptr;
        updateOneBot(turn.guidLow, true);
        T5::TurnTileState() = 0; // the runner's next work (or the world thread's serial rest) starts clean
        t_turnKey = 0;
        t_turnAi = nullptr;
        if (t4Turn)
            ++s_t4Perf.turns; // an atomic; a world turn's count is noteTurn's (world thread)
        ::Player* const after = sObjectAccessor.FindPlayerNotInWorld(guid);
        if (t5Turn && after && mapBefore)
        {
            // Nothing but bot turns loads grids or tiles while they run: sMapMgr.Update has waited for every map thread
            // (MapManager.cpp continents.wait) and World::Update for its async tasks before the scripts' OnUpdate,
            // and the think pool never loads terrain (ThinkPool.h). Serially a change across the turn is the turn's.
            // In a parallel phase (inPool) the tile count is process-wide and P1 batches of one Map run at once, so a
            // tile or grid load may be another runner's: those lines say "(phase-wide diff)" (coder 2's review).
            // The last action is looked up only when a diff fires (wow's review: no per-turn cost for the line).
            auto report = [&](char const* what, bool shared)
            {
                // W2b: the last action the turn executed (not the action log's text, which also armed the log).
                std::string action = "-";
                if (::PlayerbotAI* const afterAi = PlayerbotAIStorage::Instance().GetAI(after))
                    action = afterAi->LastActionName();
                T4::ReportUnsafe((std::string(what) + (shared && inPool ?
                    " during its turn (phase-wide diff: maybe another runner's), last action " :
                    " in its turn (diff), last action ") + action).c_str());
            };
            if (MMAP::MMapFactory::createOrGetMMapManager()->getLoadedTilesCount() > tilesBefore)
                report("navmesh tile load", true);
            // The far teleport is also T4's "far teleport in its turn (diff)" line; this one names the action.
            if (!after->IsInWorld() || after->IsBeingTeleportedFar() || after->FindMap() != mapBefore)
            {
                if (after->IsInWorld() || after->IsBeingTeleportedFar())
                    report("far teleport", false);
            }
            else
            {
                float const dx = after->GetPositionX() - inPhase.x, dy = after->GetPositionY() - inPhase.y;
                // W2b: split by the gate's own verdict (AllowTeleport): inside R into a loaded box stays in its batch
                // (safe by design at mode 2); one it would refuse waits for the serial turn there.
                if (after->IsBeingTeleportedNear() || dx * dx + dy * dy > 30.0f * 30.0f)
                    // The ack of a request made before the turn first (DeferTeleportAck also sets the verdict), so
                    // it keeps its own name (coder 2's review of 8e6f47987).
                    report(T5::t_turnTeleportAck ?
                            (T5::t_turnTeleport == 2 ? "near teleport ack (would ask)" : "near teleport ack (batch-safe)") :
                        T5::t_turnTeleport == 1 ? "near teleport inside R into a loaded grid (batch-safe)" :
                        T5::t_turnTeleport == 2 ? "near teleport (would ask)" :
                        "near teleport (no teleport hook: moved > 30 yd)", false);
                if (!taxiBefore && after->IsTaxiFlying())
                    report("taxi", false);
                for (int i = 0; i < gridsUnloaded; ++i)
                    if (mapBefore->IsLoaded(gridPx[i], gridPy[i]))
                    {
                        report("grid load", true);
                        break;
                    }
            }
        }
        // W2b: a far teleport takes the bot out of the world until its ack, so the W1 soak's 14 "left the world" lines
        // were the same turns' far teleports (a battleground join; the W2 hook refuses those at mode 2). Left the
        // world now means gone without one; a removal asked in a turn is queued (T4.2), so none is expected.
        if (after && (after->IsBeingTeleportedFar() || (after->IsInWorld() &&
            (after->GetMapId() != mapId || after->GetInstanceId() != instanceId))))
            T4::ReportUnsafe("far teleport in its turn (diff)");
        else if (!after || !after->IsInWorld())
            T4::ReportUnsafe("left the world in its turn (diff)");
        if (after)
        {
            Group const* const groupAfter = after->GetGroup();
            if ((groupAfter ? groupAfter->GetId() : 0) != groupId ||
                (groupAfter && (groupAfter->GetLeaderGuid() != leader || groupAfter->GetMembersCount() != members)))
                T4::ReportUnsafe("group write in its turn (diff)");
        }
        if (m_bots.size() != bots)
            T4::ReportUnsafe(inPool ? "m_bots insert/erase during a world turn (phase-wide diff)" :
                "m_bots insert/erase in its turn (diff)");
        std::size_t removalsAfter = 0;
        {
            std::lock_guard<std::mutex> removalGuard(s_t4RemovalLock);
            removalsAfter = m_pendingBotRemovals.size();
        }
        if (removalsAfter != removals)
            T4::ReportUnsafe(inPool ? "bot removal queued during a world turn (phase-wide diff)" :
                "bot removal queued in its turn (diff)");
    };
    std::vector<char> t4Served; // the turns served this pass, when a phase serves turns out of queue order
    bool const servedTrack = t4On || t5Par;
    if (servedTrack)
        t4Served.assign(m_dueTurns.size(), 0);
    // A served turn's stats (BOTPERF, BOTINST, run-first), on the world thread: right after the turn, or after the
    // parallel phase for the turns it ran (T4.2).
    std::unordered_map<uint64_t, uint64_t> t5BatchUs; // T5-W W1: this pass's served P1/P2 time by batch
    auto noteTurn = [&](DueTurn const& turn, uint32_t turnUs)
    {
        if (t5On && turn.t5Key && !(t4On && turn.t4Key))
        {
            t5BatchUs[turn.t5Key] += turnUs;
            ++s_t5Perf.served;
        }
        uint32_t const lateMs = static_cast<uint32_t>(turnNowMs - turn.dueMs);
        if (TortoiseBots::HostPerf::On())
        {
            auto const kind = s_turnKindOf.find(turn.guidLow);
            if (kind == s_turnKindOf.end())
                s_turnKinds.AddUnclassed(turnUs);
            else
                s_turnKinds.Add(static_cast<TortoiseBots::TurnKinds::Kind>(kind->second), turnUs);
        }
        m_perfLateMsSum += lateMs;
        m_perfLateMsMax = std::max(m_perfLateMsMax, lateMs);
        ++m_perfTurns;
        if (turn.situation == TurnSituation::Combat)
        {
            m_perfCombatLateMsSum += lateMs;
            ++m_perfCombatTurns;
        }
        else
        {
            m_perfOtherLateMsSum += lateMs;
            ++m_perfOtherTurns;
        }
        m_perfWaitAll.Add(lateMs);
        if (turn.situation == TurnSituation::Combat)
            m_perfWaitCombat.Add(lateMs);
        else if (turn.situation == TurnSituation::Passive)
            ++m_perfPassiveTurns;
        (turn.nearForStats ? m_perfWaitNear : m_perfWaitFar).Add(lateMs);
        if (TortoiseBots::HostPerf::On()) // C3: band near (either near flag), run (lodRun or runBound), else far
            s_bandWait.Served(TortoiseBots::BandWait::BandOf(turn.nearPlayer || turn.nearForStats,
                turn.lodRun || turn.runBound), lateMs, TurnMaxWaitMs(turn.situation));
        if (turn.mnearPlayer) // M-near: 0 (not near, or off) adds nothing; the wait counts from the ring entry
        {
            auto const since = s_mnearSinceMs.find(turn.guidLow);
            bool carried = false;
            uint32_t const nearLateMs = since == s_mnearSinceMs.end() ? lateMs :
                TortoiseBots::NearPerf::NearLateMs(turnNowMs, turn.dueMs, since->second.sinceMs, carried);
            s_nearPerf.AddTurn(turn.mnearPlayer, turnUs, nearLateMs, carried);
        }
        if (turn.lodBand < 3)
        {
            s_lodUs[turn.lodBand] += turnUs;
            if (turn.situation == TurnSituation::Combat)
                s_lodCombatUs[turn.lodBand] += turnUs;
            else if (turn.lodRun)
                s_lodRunUs[turn.lodBand] += turnUs;
        }
        if (runFirst)
        {
            if (turn.runBound)
            {
                ++s_runFirstPerf.served;
                s_runFirstPerf.lateMsSum += lateMs;
                s_runFirstPerf.lateMsMax = std::max(s_runFirstPerf.lateMsMax, lateMs);
            }
            else if (lateMs >= kRunFirstStarveMs)
                ++s_runFirstPerf.starvedServed;
        }
        s_worldPerf.AddTurn(turn.worldKey, turnUs, lateMs, turn.worldInstance); // T5.0: 0 (not a world turn, or off) adds nothing
        if (turn.instanceKey)
        {
            // BOTINST: this turn's whole cost, on the dungeon copy's account.
            InstanceTurnPerf& perf = m_perfInstance[turn.instanceKey];
            ++perf.turns;
            if (turn.situation == TurnSituation::Combat)
                ++perf.combatTurns;
            perf.turnUsSum += turnUs;
            perf.turnUsMax = std::max(perf.turnUsMax, turnUs);
        }
        ++poolProcessed;
    };
    auto serveTurn = [&](DueTurn const& turn)
    {
        uint64_t const turnStartUs = nowUs();
        if (turn.worldKey)
        {
            // T5.0's zone sample: the turn's events (kills, Map adds, teleports) count while this flag is up, and a
            // taxi the turn started counts here.
            auto const found = m_bots.find(turn.guidLow);
            ::Player* const before = found == m_bots.end() ? nullptr :
                sObjectAccessor.FindPlayerNotInWorld(found->second.record.characterGuid);
            bool const taxiBefore = before && before->IsTaxiFlying();
            TortoiseBots::WorldTurnPerf::InWorldTurn() = true;
            runTurn(turn);
            TortoiseBots::WorldTurnPerf::InWorldTurn() = false;
            ::Player* const after = found == m_bots.end() ? nullptr :
                sObjectAccessor.FindPlayerNotInWorld(found->second.record.characterGuid);
            if (!taxiBefore && after && after->IsTaxiFlying())
                ++s_zoneWindow.taxi;
            s_zoneWindow.AddTurn(turn.guidLow, TortoiseBots::WorldTurnPerf::KeyMap(turn.worldKey));
            noteTurn(turn, static_cast<uint32_t>(nowUs() - turnStartUs));
            return;
        }
        runTurn(turn);
        noteTurn(turn, static_cast<uint32_t>(nowUs() - turnStartUs));
    };
    // T4.2 (ParallelInstanceTurns 2): the eligible due turns first, batched by dungeon copy in queue order, on the
    // pool and this thread at once. A batch keeps its turns' order and touches only its copy (the eligibility rule:
    // the whole group in that copy, nobody teleporting, no master elsewhere). A batch starts only while the pass is
    // under budget (wall time); the ones it leaves stay due. The world thread notes the stats after the phase; the
    // rest of the pass (ineligible turns) runs serially below, under what is left of the budget.
    if (t4Mode == 2)
    {
        std::vector<std::vector<std::size_t>> batches;
        {
            std::unordered_map<uint64_t, std::size_t> batchOf;
            for (std::size_t i = 0; i < m_dueTurns.size(); ++i)
            {
                uint64_t const key = m_dueTurns[i].t4Key;
                if (!key)
                    continue;
                auto const found = batchOf.emplace(key, batches.size());
                if (found.second)
                    batches.emplace_back();
                batches[found.first->second].push_back(i);
            }
        }
        if (!batches.empty())
        {
            struct PhaseTurn
            {
                std::size_t index;
                uint32_t turnUs;
            };
            T4::WorkerPool& pool = T4Pool();
            unsigned const runners = pool.Runners();
            // One slot per runner, written by that runner only.
            std::vector<std::vector<PhaseTurn>> phaseTurns(runners);
            std::vector<uint64_t> busyUs(runners, 0);
            std::vector<uint64_t> maxBatchUs(runners, 0);
            std::vector<T4SlowBatch> slowBatch(runners);
            uint64_t const phaseStartUs = nowUs();
            std::size_t const ran = pool.Run(batches.size(),
                [&](unsigned slot, std::size_t batch)
                {
                    uint64_t const batchStartUs = nowUs();
                    uint64_t const lockStartUs = LockWait::ThreadWaitUs();
                    uint64_t const phaseStartWaitUs = T4::PhaseLockWaitUs().load(std::memory_order_relaxed);
                    uint32_t batchTurns = 0;
                    for (std::size_t const index : batches[batch])
                    {
                        // A bot with a teleport to acknowledge is left to the serial loop below (the ack path
                        // writes shared state); eligibility read it before the pass, a batch-mate may have moved it.
                        auto const found = m_bots.find(m_dueTurns[index].guidLow);
                        ::Player* const player = found == m_bots.end() ? nullptr :
                            sObjectAccessor.FindPlayerNotInWorld(found->second.record.characterGuid);
                        if (player && player->IsBeingTeleported())
                            continue;
                        uint64_t const turnStartUs = nowUs();
                        try
                        {
                            runTurn(m_dueTurns[index]);
                        }
                        catch (std::exception const& e)
                        {
                            // The pool finishes the started batches, joins, and rethrows this on the world thread.
                            sLog.outError("TortoiseBots: T4 turn threw on runner %u: bot %s (guid %u): %s", slot,
                                player ? player->GetName() : "?", m_dueTurns[index].guidLow, e.what());
                            throw;
                        }
                        catch (...)
                        {
                            sLog.outError("TortoiseBots: T4 turn threw on runner %u: bot %s (guid %u): not a std::exception",
                                slot, player ? player->GetName() : "?", m_dueTurns[index].guidLow);
                            throw;
                        }
                        phaseTurns[slot].push_back({index, static_cast<uint32_t>(nowUs() - turnStartUs)});
                        ++batchTurns;
                    }
                    uint64_t const batchUs = nowUs() - batchStartUs;
                    busyUs[slot] += batchUs;
                    maxBatchUs[slot] = std::max(maxBatchUs[slot], batchUs);
                    if (batchUs > slowBatch[slot].us && !batches[batch].empty())
                    {
                        T4SlowBatch& slow = slowBatch[slot];
                        slow.us = batchUs;
                        slow.key = m_dueTurns[batches[batch].front()].t4Key;
                        slow.turns = batchTurns;
                        slow.lockUs = LockWait::ThreadWaitUs() - lockStartUs;
                        slow.phaseUs = T4::PhaseLockWaitUs().load(std::memory_order_relaxed) - phaseStartWaitUs;
                    }
                },
                [&] { return !budgetActive || nowUs() - turnsStartUs < budgetUs; });
            uint64_t const wallUs = nowUs() - phaseStartUs;
            for (std::vector<PhaseTurn> const& runnerTurns : phaseTurns)
                for (PhaseTurn const& turn : runnerTurns)
                {
                    t4Served[turn.index] = 1;
                    noteTurn(m_dueTurns[turn.index], turn.turnUs);
                    ++s_t4Par.turns;
                }
            ++s_t4Par.passes;
            s_t4Par.batches += ran;
            s_t4Par.cut += batches.size() - ran;
            s_t4Par.wallUs += wallUs;
            for (unsigned slot = 0; slot < runners; ++slot)
            {
                s_t4Par.busyUs += busyUs[slot];
                s_t4Par.maxBatchUs = std::max(s_t4Par.maxBatchUs, maxBatchUs[slot]);
                T4SlowBatch const& slow = slowBatch[slot];
                if (slow.us && slow.us >= s_t4Par.maxBatchUs)
                {
                    s_t4Par.maxBatchKey = slow.key;
                    s_t4Par.maxBatchTurns = slow.turns;
                    s_t4Par.maxBatchLockUs = slow.lockUs;
                    s_t4Par.maxBatchPhaseUs = slow.phaseUs;
                }
            }
            s_t4Perf.batches += ran;
            if (ran < batches.size())
                budgetHit = true;
        }
    }
    // T5-W W2 (ParallelWorldTurns 2): the P1 world batches (one per Map and zone), then the P2 batches (one per Map),
    // each tier one parallel phase on the pool and this thread, after T4's dungeon phase. A batch keeps its turns' order;
    // two P1 batches are different zones, each bot's reach inside its own (T5Classify); the two P2 batches are the two
    // continents (separate Map objects). A batch starts only while the pass is under budget, and (coder 2's review: a P2
    // batch is a whole continent) a runner checks the budget before every turn too and leaves the rest of its batch due
    // (par turnCut=). A P2 batch is not split: its bots' reach crosses zones, so at most 2 runners work in P2. A bot with
    // a teleport to acknowledge is left to the serial loop, and the stats are noted on the world thread after the
    // phase, T5.0's world accounting (serveTurn's) included.
    if (t5Par)
        for (T5::Tier const tier : {T5::Tier::P1, T5::Tier::P2})
        {
            if (budgetHit)
                break;
            std::vector<std::vector<std::size_t>> batches;
            {
                std::unordered_map<uint64_t, std::size_t> batchOf;
                for (std::size_t i = 0; i < m_dueTurns.size(); ++i)
                {
                    DueTurn const& due = m_dueTurns[i];
                    if (t4Served[i] || (t4On && due.t4Key) || !due.t5Key || static_cast<T5::Tier>(due.t5Tier) != tier)
                        continue;
                    auto const found = batchOf.emplace(due.t5Key, batches.size());
                    if (found.second)
                        batches.emplace_back();
                    batches[found.first->second].push_back(i);
                }
            }
            if (batches.empty())
                continue;
            struct WorldPhaseTurn
            {
                std::size_t index;
                uint32_t turnUs;
                bool taxiBefore;
            };
            // T5.0's flag for the turn's events (WorldTurnPerfAdapter.h), off again on any exit (a turn may throw).
            struct WorldTurnFlag
            {
                explicit WorldTurnFlag(bool on) { TortoiseBots::WorldTurnPerf::InWorldTurn() = on; }
                ~WorldTurnFlag() { TortoiseBots::WorldTurnPerf::InWorldTurn() = false; }
            };
            T4::WorkerPool& pool = T4Pool();
            unsigned const runners = pool.Runners();
            std::vector<std::vector<WorldPhaseTurn>> phaseTurns(runners); // one slot per runner, written by it only
            std::vector<uint64_t> busyUs(runners, 0);
            std::vector<uint64_t> turnCut(runners, 0); // turns left due by the per-turn budget check
            uint64_t const phaseStartUs = nowUs();
            uint64_t const phaseLockStartUs = T4::PhaseLockWaitUs().load(std::memory_order_relaxed);
            std::size_t const ran = pool.Run(batches.size(),
                [&](unsigned slot, std::size_t batch)
                {
                    uint64_t const batchStartUs = nowUs();
                    std::vector<std::size_t> const& batchTurns = batches[batch];
                    for (std::size_t at = 0; at < batchTurns.size(); ++at)
                    {
                        if (at && budgetActive && nowUs() - turnsStartUs >= budgetUs)
                        {
                            turnCut[slot] += batchTurns.size() - at;
                            break;
                        }
                        std::size_t const index = batchTurns[at];
                        DueTurn const& due = m_dueTurns[index];
                        auto const found = m_bots.find(due.guidLow);
                        ::Player* const player = found == m_bots.end() ? nullptr :
                            sObjectAccessor.FindPlayerNotInWorld(found->second.record.characterGuid);
                        if (!player || player->IsBeingTeleported())
                            continue;
                        bool const taxiBefore = player->IsTaxiFlying();
                        uint64_t const turnStartUs = nowUs();
                        try
                        {
                            WorldTurnFlag const flag(due.worldKey != 0);
                            runTurn(due, true);
                        }
                        catch (std::exception const& e)
                        {
                            // The pool finishes the started batches, joins, and rethrows this on the world thread.
                            sLog.outError("TortoiseBots: T5 world turn threw on runner %u: bot %s (guid %u): %s", slot,
                                player->GetName(), due.guidLow, e.what());
                            throw;
                        }
                        catch (...)
                        {
                            sLog.outError("TortoiseBots: T5 world turn threw on runner %u: bot %s (guid %u): not a "
                                "std::exception", slot, player->GetName(), due.guidLow);
                            throw;
                        }
                        phaseTurns[slot].push_back({index, static_cast<uint32_t>(nowUs() - turnStartUs), taxiBefore});
                    }
                    busyUs[slot] += nowUs() - batchStartUs;
                },
                [&] { return !budgetActive || nowUs() - turnsStartUs < budgetUs; });
            s_t5Perf.parWallUs += nowUs() - phaseStartUs;
            s_t5Perf.parLockUs += T4::PhaseLockWaitUs().load(std::memory_order_relaxed) - phaseLockStartUs;
            for (std::vector<WorldPhaseTurn> const& runnerTurns : phaseTurns)
                for (WorldPhaseTurn const& turn : runnerTurns)
                {
                    DueTurn const& due = m_dueTurns[turn.index];
                    t4Served[turn.index] = 1;
                    if (due.worldKey)
                    {
                        auto const found = m_bots.find(due.guidLow);
                        ::Player* const after = found == m_bots.end() ? nullptr :
                            sObjectAccessor.FindPlayerNotInWorld(found->second.record.characterGuid);
                        if (!turn.taxiBefore && after && after->IsTaxiFlying())
                            ++s_zoneWindow.taxi;
                        s_zoneWindow.AddTurn(due.guidLow, TortoiseBots::WorldTurnPerf::KeyMap(due.worldKey));
                    }
                    noteTurn(due, turn.turnUs);
                    ++s_t5Perf.parTurns;
                }
            ++s_t5Perf.parPhases;
            s_t5Perf.parBatches += ran;
            s_t5Perf.parCut += batches.size() - ran;
            for (uint64_t const us : busyUs)
                s_t5Perf.parBusyUs += us;
            uint64_t cutTurns = 0;
            for (uint64_t const cut : turnCut)
                cutTurns += cut;
            s_t5Perf.parTurnCut += cutTurns;
            if (ran < batches.size() || cutTurns)
                budgetHit = true;
        }
    for (std::size_t i = 0; i < m_dueTurns.size() && !budgetHit; ++i)
    {
        if (servedTrack && t4Served[i])
            continue;
        if (budgetActive && nowUs() - turnsStartUs >= budgetUs)
        {
            budgetHit = true;
            break;
        }
        serveTurn(m_dueTurns[i]);
        if (servedTrack)
            t4Served[i] = 1;
        if (!t4On)
            continue;
        // T4.0: the rest of this instance's due turns go now, as one batch (each still under the budget).
        uint64_t const key = m_dueTurns[i].t4Key;
        if (!key)
            continue;
        ++s_t4Perf.batches;
        for (std::size_t j = i + 1; j < m_dueTurns.size(); ++j)
        {
            if (t4Served[j] || m_dueTurns[j].t4Key != key)
                continue;
            if (budgetActive && nowUs() - turnsStartUs >= budgetUs)
            {
                budgetHit = true;
                break;
            }
            serveTurn(m_dueTurns[j]);
            t4Served[j] = 1;
        }
    }
    if (t4On)
    {
        uint32_t const lineNowMs = WorldTimer::getMSTime();
        if (!s_t4Perf.lineMs || WorldTimer::getMSTimeDiff(s_t4Perf.lineMs, lineNowMs) >= 60000)
        {
            std::size_t sites = 0;
            uint64_t hits = 0;
            {
                std::lock_guard<std::mutex> guard(s_t4Lock);
                sites = T4Sites().size();
                for (auto const& site : T4Sites())
                    hits += site.second.hits;
            }
            if (s_t4Perf.lineMs)
                sLog.outString("TortoiseBots: T4 audit: %llu eligible turns in %llu instance batches, %llu due pool turns "
                    "not eligible (masterPending=%llu, lifeState=%llu, commands=%llu, mayLeave=%llu); %u unsafe sites, %llu hits; %llu ledger writes in phase "
                    "(since start)",
                    static_cast<unsigned long long>(s_t4Perf.turns.load()), static_cast<unsigned long long>(s_t4Perf.batches),
                    static_cast<unsigned long long>(s_t4Perf.ineligible),
                    static_cast<unsigned long long>(s_t4Perf.masterPending),
                    static_cast<unsigned long long>(s_t4Perf.lifeState),
                    static_cast<unsigned long long>(s_t4Perf.commands),
                    static_cast<unsigned long long>(s_t4Perf.mayLeave), static_cast<uint32_t>(sites),
                    static_cast<unsigned long long>(hits),
                    static_cast<unsigned long long>(T4::LedgerWritesInPhase().load(std::memory_order_relaxed)));
            s_t4Perf.lineMs = lineNowMs ? lineNowMs : 1;
        }
        // T4.2: the phase's last minute. busy / wall is how many runners were at work on average (the plan's pass
        // rule: 2.5 or more with 4).
        if (t4Mode == 2 && (!s_t4Par.lineMs || WorldTimer::getMSTimeDiff(s_t4Par.lineMs, lineNowMs) >= 60000))
        {
            if (s_t4Par.lineMs)
                sLog.outString("TortoiseBots: T4 parallel: %llu passes, %llu batches (%llu left by the budget), %llu turns; "
                    "phase wall %llu us, runners busy %llu us (x%.2f on %u runners), slowest batch %llu us (last minute); "
                    "slowBatch=%llu key=%u/%u turns=%u lockWaitUs=%llu phaseWaitAllUs=%llu",
                    static_cast<unsigned long long>(s_t4Par.passes), static_cast<unsigned long long>(s_t4Par.batches),
                    static_cast<unsigned long long>(s_t4Par.cut), static_cast<unsigned long long>(s_t4Par.turns),
                    static_cast<unsigned long long>(s_t4Par.wallUs), static_cast<unsigned long long>(s_t4Par.busyUs),
                    s_t4Par.wallUs ? static_cast<double>(s_t4Par.busyUs) / static_cast<double>(s_t4Par.wallUs) : 0.0,
                    ParallelInstanceThreads(), static_cast<unsigned long long>(s_t4Par.maxBatchUs),
                    static_cast<unsigned long long>(s_t4Par.maxBatchUs / 1000),
                    static_cast<uint32_t>(s_t4Par.maxBatchKey >> 32), static_cast<uint32_t>(s_t4Par.maxBatchKey & 0xFFFFFFFFu),
                    s_t4Par.maxBatchTurns, static_cast<unsigned long long>(s_t4Par.maxBatchLockUs),
                    static_cast<unsigned long long>(s_t4Par.maxBatchPhaseUs));
            s_t4Par = T4ParallelPerf{};
            s_t4Par.lineMs = lineNowMs ? lineNowMs : 1;
        }
    }
    if (t5On)
    {
        for (auto const& batch : t5BatchUs)
            if (batch.second > s_t5Perf.maxBatchUs)
            {
                s_t5Perf.maxBatchUs = batch.second;
                s_t5Perf.maxBatchKey = batch.first;
            }
        uint32_t const lineNowMs = WorldTimer::getMSTime();
        if (!s_t5Perf.lineMs || WorldTimer::getMSTimeDiff(s_t5Perf.lineMs, lineNowMs) >= 60000)
        {
            std::map<std::string, uint64_t> wouldAsk;
            T5::ReachHist reach;
            uint64_t beyondR = 0;
            {
                std::lock_guard<std::mutex> guard(s_t5Lock);
                wouldAsk.swap(s_t5WouldAsk);
                std::swap(reach, s_t5Reach);
                beyondR = s_t5BeyondR;
                s_t5BeyondR = 0;
            }
            uint32_t unsafeSites = 0;
            uint64_t unsafeHits = 0; // since start
            {
                std::lock_guard<std::mutex> guard(s_t4Lock);
                unsafeSites = static_cast<uint32_t>(s_t5Sites.size());
                for (auto const& site : s_t5Sites)
                    unsafeHits += site.second.hits;
            }
            if (s_t5Perf.lineMs)
            {
                T5Perf const& p = s_t5Perf;
                uint64_t const total = p.sum.Total();
                auto pct = [total](uint64_t n) { return total ? 100.0 * static_cast<double>(n) / total : 0.0; };
                std::string rest;
                for (std::size_t i = 1; i < static_cast<std::size_t>(T5::Rest::Count); ++i)
                    rest += (rest.empty() ? "" : ",") + std::string(T5::RestName(static_cast<T5::Rest>(i))) + "=" +
                        std::to_string(p.rest[i]);
                // W2b: the world turns' hook-less moves, "knockback=n/maxYd,landing=...,jump=..." (planner's gate: max <= 30).
                std::string relocs;
                for (int r = 0; r < static_cast<int>(T5::Reloc::Count); ++r)
                {
                    uint64_t const n = T5::Relocs().n[r].exchange(0, std::memory_order_relaxed);
                    uint32_t const deci = T5::Relocs().maxDeciYd[r].exchange(0, std::memory_order_relaxed);
                    char part[64];
                    snprintf(part, sizeof(part), "%s%s=%llu/%.1f", r ? "," : "", T5::RelocName(static_cast<T5::Reloc>(r)),
                        static_cast<unsigned long long>(n), deci / 10.0);
                    relocs += part;
                }
                std::string asks;
                for (auto const& ask : wouldAsk)
                    asks += (asks.empty() ? "" : ",") + ask.first + "=" + std::to_string(ask.second);
                sLog.outString("TortoiseBots: BOTPERF t5 passes=%llu dueWorld=%llu p1Pct=%.1f p2Pct=%.1f p3Pct=%.1f "
                    "p1BatchesPerPass=%.1f p2BatchesPerPass=%.1f maxBatch=%llu maxBatchPct=%.1f factor=%.2f factorBal=%.2f "
                    "runners=%u served=%llu maxBatchUs=%llu maxBatchMap=%u maxBatchZone=%u p3=[%s] wouldAsk=[%s] "
                    "reachP99=%u reachP999=%u reachMax=%.0f writes=%llu beyondR=%llu wouldPreloadGrids=%u "
                    "reprobes=%llu probes=%llu probeUs=%llu R=%.0f auditUs=%llu unsafeSites=%u unsafeHits=%llu "
                    "mode=%u preloads=%llu preloadUs=%llu par=[phases=%llu batches=%llu cut=%llu turnCut=%llu turns=%llu wallUs=%llu "
                    "busyUs=%llu busyPerWall=%.2f lockUs=%llu] routeSearches=%llu routeHoldUs=%llu routeHoldMaxUs=%llu refusedBy=[%s] tileAsks=%llu relocs=[%s] ackTwice=%llu ammoInit=[ran=%llu,thrownSkip=%llu]",
                    static_cast<unsigned long long>(p.passes), static_cast<unsigned long long>(total),
                    pct(p.sum.p1), pct(p.sum.p2), pct(p.sum.p3),
                    p.passes ? static_cast<double>(p.sum.p1Batches) / p.passes : 0.0,
                    p.passes ? static_cast<double>(p.sum.p2Batches) / p.passes : 0.0,
                    static_cast<unsigned long long>(p.maxBatch),
                    p.maxBatchPassTotal ? 100.0 * static_cast<double>(p.maxBatch) / p.maxBatchPassTotal : 0.0,
                    p.planTime > 0.0 ? static_cast<double>(total) / p.planTime : 0.0,
                    p.balancedTime > 0.0 ? static_cast<double>(total) / p.balancedTime : 0.0,
                    ParallelInstanceThreads(), static_cast<unsigned long long>(p.served),
                    static_cast<unsigned long long>(p.maxBatchUs), T5::KeyMap(p.maxBatchKey), T5::KeyZone(p.maxBatchKey),
                    rest.c_str(), asks.c_str(), reach.Percentile(0.99), reach.Percentile(0.999), reach.maxYd,
                    static_cast<unsigned long long>(reach.count), static_cast<unsigned long long>(beyondR),
                    static_cast<uint32_t>(s_t5WouldPreload.size()), static_cast<unsigned long long>(p.reprobes),
                    static_cast<unsigned long long>(p.probes), static_cast<unsigned long long>(p.probeUs),
                    ParallelWorldReach(), static_cast<unsigned long long>(s_t5AuditUs), unsafeSites,
                    static_cast<unsigned long long>(unsafeHits), t5Mode, static_cast<unsigned long long>(p.preloads),
                    static_cast<unsigned long long>(p.preloadUs), static_cast<unsigned long long>(p.parPhases),
                    static_cast<unsigned long long>(p.parBatches), static_cast<unsigned long long>(p.parCut),
                    static_cast<unsigned long long>(p.parTurnCut),
                    static_cast<unsigned long long>(p.parTurns), static_cast<unsigned long long>(p.parWallUs),
                    static_cast<unsigned long long>(p.parBusyUs),
                    p.parWallUs ? static_cast<double>(p.parBusyUs) / static_cast<double>(p.parWallUs) : 0.0,
                    static_cast<unsigned long long>(p.parLockUs),
                    static_cast<unsigned long long>(T5::RouteHolds().searches.exchange(0, std::memory_order_relaxed)),
                    static_cast<unsigned long long>(T5::RouteHolds().us.exchange(0, std::memory_order_relaxed)),
                    static_cast<unsigned long long>(T5::RouteHolds().maxUs.exchange(0, std::memory_order_relaxed)),
                    T5::TakeRefusedBy().c_str(),
                    static_cast<unsigned long long>(T5::TileAsks().exchange(0, std::memory_order_relaxed)),
                    relocs.c_str(),
                    static_cast<unsigned long long>(T5::s_ackDeferredTwice.exchange(0, std::memory_order_relaxed)),
                    static_cast<unsigned long long>(TakeAmmoInitRuns()),
                    static_cast<unsigned long long>(TakeAmmoThrownSkips()));
            }
            s_t5Perf = T5Perf{};
            s_t5Perf.lineMs = lineNowMs ? lineNowMs : 1;
            s_t5WouldPreload.clear();
            s_t5AuditUs = 0;
        }
    }
    MeleeFlankProbe::MaybeLogSummary(WorldTimer::getMSTime()); // melee flank probe (temporary)
    m_perfTurnLoopUsSum += nowUs() - turnLoopStartUs;
    // Demand against supply: the queue is ordered, so the bots this pass did
    // not reach are its tail. Their wait never shows in the served-turn
    // lateness above, so the longest of them is kept on its own.
    m_perfDueSum += m_dueTurns.size();
    for (std::size_t i = servedTrack ? 0 : poolProcessed; i < m_dueTurns.size(); ++i)
    {
        if (servedTrack && t4Served[i])
            continue;
        DueTurn const& waiting = m_dueTurns[i];
        ++m_perfUnservedSum;
        if (waiting.nearForStats)
            ++m_perfNearUnservedSum;
        if (runFirst && waiting.runBound)
            ++s_runFirstPerf.unserved;
        m_perfUnservedLateMsMax = std::max(m_perfUnservedLateMsMax, static_cast<uint32_t>(turnNowMs - waiting.dueMs));
        if (TortoiseBots::HostPerf::On()) // C3: the bots this pass left due, by band
            s_bandWait.Left(TortoiseBots::BandWait::BandOf(waiting.nearPlayer || waiting.nearForStats,
                waiting.lodRun || waiting.runBound), static_cast<uint32_t>(turnNowMs - waiting.dueMs),
                TurnMaxWaitMs(waiting.situation));
    }
    if (TortoiseBots::HostPerf::On())
        s_bandWait.EndPass();
    ai::turnprof::End();
    // The cuttable share of this tick, fed to the controller next pass.
    m_lastPoolTurnsMs = static_cast<uint32_t>((nowUs() - turnsStartUs) / 1000);
    if (slowOn)
    {
        TortoiseBots::HostPerf::SlowTick& slow = TortoiseBots::HostPerf::Slow();
        slow.turnsUs = nowUs() - turnsStartUs;
        slow.budgetUs = budgetActive ? budgetUs : 0;
        slow.budgetHit = budgetHit;
    }

    m_inBotUpdate = false;

    uint64_t const removalsStartUs = slowOn ? TortoiseBots::HostPerf::NowUs() : 0;
    if (!m_pendingBotRemovals.empty())
    {
        std::vector<PendingBotRemoval> pending;
        pending.swap(m_pendingBotRemovals);
        // L-io (AiPlayerbot.LogoutsPerTick): only the tick's remaining budget is stopped; the rest go back to the
        // front of the queue, in order (RemoveBot would queue each again, one scan each).
        uint32_t const perTick = LogoutsPerTick();
        size_t stop = pending.size();
        if (perTick && !LioOff() && !sWorld.IsShutdowning())
        {
            uint32_t const spent = Lio().logoutsThisTick;
            stop = std::min<size_t>(stop, perTick > spent ? perTick - spent : 0);
        }
        for (size_t i = 0; i < stop; ++i)
            RemoveBot(pending[i].characterGuid, pending[i].save);
        if (stop < pending.size())
            m_pendingBotRemovals.insert(m_pendingBotRemovals.begin(), pending.begin() + stop, pending.end());
    }
    if (slowOn)
        TortoiseBots::HostPerf::Slow().removalsUs = TortoiseBots::HostPerf::NowUs() - removalsStartUs;

    // BOTPERF: module pass cost per world tick, one line per ~30 s of tick
    // time. passUs is the average pass in the window, maxUs the worst;
    // playerBots/poolBots/poolProcessed/budgetHit describe the pass just
    // measured. ownedBots (owner's own account) plus masterBots (live
    // real-player master) make up playerBots, so the split is auditable.
    uint64_t const passUs = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - passStart).count());
    m_perfPassUsSum += passUs;
    m_perfPassUsMax = std::max(m_perfPassUsMax, passUs);
    ++m_perfPassCount;
    m_perfElapsedMs += diff;
    uint64_t const reportStartUs = slowOn ? TortoiseBots::HostPerf::NowUs() : 0;
    if (m_perfElapsedMs >= 30000)
    {
        // coreMs: average world tick minus the average bot pass, i.e. what the
        // core and other services spend per tick that bots cannot give back.
        uint64_t const tickUsAvg = (static_cast<uint64_t>(m_perfElapsedMs) * 1000) / m_perfPassCount;
        uint64_t const passUsAvg = m_perfPassUsSum / m_perfPassCount;
        uint64_t const coreMs = tickUsAvg > passUsAvg ? (tickUsAvg - passUsAvg) / 1000 : 0;
        // ResolveMovePath calls in this window that were answered from the cached route (routeReuse) or planned the route again (routeRebuild).
        uint32_t const routeReuse = ai::MovementAction::routeReuseCount.exchange(0, std::memory_order_relaxed);
        uint32_t const routeRebuild = ai::MovementAction::routeRebuildCount.exchange(0, std::memory_order_relaxed);
        // Creature aura keep-out: grid visits made for the shared hazard snapshots in this window.
        uint32_t const keepoutScans = ai::PossibleTriggersValue::hazardSnapshotRefreshCount.exchange(0, std::memory_order_relaxed);
        // Lookups due a refresh after the world update's refresh budget was spent (stale reuse or live list only).
        uint32_t const keepoutBudgetMiss = ai::PossibleTriggersValue::hazardSnapshotBudgetMissCount.exchange(0, std::memory_order_relaxed);
        if (TortoiseBots::HostPerf::On())
        {
            TB_LOG_BASIC("TortoiseBots: %s", s_turnKinds.Line(static_cast<uint32_t>(m_parked.size())).c_str());
            TB_LOG_BASIC("TortoiseBots: BOTPERF %s", TortoiseBots::C3::TakeLine().c_str()); // C3-0
            // C3 (bot turn caps): the starvation proof. Acceptance: farMaxX <= 3.0 in runs A and B.
            TB_LOG_BASIC("TortoiseBots: BOTPERF %s", s_bandWait.Line().c_str());
            s_bandWait.Reset();
            // C1/C2 (AiPlayerbot.BotTurnDeadlineMs): capped, aborted (route/pick/move), grace and overrun turns.
            if (uint32_t const deadlineMs = ai::turndeadline::DeadlineMs().load(std::memory_order_relaxed))
                TB_LOG_BASIC("TortoiseBots: BOTPERF %s", ai::turndeadline::TakeLine(deadlineMs).c_str());
            // AiPlayerbot.RouteReachKeep and AiPlayerbot.MoveLegBudgetMs: printed with the settings off too.
            TB_LOG_BASIC("TortoiseBots: %s", ai::routereach::TakeLine().c_str());
            TB_LOG_BASIC("TortoiseBots: %s", ai::moveleg::TakeLine().c_str());
            TB_LOG_BASIC("TortoiseBots: %s", ai::cheaplookups::TakeLine().c_str());
            TB_LOG_BASIC("TortoiseBots: %s", ai::actionpick::TakeLine().c_str());
            std::string const pickTimes = ai::actionpick::TakeTimeLine();
            if (!pickTimes.empty())
                TB_LOG_BASIC("TortoiseBots: %s", pickTimes.c_str());
            TB_LOG_BASIC("TortoiseBots: %s", s_standingTurns.TakeLine(s_turnKinds.turns[TortoiseBots::TurnKinds::Idle],
                s_turnKinds.turnUs[TortoiseBots::TurnKinds::Idle]).c_str());
            s_turnKinds.Reset();
        }
        TB_LOG_BASIC("TortoiseBots: BOTPERF passUs=%llu playerBots=%u ownedBots=%u masterBots=%u poolBots=%u poolProcessed=%u due=%u budgetHit=%u maxUs=%llu ticks=%u poolBudgetUs=%llu combatBudgetUs=%llu turnLateAvgMs=%u turnLateMaxMs=%u turns=%u usPerTurn=%u coreMs=%u combatTurns=%u combatLateAvgMs=%u otherTurns=%u otherLateAvgMs=%u routeReuse=%u routeRebuild=%u keepoutScans=%u keepoutBudgetMiss=%u realPlayers=%u nearYd=%u lateP95Ms=%u combatLateP95Ms=%u nearTurns=%u nearLateAvgMs=%u nearLateP95Ms=%u nearLateMaxMs=%u farTurns=%u farLateAvgMs=%u farLateP95Ms=%u dueAvg=%u unservedAvg=%u nearUnservedAvg=%u unservedLateMaxMs=%u passiveBots=%u passiveTurns=%u wakeRequests=%u cruisingBots=%u targetMs=%u lodNearUs=%llu lodMidUs=%llu lodFarUs=%llu lodNearCombatUs=%llu lodMidCombatUs=%llu lodFarCombatUs=%llu lodNearRunUs=%llu lodMidRunUs=%llu lodFarRunUs=%llu parked=%u",
            static_cast<unsigned long long>(m_perfPassUsSum / m_perfPassCount),
            playerBots, ownedAccountBots, masterBots, poolBots, poolProcessed,
            static_cast<uint32_t>(m_dueTurns.size()), budgetHit ? 1u : 0u,
            static_cast<unsigned long long>(m_perfPassUsMax), m_perfPassCount,
            static_cast<unsigned long long>(m_adaptiveBudget.PoolUs()),
            static_cast<unsigned long long>(m_adaptiveBudget.CombatUs()),
            m_perfTurns ? static_cast<uint32_t>(m_perfLateMsSum / m_perfTurns) : 0u, m_perfLateMsMax,
            m_perfTurns, m_perfTurns ? static_cast<uint32_t>(m_perfTurnLoopUsSum / m_perfTurns) : 0u,
            static_cast<uint32_t>(coreMs),
            m_perfCombatTurns, m_perfCombatTurns ? static_cast<uint32_t>(m_perfCombatLateMsSum / m_perfCombatTurns) : 0u,
            m_perfOtherTurns, m_perfOtherTurns ? static_cast<uint32_t>(m_perfOtherLateMsSum / m_perfOtherTurns) : 0u,
            routeReuse, routeRebuild, keepoutScans, keepoutBudgetMiss,
            realPlayers, static_cast<uint32_t>(statYd),
            m_perfWaitAll.PercentileMs(95), m_perfWaitCombat.PercentileMs(95),
            m_perfWaitNear.Count(), m_perfWaitNear.AvgMs(), m_perfWaitNear.PercentileMs(95), m_perfWaitNear.MaxMs(),
            m_perfWaitFar.Count(), m_perfWaitFar.AvgMs(), m_perfWaitFar.PercentileMs(95),
            static_cast<uint32_t>(m_perfDueSum / m_perfPassCount),
            static_cast<uint32_t>(m_perfUnservedSum / m_perfPassCount),
            static_cast<uint32_t>(m_perfNearUnservedSum / m_perfPassCount),
            m_perfUnservedLateMsMax,
            passiveBots, m_perfPassiveTurns, m_perfWakeRequests, cruisingBots,
            static_cast<uint32_t>(sPlayerbotAIConfig.targetWorldTickMs),
            static_cast<unsigned long long>(s_lodUs[0]), static_cast<unsigned long long>(s_lodUs[1]),
            static_cast<unsigned long long>(s_lodUs[2]), static_cast<unsigned long long>(s_lodCombatUs[0]),
            static_cast<unsigned long long>(s_lodCombatUs[1]), static_cast<unsigned long long>(s_lodCombatUs[2]),
            static_cast<unsigned long long>(s_lodRunUs[0]), static_cast<unsigned long long>(s_lodRunUs[1]),
            static_cast<unsigned long long>(s_lodRunUs[2]), static_cast<uint32_t>(m_farParked.size()));
        for (int b = 0; b < 3; ++b)
            s_lodUs[b] = s_lodCombatUs[b] = s_lodRunUs[b] = 0;
        // T5.0 (AiPlayerbot.BotPerfWorld): the world turns of the window; passShare is their share of the pass time.
        if (BotPerfWorldOn())
        {
            TB_LOG_BASIC("TortoiseBots: %s", s_worldPerf.Line(m_perfPassCount, m_perfPassUsSum).c_str());
            s_worldPerf.Reset();
        }
        // T4.2: the phase lock's takes and waits since the last line (0 off ParallelInstanceTurns 2).
        if (ParallelInstanceTurnsMode() == 2)
            TB_LOG_BASIC("TortoiseBots: BOTPERF t4 phaseLockHits=%llu phaseLockWaitUs=%llu",
                static_cast<unsigned long long>(T4::PhaseLockHits().exchange(0, std::memory_order_relaxed)),
                static_cast<unsigned long long>(T4::PhaseLockWaitUs().exchange(0, std::memory_order_relaxed)));
        // BOTPROF: what the turns of this window spent their time on, costliest
        // self time first (AiPlayerbot.TurnProfile). The counters start again.
        // The three lookups that grow with the crowd are always listed, so runs can be compared.
        if (sPlayerbotAIConfig.turnProfile)
        {
            // The standing turns first: taking their lines adds them to the whole below.
            uint64_t standingTotalUs = 0, standingTurns = 0;
            std::vector<ai::turnprof::ReportLine> const standingLines =
                s_standingProfile.Take(sPlayerbotAIConfig.turnProfileTop, standingTotalUs);
            for (ai::turnprof::ReportLine const& line : standingLines)
                if (line.kind == 'S' && line.name == "turn")
                    standingTurns = line.calls;
            if (TortoiseBots::HostPerf::On()) // off: no turn is known to be a standing one
                TB_LOG_BASIC("TortoiseBots: STANDPROF window totalSelfUs=%llu lines=%u turns=%u",
                    static_cast<unsigned long long>(standingTotalUs), static_cast<uint32_t>(standingLines.size()),
                    static_cast<uint32_t>(standingTurns));
            for (ai::turnprof::ReportLine const& line : standingLines)
                TB_LOG_BASIC("TortoiseBots: STANDPROF kind=%c calls=%llu selfUs=%llu inclUs=%llu maxUs=%llu name=%s",
                    line.kind, static_cast<unsigned long long>(line.calls),
                    static_cast<unsigned long long>(line.selfUs), static_cast<unsigned long long>(line.inclusiveUs),
                    static_cast<unsigned long long>(line.maxUs), line.name.c_str());
            uint64_t profTotalUs = 0;
            std::vector<ai::turnprof::ReportLine> const profLines =
                ai::turnprof::TakeReport(sPlayerbotAIConfig.turnProfileTop, profTotalUs,
                    {{'S', "rpg eval rpg craft"}, {'V', "nearest friendly players"}, {'V', "possible rpg targets"}});
            TB_LOG_BASIC("TortoiseBots: BOTPROF window totalSelfUs=%llu lines=%u poolTurns=%u",
                static_cast<unsigned long long>(profTotalUs), static_cast<uint32_t>(profLines.size()), m_perfTurns);
            for (ai::turnprof::ReportLine const& line : profLines)
                TB_LOG_BASIC("TortoiseBots: BOTPROF kind=%c calls=%llu selfUs=%llu inclUs=%llu maxUs=%llu name=%s",
                    line.kind, static_cast<unsigned long long>(line.calls),
                    static_cast<unsigned long long>(line.selfUs), static_cast<unsigned long long>(line.inclusiveUs),
                    static_cast<unsigned long long>(line.maxUs), line.name.c_str());
            // The travel graph's cache lock (runtime/GraphCacheLock.h): owner writes and their waits, pool holds.
            {
                GraphCache::Stats& gc = GraphCache::GetStats();
                auto take = [](std::atomic<std::uint64_t>& slot)
                { return static_cast<unsigned long long>(slot.exchange(0, std::memory_order_relaxed)); };
                unsigned long long const gcWrites = take(gc.writes);
                unsigned long long const gcContended = take(gc.contended);
                unsigned long long const gcWaitUs = take(gc.waitUs);
                unsigned long long const gcWaitMaxUs = take(gc.waitMaxUs);
                unsigned long long const gcPoolRefused = take(gc.poolRefused);
                unsigned long long const gcScratchPaths = take(gc.scratchPaths);
                unsigned long long const gcHolds = take(gc.holds);
                unsigned long long const gcHoldMaxUs = take(gc.holdMaxUs);
                unsigned long long const gcBreathes = take(gc.breathes);
                unsigned long long const gcRouteFills = take(gc.routeFills);
                unsigned long long const gcRouteContended = take(gc.routeContended);
                unsigned long long const gcRouteWaitMaxUs = take(gc.routeWaitMaxUs);
                unsigned long long const gcWaitSlow = take(gc.waitSlow);
                unsigned long long const gcHoldWaitMaxUs = take(gc.holdWaitMaxUs);
                unsigned long long const gcHoldWaitSlow = take(gc.holdWaitSlow);
                unsigned long long const gcUnheldReads = take(gc.unheldReads);
                unsigned long long const gcManageCalls = take(gc.manageCalls);
                unsigned long long const gcManageMisses = take(gc.manageMisses);
                TB_LOG_BASIC("TortoiseBots: BOTPROF graphcache writes=%llu contended=%llu waitUs=%llu waitMaxUs=%llu poolRefused=%llu scratchPaths=%llu holds=%llu holdMaxUs=%llu breathes=%llu routeFills=%llu routeContended=%llu routeWaitMaxUs=%llu waitSlow=%llu holdWaitMaxUs=%llu holdWaitSlow=%llu unheldReads=%llu manageCalls=%llu manageMisses=%llu",
                    gcWrites, gcContended, gcWaitUs, gcWaitMaxUs, gcPoolRefused, gcScratchPaths, gcHolds, gcHoldMaxUs,
                    gcBreathes, gcRouteFills, gcRouteContended, gcRouteWaitMaxUs, gcWaitSlow, gcHoldWaitMaxUs,
                    gcHoldWaitSlow, gcUnheldReads, gcManageCalls, gcManageMisses);
            }
            // BOTINST: one line per dungeon copy with pool bots in it. What its
            // bots' turns cost in the window, and per pass (usPerPass: the
            // share of one world tick this group's AI takes).
            for (auto const& [key, perf] : m_perfInstance)
            {
                std::string leadName = "-";
                auto const any = m_bots.find(perf.anyGuidLow);
                ::Player* const anyBot = any != m_bots.end() ?
                    sObjectAccessor.FindPlayerNotInWorld(any->second.record.characterGuid) : nullptr;
                if (anyBot && anyBot->GetGroup())
                    leadName = anyBot->GetGroup()->GetLeaderName();
                TB_LOG_BASIC("TortoiseBots: BOTINST map=%u instance=%u lead=%s bots=%.1f turns=%u combatTurns=%u turnUs=%llu avgTurnUs=%u maxTurnUs=%u usPerPass=%u",
                    static_cast<uint32_t>(key >> 32), static_cast<uint32_t>(key & 0xFFFFFFFFu), leadName.c_str(),
                    static_cast<double>(perf.botPasses) / m_perfPassCount, perf.turns, perf.combatTurns,
                    static_cast<unsigned long long>(perf.turnUsSum),
                    perf.turns ? static_cast<uint32_t>(perf.turnUsSum / perf.turns) : 0u, perf.turnUsMax,
                    static_cast<uint32_t>(perf.turnUsSum / m_perfPassCount));
            }
        }
        m_perfInstance.clear();
        // BOTTHINK: the think pool's window (AiPlayerbot.ThinkThreads > 0 only).
        // jobs ran on workers, refused = queue full (ran the old way instead),
        // dropped = never started (shutdown), wait = queue time, run = worker time.
        if (ThinkPool::Instance().Running())
        {
            ThinkPool::Stats const think = ThinkPool::Instance().TakeStats();
            TB_LOG_BASIC("TortoiseBots: BOTTHINK threads=%u terrainSafe=%u launched=%llu ran=%llu refused=%llu dropped=%llu queuedMax=%u waitAvgUs=%llu waitMaxUs=%llu runAvgUs=%llu runMaxUs=%llu",
                ThinkPool::Instance().Threads(), ThinkPool::Instance().TerrainSafe() ? 1u : 0u,
                static_cast<unsigned long long>(think.launched), static_cast<unsigned long long>(think.ran),
                static_cast<unsigned long long>(think.refused), static_cast<unsigned long long>(think.dropped),
                think.queuedMax,
                static_cast<unsigned long long>(think.ran ? think.waitUsSum / think.ran : 0),
                static_cast<unsigned long long>(think.waitUsMax),
                static_cast<unsigned long long>(think.ran ? think.runUsSum / think.ran : 0),
                static_cast<unsigned long long>(think.runUsMax));
            // AiPlayerbot.AsyncMovePlan: travel move plans made on the pool (all 0 with it off).
            ai::asyncplan::StatsTaken const plan = ai::asyncplan::TakeStats();
            TB_LOG_BASIC("TortoiseBots: BOTTHINK movePlan launched=%llu installed=%llu pendingTurns=%llu stale=%llu refused=%llu timeout=%llu broken=%llu waitTurnsMax=%llu runMaxUs=%llu scratchPaths=%llu scratchMax=%llu expired=%llu changed=%llu lookAgeAvgMs=%llu lookAgeMaxMs=%llu relaunched=%llu gaveUp=%llu waitSet=%llu flagLeft=%llu",
                static_cast<unsigned long long>(plan.launched), static_cast<unsigned long long>(plan.installed),
                static_cast<unsigned long long>(plan.pendingTurns), static_cast<unsigned long long>(plan.stale),
                static_cast<unsigned long long>(plan.refused), static_cast<unsigned long long>(plan.timeout),
                static_cast<unsigned long long>(plan.broken), static_cast<unsigned long long>(plan.waitTurnsMax),
                static_cast<unsigned long long>(plan.runUsMax), static_cast<unsigned long long>(plan.scratchPaths),
                static_cast<unsigned long long>(plan.scratchMax), static_cast<unsigned long long>(plan.expired),
                static_cast<unsigned long long>(plan.changed),
                static_cast<unsigned long long>(plan.looks ? plan.lookAgeUsSum / plan.looks / 1000 : 0),
                static_cast<unsigned long long>(plan.lookAgeUsMax / 1000),
                static_cast<unsigned long long>(plan.relaunched), static_cast<unsigned long long>(plan.gaveUp),
                static_cast<unsigned long long>(plan.waitSet), static_cast<unsigned long long>(plan.flagLeft));
        }
        if (runFirst)
            TB_LOG_BASIC("TortoiseBots: BOTPERF runFirst runTurns=%u runLateAvgMs=%u runLateMaxMs=%u runUnserved=%u "
                "starvedServed=%u",
                s_runFirstPerf.served,
                s_runFirstPerf.served ? static_cast<uint32_t>(s_runFirstPerf.lateMsSum / s_runFirstPerf.served) : 0u,
                s_runFirstPerf.lateMsMax, s_runFirstPerf.unserved, s_runFirstPerf.starvedServed);
        s_runFirstPerf = RunFirstPerf();
        m_perfPassUsSum = 0;
        m_perfPassUsMax = 0;
        m_perfPassCount = 0;
        m_perfElapsedMs = 0;
        m_perfTurns = 0;
        m_perfLateMsSum = 0;
        m_perfLateMsMax = 0;
        m_perfTurnLoopUsSum = 0;
        m_perfCombatTurns = 0;
        m_perfCombatLateMsSum = 0;
        m_perfOtherTurns = 0;
        m_perfOtherLateMsSum = 0;
        m_perfWaitAll.Reset();
        m_perfWaitCombat.Reset();
        m_perfWaitNear.Reset();
        m_perfWaitFar.Reset();
        m_perfDueSum = 0;
        m_perfUnservedSum = 0;
        m_perfNearUnservedSum = 0;
        m_perfUnservedLateMsMax = 0;
        m_perfPassiveTurns = 0;
        m_perfWakeRequests = 0;
    }
    if (slowOn)
        TortoiseBots::HostPerf::Slow().reportUs = TortoiseBots::HostPerf::NowUs() - reportStartUs;

    // Cumulative action-count snapshot every 5 minutes of tick time. The dump
    // itself gates on AiPlayerbot.ActionCountsLog, so the off path is one
    // branch plus an integer add per tick.
    m_actionCountsElapsedMs += diff;
    if (m_actionCountsElapsedMs >= 5 * 60 * 1000)
    {
        m_actionCountsElapsedMs = 0;
        ai::botdiag::DumpActionCounts();
    }
}

void BotManager::OnWorldUpdate(uint32_t diff)
{
    namespace HP = TortoiseBots::HostPerf; // "BOTPERF host": one scope timer per item
    NoteOwnerCacheMinute(diff);
    LioTick(diff);
    { HP::Scope timer(HP::AltBot); AltBotService::Instance().Update(); }
    { HP::Scope timer(HP::Downtime); TortoiseBots::DowntimeService::Instance().Update(); }
    { HP::Scope timer(HP::PassingBuffs); TortoiseBots::PassingBuffsService::Instance().Update(diff); }
    { HP::Scope timer(HP::TownDuels); TortoiseBots::TownDuelService::Instance().Update(diff); }
    { HP::Scope timer(HP::OpenGroups); TortoiseBots::OpenGroupService::Instance().Update(diff); }
    { HP::Scope timer(HP::EventHelp); TortoiseBots::EventHelpService::Instance().Update(diff); }
    std::optional<HP::Scope> botsLoopTimer(std::in_place, HP::BotsLoop);
    // Core owns Headless session lifecycle (queue, LoginPlayer dispatch, reclaim).
    // Module only tracks BotRecord and polls adapter state. No pending promotion.
    uint32_t pendingAdd = 0; // L-io: logins in flight (AiPlayerbot.PoolLoginsInFlight)
    // AiPlayerbot.SettledBotSlices: a settled bot of another slice is only asked whether it is still in the world, so a
    // map change is seen in the same update as before. A logout clears the mark and a login has not set it yet.
    BotSlices::Counts& looks = BotSlices::Window();
    ++looks.updates;
    BotSlices::Slice const slice = m_settledTurn.Next(BotSlices::Settled().load(std::memory_order_relaxed));
    for (auto it = m_bots.begin(); it != m_bots.end(); )
    {
        BotEntry& entry = it->second;
        BotRecord& rec = entry.record;
        if (rec.lifecycle == BotLifecycle::PendingAdd)
            ++pendingAdd;
        bool const settled = rec.lifecycle == BotLifecycle::InWorld && rec.enteredWorld && rec.syncedInWorld &&
            entry.aiAdapter && entry.aiAdapter->IsAttachedInWorld();
        if (settled && !slice.Has(it->first))
        {
            ++looks.glances;
            ++rec.ticksInWorld;
            ++it;
            continue;
        }
        ++looks.looks;
        ::Player* p = sObjectAccessor.FindPlayer(rec.characterGuid);
        HeadlessSessionState state = BotSessionAdapter::GetHeadlessSessionState(rec.characterGuid);

        if (rec.lifecycle == BotLifecycle::Removing)
        {
            // Ensure Stop was requested; if player was reclaimed by Network, core owns transfer.
            if (p && p->GetSession() && p->GetSession()->HasNetworkTransport())
            {
                TB_LOG_DETAIL("TortoiseBots: Bot %s reclaimed by network during removal — releasing",
                    rec.characterGuid.GetString().c_str());
                uint32_t guidLow = rec.characterGuid.GetCounter();
                it = m_bots.erase(it);
                sRandomBotFacade.MarkNativePlayersDirty();
                BotActivityLeaseManager::Instance().ClaimForMaster(guidLow);
                BotActivityLeaseManager::Instance().ReleaseMaster(guidLow);
                continue;
            }
            if (state == HeadlessSessionState::NotFound)
            {
                TB_LOG_DETAIL("TortoiseBots: Bot %s removal complete (NotFound)", rec.characterGuid.GetString().c_str());
                uint32_t guidLow = rec.characterGuid.GetCounter();
                it = m_bots.erase(it);
                sRandomBotFacade.MarkNativePlayersDirty();
                BotActivityLeaseManager::Instance().ClaimForMaster(guidLow);
                BotActivityLeaseManager::Instance().ReleaseMaster(guidLow);
                continue;
            }
            // Still pending/loading/active → keep record until NotFound.
            ++it;
            continue;
        }

        // Human reclaim detection via Network transport.
        if (p)
        {
            ::WorldSession* playerSess = p->GetSession();
            if (playerSess && playerSess->HasNetworkTransport())
            {
                looks.hidden += settled ? 1 : 0;
                TB_LOG_DETAIL("TortoiseBots: Bot %s reclaimed by network session acct %u — releasing",
                    rec.characterGuid.GetString().c_str(), playerSess->GetAccountId());
                uint32_t guidLow = rec.characterGuid.GetCounter();
                it = m_bots.erase(it);
                sRandomBotFacade.MarkNativePlayersDirty();
                BotActivityLeaseManager::Instance().ClaimForMaster(guidLow);
                BotActivityLeaseManager::Instance().ReleaseMaster(guidLow);
                continue;
            }
            if (p->IsInWorld())
            {
                if (!rec.enteredWorld)
                    OnPlayerLogin(p);

                // Map transfer toggles IsInWorld; mark dirty so the view
                // resyncs on the next tick instead of waiting for the 5s
                // fallback. (OnPlayerLogin already marks dirty on first entry.)
                if (!rec.syncedInWorld)
                {
                    rec.syncedInWorld = true;
                    sRandomBotFacade.MarkNativePlayersDirty();
                }

                // OnPlayerLogin owns the only promotion to InWorld. In
                // particular, do not overwrite Removing after an AI attach
                // failure just because the Player object is still present.
                if (rec.lifecycle == BotLifecycle::Removing)
                {
                    ++it;
                    continue;
                }

                if (rec.lifecycle != BotLifecycle::InWorld ||
                    !entry.aiAdapter || !entry.aiAdapter->IsUsable())
                {
                    looks.hidden += settled ? 1 : 0;
                    sLog.outError("TortoiseBots: Bot %s lost usable PlayerbotAI; stopping the Headless session",
                        rec.characterGuid.GetString().c_str());
                    rec.enteredWorld = false;
                    rec.lifecycle = BotLifecycle::Removing;
                    rec.syncedInWorld = false;
                    sRandomBotFacade.MarkNativePlayersDirty();
                    BotSessionAdapter::StopHeadlessSession(rec.characterGuid, true);
                    ++it;
                    continue;
                }

                rec.enteredWorld = true;
                ++rec.ticksInWorld;
            }
            ++it;
            continue;
        }

        // No Player object; check core state.
        looks.hidden += settled ? 1 : 0;
        if (rec.lifecycle == BotLifecycle::PendingAdd)
        {
            if (state == HeadlessSessionState::NotFound)
            {
                sLog.outError("TortoiseBots: Bot %s login ended without a session (NotFound)",
                    rec.characterGuid.GetString().c_str());
                uint32_t guidLow = rec.characterGuid.GetCounter();
                it = m_bots.erase(it);
                sRandomBotFacade.MarkNativePlayersDirty();
                BotActivityLeaseManager::Instance().ClaimForMaster(guidLow);
                BotActivityLeaseManager::Instance().ReleaseMaster(guidLow);
                continue;
            }
            // Still Pending/Loading → keep waiting; core will drive to Active.
            ++it;
            continue;
        }

        if (state == HeadlessSessionState::NotFound)
        {
            TB_LOG_DETAIL("TortoiseBots: Bot %s session ended (NotFound) — releasing",
                rec.characterGuid.GetString().c_str());
            uint32_t guidLow = rec.characterGuid.GetCounter();
            it = m_bots.erase(it);
            sRandomBotFacade.MarkNativePlayersDirty();
            BotActivityLeaseManager::Instance().ClaimForMaster(guidLow);
            BotActivityLeaseManager::Instance().ReleaseMaster(guidLow);
            continue;
        }
        if (rec.syncedInWorld)
        {
            rec.syncedInWorld = false;
            sRandomBotFacade.MarkNativePlayersDirty();
        }
        ++it;
    }

    Lio().pendingAdd = pendingAdd;
    botsLoopTimer.reset();
    std::optional<HP::Scope> syncTimer(std::in_place, HP::SyncNative);

    // Creature aura keep-out: a fresh hazard-snapshot refresh budget for this
    // world update, before anything here can run bot AI.
    ai::PossibleTriggersValue::BeginKeepoutTick();

    // Mature PlayerbotAI still exposes a donor-shaped population view for
    // perception/social queries. Refresh it from the authoritative native
    // records immediately before any AI update; it never owns sessions.
    sRandomBotFacade.SyncNativePlayers();
    syncTimer.reset();
    { HP::Scope timer(HP::Pass); UpdateBots(diff); }
    HP::Scope sweepsTimer(HP::Sweeps); // to the end: the sweeps, the note drain, the tests, the master view
    SweepDeadBots(diff);
    SweepStrandedBots(diff);
    SweepAbandonedInstanceBots(diff);
    SweepOrphanedBotGroups(diff);
    SweepEmptyGroups(diff);
    // Guild public notes queued by map threads (package 7): Guild state is
    // only touched here, on the world thread.
    DrainPublicNoteQueue();

    if (m_autoTestEnabled)
        UpdateAutoTest(diff);

    if (m_packetTestEnabled)
        UpdatePacketBridgeTest(diff);

    PublishMasterView();
}

void BotManager::PublishMasterView()
{
    // Same filter as GetBotsForMaster, evaluated here on the world thread.
    // Only bots with a master are visited past the first compare, so the
    // random pool costs one guid test per record.
    MasterBotView::Map view;
    for (auto const& entry : m_bots)
    {
        ObjectGuid const masterGuid = entry.second.record.masterGuid;
        if (masterGuid.IsEmpty())
            continue;

        ::Player* player = sObjectAccessor.FindPlayer(entry.second.record.characterGuid);
        if (IsLiveHeadlessBot(entry.second, player))
            view[masterGuid.GetRawValue()].push_back(entry.second.record.characterGuid.GetRawValue());
    }
    m_masterView.Publish(std::move(view));
}

std::vector<uint64_t> BotManager::GetBotGuidsForMasterAnyThread(::ObjectGuid masterGuid) const
{
    return m_masterView.BotsFor(masterGuid.GetRawValue());
}

void BotManager::UpdatePacketBridgeTest(uint32_t diff)
{
    (void)diff;
    ++m_packetTestTicks;

    if (!m_packetTestAccount || m_packetTestMasterGuid.IsEmpty() ||
        m_packetTestBotGuid.IsEmpty() || m_packetTestMasterGuid == m_packetTestBotGuid)
    {
        sLog.outError("TortoiseBots: PacketBridgeTest invalid fixture");
        m_packetTestEnabled = false;
        return;
    }

    if (m_packetTestStage == 0)
    {
        if (!FindBot(m_packetTestMasterGuid) && !FindBot(m_packetTestBotGuid))
        {
            AddBot(m_packetTestAccount, m_packetTestMasterGuid);
            AddBotWithMaster(m_packetTestAccount, m_packetTestBotGuid, m_packetTestMasterGuid);
            m_packetTestStage = 1;
            m_packetTestTicks = 0;
        }
        else
        {
            sLog.outError("TortoiseBots: PacketBridgeTest fixture is already active");
            m_packetTestEnabled = false;
        }
        return;
    }

    Player* master = sObjectAccessor.FindPlayer(m_packetTestMasterGuid);
    Player* bot = sObjectAccessor.FindPlayer(m_packetTestBotGuid);
    if (m_packetTestStage == 1)
    {
        if (master && bot && master->IsInWorld() && bot->IsInWorld())
        {
            // Recreate the GM-invisible state a GM account would restore on a
            // Headless character, then require the bot-login normalization to
            // remove every GM-facing flag before command processing continues.
            bot->SetGMVisible(false);
            uint32 const botGmFlags = PLAYER_EXTRA_GM_ON |
                PLAYER_EXTRA_GM_ACCEPT_TICKETS | PLAYER_EXTRA_GM_INVISIBLE |
                PLAYER_EXTRA_GM_CHAT | PLAYER_EXTRA_GM_DISABLE_SOCIAL;
            bool headlessPresentationPassed = NormalizeHeadlessGmPresentation(bot) &&
                bot->IsGMVisible() && !bot->IsGameMaster() &&
                !(bot->GetExtraFlags() & botGmFlags);
            if (!headlessPresentationPassed)
            {
                sLog.outError("TortoiseBots: PacketBridgeTest headless GM presentation FAILED");
                m_packetTestStage = 3;
                m_packetTestTicks = 0;
                return;
            }

            WorldSession* originalSession = master->GetSession();
            WorldSession* syntheticNetwork = new WorldSession(
                m_packetTestAccount, nullptr, sAccountMgr.GetSecurity(m_packetTestAccount),
                time_t(0), LOCALE_enUS, "packet-test", 0, SessionTransport::Network);
            syntheticNetwork->SetPlayer(master);
            master->SetSession(syntheticNetwork);

            ChatHandler commandHandler(syntheticNetwork);
            std::string followCommand = "follow " + std::string(bot->GetName());
            bool commandSurfacePassed =
                BotCommands::HandleChatCommand(&commandHandler, "list") &&
                BotCommands::HandleChatCommand(&commandHandler, "stats") &&
                BotCommands::HandleChatCommand(&commandHandler, followCommand.c_str()) &&
                BotCommands::HandleChatCommand(&commandHandler, "action follow") &&
                PlayerbotAIStorage::Instance().GetAI(bot) &&
                PlayerbotAIStorage::Instance().GetAI(bot)->HasStrategy("follow", BotState::BOT_STATE_NON_COMBAT);

            TB_LOG_BASIC("TortoiseBots: PacketBridgeTest native command surface %s — list/stats/follow/action dispatched through ChatHandler",
                commandSurfacePassed ? "PASSED" : "FAILED");

            std::string inviteCommand = "invite " + std::string(bot->GetName());
            bool immediateInvitePassed =
                BotCommands::HandleChatCommand(&commandHandler, inviteCommand.c_str()) &&
                master->GetGroup() && bot->GetGroup() == master->GetGroup() &&
                master->GetGroup()->IsMember(bot->GetObjectGuid());

            master->SetSession(originalSession);
            syntheticNetwork->SetPlayer(nullptr);
            delete syntheticNetwork;

            if (!immediateInvitePassed)
            {
                sLog.outError("TortoiseBots: PacketBridgeTest immediate native invite FAILED");
                m_packetTestStage = 3;
                m_packetTestTicks = 0;
                return;
            }

            TB_LOG_BASIC("TortoiseBots: PacketBridgeTest immediate native invite PASSED");
            m_packetTestStage = 2;
            m_packetTestTicks = 0;
        }
        else if (m_packetTestTicks > 600)
        {
            sLog.outError("TortoiseBots: PacketBridgeTest login timeout");
            m_packetTestStage = 3;
            m_packetTestTicks = 0;
        }
        return;
    }

    if (m_packetTestStage == 2)
    {
        if (master && bot && master->GetGroup() && bot->GetGroup() == master->GetGroup() &&
            master->GetGroup()->IsMember(bot->GetObjectGuid()))
        {
            TB_LOG_BASIC("TortoiseBots: PacketBridgeTest group invite/accept PASSED — mature PlayerbotAI joined group");

            // Exercise the native uninvite handler for cleanup. Incoming packet
            // delivery is intentionally not injected here: the strict runtime
            // proof must come from a real Network session through Penqle's
            // ServerScript::CanPacketReceive hook.
            WorldSession* originalSession = master->GetSession();
            WorldSession* syntheticNetwork = new WorldSession(
                m_packetTestAccount, nullptr, sAccountMgr.GetSecurity(m_packetTestAccount),
                time_t(0), LOCALE_enUS, "packet-test", 0, SessionTransport::Network);
            syntheticNetwork->SetPlayer(master);
            master->SetSession(syntheticNetwork);

            WorldPacket uninvite(CMSG_GROUP_UNINVITE);
            uninvite << bot->GetName();
            syntheticNetwork->HandleGroupUninviteOpcode(uninvite);

            master->SetSession(originalSession);
            syntheticNetwork->SetPlayer(nullptr);
            delete syntheticNetwork;

            Map* botMap = bot->FindMap();
            if (!botMap)
            {
                sLog.outError("TortoiseBots: PacketBridgeTest missing bot map before stranded-session check");
                m_packetTestStage = 3;
                m_packetTestTicks = 0;
                return;
            }
            botMap->Remove(bot, false);
            TB_LOG_BASIC("TortoiseBots: PacketBridgeTest forced an out-of-world Headless bot");
            m_packetTestStage = 4;
            m_packetTestTicks = 0;
        }
        else if (m_packetTestTicks > 300)
        {
            sLog.outError("TortoiseBots: PacketBridgeTest group invite/accept FAILED");
            m_packetTestStage = 3;
            m_packetTestTicks = 0;
        }
        return;
    }

    if (m_packetTestStage == 4)
    {
        bool released = BotSessionAdapter::GetHeadlessSessionState(m_packetTestBotGuid) ==
            HeadlessSessionState::NotFound;
        bool materialized = sObjectAccessor.FindPlayerNotInWorld(m_packetTestBotGuid) != nullptr;
        if (released && !materialized)
        {
            TB_LOG_BASIC("TortoiseBots: PacketBridgeTest stranded Headless recovery PASSED");
            m_packetTestStage = 3;
            m_packetTestTicks = 0;
        }
        else if (m_packetTestTicks > 300)
        {
            sLog.outError("TortoiseBots: PacketBridgeTest stranded Headless recovery FAILED");
            m_packetTestStage = 3;
            m_packetTestTicks = 0;
        }
        return;
    }

    if (m_packetTestStage == 3)
    {
        if (FindBot(m_packetTestBotGuid))
            RemoveBot(m_packetTestBotGuid, true);
        if (FindBot(m_packetTestMasterGuid))
            RemoveBot(m_packetTestMasterGuid, true);

        if (!FindBot(m_packetTestBotGuid) && !FindBot(m_packetTestMasterGuid) &&
            BotSessionAdapter::GetHeadlessSessionState(m_packetTestBotGuid) == HeadlessSessionState::NotFound &&
            BotSessionAdapter::GetHeadlessSessionState(m_packetTestMasterGuid) == HeadlessSessionState::NotFound)
        {
            TB_LOG_BASIC("TortoiseBots: PacketBridgeTest cleanup PASSED");
            m_packetTestEnabled = false;
        }
        else if (m_packetTestTicks > 300)
        {
            sLog.outError("TortoiseBots: PacketBridgeTest cleanup timed out");
            m_packetTestEnabled = false;
        }
    }
}

void BotManager::FinishAutoTest(bool passed)
{
    m_autoTestPassed = passed;
    if (FindBot(m_autoTestGuid))
        RemoveBot(m_autoTestGuid, true);
    m_autoState = AutoState::CleaningUp;
    m_autoTestTicks = 0;
}

void BotManager::UpdateAutoTest(uint32_t diff)
{
    (void)diff;
    ++m_autoTestTicks;

    switch (m_autoState)
    {
        case AutoState::Idle:
            if (m_autoTestTicks > 20)
            {
                TB_LOG_BASIC("TortoiseBots: AutoTest step 1 — login bot %s", m_autoTestGuid.GetString().c_str());
                if (AddBot(m_autoTestAccount, m_autoTestGuid))
                {
                    m_autoState = AutoState::LoggingIn;
                    m_autoTestTicks = 0;
                }
                else
                {
                    sLog.outError("TortoiseBots: AutoTest could not queue its fixture");
                    FinishAutoTest(false);
                }
            }
            break;
        case AutoState::LoggingIn:
            if (BotRecord* rec = FindBot(m_autoTestGuid))
            {
                if (rec->enteredWorld)
                {
                    TB_LOG_BASIC("TortoiseBots: AutoTest step 2 — bot entered world, tick %u", rec->ticksInWorld);
                    m_autoState = AutoState::InWorld;
                    m_autoTestTicks = 0;
                }
                else
                {
                    if (m_autoTestTicks % 40 == 0)
                    {
                        ::Player* p = sObjectAccessor.FindPlayer(m_autoTestGuid);
                        HeadlessSessionState st = BotSessionAdapter::GetHeadlessSessionState(rec->characterGuid);
                        std::string sessInfo = (st != HeadlessSessionState::NotFound) ? "headless" : "<null>";
                        bool loading = (st == HeadlessSessionState::Loading || st == HeadlessSessionState::Pending);
                        std::string playerInfo = p ? (p->IsInWorld() ? "IsInWorld" : "not InWorld") : "FindPlayer null";
                        TB_LOG_DEBUG("TortoiseBots: AutoTest LoggingIn tick %u sess %s state %u acct %u loading %u player %s pending %u", m_autoTestTicks, sessInfo.c_str(), static_cast<uint32>(st), rec->accountId, loading, playerInfo.c_str(), st == HeadlessSessionState::Pending);
                        if (st != HeadlessSessionState::NotFound && p && p->GetSession())
                            TB_LOG_DEBUG("TortoiseBots:   sess details network %u headless %u", p->GetSession()->HasNetworkTransport(), p->GetSession()->IsHeadless());
                    }
                    if (m_autoTestTicks > 400)
                    {
                        ::Player* p = sObjectAccessor.FindPlayer(m_autoTestGuid);
                        HeadlessSessionState st = BotSessionAdapter::GetHeadlessSessionState(rec->characterGuid);
                        sLog.outError("TortoiseBots: AutoTest login timeout after %u ticks (state %u player %s)", m_autoTestTicks, static_cast<uint32>(st), p ? (p->IsInWorld() ? "IsInWorld" : "notInWorld") : "null");
                        FinishAutoTest(false);
                    }
                }
            }
            else
            {
                sLog.outError("TortoiseBots: AutoTest LoggingIn but FindBot null tick %u", m_autoTestTicks);
                if (m_autoTestTicks > 400)
                    FinishAutoTest(false);
            }
            break;
        case AutoState::InWorld:
            if (m_autoTestTicks > 600)
            {
                if (BotRecord* rec = FindBot(m_autoTestGuid))
                {
                    ::Player* p = sObjectAccessor.FindPlayer(m_autoTestGuid);
                    if (p)
                    {
                        p->SaveToDB(false, false);
                        TB_LOG_BASIC("TortoiseBots: AutoTest step 3 — saved bot %s", p->GetName());
                    }
                    else
                    {
                        sLog.outError("TortoiseBots: AutoTest expected an in-world fixture before save");
                        FinishAutoTest(false);
                        break;
                    }
                }
                else
                {
                    sLog.outError("TortoiseBots: AutoTest lost its fixture before save");
                    FinishAutoTest(false);
                    break;
                }
                m_autoState = AutoState::Saving;
                m_autoTestTicks = 0;
            }
            break;
        case AutoState::Saving:
            if (m_autoTestTicks > 20)
            {
                TB_LOG_BASIC("TortoiseBots: AutoTest step 4 — logout bot");
                if (RemoveBot(m_autoTestGuid, true))
                {
                    m_autoState = AutoState::LoggingOut;
                    m_autoTestTicks = 0;
                }
                else
                {
                    sLog.outError("TortoiseBots: AutoTest could not request fixture logout");
                    FinishAutoTest(false);
                }
            }
            break;
        case AutoState::LoggingOut:
            if (m_autoTestTicks > 40)
            {
                if (!sObjectAccessor.FindPlayer(m_autoTestGuid) &&
                    !FindBot(m_autoTestGuid) &&
                    BotSessionAdapter::GetHeadlessSessionState(m_autoTestGuid) == HeadlessSessionState::NotFound)
                {
                    TB_LOG_BASIC("TortoiseBots: AutoTest step 5 — re-login bot");
                    if (AddBot(m_autoTestAccount, m_autoTestGuid))
                    {
                        m_autoState = AutoState::Relogging;
                        m_autoTestTicks = 0;
                    }
                    else
                    {
                        sLog.outError("TortoiseBots: AutoTest could not queue fixture relogin");
                        FinishAutoTest(false);
                    }
                }
                else if (m_autoTestTicks > 400)
                {
                    sLog.outError("TortoiseBots: AutoTest logout timeout");
                    FinishAutoTest(false);
                }
            }
            break;
        case AutoState::Relogging:
            if (BotRecord* rec = FindBot(m_autoTestGuid))
            {
                if (rec->enteredWorld)
                {
                    TB_LOG_BASIC("TortoiseBots: AutoTest step 6 — bot re-entered world, lifecycle PASSED; cleaning up");
                    FinishAutoTest(true);
                }
                else if (m_autoTestTicks > 400)
                {
                    sLog.outError("TortoiseBots: AutoTest relog timeout");
                    FinishAutoTest(false);
                }
                else if (m_autoTestTicks % 40 == 0)
                {
                    ::Player* p = sObjectAccessor.FindPlayer(m_autoTestGuid);
                    HeadlessSessionState st = BotSessionAdapter::GetHeadlessSessionState(rec->characterGuid);
                    TB_LOG_DEBUG("TortoiseBots: AutoTest Relogging tick %u state %u pending %u player %s", m_autoTestTicks, static_cast<uint32>(st), st == HeadlessSessionState::Pending, p ? (p->IsInWorld() ? "IsInWorld" : "notInWorld") : "null");
                }
            }
            else if (m_autoTestTicks > 400)
            {
                sLog.outError("TortoiseBots: AutoTest relog lost its fixture");
                FinishAutoTest(false);
            }
            break;
        case AutoState::CleaningUp:
            if (!FindBot(m_autoTestGuid) &&
                !sObjectAccessor.FindPlayer(m_autoTestGuid) &&
                BotSessionAdapter::GetHeadlessSessionState(m_autoTestGuid) == HeadlessSessionState::NotFound)
            {
                TB_LOG_BASIC("TortoiseBots: AutoTest cleanup %s; diagnostic disabled",
                    m_autoTestPassed ? "PASSED" : "FAILED");
                m_autoTestEnabled = false;
                m_autoState = AutoState::Done;
            }
            else if (m_autoTestTicks > 400)
            {
                sLog.outError("TortoiseBots: AutoTest cleanup timed out; diagnostic disabled with lifecycle state still active");
                m_autoTestEnabled = false;
                m_autoState = AutoState::Done;
            }
            break;
        case AutoState::Done:
            break;
    }
}

} // namespace TortoiseBots

void TortoiseBots::BotManager::GetAiVisitInfo(uint32_t guidLow, uint32_t& visits, uint32_t& ageMs) const
{
    visits = 0;
    ageMs = 0;
    auto it = m_bots.find(guidLow);
    if (it == m_bots.end() || !it->second.lastAiUpdateMs)
        return;
    visits = it->second.aiVisits;
    ageMs = WorldTimer::getMSTimeDiff(it->second.lastAiUpdateMs, WorldTimer::getMSTime());
}
