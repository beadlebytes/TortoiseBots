#pragma once
#include <cstdint>

// What MoveTo2 did on its last try where LastMovement::moveFailReason says nothing: a refusal that had no name, or a
// move that went out. For the TravelMoveFailed row only, which a move that went out gets too when the bot then stands
// (MoveToTravelTargetAction, TravelStandPolicy.h). Those rows said "none". A field of its own, since rules read
// moveFailReason (leg chaining, the place unstick, the run leader): nothing may choose by this one.
namespace ai
{
    enum class MoveNote : std::uint32_t
    {
        None,
        // Refused.
        OtherMap,       // DispatchMovement: a walk step on another map
        WalkBlocked,    // WalkChecked: on a transport, in the water, flying, dead or held
        WalkNear,       // WalkChecked: the point is closer than targetPosRecalcDistance
        SwimClipped,    // SwimHandoff: an enemy, a hazard or a pack hold on the line
        SwimTooLong,    // SwimHandoff: too long to check for magma
        PlanDeadline,   // the route search ran out of the turn's time
        PlanPending,    // the route is still being made on the think pool
        FarTeleportRefused, // the teleport that stands in for a walk nobody sees: refused, or put off
        PlaceUnstick,   // no way, so the bot was put beside its master (TryPlaceUnstick)
        // Sent, or a wait that counts as done.
        StoodTeleport,  // waits out a walk skipped by teleport
        StoodTransport, // waits for a boat, zeppelin or lift
        StoodFarTeleport, // the teleport that stands in for a walk nobody sees
        StoodFly,
        StoodSwim,      // the core's own swim (SwimHandoff)
        StoodSpecial,   // a portal, trigger, flight, boat or spell step
        StoodPoint,     // one point, walked by the core
        StoodMap,       // the walking map's way to the end of the leg
        StoodMapPart,   // the walking map's way, then saved points
        StoodRoad,      // on a road, walked as stored
        StoodSaved,     // saved points: no way of the walking map was accepted
        StoodWater,     // saved points of a bot in the water, the walking map is not asked
        StoodHazard,    // a way bent round a hazard
        StoodRefused,   // the core refused the path
    };

    inline const char* MoveNoteName(MoveNote note)
    {
        switch (note)
        {
            case MoveNote::OtherMap: return "other-map";
            case MoveNote::WalkBlocked: return "walk-blocked";
            case MoveNote::WalkNear: return "walk-near";
            case MoveNote::SwimClipped: return "swim-clipped";
            case MoveNote::SwimTooLong: return "swim-too-long";
            case MoveNote::PlanDeadline: return "plan-deadline";
            case MoveNote::PlanPending: return "plan-pending";
            case MoveNote::FarTeleportRefused: return "far-teleport-refused";
            case MoveNote::PlaceUnstick: return "place-unstick";
            case MoveNote::StoodTeleport: return "stood-teleport";
            case MoveNote::StoodTransport: return "stood-transport";
            case MoveNote::StoodFarTeleport: return "stood-far-teleport";
            case MoveNote::StoodFly: return "stood-fly";
            case MoveNote::StoodSwim: return "stood-swim";
            case MoveNote::StoodSpecial: return "stood-special";
            case MoveNote::StoodPoint: return "stood-point";
            case MoveNote::StoodMap: return "stood-map";
            case MoveNote::StoodMapPart: return "stood-map-part";
            case MoveNote::StoodRoad: return "stood-road";
            case MoveNote::StoodSaved: return "stood-saved";
            case MoveNote::StoodWater: return "stood-water";
            case MoveNote::StoodHazard: return "stood-hazard";
            case MoveNote::StoodRefused: return "stood-refused";
            case MoveNote::None: break;
        }
        return "none";
    }

    // The row's word: the fail reason when there is one, else the note.
    inline const char* MoveRowReason(bool hasReason, const char* reasonName, MoveNote note)
    {
        return hasReason ? reasonName : MoveNoteName(note);
    }
}
