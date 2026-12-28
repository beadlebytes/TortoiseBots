#pragma once

// Counts bots without a group that wait because of an old answer. Changes nothing a bot does.
//
// "group ready" holds a hurt bot without a group back while it has attackers, an enemy player near or a target. It takes the
// answers it finds, however old (GroupReadyValue, AI_VALUE_LAZY), so a yes can hold the bot long after the danger has gone.
// Every kAskMs of such a wait the three questions are worked out afresh, beside the kept answers, and only counted.
// Question to settle: are bots held for more than 10 s by an answer that is no longer true? Then this goes, with the fix.
// Watch is one bot's, touched only in its own turn. The counters are atomics. Tested in tools/test_old_fight_answer.cpp.

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>

namespace ai
{
namespace OldFightAnswer
{
    constexpr std::uint32_t kAskMs = 10000;
    constexpr std::uint32_t kGapMs = 15000; // not asked for this long: the wait is over (a bot at rest has a turn every 10 s)

    struct Stats
    {
        std::atomic<std::uint32_t> held{0}, over{0}, no{0}, noTwice{0}, longestMs{0}, oldestSec{0};
    };

    inline Stats& Counters()
    {
        static Stats stats; // T4: locked (atomics)
        return stats;
    }

    inline void Add(std::atomic<std::uint32_t>& n) { n.fetch_add(1, std::memory_order_relaxed); }

    inline void Raise(std::atomic<std::uint32_t>& most, std::uint32_t value)
    {
        std::uint32_t seen = most.load(std::memory_order_relaxed);
        while (seen < value && !most.compare_exchange_weak(seen, value, std::memory_order_relaxed)) {}
    }

    class Watch
    {
    public:
        // held: the kept answers alone hold the bot back now. True: work them out afresh and call Asked.
        bool Check(Stats& s, bool held, std::uint32_t nowMs)
        {
            if (open && (!held || nowMs - lastMs > kGapMs))
                open = false;
            if (!held)
                return false;
            if (!open)
            {
                *this = Watch();
                open = true;
                startMs = askedMs = nowMs;
                Add(s.held);
            }
            lastMs = nowMs;
            Raise(s.longestMs, HeldMs());
            if (!isOver && HeldMs() > kAskMs)
            {
                isOver = true;
                Add(s.over);
            }
            if (nowMs - askedMs < kAskMs)
                return false;
            askedMs = nowMs;
            return true;
        }

        // yes: a fresh answer would still hold the bot. ageSec: how old the kept one is. True: the first no of this wait.
        bool Asked(Stats& s, bool yes, std::uint32_t ageSec)
        {
            if (yes)
            {
                noes = 0;
                return false;
            }
            Raise(s.oldestSec, ageSec);
            ++noes;
            if (noes == 2 && !twice)
            {
                twice = true;
                Add(s.noTwice);
            }
            if (once)
                return false;
            once = true;
            Add(s.no);
            return true;
        }

        std::uint32_t HeldMs() const { return lastMs - startMs; }

    private:
        bool open = false, isOver = false, once = false, twice = false;
        std::uint32_t startMs = 0, lastMs = 0, askedMs = 0, noes = 0;
    };

    // The five-minute line; takes (clears) every counter.
    inline std::string TakeLine(Stats& s, std::uint32_t seconds)
    {
        auto const take = [](std::atomic<std::uint32_t>& n) { return n.exchange(0, std::memory_order_relaxed); };
        std::uint32_t const held = take(s.held), over = take(s.over), no = take(s.no), twice = take(s.noTwice);
        std::uint32_t const longestMs = take(s.longestMs), oldest = take(s.oldestSec);
        char buf[224];
        std::snprintf(buf, sizeof(buf),
            "old fight answers (%u s): held %u, over 10 s %u, fresh no %u, no twice %u, longest %u s, oldest wrong answer %u s",
            seconds, held, over, no, twice, longestMs / 1000, oldest);
        return buf;
    }
}
}
