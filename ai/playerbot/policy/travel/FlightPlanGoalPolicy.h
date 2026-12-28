#pragma once

// A flight plan counts only for the trip it was made for.
//
// The plan is two flight masters, made once when a bot picks a trip (DecideFlightPlanForTarget). Whoever sends the bot
// somewhere else afterwards (`go`, a world buff) leaves it in place, and the bot walks to the old trip's flight master.
// AiPlayerbot.FlightPlanGoalYd (live on `.reload config`):
//  - 0 = the old way: a plan counts for whatever goal the bot has now.
//  - above 0: it counts only while the goal is on the same map and within that many yards of the goal it was made for.
//    A plan made before the setting counts too: its goal is stored at 0 as well.
// The goal is one bot's, touched only in its own turn. The counters are atomics. Tested in tools/test_flight_plan_goal.cpp.

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

namespace ai
{
namespace FlightPlanGoal
{
    inline std::atomic<std::uint32_t>& GoalYd()
    {
        static std::atomic<std::uint32_t> yd{0}; // T4: locked (an atomic)
        return yd;
    }

    struct Goal
    {
        bool known = false; // false: no goal was stored with the plan
        std::uint32_t mapId = 0;
        float x = 0.0f, y = 0.0f, z = 0.0f;
    };

    // Yards from the goal of the plan to the goal of now; -1 = no goal stored or another map.
    inline float YardsBetween(Goal const& plan, Goal const& now)
    {
        if (!plan.known || !now.known || plan.mapId != now.mapId)
            return -1.0f;
        float const dx = plan.x - now.x, dy = plan.y - now.y, dz = plan.z - now.z;
        return std::sqrt(dx * dx + dy * dy + dz * dz);
    }

    inline bool Counts(std::uint32_t goalYd, Goal const& plan, Goal const& now)
    {
        if (!goalYd)
            return true;
        float const yards = YardsBetween(plan, now);
        return yards >= 0.0f && yards <= static_cast<float>(goalYd);
    }

    // ---- who set the trip the plan was not made for -------------------------

    enum class By : std::uint8_t
    {
        Go,
        WorldBuff,
        WalkTest,
        NewPoint, // another place of the destination the plan was made for
        Other,
        Count
    };

    // reason: what the bot override registry holds for the bot (BotOverrides.h), empty = nothing. It is empty for every bot
    // while AiPlayerbot.LivingWorld is 0.
    inline By WhoSet(std::string const& reason, bool sameDestination)
    {
        if (reason == "go")
            return By::Go;
        if (reason == "world-buff")
            return By::WorldBuff;
        if (reason == "walk-test")
            return By::WalkTest;
        return sameDestination ? By::NewPoint : By::Other;
    }

    inline char const* Name(By by)
    {
        switch (by)
        {
            case By::Go:        return "go";
            case By::WorldBuff: return "world buff";
            case By::WalkTest:  return "walk test";
            case By::NewPoint:  return "new point";
            default:            return "other";
        }
    }

    // ---- the counters -------------------------------------------------------

    struct Stats
    {
        std::atomic<std::uint32_t> made{0}, boarded{0};
        std::atomic<std::uint32_t> dropped[static_cast<std::size_t>(By::Count)] = {};
    };

    inline Stats& Counters()
    {
        static Stats stats; // T4: locked (atomics)
        return stats;
    }

    inline void Add(std::atomic<std::uint32_t>& n) { n.fetch_add(1, std::memory_order_relaxed); }
    inline void Dropped(Stats& s, By by) { Add(s.dropped[static_cast<std::size_t>(by)]); }

    // The five-minute line; takes (clears) every counter.
    inline std::string TakeLine(Stats& s, std::uint32_t seconds, std::uint32_t goalYd)
    {
        auto const take = [](std::atomic<std::uint32_t>& n) { return n.exchange(0, std::memory_order_relaxed); };
        std::uint32_t const made = take(s.made), boarded = take(s.boarded);
        char buf[96];
        std::snprintf(buf, sizeof(buf), "flight plans (%u s, FlightPlanGoalYd %u): made %u, boarded %u, dropped", seconds, goalYd, made, boarded);
        std::string line = buf, parts;
        std::uint32_t all = 0;
        for (std::size_t i = 0; i < static_cast<std::size_t>(By::Count); ++i)
        {
            std::uint32_t const n = take(s.dropped[i]);
            all += n;
            parts += std::string(i ? ", " : "") + Name(static_cast<By>(i)) + " " + std::to_string(n);
        }
        return line + " " + std::to_string(all) + " (" + parts + ")";
    }
}
}
