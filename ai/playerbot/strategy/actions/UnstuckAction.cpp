#include <map>

#include "playerbot/playerbot.h"
#include "UnstuckAction.h"
#include "runtime/T4ParallelAudit.h"
#include "playerbot/policy/travel/LongStuckRescuePolicy.h"
#include "playerbot/policy/travel/GraveyardTeleportPolicy.h"
#include "playerbot/TravelRepickPolicy.h"
#include "playerbot/policy/combat/CombatStuckPolicy.h"
#include "playerbot/TravelMgr.h"
#include "playerbot/LootObjectStack.h"
#include "runtime/BotManager.h"
#include "runtime/BotOverrides.h"
#include "runtime/CommandedGroupQuery.h"

using namespace ai;

// R152 crash (2026-12-19 21:57, bad_alloc from a freed destination's vtable): a TemporaryTravelDestination is owned
// by the target that holds it, and Reset(true) (SetNullTravelTarget -> SetTarget) deletes it. The stuck-keep paths
// below save the destination, reset and put it back, so a steered bot (the director's forced trips) kept a freed
// pointer. Hold a copy instead: position and radius only, as the director builds them; pos follows the copy when it pointed
// inside the old one.
static void DetachTemporaryDestination(TravelDestination*& dest, WorldPosition*& pos)
{
    auto* const temp = dynamic_cast<TemporaryTravelDestination*>(dest);
    if (!temp)
        return;
    bool const posInside = pos == temp->getPosition();
    auto* const copy = new TemporaryTravelDestination(*temp->getPosition());
    copy->SetRadiusMin(temp->GetRadiusMin()); // the walk test sets its own
    if (posInside)
        pos = copy->getPosition();
    dest = copy;
}

// A random bot's homebind is usually still its racial starting inn: hearthing a level 40
// bot "unstuck" parked it in Elwynn for good (2042 hearths in 4.7 h on a live realm).
// Hearth only while home is somewhere the bot has a reason to go: an area it has not
// outgrown, and far enough away that the teleport actually moves it.
static bool HearthLeadsSomewhereUseful(PlayerbotAI* ai, Player* bot)
{
    if (ai->HasRealPlayerMaster())
        return true;

    // A level 1 bot's whole starting zone is a few hundred yards wide, so hearthing
    // "unstuck" landed it next to where it already stood - and the 10-minute
    // "move long stuck" timer then called another one (478 hearths/100 min, 95% of them
    // within 300 yd of the bot's own homebind, 2026-09-29). Too close to be a rescue:
    // the unstuck chain repops to the nearest graveyard instead, which costs no
    // hearthstone cooldown. 0 disables the gate.
    if (sPlayerbotAIConfig.unstuckHearthMinDistance > 0.0f)
    {
        WorldPosition const home = bot->GetHomeBindLocation();
        if (home.isValid() && WorldPosition(bot).fDist(home) < sPlayerbotAIConfig.unstuckHearthMinDistance)
            return false;
    }

    if (!sPlayerbotAIConfig.unstuckHearthLevelFit)
        return true;

    int32 homeLevel = 0;
    if (!sTravelMgr.TryGetValidatedAreaLevel(bot->GetHomeBindAreaId(), homeLevel))
        return false;

    return homeLevel + 10 >= (int32)bot->GetLevel();
}

// The long-stuck rescue: hearth when its homebind leads somewhere useful,
// otherwise repop - which relocates the bot and nulls its travel target, so a
// fresh destination can be picked. The hearthstone action returns false
// whenever the cast does not start (blocked item/spell state) and the old
// `return DoSpecificAction("hearthstone")` ended the rescue there. The
// "hearth attempt anchor" that gates the next trip is only recorded once a cast
// starts, so the same non-cast was retried every five seconds forever and the
// repop fallback was unreachable. The same failure hides one level down: the
// repop action runs through the engine gates (MovementAction::isPossible, i.e.
// PlayerbotAI::CanMove), which fails on exactly the bots that need the rescue
// most - rooted, stunned, feared or otherwise immobile - so the action returns
// IMPOSSIBLE/USELESS without moving and LongStuckRescue would fire again
// forever on the same coordinate. Live 2026-10-02 pool: 74 of the 90 bots
// that logged "move long stuck" produced no UseHearthStoneAction and no
// RepopAction row (Crurcar at POINT(-14401.71 6560.12) fired 5 trips over 2 h
// without moving). The last resort below teleports the bot directly instead:
// a teleport needs no movement precondition, so the bot always ends up
// somewhere else - the nearest graveyard, or its homebind when it is already
// standing next to its graveyard.
// Diag (planner 2026-12-19, temp; the mover split): where a long-stuck rescue sends the bot ("hearth dest": its
// homebind, the cast only started; repop and the fallback: the teleport's destination). Runs only in a serial turn
// (UnstuckAction::Execute hands a parallel-phase call to one), so the terrain lookup never holds a worker phase.
static void LogUnstuckDestination(Player* bot, char const* kind, uint32 mapId, float x, float y, float z)
{
    uint32 const areaId = sTerrainMgr.GetAreaId(mapId, x, y, z);
    AreaTableEntry const* const area = areaId ? AreaEntry::GetById(areaId) : nullptr;
    int32 areaLevel = 0;
    bool const known = areaId && sTravelMgr.TryGetValidatedAreaLevel(areaId, areaLevel);
    sLog.outString("TortoiseBots: unstuck %s %s level %u to map %u area %u (%s) areaLevel %s",
        kind, bot->GetName(), bot->GetLevel(), mapId, areaId, area && area->Name ? area->Name : "-",
        known ? std::to_string(areaLevel).c_str() : "n/a");
}

// The teleport destination stays on the Player after a trip: read it only while a teleport is pending (a repop that
// only resurrected in place, or failed first, would print the previous trip).
static void LogUnstuckTeleport(Player* bot, char const* kind)
{
    if (!bot->IsBeingTeleported())
    {
        sLog.outString("TortoiseBots: unstuck %s no teleport %s level %u at map %u area %u (%.1f %.1f %.1f)",
            kind, bot->GetName(), bot->GetLevel(), bot->GetMapId(), bot->GetAreaId(),
            bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ());
        return;
    }
    WorldLocation const& dest = bot->GetTeleportDest();
    LogUnstuckDestination(bot, kind, dest.mapId, dest.x, dest.y, dest.z);
}

static bool LongStuckFallbackTeleport(PlayerbotAI* ai, Player* bot, Player* master)
{
    AiObjectContext* context = ai->GetAiObjectContext();

    // Battleground bots and bots that belong to a real player (owned alts and
    // hires, even while the player is offline) are their player's business:
    // never yank them.
    if (bot->InBattleGround() || ai->HasRealPlayerMaster())
        return false;

    WorldPosition const botPos(bot);
    WorldPosition home = bot->GetHomeBindLocation();
    WorldSafeLocsEntry const* grave = sObjectMgr.GetClosestGraveYard(
        bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(), bot->GetMapId(), bot->GetTeam());
    // Same guard as RepopAction: the core lookup can return a graveyard on
    // another map (entryFar) or thousands of yards away when the bot's zone
    // links nothing usable (GraveyardTeleportPolicy.h). Such a pick is not a
    // rescue target - drop it so the policy below degrades to homebind.
    if (grave && !IsUsableGraveyardTarget(true, grave->map_id == bot->GetMapId(),
        botPos.fDist(WorldPosition(grave))))
    {
        sLog.outDetail("Unstuck: nearest graveyard for bot #%d <%s> is off-map/far (map %u), using homebind instead",
            bot->GetGUIDLow(), bot->GetName(), grave->map_id);
        grave = nullptr;
    }
    float const graveDist = grave
        ? botPos.fDist(WorldPosition(grave)) : 0.0f;
    float const homeDist = home.isValid() ? botPos.fDist(home) : 0.0f;
    switch (PickLongStuckFallbackTarget(true, grave != nullptr, graveDist, homeDist))
    {
        case LongStuckFallbackTarget::Graveyard:
            break;
        case LongStuckFallbackTarget::Homebind:
            grave = nullptr;
            break;
        default:
            return false;
    }

    TravelTarget* travelTarget = AI_VALUE(TravelTarget*, "travel target");
    if (travelTarget)
    {
        sTravelMgr.SetNullTravelTarget(travelTarget);
        RESET_AI_VALUE(bool, "travel target active");
    }
    RESET_AI_VALUE(WorldPosition, "current position");

    // "combat long stuck" also lands here: drop the old fight like
    // RepopAction::Execute does, or the bot arrives still chasing it.
    SET_AI_VALUE(Unit*, "old target", nullptr);
    SET_AI_VALUE(Unit*, "current target", nullptr);
    SET_AI_VALUE(Unit*, "pull target", nullptr);
    RESET_AI_VALUE(bool, "combat::self target");
    bot->SetSelectionGuid(ObjectGuid());

    // Leave a transport first: RemovePassenger keeps MOVEFLAG_ONTRANSPORT, and a
    // stale flag with no transport freezes the bot (issue #216).
    if (bot->GetTransport())
    {
        bot->GetTransport()->RemovePassenger(bot);
        bot->m_movementInfo.RemoveMovementFlag(MOVEFLAG_ONTRANSPORT);
    }

    bool moved = false;
    if (grave)
    {
        moved = bot->TeleportTo(grave->map_id, grave->x, grave->y, grave->z, 0.0f);
        if (moved)
        {
            sPlayerbotAIConfig.logEvent(ai, "LongStuckFallback", "graveyard", master ? master->GetName() : "");
            LogUnstuckDestination(bot, "graveyard", grave->map_id, grave->x, grave->y, grave->z);
        }
        // A sub-10 pool bot landed above its level (valley GY in the next
        // town) goes straight home (LowbieGraveyardPolicy.h).
        if (moved)
            TortoiseBots::BotManager::Instance().SendStrandedLowbieHome(bot);
    }
    else
    {
        // A rescue, not a hearth: keep the hearthstone cooldown untouched.
        moved = bot->TeleportToHomebind(0, false);
        if (moved)
        {
            sPlayerbotAIConfig.logEvent(ai, "LongStuckFallback", "homebind", master ? master->GetName() : "");
            LogUnstuckDestination(bot, "homebind", home.getMapId(), home.getX(), home.getY(), home.getZ());
        }
    }
    if (!moved)
        return false;
    bot->SaveToDB();
    ai->TellDebug(master, "Unstuck: long-stuck fallback teleport relocated the bot.", "debug unstuck");
    return true;
}

static bool LongStuckRescue(PlayerbotAI* ai, Event& event, Player* bot, Player* master, bool hearthAttemptLeftBotInPlace)
{
    AiObjectContext* context = ai->GetAiObjectContext();

    // A run owns its bots' way (RunGroupKeep): the hearth, repop or fallback teleport would take a bot of a bound
    // party out of the instance and its group (R105 04:17:44: the paused lead Alyria repopped to Teldrassil and left
    // its party, which ended the run). The run's own stuck handling and the driver decide instead.
    if (TortoiseBots::BotCommands::RunGroupKeepOn() && TortoiseBots::BotCommands::KeepsRunGroup(bot))
    {
        static uint32 lastLineMs = 0;
        uint32 const nowMs = WorldTimer::getMSTime();
        if (!lastLineMs || WorldTimer::getMSTimeDiff(lastLineMs, nowMs) >= 10000)
        {
            lastLineMs = nowMs ? nowMs : 1;
            sLog.outString("TortoiseBots: run group keep: %s long stuck in a run's party: no hearth, repop or teleport",
                bot->GetName());
        }
        return false;
    }

    if (AI_VALUE2(bool, "action useful", "hearthstone") && bot->IsAlive() &&
        !hearthAttemptLeftBotInPlace && HearthLeadsSomewhereUseful(ai, bot))
    {
        if (ai->DoSpecificAction("hearthstone", event, true))
        {
            WorldPosition const home = bot->GetHomeBindLocation();
            LogUnstuckDestination(bot, "hearth dest", home.getMapId(), home.getX(), home.getY(), home.getZ());
            return true;
        }

        ai->TellDebug(master, "Unstuck: hearthstone did not cast, falling back to repop.", "debug unstuck");
    }

    if (ai->DoSpecificAction("repop", event, true))
    {
        LogUnstuckTeleport(bot, "repop");
        return true;
    }

    ai->TellDebug(master, "Unstuck: repop did not move the bot, teleporting to a safe spot.", "debug unstuck");
    return LongStuckFallbackTeleport(ai, bot, master);
}

// The combat-stuck give-up (m-stuck section 5.3): a bare reset left the
// combat order armed, so the bot re-engaged the same wedged mob and the
// trip fired again 5 s later. Blacklist the combat target the way
// ReachTargetAction does (guid + creature kind, five minutes) and drop the
// order with it, so target selection and grind picks steer elsewhere. The
// order clear must come after the blacklist snapshot: Reset clears the same
// values, and a "current target" that survives the reset keeps the bot in
// combat with a creature it just gave up on. Corpses and the bot itself are
// never blacklisted; a corpse stays targeted for looting.
static void GiveUpCombatStuckTarget(PlayerbotAI* ai, Player* bot)
{
    AiObjectContext* context = ai->GetAiObjectContext();

    Unit* target = AI_VALUE(Unit*, "current target");
    ObjectGuid attackGuid = AI_VALUE(ObjectGuid, "attack target");
    if (!target && attackGuid)
        target = ai->GetUnit(attackGuid);
    if (!ShouldGiveUpCombatStuckTarget(target != nullptr,
        target && !sServerFacade.UnitIsDead(target), target == bot,
        target && target->GetVictim() == bot))
        return;

    uint32 const nowMs = WorldTimer::getMSTime();
    uint32 const expiresAt = CombatStuckBlacklistExpiry(nowMs);
    context->GetValue<std::map<ObjectGuid, uint32>&>("unreachable targets")->Get()[target->getObjectGuid()] = expiresAt;
    if (ShouldBlacklistCombatStuckEntry(target->IsCreature()))
        context->GetValue<std::map<uint32, uint32>&>("unreachable entries")->Get()[target->GetEntry()] = expiresAt;

    std::string const targetName = target->GetName();
    uint32 const targetEntry = target->IsCreature() ? target->GetEntry() : 0;
    float const distanceToTarget = bot->GetDistance(target);
    bool const inLos = bot->IsWithinLOSInMap(target, true);
    context->GetValue<ObjectGuid>("attack target")->Set(ObjectGuid());
    context->GetValue<ObjectGuid>("explicit attack target")->Set(ObjectGuid());
    context->GetValue<Unit*>("current target")->Set(nullptr);
    bot->AttackStop();

    std::ostringstream giveUpInfo;
    giveUpInfo << CombatStuckGiveUpReason();
    if (targetEntry)
        giveUpInfo << "|entry=" << targetEntry;
    giveUpInfo << "|dist=" << static_cast<int>(distanceToTarget)
        << "|los=" << (inLos ? "1" : "0");
    sPlayerbotAIConfig.logEvent(ai, "ReachGiveUp", targetName, giveUpInfo.str());
    ai->TellDebug(ai->GetMaster(), "Giving up on " + targetName + " - combat stuck, no progress for 5 min", "debug move");
}

// UnstuckTrip volume control. MoveStuckTrigger polls every 5 s and counts a bot
// as stuck while it moves under 50 yd in 10 minutes or stands still for 5, so
// slow-grinding bots keep it active for hours: per-trip logging wrote ~200 rows
// per bot per hour - 915,558 rows, 92 MB of a 125 MB bot_events.csv (74%) in
// 9 h. One row per stuck episode instead: a new episode starts when the bot has
// really moved (50 yd, the trigger's own no-progress bound) and a liveness row
// keeps a marathon episode visible every 30 minutes. Replayed over those 9 h the
// rule writes 7,147 rows. The trigger source is deliberately NOT an episode
// boundary - a wedged bot flaps between "move stuck" and "combat stuck" every
// few ticks, and counting that as a new episode alone left 74k rows.
static constexpr time_t UNSTUCK_LOG_WINDOW = 30 * MINUTE;
static constexpr float UNSTUCK_LOG_PROGRESS = 50.0f;

bool UnstuckAction::Execute(Event& event)
{
    std::string source = event.GetSource();
    Player* bot = ai->GetBot();
    Player* master = ai->GetMaster();

    // A bot in game-master mode is held by a tool (the swarm walk test): every rescue here
    // (hearth, repop, graveyard or homebind teleport) would carry it off mid-test. Same rule as
    // MoveToTravelTargetAction::TryRescueNoPathTrap.
    if (bot->IsGameMaster())
        return false;

    // T4s S-a: every rescue here (hearth, repop, a graveyard or homebind teleport, SaveToDB) is a world-thread step;
    // the bot's next turn, which the ask puts in the serial rest, runs it.
    // (T5-W W1: an observe-only turn counts the ask and runs on.)
    if (TortoiseBots::T4::DeferToSerialTurn(bot->GetGUIDLow(), "unstuck"))
        return false;

    // UseHearthStoneAction records where a hearthstone cast started. A cast that gets
    // interrupted never moves the bot, and its position timer keeps running, so the
    // "long stuck" rescue below would fire the same cast again seconds later, on the
    // same spot, forever. Once one attempt has been made from here without the bot
    // leaving, the hearth has nothing left to offer and the chain repops instead
    // (which relocates the bot and ends the stuck episode).
    WorldPosition const hearthAnchor = AI_VALUE2(WorldPosition, "custom position", "hearth attempt anchor");
    bool const hearthAttemptLeftBotInPlace = hearthAnchor.isValid() &&
        WorldPosition(bot).fDist(hearthAnchor) < sPlayerbotAIConfig.tooCloseDistance;

    // Trips swallowed since the previous row ride in the second field. State
    // lives in the facade value store, like "stuck keep count".
    time_t const lastLogged = AI_VALUE2(time_t, "manual time", "unstuck trip logged at");
    WorldPosition const lastAnchor = AI_VALUE2(WorldPosition, "custom position", "unstuck trip anchor");
    int32 repeats = AI_VALUE2(int32, "manual int", "unstuck trip repeats");

    bool const newEpisode = lastLogged == 0 ||
        WorldPosition(bot).sqDistance(lastAnchor) > UNSTUCK_LOG_PROGRESS * UNSTUCK_LOG_PROGRESS;

    if (newEpisode || time(0) - lastLogged >= UNSTUCK_LOG_WINDOW)
    {
        // Planner diag (the long-stuck wave, 14% of bots repop ~19 min after login): the 4th field is the bot's last 15
        // minutes: its turns, the passive strategy, AllowActivity (asleep = 0), area and level now, how far it moved
        // (path = the minute starts summed, net = straight; -1 = not on this map in the window) and the last 3
        // actions (newest first; the newest is this unstuck run). Temp (telemetry register).
        uint32 const nowMin = static_cast<uint32>(time(0) / 60);
        float path15 = -1.0f, net15 = -1.0f;
        ai->RecentTurns().Moved(nowMin, bot->GetMapId(), bot->GetPositionX(), bot->GetPositionY(), path15, net15);
        // S1-lite (Jeff 2026-12-19): map= zone= area= so stuck spots rank by zone and sub-area (the row's POINT
        // column carries no map). Zone: the cached id (the director's); area: a fresh lookup (rare rows).
        char diag[192];
        snprintf(diag, sizeof(diag), "turns15=%u passive=%d active=%d map=%u zone=%u area=%u level=%u path15=%.0f "
            "net15=%.0f ", ai->RecentTurns().Turns(nowMin),
            ai->HasStrategy("passive", BotState::BOT_STATE_NON_COMBAT) ? 1 : 0,
            ai->AllowActivity(ALL_ACTIVITY) ? 1 : 0, bot->GetMapId(), bot->GetCachedZoneId(), bot->GetAreaId(),
            uint32(bot->GetLevel()), path15, net15);
        // H-mover diag (R145 split): the travel target's state and distance, the loot that holds the travel mover
        // (stack entries within lootDistance; hold = the nearest is lootable, the mover's stand-down), and the
        // watched movers' 15-minute outcomes. Inserted before last= (its names hold spaces, so it stays last).
        char const* travelState = "none";
        float travelDist = -1.0f;
        if (TravelTarget* const travel = AI_VALUE(TravelTarget*, "travel target"))
        {
            switch (travel->GetStatus())
            {
                case TravelStatus::TRAVEL_STATUS_NONE: travelState = "none"; break;
                case TravelStatus::TRAVEL_STATUS_PREPARE: travelState = "prepare"; break;
                case TravelStatus::TRAVEL_STATUS_READY: travelState = "ready"; break;
                case TravelStatus::TRAVEL_STATUS_TRAVEL: travelState = "traveling"; break;
                case TravelStatus::TRAVEL_STATUS_WORK: travelState = "work"; break;
                case TravelStatus::TRAVEL_STATUS_COOLDOWN: travelState = "cooldown"; break;
                case TravelStatus::TRAVEL_STATUS_EXPIRED: travelState = "expired"; break;
                default: travelState = "?"; break;
            }
            if (travel->GetStatus() != TravelStatus::TRAVEL_STATUS_NONE && travel->getPosition() &&
                travel->getPosition()->getMapId() == bot->GetMapId())
                travelDist = travel->Distance(bot);
        }
        uint32 lootNear = 0;
        bool lootHold = false;
        if (LootObjectStack* const loot = AI_VALUE(LootObjectStack*, "available loot"))
        {
            std::vector<LootObject> nearLoot = loot->OrderByDistance(sPlayerbotAIConfig.lootDistance);
            lootNear = static_cast<uint32>(nearLoot.size());
            lootHold = !nearLoot.empty() && nearLoot.front().IsLootPossible(bot);
        }
        char mover[96];
        snprintf(mover, sizeof(mover), "travel=%s:%.0f loot=%u hold=%d ", travelState, travelDist, lootNear, lootHold ? 1 : 0);
        std::string const outcomes = ai->RecentMoverOutcomes().Format(nowMin);
        sPlayerbotAIConfig.logEvent(ai, "UnstuckTrip", source, std::to_string(repeats),
            std::string("band=") + ai->CadenceBandName(), // LOD A/B: far stuck trips per bot-hour (planner)
            std::string(diag) + mover + outcomes + " last=" + ai->LastActionNames());
        SET_AI_VALUE2(WorldPosition, "custom position", "unstuck trip anchor", WorldPosition(bot));
        SET_AI_VALUE2(time_t, "manual time", "unstuck trip logged at", time(0));
        repeats = 0;
    }
    else
        ++repeats;

    SET_AI_VALUE2(int32, "manual int", "unstuck trip repeats", repeats);

    // Default action if no specific source is matched
    if (source.empty())
    {
        ai->TellDebug(master, "Unstuck: No specific source, resetting.", "debug unstuck");
        return ai->DoSpecificAction("reset", event, true);
    }

    // Handle move stuck scenarios
    if (source.find("move stuck") != std::string::npos)
    {
        ai->TellDebug(master, "Unstuck: Move stuck detected, resetting.", "debug unstuck");
        SET_AI_VALUE2(time_t, "manual time", "move stuck reset at", time(0));

        // The reset below nulls the travel target (PlayerbotAI::Reset(true)).
        // A sticky need - e.g. an unvisited class trainer - then re-requests the
        // same destination within seconds while the bot never moves: live bots
        // re-picked 'trainer class' every ~5 s (this trigger's poll interval)
        // instead of walking there. mod-playerbots' stuck reset never touches
        // travel, so keep an active target across the reset - but bounded: a
        // bot wedged in geometry dispatches movement fine (MoveTo true,
        // retries decay), so an unbounded keep runs the same wall forever.
        // After 3 consecutive stuck resets without real progress (30+ yd from
        // where the keep streak started) the target is retired properly -
        // nulled with its purpose blacklisted (see MoveToTravelTargetAction) -
        // so other purposes (vendor/repair/quest/grind) keep working and the
        // long-stuck hearth/repop path can fire. Fresh targets and real
        // progress reset the streak.
        // Only a trip still under way is kept: a target in its work or cooldown
        // state means the bot already arrived, and restoring it restarted the
        // five-minute work clock, so the bot stood at the npc for another round.
        TravelTarget* travelTarget = AI_VALUE(TravelTarget*, "travel target");
        bool const keepTravel = travelTarget && travelTarget->IsActive() &&
            (travelTarget->GetStatus() == TravelStatus::TRAVEL_STATUS_READY ||
             travelTarget->GetStatus() == TravelStatus::TRAVEL_STATUS_TRAVEL) &&
            travelTarget->GetDestination() && travelTarget->getPosition() &&
            typeid(*travelTarget->GetDestination()) != typeid(NullTravelDestination);
        int32 stuckKeeps = AI_VALUE2(int32, "manual int", "stuck keep count");
        WorldPosition stuckAnchor = AI_VALUE2(WorldPosition, "custom position", "stuck keep anchor");
        if (!keepTravel)
        {
            SET_AI_VALUE2(int32, "manual int", "stuck keep count", 0);
            // Targetless and still for 5+ min: every purpose search already
            // came back empty and parked, and the quest errand's 10-min park
            // is the longest pole (grind/gather re-search every ~1 min). The
            // wait proved nothing new will arrive, so cap the quest park at
            // the 1-min rhythm the other purposes use: the next pool visit
            // may re-search instead of standing out the full ten minutes.
            // Permission to search only: the search gates (sieve, kind
            // blacklist, route, danger) still refuse unreachable spots, so
            // no wedged destination can be re-armed from here. Live
            // night2 pool: 52/145 frozen bots targetless with all searches
            // emptying, quest parked 10 min while grind re-tried every 1.
            time_t const questParkUntil = AI_VALUE2(time_t, "manual time", "no travel purpose until::quest");
            time_t const now = time(0);
            if (questParkUntil > now + MINUTE)
                SET_AI_VALUE2(time_t, "manual time", "no travel purpose until::quest", now + MINUTE);
            return ai->DoSpecificAction("reset", event, true);
        }
        if (stuckKeeps >= 3 && WorldPosition(bot).sqDistance(stuckAnchor) < 30.0f * 30.0f)
        {
            // No progress across 3 keeps (~15+ min stuck): retire the target
            // instead of preserving it. Null + time-boxed blacklist of the
            // purpose for 5 min so the same destination is not re-picked at
            // once; anything else can still be requested immediately. Filed
            // under the park key the request gate reads back (see the drop
            // path in MoveToTravelTargetAction); the park survives picks of
            // other purposes.
            std::string const purpose = AI_VALUE2(std::string, "manual string", "future travel purpose");
            std::string const parkKey = TravelPurposeParkKey(purpose);
            bool const parks = DropParksPurpose(purpose, dynamic_cast<TemporaryTravelDestination*>(travelTarget->GetDestination()) != nullptr);
            sTravelMgr.SetNullTravelTarget(travelTarget);
            RESET_AI_VALUE(bool, "travel target active");
            if (parks)
            {
                SET_AI_VALUE2(bool, "no active travel destinations", parkKey, true);
                std::string const fullParkKey = "no travel purpose until::" + parkKey;
                time_t const parkUntil = time(0) + 5 * MINUTE;
                SET_AI_VALUE2(time_t, "manual time", fullParkKey, parkUntil);
                SET_AI_VALUE2(time_t, "manual time", UnstuckParkMarkKey(fullParkKey), parkUntil); // StateGuard leaves it shut
                if (DropParkClearsTrainerMoneyPark(parkKey))
                    SET_AI_VALUE2(bool, "manual bool", "trainer park needs money", false);
            }
            SET_AI_VALUE2(int32, "manual int", "stuck keep count", 0);
            ai->TellDebug(master, "Unstuck: retiring travel target after 3 stuck keeps without progress.", "debug unstuck");
            return ai->DoSpecificAction("reset", event, true);
        }
        TravelDestination* dest = travelTarget->GetDestination();
        WorldPosition* pos = travelTarget->getPosition();
        TravelStatus status = travelTarget->GetStatus();
        std::vector<std::string> conditions = travelTarget->GetConditions();
        bool const forced = travelTarget->IsForced();
        uint32 const moveRetry = travelTarget->GetRetryCount(true);
        uint32 const extendRetry = travelTarget->GetRetryCount(false);
        uint32 const relevance = travelTarget->GetRelevance();
        GuidPosition groupCopy = travelTarget->GetGroupmember();
        std::string const keptPurpose = AI_VALUE2(std::string, "manual string", "future travel purpose");
        DetachTemporaryDestination(dest, pos); // the reset deletes a temporary one

        bool const reset = ai->DoSpecificAction("reset", event, true);

        travelTarget->SetTarget(dest, pos);
        travelTarget->SetStatus(status);
        travelTarget->SetConditions(conditions);
        travelTarget->SetForced(forced);
        if (forced) // put back, not set: only a forced target nobody answers for gets a record here
            TortoiseBots::Overrides::Service::Instance().Register(bot->GetGUIDLow(), bot->GetName(),
                TortoiseBots::Overrides::Owner::Unstuck, "put-back", WorldTimer::getMSTime(),
                TortoiseBots::Overrides::kUnstuckMaxMs, true);
        travelTarget->SetRetry(true, moveRetry);
        travelTarget->SetRetry(false, extendRetry);
        travelTarget->SetRelevance(relevance);
        if (!keptPurpose.empty())
            SET_AI_VALUE2(std::string, "manual string", "future travel purpose", keptPurpose);
        if (groupCopy)
            travelTarget->SetGroupCopy(groupCopy);
        if (stuckKeeps == 0 || !stuckAnchor.isValid())
            SET_AI_VALUE2(WorldPosition, "custom position", "stuck keep anchor", WorldPosition(bot));
        SET_AI_VALUE2(int32, "manual int", "stuck keep count", stuckKeeps + 1);

        return reset;
    }

    // Handle long move stuck scenarios; a NOPATH trap (MoveToTravelTargetAction)
    // is the same wedge detected early.
    if (source.find("move long stuck") != std::string::npos || source.find("travel nopath trapped") != std::string::npos)
    {
        ai->TellDebug(master, "Unstuck: Long move stuck detected, attempting hearthstone or repop.", "debug unstuck");
        return LongStuckRescue(ai, event, bot, master, hearthAttemptLeftBotInPlace);
    }

    // Handle combat stuck scenarios. A combat-stuck plain reset used to null
    // the travel target while move-stuck preserved it, so a bot wedged
    // mid-fight re-requested and re-picked its quest target every few seconds
    // while standing still (Khapuzarae: a pick every 4-6 s after the combat
    // UnstuckTrip). Keep an active target across this reset exactly like the
    // move-stuck path above: same keep rule, same 3-keep retirement, same
    // save/restore of destination, position, status, conditions, forced flag,
    // retry counters, relevance and group copy. See TravelRepickPolicy.h.
    if (source.find("combat stuck") != std::string::npos)
    {
        ai->TellDebug(master, "Unstuck: Combat stuck detected, resetting position.", "debug unstuck");
        // Give up the wedged mob BEFORE the reset clears the order: the
        // reset alone re-armed the same target and the trip re-fired. A
        // corpse is intentionally left alone (looting), and a missing
        // target is a no-op - travel handling below is unchanged.
        GiveUpCombatStuckTarget(ai, bot);
        TravelTarget* combatTarget = AI_VALUE(TravelTarget*, "travel target");
        TravelDestination* combatDestProbe = combatTarget ? combatTarget->GetDestination() : nullptr;
        bool const keepCombatTravel = ShouldKeepTravelAcrossStuckReset(combatTarget != nullptr,
            combatTarget && combatTarget->IsActive(),
            combatDestProbe != nullptr,
            combatTarget && combatTarget->getPosition() != nullptr,
            combatDestProbe && typeid(*combatDestProbe) == typeid(NullTravelDestination));
        int32 combatKeeps = AI_VALUE2(int32, "manual int", "stuck keep count");
        WorldPosition combatAnchor = AI_VALUE2(WorldPosition, "custom position", "stuck keep anchor");
        if (!keepCombatTravel)
        {
            SET_AI_VALUE2(int32, "manual int", "stuck keep count", 0);
            return ai->DoSpecificAction("reset", event, true);
        }
        if (ShouldRetireStuckTravelKeep(combatKeeps, WorldPosition(bot).sqDistance(combatAnchor)))
        {
            // No progress across 3 keeps: retire the target instead of
            // preserving it, like the move-stuck path. Null + time-boxed
            // blacklist of the purpose for 5 min so the same destination is
            // not re-picked at once; anything else can still be requested.
            // Filed under the park key the request gate reads back (see the
            // drop path in MoveToTravelTargetAction).
            std::string const combatPurpose = AI_VALUE2(std::string, "manual string", "future travel purpose");
            std::string const combatParkKey = TravelPurposeParkKey(combatPurpose);
            bool const combatParks = DropParksPurpose(combatPurpose, dynamic_cast<TemporaryTravelDestination*>(combatTarget->GetDestination()) != nullptr);
            sTravelMgr.SetNullTravelTarget(combatTarget);
            RESET_AI_VALUE(bool, "travel target active");
            if (combatParks)
            {
                SET_AI_VALUE2(bool, "no active travel destinations", combatParkKey, true);
                std::string const fullCombatParkKey = "no travel purpose until::" + combatParkKey;
                time_t const combatParkUntil = time(0) + 5 * MINUTE;
                SET_AI_VALUE2(time_t, "manual time", fullCombatParkKey, combatParkUntil);
                SET_AI_VALUE2(time_t, "manual time", UnstuckParkMarkKey(fullCombatParkKey), combatParkUntil); // as above
            }
            SET_AI_VALUE2(int32, "manual int", "stuck keep count", 0);
            ai->TellDebug(master, "Unstuck: retiring travel target after 3 stuck keeps without progress.", "debug unstuck");
            return ai->DoSpecificAction("reset", event, true);
        }
        TravelDestination* combatDest = combatTarget->GetDestination();
        WorldPosition* combatPos = combatTarget->getPosition();
        TravelStatus combatStatus = combatTarget->GetStatus();
        std::vector<std::string> combatConditions = combatTarget->GetConditions();
        bool const combatForced = combatTarget->IsForced();
        uint32 const combatMoveRetry = combatTarget->GetRetryCount(true);
        uint32 const combatExtendRetry = combatTarget->GetRetryCount(false);
        uint32 const combatRelevance = combatTarget->GetRelevance();
        GuidPosition combatGroupCopy = combatTarget->GetGroupmember();
        std::string const combatKeptPurpose = AI_VALUE2(std::string, "manual string", "future travel purpose");
        DetachTemporaryDestination(combatDest, combatPos); // the reset deletes a temporary one
        bool const combatReset = ai->DoSpecificAction("reset", event, true);
        // Reset(true) clears "future travel purpose" while this path keeps the
        // travel target: without the restore the drop would park "" while
        // requests check "quest", so the 5-min park never matched (m-stuck
        // section 5.4, 514 empty fails + 1,658 empty drops). Snapshot before
        // the reset - reading after returns the wiped value.
        combatTarget->SetTarget(combatDest, combatPos);
        combatTarget->SetStatus(combatStatus);
        combatTarget->SetConditions(combatConditions);
        combatTarget->SetForced(combatForced);
        if (combatForced) // put back, not set: only a forced target nobody answers for gets a record here
            TortoiseBots::Overrides::Service::Instance().Register(bot->GetGUIDLow(), bot->GetName(),
                TortoiseBots::Overrides::Owner::Unstuck, "put-back", WorldTimer::getMSTime(),
                TortoiseBots::Overrides::kUnstuckMaxMs, true);
        combatTarget->SetRetry(true, combatMoveRetry);
        combatTarget->SetRetry(false, combatExtendRetry);
        combatTarget->SetRelevance(combatRelevance);
        if (!combatKeptPurpose.empty())
            SET_AI_VALUE2(std::string, "manual string", "future travel purpose", combatKeptPurpose);
        if (combatGroupCopy)
            combatTarget->SetGroupCopy(combatGroupCopy);
        if (combatKeeps == 0 || !combatAnchor.isValid())
            SET_AI_VALUE2(WorldPosition, "custom position", "stuck keep anchor", WorldPosition(bot));
        SET_AI_VALUE2(int32, "manual int", "stuck keep count", combatKeeps + 1);
        return combatReset;
    }

    // Handle long combat stuck scenarios
    if (source.find("combat long stuck") != std::string::npos)
    {
        ai->TellDebug(master, "Unstuck: Long combat stuck detected, attempting hearthstone or repop.", "debug unstuck");
        return LongStuckRescue(ai, event, bot, master, hearthAttemptLeftBotInPlace);
    }

    // Fallback to reset if no specific condition is met
    ai->TellDebug(master, "Unstuck: Fallback to reset action.", "debug unstuck");
    return ai->DoSpecificAction("reset", event, true);
}
