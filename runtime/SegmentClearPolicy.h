#pragma once

// S2 segment training (the planner's go of 2026-12-18; study: side notes S2-segment-clear-cost-study.md): the units and
// objects a plan's steps before step X are about, for two readers.
// - The step audit (AiPlayerbot.DungeonRunStepAudit, log only): one line when a run enters a boss row or the row a
//   partway start began at, naming the plan's object rows' states, the instance data, and which spawns of the rows
//   before it are still alive. A real run and a cleared start must read the same there.
// - The clear (`start <plan> from step X clear`, a later commit): it kills exactly these spawns.
// Pure: the glue (Commander.cpp) hands the map's spawn rows and reads their states.
//
// A spawn belongs to the rows before X when
// - a pull or boss row before X takes its entry (a pull's `entries`; a boss's `entry` and `entries`) and it spawned
//   within the row's reach of the row's point (a pull's radius, a boss's at least kBossOwnYd; plus kOwnTolYd), or
// - it is hostile and spawned within kRouteYd (2D) and kRouteDz of a route leg before X: the line between two rows
//   with a point that follow each other before X (the planner: what a real run would have fought on the way).
// A spawn is counted once: by the first row that takes it, else by the nearest leg (named by its first row).

#include "../ai/playerbot/DungeonPlanPolicy.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace TortoiseBots
{
namespace SegmentClear
{

constexpr float kRouteYd = 20.0f;   // the planner's sweep radius along the route legs (tuned by the audit)
constexpr float kRouteDz = 10.0f;   // ... and how far above or below the leg
constexpr float kBossOwnYd = 30.0f; // a boss row's reach (its radius is no pull band; the boss search's default)
constexpr float kOwnTolYd = 1.0f;   // a spawn this close past the reach still belongs (DungeonRun::kSpawnOwnTolYd)
constexpr float kObjectYd = 10.0f;  // an object row's game object spawns within this of the row's point
constexpr std::size_t kAuditListMax = 10; // alive spawns named per group on the audit line

// One creature spawn row on the plan's map (the glue reads the spawn table once per map).
struct Spawn
{
    std::uint32_t low = 0;
    std::uint32_t entry = 0;
    float x = 0.0f, y = 0.0f, z = 0.0f;
    bool hostile = false; // its template's faction is hostile or neutral to players
};

enum class Owner : std::uint8_t
{
    Row,   // a pull or boss row's own
    Route, // on a route leg
};

struct Owned
{
    std::size_t spawn = 0; // index into the spawn list
    Owner owner = Owner::Row;
    std::size_t row = 0;   // the row (Row) or the leg's first row (Route), 0-based
};

inline bool HasPoint(const ai::PlanStep& s)
{
    return s.x != 0.0f || s.y != 0.0f || s.z != 0.0f;
}

// Whether a pull or boss row is about this entry.
inline bool RowTakes(const ai::PlanStep& s, std::uint32_t entry)
{
    if (s.kind != ai::PlanStepKind::Pull && s.kind != ai::PlanStepKind::Boss)
        return false;
    if (s.kind == ai::PlanStepKind::Boss && s.entry == entry)
        return true;
    return std::find(s.entries.begin(), s.entries.end(), entry) != s.entries.end();
}

inline float RowReach(const ai::PlanStep& s)
{
    return (s.kind == ai::PlanStepKind::Boss ? std::max(s.radius, kBossOwnYd) : s.radius) + kOwnTolYd;
}

// The 2D distance from (px, py) to the segment a-b and the z of the segment at the closest point.
inline float LegDistance(float ax, float ay, float az, float bx, float by, float bz, float px, float py, float& legZ)
{
    float const dx = bx - ax, dy = by - ay;
    float const len2 = dx * dx + dy * dy;
    float t = len2 > 0.0f ? ((px - ax) * dx + (py - ay) * dy) / len2 : 0.0f;
    t = std::min(1.0f, std::max(0.0f, t));
    float const cx = ax + t * dx, cy = ay + t * dy;
    legZ = az + t * (bz - az);
    return std::hypot(px - cx, py - cy);
}

// The spawns the rows before `until` (0-based, exclusive) are about, in spawn order.
inline std::vector<Owned> OwnBefore(const std::vector<ai::PlanStep>& steps, std::size_t until,
    const std::vector<Spawn>& spawns, float routeYd = kRouteYd)
{
    until = std::min(until, steps.size());
    std::vector<std::size_t> pointed;
    for (std::size_t i = 0; i < until; ++i)
        if (HasPoint(steps[i]))
            pointed.push_back(i);
    std::vector<Owned> out;
    for (std::size_t k = 0; k < spawns.size(); ++k)
    {
        const Spawn& sp = spawns[k];
        bool done = false;
        for (std::size_t i = 0; i < until && !done; ++i)
        {
            const ai::PlanStep& s = steps[i];
            if (HasPoint(s) && RowTakes(s, sp.entry) &&
                ai::PlanDistance(sp.x, sp.y, sp.z, s.x, s.y, s.z) <= RowReach(s))
            {
                out.push_back(Owned{k, Owner::Row, i});
                done = true;
            }
        }
        if (done || !sp.hostile || routeYd <= 0.0f)
            continue;
        float best = routeYd;
        std::size_t bestRow = 0;
        bool found = false;
        for (std::size_t j = 0; j + 1 < pointed.size(); ++j)
        {
            const ai::PlanStep& a = steps[pointed[j]];
            const ai::PlanStep& b = steps[pointed[j + 1]];
            float legZ = 0.0f;
            float const d = LegDistance(a.x, a.y, a.z, b.x, b.y, b.z, sp.x, sp.y, legZ);
            if (d <= best && std::fabs(sp.z - legZ) <= kRouteDz && (!found || d < best))
            {
                best = d;
                bestRow = pointed[j];
                found = true;
            }
        }
        if (found)
            out.push_back(Owned{k, Owner::Route, bestRow});
    }
    return out;
}

// The plan's object rows (open, use_on, wait_object with a point), in plan order: every audit names all of them.
inline std::vector<std::size_t> ObjectRows(const std::vector<ai::PlanStep>& steps)
{
    std::vector<std::size_t> rows;
    for (std::size_t i = 0; i < steps.size(); ++i)
    {
        const ai::PlanStep& s = steps[i];
        if ((s.kind == ai::PlanStepKind::Open || s.kind == ai::PlanStepKind::UseOn ||
                s.kind == ai::PlanStepKind::WaitObject) && s.entry && HasPoint(s))
            rows.push_back(i);
    }
    return rows;
}

inline std::string Num1(float v)
{
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.1f", v);
    return buf;
}

// The clear (`start <plan> from step X clear`): its pace and bounds.
constexpr std::size_t kClearKillsPerTick = 25;      // spawn kills per run tick (a tick is about 1 s)
constexpr float kClearSweepYd = 20.0f;              // a sweep looks this far around every corpse the clear made
constexpr std::uint32_t kClearSweepEveryMs = 1000;
constexpr std::uint32_t kClearQuietKillMs = 3000;   // the sweep after the kills ends this long after its last kill
                                                    // (Sneed is ejected from the shredder's corpse on its death)
constexpr std::uint32_t kClearQuietObjectMs = 5000; // ... the one after the objects (the cannon's pirates run in 3 s)
constexpr std::uint32_t kClearSweepCapMs = 20000;   // a sweep never runs longer
// wow's review of 0e675e1c0: an instance script opens a door at its trigger (a boss's death, the cannon) only if the
// door is loaded then, and never later. Before every kill and object use, the grids of every game object spawn within
// this of it are loaded (a grid is 533 yd; the door is usually in the same one, but nothing guarantees it).
constexpr float kClearDoorLoadYd = 120.0f;

// Whether (x, y, z) is within `yd` (2D, kRouteDz up or down) of a leg between consecutive pointed rows before `until`:
// the doors the clear's done line reads.
inline bool NearRouteBefore(const std::vector<ai::PlanStep>& steps, std::size_t until, float x, float y, float z,
    float yd = kRouteYd)
{
    until = std::min(until, steps.size());
    long prev = -1;
    for (std::size_t i = 0; i < until; ++i)
    {
        if (!HasPoint(steps[i]))
            continue;
        if (prev >= 0)
        {
            const ai::PlanStep& a = steps[static_cast<std::size_t>(prev)];
            const ai::PlanStep& b = steps[i];
            float legZ = 0.0f;
            if (LegDistance(a.x, a.y, a.z, b.x, b.y, b.z, x, y, legZ) <= yd && std::fabs(z - legZ) <= kRouteDz)
                return true;
        }
        prev = static_cast<long>(i);
    }
    return false;
}

// AiPlayerbot.DungeonRunClearStartMaps: map ids, comma or space separated ("36 349"). The clear kills by the
// creature's own death; a map is listed once its instance script's death hooks are read (wow's review of 0e675e1c0).
inline bool MapListed(const std::string& list, std::uint32_t mapId)
{
    std::size_t i = 0;
    while (i < list.size())
    {
        while (i < list.size() && (list[i] < '0' || list[i] > '9'))
            ++i;
        std::uint64_t v = 0;
        bool any = false;
        while (i < list.size() && list[i] >= '0' && list[i] <= '9')
        {
            v = v * 10 + static_cast<std::uint64_t>(list[i] - '0');
            any = true;
            ++i;
        }
        if (any && v == mapId)
            return true;
    }
    return false;
}

// The row whose point the party is staged at for a start at `start` (0-based): the last row with a point before it,
// where a real run stood when it began that row; -1: none (the party stays where it is).
inline long StagePoint(const std::vector<ai::PlanStep>& steps, std::size_t start)
{
    for (std::size_t i = std::min(start, steps.size()); i > 0; --i)
        if (HasPoint(steps[i - 1]))
            return static_cast<long>(i - 1);
    return -1;
}

// The clear's counts for its done line.
struct ClearCounts
{
    std::uint32_t ms = 0;
    std::uint32_t killedRows = 0, killedRoute = 0, killedSweep = 0;
    std::uint32_t absent = 0;   // spawn rows with no creature on the map (a pool's other member, an event's)
    std::string objects;        // " <entry>@<spawn>=<state>" per object row's spawn, after the clear
    std::string doors;          // " <entry>@<spawn>=<state>" per door spawn near the route before the start
    std::uint32_t staged = 0;   // bots teleported to the stage
    long stageRow = -1;
    float x = 0.0f, y = 0.0f, z = 0.0f;
    std::vector<std::string> left; // what it could not do
};

inline std::string ClearDoneLine(std::size_t start, const ClearCounts& c)
{
    std::string line = "clear: steps 1-" + std::to_string(start) + " done in " + std::to_string(c.ms) + " ms: killed " +
        std::to_string(c.killedRows + c.killedRoute + c.killedSweep) + " (rows " + std::to_string(c.killedRows) +
        ", route " + std::to_string(c.killedRoute) + ", sweep " + std::to_string(c.killedSweep) + "), absent " +
        std::to_string(c.absent) + "; objects" + (c.objects.empty() ? std::string(" none") : c.objects) + "; doors" +
        (c.doors.empty() ? std::string(" none") : c.doors) + "; staged " +
        std::to_string(c.staged) + " bots at " + Num1(c.x) + " " + Num1(c.y) + " " + Num1(c.z) +
        (c.stageRow >= 0 ? " (step " + std::to_string(c.stageRow + 1) + ")" : std::string(" (where they stood)"));
    if (!c.left.empty())
    {
        line += "; left:";
        for (std::size_t i = 0; i < c.left.size() && i < kAuditListMax; ++i)
            line += (i ? ", " : " ") + c.left[i];
        if (c.left.size() > kAuditListMax)
            line += ", ...";
    }
    return line;
}

// One game object the audit read: a spawn of an object row's entry near its point. `state`: 0 ready (closed), 1 active
// (open), 2 active alternative, the plan's wait_object values; -1 its grid is not loaded (`dbState`: the spawn row's).
struct ObjectRead
{
    std::uint32_t entry = 0;
    std::uint32_t low = 0;
    int state = -1;
    int dbState = -1;
};

// The audit line's body (the glue prefixes the run): "run audit at <step>/<total> <kind>: objects ...; data ...;
// before: rows A/T alive (...), route A/T alive (...)". `alive` is per owned spawn, in OwnBefore's order. Objects are
// deduplicated by spawn (two rows on one door list it once).
inline std::string AuditLine(std::size_t step, std::size_t total, const std::string& kind,
    const std::vector<ObjectRead>& objects, const std::vector<std::pair<std::uint32_t, std::uint32_t>>& data,
    const std::vector<Spawn>& spawns, const std::vector<Owned>& owned, const std::vector<bool>& alive)
{
    std::string line = "run audit at " + std::to_string(step + 1) + "/" + std::to_string(total) + " " + kind + ": objects";
    std::vector<std::uint32_t> listed;
    for (const ObjectRead& o : objects)
    {
        if (std::find(listed.begin(), listed.end(), o.low) != listed.end())
            continue;
        listed.push_back(o.low);
        line += " " + std::to_string(o.entry) + "@" + std::to_string(o.low) + "=" +
            (o.state >= 0 ? std::to_string(o.state) : "u" + std::to_string(o.dbState));
    }
    if (objects.empty())
        line += " none";
    line += "; data";
    for (const auto& [type, value] : data)
        line += " " + std::to_string(type) + "=" + std::to_string(value);
    if (data.empty())
        line += " none";
    line += "; before:";
    for (Owner which : {Owner::Row, Owner::Route})
    {
        std::size_t all = 0, live = 0;
        std::string names;
        for (std::size_t i = 0; i < owned.size() && i < alive.size(); ++i)
        {
            if (owned[i].owner != which)
                continue;
            ++all;
            if (!alive[i])
                continue;
            if (live < kAuditListMax)
            {
                const Spawn& sp = spawns[owned[i].spawn];
                names += (live ? ", " : "") + std::to_string(sp.entry) + "@" + std::to_string(sp.low) + " step " +
                    std::to_string(owned[i].row + 1);
            }
            ++live;
        }
        line += std::string(which == Owner::Row ? " rows " : ", route ") + std::to_string(live) + "/" +
            std::to_string(all) + " alive";
        if (live)
            line += " (" + names + (live > kAuditListMax ? ", ..." : "") + ")";
    }
    return line;
}

} // namespace SegmentClear
} // namespace TortoiseBots
