#pragma once

// Area triggers a bot may not use, and what the long travel plans of the bots look like.
//
// AiPlayerbot.TravelTriggerCheck (live on `.reload config`): the route planner leaves out a teleport trigger whose
// condition the bot does not meet (an item, a quest). It asks with a map:
//  - 0 = the old way: the map is looked up from the trigger's box. A round trigger has no box (0,0,0), so there is no map
//    and the condition is never asked. Five triggers are like that, the two transporter pads of Booty Bay and Gnomeregan
//    among them.
//  - 1 = the bot's own map, which is the trigger's map already. AreaTriggerAction then also leaves a bot that does not
//    meet the condition where it is, instead of teleporting it itself after the server refused.
// Answer::forbidden is the right answer at both settings, for the "travel routes" line.
//
// PlanNote is one plan's, on the thread that makes it (TravelNodeMap::LastPlanNote); a think-pool plan carries it back.
// Replans is one bot's, touched only in its own turn (MoveToTravelTargetAction). The counters are atomics, the links and
// bots are behind the mutex of Stats. Tested in tools/test_travel_trigger.cpp.

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <map>
#include <mutex>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ai
{
namespace TravelTrigger
{
    constexpr float kStubYd = 20.0f;               // a walk link whose stored path ends further than this from its node
    constexpr std::uint32_t kReplanFrom = 3;       // the first plan for one target that gets a line
    constexpr std::uint32_t kReplanFromTest = 2;   // the same for a bot of the walk test
    constexpr std::uint32_t kReplanLineMs = 60000; // one line per bot in this time
    constexpr std::uint32_t kReplanGapMs = 600000; // no plan for this long: the count starts again
    constexpr float kSameTargetYd = 1.0f;
    constexpr std::size_t kTopLinks = 5;

    // ---- the setting --------------------------------------------------------

    inline std::atomic<std::uint32_t>& Check()
    {
        static std::atomic<std::uint32_t> on{0}; // T4: locked (an atomic)
        return on;
    }

    // ---- may the bot use the trigger ----------------------------------------

    struct Answer
    {
        bool refused = false;   // what the planner is told, by the setting
        bool forbidden = false; // the bot does not meet the condition, asked with its own map
    };

    // oldMap and ownMap give a map pointer (or null), met(map) asks the condition. onBotMap: a teleport trigger on the
    // bot's own map; the others are never asked.
    template <class OldMap, class OwnMap, class Met>
    Answer Ask(std::uint32_t setting, bool onBotMap, std::uint32_t condition, OldMap&& oldMap, OwnMap&& ownMap, Met&& met)
    {
        Answer answer;
        if (!onBotMap)
            return answer;
        auto* const own = condition ? ownMap() : nullptr;
        answer.forbidden = own && !met(own);
        if (setting)
        {
            answer.refused = answer.forbidden;
            return answer;
        }
        auto* const old = oldMap(); // also without a condition: the lookup loads the map tile, as it always did
        if (old && condition)
            answer.refused = old == own ? answer.forbidden : !met(old);
        return answer;
    }

    // ---- what one plan looked like ------------------------------------------

    using Link = std::pair<std::uint32_t, std::uint32_t>; // stored node ids; 0 = a node that is not in the database

    struct PlanNote
    {
        bool made = false;                   // a plan was finished for this move (not a kept route, not cut short)
        bool refused = false;                // the search met a trigger the bot may not use
        char const* why = "-";               // why the plan was made (TravelReplanWhy, string literals only)
        std::uint32_t fromNode = 0;          // the first node of the route, 0 when it is not a stored one
        std::string fromName;                // empty: no route over the nodes
        std::vector<Link> stubs;             // stub links on the route
        std::vector<std::uint32_t> triggers; // area triggers on the finished path
    };

    inline bool IsStub(bool sameMap, float dx, float dy, float dz)
    {
        return !sameMap || dx * dx + dy * dy + dz * dz > kStubYd * kStubYd;
    }

    // ---- the counters -------------------------------------------------------

    struct Stats
    {
        std::atomic<std::uint32_t> plans{0};
        std::atomic<std::uint32_t> overStub{0};
        std::atomic<std::uint32_t> overForbidden{0};
        std::atomic<std::uint32_t> refused{0};
        std::mutex lock; // the two below
        std::map<Link, std::uint32_t> links;
        std::unordered_set<std::uint32_t> bots;
    };

    inline Stats& Counters()
    {
        static Stats stats; // T4: locked (atomics, and a mutex for the rest)
        return stats;
    }

    // overForbidden: the finished path leads over a trigger on the bot's map whose condition it does not meet.
    inline void CountPlan(Stats& s, std::uint32_t bot, PlanNote const& note, bool overForbidden)
    {
        s.plans.fetch_add(1, std::memory_order_relaxed);
        if (overForbidden)
            s.overForbidden.fetch_add(1, std::memory_order_relaxed);
        if (note.refused)
            s.refused.fetch_add(1, std::memory_order_relaxed);
        if (note.stubs.empty())
            return;
        s.overStub.fetch_add(1, std::memory_order_relaxed);
        std::lock_guard<std::mutex> guard(s.lock);
        s.bots.insert(bot);
        for (Link const& link : note.stubs)
            ++s.links[link];
    }

    // The five-minute line; takes (clears) every counter.
    inline std::string TakeLine(Stats& s, std::uint32_t seconds, std::uint32_t setting)
    {
        auto const take = [](std::atomic<std::uint32_t>& n) { return n.exchange(0, std::memory_order_relaxed); };
        std::map<Link, std::uint32_t> links;
        std::size_t bots = 0;
        {
            std::lock_guard<std::mutex> guard(s.lock);
            links.swap(s.links);
            bots = s.bots.size();
            s.bots.clear();
        }
        std::vector<std::pair<Link, std::uint32_t>> top(links.begin(), links.end());
        std::stable_sort(top.begin(), top.end(), [](auto const& a, auto const& b) { return a.second > b.second; });
        if (top.size() > kTopLinks)
            top.resize(kTopLinks);
        std::string names;
        for (auto const& [link, count] : top)
            names += (names.empty() ? "" : " ") + std::to_string(link.first) + "-" + std::to_string(link.second) + " x" +
                std::to_string(count);
        std::uint32_t const plans = take(s.plans), overStub = take(s.overStub);
        std::uint32_t const overForbidden = take(s.overForbidden), refused = take(s.refused);
        return "travel routes (" + std::to_string(seconds) + " s, TravelTriggerCheck " + std::to_string(setting) + "): plans " +
            std::to_string(plans) + ", over a stub link " + std::to_string(overStub) + ", bots " + std::to_string(bots) +
            ", top " + (names.empty() ? "-" : names) + ", over a trigger on the bot's map it may not use " +
            std::to_string(overForbidden) + ", refused by the check " + std::to_string(refused);
    }

    // ---- the same target planned again and again -----------------------------

    struct Point
    {
        std::uint32_t map = 0;
        float x = 0, y = 0, z = 0;
        bool jump = false; // a trigger, portal or teleport point: the way between two of them is not travelled

        float Yards(Point const& to) const
        {
            float const dx = x - to.x, dy = y - to.y, dz = z - to.z;
            return std::sqrt(dx * dx + dy * dy + dz * dz);
        }
    };

    // Yards still to go on the route the bot holds: from the route point nearest to it to the end, and straight on from
    // there to the target. -1 without a route on its map.
    inline float RouteLeft(std::vector<Point> const& route, Point const& at, Point const& goal)
    {
        std::size_t nearest = route.size();
        for (std::size_t i = 0; i < route.size(); ++i)
            if (route[i].map == at.map && (nearest == route.size() || at.Yards(route[i]) < at.Yards(route[nearest])))
                nearest = i;
        if (nearest == route.size())
            return -1.0f;
        float yards = at.Yards(route[nearest]);
        for (std::size_t i = nearest + 1; i < route.size(); ++i)
            if (route[i].map == route[i - 1].map && !(route[i].jump && route[i - 1].jump))
                yards += route[i - 1].Yards(route[i]);
        if (route.back().map == goal.map)
            yards += route.back().Yards(goal);
        return yards;
    }

    class Replans
    {
    public:
        struct Due
        {
            bool line = false;
            std::uint32_t plan = 0;     // the how-manieth plan for this target
            std::uint32_t lastFrom = 0; // the first node of the plan before
        };

        // testBot(): a bot of the walk test? Asked at the second plan only.
        template <class TestBot>
        Due Plan(Point const& goal, std::uint32_t fromNode, std::uint32_t nowMs, TestBot&& testBot)
        {
            if (!plans || goal.map != target.map || goal.Yards(target) > kSameTargetYd || nowMs - planMs >= kReplanGapMs)
            {
                plans = 0;
                from = 0;
                target = goal;
            }
            Due due;
            due.plan = ++plans;
            due.lastFrom = from;
            due.line = (!hasLine || nowMs - lineMs >= kReplanLineMs) &&
                (plans >= kReplanFrom || (plans >= kReplanFromTest && testBot()));
            if (due.line)
            {
                hasLine = true;
                lineMs = nowMs;
            }
            from = fromNode;
            planMs = nowMs;
            return due;
        }

    private:
        Point target;
        std::uint32_t plans = 0, from = 0, planMs = 0, lineMs = 0;
        bool hasLine = false;
    };
}
}
