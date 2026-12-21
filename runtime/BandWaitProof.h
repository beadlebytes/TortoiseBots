#pragma once

// C3 (bot turn caps): the starvation proof, a log and no new logic. Far bots must still get a turn within a few
// caps; the overdue climb is the guard, and this shows whether it holds.
//
// For each band (near a real player / held by a dungeon run / far), one BOTPERF window keeps:
// - the served turn that was latest relative to its cap: lateMs (turn time minus due time) over
//   TurnMaxWaitMs(situation), in tenths;
// - the bots still due when a pass ended (avg and max per pass), and the latest of them over its cap, because a bot
//   that is never served would never show in the served numbers.
//
// The band takes the first that fits: near, then run, then far.
//
// Pure logic, with no AI or core types. Tested on its own in tools/test_band_wait_proof.cpp. Used on the world
// thread only (BotManager's served-turn notes and its pass end), like TurnWaitStats.

#include <cstdint>
#include <cstdio>
#include <string>

namespace TortoiseBots
{
namespace BandWait
{

enum Band : int
{
    Near = 0,
    Run = 1,
    Far = 2,
    Count = 3
};

inline Band BandOf(bool nearPlayer, bool runHeld)
{
    return nearPlayer ? Near : runHeld ? Run : Far;
}

inline char const* BandName(int band)
{
    return band == Near ? "near" : band == Run ? "run" : "far";
}

// lateMs over capMs in tenths (31 = 3.1x). A zero cap counts as 1 ms.
inline uint32_t TenthsOfCap(uint32_t lateMs, uint32_t capMs)
{
    uint64_t const cap = capMs ? capMs : 1u;
    uint64_t const tenths = (static_cast<uint64_t>(lateMs) * 10u) / cap;
    return tenths > 0xFFFFFFFFull ? 0xFFFFFFFFu : static_cast<uint32_t>(tenths);
}

// The worst wait seen: its multiple of the cap (tenths), and its ms and cap so the log shows which cap it was.
struct Worst
{
    uint32_t tenths = 0;
    uint32_t lateMs = 0;
    uint32_t capMs = 0;
    bool any = false;

    void Add(uint32_t late, uint32_t cap)
    {
        uint32_t const t = TenthsOfCap(late, cap);
        if (!any || t > tenths || (t == tenths && late > lateMs))
        {
            tenths = t;
            lateMs = late;
            capMs = cap;
            any = true;
        }
    }
};

class Proof
{
public:
    void Served(Band band, uint32_t lateMs, uint32_t capMs)
    {
        ++m_band[band].turns;
        m_band[band].served.Add(lateMs, capMs);
    }

    // A bot still due when the pass ended.
    void Left(Band band, uint32_t lateMs, uint32_t capMs)
    {
        ++m_passLeft[band];
        m_band[band].left.Add(lateMs, capMs);
    }

    // Folds this pass's counts of bots still due into the window.
    void EndPass()
    {
        for (int b = 0; b < Count; ++b)
        {
            m_band[b].leftSum += m_passLeft[b];
            if (m_passLeft[b] > m_band[b].leftMax)
                m_band[b].leftMax = m_passLeft[b];
            m_passLeft[b] = 0;
        }
        ++m_passes;
    }

    // "bandWait nearTurns= nearMaxX= nearMaxMs= nearMaxCapMs= nearLeftAvg= nearLeftMax= nearLeftMaxX= ... run.. far..".
    // A multiple prints as x.y (3.1 = 3.1 times the cap), "-" when there was no turn or no bot left.
    std::string Line() const
    {
        std::string out = "bandWait";
        char buf[256];
        for (int b = 0; b < Count; ++b)
        {
            BandStats const& s = m_band[b];
            char const* n = BandName(b);
            std::snprintf(buf, sizeof(buf), " %sTurns=%u %sMaxX=%s %sMaxMs=%u %sMaxCapMs=%u %sLeftAvg=%u %sLeftMax=%u %sLeftMaxX=%s",
                n, s.turns, n, X(s.served).c_str(), n, s.served.lateMs, n, s.served.capMs,
                n, m_passes ? static_cast<uint32_t>(s.leftSum / m_passes) : 0u, n, s.leftMax, n, X(s.left).c_str());
            out += buf;
        }
        return out;
    }

    void Reset() { *this = Proof(); }

    Worst const& ServedWorst(Band band) const { return m_band[band].served; }
    Worst const& LeftWorst(Band band) const { return m_band[band].left; }
    uint32_t Turns(Band band) const { return m_band[band].turns; }
    uint32_t LeftMax(Band band) const { return m_band[band].leftMax; }
    uint64_t LeftSum(Band band) const { return m_band[band].leftSum; }
    uint32_t Passes() const { return m_passes; }

private:
    struct BandStats
    {
        uint32_t turns = 0;
        Worst served;
        Worst left;
        uint64_t leftSum = 0;
        uint32_t leftMax = 0;
    };

    static std::string X(Worst const& w)
    {
        if (!w.any)
            return "-";
        char buf[24];
        std::snprintf(buf, sizeof(buf), "%u.%u", w.tenths / 10u, w.tenths % 10u);
        return buf;
    }

    BandStats m_band[Count];
    uint32_t m_passLeft[Count] = {0, 0, 0};
    uint32_t m_passes = 0;
};

} // namespace BandWait
} // namespace TortoiseBots
