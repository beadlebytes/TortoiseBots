#pragma once

// A quiet world for the walk test (AiPlayerbot.TravelWalkTestQuiet, read at each ".bot walktest start"): the living crowd
// parks while a run goes on, parked bots walk too when no free one is left, and everything is given back afterwards.
//
// Pure: no core includes. Test: tools/test_walktest_quiet_policy.cpp.

#include <cstdint>
#include <string>

namespace TortoiseBots
{
namespace WalkTestQuiet
{

constexpr uint32_t kDefaultWakesPerTick = 4;
constexpr uint32_t kMaxWakesPerTick = 20;             // each one puts a bot into the world twice: at its paper spot and at A
constexpr uint32_t kMinuteMs = 60 * 1000;             // the count line, this often
constexpr uint32_t kNobodyWalksMs = 10 * 60 * 1000;   // a run that has nobody to walk for this long ends, and the crowd wakes

struct Settings
{
    bool on = false;
    uint32_t wakesPerTick = kDefaultWakesPerTick;
};

inline Settings Clean(int on, int wakesPerTick)
{
    Settings s;
    s.on = on != 0;
    s.wakesPerTick = wakesPerTick < 1 ? 1u : wakesPerTick > static_cast<int>(kMaxWakesPerTick) ? kMaxWakesPerTick :
        static_cast<uint32_t>(wakesPerTick);
    return s;
}

// Which parked bot to lend, 0 the best: the order the walk test takes free bots in. One whose side does not fit the walk
// (its start or goal lies in that side's enemy capital) comes after every one that fits, one parked on another map second.
constexpr uint32_t kBestRank = 0;
constexpr uint32_t kNoRank = 4;
inline uint32_t LendRank(bool sameMap, bool wrongSide) { return (wrongSide ? 2u : 0u) + (sameMap ? 0u : 1u); }
// The best it can get by its map alone, asked before the bot itself is looked up.
inline uint32_t BestRankOnMap(bool sameMap) { return LendRank(sameMap, false); }

// The wakes of one world update.
class WakeBudget
{
public:
    void NewTick() { m_used = 0; m_wanted = false; }
    // True: one more may be woken now. False: a walk waits for the next update.
    bool Take(Settings const& s)
    {
        if (m_used >= s.wakesPerTick)
        {
            m_wanted = true;
            return false;
        }
        ++m_used;
        return true;
    }
    bool Wanted() const { return m_wanted; }

private:
    uint32_t m_used = 0;
    bool m_wanted = false;
};

// Nobody has walked for kNobodyWalksMs. lastWalkMs: when somebody last did, at first the run's start.
inline bool NobodyWalks(uint32_t walking, uint32_t lastWalkMs, uint32_t nowMs)
{
    return !walking && nowMs - lastWalkMs >= kNobodyWalksMs;
}

struct Counts
{
    uint32_t lent = 0;   // walks started with a bot that was parked
    uint32_t wakes = 0;  // parked bots woken for a walk
    uint32_t missed = 0; // tries that left no bot to walk: nowhere unseen to land, or not in the world after it
};

// crowdAwake: bots in the world that do not walk for the test. owed: walkers still to be given back, out of the world now.
inline std::string Line(char const* at, Counts const& c, uint32_t crowdAwake, uint32_t owed)
{
    return "quiet=1 parkedLent=" + std::to_string(c.lent) + " crowdAwake=" + std::to_string(crowdAwake) + " wakes=" +
        std::to_string(c.wakes) + " missed=" + std::to_string(c.missed) + " owed=" + std::to_string(owed) + " at=" + at;
}

} // namespace WalkTestQuiet
} // namespace TortoiseBots
