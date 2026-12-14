#pragma once

// Wait statistics for pool turns in one BOTPERF window (BotManager::UpdateBots).
//
// An average hides the tail: 900 bots served on time and 100 served 20 s late
// average out to a number nobody experiences. This keeps a count, a sum, a
// maximum and a small fixed histogram of how late each served turn ran, so a
// window can report a percentile (p95) next to the average, split by who the
// turn was for (near a real player, far from one, in combat).
//
// The histogram has fixed bucket bounds (ms), so adding a sample is a short
// scan with no allocation, and a percentile is reported as the upper bound of
// the bucket it falls in (never below the true value, at most one bucket
// above it). Samples past the last bound report the window maximum.
//
// Pure decision logic, no AI or core types: tested on its own in
// tools/test_turn_wait_stats.cpp. World-thread only, like BotManager.

#include <array>
#include <cstddef>
#include <cstdint>

namespace TortoiseBots
{

class TurnWaitStats
{
public:
    void Add(uint32_t lateMs)
    {
        ++m_count;
        m_sumMs += lateMs;
        if (lateMs > m_maxMs)
            m_maxMs = lateMs;
        ++m_buckets[BucketOf(lateMs)];
    }

    void Reset() { *this = TurnWaitStats(); }

    uint32_t Count() const { return m_count; }
    uint32_t MaxMs() const { return m_maxMs; }
    uint32_t AvgMs() const { return m_count ? static_cast<uint32_t>(m_sumMs / m_count) : 0u; }

    // The wait that `percent` of the samples did not exceed (1..100), as the
    // upper bound of its bucket, capped at the window maximum. 0 when empty.
    uint32_t PercentileMs(uint32_t percent) const
    {
        if (!m_count)
            return 0;
        if (percent > 100)
            percent = 100;
        // Rank of the sample asked for, rounded up: p95 of 20 samples is the 19th.
        uint64_t rank = (static_cast<uint64_t>(m_count) * percent + 99) / 100;
        if (rank < 1)
            rank = 1;
        uint64_t seen = 0;
        for (std::size_t i = 0; i < m_buckets.size(); ++i)
        {
            seen += m_buckets[i];
            if (seen >= rank)
            {
                if (i >= kBounds.size())
                    return m_maxMs;
                return kBounds[i] < m_maxMs ? kBounds[i] : m_maxMs;
            }
        }
        return m_maxMs;
    }

private:
    // Upper bounds (inclusive, ms) of all buckets but the last, which is open.
    // Fine where turns should land (under a second), coarse in the tail.
    static constexpr std::array<uint32_t, 20> kBounds = {
        0, 50, 100, 200, 300, 400, 600, 800, 1000, 1500,
        2000, 3000, 4000, 6000, 8000, 12000, 16000, 24000, 32000, 60000 };

    static std::size_t BucketOf(uint32_t lateMs)
    {
        for (std::size_t i = 0; i < kBounds.size(); ++i)
            if (lateMs <= kBounds[i])
                return i;
        return kBounds.size();
    }

    uint32_t m_count = 0;
    uint64_t m_sumMs = 0;
    uint32_t m_maxMs = 0;
    std::array<uint32_t, 21> m_buckets{};
};

} // namespace TortoiseBots
