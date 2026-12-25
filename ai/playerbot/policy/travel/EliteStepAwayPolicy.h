#pragma once

// The step away from an elite ("avoid elite"): it tries five directions, each with a full route plan of 10 to 55 ms.
//
// AiPlayerbot.EliteAvoidRetrySec (live on `.reload config`), 0 = all five in one turn, and again on the next turn when
// none works. Above 0:
//  - after a failed direction the turn stops once it has used AiPlayerbot.BotTurnDeadlineMs (0 = no stop), and the next
//    turn goes on with the next direction. The first direction of a turn is always tried;
//  - when all five failed, the bot waits this many seconds before it tries again. The wait ends early when the bot moved
//    kNewPlaceYd, when it is another elite, or when the elite came kNewPlaceYd nearer.
// The state is one bot's, touched only in its own turn (EliteMeetings). Tested in tools/test_elite_step_away.cpp.

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace ai
{
namespace EliteStepAway
{
    // Straight away from the elite first, then fanning out to the sides (radians).
    constexpr float kTurns[] = { 0.0f, 0.6f, -0.6f, 1.2f, -1.2f };
    constexpr int kDirections = static_cast<int>(sizeof(kTurns) / sizeof(kTurns[0]));
    constexpr float kNewPlaceYd = 5.0f;
    // A stopped round older than this starts over: the elite went and came back.
    constexpr std::uint32_t kResumeMs = 10000;
    constexpr std::uint32_t kMaxRetrySec = 600;

    // ---- the setting --------------------------------------------------------

    inline std::atomic<std::uint32_t>& RetrySec()
    {
        static std::atomic<std::uint32_t> sec{0}; // T4: locked (an atomic)
        return sec;
    }

    inline std::uint32_t ClampRetrySec(std::uint32_t sec) { return std::min(sec, kMaxRetrySec); }

    // ---- the stop -----------------------------------------------------------

    // When a turn may start no other direction (0 = never stops). turnStopUs: the turn's own deadline, 0 when it has
    // none; a grace turn's limit is not this one, so then the time counts from the start of the action.
    inline std::uint64_t StopAtUs(std::uint32_t retrySec, std::uint32_t deadlineMs, std::uint64_t turnStopUs, bool graceTurn,
        std::uint64_t actionStartUs)
    {
        if (!retrySec || !deadlineMs)
            return 0;
        return turnStopUs && !graceTurn ? turnStopUs : actionStartUs + static_cast<std::uint64_t>(deadlineMs) * 1000;
    }

    // Asked after direction `failed` found no way: does the turn stop here? After the last one the round is over anyway.
    inline bool StopAfter(int failed, std::uint64_t stopAtUs, std::uint64_t nowUs)
    {
        return failed + 1 < kDirections && stopAtUs && nowUs >= stopAtUs;
    }

    // ---- the next direction and the wait ------------------------------------

    struct Place
    {
        std::uint64_t elite = 0;
        float eliteYd = 0.0f; // from the bot to the elite
        std::uint32_t mapId = 0;
        float x = 0.0f, y = 0.0f, z = 0.0f; // the bot
    };

    // The same elite, and the bot moved less than kNewPlaceYd.
    inline bool SamePlace(Place const& a, Place const& b)
    {
        float const dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
        return a.elite == b.elite && a.mapId == b.mapId && dx * dx + dy * dy + dz * dz < kNewPlaceYd * kNewPlaceYd;
    }

    class Round
    {
    public:
        static constexpr int kWait = -1;

        // The direction this turn starts with, or kWait.
        int Begin(Place const& now, std::uint32_t nowMs, std::uint32_t retrySec)
        {
            if (retrySec && state != State::None && SamePlace(from, now))
            {
                std::uint32_t const agoMs = nowMs - atMs;
                if (state == State::Stopped && agoMs < kResumeMs)
                    return next;
                if (state == State::Blocked && agoMs < retrySec * 1000 && now.eliteYd > from.eliteYd - kNewPlaceYd)
                    return kWait;
            }
            state = State::None;
            return 0;
        }

        // The turn's time is spent. A round stopped again keeps the place it began at, so small steps cannot add up unseen.
        void Stop(int nextDirection, Place const& now, std::uint32_t nowMs)
        {
            if (state != State::Stopped)
                from = now;
            state = State::Stopped;
            next = nextDirection;
            atMs = nowMs;
        }

        void AllBlocked(Place const& now, std::uint32_t nowMs)
        {
            state = State::Blocked;
            from = now;
            atMs = nowMs;
        }

        void Moved() { state = State::None; }

    private:
        enum class State : std::uint8_t { None, Stopped, Blocked };
        State state = State::None;
        int next = 0;
        Place from;
        std::uint32_t atMs = 0;
    };

    // ---- the "elite step away" line -----------------------------------------

    enum class End
    {
        Moved,      // stepped away
        Stopped,    // the turn's time was spent, goes on next turn
        AllBlocked, // the last direction failed too
        Count
    };

    struct Stats
    {
        std::atomic<std::uint32_t> ends[static_cast<int>(End::Count)] = {};
        std::atomic<std::uint32_t> waits{0};
        std::atomic<std::uint64_t> longestUs{0};
    };

    inline Stats& Counters()
    {
        static Stats stats; // T4: locked (atomics)
        return stats;
    }

    // One turn that planned at least one direction. us: its directions, the move included.
    inline void Note(Stats& s, End end, std::uint64_t us)
    {
        s.ends[static_cast<int>(end)].fetch_add(1, std::memory_order_relaxed);
        std::uint64_t seen = s.longestUs.load(std::memory_order_relaxed);
        while (us > seen && !s.longestUs.compare_exchange_weak(seen, us, std::memory_order_relaxed))
        {
        }
    }

    inline void NoteWait(Stats& s) { s.waits.fetch_add(1, std::memory_order_relaxed); }

    // The five-minute line; takes (clears) every counter. tries is the sum of the ends.
    inline std::string TakeLine(Stats& s, std::uint32_t seconds, std::uint32_t retrySec)
    {
        auto const take = [&s](End end) { return s.ends[static_cast<int>(end)].exchange(0, std::memory_order_relaxed); };
        std::uint32_t const moved = take(End::Moved);
        std::uint32_t const stopped = take(End::Stopped);
        std::uint32_t const blocked = take(End::AllBlocked);
        std::uint32_t const waits = s.waits.exchange(0, std::memory_order_relaxed);
        std::uint64_t const longestUs = s.longestUs.exchange(0, std::memory_order_relaxed);
        char buf[256];
        std::snprintf(buf, sizeof(buf),
            "elite step away (%u s, EliteAvoidRetrySec %u): tries %u, moved %u, stopped at the limit %u, all blocked %u, "
            "waits %u, longest %u ms",
            seconds, retrySec, moved + stopped + blocked, moved, stopped, blocked, waits,
            static_cast<std::uint32_t>(longestUs / 1000));
        return buf;
    }
}
}
