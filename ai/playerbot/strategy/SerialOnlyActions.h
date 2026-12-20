#pragma once

// W-b, the serial-only action flag (T5 parallel world turns; planner, "Bot module - T5 parallel world bot turns",
// class W-b). These actions call a global core registry: the group map and group writes, mail (send, take, delete:
// the mail id generator and COD mail), guild and petition writes, the auction house, a quest reward (it may mail),
// the homebind (a DB write) and pet creation (Map::Add). With AiPlayerbot.SerialOnlyActions = 1, one of them reached
// inside a parallel phase does not run: the engine asks a serial turn for the bot (T4::RequestSerialTurn), keeps the
// action queued and ends the turn's walk, so the serial turn runs it. One table, not per-site locks.
//
// tools/test_serial_only_actions.py keeps the table true: every action class whose source calls a listed core
// handler (its own body, a base class's, or one hop into a module free helper) must have its name here. Names the
// scan cannot see (MailAction reaches the mail handlers through its processors) are listed by hand. The test also
// pins the non-action sites (mail processors, free helpers) for T5.3.

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ai
{
namespace SerialOnly
{

// Action names (Action::getName), by the core registry they reach.
inline char const* const* Names(std::size_t& count)
{
    static char const* const names[] = {
        // group: invite, accept, leave, disband, uninvite, leader, raid convert (m_GroupMap, the group id generator)
        "accept invitation", "invite", "invite nearby", "invite guild", "join", "leave", "leave far away",
        "uninvite", "give leader", "leader", "lfg", "party command", "repop",
        // guild and petitions (Guild::members, the guild id generator)
        "guild accept", "guild demote", "guild invite", "guild join", "guild leader", "guild leave", "guild promote",
        "guild remove", "buy petition", "petition offer", "petition offer nearby", "petition sign", "turn in petition",
        // mail (the mail id generator; COD and returns send mail)
        "sendmail", "check mail", "mail", "auto learn spell", "debug",
        // mail through a module helper (one hop): the disenchant service mails results back (MailServiceStackBack), the
        // gear swap mails a replaced item (ReleaseReplacedItem), the order take reads order mail (TakeOrderMail)
        "guild disenchant service", "update gear", "guild order take mail",
        // PlayerbotFactory gear paths that end in ReleaseReplacedItem: the pool top-up (InitEquipment), the respec
        // refit (AutogearOwned) and the level-up starter kit (EnsureStarterKit)
        "pool gear top up", "talents", "auto talents", "xp gain",
        // auction house (mAitems)
        "ah", "ah bid", "ah cancel", "guild order buy",
        // quest reward (a reward that does not fit is mailed)
        "reward", "talk to quest giver",
        // homebind (the bind spell's DB write)
        "home",
        // pet create (Map::Add of the tamed pet)
        "tame",
    };
    count = sizeof(names) / sizeof(names[0]);
    return names;
}

// T5-W W2 (wow's review): the death actions whose teleport the world-turn gate (T5::AllowTeleport) could refuse after
// the bot's state already changed: "release" / "auto release" (the repop opcode: RepopAtGraveyard makes the ghost, then
// teleports), "find corpse" (resurrects at an instance entrance, then teleports) and "spirit healer" (RepopAtGraveyard,
// then resurrects). Serial-only in a world turn of a parallel phase only ("repop" is in the table above): the whole
// action waits for the bot's serial turn, so the teleport is never refused half way. Dungeon turns are unchanged.
// W2b (coder 2's review): "bg status" (HandleBattleFieldPortOpcode) and "bg leave" / "bg free" (the leave and port
// opcodes) change the global battleground queue and the bot's BG state before the TeleportTo the gate may refuse: a bot
// out of the queue, its BG id set, never arriving. Same rule: the whole action waits for the serial turn. "bg status
// check" (HandleBattlefieldStatusOpcode) reads that queue (planner: serial-only until a trace shows it is read-only).
inline char const* FindWorldTurn(std::string const& name)
{
    static char const* const names[] = {"release", "auto release", "find corpse", "spirit healer",
        "bg status", "bg leave", "bg free", "bg status check"};
    for (char const* const listed : names)
        if (name == listed)
            return listed;
    return nullptr;
}

// T5-W W2c (mode-2 UnstuckTrip drop, 97% at ParallelWorldTurns 2): "unstuck" asked its serial turn from inside Execute
// (T4::DeferToSerialTurn) and returned false. The engine took that for a failure: the action left the queue, and the
// 5 s stuck triggers seldom fire again in the serial turn that follows, so most rescues never ran. Listed here, the
// engine defers the whole action in any parallel phase (a dungeon or a world turn, whatever the switch): it stays
// queued and the serial turn runs it. Execute's own deferral stays for direct runs (DoSpecificAction).
inline char const* FindAnyPhase(std::string const& name)
{
    static char const* const unstuck = "unstuck";
    return name == unstuck ? unstuck : nullptr;
}

// The table's own pointer for a listed name (static storage: safe to keep), or nullptr.
inline char const* Find(std::string const& name)
{
    std::size_t count = 0;
    char const* const* names = Names(count);
    for (std::size_t i = 0; i < count; ++i)
        if (name == names[i])
            return names[i];
    return nullptr;
}

// Not an action, but the same rule (defined in Engine.cpp, with the switch): with AiPlayerbot.SerialOnlyActions = 1 and
// the turn in a parallel phase, asks the bot a serial turn, counts `why` and returns true: the caller skips the work
// this turn. Otherwise false: do it here. For turn code outside an action that can reach a listed handler (the ammo
// upkeep's InitAmmo can mail a replaced item: ReleaseReplacedItem).
bool DeferInPhase(std::uint32_t guidLow, char const* why);

// The deferrals by action since the last line. Any thread; the lock is a leaf.
struct Stats
{
    std::mutex lock;
    std::unordered_map<std::string, std::uint64_t> byAction;
    std::uint64_t total = 0;
};

inline Stats& TheStats()
{
    static Stats stats;   // T4: locked (Stats::lock)
    return stats;
}

inline void NoteDeferred(char const* name)
{
    Stats& s = TheStats();
    std::lock_guard<std::mutex> guard(s.lock);
    ++s.byAction[name ? name : "?"];
    ++s.total;
}

// The window's total, and "BOTPERF serialDeferred total=<n> <action>=<n> ..." (most first; spaces in a name become
// '_'), or "" when none; resets.
inline std::pair<std::uint64_t, std::string> TakeWindow()
{
    Stats& s = TheStats();
    std::vector<std::pair<std::string, std::uint64_t>> rows;
    std::uint64_t total = 0;
    {
        std::lock_guard<std::mutex> guard(s.lock);
        rows.assign(s.byAction.begin(), s.byAction.end());
        total = s.total;
        s.byAction.clear();
        s.total = 0;
    }
    if (!total)
        return {0, std::string()};
    std::sort(rows.begin(), rows.end(), [](auto const& a, auto const& b)
        { return a.second != b.second ? a.second > b.second : a.first < b.first; });
    std::string line = "BOTPERF serialDeferred total=" + std::to_string(total);
    for (auto const& row : rows)
    {
        std::string name = row.first;
        std::replace(name.begin(), name.end(), ' ', '_');
        line += " " + name + "=" + std::to_string(row.second);
    }
    return {total, line};
}

} // namespace SerialOnly
} // namespace ai
