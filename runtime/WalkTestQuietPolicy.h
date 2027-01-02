#pragma once

// A quiet world for the walk test (AiPlayerbot.TravelWalkTestQuiet, read at each ".bot walktest start"): the living crowd
// parks while a run goes on, parked bots walk too when no free one that fits is left, and everything is given back
// afterwards.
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
constexpr uint32_t kBackPerTick = 4;                  // lent bots that go back on paper in one world update when a run ends
constexpr uint32_t kLendLooks = 500;                  // parked bots on the right map looked up for one walk before one on another map will do
constexpr uint32_t kMinuteMs = 60 * 1000;             // the count line, this often
constexpr uint32_t kAfterMs = 10 * 60 * 1000;         // ... and so long after the end, to see the crowd come back
constexpr uint32_t kOwedHoldMs = 10 * 60 * 1000;      // a teleport unanswered this long is no longer waited for; a walker out of the world this long no longer held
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
    void Untake() { --m_used; } // there was nobody to wake
    bool Wanted() const { return m_wanted; }

private:
    uint32_t m_used = 0;
    bool m_wanted = false;
};

// Where a walker is looked for, in this order. A walk that starts or ends in one side's capital avoids the other side: a bot
// of that side walks around the city, so a good path looks bad. It gets one only when no bot that fits is left, parked ones too.
enum class Source { FreeFits, ParkedFits, FreeAny, ParkedAny };
// The side a walk avoids. Nobody: either side will do, so only the last two sources are asked.
enum class Avoid { Alliance, Horde, Nobody };

// The sources that had nobody left. Forgotten at each look of the run, once a second.
class Empties
{
public:
    bool Is(Source s, Avoid avoid) const { return m_empty[static_cast<int>(s)][Row(s, avoid)]; }
    void Set(Source s, Avoid avoid) { m_empty[static_cast<int>(s)][Row(s, avoid)] = true; }

private:
    static int Row(Source s, Avoid avoid) { return s == Source::FreeFits || s == Source::ParkedFits ? static_cast<int>(avoid) : 0; }
    bool m_empty[4][3] = {};
};

// look(source) gives a walker, or nothing. It gives up, rather than take one that fits less, when only the wakes of this update
// are used up: the walk is asked for again in the next update.
template <class Look>
auto FindWalker(Empties& empties, Avoid avoid, WakeBudget const& wakes, Look&& look) -> decltype(look(Source::FreeAny))
{
    for (Source const source : { Source::FreeFits, Source::ParkedFits, Source::FreeAny, Source::ParkedAny })
    {
        bool const fits = source == Source::FreeFits || source == Source::ParkedFits;
        if ((fits && avoid == Avoid::Nobody) || empties.Is(source, avoid))
            continue;
        if (auto const walker = look(source))
            return walker;
        if (wakes.Wanted())
            break;
        empties.Set(source, avoid);
    }
    return {};
}

// Nobody has walked for kNobodyWalksMs. lastWalkMs: when somebody last did, at first the run's start.
inline bool NobodyWalks(uint32_t walking, uint32_t lastWalkMs, uint32_t nowMs)
{
    return !walking && nowMs - lastWalkMs >= kNobodyWalksMs;
}

struct Counts
{
    uint32_t lent = 0;   // walks started with a bot that was parked
    uint32_t wakes = 0;  // parked bots woken for a walk
    // Parked bots picked that could not walk: nowhere unseen to land, not in the world after it, or its lease refused. No
    // parked bot to pick at all is no miss: it shows as walking below asked with walks waiting.
    uint32_t missed = 0;
};

// What the line says of this moment. asked: the bots at once of the start. crowdAwake: bots in the world that do not walk
// for the test and are not owed. waiting: walks not started yet, the later legs of a chain included. owed: walkers still to
// be given back: waiting their turn, on their way to another place, or out of the world now.
struct Moment
{
    uint32_t asked = 0;
    uint32_t walking = 0;
    uint32_t waiting = 0;
    uint32_t crowdAwake = 0;
    uint32_t owed = 0;
};

// at: start, minute, end; then after (each minute for kAfterMs, and on for as long as somebody is owed) and back (nobody is owed any more).
inline std::string Line(char const* at, Counts const& c, Moment const& m)
{
    return "quiet=1 asked=" + std::to_string(m.asked) + " walking=" + std::to_string(m.walking) + " waiting=" +
        std::to_string(m.waiting) + " parkedLent=" + std::to_string(c.lent) + " crowdAwake=" + std::to_string(m.crowdAwake) + " wakes=" + std::to_string(c.wakes) + " missed=" +
        std::to_string(c.missed) + " owed=" + std::to_string(m.owed) + " at=" + at;
}

// After a run: lines go on for kAfterMs, and longer while a walker is owed.
inline bool LinesGoOn(uint32_t endMs, uint32_t nowMs, uint32_t owed) { return owed || nowMs - endMs < kAfterMs; }

} // namespace WalkTestQuiet
} // namespace TortoiseBots
