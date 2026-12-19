#pragma once
// C3-0 (planner 2026-12-19, roadmap "C-3 plan"; Jeff: "queue up actions instead of thinking every tick"): the measure
// before the combat action queue, no behaviour change. On the BOTPERF host switch (AiPlayerbot.BotPerfHost), one line
// per BOTPERF window, per class with combat turns:
//   "BOTPERF c3 warrior:gapP50=<ms>,gapP90=<ms>,gaps=<n>,turns=<n>,fullThinkPct=<pct>,usPerTurn=<us> priest:..."
// gap: from the moment the bot could act again (the end of its GCD or of its cast or channel, whichever is later) to
// the start of its next GCD or cast-time spell, in combat. A gap over kBreakMs is a lull (no target, walking), not
// counted. The GCD is the spell's own StartRecoveryTime (PlayerbotAI::NoteSpellGlobalCooldown), never assumed 1.5 s.
// turns: the bot's combat turns (UpdateAI with the bot in combat); fullThinkPct: those that ran the engine (DoNextAction:
// the trigger pass and the action walk) rather than waiting out their delay; usPerTurn: their average time.
// Any thread (the T4 phase's turns): relaxed atomics. Plain C++ (tools/test_combat_queue_perf.cpp).

#include <atomic>
#include <cstdint>
#include <string>

namespace TortoiseBots {
namespace C3 {

constexpr uint32_t kClassSlots = 12;  // class ids 1..11
constexpr uint32_t kBucketMs = 25;
constexpr uint32_t kBuckets = 200;    // 0..4999 ms
constexpr uint32_t kBreakMs = 5000;   // a longer gap is a lull, not a cast gap

inline char const* ClassName(uint32_t cls)
{
    static char const* const names[kClassSlots] = { "?", "warrior", "paladin", "hunter", "rogue", "priest", "?",
        "shaman", "mage", "warlock", "?", "druid" };
    return cls < kClassSlots ? names[cls] : "?";
}

struct Stats
{
    std::atomic<uint32_t> gaps[kClassSlots][kBuckets]; // static storage: zero
    std::atomic<uint64_t> turns[kClassSlots];
    std::atomic<uint64_t> fullThinks[kClassSlots];
    std::atomic<uint64_t> turnUs[kClassSlots];
};

inline Stats& TheStats()
{
    static Stats stats;  // T4: locked (atomics only)
    return stats;
}

// The gap from readyAtMs (0: none known) to nowMs; -1 when there is none to count (no previous cast, or a lull).
inline int64_t GapMs(uint32_t readyAtMs, uint32_t nowMs)
{
    if (!readyAtMs)
        return -1;
    int64_t const gap = static_cast<int64_t>(nowMs) - static_cast<int64_t>(readyAtMs);
    if (gap < 0)
        return 0; // cast as soon as it could (a queued cast, a GCD shorter than recorded)
    return gap >= kBreakMs ? -1 : gap;
}

inline void NoteGap(uint32_t cls, uint32_t gapMs)
{
    if (cls >= kClassSlots)
        return;
    uint32_t const bucket = gapMs / kBucketMs < kBuckets ? gapMs / kBucketMs : kBuckets - 1;
    TheStats().gaps[cls][bucket].fetch_add(1, std::memory_order_relaxed);
}

inline void NoteTurn(uint32_t cls, uint64_t us, bool fullThink)
{
    if (cls >= kClassSlots)
        return;
    Stats& s = TheStats();
    s.turns[cls].fetch_add(1, std::memory_order_relaxed);
    s.turnUs[cls].fetch_add(us, std::memory_order_relaxed);
    if (fullThink)
        s.fullThinks[cls].fetch_add(1, std::memory_order_relaxed);
}

// The bucket's middle at the pct-th percentile of counts (n samples); 0 with none.
inline uint32_t PercentileMs(uint32_t const* counts, uint64_t n, uint32_t pct)
{
    if (!n)
        return 0;
    uint64_t const rank = (n * pct + 99) / 100; // 1-based
    uint64_t seen = 0;
    for (uint32_t b = 0; b < kBuckets; ++b)
    {
        seen += counts[b];
        if (seen >= rank)
            return b * kBucketMs + kBucketMs / 2;
    }
    return kBuckets * kBucketMs;
}

// "c3 warrior:gapP50=..,... priest:..." for the classes with combat turns or gaps; resets the window.
inline std::string TakeLine()
{
    Stats& s = TheStats();
    std::string line = "c3";
    for (uint32_t cls = 1; cls < kClassSlots; ++cls)
    {
        uint32_t counts[kBuckets];
        uint64_t n = 0;
        for (uint32_t b = 0; b < kBuckets; ++b)
        {
            counts[b] = s.gaps[cls][b].exchange(0, std::memory_order_relaxed);
            n += counts[b];
        }
        uint64_t const turns = s.turns[cls].exchange(0, std::memory_order_relaxed);
        uint64_t const full = s.fullThinks[cls].exchange(0, std::memory_order_relaxed);
        uint64_t const us = s.turnUs[cls].exchange(0, std::memory_order_relaxed);
        if (!turns && !n)
            continue;
        line += std::string(" ") + ClassName(cls) + ":gapP50=" + std::to_string(PercentileMs(counts, n, 50)) +
            ",gapP90=" + std::to_string(PercentileMs(counts, n, 90)) + ",gaps=" + std::to_string(n) +
            ",turns=" + std::to_string(turns) + ",fullThinkPct=" + std::to_string(turns ? full * 100 / turns : 0) +
            ",usPerTurn=" + std::to_string(turns ? us / turns : 0);
    }
    return line;
}

} // namespace C3
} // namespace TortoiseBots
