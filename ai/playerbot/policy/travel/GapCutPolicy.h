#pragma once

// AiPlayerbot.GapCutMinLegYd: a move ends before the first long step of its route (over about 11 yd between two points),
// unless the stretch from its first point to that step is shorter than this. Saved paths have such steps nearly everywhere.
// Right behind the move's first point they left a leg of a yard or less: the bot ran to the near side of the step, went on
// over it, and the next move, begun at the first point again, led back (Booty Bay, 325 to 597, 2027-01-01). The step from a
// move's very first point was never cut. 0 = as before; the cuts are counted at both.
// Above 0 a move also starts before the long step the bot is on, not at a point up to that many yards earlier (StartAt).
// Only an ordinary move (MovementAction::MoveTo2) asks; the swim hand-offs keep the old rule.
// Shared by all bots: the setting and the counters are atomics. Tested in tools/test_gap_cut.cpp.

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <string>

namespace ai
{
namespace GapCut
{
    constexpr float kMaxYd = 20.0f;
    constexpr float kLongStepSq = 125.0f; // over 11.18 yd between two points: a move ends before it
    constexpr float kOnStepYd = 5.0f; // a bot this close to the line between two points is on the step
    constexpr float kSameYd = 0.25f; // out and back on one line: two steps are as close to the bot when they differ by less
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

    // Where a move starts: the route's nearest point, or the near side of a long step that follows within minLegYd along the
    // route, when the bot is on that step. A move goes over such a step, and the next one, begun at the nearest point again, led
    // back before it. At 0 always the nearest. Also the nearest when the bot is closer to a step before the long one, from the
    // step that leads to the nearest point on: it is still before the bend then.
    // usable(p): on the bot's map and walked to. yards(p): the bot to the point. stepYd(a, b): between two points.
    // project(a, b): where the bot is on the step, 0 to 1 on it.
    template <class It, class Usable, class Yards, class StepYd, class Project>
    It StartAt(It begin, It nearest, It end, float minLegYd, Usable&& usable, Yards&& yards, StepYd&& stepYd, Project&& project)
    {
        if (!(minLegYd > 0.0f) || nearest == end)
            return nearest;
        float stretch = 0.0f;
        It p = nearest;
        for (It next = std::next(p); next != end && usable(*next); p = next, ++next)
        {
            float const step = stepYd(*p, *next);
            if (step * step > kLongStepSq)
            {
                float const t = p != nearest ? project(*p, *next) : 0.0f;
                if (!(t > 0.0f && t < 1.0f))
                    return nearest;
                auto const offYd = [&](It a, It b) // the bot to the step
                {
                    float const on = project(*a, *b), toA = yards(*a), along = on * stepYd(*a, *b);
                    return !(on > 0.0f) ? toA : on < 1.0f ? std::sqrt(std::max(0.0f, toA * toA - along * along)) : yards(*b);
                };
                float const off = offYd(p, next);
                if (!(off < kOnStepYd))
                    return nearest;
                for (It a = nearest != begin && usable(*std::prev(nearest)) ? std::prev(nearest) : nearest; a != p; ++a)
                    if (offYd(a, std::next(a)) + kSameYd < off)
                        return nearest;
                return p;
            }
            stretch += step;
            if (!GoesOver(stretch, minLegYd))
                break;
        }
        return nearest;
    }

    struct Stats
    {
        std::atomic<std::uint32_t> cut{0}, cutShort{0}, over{0}, begun{0}; // begun: a move that StartAt began at the long step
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
        std::uint32_t const cut = take(s.cut), cutShort = take(s.cutShort), over = take(s.over), begun = take(s.begun);
        char line[208];
        std::snprintf(line, sizeof(line), "moves at a long step of their route (%u s, GapCutMinLegYd %.1f): cut %u, of them under %.0f yd long %u, gone over %u, begun at the step %u",
            seconds, minLegYd, cut, kShortYd, cutShort, over, begun);
        return line;
    }
}
}
