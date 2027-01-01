#pragma once

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

// How an engine fills its queue each turn, with less work and the same result (Engine.cpp):
//  - AiPlayerbot.ActionPickCache: the found action is kept beside its prototype, an action that is already queued is
//    found before a node is built for it, and the strategies' default actions are one list, built when they change.
//  - AiPlayerbot.ActionPickSkipTriggers: a chat or packet trigger that no event has set is not checked, and a fired
//    trigger's own action list is walked instead of a copy of it.
//  - AiPlayerbot.ActionPickCompare (test only): 1 = the old way also fills a copy of the queue, and the two are compared;
//    2 = every decision is queued again in all four ways (WAYS) on copies of the queue, each timed.
namespace ai::actionpick
{
    constexpr uint64_t DIFFER_LINES = 5; // "actionPick differ" lines per window and kind
    constexpr int STATES = 4;            // BotState: combat, non-combat, dead, reaction
    enum Kind { KIND_QUEUE, KIND_TRIGGER, KIND_MARK, KINDS }; // what a "differ" line is about
    constexpr int WAYS = 4;              // old, ActionPickCache, ActionPickSkipTriggers, both (bit 0 = cache, bit 1 = skip)
    constexpr uint64_t MAX_TIMED_NS = 1000000; // a way that took longer was interrupted: the decision does not count

    // All three set by the host adapter at start and on .reload config.
    inline std::atomic<uint32_t>& Cache()
    {
        static std::atomic<uint32_t> value{0}; // T4: atomics only
        return value;
    }

    inline std::atomic<uint32_t>& SkipTriggers()
    {
        static std::atomic<uint32_t> value{0}; // T4: atomics only
        return value;
    }

    inline std::atomic<uint32_t>& Compare()
    {
        static std::atomic<uint32_t> value{0}; // T4: atomics only
        return value;
    }

    // The way timed at `place` (0..WAYS-1) in decision number `n`: over four decisions each way comes once at each place
    // and once right after each other way, since a way finds the memory warm that the one before it used.
    inline int WayAt(uint64_t n, int place)
    {
        constexpr int ORDER[WAYS][WAYS] = {{0, 1, 3, 2}, {1, 2, 0, 3}, {2, 3, 1, 0}, {3, 0, 2, 1}};
        return ORDER[n % WAYS][place];
    }

    // The relevance an action is queued with.
    struct PushAt
    {
        float relevance;
        bool push; // false: not queued at all
    };

    inline PushAt RelevanceFor(float own, float forced, char const* pushType)
    {
        if (forced > 0.0f)
            return {forced, true};
        if (std::strcmp(pushType, "default") == 0)
            return {own - 200.0f, true};
        if (std::strcmp(pushType, "prereq") == 0 || std::strcmp(pushType, "alt") == 0 || std::strcmp(pushType, "again") == 0)
            return {forced, true};
        return {own, own > 0.0f};
    }

    // An action that is already queued is asked for again: what changes on the queued one.
    struct Again
    {
        bool raise; // takes the new relevance and the new event
        bool rearm; // its prerequisites count again
    };

    inline Again AskedAgain(float queued, float asked, bool askedSkipsPrerequisites)
    {
        return {queued < asked, !askedSkipsPrerequisites};
    }

    // One engine's counts since its last flush: plain numbers, touched only by the thread that runs the bot.
    struct Counts
    {
        uint32_t pushes = 0;     // new actions in the queue
        uint32_t duplicates = 0; // asked for while already queued
        uint32_t skipped = 0;    // chat and packet triggers not checked
    };

    // Counters since the last BOTPERF actionPick line. Bot turns write them from any thread.
    struct Stats
    {
        std::atomic<uint64_t> passes{0}; // passes over an engine's triggers
        std::atomic<uint64_t> pushes{0};
        std::atomic<uint64_t> duplicates{0};
        std::atomic<uint64_t> skipped{0};
        std::atomic<uint64_t> queueTurns{0}; // turns whose queue length was noted, before the bot picks
        std::atomic<uint64_t> queueSum{0};
        std::atomic<uint64_t> queueMax{0};
        // ActionPickCompare
        std::atomic<uint64_t> compared[STATES] = {}; // passes compared, by engine
        std::atomic<uint64_t> comparedDungeon{0};    // of those: in a dungeon or raid
        std::atomic<uint64_t> comparedTown{0};       // of those: resting in a city or an inn
        std::atomic<uint64_t> steps{0};              // all steps compared: passes, defaults and the walk's own pushes
        std::atomic<uint64_t> differ{0};             // steps after which the two queues were not the same
        std::atomic<uint64_t> skippedFired{0};       // skipped triggers that would have fired
        std::atomic<uint64_t> marks{0};              // actions left with the wrong reaction mark
        std::atomic<uint64_t> lines[KINDS] = {};     // "differ" lines asked for in this window
        // ActionPickCompare 2
        std::atomic<uint64_t> started{0};    // numbers the decisions, for WayAt; never reset
        std::atomic<uint64_t> timed{0};      // decisions timed in all four ways
        std::atomic<uint64_t> interrupted{0}; // left out, see MAX_TIMED_NS
        std::atomic<uint64_t> wayNs[WAYS] = {};
    };

    inline Stats& TheStats()
    {
        static Stats stats; // T4: atomics only
        return stats;
    }

    // At the end of a pass: the pushes since the last one, so those of the walk before it too.
    inline void Flush(Counts& counts)
    {
        Stats& s = TheStats();
        s.passes.fetch_add(1, std::memory_order_relaxed);
        s.pushes.fetch_add(counts.pushes, std::memory_order_relaxed);
        s.duplicates.fetch_add(counts.duplicates, std::memory_order_relaxed);
        s.skipped.fetch_add(counts.skipped, std::memory_order_relaxed);
        counts = Counts();
    }

    inline void NoteQueue(uint64_t length)
    {
        Stats& s = TheStats();
        s.queueTurns.fetch_add(1, std::memory_order_relaxed);
        s.queueSum.fetch_add(length, std::memory_order_relaxed);
        uint64_t seen = s.queueMax.load(std::memory_order_relaxed);
        while (length > seen && !s.queueMax.compare_exchange_weak(seen, length, std::memory_order_relaxed))
        {
        }
    }

    // True for the window's first few differences of each kind: worth a log line.
    inline bool LineDue(Kind kind)
    {
        return TheStats().lines[kind].fetch_add(1, std::memory_order_relaxed) < DIFFER_LINES;
    }

    inline void NoteTimed(uint64_t const (&ns)[WAYS])
    {
        Stats& s = TheStats();
        for (uint64_t const way : ns)
            if (way > MAX_TIMED_NS)
            {
                s.interrupted.fetch_add(1, std::memory_order_relaxed);
                return;
            }
        for (int way = 0; way < WAYS; ++way)
            s.wayNs[way].fetch_add(ns[way], std::memory_order_relaxed);
        s.timed.fetch_add(1, std::memory_order_relaxed);
    }

    // "BOTPERF actionPickTime: ..." for the window, average time of one decision in each way; resets it. Empty when
    // ActionPickCompare is not 2 and nothing was timed.
    inline std::string TakeTimeLine()
    {
        Stats& s = TheStats();
        uint64_t const timed = s.timed.exchange(0, std::memory_order_relaxed);
        uint64_t const interrupted = s.interrupted.exchange(0, std::memory_order_relaxed);
        double ns[WAYS];
        for (int way = 0; way < WAYS; ++way)
        {
            uint64_t const sum = s.wayNs[way].exchange(0, std::memory_order_relaxed);
            ns[way] = timed ? static_cast<double>(sum) / static_cast<double>(timed) : 0.0;
        }
        if (!timed && !interrupted && Compare().load(std::memory_order_relaxed) != 2)
            return std::string();
        char line[256];
        std::snprintf(line, sizeof(line), "BOTPERF actionPickTime: decisions=%llu interrupted=%llu oldNs=%.1f cacheNs=%.1f "
            "skipNs=%.1f bothNs=%.1f", static_cast<unsigned long long>(timed), static_cast<unsigned long long>(interrupted),
            ns[0], ns[1], ns[2], ns[3]);
        return line;
    }

    // "BOTPERF actionPick: ..." for the window; resets it. Printed in every window, also with the settings at 0
    // (then skipped and every cmp field are 0).
    inline std::string TakeLine()
    {
        Stats& s = TheStats();
        auto const take = [](std::atomic<uint64_t>& value)
        {
            return static_cast<unsigned long long>(value.exchange(0, std::memory_order_relaxed));
        };
        unsigned long long const passes = take(s.passes), pushes = take(s.pushes), duplicates = take(s.duplicates),
            skipped = take(s.skipped), turns = take(s.queueTurns), sum = take(s.queueSum), longest = take(s.queueMax);
        unsigned long long const combat = take(s.compared[0]), nonCombat = take(s.compared[1]), dead = take(s.compared[2]),
            reaction = take(s.compared[3]), dungeon = take(s.comparedDungeon),
            town = take(s.comparedTown), steps = take(s.steps), differ = take(s.differ),
            fired = take(s.skippedFired), marks = take(s.marks);
        for (std::atomic<uint64_t>& asked : s.lines)
            take(asked);
        char line[640];
        std::snprintf(line, sizeof(line), "BOTPERF actionPick: cache=%u skipTriggers=%u compare=%u passes=%llu pushes=%llu "
            "duplicates=%llu skipped=%llu queueTurns=%llu queueAvg=%.1f queueMax=%llu cmpCombat=%llu cmpNonCombat=%llu "
            "cmpDead=%llu cmpReaction=%llu cmpDungeon=%llu cmpTown=%llu cmpSteps=%llu cmpDiffer=%llu cmpSkippedFired=%llu cmpMarks=%llu",
            Cache().load(std::memory_order_relaxed), SkipTriggers().load(std::memory_order_relaxed),
            Compare().load(std::memory_order_relaxed), passes, pushes, duplicates, skipped, turns,
            turns ? static_cast<double>(sum) / static_cast<double>(turns) : 0.0, longest, combat, nonCombat, dead, reaction,
            dungeon, town, steps, differ, fired, marks);
        return line;
    }
}
