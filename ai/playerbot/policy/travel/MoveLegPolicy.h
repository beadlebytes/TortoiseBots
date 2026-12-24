#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>

// AiPlayerbot.MoveLegBudgetMs: a time limit for the short move of a bot turn. That move asks the navmesh leg by leg
// (WorldPosition::getPathFromPath, up to 40 legs) and could keep one turn busy for tens of ms. With the limit on, the
// walk always finishes its first leg; after that it stops once its time is used up and the bot walks the part found,
// then plans on from there. Only the move itself opens a Scope: a walk that answers "can this be reached" never stops
// early, because a part found would read as "no".
namespace ai::moveleg
{
    // Set by the host adapter at start and on .reload config. 0 = no limit.
    inline std::atomic<uint32_t>& BudgetMs()
    {
        static std::atomic<uint32_t> value{0}; // T4: atomics only
        return value;
    }

    // Pure: may the walk stop now? legsDone = legs finished so far; the first is never cut.
    inline bool StopAfterLeg(uint64_t budgetUs, uint64_t spentUs, uint32_t legsDone)
    {
        return budgetUs && legsDone && spentUs >= budgetUs;
    }

    // Counters since the last BOTPERF moveLegs line, over the short moves only. Bot turns write them from any thread.
    struct Stats
    {
        std::atomic<uint64_t> walks{0};
        std::atomic<uint64_t> legMaxUs{0};     // longest single leg: what the limit can not cut
        std::atomic<uint64_t> legsMax{0};      // most legs in one walk
        std::atomic<uint64_t> walkMaxUs{0};    // longest walk
        std::atomic<uint64_t> stoppedEarly{0}; // walks the limit ended
    };

    inline Stats& TheStats()
    {
        static Stats stats; // T4: atomics only
        return stats;
    }

    inline void RaiseMax(std::atomic<uint64_t>& maximum, uint64_t value)
    {
        uint64_t seen = maximum.load(std::memory_order_relaxed);
        while (value > seen && !maximum.compare_exchange_weak(seen, value, std::memory_order_relaxed))
            ;
    }

    inline uint64_t NowUs()
    {
        return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
    }

    // Open around the short move's walk, on the thread that walks it.
    class Scope
    {
    public:
        Scope() : startUs(NowUs()), legStartUs(startUs),
            budgetUs(static_cast<uint64_t>(BudgetMs().load(std::memory_order_relaxed)) * 1000), outer(Current())
        {
            Current() = this;
        }

        ~Scope()
        {
            Current() = outer;
            Stats& stats = TheStats();
            stats.walks.fetch_add(1, std::memory_order_relaxed);
            RaiseMax(stats.legsMax, legs);
            RaiseMax(stats.walkMaxUs, NowUs() - startUs);
            if (stopped)
                stats.stoppedEarly.fetch_add(1, std::memory_order_relaxed);
        }

        Scope(Scope const&) = delete;
        Scope& operator=(Scope const&) = delete;

        // The walk calls this after each finished leg; true = stop here. arrived: that leg got there, so nothing is cut.
        // False (and no clock read) with no Scope open.
        static bool LegDone(bool arrived)
        {
            Scope* const scope = Current();
            return scope && scope->OnLeg(NowUs(), arrived);
        }

        bool OnLeg(uint64_t nowUs, bool arrived)
        {
            ++legs;
            RaiseMax(TheStats().legMaxUs, nowUs - std::min(nowUs, legStartUs));
            legStartUs = nowUs;
            stopped = !arrived && StopAfterLeg(budgetUs, nowUs - std::min(nowUs, startUs), legs);
            return stopped;
        }

    private:
        static Scope*& Current()
        {
            thread_local Scope* current = nullptr; // T4: thread-local
            return current;
        }

        uint64_t startUs;
        uint64_t legStartUs;
        uint64_t budgetUs;
        Scope* outer;
        uint32_t legs = 0;
        bool stopped = false;
    };

    // "BOTPERF moveLegs: ..." for the window; resets it. Printed in every window, all 0 when no short move walked.
    inline std::string TakeLine()
    {
        Stats& s = TheStats();
        auto take = [](std::atomic<uint64_t>& value)
        {
            return static_cast<unsigned long long>(value.exchange(0, std::memory_order_relaxed));
        };
        unsigned long long const walks = take(s.walks), legMaxUs = take(s.legMaxUs), legsMax = take(s.legsMax),
            walkMaxUs = take(s.walkMaxUs), stopped = take(s.stoppedEarly);
        char line[256];
        std::snprintf(line, sizeof(line),
            "BOTPERF moveLegs: budgetMs=%u walks=%llu legMaxMs=%.1f legsMax=%llu walkMaxMs=%.1f stoppedEarly=%llu",
            BudgetMs().load(std::memory_order_relaxed), walks, legMaxUs / 1000.0, legsMax, walkMaxUs / 1000.0, stopped);
        return line;
    }
}
