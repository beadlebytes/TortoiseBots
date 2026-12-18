#pragma once

// The line-of-sight pull's outcome (AiPlayerbot.DungeonRunLosPull, DungeonRun::HoldForLosStand): did the casters and
// healers of a pack pulled from a corner come to melee at the corner, and how fast? Log only: one line per such pull,
// so the training ground's switch ablation (generation 0) can tell a corner that works from one that doesn't.
//
// The glue (Commander.cpp TrackLosPullOutcome) starts a tracker when a `pullback` goes out with the corner as its
// anchor, feeds it each run tick (each caster's distance to the corner, alive, in combat), and logs Line() once Done().
// Pure (no core): tools/test_los_pull_outcome.cpp.

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace TortoiseBots
{
namespace LosPullOutcome
{

constexpr float kMeleeYd = 8.0f;            // a caster this close to the corner came to melee there (the party stands on it)
constexpr std::uint32_t kCapMs = 30000;     // ... watched this long at most after the pull
constexpr std::uint32_t kNoCombatMs = 6000; // a caster still out of combat this long after the pull was not pulled

enum class End : std::uint8_t { Open, Melee, Dead, Gone, NotPulled, Cap };

struct Caster
{
    std::uint64_t guid = 0;
    std::uint32_t entry = 0;
    float startYd = -1.0f; // its distance to the corner at the first tick (-1: not seen yet)
    float bestYd = -1.0f;  // ... the closest it came
    bool inCombat = false; // seen in combat at least once
    End end = End::Open;
    std::uint32_t endMs = 0; // ms after the pull its end came
};

struct Tracker
{
    bool on = false;
    std::uint64_t pullGuid = 0;
    std::uint32_t pullEntry = 0;
    std::uint32_t step = 0; // 1-based
    float x = 0.0f, y = 0.0f, z = 0.0f;
    std::uint32_t ms = 0;
    std::vector<Caster> casters;
};

inline Tracker Start(std::uint64_t pullGuid, std::uint32_t pullEntry, std::uint32_t step, float x, float y, float z,
    const std::vector<Caster>& casters)
{
    Tracker t;
    t.on = !casters.empty();
    t.pullGuid = pullGuid;
    t.pullEntry = pullEntry;
    t.step = step;
    t.x = x;
    t.y = y;
    t.z = z;
    t.casters = casters;
    return t;
}

// One caster this tick: `present` false when the creature is not found on the map any more.
inline void Observe(Tracker& t, std::size_t i, bool present, bool alive, bool inCombat, float yd)
{
    if (!t.on || i >= t.casters.size())
        return;
    Caster& c = t.casters[i];
    if (c.end != End::Open)
        return;
    if (!present)
    {
        c.end = End::Gone;
        c.endMs = t.ms;
        return;
    }
    if (c.startYd < 0.0f)
        c.startYd = yd;
    if (c.bestYd < 0.0f || yd < c.bestYd)
        c.bestYd = yd;
    c.inCombat = c.inCombat || inCombat;
    if (!alive)
        c.end = End::Dead;
    else if (yd <= kMeleeYd)
        c.end = End::Melee;
    else if (!c.inCombat && t.ms >= kNoCombatMs)
        c.end = End::NotPulled;
    if (c.end != End::Open)
        c.endMs = t.ms;
}

// The tick's time, after its Observe calls: the cap closes every caster still open.
inline void Advance(Tracker& t, std::uint32_t dt)
{
    if (!t.on)
        return;
    t.ms += dt;
    if (t.ms < kCapMs)
        return;
    for (Caster& c : t.casters)
        if (c.end == End::Open)
        {
            c.end = End::Cap;
            c.endMs = t.ms;
        }
}

inline bool Done(const Tracker& t)
{
    if (!t.on)
        return false;
    for (const Caster& c : t.casters)
        if (c.end == End::Open)
            return false;
    return true;
}

inline std::string Yd(float v)
{
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.1f", v < 0.0f ? 0.0f : v);
    return buf;
}

inline std::string Coord(float v)
{
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.1f", v);
    return buf;
}

inline std::string Secs(std::uint32_t ms)
{
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.1f", ms / 1000.0);
    return buf;
}

// The log line's body (after "los pull outcome: <commander> "): the pull, the corner and each caster, "; "-joined.
//   step 12 pull 1732 (guid 4417) from the corner 10.0 -20.5 31.2: 2 of 2 casters to melee;
//   1732 (guid 4417) melee at the corner after 6.4 s (2.1 yd, from 27.0 yd); 1729 (guid 4418) no melee: dead after
//   8.0 s (closest 14.2 yd, from 30.1 yd)
// `why`: a reason the tracking stopped early ("a new pull", "the run stopped"); "" when it ran to its end.
inline std::string Line(const Tracker& t, const std::string& why = std::string())
{
    std::size_t melee = 0;
    for (const Caster& c : t.casters)
        melee += c.end == End::Melee ? 1 : 0;
    std::string out = "step " + std::to_string(t.step) + " pull " + std::to_string(t.pullEntry) + " (guid " +
        std::to_string(t.pullGuid) + ") from the corner " + Coord(t.x) + " " + Coord(t.y) + " " + Coord(t.z) + ": " +
        std::to_string(melee) + " of " + std::to_string(t.casters.size()) + " casters to melee";
    if (!why.empty())
        out += " (" + why + " after " + Secs(t.ms) + " s)";
    for (const Caster& c : t.casters)
    {
        out += "; " + std::to_string(c.entry) + " (guid " + std::to_string(c.guid) + ") ";
        std::string const from = c.startYd < 0.0f ? std::string("not seen") : "from " + Yd(c.startYd) + " yd";
        switch (c.end)
        {
            case End::Melee:
                out += "melee at the corner after " + Secs(c.endMs) + " s (" + Yd(c.bestYd) + " yd, " + from + ")";
                continue;
            case End::Dead:
                out += "no melee: dead after " + Secs(c.endMs) + " s";
                break;
            case End::Gone:
                out += "no melee: gone after " + Secs(c.endMs) + " s";
                break;
            case End::NotPulled:
                out += "no melee: not in combat after " + Secs(c.endMs) + " s";
                break;
            case End::Cap:
                out += "no melee in " + Secs(c.endMs) + " s";
                break;
            case End::Open:
                out += "no melee yet";
                break;
        }
        out += " (closest " + Yd(c.bestYd) + " yd, " + from + ")";
    }
    return out;
}

} // namespace LosPullOutcome
} // namespace TortoiseBots
