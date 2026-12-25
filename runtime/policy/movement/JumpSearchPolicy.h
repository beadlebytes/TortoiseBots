#pragma once

// The search for a place to jump from (JumpAction: chase, follow, position, tome) and its
// limit, AiPlayerbot.JumpSearchSpots (default 0 = the old search). Pure policy, no core
// types, so tools/test_jump_search_policy.cpp builds it standalone.
//
// The old search tries up to 99 random spots in one turn, each a full jump test (about nine
// directions): 50 to 61 ms when none works. Above 0 a bot first asks the walk to its target,
// because a short one refuses the jump after the search anyway (IsJumpFasterThanWalking),
// and then tries only that many spots. It looks again a few seconds later.
// The setting and the counters are shared by all bots, whose turns can run on several
// threads, so they are atomics.

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace ai::JumpSearchPolicy
{
    // With a walk of this length or less no bot jumps to its target by itself.
    constexpr float kShortWalkYd = 20.0f;

    // The old search: spots tried and random points asked for.
    constexpr std::uint32_t kOldSpots = 99;
    constexpr std::uint32_t kOldPoints = 499;
    // Not every random point is a usable spot.
    constexpr std::uint32_t kPointsPerSpot = 5;

    // ---- the setting (re-read live on `.reload config`) ---------------------

    inline std::atomic<std::uint32_t>& Spots()
    {
        static std::atomic<std::uint32_t> spots{0};
        return spots;
    }

    // Anything but a number above 0 is 0; never more spots than the old search.
    inline std::uint32_t ParseSpots(std::string const& value)
    {
        long const n = std::atol(value.c_str());
        return n <= 0 ? 0u : static_cast<std::uint32_t>(std::min<long>(n, kOldSpots));
    }

    // ---- the rules ----------------------------------------------------------

    struct Limits
    {
        std::uint32_t spots = kOldSpots;
        std::uint32_t points = kOldPoints;
        std::uint32_t pathTests = 0; // jump tests along the walk path, 0 = no limit
    };

    // byCommand: a player asked for this jump (`tome`), which keeps the old search.
    inline bool Limited(std::uint32_t setting, bool byCommand)
    {
        return setting > 0 && !byCommand;
    }

    inline Limits LimitsFor(std::uint32_t setting, bool byCommand)
    {
        Limits limits;
        if (Limited(setting, byCommand))
        {
            limits.spots = setting;
            limits.points = setting * kPointsPerSpot;
            limits.pathTests = setting;
        }
        return limits;
    }

    inline bool ShortWalk(bool hasWalk, float walkYd)
    {
        return hasWalk && walkYd <= kShortWalkYd;
    }

    // One search, handed through JumpAction's functions.
    struct Search
    {
        Limits limits;
        std::uint32_t tests = 0;      // jump tests made
        bool stoppedByLimit = false;  // a part of it ended because its limit was reached

        // Random spot number n (from 1) may be tried.
        bool SpotAllowed(std::uint32_t n)
        {
            if (n <= limits.spots)
                return true;
            stoppedByLimit = true;
            return false;
        }

        // Random point number n (from 1) may be asked for.
        bool PointAllowed(std::uint32_t n)
        {
            if (n <= limits.points)
                return true;
            stoppedByLimit = true;
            return false;
        }

        // One more jump test along the walk path, which began after testsBefore tests.
        bool PathTestAllowed(std::uint32_t testsBefore)
        {
            if (!limits.pathTests || tests - testsBefore < limits.pathTests)
                return true;
            stoppedByLimit = true;
            return false;
        }
    };

    // ---- the "jump searches" line -------------------------------------------

    enum class End
    {
        ShortWalk,     // not searched: the walk is short
        NoSpot,        // nowhere to jump from
        WalkingFaster, // found, but the jump would not save enough
        Went,          // walked to the spot, or jumped
        MoveRefused,   // found and worth it, but the walk or the jump did not start
        Count
    };

    struct Stats
    {
        std::atomic<std::uint32_t> ends[static_cast<int>(End::Count)] = {};
        std::atomic<std::uint32_t> noSpotByLimit{0};
        std::atomic<std::uint32_t> tests{0};
        std::atomic<std::uint64_t> totalUs{0};
        std::atomic<std::uint64_t> longestUs{0};
    };

    inline Stats& Counters()
    {
        static Stats stats;
        return stats;
    }

    // One finished try. us: the walk check and the search, without the move that follows.
    inline void Note(Stats& s, End end, Search const& search, std::uint64_t us)
    {
        s.ends[static_cast<int>(end)].fetch_add(1, std::memory_order_relaxed);
        if (end == End::NoSpot && search.stoppedByLimit)
            s.noSpotByLimit.fetch_add(1, std::memory_order_relaxed);
        s.tests.fetch_add(search.tests, std::memory_order_relaxed);
        s.totalUs.fetch_add(us, std::memory_order_relaxed);
        std::uint64_t seen = s.longestUs.load(std::memory_order_relaxed);
        while (us > seen && !s.longestUs.compare_exchange_weak(seen, us, std::memory_order_relaxed))
        {
        }
    }

    // The five-minute line; takes (clears) every counter. tries is the sum of the ends.
    inline std::string TakeLine(Stats& s, std::uint32_t seconds, std::uint32_t setting)
    {
        std::uint32_t n[static_cast<int>(End::Count)];
        std::uint32_t tries = 0;
        for (int i = 0; i < static_cast<int>(End::Count); ++i)
        {
            n[i] = s.ends[i].exchange(0, std::memory_order_relaxed);
            tries += n[i];
        }
        auto const of = [&n](End end) { return n[static_cast<int>(end)]; };
        std::uint32_t const byLimit = s.noSpotByLimit.exchange(0, std::memory_order_relaxed);
        std::uint32_t const tests = s.tests.exchange(0, std::memory_order_relaxed);
        std::uint64_t const totalUs = s.totalUs.exchange(0, std::memory_order_relaxed);
        std::uint64_t const longestUs = s.longestUs.exchange(0, std::memory_order_relaxed);
        char buf[384];
        std::snprintf(buf, sizeof(buf),
            "jump searches (%u s, JumpSearchSpots %u): tries %u, short walk %u, no spot %u (stopped by the limit %u), "
            "walking faster %u, went %u, move refused %u, jump tests %u, %u ms in all, longest %u ms",
            seconds, setting, tries, of(End::ShortWalk), of(End::NoSpot), byLimit, of(End::WalkingFaster), of(End::Went),
            of(End::MoveRefused), tests, static_cast<std::uint32_t>(totalUs / 1000), static_cast<std::uint32_t>(longestUs / 1000));
        return buf;
    }
}
