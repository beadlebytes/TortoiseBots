#pragma once
// AiPlayerbot.SettledBotSlices and AiPlayerbot.RandomBotSlices (default 0 = all bots at once, live on .reload config):
// two loops of the world thread that looked at every bot in one update take a part of them at a time.
// A bot always belongs to the same slice, by its guid, so a bot that comes or goes between two slices moves no other bot
// to another one: nobody is left out of a round and nobody comes twice.
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>

namespace TortoiseBots {
namespace BotSlices {

inline constexpr uint32_t kMax = 64;

// A loop that looks at each bot in every update, to see that it is still there: 8 = one in eight gets the whole look.
inline std::atomic<uint32_t>& Settled()
{
    static std::atomic<uint32_t> slices{0};
    return slices;
}

// The pool service's round over its bots, once per RandomBotUpdateInterval (a second at least): 10 = a tenth of the bots
// each tenth of the round.
inline std::atomic<uint32_t>& RandomBots()
{
    static std::atomic<uint32_t> slices{0};
    return slices;
}

// 0 and 1 mean the same: all at once.
inline uint32_t Clean(uint32_t slices) { return slices < 2 ? 0 : std::min(slices, kMax); }

struct Slice
{
    uint32_t index = 0;
    uint32_t of = 0; // 0: every bot is in it
    bool Has(uint32_t guidLow) const { return !of || guidLow % of == index; }
};

// Whose turn it is. T4: world-thread only.
class Turn
{
public:
    Slice Next(uint32_t slices)
    {
        Begin(slices);
        if (!m_slices)
            return Slice();
        Slice const slice{m_next, m_slices};
        m_next = (m_next + 1) % m_slices;
        return slice;
    }

    // How many calls of Next are due after diffMs more, for a round of roundMs. A long update owes more than one, so a
    // round keeps its length; never more than one round. Needs two slices or more.
    uint32_t Due(uint32_t diffMs, uint32_t roundMs, uint32_t slices)
    {
        Begin(slices);
        if (!m_slices)
            return 0;
        uint64_t const all = static_cast<uint64_t>(m_owedMs) + static_cast<uint64_t>(diffMs) * m_slices;
        uint64_t const roundLen = std::max<uint32_t>(1, roundMs);
        uint64_t const due = all / roundLen;
        m_owedMs = due > m_slices ? 0 : static_cast<uint32_t>(all % roundLen);
        return static_cast<uint32_t>(std::min<uint64_t>(due, m_slices));
    }

private:
    void Begin(uint32_t slices)
    {
        slices = Clean(slices);
        if (slices == m_slices)
            return;
        m_slices = slices;
        m_next = 0;
        m_owedMs = 0;
    }

    uint32_t m_slices = 0;
    uint32_t m_next = 0;
    uint32_t m_owedMs = 0; // time since the last slice, times the number of slices
};

// Since the last "BOTPERF slices" line. T4: world-thread only.
struct Counts
{
    uint32_t updates = 0;
    uint64_t looks = 0;   // whole looks at a bot
    uint64_t glances = 0; // settled bots of another slice: only asked whether they are still in the world
    uint32_t hidden = 0;  // a whole look found something wrong with a bot that a glance calls settled: should be 0
    uint32_t visits = 0;  // the pool service at a bot
    uint32_t gapMaxMs = 0;
    uint32_t gapMinMs = UINT32_MAX;
    uint32_t sliceUsMax = 0; // the longest run over one slice (at 0: over all bots)

    void Visit(uint32_t gapMs)
    {
        ++visits;
        gapMaxMs = std::max(gapMaxMs, gapMs);
        gapMinMs = std::min(gapMinMs, gapMs);
    }
};

inline Counts& Window()
{
    static Counts counts;
    return counts;
}

inline std::string TakeLine()
{
    Counts& c = Window();
    char line[256];
    std::snprintf(line, sizeof(line), "BOTPERF slices settled=%u updates=%u looks=%llu glances=%llu hidden=%u "
        "randomBots=%u visits=%u gapMinMs=%u gapMaxMs=%u sliceUsMax=%u",
        Settled().load(std::memory_order_relaxed), c.updates, static_cast<unsigned long long>(c.looks),
        static_cast<unsigned long long>(c.glances), c.hidden, RandomBots().load(std::memory_order_relaxed), c.visits,
        c.visits ? c.gapMinMs : 0u, c.gapMaxMs, c.sliceUsMax);
    c = Counts();
    return line;
}

} // namespace BotSlices
} // namespace TortoiseBots
