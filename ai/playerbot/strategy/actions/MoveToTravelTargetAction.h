#pragma once
#include "playerbot/policy/travel/MesaLiftPolicy.h"
#include "playerbot/policy/travel/ServiceTripPolicy.h"
#include "playerbot/policy/travel/TravelStandPolicy.h"
#include "playerbot/policy/travel/TravelTriggerPolicy.h"
#include "playerbot/PlayerbotAI.h"

#include "playerbot/strategy/Action.h"
#include "MovementActions.h"
#include "playerbot/strategy/values/LastMovementValue.h"

namespace ai
{
    class TravelTarget;

    // The NOPATH count of TryRescueNoPathTrap, shared with the city routine of a near stay. True when it is the place.
    bool NoPathTrapCount(PlayerbotAI* ai, Player* bot, bool noPath, int32& streak);

    class MoveToTravelTargetAction : public MovementAction {
    public:
        MoveToTravelTargetAction(PlayerbotAI* ai) : MovementAction(ai, "move to travel target") {}

        virtual bool Execute(Event& event) override;
        virtual bool isUseful() override;
        bool TryMesaLift(WorldPosition const& location, float& x, float& y, float& z, bool& staged);

        // Stuck-hand-in fallback, shared with the re-pick observation in
        // ChooseTravelTargetAction::setNewTarget: records one no-progress
        // episode for this quest's hand-in trip (a failed move toward the
        // taker, or the same taker picked again). Execute settles the trip off
        // these counters when the taker turns out not to be walkable to.
        static void CountHandInNoProgress(PlayerbotAI* ai, uint32 questId, int32 takerEntry);

    private:
        // A hand-in trip whose taker the bot cannot walk to is settled without
        // walking the last steps: one navmesh probe per bot, shared process-wide
        // (TakerReachabilityCache), or, when the probe says the taker is
        // walkable, the no-progress episode counters. Returns true when the
        // quest was rewarded.
        bool TrySettleUnreachableHandIn(TravelTarget* target, std::string const& purpose);

        // Pay the finished quest out without a talk and park that quest's
        // hand-in travel. `reason` ("nopath" when a navmesh probe settled it,
        // "unreachable" when the episode counters did) lands in QuestAutoHandIn.
        static bool SettleUnreachableTakerHandIn(PlayerbotAI* ai, uint32 questId, int32 takerEntry, std::string const& reason);

        // A service trip standing at its NPC is arrived even when the walk
        // point is not: banker/battlemaster halls from the room, counter
        // NPCs (auctioneer, vendor, trainer, mailbox) from twice
        // interaction range. Game-object mailboxes resolve by entry.
        // Returns true and flips the target to WORK.
        bool CheckServiceArrival(TravelTarget* target, std::string const& purpose);

        // Rescue for a service trip at the failure threshold: unwatched,
        // same-map, random masterless pool bot, once per 30 min. The
        // order-vendor leg is picked forced and exempt from that pin.
        // Teleports to the exact destination point and logs
        // ServiceTripTeleport. Returns true when the rescue fired (the drop
        // below is skipped).
        bool TryRescueServiceTrip(TravelTarget* target, std::string const& purpose);
        // On by default (AiPlayerbot.StuckTravelTeleport; 0 disables): a masterless
        // pool bot's trip of any purpose at the failure threshold teleports to
        // its destination (mesh landing, else the nearest route node near it)
        // instead of dropping; unwatched, same map, once per 10 min. Logs
        // StuckTravelTeleport. Returns true when the bot was teleported.
        bool TryRescueStuckTravel(TravelTarget* target, std::string const& purpose);

        // Counts targets that fail NOPATH from one spot (TravelRepickPolicy.h)
        // and, at the threshold, runs the long-stuck rescue instead of
        // cycling targets from a spot nothing is reachable from. Returns true
        // when the rescue ran (the caller stops this tick).
        bool TryRescueNoPathTrap(bool noPath, bool offGraph, std::string const& purpose);
        bool TeleportToNearestRouteNode();

        // No-displacement watchdog for a move that reported success: a spline
        // launched into geometry (or a collapsed shortcut) returns true while
        // the bot never displaces, and each phantom success decays the retry
        // budget, so the 6-fail drop never fires. Same anchor + window shape
        // as MoveToLootAction::StuckOnApproach. Failed when the bot has stood
        // inside the radius for the whole window: the caller counts a failed
        // move instead of decaying. A scheduled teleport-hop wait and a
        // transport leg stand still by design (Exempt). The rules, and what
        // takes a failure off: TravelStandPolicy.h.
        ai::TravelStand::Move CheckTravelStand(uint32 countSec);
        // Would a player see a rescue teleport from or to this point? At 0 of TravelStandCountSec the old reactDistance.
        bool RescueSeen(WorldPosition const& pos) const;
        // The move made a new plan over the nodes: counts it for the "travel routes" line, and writes the "travel replan" line
        // when it is the third or later one for the same target.
        void NoteTravelPlan(WorldPosition const& at, WorldPosition const& location);
        // True when the current walk leg's spline is nearly finished and the
        // next leg may be dispatched in the same Execute. Pure walk only:
        // refuses combat, flight, mounts, swimming, transports, dungeons and
        // group-wait moves, and any spline this module's dispatch did not
        // launch. A failed move never chains: the failure path is untouched.
        bool TravelLegChainDue(PlayerbotAI* ai, Player* bot);
        bool TryStepTowardTarget(WorldPosition const& location);
        bool ContinueMesaLiftRide();
        // Walks a bot that stands over a lift shaft back to the door, unless it is there for
        // `boarding` (AiPlayerbot.UndercityLiftTops, AiPlayerbot.MesaLiftTops). True when it acted.
        bool RegainLiftDoor(ai::LiftCar const* boarding);

        ai::TravelStand::Watch standWatch;
        ai::TravelStand::Stands stands;
        ai::TravelTrigger::Replans replans;

        // The lift car this bot stands on (MesaLiftPolicy.h), null when not riding.
        ai::MesaLift const* rideLift = nullptr;
        uint32 rideMapId = 0;
        int rideCar = 0;
        bool rideToTop = false;
        ObjectGuid rideCarGuid;
        WorldPosition rideGoal;
        // The lift and car this bot waits for at its level.
        ai::MesaLift const* waitLift = nullptr;
        bool waitFromTop = false;
        int waitCar = 0;
        // The last walk launched from a lift door onto its car.
        ai::LiftCrossing doorCrossing;
        // The last step onto a car that was refused, for its log line.
        ai::LiftRefusal boardRefused;
    };

}
