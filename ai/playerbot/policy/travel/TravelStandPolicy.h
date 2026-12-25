#pragma once

// A bot that stands still while its travel moves report success ("move to travel target").
//
// The watchdog: standing within kCircleYd for a whole window counts as one failed move, and six failures give the target
// up (TravelTarget::IsMaxRetry). AiPlayerbot.TravelStandCountSec (live on `.reload config`):
//  - 0 = the old way: a window of 5 s, and every other move takes a failure off. At several turns a second the count is
//    back at 0 before the next window ends, so a standing bot never gives up.
//  - above 0: the window in seconds, and a move takes a failure off only when the bot has left the circle. A bot a player
//    can see gets one small step toward the goal per place; the next time there it drops the target.
// Watch and Stands are one bot's, touched only in its own turn (MoveToTravelTargetAction). The counters are atomics.
// Tested in tools/test_travel_stand.cpp.

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>

namespace ai
{
namespace TravelStand
{
    constexpr float kCircleYd = 2.0f;         // a walking bot covers this in about a second
    constexpr std::uint32_t kOldCountSec = 5; // the window at 0
    constexpr std::uint32_t kMinCountSec = 2; // six of 1 s would drop a trip during a 10 s teleport cast
    constexpr std::uint32_t kMaxCountSec = 60;

    // ---- the setting --------------------------------------------------------

    inline std::atomic<std::uint32_t>& CountSec()
    {
        static std::atomic<std::uint32_t> sec{0}; // T4: locked (an atomic)
        return sec;
    }

    inline std::uint32_t ClampCountSec(std::uint32_t sec) 
    {
        return sec ? std::clamp(sec, kMinCountSec, kMaxCountSec) : 0;
    }

    // Above 0 a give-up teleports only out of every player's sight, the way the core shows a unit to a player: by flat
    // distance, whatever the height between them. The margin: the grey distance, the size of both, and the 10 yd a player
    // may move before the core looks again (Visibility.RelocationLowerLimit).
    constexpr float kSightMarginYd = 15.0f;

    inline float SightYd(float reactYd, float visibleYd) { return std::max(reactYd, visibleYd + kSightMarginYd); }

    inline bool Within(float dx, float dy, float dz, float yd, bool flat)
    {
        return dx * dx + dy * dy + (flat ? 0.0f : dz * dz) < yd * yd;
    }

    // ---- the watchdog -------------------------------------------------------

    enum class Move
    {
        Walked,   // left the circle since the last check
        Standing, // in the circle, window not over (or the first check)
        Failed,   // stood in the circle for the whole window
        Exempt    // stands still by design (boat, teleport wait)
    };

    class Watch
    {
    public:
        Move Check(float x, float y, std::int64_t nowSec, std::uint32_t countSec)
        {
            float const dx = x - atX, dy = y - atY;
            if (!armed || dx * dx + dy * dy > kCircleYd * kCircleYd)
            {
                Move const move = armed ? Move::Walked : Move::Standing;
                armed = true;
                atX = x;
                atY = y;
                since = nowSec;
                return move;
            }
            if (nowSec - since < static_cast<std::int64_t>(countSec ? countSec : kOldCountSec))
                return Move::Standing;
            // A new window, so a continued stand keeps filling the failure count.
            since = nowSec;
            return Move::Failed;
        }

        void Disarm() { armed = false; }

    private:
        float atX = 0.0f, atY = 0.0f;
        std::int64_t since = 0;
        bool armed = false;
    };

    // Does this successful move take one failure off the count?
    inline bool TakesFailureOff(Move move, std::uint32_t countSec)
    {
        return countSec ? move == Move::Walked || move == Move::Exempt : move != Move::Failed;
    }

    // ---- the "travel stands" line -------------------------------------------

    constexpr std::uint32_t kGapMs = 10000;       // so long without a travel move ends a stand
    constexpr std::uint32_t kLongMs = 60000;      // "over 60 s"
    constexpr float kAgainYd = 10.0f;             // the same place as before
    constexpr std::uint32_t kAgainMs = 600000;    // and so long after

    struct Stats
    {
        std::atomic<std::uint32_t> stands{0};
        std::atomic<std::uint32_t> longStands{0};
        std::atomic<std::uint32_t> longestMs{0};
        std::atomic<std::uint32_t> gaveUp{0};
        std::atomic<std::uint32_t> again{0};
    };

    inline Stats& Counters()
    {
        static Stats stats; // T4: locked (atomics)
        return stats;
    }

    struct Spot
    {
        std::uint32_t mapId = 0;
        float x = 0.0f, y = 0.0f, z = 0.0f;

        bool operator==(Spot const& o) const { return mapId == o.mapId && x == o.x && y == o.y && z == o.z; }
        bool Within(Spot const& o, float yd) const
        {
            float const dx = x - o.x, dy = y - o.y;
            return mapId == o.mapId && dx * dx + dy * dy <= yd * yd;
        }
    };

    // The stands of one bot. A stand: travel moves from one place toward one goal, less than kGapMs apart. It is counted
    // from its first failure on, so a stand that goes on over two lines is counted once.
    class Stands
    {
    public:
        // One travel move that reported success. failed: the watchdog's window ended with it.
        void Note(Stats& s, Spot const& at, Spot const& goal, std::uint32_t nowMs, bool failed)
        {
            bool const goesOn = open && at.Within(from, kCircleYd) && goal == to && nowMs - lastMs <= kGapMs;
            lastMs = nowMs;
            if (!goesOn)
            {
                // A failure on the first move is the pause before it, not a stand.
                open = true;
                counted = isLong = false;
                from = at;
                to = goal;
                startMs = nowMs;
                return;
            }
            if (failed && !counted)
            {
                counted = true;
                s.stands.fetch_add(1, std::memory_order_relaxed);
                if (hasGivenUp && nowMs - gaveUpMs < kAgainMs && at.Within(gaveUpAt, kAgainYd))
                    s.again.fetch_add(1, std::memory_order_relaxed);
            }
            if (!counted)
                return;
            std::uint32_t const ms = nowMs - startMs;
            if (ms >= kLongMs && !isLong)
            {
                isLong = true;
                s.longStands.fetch_add(1, std::memory_order_relaxed);
            }
            std::uint32_t seen = s.longestMs.load(std::memory_order_relaxed);
            while (ms > seen && !s.longestMs.compare_exchange_weak(seen, ms, std::memory_order_relaxed))
            {
            }
        }

        // A boat or a teleport wait: whatever stood before is over.
        void End() { open = false; }

        // The target was dropped, or the bot teleported to it. Only a counted stand gives up.
        void GaveUp(Stats& s, std::uint32_t nowMs)
        {
            // The last good move long ago: a later trip was refused, this stand was over.
            if (!open || !counted || nowMs - lastMs > kGapMs)
                return;
            s.gaveUp.fetch_add(1, std::memory_order_relaxed);
            hasGivenUp = true;
            gaveUpMs = nowMs;
            gaveUpAt = from;
            open = false;
        }

        // A watched bot: may it take the small step toward the goal? Not a second time from the same place.
        bool MayStep(Spot const& at, Spot const& goal, std::uint32_t nowMs, std::uint32_t countSec) const
        {
            return !countSec || !hasStepped || !(goal == steppedTo) || nowMs - steppedMs >= kAgainMs ||
                !at.Within(steppedFrom, kAgainYd);
        }

        void Stepped(Spot const& at, Spot const& goal, std::uint32_t nowMs)
        {
            hasStepped = true;
            steppedFrom = at;
            steppedTo = goal;
            steppedMs = nowMs;
        }

    private:
        bool open = false, counted = false, isLong = false, hasGivenUp = false, hasStepped = false;
        std::uint32_t startMs = 0, lastMs = 0, gaveUpMs = 0, steppedMs = 0;
        Spot from, to, gaveUpAt, steppedFrom, steppedTo;
    };

    // The five-minute line; takes (clears) every counter.
    inline std::string TakeLine(Stats& s, std::uint32_t seconds, std::uint32_t countSec)
    {
        auto const take = [](std::atomic<std::uint32_t>& n) { return n.exchange(0, std::memory_order_relaxed); };
        std::uint32_t const stands = take(s.stands), longStands = take(s.longStands), longestMs = take(s.longestMs);
        std::uint32_t const gaveUp = take(s.gaveUp), again = take(s.again);
        char buf[224];
        std::snprintf(buf, sizeof(buf),
            "travel stands (%u s, TravelStandCountSec %u): stands %u, over 60 s %u, longest %u s, gave up %u, again %u",
            seconds, countSec, stands, longStands, longestMs / 1000, gaveUp, again);
        return buf;
    }
}
}
