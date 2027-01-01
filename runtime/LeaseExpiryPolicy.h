#pragma once
// AiPlayerbot.LeaseScanWhenDue (default 0, live on .reload config): every world update looked at all leases (one per bot
// that grinds, is parked or queued, about 4,000) for the few with an end. 1: only when the earliest end has passed.
// The earliest end is kept at both values, so the switch can change at any moment.
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>

namespace TortoiseBots {
namespace LeaseExpiry {

inline std::atomic<uint32_t>& ScanWhenDue()
{
    static std::atomic<uint32_t> on{0};
    return on;
}

// How long ago a lease ended, 0: not yet. It ends when more than its time has passed. The clock may wrap (49 days).
inline uint32_t OverMs(uint32_t nowMs, uint32_t acquiredMs, uint32_t maxDurationMs)
{
    uint32_t const heldMs = nowMs - acquiredMs;
    return maxDurationMs && heldMs > maxDurationMs ? heldMs - maxDurationMs : 0;
}

// The earliest end of all leases, or earlier: a lease that is renewed or released leaves its old end behind, which costs one
// look too many and never one too few. Used under the lease lock.
class Earliest
{
public:
    // A lease was taken or renewed now. Without an end (0): nothing.
    void Taken(uint32_t maxDurationMs)
    {
        if (maxDurationMs)
            m_endMs = std::min(m_endMs, m_nowMs + maxDurationMs);
    }
    void Pass(uint32_t diffMs) { m_nowMs += diffMs; }
    // Has the earliest end passed?
    bool Due() const { return m_nowMs > m_endMs; }
    // A look at all leases begins; Left is called for each one that stays.
    void Begin() { m_endMs = kNever; }
    void Left(uint32_t nowMs, uint32_t acquiredMs, uint32_t maxDurationMs)
    {
        if (maxDurationMs)
            m_endMs = std::min(m_endMs, m_nowMs + (maxDurationMs - (nowMs - acquiredMs)));
    }
    void Clear() { *this = Earliest(); }

private:
    static constexpr uint64_t kNever = UINT64_MAX;
    uint64_t m_nowMs = 0; // its own clock: 64 bits never wrap
    uint64_t m_endMs = kNever;
};

// Since the last "BOTPERF leases" line. T4: world-thread only.
struct Counts
{
    uint32_t updates = 0;
    uint32_t scans = 0; // looks at all leases
    uint32_t ends = 0;  // leases that ended by their time
    uint32_t late = 0;  // of those, ended later than the first update after their time: should be 0
};

// overdue: leases held now although their time is over. It also shows an end that no scan ever found, which late can not.
inline std::string Line(Counts const& counts, size_t leases, uint32_t overdue)
{
    char line[192];
    std::snprintf(line, sizeof(line), "BOTPERF leases scanWhenDue=%u leases=%u updates=%u scans=%u ends=%u late=%u "
        "overdue=%u",
        ScanWhenDue().load(std::memory_order_relaxed), static_cast<uint32_t>(leases), counts.updates, counts.scans,
        counts.ends, counts.late, overdue);
    return line;
}

} // namespace LeaseExpiry
} // namespace TortoiseBots
