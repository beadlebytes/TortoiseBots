#pragma once

// The kept trainer lists ("trainable spells", "available trainers"): what stands for the
// bot's spells and skills in their signature, and the check that a kept list is still the right one.
// Pure header (std only), tested in tools/test_trainer_list_policy.cpp.

#include <atomic>
#include <cstdint>
#include <string>

namespace ai
{
namespace TrainerLists
{
    // The share of one spell, or of one skill with its value, in a sum. Mixed, so that one lost and another gained
    // between two looks does not add up to the same number, and the order does not matter.
    constexpr std::uint64_t Share(std::uint32_t what)
    {
        std::uint64_t x = what + 0x9E3779B97F4A7C15ull;
        x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
        x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
        return x ^ (x >> 31);
    }

    enum Which
    {
        kSpells = 0, // "trainable spells"
        kTrainers,   // "available trainers", made from that list
        kLists
    };

    // For the first hour of a server run, one kept list in this many is made anew and compared.
    constexpr std::uint32_t kCompareEvery = 50;
    constexpr std::uint32_t kCompareForSec = 3600;

    struct Counts
    {
        std::atomic<std::uint32_t> kept{0};
        std::atomic<std::uint32_t> made{0};
        std::atomic<std::uint32_t> compared{0};
        std::atomic<std::uint32_t> different{0};
        std::atomic<std::uint32_t> turn{0}; // never reset: which kept list is compared next
    };

    struct Stats
    {
        Counts lists[kLists];
    };

    inline Stats& Counters()
    {
        static Stats stats; // T4: locked (atomic)
        return stats;
    }

    // Counts a kept list; true when this one is to be compared.
    inline bool KeptAndCompare(Stats& stats, Which which, std::uint32_t uptimeSec)
    {
        Counts& counts = stats.lists[which];
        counts.kept.fetch_add(1, std::memory_order_relaxed);
        if (uptimeSec >= kCompareForSec)
            return false;
        return counts.turn.fetch_add(1, std::memory_order_relaxed) % kCompareEvery == kCompareEvery - 1;
    }

    inline void Made(Stats& stats, Which which)
    {
        stats.lists[which].made.fetch_add(1, std::memory_order_relaxed);
    }

    inline void Compared(Stats& stats, Which which, bool same)
    {
        stats.lists[which].compared.fetch_add(1, std::memory_order_relaxed);
        if (!same)
            stats.lists[which].different.fetch_add(1, std::memory_order_relaxed);
    }

    // The line, and every count back to 0.
    inline std::string TakeLine(Stats& stats, std::uint32_t sec)
    {
        auto const take = [](std::atomic<std::uint32_t>& count) { return std::to_string(count.exchange(0, std::memory_order_relaxed)); };
        std::string line = "trainer lists (" + std::to_string(sec) + " s):";
        for (Which const which : {kSpells, kTrainers})
        {
            Counts& counts = stats.lists[which];
            line += which == kSpells ? " spells kept " : "; trainers kept ";
            line += take(counts.kept);
            line += ", made anew ";
            line += take(counts.made);
            line += ", compared ";
            line += take(counts.compared);
            line += ", different ";
            line += take(counts.different);
        }
        return line;
    }
}
}
