#pragma once

// How often a bot's trip runs out of time, trips over a road and others apart. Counting only: nothing here changes a trip.
//
// A trip's clock is twice the straight running time (TravelTarget::SetStatus). Only a clock that ran out by itself is a
// trip out of time: other code drops a trip by shortening its clock (SetExpireIn), and that is counted on its own.
// Trips that end in another way (failed moves, a destination that is no longer wanted) and forced trips, which have no
// clock, are left out. Pure header (std only), tested in tools/test_trip_clock_policy.cpp. Temporary.

#include <atomic>
#include <cstdint>
#include <string>

namespace ai
{
namespace TripClock
{
    enum End : std::uint32_t
    {
        kArrived = 0,
        kOutOfTime, // the clock ran out by itself
        kCutShort,  // the clock was shortened to drop the trip
        kEnds
    };

    struct Stats
    {
        std::atomic<std::uint32_t> ends[2][kEnds]{}; // [over a road]
    };

    inline Stats& Counters()
    {
        static Stats stats; // T4: locked (atomic)
        return stats;
    }

    // Whether a new end of the clock drops the trip. A wait for a group member only adds time.
    inline bool Shortens(std::uint32_t expireMs, std::int32_t leftMs)
    {
        return std::int64_t(expireMs) < std::int64_t(leftMs);
    }

    inline void Count(Stats& stats, bool road, End end)
    {
        stats.ends[road ? 1 : 0][end].fetch_add(1, std::memory_order_relaxed);
    }

    // The line, and every count back to 0.
    inline std::string TakeLine(Stats& stats, std::uint32_t sec)
    {
        std::string line = "trips out of time (" + std::to_string(sec) + " s):";
        for (bool const road : {true, false})
        {
            auto& ends = stats.ends[road ? 1 : 0];
            auto const take = [&](End end) { return std::to_string(ends[end].exchange(0, std::memory_order_relaxed)); };
            line += road ? " over a road " : "; others ";
            line += take(kOutOfTime);
            line += ", arrived ";
            line += take(kArrived);
            line += ", cut short ";
            line += take(kCutShort);
        }
        return line;
    }
}
}
