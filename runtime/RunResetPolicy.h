#pragma once

// `.bot run system <Lead> reset [plan]` (planner Track T3, test throughput): one command readies a server-owned
// party for its next run with no server restart and no remake. It revives the dead, fills health and mana, drops
// combat, repairs, restocks to the factory's own levels (PlayerbotFactory::RestockCompanion: class reagents, food,
// drink, potions, bandages), teleports all five to the spot outside the plan's entrance (the core's go-back
// trigger) and removes every instance bind of the plan's map (the bots' and the group's), so the next
// `cmd enter near` makes a fresh copy. The glue (Commander.cpp HandleSystemRun) acts; this header decides.
//
// The safe timing is dungeon-groups.ps1 -StopAll's (a stop in the middle of a teleport crashed the server on
// 2026-12-17): no reset while the run is going or paused, while any of the five is being teleported or has a
// summon pending, or within kSettleMs of the party's last transit (a summon or enter order, a run tick that was
// gathering or whose note says summon, teleport, regroup, revived or rescue).
//
// Plain standard library, so tools/test_run_reset_policy.cpp exercises it on its own.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace TortoiseBots {
namespace RunReset {

constexpr std::uint32_t kSettleMs = 30000;
constexpr std::uint32_t kNoTransit = 0xFFFFFFFFu;

enum class Refusal : std::uint8_t
{
    None,
    NotBound,    // the bot leads no party of bots only, or another commander's binding holds it
    Running,     // the run is going
    Paused,      // the run is paused: stop it first
    Moving,      // a bot is being teleported or has a summon pending
    MemberAway,  // a member of the group is between maps or offline (not among the bots the reset acts on)
    Settling,    // the party's last transit was under kSettleMs ago
    NoPlan,      // no plan named, none bound, none (or several) on the lead's map
    NoEntrance,  // the plan's map has no go-back trigger
};

struct Facts
{
    bool bound = false;
    bool runRunning = false;
    bool runPaused = false;
    bool anyMoving = false;
    bool memberAway = false;
    std::uint32_t sinceTransitMs = kNoTransit; // kNoTransit: none seen since the server started
    bool planKnown = false;
    bool entranceKnown = false;
};

inline Refusal Decide(const Facts& f)
{
    if (!f.bound)
        return Refusal::NotBound;
    if (f.runRunning)
        return Refusal::Running;
    if (f.runPaused)
        return Refusal::Paused;
    if (f.anyMoving)
        return Refusal::Moving;
    if (f.memberAway)
        return Refusal::MemberAway;
    if (f.sinceTransitMs < kSettleMs)
        return Refusal::Settling;
    if (!f.planKnown)
        return Refusal::NoPlan;
    if (!f.entranceKnown)
        return Refusal::NoEntrance;
    return Refusal::None;
}

inline const char* RefusalCode(Refusal r)
{
    switch (r)
    {
        case Refusal::NotBound:   return "not-bound";
        case Refusal::Running:    return "busy";
        case Refusal::Paused:     return "paused";
        case Refusal::Moving:     return "moving";
        case Refusal::MemberAway: return "member-away";
        case Refusal::Settling:   return "settling";
        case Refusal::NoPlan:     return "no-plan";
        case Refusal::NoEntrance: return "no-entrance";
        case Refusal::None:       break;
    }
    return "ok";
}

inline std::string RefusalText(Refusal r, std::uint32_t sinceTransitMs)
{
    switch (r)
    {
        case Refusal::NotBound:   return "That bot leads no party of bots only, or another commander's run holds it.";
        case Refusal::Running:    return "The run is going: .bot run system <Lead> stop first.";
        case Refusal::Paused:     return "The run is paused: .bot run system <Lead> stop first.";
        case Refusal::Moving:     return "A bot of the party is being teleported or summoned: try again in 30 s.";
        case Refusal::MemberAway: return "A member of the group is between maps or offline: the binds would split the "
                                         "party. Try again when every member is in the world.";
        case Refusal::Settling:
        {
            std::uint32_t const left = sinceTransitMs < kSettleMs ? (kSettleMs - sinceTransitMs + 999) / 1000 : 0;
            return "A bot of the party was moved under 30 s ago (summon, teleport, regroup or enter): try again in " +
                std::to_string(left) + " s.";
        }
        case Refusal::NoPlan:     return "No plan: name one (.bot run system <Lead> reset <plan>, .bot run list).";
        case Refusal::NoEntrance: return "The plan's map has no entrance trigger to stand at.";
        case Refusal::None:       break;
    }
    return "";
}

// A run tick whose phase or note moves bots counts as a transit (the script's $TransitNote and its gather phase).
inline bool IsTransitNote(const std::string& note)
{
    for (char const* word : {"summon", "teleport", "regroup", "revived", "rescue"})
        if (note.find(word) != std::string::npos)
            return true;
    return false;
}

// The order words of `system cmd` that move bots (the script's ACK|PENDING cmd summon|enter).
inline bool IsTransitOrder(const std::string& order)
{
    std::string word = order.substr(0, order.find_first_of(" \t"));
    for (char& c : word)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return word == "summon" || word == "enter";
}

// `reset [plan] [at=<map>,<x>,<y>,<z>]` (WOW Desktop 2026-12-18: the Deadmines go-back spot -11208,1678,24 has 16
// Defias within 60 yd, so a party reset there was pulled into fights while it waited). at= lands the five at a staging
// point of the caller's instead of the entrance; the binds are removed as always. Only on the entrance's own map and
// within kMaxAtYd of the entrance (a staging point near the dungeon, not a free teleport). Without at= nothing changes.
constexpr float kMaxAtYd = 1500.0f;

struct Args
{
    std::string plan;   // empty: the bound run's, else the one on the lead's map
    bool atSet = false;
    std::uint32_t map = 0;
    float x = 0.0f, y = 0.0f, z = 0.0f;
    std::string error;  // non-empty: refuse with code "bad-at"
};

inline bool ParseNumber(const std::string& s, float& out)
{
    if (s.empty())
        return false;
    char* end = nullptr;
    out = std::strtof(s.c_str(), &end);
    return end && *end == '\0' && std::isfinite(out);
}

inline Args ParseArgs(const std::string& rest)
{
    Args a;
    std::size_t i = 0;
    while (i < rest.size())
    {
        while (i < rest.size() && std::isspace(static_cast<unsigned char>(rest[i])))
            ++i;
        std::size_t const start = i;
        while (i < rest.size() && !std::isspace(static_cast<unsigned char>(rest[i])))
            ++i;
        if (start == i)
            break;
        std::string const word = rest.substr(start, i - start);
        std::string lower = word.substr(0, 3);
        for (char& c : lower)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (lower == "at=")
        {
            float v[4];
            std::size_t from = 3, n = 0;
            while (n < 4)
            {
                std::size_t const comma = word.find(',', from);
                std::string const part = word.substr(from, comma == std::string::npos ? std::string::npos : comma - from);
                if (!ParseNumber(part, v[n]))
                    break;
                ++n;
                if (comma == std::string::npos)
                    break;
                from = comma + 1;
            }
            if (n != 4 || std::count(word.begin(), word.end(), ',') != 3 || v[0] < 0.0f || v[0] != std::floor(v[0]))
            {
                a.error = "at= wants <map>,<x>,<y>,<z> (e.g. at=0,-10508,1042,41)";
                return a;
            }
            if (a.atSet)
            {
                a.error = "at= given twice";
                return a;
            }
            a.atSet = true;
            a.map = static_cast<std::uint32_t>(v[0]);
            a.x = v[1];
            a.y = v[2];
            a.z = v[3];
        }
        else if (a.plan.empty())
            a.plan = word;
        else
        {
            a.error = "one plan name only (then at=<map>,<x>,<y>,<z>)";
            return a;
        }
    }
    return a;
}

// The staging point's check against the entrance (map and distance) and the map's coordinate range. Empty: fine.
inline std::string AtRefusal(const Args& a, std::uint32_t entranceMap, float ex, float ey, float ez, bool validCoord)
{
    if (!a.atSet)
        return "";
    if (a.map != entranceMap)
        return "at= must be on the entrance's map (map " + std::to_string(entranceMap) + ")";
    if (!validCoord)
        return "at= is off the map";
    float const dx = a.x - ex, dy = a.y - ey, dz = a.z - ez;
    float const yd = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (yd > kMaxAtYd)
    {
        char text[96];
        std::snprintf(text, sizeof(text), "at= is %.0f yd from the entrance (at most %.0f)", yd, kMaxAtYd);
        return text;
    }
    return "";
}

struct Done
{
    std::uint32_t members = 0;
    std::uint32_t revived = 0;
    std::uint32_t repaired = 0;
    std::uint32_t restocked = 0;
    std::uint32_t teleported = 0;
    std::uint32_t botBinds = 0;
    bool groupBind = false;
    bool bindsKept = false; // a teleport was refused: no bind removed
};

// The one log line (after "TortoiseBots: run reset: ").
inline std::string Line(const std::string& lead, const std::string& plan, std::uint32_t map, float x, float y, float z,
    const Done& d, bool at = false)
{
    char where[96];
    std::snprintf(where, sizeof(where), "map %u %.1f %.1f %.1f", static_cast<unsigned>(map), x, y, z);
    return "party of " + lead + " (" + plan + "): " + std::to_string(d.members) + " bots, revived " +
        std::to_string(d.revived) + ", repaired " + std::to_string(d.repaired) + ", restocked " +
        std::to_string(d.restocked) + ", teleported " + std::to_string(d.teleported) + "/" +
        std::to_string(d.members) + (at ? " to the staging point at= (" : " to the entrance (") + where + "), " +
        (d.bindsKept ? std::string("instance binds kept (a teleport was refused): reset again") :
            "instance binds removed: " + std::to_string(d.botBinds) + " bots, group " + (d.groupBind ? "yes" : "no") +
            "; next: bind again, cmd enter near, start");
}

} // namespace RunReset
} // namespace TortoiseBots
