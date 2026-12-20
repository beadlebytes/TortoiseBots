#pragma once

// Bot override registry, the rules (pure: no server headers, tested by tools/test_bot_override_policy.cpp).
//
// A bot's default routine is the pool's own travel. Everything that steers it away for a while (a forced travel
// target, the "travel once" strategy) is an override and has an owner that answers for giving it back. One record
// per bot: who, why, since when and for how long at most.

#include "RecentWindowPolicy.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace TortoiseBots {
namespace Overrides {

enum class Owner : std::uint8_t
{
    Director, // the population director's steer
    Go,       // GoAction (a "go" trip)
    Unstuck,  // UnstuckAction put a forced target's flag back and nobody else answers for it
    WalkTest, // the swarm walk test
    Cmd,      // a commanded group: dungeon runner, hired party (BotManager reads it off the run hold)
    Downtime, // DowntimeService errands (an owned alt)
    Routine,  // the bot's own routine forced the target (guild orders, world buffs, group travel)
    Count,
};

enum class How : std::uint8_t
{
    Exit,     // the owner let go, or what it set is over
    Timeout,  // past its longest time
    Replaced, // another owner took the bot
};

inline char const* Name(Owner owner)
{
    switch (owner)
    {
        case Owner::Director: return "director";
        case Owner::Go:       return "go";
        case Owner::Unstuck:  return "unstuck";
        case Owner::WalkTest: return "walktest";
        case Owner::Cmd:      return "cmd";
        case Owner::Downtime: return "downtime";
        case Owner::Routine:  return "routine";
        default:              return "?";
    }
}

inline char const* Name(How how)
{
    return how == How::Exit ? "exit" : how == How::Timeout ? "timeout" : "replaced";
}

// An owner that keeps a bot until it says so itself: the one-trip owners never take the bot from it.
inline bool IsHold(Owner owner)
{
    return owner == Owner::WalkTest || owner == Owner::Cmd || owner == Owner::Downtime;
}

// The owners whose override may include "travel once". Unstuck and the routine only ever force a target, so a
// "travel once" under their record belongs to nobody.
inline bool MayOwnTravelOnce(Owner owner)
{
    return owner != Owner::Unstuck && owner != Owner::Routine;
}

struct Record
{
    Owner owner = Owner::Director;
    char const* reason = ""; // a string literal
    std::uint32_t sinceMs = 0;
    std::uint32_t maxMs = 0; // 0: no limit
    std::string bot;         // the name, for the release line of a bot that logged out
    bool travelOnce = false; // this owner added "travel once" (StateGuard takes back only what the owner added)
};

// A bot's turn registers with its own clock read, which can be later than the pass's: never a 49-day age.
inline std::uint32_t AgeMs(std::uint32_t sinceMs, std::uint32_t nowMs)
{
    std::int32_t const age = static_cast<std::int32_t>(nowMs - sinceMs);
    return age > 0 ? static_cast<std::uint32_t>(age) : 0;
}

inline bool TimedOut(Record const& record, std::uint32_t nowMs)
{
    return record.maxMs && AgeMs(record.sinceMs, nowMs) >= record.maxMs;
}

struct Counts
{
    std::uint32_t by[static_cast<std::size_t>(Owner::Count)] = {};
    std::uint32_t Of(Owner owner) const { return by[static_cast<std::size_t>(owner)]; }
};

enum class Took : std::uint8_t
{
    Yes,      // registered (or the same owner again: a fresh clock)
    Replaced, // registered, the former record is handed back
    No,       // a hold keeps the bot
};

class Registry
{
public:
    // ifFree: only when the bot has no record at all.
    Took Register(std::uint32_t guid, Record record, bool ifFree, Record& former)
    {
        auto const it = m_records.find(guid);
        if (it == m_records.end())
        {
            m_records.emplace(guid, std::move(record));
            return Took::Yes;
        }
        if (it->second.owner == record.owner && !ifFree)
        {
            record.travelOnce = record.travelOnce || it->second.travelOnce;
            it->second = std::move(record);
            return Took::Yes;
        }
        if (ifFree || (IsHold(it->second.owner) && !IsHold(record.owner)))
            return Took::No;
        former = std::move(it->second);
        it->second = std::move(record);
        return Took::Replaced;
    }

    // Only the owner's own record: an owner already replaced lets go of nothing.
    bool Release(std::uint32_t guid, Owner owner, Record& released)
    {
        auto const it = m_records.find(guid);
        if (it == m_records.end() || it->second.owner != owner)
            return false;
        released = std::move(it->second);
        m_records.erase(it);
        return true;
    }

    bool Find(std::uint32_t guid, Record& record) const
    {
        auto const it = m_records.find(guid);
        if (it == m_records.end())
            return false;
        record = it->second;
        return true;
    }

    std::vector<std::pair<std::uint32_t, Record>> All() const { return {m_records.begin(), m_records.end()}; }

    Counts Count() const
    {
        Counts counts;
        for (auto const& kv : m_records)
            ++counts.by[static_cast<std::size_t>(kv.second.owner)];
        return counts;
    }

private:
    std::unordered_map<std::uint32_t, Record> m_records;
};

// What a bot holds now, against its record (null: none).
struct Held
{
    bool travelOnce = false;   // has the strategy
    bool forced = false;       // the target's forced flag
    bool active = false;       // the target is still going somewhere (not none, expired or prepare)
};

inline bool OrphanTravelOnce(Held const& held, Record const* record)
{
    return held.travelOnce && (!record || !MayOwnTravelOnce(record->owner));
}

inline bool OrphanForced(Held const& held, Record const* record)
{
    return held.forced && held.active && !record;
}

// SetNullTravelTarget keeps the forced flag: a target already let go, still marked forced.
inline bool ForcedLeftover(Held const& held)
{
    return held.forced && !held.active;
}

// O2, AiPlayerbot.StateGuard: what to take back from a bot. Only the owner's own change, never a strategy reset.
struct Undo
{
    bool travelOnce = false; // "-travel once"
    bool target = false;     // let the forced target go
    bool flags = false;      // clear the forced flag and the conditions
    bool Any() const { return travelOnce || target || flags; }
};

// record null: an orphan, nobody else will let it go. An exit leaves an active target alone (the next one's, or the
// orphan rule's); a timeout ends it. A target being prepared keeps its flags: the request may have set them.
inline Undo UndoOf(Held const& held, bool preparing, Record const* record, How how)
{
    bool const whole = !record || how == How::Timeout;
    Undo undo;
    undo.travelOnce = held.travelOnce && (!record || record->travelOnce || !MayOwnTravelOnce(record->owner));
    undo.target = held.forced && held.active && whole;
    undo.flags = held.forced && !preparing && (whole || !held.active);
    return undo;
}

// May an owner take back the "travel once" it added, with current on record now? Not when a later owner added its own.
inline bool MayTakeBackTravelOnce(Owner self, Record const* current)
{
    return !current || current->owner == self || !current->travelOnce;
}

// S2: a bot with no goal that has not tried to move gets its travel search opened again, before "move stuck" (300 s
// on one spot) counts it.
constexpr std::uint32_t kIdleRetargetSec = 240;
constexpr std::uint32_t kRetargetWindowMs = 30 * 60 * 1000;
constexpr std::uint32_t kRetargetMax = 3; // per window; then unstuck may have it (the search keeps coming back empty)

struct Retarget
{
    std::uint32_t firstMs = 0;
    std::uint32_t count = 0;
};

inline bool RetargetWindowOver(Retarget const& retarget, std::uint32_t nowMs)
{
    return AgeMs(retarget.firstMs, nowMs) >= kRetargetWindowMs;
}

inline bool TakeRetarget(Retarget& retarget, std::uint32_t nowMs)
{
    if (!retarget.count || RetargetWindowOver(retarget, nowMs))
        retarget = Retarget{nowMs, 0};
    if (retarget.count >= kRetargetMax)
        return false;
    ++retarget.count;
    return true;
}

// "move to travel target" (watched action 0) run or failed in this minute or the three before it: all of them lie
// inside the last kIdleRetargetSec.
inline bool TriedToMove(RecentOutcomes const& outcomes, std::uint32_t nowMin)
{
    for (std::uint32_t i = 0; i < RecentOutcomes::kMinutes; ++i)
        if (outcomes.minute[i] && outcomes.minute[i] <= nowMin + 1 &&
            nowMin + 1 - outcomes.minute[i] < kIdleRetargetSec / 60 &&
            (outcomes.counts[i][0][RO_EXECUTED] || outcomes.counts[i][0][RO_FAILED]))
            return true;
    return false;
}

// The minute line's StateGuard part, printed only when the switch is on. held: over or orphaned now, waiting for the
// bot to be free (group, fight, flight, instance). idleLeft: idle now with their re-targets used up.
struct GuardCounts
{
    std::uint32_t restored = 0, orphans = 0, retargeted = 0; // since the last line
    std::uint32_t held = 0, idleLeft = 0;                    // the last pass
};

inline std::string GuardPart(GuardCounts const& counts)
{
    char line[160];
    std::snprintf(line, sizeof(line), " guard=restored:%u,orphans:%u,retargeted:%u,held:%u,idleLeft:%u", counts.restored,
        counts.orphans, counts.retargeted, counts.held, counts.idleLeft);
    return line;
}

// The minute line's part (after travelOnceOut=).
inline std::string LinePart(Counts const& counts, std::uint32_t orphanTravelOnce, std::uint32_t orphanForced,
    std::uint32_t forcedLeftover)
{
    char line[320];
    std::snprintf(line, sizeof(line), " overrides=director:%u,go:%u,unstuck:%u,walktest:%u,cmd:%u orphanTravelOnce=%u "
        "orphanForced=%u overridesOther=downtime:%u,routine:%u forcedLeftover=%u", counts.Of(Owner::Director),
        counts.Of(Owner::Go), counts.Of(Owner::Unstuck), counts.Of(Owner::WalkTest), counts.Of(Owner::Cmd),
        orphanTravelOnce, orphanForced, counts.Of(Owner::Downtime), counts.Of(Owner::Routine), forcedLeftover);
    return line;
}

inline std::string ReleaseLine(Record const& record, How how, std::uint32_t nowMs)
{
    char line[256];
    std::snprintf(line, sizeof(line), "override release bot=%s owner=%s reason=%s ageSec=%u how=%s",
        record.bot.c_str(), Name(record.owner), record.reason, AgeMs(record.sinceMs, nowMs) / 1000, Name(how));
    return line;
}

} // namespace Overrides
} // namespace TortoiseBots
