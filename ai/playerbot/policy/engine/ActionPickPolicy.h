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
//  - AiPlayerbot.ActionPickCompare (test only): the old way also fills a copy of the queue, and the two are compared.
namespace ai::actionpick
{
    constexpr uint64_t DIFFER_LINES = 5; // "actionPick differ" lines per window
    constexpr int STATES = 4;            // BotState: combat, non-combat, dead, reaction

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
        std::atomic<uint64_t> steps{0};              // all steps compared: passes, defaults and the walk's own pushes
        std::atomic<uint64_t> differ{0};             // steps after which the two queues were not the same
        std::atomic<uint64_t> skippedFired{0};       // skipped triggers that would have fired
        std::atomic<uint64_t> marks{0};              // actions left with the wrong reaction mark
        std::atomic<uint64_t> lines{0};              // "differ" lines asked for in this window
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

    // True for the window's first few differences: worth a log line.
    inline bool LineDue()
    {
        return TheStats().lines.fetch_add(1, std::memory_order_relaxed) < DIFFER_LINES;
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
            reaction = take(s.compared[3]), dungeon = take(s.comparedDungeon), steps = take(s.steps), differ = take(s.differ),
            fired = take(s.skippedFired), marks = take(s.marks);
        take(s.lines);
        char line[640];
        std::snprintf(line, sizeof(line), "BOTPERF actionPick: cache=%u skipTriggers=%u compare=%u passes=%llu pushes=%llu "
            "duplicates=%llu skipped=%llu queueTurns=%llu queueAvg=%.1f queueMax=%llu cmpCombat=%llu cmpNonCombat=%llu "
            "cmpDead=%llu cmpReaction=%llu cmpDungeon=%llu cmpSteps=%llu cmpDiffer=%llu cmpSkippedFired=%llu cmpMarks=%llu",
            Cache().load(std::memory_order_relaxed), SkipTriggers().load(std::memory_order_relaxed),
            Compare().load(std::memory_order_relaxed), passes, pushes, duplicates, skipped, turns,
            turns ? static_cast<double>(sum) / static_cast<double>(turns) : 0.0, longest, combat, nonCombat, dead, reaction,
            dungeon, steps, differ, fired, marks);
        return line;
    }
}
