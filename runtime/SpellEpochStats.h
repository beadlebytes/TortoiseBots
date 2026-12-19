#pragma once
// C1's counters (ai/playerbot/strategy/actions/SpellSignature.h): spell actions that read their spell again because
// the bot's spell facts changed, and of those, ones whose spell id was 0 (unknown at creation, never possible) and
// now resolves. Any thread (bot turns run on the T4 runners); the "BOTPERF host" line takes the window.
#include <atomic>
#include <cstdint>

namespace TortoiseBots {
namespace SpellEpoch {

inline std::atomic<uint64_t>& Refreshes()
{
    static std::atomic<uint64_t> n{0};
    return n;
}

inline std::atomic<uint64_t>& IdZeroResolved()
{
    static std::atomic<uint64_t> n{0};
    return n;
}

struct Window
{
    uint64_t refreshes = 0;
    uint64_t idZero = 0;
};

inline Window TakeWindow()
{
    Window w;
    w.refreshes = Refreshes().exchange(0, std::memory_order_relaxed);
    w.idZero = IdZeroResolved().exchange(0, std::memory_order_relaxed);
    return w;
}

} // namespace SpellEpoch
} // namespace TortoiseBots
