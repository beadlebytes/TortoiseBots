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

#include <cctype>
#include <cstdint>
#include <cstdio>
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
    const Done& d)
{
    char where[96];
    std::snprintf(where, sizeof(where), "map %u %.1f %.1f %.1f", static_cast<unsigned>(map), x, y, z);
    return "party of " + lead + " (" + plan + "): " + std::to_string(d.members) + " bots, revived " +
        std::to_string(d.revived) + ", repaired " + std::to_string(d.repaired) + ", restocked " +
        std::to_string(d.restocked) + ", teleported " + std::to_string(d.teleported) + "/" +
        std::to_string(d.members) + " to the entrance (" + where + "), " +
        (d.bindsKept ? std::string("instance binds kept (a teleport was refused): reset again") :
            "instance binds removed: " + std::to_string(d.botBinds) + " bots, group " + (d.groupBind ? "yes" : "no") +
            "; next: bind again, cmd enter near, start");
}

} // namespace RunReset
} // namespace TortoiseBots
