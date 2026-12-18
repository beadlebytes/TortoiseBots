#pragma once

// H5 (pull tactics s8): the run's creature summons, log only. Per summon once: "summon <entry> of <owner entry> (guid
// <owner>): burn owner|tank picks up", where "burn owner" means the summon goes with its owner's death and "tank picks
// up" means it fights on (a guardian such as the Deadmines golem 2520 the core unsummons only when its owner is dead
// AND it has no one to fight, Pet::Update). Per owner once, kSummonOwnerCheckMs after its death: "summoner died:
// <owner entry> (guid <owner>) own summons alive after 3 s: N/M" (M: its summons the run saw, N: alive then). That line
// tells whether "tank picks up" holds. Pure: the glue (Commander.cpp) hands each tick's engaged summons and asks
// whether an owner or summon is alive.

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace TortoiseBots
{
namespace SummonWatch
{

constexpr std::uint32_t kSummonOwnerCheckMs = 3000;
constexpr std::size_t kSummonToldCap = 512; // the told set is cleared past this (a long run's memory bound)

struct Seen
{
    std::uint64_t guid = 0;
    std::uint32_t entry = 0;
    std::uint64_t owner = 0;
    std::uint32_t ownerEntry = 0;
    bool diesWithOwner = false;
};

struct Owner
{
    std::uint32_t entry = 0;
    std::vector<std::uint64_t> summons;
    std::uint32_t deadAtMs = 0; // 0: alive when last asked
};

struct Tracker
{
    std::unordered_set<std::uint64_t> told;           // summons with their line
    std::unordered_map<std::uint64_t, Owner> owners;  // owners of a seen summon, until their death line
};

inline std::string SummonLine(Seen const& s)
{
    return "summon " + std::to_string(s.entry) + " of " + std::to_string(s.ownerEntry) + " (guid " +
        std::to_string(s.owner) + "): " + (s.diesWithOwner ? "burn owner" : "tank picks up");
}

inline std::string OwnerDiedLine(std::uint64_t owner, Owner const& o, std::uint32_t alive)
{
    return "summoner died: " + std::to_string(o.entry) + " (guid " + std::to_string(owner) +
        ") own summons alive after 3 s: " + std::to_string(alive) + "/" + std::to_string(o.summons.size());
}

// The tick's summons: one line per summon not told yet; each owner is watched from then on.
inline std::vector<std::string> NoteSummons(Tracker& t, std::vector<Seen> const& seen)
{
    std::vector<std::string> lines;
    if (t.told.size() > kSummonToldCap)
        t.told.clear();
    for (Seen const& s : seen)
    {
        if (!s.guid || !s.owner)
            continue;
        Owner& o = t.owners[s.owner];
        o.entry = s.ownerEntry;
        bool known = false;
        for (std::uint64_t g : o.summons)
            known = known || g == s.guid;
        if (!known)
            o.summons.push_back(s.guid);
        if (t.told.insert(s.guid).second)
            lines.push_back(SummonLine(s));
    }
    return lines;
}

// The watched owners: a dead (or gone) owner gets its line kSummonOwnerCheckMs after its death was first seen, then
// is dropped. `alive` answers for an owner's or a summon's guid.
inline std::vector<std::string> NoteOwners(Tracker& t, std::uint32_t nowMs,
    std::function<bool(std::uint64_t)> const& alive)
{
    std::vector<std::string> lines;
    for (auto it = t.owners.begin(); it != t.owners.end();)
    {
        Owner& o = it->second;
        if (!o.deadAtMs)
        {
            if (!alive(it->first))
                o.deadAtMs = nowMs | 1; // | 1: a timer at 0 still reads as set
            ++it;
            continue;
        }
        if (nowMs - o.deadAtMs < kSummonOwnerCheckMs)
        {
            ++it;
            continue;
        }
        std::uint32_t n = 0;
        for (std::uint64_t g : o.summons)
            n += alive(g) ? 1u : 0u;
        lines.push_back(OwnerDiedLine(it->first, o, n));
        it = t.owners.erase(it);
    }
    return lines;
}

} // namespace SummonWatch
} // namespace TortoiseBots
