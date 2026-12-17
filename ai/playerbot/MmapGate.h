#pragma once

// isMmapLoaded through one gate that says, once per caller, when that caller first finds the navmesh
// loaded on map 0 or 1. Until 2026-12-17 isMmapLoaded was false everywhere on those maps (its
// tile-number check, TravelGraphGenPolicy.h), so these paths never ran on the continents.
// AiPlayerbot.MmapLoadedTileCheck = 1 turns the corrected check on; the log then shows which of
// them run for the first time.

#include "Platform/Define.h"

namespace ai
{
    class WorldPosition;

    enum class MmapGateSite : uint8
    {
        JumpLanding,          // PlayerbotAI: a jump's landing height from the floor under the feet
        TeleportAckFloor,     // PlayerbotAI::HandleTeleportAck
        WanderOnEmptyPick,    // ChooseTravelTargetAction
        DestinationOnMesh,    // ChooseTravelTargetAction: DestinationPointOnMesh
        RescueLanding,        // MoveToTravelTargetAction: FindRescueLanding
        StepTowardTarget,     // MoveToTravelTargetAction::TryStepTowardTarget
        MesaLift,             // MoveToTravelTargetAction::TryMesaLift
        MesaLiftRide,         // MoveToTravelTargetAction::ContinueMesaLiftRide
        MoveWalkPoint,        // MoveToTravelTargetAction::Execute
        RunLeadFacts,         // Commander: ReadRunFacts
        WalkTestSettle,       // WalkTest: SettleOntoMesh (and LeaveStartIsland behind it)
        WalkTestHop,          // WalkTest: Hop
        LoadMapAndVMap,       // WorldPosition::loadMapAndVMap
        Count
    };

    // 0 = the old check (false on maps 0 and 1), 1 = the tile lookup alone, as core
    // PathFinder::HaveTile does. Read once, from AiPlayerbot.MmapLoadedTileCheck (default 0).
    int MmapLoadedTileCheck();

    // pos.isMmapLoaded(instanceId), and the first time it is true on map 0 or 1 for this site,
    // one log line "TRAVELMMAP gate first open site=[...]".
    bool MmapLoadedAt(WorldPosition const& pos, uint32 instanceId, MmapGateSite site);
}
