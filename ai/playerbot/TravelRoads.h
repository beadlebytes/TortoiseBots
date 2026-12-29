#pragma once

// The walks behind policy/travel/RoadNetworkPolicy.h: loads the road lines and turns the cheapest way over them into a path.

#include <cstddef>
#include <string>
#include <vector>
#include "WorldPosition.h"

namespace ai
{
    struct TravelPlanSnapshot;
    class TravelPath;

    namespace TravelRoads
    {
        enum class Answer : uint8
        {
            AsBefore, // plan the trip without roads
            Taken,    // path holds the way
            TurnOver  // the turn deadline passed: no plan this turn
        };

        // World thread, after the creatures are loaded. An empty name, a missing file or a bad row: no roads, with a log
        // line. The same text as before keeps the table and the walks found; what found no walk is tried again.
        void Load(std::string const& fileName);
        std::size_t PointCount();

        // Any thread that may ask the walking map. snap: the plan's snapshot of the bot, nullptr = none (AsBefore, not
        // counted). unit is only handed on to the walking map calls, never read here. The points along the road are marked
        // kKeptPointEntry (RouteReplayPolicy.h).
        Answer Plan(WorldPosition const& start, WorldPosition const& goal, Unit* unit, TravelPlanSnapshot const* snap,
            TravelPath& path);

        // What the last Plan on this thread came to, in words (`.bot travelroute`, which clears it first). Empty = no road
        // plan was made.
        std::string& LastNote();
    }
}
