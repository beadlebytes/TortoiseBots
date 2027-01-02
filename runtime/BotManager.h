#pragma once
#include <cstdint>
#include <string>
#include <unordered_map>
#include <memory>
#include <ctime>
#include <mutex>
#include <vector>
// pi-lens-ignore: clang:pp_file_not_found
#include "BotSlices.h"
#include "ObjectGuid.h"
#include "BotTurnScheduler.h"
#include "AdaptiveBudget.h"
#include "TurnWaitStats.h"
#include "WorldThreadQueue.h"
#ifndef MANGOS_OBJECT_GUID_H
// Lens/build fallback — core header not on analyzer include path.
enum { HIGHGUID_PLAYER = 0 };
class ObjectGuid {
public:
    ObjectGuid() {}
    ObjectGuid(uint32_t, uint32_t) {}
    bool IsEmpty() const { return true; }
    bool IsPlayer() const { return true; }
    uint32_t GetCounter() const { return 0; }
    uint64_t GetRawValue() const { return 0; }
    std::string GetString() const { return ""; }
    bool operator==(ObjectGuid const&) const { return true; }
    bool operator!=(ObjectGuid const&) const { return false; }
    void Clear() {}
};
#endif

class WorldSession;
class Player;
class WorldPacket;
class Unit;
class PlayerbotAI;

namespace TortoiseBots {
namespace FarPark { struct Viewer; struct Woken; enum class Awake; enum class Always; }
namespace NearStay { struct MarkFacts; }
namespace Director { struct NearPlayer; }

bool NormalizeHeadlessGmPresentation(::Player* bot);

enum class BotLifecycle
{
    PendingAdd,
    InWorld,
    Removing,
};

struct BotRecord
{
    uint32_t accountId = 0; // character account used by the Headless login
// pi-lens-ignore: clang:unknown_typename
    ObjectGuid characterGuid;
// pi-lens-ignore: clang:unknown_typename
    ObjectGuid masterGuid; // live owner/master for Follow
    // Durable owner account. Zero denotes an unowned/random runtime record and
    // retains the historical accountId fallback for diagnostics.
    uint32_t ownerAccountId = 0;
    uint32_t ticksInWorld = 0;
    bool enteredWorld = false;
    bool random = false;
    bool syncedInWorld = false;
    // pi-lens-ignore: no-bit-fields
    BotLifecycle lifecycle = BotLifecycle::PendingAdd;
};

struct OwnedCharacter
{
    uint32_t ownerAccountId = 0;
    uint32_t characterAccountId = 0;
// pi-lens-ignore: clang:unknown_typename
    ObjectGuid characterGuid;
// pi-lens-ignore: clang:unknown_typename
    ObjectGuid masterGuid;
    std::string name;
    uint8_t classId = 0;
    bool characterOnline = false; // informational only; Headless state is authoritative
    uint32_t mapId = 0;
    uint32_t zoneId = 0;
    uint32_t areaId = 0;
    float positionX = 0.0f;
    float positionY = 0.0f;
    float positionZ = 0.0f;
};

class PlayerbotAIAdapter;
struct BotEntry
{
    BotRecord record;
    std::unique_ptr<PlayerbotAIAdapter> aiAdapter;
    // Server time (WorldTimer ms) of this bot's last AI update; 0 = never.
    uint32_t lastAiUpdateMs = 0;
    // AI updates this bot has had since login (dashboard visit rate).
    uint32_t aiVisits = 0;
    // Teleport acks sent by UpdateBots, and how many left the near flag set.
    uint32_t teleportAcks = 0;
    uint32_t teleportAcksIgnored = 0;
    // Last SLOWBOT line for this bot (WorldTimer ms); throttles the log.
    uint32_t lastSlowLogMs = 0;
    // Immediate turns granted in a row for travel-pipeline steps.
    uint8_t followUps = 0;
    // Pool turn queue (BotTurnScheduler.h): when the next turn is due
    // (WorldTimer ms) and the situation it was scheduled for; a change of
    // situation makes the bot due at once.
    uint32_t turnDueMs = 0;
    TurnSituation turnSituation = TurnSituation::Normal;
    // No real player within PoolPassiveWakeYd at this pass's scan: the bot
    // may be scheduled as passive (read by the turn that follows the scan)
    bool passiveAllowed = false;
    // The wake wait (Cadence.h StampWake, WorldTimer ms, 0 = none pending), and whether the last scan or turn left
    // the bot attacked or in combat (a scan that finds it newly so stamps a wake).
    uint32_t wakeSeenMs = 0;
    bool scanAttacked = false;
    BotEntry() = default;
    ~BotEntry();
    BotEntry(BotEntry&&) = default;
    BotEntry& operator=(BotEntry&&) = default;
};

class BotManager
{
public:
    static BotManager& Instance();

    void OnWorldUpdate(uint32_t diff);
    void OnPlayerLogin(Player* player);
    void OnPlayerBeforeLogout(Player* player);
    void OnPlayerLogout(Player* player);
    // Issue #1043: checks the bot's current pet once per pet guid and moves a
    // pet that appeared out of the bot's sight, on another floor or far away
    // onto the bot (runtime/PetSpawnPolicy.h). Called on the world thread after
    // the bot's AI turn and, for a clearly misplaced pet, from the map-thread
    // player update hook; the two never run at the same time.
    static void CheckNewPetSpawn(::Player* bot, ::PlayerbotAI* ai);
    // Any thread: queue wanted guild public-note text for a bot (key = bot
    // guid raw). Map threads call this after computing the text; the world
    // thread applies it in DrainPublicNoteQueue. Newest text wins per bot.
    void QueuePublicNote(uint64_t botGuidRaw, std::string text);
    // `.bot make ... park` (BotParkPolicy.h): the bot gets no AI turn until it is bound (a group or a run), at most
    // BotPark::kParkMaxMs, except in a fight, dead or teleporting. World thread.
    void ParkBot(ObjectGuid guid);
    bool IsParked(ObjectGuid guid) const;
    // Off the world on paper (AiPlayerbot.LivingFarLod, FarParkPolicy.h). World thread.
    bool IsFarParked(uint32_t guidLow) const { return m_farParked.count(guidLow) != 0; }
    // Woken for a player by gryphon (AiPlayerbot.LivingAirArrive): in the air, or on its walk from the flight master.
    // World thread.
    bool IsArrivingByAir(uint32_t guidLow) const;
    // True, and counted, when the bot is on paper: a packet for it has no one to act on it.
    bool DropFarParkedPacket(uint32_t guidLow);
    void ReleaseToClient(Player* player);
    void Shutdown();

    // Manual control for testing — bool success; core owns Headless session
// pi-lens-ignore: clang:unknown_typename
    bool AddBot(uint32_t accountId, ObjectGuid guid, ObjectGuid masterGuid = ObjectGuid());
    bool AddRandomBot(uint32_t accountId, ObjectGuid guid);
// pi-lens-ignore: clang:unknown_typename
    bool AddBotWithMaster(uint32_t accountId, ObjectGuid guid, ObjectGuid masterGuid);
// pi-lens-ignore: clang:unknown_typename
    bool RemoveBot(ObjectGuid guid, bool save = true);
    // Post-rez rescue for random bots stuck where their level cannot survive.
    // Returns true when the bot was relocated to a validated level-fitting
    // point (death count reset). Fail-closed: any validation miss, non-random
    // record, master/group/BG membership, or disabled config keeps position.
    bool RelocateHopelessBot(::Player* bot);
    // Safety net for masterless pool bots below level 10 (LowbieGraveyardPolicy.h):
    // after any revive/teleport, a bot standing in an area rated above its
    // level goes back to its birthplace via homebind teleport (no hearth
    // cooldown) instead of walking. The home area must itself fit, so a
    // mis-set homebind can never bounce the bot somewhere worse. Fail-closed
    // like RelocateHopelessBot; no death count needed.
    bool SendStrandedLowbieHome(::Player* bot);
    // Time-based rescue for random bots stranded alive where their level
    // cannot survive (guarded towns etc. never produce the deaths that drive
    // RelocateHopelessBot). Same eligibility, +5 rule and destinations;
    // relocates after a grace period of continuous stranding.
    bool RelocateStrandedBot(::Player* bot);
    // Teleport to a validated point in a zone that fits the bot's level (the
    // pool's login scatter picker), for any bot. Level 10+, alive, fail-closed.
    bool TeleportToLevelFittingZone(::Player* bot);

    // Durable manual ownership is separate from the transient Headless record.
    // GetOwnedCharacters includes every undeleted same-account character plus
    // any explicit cross-account ownership rows, so offline alts remain
    // discoverable before their first Headless login.
    bool RegisterOwnedCharacter(uint32_t ownerAccountId, uint32_t characterAccountId,
        ObjectGuid characterGuid, ObjectGuid masterGuid);
    bool GetOwnedCharacter(ObjectGuid characterGuid, OwnedCharacter& result);
    std::vector<OwnedCharacter> GetOwnedCharacters(uint32_t ownerAccountId);

// pi-lens-ignore: clang:unknown_typename
    BotRecord* FindBot(ObjectGuid guid);
    // pi-lens-ignore: clang:unknown_typename
    bool IsBot(ObjectGuid guid) const;
    // Random bots are still module-owned records; this distinction keeps
    // population identity inside BotManager.
    bool IsRandomBot(ObjectGuid guid) const;
    // How long a pool bot's turn has been due and not yet served (0 when it
    // is not due or not a pool bot). The walk test leaves that time out of
    // its stuck and time-limit clocks: a bot that gets no turn does not move.
    uint32_t PoolTurnLateMs(ObjectGuid guid, uint32_t nowMs) const;

    // A bot is controllable only after the Headless session is active and the
    // adapter has registered a usable PlayerbotAI for the live Player.
    bool IsControllableBot(Player* player) const;

    // Snapshot of in-world bots owned by a master. Callers never receive the
    // manager's records or session pointers, only live Player identities.
    // World thread only (it walks the records the world thread mutates).
    std::vector<Player*> GetBotsForMaster(ObjectGuid masterGuid) const;
    // Any thread (issue #839): raw guids of the master's live bots as published
    // at the end of the last world update - at most one tick stale. Packet
    // hooks on the AsyncPackets / ChannelBroadcaster / map threads use this and
    // resolve each guid themselves; nothing here dereferences a Player.
    std::vector<uint64_t> GetBotGuidsForMasterAnyThread(ObjectGuid masterGuid) const;
    // Snapshot of every live module-owned bot for legacy holder adapters and
    // diagnostics. Ownership remains entirely inside BotManager.
    std::vector<Player*> GetAllBots() const;
    // The pool bots on paper (IsFarParked). They are not in the world. World thread.
    std::vector<Player*> GetFarParkedBots() const;
    // Brings one of them into the world for an event (EventHelpService): minYd to maxYd from the point, out of every
    // player's sight, with a walk to it. False: it stays on paper. The caller claims it at once and gives it its trip.
    bool LandFarParkedAround(uint32_t guidLow, uint32_t map, float x, float y, float z, float minYd, float maxYd, uint32_t nowMs);
    // The walk test's quiet world (WalkTestQuietPolicy.h): wakes a parked bot, one on this map first and none of a side to
    // avoid, and returns it, in the world at its paper spot and without a lease; the caller takes one at once. Null: none, or
    // the one picked could not be woken now. tried: the one picked, 0 if none. World thread.
    Player* LendFarParked(uint32_t mapId, bool avoidAlliance, bool avoidHorde, std::vector<uint32_t> const& passedOver,
        uint32_t nowMs, uint32_t& tried);
    bool ParkLentBot(uint32_t guidLow, uint32_t nowMs); // ... and back on paper, its lease given up before. False: not now
    bool FarParkOn(uint32_t nowMs) const;               // LivingWorld and LivingFarLod on and its map built: bots park, and can be lent
    uint32_t GetBotCount() const { return static_cast<uint32_t>(m_bots.size()); }
    // Diagnostics: AI updates so far and ms since the last one (0, 0 when unknown).
    void GetAiVisitInfo(uint32_t guidLow, uint32_t& visits, uint32_t& ageMs) const;

    // Native follow command and durable master ownership.
// pi-lens-ignore: clang:unknown_typename
    bool SetBotFollow(ObjectGuid botGuid, ObjectGuid masterGuid);
    // Durable ownership seam for module-owned group adoption/release. Normal
    // owners are Network players; a Headless owner is accepted only when it is
    // another module-owned fixture in the same runtime.
    // This updates the BotRecord and live PlayerbotAI pointer without
    // replacing the existing Headless session.
// pi-lens-ignore: clang:unknown_typename
    bool BindBotMaster(ObjectGuid botGuid, ObjectGuid masterGuid);
// pi-lens-ignore: clang:unknown_typename
    bool ClearBotMaster(ObjectGuid botGuid);

    // Deterministic regression check for AddBot -> immediate RemoveBot.
// pi-lens-ignore: clang:unknown_typename
    bool RunPendingAddRemoveTest(uint32_t accountId, ObjectGuid guid);

    // For the spike test: if enabled, automatically perform the 7 steps.
// pi-lens-ignore: clang:unknown_typename
    void SetAutoTestEnabled(bool enable, uint32_t accountId = 0, ObjectGuid guid = ObjectGuid());
    bool IsAutoTestEnabled() const { return m_autoTestEnabled; }

    // Strict runtime packet journey: Headless outgoing, Network-master
    // outgoing where applicable, and automatic mature invite acceptance.
    // Real Network incoming delivery remains a manual-client gate.
    void SetPacketBridgeTestEnabled(bool enable, uint32_t accountId = 0,
        ObjectGuid masterGuid = ObjectGuid(), ObjectGuid botGuid = ObjectGuid());

private:
    BotManager() = default;
    ~BotManager() = default;

    bool IsLiveHeadlessBot(BotEntry const& entry, Player* player) const;
    void FinishAutoTest(bool passed);
    void UpdateAutoTest(uint32_t diff);
    void UpdatePacketBridgeTest(uint32_t diff);
    void UpdateBots(uint32_t diff);
    // Guild public-note write queue (package 7): map threads only compute the
    // wanted note text and enqueue it; this drains the queue on the world
    // thread, where Guild state may be touched. Called from OnWorldUpdate.
    void DrainPublicNoteQueue();
    void PublishMasterView();
    void DetachOwnedBots(Player* master);
    void RebindOwnedBots(Player* master);


    std::unordered_map<uint32_t, BotEntry> m_bots; // key = guid counter
    BotSlices::Turn m_settledTurn;                 // AiPlayerbot.SettledBotSlices
    // Parked made bots (ParkBot; key = guid counter): since when, AI turns held, the name for the lines.
    struct ParkedBot
    {
        uint32_t sinceMs = 0;
        uint32_t held = 0;
        std::string name;
    };
    std::unordered_map<uint32_t, ParkedBot> m_parked;
    // Pool bots off the world on paper (LivingFarLod; key = guid counter), each with a Parked lease. World thread.
    struct FarParkedBot
    {
        uint32_t sinceMs = 0;
        uint32_t node = 0; // its paper spot (DirectorState::flashNodes)
        std::string name;
    };
    std::unordered_map<uint32_t, FarParkedBot> m_farParked;
    std::vector<uint32_t> m_farSweep;  // marks still to look at this sweep
    size_t m_farParkNext = 0;          // the park scan's place in the pool
    // Parks, wakes (at most LivingFarWakesPerTick) and the sweep of the marks; after the director's pass.
    void FarParkTick(std::vector<uint32_t> const& poolGuids, uint32_t nowMs);
    void MarkNearStay(uint32_t guidLow, uint32_t map, float x, float y, std::string const& landNode, uint32_t nowMs);
    void NearStayTick(uint32_t nowMs);
    NearStay::MarkFacts NearStayFacts(uint32_t guidLow, ::Player* bot, PlayerbotAI* ai) const;
    bool TryFarPark(uint32_t guidLow, std::vector<FarPark::Viewer> const& viewers, uint32_t nowMs);
    FarPark::Always FarAlwaysAwake(uint32_t guidLow) const;
    bool FarParkClaimed(uint32_t guidLow, ::Player* bot, BotEntry const& entry) const; // a parked bot: something else wants it awake
    float FarParkFromYd(uint32_t guidLow, uint32_t nowMs) const;
    FarPark::Awake FarAwakeReason(uint32_t guidLow, std::vector<FarPark::Viewer> const& viewers); // log only
    FarPark::Woken CountFarWoken(); // log only
    bool WakeFarParkedNear(uint32_t guidLow, uint32_t playerGuid, uint32_t nowMs);
    // ... by gryphon instead (LivingAirArrive). False: nothing was touched, it lands on the ground.
    bool WakeFarParkedByAir(uint32_t guidLow, Director::NearPlayer const& p, std::vector<uint32_t> const& goals,
        std::vector<FarPark::Viewer> const& viewers, uint32_t nowMs);
    void AirFlightsTick(uint32_t nowMs); // the bots it put in the air: down, gone or overdue
    bool WakeFarParkedAtPaper(uint32_t guidLow, char const* how, uint32_t nowMs);
    bool LandFarParked(uint32_t guidLow, uint32_t node, char const* how, uint32_t playerGuid, uint32_t nowMs,
        float const* placeZ = nullptr, // the player's height, for dz= on the log line
        std::string const& sight = {}, // FarPark::SightText of the landing's sight check; empty: there was none
        std::string const& pick = " kind=- gapMs=-"); // LivingSpotExtra: what the point stands at, the wait it set
    void DropFarPark(uint32_t guidLow); // the mark and its lease, nothing else
    // Issue #839: master -> live bot guids for packet hooks off the world
    // thread; rebuilt from m_bots at the end of every OnWorldUpdate.
    MasterBotView m_masterView;
    // Wanted public-note text per bot (key = bot guid raw). Map threads assign
    // under the lock; the world-thread drain swaps the map out and applies it.
    // Newest text wins per bot; other bots' entries are never touched.
    mutable std::mutex m_publicNoteMutex;
    std::unordered_map<uint64_t, std::string> m_pendingPublicNotes;
    // Reentrancy guard for AI-driven removal. PlayerbotAI::UpdateAIInternal can
    // request its own removal (stunned/idle logout path) while its Update is on
    // the stack inside UpdateBots. Stopping the Headless session synchronously
    // there deletes the PlayerbotAI (`this`) via the logout hooks and erases
    // the BotEntry mid-update (SIGSEGV on return into UpdateBots). While the
    // guard is set, RemoveBot only marks Removing and queues the request; the
    // queue drains after the update loop leaves every AI stack.
    bool m_inBotUpdate = false;
    struct PendingBotRemoval
    {
        ObjectGuid characterGuid;
        bool save = true;
    };
    std::vector<PendingBotRemoval> m_pendingBotRemovals;
    // Due pool turns collected each UpdateBots pass (kept to reuse the
    // allocation; see BotTurnScheduler.h).
    std::vector<DueTurn> m_dueTurns;
    // Self-tuning tick budget: fed the measured world tick each pass, hands
    // back the effective pool/combat budgets. Lazily re-synced when the
    // operator's target or ceilings change (restart-only keys, so once).
    AdaptiveBudget m_adaptiveBudget{50, 10000, 15000};
    uint32_t m_adaptiveTargetMs = 50;
    uint64_t m_adaptivePoolCeilingUs = 10000;
    uint64_t m_adaptiveCombatCeilingUs = 15000;
    // How long the last pool turn loop ran (ms): the part of the world tick
    // the controller can cut.
    uint32_t m_lastPoolTurnsMs = 0;
    // BOTPERF window: UpdateBots pass cost accumulated over ~30 s of tick time.
    uint64_t m_perfPassUsSum = 0;
    uint64_t m_perfPassUsMax = 0;
    uint32_t m_perfPassCount = 0;
    uint32_t m_perfElapsedMs = 0;
    // BOTPERF window: pool turns served and how late they ran (ms past due).
    uint32_t m_perfTurns = 0;
    uint64_t m_perfLateMsSum = 0;
    uint32_t m_perfLateMsMax = 0;
    // Same window: time spent inside the turn loop, and lateness by situation.
    uint64_t m_perfTurnLoopUsSum = 0;
    uint32_t m_perfCombatTurns = 0;
    uint64_t m_perfCombatLateMsSum = 0;
    uint32_t m_perfOtherTurns = 0;
    uint64_t m_perfOtherLateMsSum = 0;
    // Same window: how late served turns ran, with a percentile, for all
    // pool turns, combat turns, and turns near / far from a real player
    // (TurnWaitStats.h). Near is measured by the telemetry radius even when
    // PoolNearPlayerYd is off, so both settings can be compared.
    TurnWaitStats m_perfWaitAll;
    TurnWaitStats m_perfWaitCombat;
    TurnWaitStats m_perfWaitNear;
    TurnWaitStats m_perfWaitFar;
    // Same window: demand against supply. Due turns and turns left unserved
    // summed over the passes, and the longest wait among the bots a pass
    // did not reach (served-turn lateness alone never shows those).
    uint64_t m_perfDueSum = 0;
    uint64_t m_perfUnservedSum = 0;
    uint64_t m_perfNearUnservedSum = 0;
    uint32_t m_perfUnservedLateMsMax = 0;
    // Same window: turns served to passive (sleeping) bots, and sleeping bots
    // made due at once by a chat order or a request (invite, trade, duel,
    // resurrection, summon). A real player coming within range wakes through
    // the change of situation instead and is not counted here.
    uint32_t m_perfPassiveTurns = 0;
    uint32_t m_perfWakeRequests = 0;
    // BOTINST window (AiPlayerbot.TurnProfile): the pool turns of the bots in
    // each dungeon copy, keyed map id << 32 | instance id.
    struct InstanceTurnPerf
    {
        uint64_t botPasses = 0; // bots in the copy, summed over the passes
        uint32_t turns = 0;
        uint32_t combatTurns = 0;
        uint64_t turnUsSum = 0;
        uint32_t turnUsMax = 0;
        uint32_t anyGuidLow = 0; // one of its bots: names the group's leader
    };
    std::unordered_map<uint64_t, InstanceTurnPerf> m_perfInstance;
    // Action-count snapshot cadence: cumulative per-(class, action) CSV dump
    // every 5 minutes of tick time (AiPlayerbot.ActionCountsLog only).
    uint32_t m_actionCountsElapsedMs = 0;
    bool m_autoTestEnabled = false;
    uint32_t m_autoTestAccount = 0;
// pi-lens-ignore: clang:unknown_typename
    ObjectGuid m_autoTestGuid;
    uint32_t m_autoTestTicks = 0;
    enum class AutoState { Idle, LoggingIn, InWorld, Saving, LoggingOut, Relogging, CleaningUp, Done };
    AutoState m_autoState = AutoState::Idle;
    bool m_autoTestPassed = false;
    bool m_packetTestEnabled = false;
    uint32_t m_packetTestAccount = 0;
    ObjectGuid m_packetTestMasterGuid;
    ObjectGuid m_packetTestBotGuid;
    uint32_t m_packetTestTicks = 0;
    // Dead-bot sweep (module-side safety net, independent of the pool AI
    // rotation): releases stuck corpses and revives stalled ghosts that never
    // got an AI tick. Own cadence from OnWorldUpdate, so a starved pool budget
    // cannot strand the dead.
    void SweepDeadBots(uint32_t diff);
    uint32_t m_deadSweepElapsedMs = 0;
    // First-seen timestamps (time(nullptr)) for dead bots awaiting release /
    // revive. A bot seen alive (or gone) drops out; only a bot dead across the
    // whole grace window is touched. Key = guid counter.
    std::unordered_map<uint32_t, time_t> m_deadSince;
    // First-seen timestamps for bots the sweep found mid-teleport; a bot seen
    // out of teleport drops out. Feeds the "stuck teleport" diagnostic line.
    std::unordered_map<uint32_t, time_t> m_teleportSince;
    void SweepStrandedBots(uint32_t diff);
    uint32_t m_strandedSweepElapsedMs = 0;
    std::unordered_map<uint32_t, time_t> m_strandedSince; // key = guid counter
    void SweepAbandonedInstanceBots(uint32_t diff);
    uint32_t m_instanceSweepElapsedMs = 0;
    std::unordered_map<uint32_t, time_t> m_abandonedInstanceSince; // key = guid counter
    void SweepOrphanedBotGroups(uint32_t diff);
    uint32_t m_orphanedGroupSweepElapsedMs = 0;
    void SweepEmptyGroups(uint32_t diff);
    uint32_t m_emptyGroupSweepElapsedMs = 0;
    std::unordered_map<uint32_t, time_t> m_orphanedGroupSince; // key = guid counter
    uint8_t m_packetTestStage = 0;
};
} // namespace TortoiseBots
