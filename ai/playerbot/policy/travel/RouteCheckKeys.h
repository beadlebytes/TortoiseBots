#pragma once

// The AiPlayerbot.TravelRouteCheck* keys (NodesOnly, StartWalk, StartWalkBudget, FarNoRoute) live next to the
// route check in ChooseTravelTargetAction.cpp. The host adapter reads them again here, on the world thread, at
// the first tick and after .reload config; it logs one line when a value changed.
namespace ai
{
    void ReloadTravelRouteCheckKeys();
}
