#pragma once

// What the road plans of all bots have learned (AiPlayerbot.TravelRoads, TravelRoads.cpp): the walks along the road, the ways
// with no walk, the trips that failed. All of it was found under one rule (the walking map and what its search does) and is
// dropped when that changes. Not locked here: the caller holds one mutex for every call.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace ai
{
namespace Roads
{
    constexpr std::size_t kMaxFailedTrips = 4096;

    template <class Walk>
    class LearnedWalks
    {
    public:
        void Begin(std::size_t ways, std::uint32_t rule)
        {
            walks.assign(ways, nullptr);
            closedUntilUs.assign(ways, 0);
            closedWays.clear();
            failed.clear();
            ruleSeen = rule;
        }

        // Before every plan, with the rule of now.
        void UseRule(std::uint32_t rule)
        {
            if (ruleSeen == rule)
                return;
            ruleSeen = rule;
            std::fill(walks.begin(), walks.end(), nullptr);
            ForgetFailures();
        }

        // What found no walk is tried again.
        void ForgetFailures()
        {
            failed.clear();
            for (std::uint32_t const way : closedWays)
                closedUntilUs[way] = 0;
            closedWays.clear();
        }

        // Null = not learned, no walk was found, or learned under another rule than the plan's. A walk never changes, so a
        // plan may go on with it without the mutex.
        std::shared_ptr<Walk const> Find(std::uint32_t way, std::uint32_t planRule) const
        {
            return ruleSeen == planRule ? walks[way] : nullptr;
        }

        // Marks the ways that are closed now and drops those whose time is over.
        void MarkClosed(std::uint64_t nowUs, std::uint32_t planRule, std::vector<bool>& closed)
        {
            if (ruleSeen != planRule)
                return;
            for (std::size_t i = 0; i < closedWays.size();)
            {
                std::uint32_t const way = closedWays[i];
                if (closedUntilUs[way] > nowUs)
                {
                    closed[way] = true;
                    ++i;
                    continue;
                }
                closedUntilUs[way] = 0;
                closedWays[i] = closedWays.back();
                closedWays.pop_back();
            }
        }

        // walk: null = none was found, closed until untilUs. False = not kept, the rule has changed since the plan began.
        bool Learn(std::uint32_t way, std::shared_ptr<Walk const> const& walk, std::uint64_t untilUs, std::uint32_t planRule,
            std::uint32_t ruleNow)
        {
            if (!Holds(planRule, ruleNow))
                return false;
            if (!walk && !closedUntilUs[way])
                closedWays.push_back(way);
            if (walk && closedUntilUs[way])
                closedWays.erase(std::find(closedWays.begin(), closedWays.end(), way));
            walks[way] = walk;
            closedUntilUs[way] = walk ? 0 : untilUs;
            return true;
        }

        bool TripFailedBefore(std::string const& trip, std::uint64_t nowUs)
        {
            auto const found = failed.find(trip);
            if (found == failed.end())
                return false;
            if (found->second > nowUs)
                return true;
            failed.erase(found);
            return false;
        }

        void NoteFailedTrip(std::string const& trip, std::uint64_t untilUs, std::uint32_t planRule, std::uint32_t ruleNow)
        {
            if (!Holds(planRule, ruleNow))
                return;
            if (failed.size() >= kMaxFailedTrips)
                failed.clear();
            failed[trip] = untilUs;
        }

    private:
        bool Holds(std::uint32_t planRule, std::uint32_t ruleNow) const { return ruleSeen == planRule && ruleNow == planRule; }

        std::vector<std::shared_ptr<Walk const>> walks;        // by way (RoadNetworkPolicy.h)
        std::vector<std::uint64_t> closedUntilUs;              // by way; 0 = open
        std::vector<std::uint32_t> closedWays;                 // the ways with a closedUntilUs, each once
        std::unordered_map<std::string, std::uint64_t> failed; // trip -> until when it goes without roads
        std::uint32_t ruleSeen = 0;                            // what all of these were found under
    };
}
}
