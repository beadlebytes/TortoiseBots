#pragma once
// Capacity rank 4 (global locks per turn): how long turns wait on the module's two global locks, the stored-values
// lock (PlayerbotRuntimeFacade.cpp, s_valuesMutex) and the AI registry's (PlayerbotAIStorage). A lock is tried first;
// only a failed try is timed and counted, so an uncontended lock costs what it did. "BOTPERF host" prints the window's
// waits and wait time (valuesWaits= valuesWaitUs= storageWaits= storageWaitUs=), the before/after measure.
#include <atomic>
#include <chrono>
#include <cstdint>

namespace TortoiseBots {
namespace LockWait {

// This thread's waits on the counted locks (Values, Storage), summed: the T4 phase reads it around a batch to name the
// slowest batch's own lock wait (the "T4 parallel:" line's lockWaitUs).
inline uint64_t& ThreadWaitUs()
{
    thread_local uint64_t us = 0;
    return us;
}

struct Stat
{
    std::atomic<uint64_t> waits{ 0 };  // acquisitions that found the lock held
    std::atomic<uint64_t> waitUs{ 0 }; // their total wait

    void Add(uint64_t us)
    {
        waits.fetch_add(1, std::memory_order_relaxed);
        waitUs.fetch_add(us, std::memory_order_relaxed);
        ThreadWaitUs() += us;
    }
};

inline Stat& Values()
{
    static Stat stat;
    return stat;
}

inline Stat& Storage()
{
    static Stat stat;
    return stat;
}

inline uint64_t NowUs()
{
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

// Exclusive: try, else time the wait.
template <class Mutex>
class Guard
{
public:
    Guard(Mutex& mutex, Stat& stat) : m_mutex(mutex)
    {
        if (m_mutex.try_lock())
            return;
        uint64_t const startUs = NowUs();
        m_mutex.lock();
        stat.Add(NowUs() - startUs);
    }
    ~Guard() { m_mutex.unlock(); }
    Guard(Guard const&) = delete;
    Guard& operator=(Guard const&) = delete;

private:
    Mutex& m_mutex;
};

// Shared (a std::shared_mutex's readers): try, else time the wait.
template <class Mutex>
class SharedGuard
{
public:
    SharedGuard(Mutex& mutex, Stat& stat) : m_mutex(mutex)
    {
        if (m_mutex.try_lock_shared())
            return;
        uint64_t const startUs = NowUs();
        m_mutex.lock_shared();
        stat.Add(NowUs() - startUs);
    }
    ~SharedGuard() { m_mutex.unlock_shared(); }
    SharedGuard(SharedGuard const&) = delete;
    SharedGuard& operator=(SharedGuard const&) = delete;

private:
    Mutex& m_mutex;
};

// The counts since the last call (world thread: the BOTPERF host line), as " valuesWaits=.. storageWaitUs=..".
struct Snapshot
{
    uint64_t valuesWaits = 0, valuesWaitUs = 0, storageWaits = 0, storageWaitUs = 0;
};

inline Snapshot TakeWindow()
{
    static Snapshot last;
    Snapshot now;
    now.valuesWaits = Values().waits.load(std::memory_order_relaxed);
    now.valuesWaitUs = Values().waitUs.load(std::memory_order_relaxed);
    now.storageWaits = Storage().waits.load(std::memory_order_relaxed);
    now.storageWaitUs = Storage().waitUs.load(std::memory_order_relaxed);
    Snapshot delta;
    delta.valuesWaits = now.valuesWaits - last.valuesWaits;
    delta.valuesWaitUs = now.valuesWaitUs - last.valuesWaitUs;
    delta.storageWaits = now.storageWaits - last.storageWaits;
    delta.storageWaitUs = now.storageWaitUs - last.storageWaitUs;
    last = now;
    return delta;
}

} // namespace LockWait
} // namespace TortoiseBots
