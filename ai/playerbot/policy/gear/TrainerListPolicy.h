#pragma once

// The kept trainer lists ("trainable spells", "available trainers"): what stands for the
// bot's spells in their signature, and the check that a kept list is still the right one.
// Pure header (std only), tested in tools/test_trainer_list_policy.cpp.

#include <atomic>
#include <cstdint>
#include <string>

namespace ai
{
namespace TrainerLists
{
    // One spell's share of the sum. Mixed, so that one spell lost and another learned
    // between two looks does not add up to the same number, and the order does not matter.
    constexpr std::uint64_t SpellShare(std::uint32_t spellId)
    {
        std::uint64_t x = spellId + 0x9E3779B97F4A7C15ull;
        x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
        x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
        return x ^ (x >> 31);
    }

    // For the first hour of a server run, one kept list in this many is made anew and compared.
    constexpr std::uint32_t kCompareEvery = 50;
    constexpr std::uint32_t kCompareForSec = 3600;

    struct Stats
    {
        std::atomic<std::uint32_t> kept{0};
        std::atomic<std::uint32_t> made{0};
        std::atomic<std::uint32_t> compared{0};
        std::atomic<std::uint32_t> different{0};
        std::atomic<std::uint32_t> turn{0}; // never reset: which kept list is compared next
    };

    inline Stats& Counters()
    {
        static Stats stats; // T4: locked (atomic)
        return stats;
    }

    // Counts a kept list; true when this one is to be compared.
    inline bool KeptAndCompare(Stats& stats, std::uint32_t uptimeSec)
    {
        stats.kept.fetch_add(1, std::memory_order_relaxed);
        if (uptimeSec >= kCompareForSec)
            return false;
        return stats.turn.fetch_add(1, std::memory_order_relaxed) % kCompareEvery == kCompareEvery - 1;
    }

    inline void Made(Stats& stats)
    {
        stats.made.fetch_add(1, std::memory_order_relaxed);
    }

    inline void Compared(Stats& stats, bool same)
    {
        stats.compared.fetch_add(1, std::memory_order_relaxed);
        if (!same)
            stats.different.fetch_add(1, std::memory_order_relaxed);
    }

    // The line, and every count back to 0.
    inline std::string TakeLine(Stats& stats, std::uint32_t sec)
    {
        auto const take = [](std::atomic<std::uint32_t>& count) { return std::to_string(count.exchange(0, std::memory_order_relaxed)); };
        std::string line = "trainer lists (" + std::to_string(sec) + " s): kept ";
        line += take(stats.kept);
        line += ", made anew ";
        line += take(stats.made);
        line += ", compared ";
        line += take(stats.compared);
        line += ", different ";
        line += take(stats.different);
        return line;
    }
}
}
