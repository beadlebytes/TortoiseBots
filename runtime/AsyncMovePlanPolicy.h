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
//   Otherwise it is dropped and planned in the turn as before (stale).
// - Also dropped: a plan still not done kMaxWaitUs after the launch (timeout), a finished one older than
//   kMaxReadyAgeUs (expired), one the bot can no longer follow because it died or revived, or the hearthstone or
//   class teleport on the route is not usable any more (changed), and one the pool dropped at shutdown (broken).
// - The two limits differ because a plan is done in milliseconds but the bot looks at it on its next turn, and with
//   3000 bots and nobody online those turns came 6.5 to 12 s late on average, 26 s at most (R160, 2026-12-21).

#include <atomic>
#include <cmath>
#include <cstdint>

namespace ai
{
namespace asyncplan
{
    constexpr float kStartToleranceYd = 10.0f;
    constexpr float kEndMinToleranceYd = 5.0f;
    constexpr uint64_t kMaxWaitUs = 3000000; // 3 s, not done: a plan runs in milliseconds; past this it only waited in the queue
    constexpr uint64_t kMaxReadyAgeUs = 60000000; // 60 s, done: above the latest turns seen (26 s late on a 10 s delay)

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
        TimedOut, // still not done after kMaxWaitUs
        Expired,  // done, but the bot came back to it more than kMaxReadyAgeUs after the launch
    };

    inline uint64_t AgeUs(uint64_t launchedUs, uint64_t nowUs)
    {
        return nowUs > launchedUs ? nowUs - launchedUs : 0;
    }

    inline PollVerdict Poll(bool ready, uint64_t launchedUs, uint64_t nowUs)
    {
        uint64_t const age = AgeUs(launchedUs, nowUs);
        if (ready)
            return age > kMaxReadyAgeUs ? PollVerdict::Expired : PollVerdict::Ready;
        return age > kMaxWaitUs ? PollVerdict::TimedOut : PollVerdict::Pending;
    }

    // AiPlayerbot.AsyncMovePlanRelaunch, set by the host adapter at start and on .reload config: how many times in
    // a row a missed plan (stale, late, expired, changed) is asked of the pool again before the turn plans it itself.
    // 0 = the turn plans it at the first miss.
    inline std::atomic<uint32_t>& RelaunchMax()
    {
        static std::atomic<uint32_t> value{0}; // T4: atomics only
        return value;
    }

    // AiPlayerbot.AsyncMovePlanWaitMs, set by the host adapter at start and on .reload config: the wait after a travel
    // move's turn that ended without a route (the plan is on the pool, or the turn deadline cut the search). That turn
    // reports done, and the engine then waits the action's duration, which is still the last move's: seconds.
    // 0 = that old wait.
    inline std::atomic<uint32_t>& WaitMs()
    {
        static std::atomic<uint32_t> value{0}; // T4: atomics only
        return value;
    }

    // Pure: may this turn ask for the wait? Only a travel move (YieldScope) ends such a turn as done; any other move
    // that meets a plan still out has failed.
    inline bool SetsWait(uint32_t waitMs, bool inYieldScope)
    {
        return waitMs != 0 && inYieldScope;
    }

    // Pure: the wait the bot gets. Under reactMs it would become ten times reactMs (YieldAIInternalThread out of
    // combat); over maxMs, the longest wait of an ordinary move, it would only be a typing mistake.
    inline uint32_t BoundWait(uint32_t waitMs, uint32_t reactMs, uint32_t maxMs)
    {
        uint32_t const capped = waitMs < maxMs ? waitMs : maxMs;
        return capped > reactMs ? capped : reactMs;
    }

    // The wait the action now running on this thread asks for, 0 = none. For this turn only: MoveTo2 asks, the engine
    // clears it before an action runs and takes it right after. The action's own duration stays as it was, so a later
    // turn that ends as done without a move (a hearthstone cast, a reclaim delay) waits as before.
    inline uint32_t& TurnWaitMs()
    {
        static thread_local uint32_t waitMs = 0;
        return waitMs;
    }

    inline uint32_t TakeTurnWaitMs()
    {
        uint32_t const waitMs = TurnWaitMs();
        TurnWaitMs() = 0;
        return waitMs;
    }

    // Pure: misses = plans missed in a row before this one, also when the goal changed in between, so a bot whose
    // goal keeps changing does not wait for the pool without end.
    inline bool MayRelaunch(uint32_t relaunchMax, uint32_t misses)
    {
        return misses < relaunchMax;
    }

    // The BOTTHINK movePlan line's counters (any thread adds; the world thread reads and resets).
    struct Stats
    {
        std::atomic<uint64_t> launched{0};     // plans handed to the pool
        std::atomic<uint64_t> installed{0};    // finished plans the move used
        std::atomic<uint64_t> pendingTurns{0}; // turns a bot stood waiting for its plan
        std::atomic<uint64_t> stale{0};        // finished plans dropped (bot moved, or the move changed)
        std::atomic<uint64_t> refused{0};      // the pool refused the job (queue full): planned in the turn
        std::atomic<uint64_t> timeout{0};      // still not done after kMaxWaitUs: dropped, planned in the turn
        std::atomic<uint64_t> broken{0};       // the pool dropped the job (shutdown): planned in the turn
        std::atomic<uint64_t> waitTurnsMax{0}; // most turns one installed plan was waited for
        std::atomic<uint64_t> runUsMax{0};     // longest plan on a worker, microseconds
        std::atomic<uint64_t> scratchPaths{0}; // paths the installed plans built into their pool scratch
        std::atomic<uint64_t> scratchMax{0};   // most scratch paths in one installed plan
        std::atomic<uint64_t> expired{0};      // done but older than kMaxReadyAgeUs: dropped, planned in the turn
        std::atomic<uint64_t> changed{0};      // done but the bot can no longer follow it: dropped, planned in the turn
        std::atomic<uint64_t> relaunched{0};   // missed plans asked of the pool again (AsyncMovePlanRelaunch)
        std::atomic<uint64_t> gaveUp{0};       // missed plans past that limit: planned in the turn
        std::atomic<uint64_t> waitSet{0};      // turns without a route that waited AsyncMovePlanWaitMs
        std::atomic<uint64_t> flagLeft{0};     // "no route yet" flags nobody took, cleared by the next move
        // Launch to the bot's first look at the plan, whatever that look decided (its next travel move).
        std::atomic<uint64_t> looks{0};
        std::atomic<uint64_t> lookAgeUsSum{0};
        std::atomic<uint64_t> lookAgeUsMax{0};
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

    inline void NoteFirstLook(Stats& s, uint64_t ageUs)
    {
        s.looks.fetch_add(1, std::memory_order_relaxed);
        s.lookAgeUsSum.fetch_add(ageUs, std::memory_order_relaxed);
        RaiseMax(s.lookAgeUsMax, ageUs);
    }

    struct StatsTaken
    {
        uint64_t launched = 0, installed = 0, pendingTurns = 0, stale = 0, refused = 0, timeout = 0, broken = 0,
            waitTurnsMax = 0, runUsMax = 0, scratchPaths = 0, scratchMax = 0,
            expired = 0, changed = 0, looks = 0, lookAgeUsSum = 0, lookAgeUsMax = 0,
            relaunched = 0, gaveUp = 0, waitSet = 0, flagLeft = 0;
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
        t.expired = s.expired.exchange(0, std::memory_order_relaxed);
        t.changed = s.changed.exchange(0, std::memory_order_relaxed);
        t.looks = s.looks.exchange(0, std::memory_order_relaxed);
        t.lookAgeUsSum = s.lookAgeUsSum.exchange(0, std::memory_order_relaxed);
        t.lookAgeUsMax = s.lookAgeUsMax.exchange(0, std::memory_order_relaxed);
        t.relaunched = s.relaunched.exchange(0, std::memory_order_relaxed);
        t.gaveUp = s.gaveUp.exchange(0, std::memory_order_relaxed);
        t.waitSet = s.waitSet.exchange(0, std::memory_order_relaxed);
        t.flagLeft = s.flagLeft.exchange(0, std::memory_order_relaxed);
        return t;
    }
} // namespace asyncplan
} // namespace ai
