#pragma once

// AiPlayerbot.AsyncMovePlan (move plan on the think pool, step 3): the rules a move follows when its long
// route is planned on a think pool worker instead of in the bot's own turn. Pure: plain std, no core types,
// so tools/test_async_move_plan.cpp exercises it on its own. The glue is in MovementActions.cpp
// (AsyncMovePlanStep); the BOTTHINK movePlan line in BotManager.cpp reads and resets the counters.
//
// - Launch only when the setting is 1, inside a travel move's YieldScope (a capped pool turn's move, not a
//   combat or follow move), for the bot itself, with a snapshot it can take (grounded, no transport), the think
//   pool's terrain preloaded (TerrainSafe), and both ends on Eastern Kingdoms (0) or Kalimdor (1).
// - While the plan runs the bot stands still that turn (the move returns with the move-abort flag, as the turn
//   deadline does), and asks again next turn.
// - A finished plan is used only if the bot is still within kStartToleranceYd of where it was planned from, on the
//   same map, and the move still goes to within max(kEndMinToleranceYd, 10% of the move) of the planned end.
//   Otherwise it is dropped and planned in the turn as before (stale). So is a plan older than kMaxWaitUs,
//   finished or not (timeout: a finished plan the bot comes back to later was made from an old snapshot, e.g. a
//   hearthstone now on cooldown), and one the pool dropped at shutdown (broken).

#include <atomic>
#include <cmath>
#include <cstdint>

namespace ai
{
namespace asyncplan
{
    constexpr float kStartToleranceYd = 10.0f;
    constexpr float kEndMinToleranceYd = 5.0f;
    constexpr uint64_t kMaxWaitUs = 3000000; // 3 s: a plan runs in milliseconds; past this it only waited in the queue

    inline bool MapEligible(uint32_t mapId)
    {
        return mapId == 0 || mapId == 1;
    }

    inline bool ShouldLaunch(int mode, bool inYieldScope, bool moverIsBot, bool snapshotWanted, bool terrainSafe,
        uint32_t startMap, uint32_t endMap)
    {
        return mode == 1 && inYieldScope && moverIsBot && snapshotWanted && terrainSafe && MapEligible(startMap) &&
            MapEligible(endMap);
    }

    enum class InstallVerdict
    {
        Install,
        StaleMap,   // the bot is on another map than the plan's start
        StaleStart, // the bot moved more than kStartToleranceYd from the plan's start
        StaleEnd,   // the move now goes somewhere else
    };

    inline float Dist3(float ax, float ay, float az, float bx, float by, float bz)
    {
        float const dx = ax - bx, dy = ay - by, dz = az - bz;
        return std::sqrt(dx * dx + dy * dy + dz * dz);
    }

    // plan = where the plan started and ended; bot = where the bot is now; want = where the move goes now;
    // maxDistChange = 10% of the move now (ResolveMovePath's own "same destination" tolerance).
    inline InstallVerdict CheckInstall(uint32_t planMap, float sx, float sy, float sz, uint32_t planEndMap, float ex, float ey, float ez,
        uint32_t botMap, float bx, float by, float bz, uint32_t wantMap, float wx, float wy, float wz, float maxDistChange)
    {
        if (botMap != planMap)
            return InstallVerdict::StaleMap;
        if (Dist3(sx, sy, sz, bx, by, bz) > kStartToleranceYd)
            return InstallVerdict::StaleStart;
        float const endTolerance = maxDistChange > kEndMinToleranceYd ? maxDistChange : kEndMinToleranceYd;
        if (wantMap != planEndMap)
            return InstallVerdict::StaleEnd;
        if (Dist3(ex, ey, ez, wx, wy, wz) > endTolerance)
            return InstallVerdict::StaleEnd;
        return InstallVerdict::Install;
    }

    enum class PollVerdict
    {
        Pending,
        Ready,
        TimedOut,
    };

    // Age first: a plan older than kMaxWaitUs is dropped even when it is done (its snapshot is old).
    inline PollVerdict Poll(bool ready, uint64_t launchedUs, uint64_t nowUs)
    {
        if (nowUs > launchedUs && nowUs - launchedUs > kMaxWaitUs)
            return PollVerdict::TimedOut;
        if (ready)
            return PollVerdict::Ready;
        return PollVerdict::Pending;
    }

    // The BOTTHINK movePlan line's counters (any thread adds; the world thread reads and resets).
    struct Stats
    {
        std::atomic<uint64_t> launched{0};     // plans handed to the pool
        std::atomic<uint64_t> installed{0};    // finished plans the move used
        std::atomic<uint64_t> pendingTurns{0}; // turns a bot stood waiting for its plan
        std::atomic<uint64_t> stale{0};        // finished plans dropped (bot moved, or the move changed)
        std::atomic<uint64_t> refused{0};      // the pool refused the job (queue full): planned in the turn
        std::atomic<uint64_t> timeout{0};      // older than kMaxWaitUs (done or not): dropped, planned in the turn
        std::atomic<uint64_t> broken{0};       // the pool dropped the job (shutdown): planned in the turn
        std::atomic<uint64_t> waitTurnsMax{0}; // most turns one installed plan was waited for
        std::atomic<uint64_t> runUsMax{0};     // longest plan on a worker, microseconds
        std::atomic<uint64_t> scratchPaths{0}; // paths the installed plans built into their pool scratch
        std::atomic<uint64_t> scratchMax{0};   // most scratch paths in one installed plan
    };

    inline Stats& TheStats()
    {
        static Stats stats; // T4: atomics only
        return stats;
    }

    inline void RaiseMax(std::atomic<uint64_t>& slot, uint64_t value)
    {
        uint64_t current = slot.load(std::memory_order_relaxed);
        while (value > current && !slot.compare_exchange_weak(current, value, std::memory_order_relaxed))
        {
        }
    }

    struct StatsTaken
    {
        uint64_t launched = 0, installed = 0, pendingTurns = 0, stale = 0, refused = 0, timeout = 0, broken = 0,
            waitTurnsMax = 0, runUsMax = 0, scratchPaths = 0, scratchMax = 0;
    };

    inline StatsTaken TakeStats()
    {
        Stats& s = TheStats();
        StatsTaken t;
        t.launched = s.launched.exchange(0, std::memory_order_relaxed);
        t.installed = s.installed.exchange(0, std::memory_order_relaxed);
        t.pendingTurns = s.pendingTurns.exchange(0, std::memory_order_relaxed);
        t.stale = s.stale.exchange(0, std::memory_order_relaxed);
        t.refused = s.refused.exchange(0, std::memory_order_relaxed);
        t.timeout = s.timeout.exchange(0, std::memory_order_relaxed);
        t.broken = s.broken.exchange(0, std::memory_order_relaxed);
        t.waitTurnsMax = s.waitTurnsMax.exchange(0, std::memory_order_relaxed);
        t.runUsMax = s.runUsMax.exchange(0, std::memory_order_relaxed);
        t.scratchPaths = s.scratchPaths.exchange(0, std::memory_order_relaxed);
        t.scratchMax = s.scratchMax.exchange(0, std::memory_order_relaxed);
        return t;
    }
} // namespace asyncplan
} // namespace ai
