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
// The turn's note is per thread (T4.2 safe); the rate limit is one atomic per kind.
//
#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>

namespace ai
{
namespace slowturn
{
constexpr std::uint64_t kSlowTurnUs = 50000; // 200000 before R134c: T4 batch outliers of 118-254 ms had no line
constexpr std::uint64_t kSlowTurnAlwaysUs = 150000; // at or over this, no rate limit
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
