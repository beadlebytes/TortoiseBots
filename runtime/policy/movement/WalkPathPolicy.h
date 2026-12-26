#pragma once

// One path per walk for the players (AiPlayerbot.ShowOnePathPerWalk, default 0): the switch, the counters and the
// "WALKPATH" minute line. Pure policy, no core types, so tools/test_walk_path_policy.cpp builds it standalone.
//
// MovementAction::DispatchMovement starts the core's point movement, which sends a path of its own, and launches the
// checked route on top. The point movement has to be there (others ask it if a walk is under way), but players got both
// paths in the same millisecond. With the switch on they get the second one only. The server moves the bot as before.
//
// Bot turns can run on several threads, so everything here is an atomic.

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>

namespace ai::WalkPathPolicy
{
    inline std::atomic<bool>& On()
    {
        static std::atomic<bool> on{false};
        return on;
    }

    struct Stats
    {
        std::atomic<std::uint32_t> walks{0};  // routes launched with the switch on
        std::atomic<std::uint32_t> hidden{0}; // first paths players did not get, counted where the core asks
        std::atomic<std::uint32_t> shown{0};  // the route did not start: the first path went out after all
    };

    inline Stats& Counters()
    {
        static Stats s;
        return s;
    }

    inline void Count(std::atomic<std::uint32_t>& c)
    {
        c.fetch_add(1, std::memory_order_relaxed);
    }

    // The minute line; takes (clears) every counter.
    inline std::string TakeLine(Stats& s)
    {
        auto const take = [](std::atomic<std::uint32_t>& c) { return c.exchange(0, std::memory_order_relaxed); };
        std::uint32_t const walks = take(s.walks), hidden = take(s.hidden), shown = take(s.shown);
        char buf[128];
        std::snprintf(buf, sizeof(buf), "WALKPATH walks %u | first path hidden %u, shown after all %u", walks, hidden, shown);
        return buf;
    }
}
