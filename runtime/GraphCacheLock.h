#pragma once

// Move plan on the think pool, before step 3 (vault task "Bot module - move plan on think pool"): the travel graph's
// caches (TravelNode::paths, links, routes) are written by route searches. Step 3 runs move plans on pool threads
// while the world and map threads keep searching, so the caches need a rule:
//  - Owner threads (world, map, anything not in a PoolScope) write under a short exclusive WriteLock: the insert or
//    the store only, never a navmesh call or a cost walk.
//  - Pool jobs never write a shared cache. They read under ReadHold (shared) and keep the paths they build in a
//    job-local scratch (TravelNode.cpp), which ends with the job. Nothing is merged back.
//  - A pool read hold is cut short for writers: Pause drops it around a navmesh call, Breathe drops it when a writer
//    waits (the route A*), and a new hold waits while a writer waits. That keeps the owner's wait short (BOTPROF
//    graphcache waitMaxUs=; acceptance: under 1 ms in the A/B).
//  - routes (the "any route at all" set) is filled once per node by whoever asks first, pool or owner, under its own
//    leaf lock (RoutesLock): nothing else is taken while it is held, and a fill is inserts only (the node map is
//    walked before it).
//  - paths and links are unordered_maps: an owner's insert can rehash and void a reader's iterators. So no Breathe or
//    Pause inside a GetLinks()/GetPaths() loop, also not through a call made from one (hasRouteTo, getNodeMap).
//  - A pool job reads the shared caches only inside a ReadHold (getFullPathPlan takes it). A pool read found
//    without one counts in unheldReads (BOTPROF graphcache): it must stay 0.
// With AiPlayerbot.AsyncMovePlan 0 no thread is ever in a PoolScope: ReadHold, Pause and Breathe do nothing, and a
// write takes an uncontended try_lock.
//
// Pure header (std only) so tools/test_graph_cache_lock.cpp can run it without the game.

#include <atomic>
#include <chrono>
#include <cstdint>
#include <shared_mutex>
#include <thread>

namespace TortoiseBots
{
namespace GraphCache
{
// Since the last BOTPROF graphcache line (read and reset there).
struct Stats
{
    std::atomic<std::uint64_t> writes{0};       // WriteLocks taken
    std::atomic<std::uint64_t> contended{0};    // of those, the ones that had to wait
    std::atomic<std::uint64_t> waitUs{0};       // their total wait
    std::atomic<std::uint64_t> waitMaxUs{0};    // their longest wait
    std::atomic<std::uint64_t> waitSlow{0};     // of those, the ones over 1 ms
    std::atomic<std::uint64_t> poolRefused{0};  // cache writes a pool job asked for and did not get
    std::atomic<std::uint64_t> scratchPaths{0}; // paths a pool job built into its scratch
    std::atomic<std::uint64_t> holds{0};        // pool read holds (each stretch between Pause/Breathe counts)
    std::atomic<std::uint64_t> holdMaxUs{0};    // the longest of them
    std::atomic<std::uint64_t> holdWaitMaxUs{0}; // the longest wait to take a pool hold (it yields to writers)
    std::atomic<std::uint64_t> holdWaitSlow{0}; // pool holds that waited over 1 ms
    std::atomic<std::uint64_t> unheldReads{0};  // pool reads of the shared caches with no ReadHold (must stay 0)
    std::atomic<std::uint64_t> manageCalls{0};  // TravelNodeMap::manageNodes calls (graph upkeep from a bot turn)
    std::atomic<std::uint64_t> manageMisses{0}; // of those, skipped: m_nMapMtx busy (try_lock failed)
    std::atomic<std::uint64_t> breathes{0};     // holds dropped for a waiting writer
    std::atomic<std::uint64_t> routeFills{0};   // routes sets filled
    std::atomic<std::uint64_t> routeContended{0}; // RoutesLocks that had to wait
    std::atomic<std::uint64_t> routeWaitMaxUs{0}; // their longest wait

    static void Max(std::atomic<std::uint64_t>& slot, std::uint64_t value)
    {
        std::uint64_t seen = slot.load(std::memory_order_relaxed);
        while (value > seen && !slot.compare_exchange_weak(seen, value, std::memory_order_relaxed))
        {
        }
    }
};
inline Stats& GetStats()
{
    static Stats stats; // T4: locked (atomics; a magic static, no body)
    return stats;
}

inline std::shared_mutex& Mutex()
{
    static std::shared_mutex mutex; // T4: locked (it is the lock; a magic static, no body)
    return mutex;
}

inline std::shared_mutex& RoutesMutex()
{
    static std::shared_mutex mutex; // T4: locked (it is the lock; a magic static, no body)
    return mutex;
}

// Owner threads waiting in WriteLock. New pool holds wait while this is above 0, and Breathe gives way to it.
inline std::atomic<int>& WritersWaiting()
{
    static std::atomic<int> waiting{0}; // T4: locked (atomic; a magic static, no body)
    return waiting;
}

struct ThreadState
{
    int pool = 0;                    // PoolScope depth
    int readDepth = 0;               // ReadHold depth
    int writeDepth = 0;              // WriteLock depth (a nested WriteLock does not lock again)
    bool held = false;               // this thread holds the mutex shared now
    std::uint64_t holdStartUs = 0;
    std::uint32_t generation = 0;    // bumped by each outermost PoolScope and ReadHold: an older scratch is stale
    std::uint32_t breatheTick = 0;
    std::uint32_t scratchBuilt = 0; // paths this thread built into a pool scratch (AsyncMovePlan counts them per plan)
};
inline ThreadState& Tls()
{
    thread_local ThreadState state; // T4: thread-local
    return state;
}

inline std::uint64_t NowUs()
{
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

inline bool InPool() { return Tls().pool > 0; }
inline bool ReadHeld() { return Tls().held; }
constexpr std::uint64_t kSlowWaitUs = 1000;
inline std::uint32_t PoolGeneration() { return Tls().generation; }

namespace detail
{
inline void AcquireShared()
{
    ThreadState& tls = Tls();
    std::uint64_t const start = NowUs();
    while (WritersWaiting().load(std::memory_order_acquire) > 0)
        std::this_thread::yield();
    Mutex().lock_shared();
    tls.held = true;
    tls.holdStartUs = NowUs();
    std::uint64_t const waited = tls.holdStartUs - start;
    Stats& stats = GetStats();
    Stats::Max(stats.holdWaitMaxUs, waited);
    if (waited > kSlowWaitUs)
        stats.holdWaitSlow.fetch_add(1, std::memory_order_relaxed);
}
inline void ReleaseShared()
{
    ThreadState& tls = Tls();
    std::uint64_t const held = NowUs() - tls.holdStartUs;
    tls.held = false;
    Mutex().unlock_shared();
    Stats& stats = GetStats();
    stats.holds.fetch_add(1, std::memory_order_relaxed);
    Stats::Max(stats.holdMaxUs, held);
}
}

// A pool read of a shared cache (paths, links): counts it when the job holds no ReadHold.
inline void NoteRead()
{
    ThreadState const& tls = Tls();
    if (tls.pool > 0 && !tls.held)
        GetStats().unheldReads.fetch_add(1, std::memory_order_relaxed);
}

// A pool job (step 3) runs inside one. Leaving the outermost one makes the job's scratch stale.
class PoolScope
{
public:
    PoolScope()
    {
        ThreadState& tls = Tls();
        if (!tls.pool++)
            ++tls.generation;
    }
    ~PoolScope()
    {
        ThreadState& tls = Tls();
        if (!--tls.pool)
            ++tls.generation;
    }
    PoolScope(PoolScope const&) = delete;
    PoolScope& operator=(PoolScope const&) = delete;
};

// Shared read of the caches by a pool job. Off the pool: nothing. Nests. The outermost one starts a new scratch: between
// two holds the job holds no graph lock (m_nMapMtx neither), so a node may be freed and its address reused.
class ReadHold
{
public:
    ReadHold() : m_active(InPool())
    {
        if (m_active && !Tls().readDepth++)
        {
            ++Tls().generation;
            detail::AcquireShared();
        }
    }
    ~ReadHold()
    {
        if (!m_active)
            return;
        ThreadState& tls = Tls();
        if (!--tls.readDepth && tls.held)
            detail::ReleaseShared();
    }
    ReadHold(ReadHold const&) = delete;
    ReadHold& operator=(ReadHold const&) = delete;

private:
    bool m_active;
};

// Drops this thread's read hold for the scope (a navmesh call) and takes it again after. Not held, or nested inside
// another Pause: nothing. The caller holds no iterator into a graph container across it.
class Pause
{
public:
    Pause() : m_released(Tls().held)
    {
        if (m_released)
            detail::ReleaseShared();
    }
    ~Pause()
    {
        if (m_released)
            detail::AcquireShared();
    }
    Pause(Pause const&) = delete;
    Pause& operator=(Pause const&) = delete;

private:
    bool m_released;
};

// Called at a loop top where no graph iterator is live (the route A*): every `every` calls, if a writer waits, the
// read hold is dropped and taken again after it. Not held: nothing.
inline void Breathe(std::uint32_t every = 64)
{
    ThreadState& tls = Tls();
    if (!tls.held || ++tls.breatheTick % every)
        return;
    if (WritersWaiting().load(std::memory_order_acquire) <= 0)
        return;
    detail::ReleaseShared();
    GetStats().breathes.fetch_add(1, std::memory_order_relaxed);
    detail::AcquireShared();
}

// Exclusive write of the caches by an owner thread: hold it for the store only. Reentrant on one thread. A thread
// that holds a read hold (a pool job: callers refuse first) never waits on itself: it gets no lock (locked() false).
class WriteLock
{
public:
    WriteLock()
    {
        ThreadState& tls = Tls();
        if (tls.held)
        {
            GetStats().poolRefused.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        if (tls.writeDepth++)
        {
            m_nested = true;
            return;
        }
        Stats& stats = GetStats();
        stats.writes.fetch_add(1, std::memory_order_relaxed);
        if (!Mutex().try_lock())
        {
            stats.contended.fetch_add(1, std::memory_order_relaxed);
            std::uint64_t const start = NowUs();
            WritersWaiting().fetch_add(1, std::memory_order_acq_rel);
            Mutex().lock();
            WritersWaiting().fetch_sub(1, std::memory_order_acq_rel);
            std::uint64_t const waited = NowUs() - start;
            stats.waitUs.fetch_add(waited, std::memory_order_relaxed);
            Stats::Max(stats.waitMaxUs, waited);
            if (waited > kSlowWaitUs)
                stats.waitSlow.fetch_add(1, std::memory_order_relaxed);
        }
        m_locked = true;
    }
    ~WriteLock()
    {
        if (m_locked)
        {
            Mutex().unlock();
            --Tls().writeDepth;
        }
        else if (m_nested)
            --Tls().writeDepth;
    }
    bool locked() const { return m_locked || m_nested; }
    WriteLock(WriteLock const&) = delete;
    WriteLock& operator=(WriteLock const&) = delete;

private:
    bool m_locked = false;
    bool m_nested = false;
};

// The leaf lock of TravelNode::routes, shared to read, exclusive to fill or clear. Any thread, pool or not.
class RoutesLock
{
public:
    explicit RoutesLock(bool exclusive) : m_exclusive(exclusive)
    {
        std::shared_mutex& mutex = RoutesMutex();
        if (m_exclusive ? mutex.try_lock() : mutex.try_lock_shared())
            return;
        Stats& stats = GetStats();
        stats.routeContended.fetch_add(1, std::memory_order_relaxed);
        std::uint64_t const start = NowUs();
        if (m_exclusive)
            mutex.lock();
        else
            mutex.lock_shared();
        Stats::Max(stats.routeWaitMaxUs, NowUs() - start);
    }
    ~RoutesLock()
    {
        if (m_exclusive)
            RoutesMutex().unlock();
        else
            RoutesMutex().unlock_shared();
    }
    RoutesLock(RoutesLock const&) = delete;
    RoutesLock& operator=(RoutesLock const&) = delete;

private:
    bool m_exclusive;
};
}
}
