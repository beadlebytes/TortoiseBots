#pragma once

// AiPlayerbot.GapCutMinLegYd: a move ends before the first long step of its route (over about 11 yd between two points),
// unless the stretch from its first point to that step is shorter than this. Saved paths have such steps nearly everywhere.
// Right behind the move's first point they left a leg of a yard or less: the bot ran to the near side of the step, went on
// over it, and the next move, begun at the first point again, led back (Booty Bay, 325 to 597, 2027-01-01). The step from a
// move's very first point was never cut. 0 = as before; the cuts are counted at both.
// Above 0 a move also starts at the right one of points almost on one spot (StartAt).
// Only an ordinary move (MovementAction::MoveTo2) asks; the swim hand-offs keep the old rule.
// Shared by all bots: the setting and the counters are atomics. Tested in tools/test_gap_cut.cpp.

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <string>

namespace ai
{
namespace GapCut
{
    constexpr float kMaxYd = 20.0f;
    constexpr float kSameSpotYd = 1.0f; // a point less than this farther off than the nearest lies on the same spot
    constexpr float kShortYd = 3.0f; // "short" in the line, whatever the setting

    inline float ClampYd(float yd)
    {
        return yd > 0.0f ? (yd < kMaxYd ? yd : kMaxYd) : 0.0f; // not a number counts as 0
    }

    inline std::atomic<float>& MinLegYd()
    {
        static std::atomic<float> yd{0.0f}; // T4: locked (atomic)
        return yd;
    }

    // Along the route, from the move's first point to the near side of the long step. yards(a, b): between two points.
    template <class It, class Yards>
    float Stretch(It first, It nearSide, Yards&& yards)
    {
        float sum = 0.0f;
        for (; first != nearSide; ++first)
            sum += yards(*first, *std::next(first));
        return sum;
    }

    inline bool GoesOver(float stretchYd, float minLegYd)
    {
        return stretchYd < minLegYd;
    }

    // Where a move starts: the route's nearest point, or a later one right behind it that is hardly farther off and whose step
    // the bot is on. Of points almost on one spot before a long step the first can be the nearest: the move then led back to the
    // last, and the next one began at the first again. At 0 always the nearest.
    // usable(p): on the bot's map and walked to. yards(p): the bot to the point. project(a, b): where it is on the step, 0 to 1 on it.
    template <class It, class Usable, class Yards, class Project>
    It StartAt(It nearest, It end, float minLegYd, Usable&& usable, Yards&& yards, Project&& project)
    {
        if (!(minLegYd > 0.0f))
            return nearest;
        It start = nearest;
        float const limitYd = yards(*nearest) + kSameSpotYd;
        for (It p = std::next(nearest); p != end && std::next(p) != end; ++p)
        {
            if (!usable(*p) || !usable(*std::next(p)) || yards(*p) >= limitYd)
                break;
            float const t = project(*p, *std::next(p));
            if (t > 0.0f && t < 1.0f)
                start = p;
        }
        return start;
    }

    struct Stats
    {
        std::atomic<std::uint32_t> cut{0}, cutShort{0}, over{0};
    };

    inline Stats& Counters()
    {
        static Stats stats; // T4: locked (atomics)
        return stats;
    }

    inline void Count(Stats& s, float stretchYd, bool over)
    {
        (over ? s.over : s.cut).fetch_add(1, std::memory_order_relaxed);
        if (!over && stretchYd < kShortYd)
            s.cutShort.fetch_add(1, std::memory_order_relaxed);
    }

    // The five-minute line; takes (clears) every counter.
    inline std::string TakeLine(Stats& s, std::uint32_t seconds, float minLegYd)
    {
        auto const take = [](std::atomic<std::uint32_t>& n) { return n.exchange(0, std::memory_order_relaxed); };
        std::uint32_t const cut = take(s.cut), cutShort = take(s.cutShort), over = take(s.over);
        char line[160];
        std::snprintf(line, sizeof(line), "moves at a long step of their route (%u s, GapCutMinLegYd %.1f): cut %u, of them under %.0f yd long %u, gone over %u",
            seconds, minLegYd, cut, kShortYd, cutShort, over);
        return line;
    }
}
}
