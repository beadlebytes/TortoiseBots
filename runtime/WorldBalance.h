#pragma once
// Continent balance (planner, 2026-12-19; R136 at 2000 world bots: map 0 had 1385 bots at 135 ms of work, map 1 had
// 615 at 48 ms and waited ~90 ms a tick for map 0). With AiPlayerbot.WorldBalance = 1 the pool's level-fitting
// teleport picker (BotManager PickLevelFittingPoint: the login scatter, the misplaced-bot rescue and the level-zone
// teleport) chooses the continent first, weighted against its share of the world bots, then a point there: a pick goes
// to Kalimdor with probability ek / (ek + kal). Only among points that already fit the bot (level, side, no enemy home,
// no guarded hostile town); a continent with no fitting point is not chosen. Existing bots are never moved for it.
// "worldBalance ek=<n> kal=<n> picks ek=<n> kal=<n> single=<n>" once a minute (single: a pick with fitting points on
// one continent only). Plain C++ (tools/test_world_balance.cpp).

#include <atomic>
#include <cstdint>
#include <string>

namespace TortoiseBots {
namespace WorldBalance {

constexpr uint32_t kEasternKingdoms = 0;
constexpr uint32_t kKalimdor = 1;

// The continent a pick should take: Kalimdor with probability ek / (ek + kal), else the Eastern Kingdoms; even when
// both are empty. roll in [0, 1).
inline uint32_t PreferredMap(uint32_t ek, uint32_t kal, double roll)
{
    double const pKal = (ek + kal) ? static_cast<double>(ek) / static_cast<double>(ek + kal) : 0.5;
    return roll < pKal ? kKalimdor : kEasternKingdoms;
}

// The world bots per continent (the pool scan's count, world thread) and the window's picks (any thread).
struct State
{
    std::atomic<uint32_t> ek{0}, kal{0};
    std::atomic<uint32_t> picksEk{0}, picksKal{0}, single{0};
};

inline State& TheState()
{
    static State state;  // T4: locked (atomics only)
    return state;
}

inline void SetCounts(uint32_t ek, uint32_t kal)
{
    TheState().ek.store(ek, std::memory_order_relaxed);
    TheState().kal.store(kal, std::memory_order_relaxed);
}

inline void NotePick(uint32_t mapId, bool single)
{
    State& s = TheState();
    if (single)
        s.single.fetch_add(1, std::memory_order_relaxed);
    else if (mapId == kKalimdor)
        s.picksKal.fetch_add(1, std::memory_order_relaxed);
    else
        s.picksEk.fetch_add(1, std::memory_order_relaxed);
}

// "worldBalance ek=<n> kal=<n> picks ek=<n> kal=<n> single=<n>"; the picks reset.
inline std::string TakeLine()
{
    State& s = TheState();
    return "worldBalance ek=" + std::to_string(s.ek.load(std::memory_order_relaxed)) +
        " kal=" + std::to_string(s.kal.load(std::memory_order_relaxed)) +
        " picks ek=" + std::to_string(s.picksEk.exchange(0, std::memory_order_relaxed)) +
        " kal=" + std::to_string(s.picksKal.exchange(0, std::memory_order_relaxed)) +
        " single=" + std::to_string(s.single.exchange(0, std::memory_order_relaxed));
}

} // namespace WorldBalance
} // namespace TortoiseBots
