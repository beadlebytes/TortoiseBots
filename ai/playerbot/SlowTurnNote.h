#pragma once
//
// Slow turn lines (T4c, R113 BOTPROF): the profile says a turn took 639 ms and an end walk
// 261 ms, never which bot, action or walk. One line per kind and second at most names them:
//   "slow turn: <bot> ...": a top-level Engine::DoNextAction over kSlowTurnUs, with the
//   slowest action it executed and the route end walks inside it;
//   "slow end walk: <bot> ...": one route end walk (TravelNodeMap) over kSlowEndWalkUs.
// No setting: two clock reads a turn and per executed action, and the lines are rare.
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
