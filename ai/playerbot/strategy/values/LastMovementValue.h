#pragma once
#include "playerbot/PlayerbotAI.h"
#include "playerbot/strategy/AiObjectContext.h"
#include "playerbot/strategy/Value.h"
#include "playerbot/TravelNode.h"
#include "playerbot/CombatSpreadPolicy.h"
#include "playerbot/PoolFleePolicy.h"
#include "playerbot/TravelRouteCachePolicy.h"
#include "playerbot/MagmaHazardPolicy.h"
#include "playerbot/PlaceUnstickPolicy.h"
#include "playerbot/policy/travel/LandWalkFloorPolicy.h"
#include "playerbot/policy/travel/MoveNotePolicy.h"
#include "playerbot/policy/combat/CasterStopPolicy.h"
#include "../../../../runtime/StayArrivalPolicy.h"

#include <future>
#include <memory>

namespace ai
{
    // Which return-false site fired on the last failed MoveTo/MoveTo2/
    // DispatchMovement call. Recorded in LastMovement::moveFailReason right
    // before each `return false` so the TravelMoveFailed row can say more
    // than the standalone navmesh probe bucket; 0 = none yet / last move
    // dispatched fine. Numbers are log codes, never reordered.
    enum MoveFailReason : uint32
    {
        MOVE_FAIL_NONE = 0,
        MOVE_FAIL_INVALID_DEST = 1,   // MoveTo2: destination failed isValid()
        MOVE_FAIL_CANT_MOVE = 2,      // MoveTo2: ai->CanMove() (root/stun/fear/fall/taxi/...)
        MOVE_FAIL_ARRIVED = 3,        // MoveTo2: already within targetPosRecalcDistance
        MOVE_FAIL_EMPTY_ROUTE = 4,    // MoveTo2: ResolveMovePath came back empty
        MOVE_FAIL_SHORTCUT_EMPTY = 5, // MoveTo2: makeShortCut cleared the path (far from route)
        MOVE_FAIL_SPECIAL = 6,        // not written any more: HandleSpecialMovement names its step (16 to 31)
        MOVE_FAIL_TRANSPORT = 7,      // MoveTo2: still on a transport past the special leg
        MOVE_FAIL_CLIPPED_EMPTY = 8,  // MoveTo2: ClipPath emptied the path (enemy/hazard/window)
        MOVE_FAIL_DISPATCH_SHORT = 9, // DispatchMovement: fewer than 2 points, nothing launched
        MOVE_FAIL_HAZARD_SHORT = 10,  // DispatchMovement: hazard rewrite left nothing to walk
        MOVE_FAIL_BAD_UNIT_TARGET = 11, // MoveTo(Unit*): null target or not in world
        MOVE_FAIL_NO_FORMATION = 12,  // MoveTo(Unit*): hostile target with no formation slot
        MOVE_FAIL_MAGMA = 13,         // MoveTo2: end point in magma, or magma right ahead (MagmaHazardPolicy.h)
        MOVE_FAIL_BOUND_RUN_MAP = 14, // MoveTo2: a bound run's bot never leaves the plan's map (BoundRunMapGuard.h)
        MOVE_FAIL_NO_LAND_PATH = 15,  // WalkChecked: no real navmesh path (NOPATH/shortcut/no progress)
        // HandleSpecialMovement: the step it did not do, and why where it knows.
        MOVE_FAIL_HEARTH_NO_STONE = 16,
        MOVE_FAIL_HEARTH_COOLDOWN = 17,
        MOVE_FAIL_HEARTH_FLYING = 18,
        MOVE_FAIL_HEARTH_NOT_USEFUL = 19, // UseHearthStoneAction::isUseful, for another reason (the group, a battleground)
        MOVE_FAIL_HEARTH_CAST = 20,       // the use of the stone failed
        MOVE_FAIL_SPELL_COOLDOWN = 21,
        MOVE_FAIL_SPELL_FLYING = 22,
        MOVE_FAIL_SPELL_NO_REAGENT = 23,
        MOVE_FAIL_SPELL_CAST = 24,
        MOVE_FAIL_FLIGHT = 25,
        MOVE_FAIL_PORTAL = 26,
        MOVE_FAIL_TRIGGER_ARMED = 27,     // no failure: AreaTriggerAction fires the trigger on the bot's next turn
        MOVE_FAIL_TRIGGER_TELEPORT = 28,
        MOVE_FAIL_BOAT = 29,
        MOVE_FAIL_NO_ROUTE = 30,          // ResolveMovePath found no way at all (its entry-less stand-in point)
        MOVE_FAIL_SPECIAL_OTHER = 31,
    };

    inline const char* MoveFailReasonName(uint32 reason)
    {
        switch (reason)
        {
            case MOVE_FAIL_INVALID_DEST: return "invalid-dest";
            case MOVE_FAIL_CANT_MOVE: return "cantmove";
            case MOVE_FAIL_ARRIVED: return "arrived-recalc";
            case MOVE_FAIL_EMPTY_ROUTE: return "empty-path";
            case MOVE_FAIL_SHORTCUT_EMPTY: return "shortcut-empty";
            case MOVE_FAIL_SPECIAL: return "special";
            case MOVE_FAIL_TRANSPORT: return "transport";
            case MOVE_FAIL_CLIPPED_EMPTY: return "clipped-empty";
            case MOVE_FAIL_DISPATCH_SHORT: return "dispatch-short";
            case MOVE_FAIL_HAZARD_SHORT: return "hazard-short";
            case MOVE_FAIL_BAD_UNIT_TARGET: return "bad-unit-target";
            case MOVE_FAIL_NO_FORMATION: return "no-formation";
            case MOVE_FAIL_MAGMA: return "magma";
            case MOVE_FAIL_BOUND_RUN_MAP: return "bound-run-map";
            case MOVE_FAIL_NO_LAND_PATH: return "no-land-path";
            case MOVE_FAIL_HEARTH_NO_STONE: return "special-hearth-no-stone";
            case MOVE_FAIL_HEARTH_COOLDOWN: return "special-hearth-cooldown";
            case MOVE_FAIL_HEARTH_FLYING: return "special-hearth-flying";
            case MOVE_FAIL_HEARTH_NOT_USEFUL: return "special-hearth-not-useful";
            case MOVE_FAIL_HEARTH_CAST: return "special-hearth-cast";
            case MOVE_FAIL_SPELL_COOLDOWN: return "special-spell-cooldown";
            case MOVE_FAIL_SPELL_FLYING: return "special-spell-flying";
            case MOVE_FAIL_SPELL_NO_REAGENT: return "special-spell-no-reagent";
            case MOVE_FAIL_SPELL_CAST: return "special-spell-cast";
            case MOVE_FAIL_FLIGHT: return "special-flight";
            case MOVE_FAIL_PORTAL: return "special-portal";
            case MOVE_FAIL_TRIGGER_ARMED: return "special-trigger-armed";
            case MOVE_FAIL_TRIGGER_TELEPORT: return "special-trigger-teleport";
            case MOVE_FAIL_BOAT: return "special-boat";
            case MOVE_FAIL_NO_ROUTE: return "special-no-route";
            case MOVE_FAIL_SPECIAL_OTHER: return "special-other";
            default: return "none";
        }
    }

    // AiPlayerbot.AsyncMovePlan: a long plan made on the think pool (MovementActions.cpp AsyncMovePlanStep).
    struct AsyncMovePlanResult
    {
        TravelPath path;
        std::string routeFail;  // TravelNodeMap::LastRouteFail on the worker
        TravelTrigger::PlanNote note; // TravelNodeMap::LastPlanNote on the worker
        uint32 pathStepType = 0; // WorldPosition::LastPathStepType on the worker
        uint32 scratchPaths = 0; // paths the plan built into its pool scratch
        uint64 runUs = 0;
    };

    struct AsyncMovePlanSlot
    {
        std::future<AsyncMovePlanResult> future;
        WorldPosition start, end; // the plan's ends, checked against the move before it is used
        uint64 launchedUs = 0;
        uint32 waitTurns = 0;
        char const* why = "-";  // TravelReplanWhy when it was launched (string literals only)
        uint32 misses = 0;      // plans of this move missed in a row before this one (AsyncMovePlanRelaunch)
        bool alive = true;      // what the plan assumed, checked again before it is used (AsyncPlanStillFits)
        WorldPosition homeBind; // set only when the plan could use the hearthstone
    };

    // Who set LastMovement::nextTeleport last (the walk test's `no first step` line). Temporary, log only.
    enum class NextTeleportBy : uint8
    {
        None = 0,
        Passive, // MinimalMove: the look at a stored path, PassiveDelay
        Hop,     // MinimalMove: a hop along that path, the run time of what it skipped
        Far      // MoveTo2: a teleport in place of a long leg
    };

    class LastMovement
    {
    public:
        LastMovement()
        {
            clear();
        }

        LastMovement(LastMovement& other)
        {
            taxiNodes = other.taxiNodes;
            taxiMaster = other.taxiMaster;
            lastFollow = other.lastFollow;
            lastAreaTrigger = other.lastAreaTrigger;
            lastTransportEntry = other.lastTransportEntry;
            lastPath = other.lastPath;
            routeCache = other.routeCache;
            routeCacheStub = other.routeCacheStub;
            lastMoveShort = other.lastMoveShort;
            nextTeleport = other.nextTeleport;
            nextTeleportBy = other.nextTeleportBy;
            nextTeleportSetAt = other.nextTeleportSetAt;
            fleeCount = other.fleeCount;
            lastFleeAttempt = other.lastFleeAttempt;
            fleeFailures = other.fleeFailures;
            spreadFailures = other.spreadFailures;
            lastSpreadStepMs = other.lastSpreadStepMs;
            fleeNoSpotMs = other.fleeNoSpotMs;
            fleeResume = other.fleeResume;
            fleeBlocked = other.fleeBlocked;
            fleeMemberFailMs = other.fleeMemberFailMs;
            moveFailReason = other.moveFailReason;
            moveNote = other.moveNote;
            movePathType = other.movePathType;
            positionMoveFailMs = other.positionMoveFailMs;
            moveTries = other.moveTries;
            magmaLogAt = other.magmaLogAt;
            swimHandoffLogAt = other.swimHandoffLogAt;
            swimDeclineLogMs = other.swimDeclineLogMs;
            routeJoinLogMs = other.routeJoinLogMs;
            farJoinLogMs = other.farJoinLogMs;
            swimStallAnchor = other.swimStallAnchor;
            swimStallAnchorMs = other.swimStallAnchorMs;
            swimStallSeenMs = other.swimStallSeenMs;
            moveWaitMs = other.moveWaitMs;
            chase = other.chase;
            swimStallDest = other.swimStallDest;
            swimStallTries = other.swimStallTries;
            swimStallOutMs = other.swimStallOutMs;
            swimStallOutFrom = other.swimStallOutFrom;
            swimStallOutTarget = other.swimStallOutTarget;
            routeReplayLogAt = other.routeReplayLogAt;
            magmaRefusal = other.magmaRefusal;
            placeUnstick = other.placeUnstick;
            stayWalk = other.stayWalk;
            teleportGenSeen = other.teleportGenSeen;
            lastHopTo = other.lastHopTo;
            lastHopSet = other.lastHopSet;
            floorMark = other.floorMark;
            navSwapSeen = other.navSwapSeen;
            moveEvent = Event();
        }

        void clear()
        {
            lastPath.clear();
            routeCache = TravelRouteCacheEntry();
            lastHopSet = false;
            routeCacheStub.clear();
            lastFollow = NULL;
            lastAreaTrigger = 0;
            lastTransportEntry = 0;
            lastFlee = 0;
            fleeCount = 0;
            lastFleeAttempt = 0;
            fleeFailures.Clear();
            spreadFailures.Clear();
            lastSpreadStepMs = 0;
            fleeNoSpotMs = 0;
            lastMoveShort = WorldPosition();
            nextTeleport = 0;
            nextTeleportBy = NextTeleportBy::None;
            nextTeleportSetAt = 0;
            moveFailReason = 0;
            movePathType = 0;
            positionMoveFailMs = 0;
            swimStallAnchorMs = 0;
            moveEvent = Event();
        }

        void Set(Unit* lastFollow)
        {
            setPath(TravelPath());
            this->lastFollow = lastFollow;
        }

        void setPath(TravelPath path) { lastPath = path; }
    public:
        std::vector<uint32> taxiNodes;
        ObjectGuid taxiMaster;
        Unit* lastFollow;
        uint32 lastAreaTrigger;
        uint32 lastTransportEntry;
        time_t lastFlee;
        // Number of flee actions dispatched in quick succession (within returnDelay of each
        // other). Used to detect a "subsequent" flee loop so spellcasting can take priority.
        uint32 fleeCount;
        // Wall-clock of the last dispatched flee, used to decide whether the next flee is
        // "subsequent" (close in time) or a fresh flee (window lapsed -> count resets).
        time_t lastFleeAttempt;
        // Failed headings only; each cache is scoped to its threat/friendly
        // anchor and map. Dispatches are observed before they can veto.
        FleeFailureMemory fleeFailures;
        FleeFailureMemory spreadFailures;
        // WorldTimer ms of the last spread/flee step-out dispatch. Throttles
        // RaidSpreadAction to one step per kSpreadStepCooldownMs so stacked
        // ranged bots settle instead of ping-ponging every tick. 0 = none yet.
        uint32 lastSpreadStepMs = 0;
        // WorldTimer ms of the last pool-bot flee search that found no spot
        // (PoolFleePolicy.h backoff). 0 = none.
        uint32 fleeNoSpotMs = 0;
        // AiPlayerbot.FleeStepCap (PoolFleePolicy.h): where a stopped flee search goes on, the landings
        // it could not walk to, and the last run to a group member that spent the turn's time and found no
        // way (WorldTimer ms, 0 = none). clear() leaves them alone: it runs on every short arrival, and each one expires itself.
        FleeSearchResume fleeResume;
        FleeBlockedMemory fleeBlocked;
        uint32 fleeMemberFailMs = 0;
        // Who chases whom, for AiPlayerbot.CasterStopsInRange. clear() leaves it alone: it names its own move.
        CasterStop::Chase chase;
        TravelPath lastPath;
        // What the last long-route rebuild was asked and produced (TravelRouteCachePolicy.h):
        // lets ResolveMovePath keep a partial route for a few seconds instead of rebuilding
        // it every turn. One entry per bot; cleared with the rest of the movement state.
        TravelRouteCacheEntry routeCache;
        // The plan behind routeCache as the planner returned it, kept only when it was a stub
        // (TravelRouteCachePolicy.h, stub memory).
        TravelPath routeCacheStub;
        WorldPosition lastMoveShort;
        time_t nextTeleport;
        NextTeleportBy nextTeleportBy = NextTeleportBy::None; // log only, with the time it was set
        time_t nextTeleportSetAt = 0;
        void SetNextTeleport(time_t until, time_t now, NextTeleportBy by)
        {
            nextTeleport = until;
            nextTeleportBy = by;
            nextTeleportSetAt = now;
        }
        // MoveFailReason above: which return-false site fired last (0 = none
        // yet / last move dispatched fine). Stamped right before each
        // `return false` so the TravelMoveFailed row can say more than the
        // navmesh probe bucket; cleared on success paths.
        uint32 moveFailReason;
        // What the last MoveTo2 try did where moveFailReason is 0 (MoveNotePolicy.h): log only, no rule reads it.
        MoveNote moveNote = MoveNote::None;
        // The core PathFinder's type for MoveTo2's own route on its last try
        // (WorldPosition::LastPathStepType; 0 = no pathfinding on that try, the
        // route was reused). The FAILED action-log line shows it (MoveFailNotePolicy.h).
        uint32 movePathType = 0;
        // WorldTimer ms of the last "move to position" (a stay, guard or pull
        // anchor) that failed; 0 = the last one did not. The run leader reads it
        // for the lead bot (DungeonRun::Facts::leadMoveFailed, PositionMoveFailing).
        uint32 positionMoveFailMs = 0;
        // MoveTo2 / MoveTo(Unit*) tries so far (each resets moveFailReason and movePathType
        // first); the FAILED line's note shows a reason only when a try happened during
        // that Execute (MoveFailNoteReason). clear() leaves it alone.
        uint32 moveTries = 0;
        // Wall-clock of the last "move refused: magma" log line (one per bot
        // per 10 s, MovementActions.cpp); clear() leaves it alone.
        time_t magmaLogAt = 0;
        // Wall-clock of the last "swim hand-off" log line (one per bot per 10 s, MovementActions.cpp);
        // clear() leaves it alone.
        time_t swimHandoffLogAt = 0;
        // WorldTimer ms of the last "swim rescue declined" line (one per bot a minute); 0 = none. clear() leaves it alone.
        uint32 swimDeclineLogMs = 0;
        // WorldTimer ms of this bot's last "bad join" lines, those of a far join apart; 0 = none (RouteJoinPolicy.h). clear() leaves them alone.
        uint32 routeJoinLogMs = 0;
        uint32 farJoinLogMs = 0;
        // The swim stall trigger (SwimPathPolicy.h kSwimStallMs): the spot a swimming bot was at and the
        // WorldTimer ms since it stayed within kSwimStallYd of it (0: no anchor; clear() drops it), and the
        // destination of the stall hand-offs so far with their count (kSwimStallMaxTries; clear() keeps them).
        WorldPosition swimStallAnchor;
        uint32 swimStallAnchorMs = 0;
        uint32 swimStallSeenMs = 0; // the last look at the anchor (SwimPathPolicy.h kSwimStallGapMs)
        uint32 moveWaitMs = 0;      // the wait the last move set (WaitForReach, WaitForLeg)
        WorldPosition swimStallDest;
        uint32 swimStallTries = 0;
        // A stall hand-off under way, for its SwimStallOut row (bot_events.csv): WorldTimer ms it was taken
        // (0: none), the stall spot and the dry target; swimStallDest is its destination. clear() keeps them.
        uint32 swimStallOutMs = 0;
        WorldPosition swimStallOutFrom;
        WorldPosition swimStallOutTarget;
        // Wall-clock of the last "route replay kept the stored leg" line (one
        // per bot per kRouteReplayLogSeconds, MovementActions.cpp); clear()
        // leaves it alone.
        time_t routeReplayLogAt = 0;
        // The destination the magma guard refused last (MagmaHazardPolicy.h):
        // MoveTo2 refuses it again from memory, without terrain queries, for
        // kMagmaRefusalSeconds. clear() leaves it alone too.
        MagmaRefusal magmaRefusal;
        // The navmesh-island unstick clock and cooldown (PlaceUnstickPolicy.h), fed by MoveTo2's
        // dispatch result (MovementAction::TryPlaceUnstick); clear() leaves it alone (a move's clear
        // must not restart the clock or end the cooldown).
        PlaceUnstickState placeUnstick;
        // The stay walk's failures and back-off (StayArrivalPolicy.h StayWalkBackoff), read by
        // "return to stay position" and its trigger; clear() leaves it alone (a move's clear
        // must not end a back-off the stay walk earned).
        TortoiseBots::StayWalkBackoff stayWalk;
        // MinimalMove's foreign-teleport guard: the bot AI's transition generation (PlayerbotAI::GetTransitionGeneration,
        // one per acknowledged teleport) MinimalMove last saw, and where its own last hop sent the bot. A new
        // generation with the bot not at that hop means someone else teleported it (a summon, a GM .tele, unstuck, a
        // graveyard), and the path from before is dropped instead of hopping the bot back.
        uint64_t teleportGenSeen = 0;
        WorldPosition lastHopTo;
        bool lastHopSet = false;
        // The last walk and the last stop looked at (LandWalkFloorPolicy.h); clear() leaves it alone, it runs on arrival.
        LandWalkFloor::Mark floorMark;
        // How many navmesh squares had been replaced (core "mmaps reload", MMAP::NavMeshSwap::Count) when this bot last
        // checked its kept routes against them; clear() leaves it alone.
        uint32 navSwapSeen = 0;
        // AiPlayerbot.AsyncMovePlan: the plan on the think pool, if one is out. The copy and clear() leave it
        // alone; AsyncMovePlanStep drops it when the bot or the move no longer matches (ai::asyncplan::CheckInstall).
        std::shared_ptr<AsyncMovePlanSlot> asyncPlan;
        Event moveEvent;
    };

    class LastMovementValue : public ManualSetValue<LastMovement&>
    {
    public:
        LastMovementValue(PlayerbotAI* ai) : ManualSetValue<LastMovement&>(ai, data) {}
    private:
        LastMovement data = LastMovement();
    };

    class StayTimeValue : public ManualSetValue<time_t>
    {
    public:
        StayTimeValue(PlayerbotAI* ai) : ManualSetValue<time_t>(ai, 0) {}
    };

    class LastLongMoveValue : public CalculatedValue<WorldPosition>
    {
    public:
        LastLongMoveValue(PlayerbotAI* ai) : CalculatedValue<WorldPosition>(ai, "last long move", 30) {}

        WorldPosition Calculate() override;
    };


    class HomeBindValue : public CalculatedValue<WorldPosition>
    {
    public:
        HomeBindValue(PlayerbotAI* ai) : CalculatedValue<WorldPosition>(ai, "home bind", 30) {}

        WorldPosition Calculate() override;

        virtual std::string Format() override;
    };
}
