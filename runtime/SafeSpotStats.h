#pragma once
// The safe-distance search's cost (WaitForAttackKeepSafeDistanceAction::GetBestPoint; planner 2026-12-18, R134
// 21:55: "slow turn: Voidheart map 36 instance 890: 246 ms, slowest action wait for attack keep safe distance
// 244 ms"). Any thread (bot turns run on the T4 runners); the "BOTPERF host" line takes the window (TakeWindow).
#include <atomic>
#include <cstdint>

namespace TortoiseBots {
namespace SafeSpot {

inline std::atomic<uint64_t>& SearchMaxUs()
{
    static std::atomic<uint64_t> us{0};
    return us;
}

inline std::atomic<uint64_t>& NoneFound()
{
    static std::atomic<uint64_t> n{0};
    return n;
}

inline void NoteSearch(uint64_t us, bool found)
{
    uint64_t seen = SearchMaxUs().load(std::memory_order_relaxed);
    while (us > seen && !SearchMaxUs().compare_exchange_weak(seen, us, std::memory_order_relaxed))
    {
    }
    if (!found)
        NoneFound().fetch_add(1, std::memory_order_relaxed);
}

struct Window
{
    uint64_t searchMaxUs = 0;
    uint64_t none = 0;
};

inline Window TakeWindow()
{
    Window w;
    w.searchMaxUs = SearchMaxUs().exchange(0, std::memory_order_relaxed);
    w.none = NoneFound().exchange(0, std::memory_order_relaxed);
    return w;
}

} // namespace SafeSpot
} // namespace TortoiseBots
