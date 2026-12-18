#pragma once

// The server's own run of a bot-only party (bot LFG part 1): a system binding
// keys on the lead bot itself (RemoteCommander::Binding with system set), so
// the run machinery runs unchanged with the lead bot as its stand-in
// commander, and every reply that would go to that "commander" goes to the
// server log instead. A GameMaster drives it with `.bot run system ...` (the
// lead bot targeted). A real player in the group pauses the run until the
// group is bots only again.
//
// Everything that decides here is a pure function of plain facts, so
// tools/test_system_run_policy.cpp exercises it standalone: the bind gate,
// the joined-player step, the debug command grammar and the log line. The
// world-facing glue lives in commands/Commander.cpp and runs on the world
// thread only, like every `.bot` command.
//
// Plain data and the standard library only.

#include "RemoteCommanderPolicy.h"

#include <cctype>
#include <cstdint>
#include <string>
#include <vector>

namespace TortoiseBots {
namespace SystemRun {

struct Member
{
    bool liveBot = false;
    bool worldBot = false;
    bool hired = false;
    bool inOtherBinding = false;
    bool inOtherGroup = false;
};

struct BindFacts
{
    bool enabled = false;
    Member lead;
    bool leadGrouped = false;
    bool leadLeads = false;
    bool raidOrBg = false;
    bool realPlayerInGroup = false;
    bool groupBound = false;
    // The lead's group's other members plus the named joiners. A joiner's
    // inOtherGroup is "in any group that is not the lead's".
    std::vector<Member> members;
};

enum class Refusal : uint8_t
{
    None,
    Disabled,
    LeadNotWorldBot,
    LeadHired,
    LeadBound,
    NotLeader,
    Raid,
    HasPlayer,
    GroupBound,
    NoMembers,
    TooLarge,
    MemberNotWorldBot,
    MemberHired,
    MemberBound,
    MemberGrouped,
};

// A server-owned party is world bots only, led by its lead, with no player in
// it and nobody else commanding it. A lead alone with joiners passes (the
// joiners make the party); anything else is refused fail closed.
inline Refusal CheckBind(BindFacts const& facts)
{
    if (!facts.enabled)
        return Refusal::Disabled;
    if (!facts.lead.liveBot)
        return Refusal::LeadNotWorldBot;
    if (facts.lead.hired)
        return Refusal::LeadHired;
    if (!facts.lead.worldBot)
        return Refusal::LeadNotWorldBot;
    if (facts.lead.inOtherBinding)
        return Refusal::LeadBound;
    if (facts.leadGrouped && !facts.leadLeads)
        return Refusal::NotLeader;
    if (facts.leadGrouped && facts.raidOrBg)
        return Refusal::Raid;
    if (facts.leadGrouped && facts.realPlayerInGroup)
        return Refusal::HasPlayer;
    if (facts.leadGrouped && facts.groupBound)
        return Refusal::GroupBound;
    if (facts.members.empty())
        return Refusal::NoMembers;
    if (facts.members.size() + 1 > RemoteCommander::kMaxGroupSize)
        return Refusal::TooLarge;
    for (Member const& member : facts.members)
    {
        if (!member.liveBot)
            return Refusal::MemberNotWorldBot;
        if (member.hired)
            return Refusal::MemberHired;
        if (!member.worldBot)
            return Refusal::MemberNotWorldBot;
        if (member.inOtherBinding)
            return Refusal::MemberBound;
        if (member.inOtherGroup)
            return Refusal::MemberGrouped;
    }
    return Refusal::None;
}

inline char const* RefusalCode(Refusal refusal)
{
    switch (refusal)
    {
        case Refusal::None: return "ok";
        case Refusal::Disabled: return "disabled";
        case Refusal::LeadNotWorldBot: return "no-bot";
        case Refusal::LeadHired: return "hired";
        case Refusal::LeadBound: return "bot-bound";
        case Refusal::NotLeader: return "not-leader";
        case Refusal::Raid: return "group-raid";
        case Refusal::HasPlayer: return "group-has-player";
        case Refusal::GroupBound: return "group-bound";
        case Refusal::NoMembers: return "no-members";
        case Refusal::TooLarge: return "group-too-large";
        case Refusal::MemberNotWorldBot: return "no-bot";
        case Refusal::MemberHired: return "hired";
        case Refusal::MemberBound: return "bot-bound";
        case Refusal::MemberGrouped: return "member-grouped";
    }
    return "rejected";
}

inline char const* RefusalText(Refusal refusal)
{
    switch (refusal)
    {
        case Refusal::None: return "ok";
        case Refusal::Disabled:
            return "Server-owned runs are off (AiPlayerbot.DungeonSelfClear = 1 and AiPlayerbot.BotLfgGroups = 1 turn them on).";
        case Refusal::LeadNotWorldBot:
        case Refusal::MemberNotWorldBot:
            return "A server-owned party is world bots only: online, not owned, hired, claimed or an alt, and no player's companion.";
        case Refusal::LeadHired:
        case Refusal::MemberHired:
            return "A hired companion cannot join a server-owned party (its hire ends when it leaves its hirer's party).";
        case Refusal::LeadBound:
        case Refusal::MemberBound:
            return "A bot of the party is still in another commander's group. That commander must unbind first.";
        case Refusal::NotLeader: return "The lead bot must lead the party.";
        case Refusal::Raid: return "The lead bot is in a raid or battleground group.";
        case Refusal::HasPlayer: return "The lead bot's group has a player in it. Server-owned parties are bots only.";
        case Refusal::GroupBound: return "Another commander already commands that group.";
        case Refusal::NoMembers: return "Name the bots to group with the lead bot: .bot run system bind <Bot> [<Bot>...].";
        case Refusal::TooLarge: return "A server-owned party holds at most five bots.";
        case Refusal::MemberGrouped: return "A named bot is in another group. Remove it from that group first.";
    }
    return "Request rejected.";
}

enum class JoinStep : uint8_t
{
    None,
    Pause,
    Resume,
};

constexpr char const* kPlayerJoinedNote =
    "a player joined the group: the run waits until the group is bots only again";

// A joined player pauses a running run; when no real player is in the group
// any more a run paused for him resumes by itself. Anything else is no step.
inline JoinStep DecideJoinStep(bool running, bool paused, bool pausedForPlayer, bool realPlayerInGroup)
{
    if (running && realPlayerInGroup)
        return JoinStep::Pause;
    if (paused && pausedForPlayer && !realPlayerInGroup)
        return JoinStep::Resume;
    return JoinStep::None;
}

// The join scan's flag step: a run going with no player in the group holds no
// stale pause flag (a GM resume after a joined player left, a resumed run
// rebound), so a later pause the run did not take for a player never counts
// as the joined player's and never resumes by itself.
inline bool JoinFlagAfterScan(bool running, bool realPlayerInGroup, bool pausedForPlayer)
{
    if (running && !realPlayerInGroup)
        return false;
    return pausedForPlayer;
}

inline std::string Trimmed(std::string value)
{
    size_t first = value.find_first_not_of(" \t");
    if (first == std::string::npos)
        return {};
    size_t last = value.find_last_not_of(" \t");
    return value.substr(first, last - first + 1);
}

enum class SystemOrder : uint8_t
{
    Allow,
    RefusePlayerInGroup,
};

// The gate's verbs: run verb first (cmd falls back to its order word). A GM
// must always have a way out with a real player in the group, so the halt and
// release verbs (stop, status, pause, unbind) are always allowed: they never
// order or move the player. Cmd, resume and every other forwarded order make
// the bots act: refused while a real player is in the bound group or
// systemPausedForPlayer is set. One table: a new verb must be classified here
// (it defaults to refused).
inline SystemOrder DecideSystemOrder(std::string const& order, bool realPlayerInGroup, bool pausedForPlayer)
{
    if (!realPlayerInGroup && !pausedForPlayer)
        return SystemOrder::Allow;
    std::string verb = Trimmed(order);
    size_t split = verb.find_first_of(" \t");
    if (split != std::string::npos)
        verb = verb.substr(0, split);
    for (char& c : verb)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (verb == "stop" || verb == "status" || verb == "pause" || verb == "unbind")
        return SystemOrder::Allow;
    return SystemOrder::RefusePlayerInGroup;
}

inline char const* SystemOrderCode(SystemOrder order)
{
    switch (order)
    {
        case SystemOrder::Allow: return "ok";
        case SystemOrder::RefusePlayerInGroup: return "player-in-group";
    }
    return "rejected";
}

// One moved bot of a system bind: the group and leader it had before it
// joined the lead bot's group (no group when it stood alone).
struct MovedBot
{
    uint64_t priorGroup = 0;
    bool hadGroup = false;
    uint64_t priorLeader = 0;
};

// One restore step: the group to put the bot back in (0: take it out of the
// new group) and the leader to hand it to.
struct RestoreStep
{
    uint64_t group = 0;
    bool hadGroup = false;
    uint64_t leader = 0;
};

// What a failed system bind restores, in reverse join order: every moved bot
// goes back to its prior group and leader, or out of the new group when it
// had none. The glue replays one step per moved bot.
inline std::vector<RestoreStep> RestorePlan(std::vector<MovedBot> const& moved)
{
    std::vector<RestoreStep> out;
    for (size_t i = moved.size(); i-- > 0;)
    {
        RestoreStep step;
        step.group = moved[i].priorGroup;
        step.hadGroup = moved[i].hadGroup;
        step.leader = moved[i].priorLeader;
        out.push_back(step);
    }
    return out;
}

enum class Verb : uint8_t
{
    Invalid,
    Bind,
    Unbind,
    Cmd,
    Forward,
    Reset, // `reset [plan]` (RunResetPolicy.h): rest is the plan name or empty
};

struct Args
{
    Verb verb = Verb::Invalid;
    std::string rest;
};

inline bool HasPlayerOrSpeedWord(std::string const& rest)
{
    size_t i = 0;
    while (i < rest.size())
    {
        while (i < rest.size() && (rest[i] == ' ' || rest[i] == '\t'))
            ++i;
        size_t start = i;
        while (i < rest.size() && rest[i] != ' ' && rest[i] != '\t')
            ++i;
        if (start == i)
            break;
        std::string word;
        for (size_t j = start; j < i; ++j)
            word += static_cast<char>(std::tolower(static_cast<unsigned char>(rest[j])));
        if (word == "player" || word.compare(0, 6, "speed=") == 0)
            return true;
    }
    return false;
}

// `.bot run system bind [<Bot>...] | cmd <order> | start [plan] [from ...] |
// pause | resume | skip | stop | status | unbind`. System runs are bot-led at
// speed 1.0, so `player` and `speed=` are refused everywhere.
inline Args ParseArgs(std::string const& text)
{
    Args out;
    std::string trimmed = Trimmed(text);
    if (trimmed.empty())
        return out;
    size_t split = trimmed.find_first_of(" \t");
    std::string verb = split == std::string::npos ? trimmed : trimmed.substr(0, split);
    std::string rest = split == std::string::npos ? std::string() : Trimmed(trimmed.substr(split));
    for (char& c : verb)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (verb == "bind")
    {
        out.verb = Verb::Bind;
        out.rest = rest;
        return out;
    }
    if (verb == "unbind")
    {
        if (!rest.empty())
            return out;
        out.verb = Verb::Unbind;
        return out;
    }
    if (verb == "cmd")
    {
        if (rest.empty())
            return out;
        out.verb = Verb::Cmd;
        out.rest = rest;
        return out;
    }
    if (verb == "reset")
    {
        if (rest.find_first_of(" \t") != std::string::npos)
            return out;
        out.verb = Verb::Reset;
        out.rest = rest;
        return out;
    }
    if (verb == "start" || verb == "pause" || verb == "resume" || verb == "skip" ||
        verb == "stop" || verb == "status")
    {
        std::string full = rest.empty() ? verb : verb + " " + rest;
        if (HasPlayerOrSpeedWord(rest))
            return out;
        out.verb = Verb::Forward;
        out.rest = full;
        return out;
    }
    return out;
}

inline std::string LogLine(std::string const& leadName, std::string const& line)
{
    return "TortoiseBots: system run of " + leadName + ": " + line;
}

// AiPlayerbot.SystemRunLogCut (telemetry register row 21; format agreed with dungeon-groups 2026-12-18): which of a
// system run's un-echoed replies (the run's pushes and its own orders' answers; never an answer to a console command)
// reach the log. 82,000 lines an hour before, 33k of 40k of them TBM:RUN pushes on a note change.
constexpr std::uint32_t kRunPushNoteTrailMs = 60000; // a note-only push logs at most this often per lead

// The last TBM:RUN push logged for one lead.
struct RunPushLog
{
    bool any = false;
    std::string state;
    std::string step;
    std::string phase;
    std::uint32_t loggedMs = 0;
};

// The fields of "TBM:RUN|plan|state|step/steps|leg|kind|phase|note...": false for any other line.
inline bool RunPushKey(std::string const& line, std::string& state, std::string& step, std::string& phase)
{
    if (line.compare(0, 8, "TBM:RUN|") != 0)
        return false;
    std::vector<std::string> parts;
    std::size_t start = 0;
    while (parts.size() < 8)
    {
        std::size_t const bar = line.find('|', start);
        parts.push_back(line.substr(start, bar == std::string::npos ? std::string::npos : bar - start));
        if (bar == std::string::npos)
            break;
        start = bar + 1;
    }
    if (parts.size() < 7)
        return false;
    state = parts[2];
    step = parts[3];
    phase = parts[6];
    return true;
}

// A TBM:RUN push is logged when its state or step changed since the lead's last logged push, or its phase went to or
// from "gather"; a push changing only the note logs once kRunPushNoteTrailMs passed since the last logged one.
inline bool LogRunPush(RunPushLog& last, std::string const& line, std::uint32_t nowMs)
{
    std::string state, step, phase;
    if (!RunPushKey(line, state, step, phase))
        return true;
    bool const gatherEdge = last.any && (phase == "gather") != (last.phase == "gather");
    bool const log = !last.any || state != last.state || step != last.step || gatherEdge ||
        nowMs - last.loggedMs >= kRunPushNoteTrailMs;
    last.phase = phase; // the gather edge is read against the last push, logged or not
    if (!log)
        return false;
    last.any = true;
    last.state = state;
    last.step = step;
    last.loggedMs = nowMs;
    return true;
}

// The ACK of the run's own tactical order: not logged (dungeon-groups reads only cmd summon, cmd enter and the run
// verbs among them). Every ACTION_ERR, ACTION_PENDING, ACTION_TARGET and any other ACK stays.
inline bool QuietRunAck(std::string const& line)
{
    static char const* const kQuiet[] = {"cmd focus", "cmd move", "cmd attack", "cmd pullback", "cmd rest", "cmd cc",
        "cmd pull", "cmd revive", "cmd loot", "cmd open"};
    if (line.compare(0, 15, "TBM:ACTION_ACK|") != 0)
        return false;
    std::size_t const end = line.find('|', 15);
    std::string const intent = line.substr(15, end == std::string::npos ? std::string::npos : end - 15);
    for (char const* q : kQuiet)
        if (intent == q)
            return true;
    return false;
}

// The wipe line (dungeon-groups reads it: the note that carried the count is cut): "run wipe: <Lead> step N wipes=K".
// `tail`: H0b's deaths and top sources (DeathRecap::WipeTail), or "".
inline std::string WipeLine(std::string const& leadName, std::uint32_t step, std::uint32_t wipes,
    std::string const& tail = std::string())
{
    return "TortoiseBots: run wipe: " + leadName + " step " + std::to_string(step) + " wipes=" + std::to_string(wipes) +
        tail;
}

// AiPlayerbot.SystemRunLeadTankRole (R121, 2026-12-18): a bot's forced role lives in memory only, so a pool bot the
// driver logs back in (".bot make login" after a restart) comes back without the tank role its make order gave it. A
// feral druid then plays its Cat default, and in cat form reads as DPS: "cmd pullback ... refused: no-tank" in every
// nature group. A system run's lead bot is the party's tank: at bind, one with no forced role whose talent tree reads
// tank gets the tank role back. A forced role already set (an operator's, a make order's) is never changed, and a lead
// whose strategies already tank (a warrior's or paladin's tank kit, a druid already built as bear) is left alone: the
// rebuild would drop what was added to its strategies before the bind (wow's review). The strategies, not IsTank: a
// druid built as Cat that stands in caster form (eating) reads tank by its tree until it shifts to cat.
// talentRoles: AiFactory::GetPlayerRoles(class, spec tab); tankBit: BOT_ROLE_TANK; readsTank: the AI holds a
// STRATEGY_TYPE_TANK strategy.
inline bool LeadTankRoleRestore(bool on, std::uint8_t forcedRole, std::uint32_t talentRoles, std::uint32_t tankBit,
    bool readsTank)
{
    return on && forcedRole == 0 && !readsTank && (talentRoles & tankBit) != 0;
}

} // namespace SystemRun
} // namespace TortoiseBots
