#pragma once

// T4.0, the audit before parallel bot turns (planner, "Bot module - T4 parallel bot turns", Stages). No change in
// behaviour: with AiPlayerbot.ParallelInstanceTurns = 1, BotManager::UpdateBots runs the eligible dungeon turns serially,
// batched by instance, with InParallelBotPhase() on (PhaseScope). T4_GUARD marks a site that would be unsafe on a worker
// thread (another map's player, a synchronous DB call, a far teleport, a group write, an insert or erase in m_bots or
// DungeonRuns, a lazy static); with the flag on it logs "TortoiseBots: T4 unsafe: <site> bot=<name> map=<id>", once
// per site a minute with the hits since (ReportUnsafe, BotManager.cpp). With the flag off a guard is one thread-local
// read.
//
// The flag and the throttle are plain C++ (tools/test_t4_parallel_audit.cpp); the reports are BotManager.cpp's.

#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>

namespace TortoiseBots
{
namespace T4
{

// The bot whose turn runs under the flag (its name lives in the Player for the turn).
struct BotInPhase
{
    const char* name = nullptr;
    std::uint32_t mapId = 0;
    std::uint32_t instanceId = 0;
    std::uint32_t guidLow = 0; // 0: not given (a site that needs it, e.g. RequestSerialTurn, then does without)
    // T5-W W1 (T5Audit.h): a world turn's tier (1 = P1, 2 = P2; 0 = a dungeon turn), its P1 zone, and where the bot
    // stood when the turn began (the reach probe's origin).
    std::uint8_t tier = 0;
    std::uint32_t zone = 0;
    float x = 0.0f;
    float y = 0.0f;
};

inline bool& PhaseFlag()
{
    thread_local bool on = false;
    return on;
}

// T5-W W1: the flag in observe-only mode (AiPlayerbot.ParallelWorldTurns 1). Every guard reports as in the phase, but
// InParallelBotPhase() reads false, so no deferral, no phase lock and no other change in behaviour: a deferral site
// counts the serial turn it would ask (DeferToSerialTurn, NoteWouldAsk) and does the step here.
inline bool& ObserveOnlyFlag()
{
    thread_local bool on = false;
    return on;
}

inline BotInPhase& PhaseBot()
{
    thread_local BotInPhase bot;
    return bot;
}

inline std::recursive_mutex& PhaseSerialLock()
{
    static std::recursive_mutex lock;
    return lock;
}

// Behaviour: a turn that may run beside others (deferrals, the phase lock). False in an observe-only turn.
inline bool InParallelBotPhase()
{
    return PhaseFlag() && !ObserveOnlyFlag();
}

// The guards' lines: any turn under the flag, observe-only included.
inline bool ReportingPhase()
{
    return PhaseFlag();
}

inline bool ObservingPhase()
{
    return PhaseFlag() && ObserveOnlyFlag();
}

// The Commander threat and autonomy ledgers written in the phase (wow's tripwire: above 0 in a trial, their readers
// get the lock too), since start, on the "T4 audit:" line.
inline std::atomic<std::uint64_t>& LedgerWritesInPhase()
{
    static std::atomic<std::uint64_t> writes{0};
    return writes;
}

// T4.2's phase lock use since the last BOTPERF line: takes in the phase, and the time runners waited for it.
inline std::atomic<std::uint64_t>& PhaseLockHits()
{
    static std::atomic<std::uint64_t> hits{0};
    return hits;
}

inline std::atomic<std::uint64_t>& PhaseLockWaitUs()
{
    static std::atomic<std::uint64_t> waitUs{0};
    return waitUs;
}

// This thread's own part of it, summed since it started (the "slow turn" line takes the difference over a turn).
inline std::uint64_t& ThreadPhaseLockWaitUs()
{
    thread_local std::uint64_t us = 0;
    return us;
}

// The phase lock for a shared registry's code (T4_GUARD_SERIAL, T4_SERIAL): held in the phase, nothing off it. Always
// the outermost lock: code under it may take the travel, log or DB locks, never the other way round.
inline std::unique_lock<std::recursive_mutex> SerialInPhase()
{
    if (!InParallelBotPhase())
        return std::unique_lock<std::recursive_mutex>();
    PhaseLockHits().fetch_add(1, std::memory_order_relaxed);
    std::unique_lock<std::recursive_mutex> lock(PhaseSerialLock(), std::try_to_lock);
    if (!lock.owns_lock())
    {
        auto const start = std::chrono::steady_clock::now();
        lock.lock();
        std::uint64_t const us = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - start).count());
        PhaseLockWaitUs().fetch_add(us, std::memory_order_relaxed);
        ThreadPhaseLockWaitUs() += us;
    }
    return lock;
}

// The flag on for one turn, off again on any exit.
struct PhaseScope
{
    PhaseScope(const char* name, std::uint32_t mapId, std::uint32_t instanceId, std::uint32_t guidLow = 0)
    {
        PhaseBot() = BotInPhase{name, mapId, instanceId, guidLow};
        PhaseFlag() = true;
    }
    // T5-W W1: a world turn (bot.tier set), observe-only in the audit.
    PhaseScope(BotInPhase const& bot, bool observeOnly)
    {
        PhaseBot() = bot;
        ObserveOnlyFlag() = observeOnly;
        PhaseFlag() = true;
    }
    ~PhaseScope()
    {
        PhaseFlag() = false;
        ObserveOnlyFlag() = false;
        PhaseBot() = BotInPhase{};
    }
    PhaseScope(const PhaseScope&) = delete;
    PhaseScope& operator=(const PhaseScope&) = delete;
};

// One line per site a minute.
constexpr std::uint32_t kLogEveryMs = 60000;

struct SiteLog
{
    std::uint32_t lastMs = 0;
    std::uint32_t hits = 0;      // since the server started
    std::uint32_t sinceLine = 0; // since the site's last line (the line reports and clears it)
    bool logged = false;
};

// A hit at a site: true when its line is due (the first hit, then once a kLogEveryMs). Wrap-safe.
inline bool NoteHit(SiteLog& s, std::uint32_t nowMs)
{
    ++s.hits;
    ++s.sinceLine;
    if (s.logged && nowMs - s.lastMs < kLogEveryMs)
        return false;
    s.logged = true;
    s.lastMs = nowMs;
    return true;
}

// T4.2 eligibility (R122's 22 sites: BotManager::BindBotMaster + BotActivityLeaseManager::ClaimForMaster from map 36
// turns): a bot whose turn would change its master (PlayerbotAI::UpdateAIInternal adopts its group's leader, or strips
// a master that is not the leader) writes BotManager's records and the lease table, shared across maps. Such a turn is
// not eligible for the parallel phase; it runs in the serial rest with today's code (once per bot per bind).
//   hasMaster: the AI has a master other than the bot itself; masterIsLeader: that master is the group's leader;
//   grouped / selfIsLeader: the bot's group, and whether the bot leads it; humanInGroup: a real player is in it.
// A group with a real player is never eligible (wow's review of 507e4c3b1): the adoption's target is
// PlayerbotAI::GetGroupMaster, which prefers any real player of the group over the bot leader (a bot bound to the
// leader rebinds to the human), and a bot that leads hands the lead to the human (Group::ChangeLeader).
inline bool MasterChangePending(bool hasMaster, bool masterIsLeader, bool grouped, bool selfIsLeader,
    bool humanInGroup)
{
    if (grouped && humanInGroup)
        return true;
    if (hasMaster)
        return !grouped || !masterIsLeader; // a strip, or a rebind to the leader
    return grouped && !selfIsLeader;        // an adoption of the leader
}

// BotManager.cpp. ReportOtherMap reports only when the map or the copy differs from the turn's bot. NoteStaticInit
// reports a function-local static first built under the flag; it returns true (the T4_STATIC_INIT marker's value).
void ReportUnsafe(const char* site);
void ReportOtherMap(const char* site, std::uint32_t mapId, std::uint32_t instanceId);
bool NoteStaticInit(const char* site);
// T4s S-b: a turn in the phase that needs a step only the world thread may take (a synchronous DB read, a life-state
// change) skips the step and asks for its bot's next turn in the serial rest, where it runs as before. `why` is a
// literal; one "T4 serial turn asked:" line per why a minute. Taken (cleared) by the next pool scan of the bot.
void RequestSerialTurn(std::uint32_t guidLow, const char* why);
// T5-W W1: in an observe-only turn, the serial turn a deferral site would ask (one count per why, on BOTPERF t5).
void NoteWouldAsk(const char* why);
// A player another turn may own: a different map or copy (as ReportOtherMap), or in a P1 world turn a player beyond
// the turn's reach from the bot (another batch's ground).
void ReportOtherPlayer(const char* site, std::uint32_t guidLow, std::uint32_t mapId, std::uint32_t instanceId, float x,
    float y);

// A deferral site (a world-thread step in a turn): true = the serial turn is asked, skip the step (the parallel
// phase); false = do it here. An observe-only turn counts the ask it would make and returns false.
inline bool DeferToSerialTurn(std::uint32_t guidLow, const char* why)
{
    if (InParallelBotPhase())
    {
        RequestSerialTurn(guidLow, why);
        return true;
    }
    if (ObservingPhase())
        NoteWouldAsk(why);
    return false;
}

} // namespace T4
} // namespace TortoiseBots

#define T4_CAT2(a, b) a##b
#define T4_CAT(a, b) T4_CAT2(a, b)
// The report alone (the line, no lock).
#define T4_REPORT(site) \
    do { if (::TortoiseBots::T4::ReportingPhase()) ::TortoiseBots::T4::ReportUnsafe(site); } while (0)
// T4s S-b 3 (fail closed): a site that is unsafe on a worker thread (a synchronous DB call, an insert or erase in
// m_bots or DungeonRuns, a guild or mail write) logs as before and, in the phase, holds the phase lock to the end of
// the enclosing scope, so no two runners are at such sites at once. Off the phase it locks nothing. A declaration:
// never the lone body of an unbraced if, else or loop, never ahead of a later case label in the same braces (none at
// the 2026-12-18 sites). Under it only module locks are taken, and nothing waits. The rule (wow's review): no T4_GUARD,
// T4_GUARD_SERIAL or T4_SERIAL site may be reached while holding a module mutex; the phase lock stays outermost.
#define T4_GUARD(site) \
    T4_REPORT(site); std::unique_lock<std::recursive_mutex> T4_CAT(t4Guard_, __LINE__) = \
        ::TortoiseBots::T4::SerialInPhase()
// Another map's (or copy's) player in the turn: its pointer is not the turn's to read on a worker thread. Report only:
// that player's own runner changes it without the phase lock, so a lock here would not make the read safe.
#define T4_GUARD_PLAYER(site, player) \
    do { if (::TortoiseBots::T4::ReportingPhase() && (player)) \
        ::TortoiseBots::T4::ReportOtherPlayer(site, (player)->GetGUIDLow(), (player)->GetMapId(), (player)->GetInstanceId(), \
            (player)->GetPositionX(), (player)->GetPositionY()); } while (0)
// T4.2: a shared mutator a turn can reach (T4.0b's list): reported like T4_GUARD, and in the phase it holds the one
// process-wide phase lock to the end of the enclosing scope, so two runners never write the same registry at once.
// Recursive: RemoveBot and the master calls reach the lease manager under it. Off the phase it locks nothing.
#define T4_GUARD_SERIAL(site)     T4_REPORT(site);     std::unique_lock<std::recursive_mutex> T4_CAT(t4Serial_, __LINE__) = ::TortoiseBots::T4::SerialInPhase()
// The same lock with no line: a shared registry's reader (wow's review: a find during another runner's insert is
// undefined behaviour, not just stale).
#define T4_SERIAL()     std::unique_lock<std::recursive_mutex> T4_CAT(t4Serial_, __LINE__) = ::TortoiseBots::T4::SerialInPhase()
// T5-W W1: a site unsafe only between world turns (the gaps W0 listed: a yell, buildPath's write, m_hired's writes):
// reports in a world turn under the flag ("T5 unsafe: <site> ..."), nothing in a dungeon turn or off the flag.
#define T5_GUARD(site) \
    do { if (::TortoiseBots::T4::ReportingPhase() && ::TortoiseBots::T4::PhaseBot().tier) \
        ::TortoiseBots::T4::ReportUnsafe(site); } while (0)
// The same for a write to another bot's state (its chat-command queue): reports when guidLow is not the turn's bot.
#define T5_GUARD_OTHER_BOT(site, otherGuidLow) \
    do { if (::TortoiseBots::T4::ReportingPhase() && ::TortoiseBots::T4::PhaseBot().tier && \
        (otherGuidLow) != ::TortoiseBots::T4::PhaseBot().guidLow) ::TortoiseBots::T4::ReportUnsafe(site); } while (0)
// T5-W W2 (race-hunt 9), the thread-role check of a "T4: world-thread" static (T4 rule E: safe only while no bot turn
// reaches it): reports "world-thread-only static reached in a turn: <file>:<line>" when a turn under the flag (a dungeon
// turn of T4's phase, or a world turn, observe-only included) reaches it, so a caller moved into a turn shows at once.
// At ParallelWorldTurns 1 the world turns are serial (observe only): a line there is a caller mode 2 would race, not a
// race now. tools/test_t4_static_rule.py checks every marker carries one. Not at T4Sites, the report path itself.
#define T4_STR2(a) #a
#define T4_STR(a) T4_STR2(a)
#define T4_WORLD_THREAD_ONLY(file) \
    do { if (::TortoiseBots::T4::ReportingPhase()) \
        ::TortoiseBots::T4::ReportUnsafe("world-thread-only static reached in a turn: " file ":" T4_STR(__LINE__)); } \
    while (0)
// Before a function-local static: reports when the first pass through it (its lazy build) is in the phase.
#define T4_STATIC_INIT(site) \
    static bool const T4_CAT(t4StaticInit_, __LINE__) = ::TortoiseBots::T4::NoteStaticInit(site); \
    (void)T4_CAT(t4StaticInit_, __LINE__)
