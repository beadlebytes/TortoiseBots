#pragma once

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

// AiPlayerbot.RouteReachKeep: what a node search that ran out may tell the next ones (TravelNodeMap::getRoute).
//
// A route plan tries up to 5 end nodes from up to 5 start nodes. A search that runs out has been to every node the bot
// can get to from its start node, and an end node that is not among them needs no search of its own. That list is good
// for another goal only when nothing in it hung on this goal. Two refusals do: a flight the bot could not pay with the
// gold left on the way it came, and a node with no known way to the goal's map. One such refusal and the list was
// dropped, so a poor bot ran all 25 searches in one turn.
//
// With the setting on, the list is finished instead: from each node refused for one of those two reasons it goes on
// over every link this bot can use, counting any flight as paid for and any map as fine. The result holds at least
// every node a search from this start node can get to, for any goal outside a dungeon and with any gold. So an end
// node outside it can not be reached, and one inside it still gets its own search. It never answers "reachable".
namespace ai::routereach
{
    // Set by the host adapter at start and on .reload config. 0 = drop the list, as before.
    inline std::atomic<uint32_t>& Keep()
    {
        static std::atomic<uint32_t> value{0}; // T4: atomics only
        return value;
    }

    // Pure: adds to reached everything that can be got to from the frontier. forEachUsable(node, visit) calls
    // visit(next) for each link of node the bot can use. Nodes already in reached are not walked again.
    template <class Node, class ForEachUsable>
    void Flood(std::unordered_set<Node>& reached, std::vector<Node> frontier, ForEachUsable&& forEachUsable)
    {
        while (!frontier.empty())
        {
            Node const node = frontier.back();
            frontier.pop_back();
            if (!reached.insert(node).second)
                continue;
            forEachUsable(node, [&reached, &frontier](Node next)
            {
                if (!reached.count(next))
                    frontier.push_back(next);
            });
        }
    }

    // Whether a search should make a list when it runs out. With the setting on, a start node that already has one
    // holds for any goal, and finishing it again would walk the same links for nothing.
    inline bool WantList(bool haveOne)
    {
        return !haveOne || !Keep().load(std::memory_order_relaxed);
    }

    // What became of the list of a search that ran out (a search that made none is not counted).
    enum class Outcome : uint8_t
    {
        SameForAnyGoal, // no refusal hung on the goal: kept, as before
        Price,          // a flight the bot could not pay
        NoWayToMap,     // a node with no known way to the goal's map
        PriceAndMap,    // both
        DungeonGoal,    // either, and the goal is inside a dungeon: never finished, always dropped
    };

    inline Outcome Judge(uint32_t priceRefusals, uint32_t mapRefusals, bool dungeonGoal)
    {
        if (!priceRefusals && !mapRefusals)
            return Outcome::SameForAnyGoal;
        if (dungeonGoal)
            return Outcome::DungeonGoal;
        if (priceRefusals && mapRefusals)
            return Outcome::PriceAndMap;
        return priceRefusals ? Outcome::Price : Outcome::NoWayToMap;
    }

    inline bool MayFinish(Outcome outcome)
    {
        return outcome == Outcome::Price || outcome == Outcome::NoWayToMap || outcome == Outcome::PriceAndMap;
    }

    // Counters since the last BOTPERF routeReach line. Turns and pool plans write them from any thread.
    struct Stats
    {
        std::atomic<uint32_t> outcomes[5] = {};
        std::atomic<uint32_t> finished{0};     // lists finished with the setting on, else they were dropped
        std::atomic<uint64_t> finishMaxUs{0};  // longest time finishing one took
        std::atomic<uint32_t> skipped{0};      // pairs of start and end node not searched thanks to a list
    };

    inline Stats& TheStats()
    {
        static Stats stats; // T4: atomics only
        return stats;
    }

    inline void NoteOutcome(Outcome outcome)
    {
        TheStats().outcomes[static_cast<uint8_t>(outcome)].fetch_add(1, std::memory_order_relaxed);
    }

    inline void NoteFinished(uint64_t us)
    {
        Stats& s = TheStats();
        s.finished.fetch_add(1, std::memory_order_relaxed);
        uint64_t seen = s.finishMaxUs.load(std::memory_order_relaxed);
        while (us > seen && !s.finishMaxUs.compare_exchange_weak(seen, us, std::memory_order_relaxed))
            ;
    }

    inline void NoteSkipped()
    {
        TheStats().skipped.fetch_add(1, std::memory_order_relaxed);
    }

    // "BOTPERF routeReach: ..." for the window; resets it. Printed in every window, all 0 when no search ran out.
    inline std::string TakeLine()
    {
        Stats& s = TheStats();
        auto outcome = [&s](Outcome which)
        {
            return s.outcomes[static_cast<uint8_t>(which)].exchange(0, std::memory_order_relaxed);
        };
        uint32_t const same = outcome(Outcome::SameForAnyGoal), price = outcome(Outcome::Price),
            map = outcome(Outcome::NoWayToMap), both = outcome(Outcome::PriceAndMap),
            dungeon = outcome(Outcome::DungeonGoal);
        uint32_t const finished = s.finished.exchange(0, std::memory_order_relaxed);
        uint64_t const maxUs = s.finishMaxUs.exchange(0, std::memory_order_relaxed);
        uint32_t const skipped = s.skipped.exchange(0, std::memory_order_relaxed);
        char line[320];
        std::snprintf(line, sizeof(line),
            "BOTPERF routeReach: keep=%u sameForAny=%u price=%u noWayToMap=%u priceAndMap=%u dungeonGoal=%u "
            "finished=%u finishMaxMs=%.1f pairsSkipped=%u",
            Keep().load(std::memory_order_relaxed), same, price, map, both, dungeon, finished, maxUs / 1000.0, skipped);
        return line;
    }
}
