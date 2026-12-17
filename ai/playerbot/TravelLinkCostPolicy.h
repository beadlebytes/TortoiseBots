#pragma once

// A stored walk link may not be cheaper than the straight line between its nodes.
//
// The travel-node tables carry walk links (type 1) whose stored distance is the
// 0.1 default (setLinkTo, calculateCost's start value) with a 2-point path, though
// their nodes lie 30-380 yd apart: 298 on map 0 alone (2026-12-16). getCost
// prices a walk link from that distance, so the route planner took them as almost
// free. Node 1303 (Northwind Merchants Highroad) had six into Stormwind straight
// through the north wall; bots from Northwind walked into the pit behind it.
// At load such a link is priced at no less than the straight distance between
// its nodes: still a fallback, no longer a free short cut. Pure rule.
namespace ai
{
    float const kTravelLinkFloorMinYd = 30.0f;
    float const kTravelLinkFloorRatio = 0.5f;

    // The distance to cost a walk link at: the stored one, or the straight
    // distance between its nodes when the stored one is under half of that.
    inline float TravelLinkFloorDistance(bool walkLink, bool sameMap, float storedYd, float straightYd)
    {
        if (!walkLink || !sameMap || straightYd <= kTravelLinkFloorMinYd)
            return storedYd;
        return storedYd < kTravelLinkFloorRatio * straightYd ? straightYd : storedYd;
    }
}
