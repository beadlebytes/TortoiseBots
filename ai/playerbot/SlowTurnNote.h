#pragma once
//
// Slow turn lines (T4c, R113 BOTPROF): the profile says a turn took 639 ms and an end walk
// 261 ms, never which bot, action or walk. One line per kind and second at most names them:
//   "slow turn: <bot> ...": a top-level Engine::DoNextAction over kSlowTurnUs, with the
//   slowest action it executed and the route end walks inside it;
//   "slow end walk: <bot> ...": one route end walk (TravelNodeMap) over kSlowEndWalkUs.
// No setting: two clock reads a turn and per executed action, and the lines are rare.
// A turn of kSlowTurnAlwaysUs or more always gets its line (move plan step 1, 2026-12-21): the
// think-pool move plan is judged on those turns, so none may be lost to the one-a-second limit.
// The line splits the turn's route plans (TravelNodeMap::getFullPathPlan) into the direct try,
// the start walks, the node searches and the end walks; what the plans took beyond those four
// is picking nodes and building the path.
// A turn that ran MovementAction::Flee also gets that split: the mob list and pack set-up, the headings
// asked, sight, path checks, moves, the run to a group member, the lead trail, and how it ended. What the
// flee took beyond those is picking the member, ground heights and the idle mob check.
// A turn that tried to jump (JumpAction::Execute) gets that split: tries, the slowest one's kind, sight and path
// checks. What the jumps took beyond those is random points, ground heights and the jump itself.
// Every line ends with what the turn waited for (WaitPart, 2027-01-01): three turns of 407 to 677 ms had no part that
// explained them. The bot's short walk for want of a trip and its town spots get a part when they ran (WanderPart).
// The turn's note is per thread (T4.2 safe); the rate limit is one atomic per kind.
//
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>

namespace ai
{
namespace slowturn
{
constexpr std::uint64_t kSlowTurnUs = 50000; // 200000 before R134c: T4 batch outliers of 118-254 ms had no line
constexpr std::uint64_t kSlowTurnAlwaysUs = 100000; // at or over this, no rate limit (150000 before 2027-01-01)
constexpr std::uint64_t kSlowEndWalkUs = 50000;
constexpr std::uint64_t kLineGapUs = 1000000;

struct TurnNote
{
    std::uint32_t endWalks = 0;
    std::uint64_t endWalkUs = 0;
    std::uint64_t endWalkMaxUs = 0;
    std::string slowAction; // copied on a new maximum: an action may reset the context it lives in
    std::uint64_t slowActionUs = 0;
    std::uint32_t depth = 0; // top-level turns open (a second engine's turn inside an action keeps the note)
    // Route plan split (getFullPathPlan and the route search it runs).
    std::uint32_t routePlans = 0;
    std::uint64_t routeUs = 0;
    std::uint32_t routeDepth = 0; // a plan inside a plan counts once
    std::uint32_t directTries = 0;
    std::uint64_t directUs = 0;
    std::uint32_t startWalks = 0;
    std::uint64_t startWalkUs = 0;
    std::uint32_t nodeSearches = 0;
    std::uint64_t nodeSearchUs = 0;
    // Flee split (MovementAction::Flee and FleeStepAway).
    std::uint32_t flees = 0;
    std::uint64_t fleeUs = 0;
    std::uint32_t fleeSetups = 0;
    std::uint64_t fleeSetupUs = 0;
    std::uint32_t fleeHeadings = 0; // headings asked
    std::uint32_t fleeSkipped = 0;  // headings passed over from memory (no gain, or no way there)
    std::uint32_t fleeSights = 0;
    std::uint64_t fleeSightUs = 0;
    std::uint32_t fleePaths = 0;
    std::uint64_t fleePathUs = 0;
    std::uint32_t fleeMoves = 0;
    std::uint64_t fleeMoveUs = 0;
    std::uint32_t fleeMemberRuns = 0;
    std::uint64_t fleeMemberUs = 0;
    std::uint32_t fleeTrails = 0;
    std::uint64_t fleeTrailUs = 0;
    char const* fleeResult = "none"; // a literal: how the last flee of the turn ended
    // Jump split (JumpAction::Execute).
    std::uint32_t jumps = 0; // tries, whether or not the bot jumped
    std::uint64_t jumpUs = 0;
    std::uint64_t jumpMaxUs = 0;
    char const* jumpKind = "none"; // a literal: the slowest one's (JumpKind)
    std::uint32_t jumpSights = 0;
    std::uint64_t jumpSightUs = 0;
    std::uint32_t jumpPaths = 0;
    std::uint64_t jumpPathUs = 0;
    // The bot log files (PlayerbotAIConfig::log and logf): written, flushed, and the wait for their lock.
    std::uint32_t botLogs = 0;
    std::uint64_t botLogUs = 0;
    // WanderOnEmptyPick: its town spots (NearStayCityRoutine) and its short walk.
    std::uint32_t cityRoutines = 0;
    std::uint64_t cityUs = 0;
    std::uint32_t citySpots = 0; // spots looked at for a place to stand
    std::uint32_t wanders = 0;
    std::uint64_t wanderUs = 0;
    std::uint32_t wanderTries = 0; // places asked
};

// What the thread did during the turn, from the core's ThreadWaits.h, the module's own locks and the processor's count.
struct TurnWaits
{
    std::uint64_t turnUs = 0;
    std::int64_t ranUs = -1; // the processor worked on the turn this long; -1: not known
    std::uint32_t logs = 0;
    std::uint64_t logUs = 0;
    std::uint64_t moduleLockUs = 0;
    std::uint32_t tileLocks = 0;
    std::uint64_t tileLockUs = 0;
    std::uint32_t mapLoads = 0;
    std::uint64_t mapLoadUs = 0;
};

inline TurnNote& Current()
{
    thread_local TurnNote note;
    return note;
}

inline std::uint64_t NowUs()
{
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

// Adds the time from construction to destruction to one part of the turn's note.
class PartTimer
{
public:
    PartTimer(std::uint32_t& count, std::uint64_t& us) : m_count(count), m_us(us), m_startUs(NowUs()) {}
    ~PartTimer()
    {
        ++m_count;
        m_us += NowUs() - m_startUs;
    }
    PartTimer(PartTimer const&) = delete;
    PartTimer& operator=(PartTimer const&) = delete;
private:
    std::uint32_t& m_count;
    std::uint64_t& m_us;
    std::uint64_t m_startUs;
};

// One route plan: only the outermost one on the thread is counted.
class RoutePlanTimer
{
public:
    RoutePlanTimer() : m_note(Current()), m_outer(m_note.routeDepth++ == 0), m_startUs(m_outer ? NowUs() : 0) {}
    ~RoutePlanTimer()
    {
        --m_note.routeDepth;
        if (!m_outer)
            return;
        ++m_note.routePlans;
        m_note.routeUs += NowUs() - m_startUs;
    }
    RoutePlanTimer(RoutePlanTimer const&) = delete;
    RoutePlanTimer& operator=(RoutePlanTimer const&) = delete;
private:
    TurnNote& m_note;
    bool m_outer;
    std::uint64_t m_startUs;
};

// Pure: the kind of a jump from JumpAction's options ("show " and "position " taken off).
inline char const* JumpKind(std::string const& options, bool toPosition)
{
    if (toPosition)
        return "position";
    if (options == "r" || options == "random")
        return "random";
    for (char const* const kind : { "chase", "follow", "travel", "tome", "hop" })
        if (options == kind)
            return kind;
    return "plain"; // in place, forward or back, by command
}

// One try to jump, from construction to destruction.
class JumpTimer
{
public:
    explicit JumpTimer(char const* kind) : m_kind(kind), m_startUs(NowUs()) {}
    ~JumpTimer() { Note(Current(), m_kind, NowUs() - m_startUs); }
    JumpTimer(JumpTimer const&) = delete;
    JumpTimer& operator=(JumpTimer const&) = delete;
    static void Note(TurnNote& note, char const* kind, std::uint64_t us)
    {
        if (!note.jumps++ || us > note.jumpMaxUs)
        {
            note.jumpMaxUs = us;
            note.jumpKind = kind;
        }
        note.jumpUs += us;
    }
private:
    char const* m_kind;
    std::uint64_t m_startUs;
};

// Pure: the jump part of the line, empty when no jump was tried.
inline std::string JumpPart(TurnNote const& note)
{
    if (!note.jumps)
        return "";
    auto const ms = [](std::uint64_t us) { return static_cast<unsigned>(us / 1000); };
    char buf[224];
    std::snprintf(buf, sizeof(buf), ", jump %u (%u ms, slowest %s %u ms): sight %u (%u ms), path checks %u (%u ms)",
        note.jumps, ms(note.jumpUs), note.jumpKind, ms(note.jumpMaxUs), note.jumpSights, ms(note.jumpSightUs),
        note.jumpPaths, ms(note.jumpPathUs));
    return buf;
}

// Pure: the town spots and the short walk of the line, empty when neither ran.
inline std::string WanderPart(TurnNote const& note)
{
    if (!note.cityRoutines && !note.wanders)
        return "";
    char buf[128];
    std::snprintf(buf, sizeof(buf), ", town spots %u (%u ms), short walk %u tries (%u ms)",
        note.citySpots, static_cast<unsigned>(note.cityUs / 1000), note.wanderTries, static_cast<unsigned>(note.wanderUs / 1000));
    return buf;
}

// Pure: what the turn waited for. Always there, also when all is 0; "?" when the processor's count is not known.
inline std::string WaitPart(TurnNote const& note, TurnWaits const& waits)
{
    auto const ms = [](std::uint64_t us) { return static_cast<unsigned>(us / 1000); };
    char run[64] = ", ran ?, waited ?";
    if (waits.ranUs >= 0)
    {
        std::uint64_t const ran = static_cast<std::uint64_t>(waits.ranUs);
        std::snprintf(run, sizeof(run), ", ran %u ms, waited %u ms", ms(ran), ms(waits.turnUs > ran ? waits.turnUs - ran : 0));
    }
    char parts[224];
    std::snprintf(parts, sizeof(parts), ": server log %u (%u ms), bot log %u (%u ms), module locks (%u ms), "
        "map square lock %u (%u ms), map squares read %u (%u ms)",
        waits.logs, ms(waits.logUs), note.botLogs, ms(note.botLogUs), ms(waits.moduleLockUs), waits.tileLocks,
        ms(waits.tileLockUs), waits.mapLoads, ms(waits.mapLoadUs));
    return std::string(run) + parts;
}

// Pure: whether a finished top-level turn of turnUs gets a line, given whether the
// one-a-second limit would allow one now (lineDue is only asked under kSlowTurnAlwaysUs).
inline bool TurnLineWanted(std::uint64_t turnUs, bool lineDue)
{
    if (turnUs < kSlowTurnUs)
        return false;
    return turnUs >= kSlowTurnAlwaysUs || lineDue;
}

// True for the first line of a kind in kLineGapUs (one thread wins the race).
inline bool LineDue(std::atomic<std::uint64_t>& lastUs, std::uint64_t nowUs)
{
    std::uint64_t last = lastUs.load(std::memory_order_relaxed);
    if (last && nowUs - last < kLineGapUs)
        return false;
    return lastUs.compare_exchange_strong(last, nowUs, std::memory_order_relaxed);
}
} // namespace slowturn
} // namespace ai
