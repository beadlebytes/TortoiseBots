#include "T4ParallelAudit.h"
#include "BotActivityLease.h"

#include "AhMarketService.h"
#include "BattlegroundQueueService.h"
#include "LftBotFillService.h"
// pi-lens-ignore: clang:pp_file_not_found
#include "Log.h"
#include "../host/ModuleLog.h"

#include <mutex>
#include <shared_mutex>
#include <utility>
#include <vector>

namespace TortoiseBots
{

// T4.2 (Jeff via WOW Desktop: the biggest scaling brake): every bot turn reads its lease (PlayerbotAI.cpp:3613), and
// the readers took T4_SERIAL, the whole phase's lock. The lease map has its own reader-writer lock now: readers take
// it shared and no phase lock; writers keep their T4_GUARD_SERIAL (phase lock first, then this one, unique). No
// lock is held across EvictService (a service's eviction reaches core and its hooks), and no reader nests another
// reader (a shared_mutex is not recursive): each reader locks once.
static std::shared_mutex s_leaseLock;

BotActivityLeaseManager& BotActivityLeaseManager::Instance()
{
    static BotActivityLeaseManager instance;
    return instance;
}

bool BotActivityLeaseManager::TryAcquire(uint32_t guidLow, BotActivity activity, uint32_t maxDurationMs)
{
    T4_GUARD_SERIAL("call BotActivityLeaseManager::TryAcquire");
    if (!guidLow || activity == BotActivity::Idle)
        return false;
    // PlayerMaster is absolute and can only be entered via ClaimForMaster.
    if (activity == BotActivity::PlayerMaster)
        return false;

    {
        std::unique_lock<std::shared_mutex> write(s_leaseLock);
        auto it = m_leases.find(guidLow);
        if (it == m_leases.end())
        {
            m_leases.emplace(guidLow, ActivityLease{activity, m_elapsedMs, maxDurationMs});
            m_earliest.Taken(maxDurationMs);
            return true;
        }

        BotActivity current = it->second.activity;
        if (current == BotActivity::Idle)
        {
            it->second = ActivityLease{activity, m_elapsedMs, maxDurationMs};
            m_earliest.Taken(maxDurationMs);
            return true;
        }
        if (current == activity)
        {
            // Idempotent re-grant: extend duration.
            it->second.acquiredTick = m_elapsedMs;
            it->second.maxDurationMs = maxDurationMs;
            m_earliest.Taken(maxDurationMs);
            return true;
        }
        if (current == BotActivity::PlayerMaster)
            return false;
        // Trading / LftQueued / BgQueued are mutually exclusive.
        if (current != BotActivity::Grinding)
            return false;
        // Grinding is soft: structured background work preempts it.
        it->second = ActivityLease{activity, m_elapsedMs, maxDurationMs};
        m_earliest.Taken(maxDurationMs);
    }
    EvictService(guidLow, BotActivity::Grinding); // outside the lock (a no-op for Grinding today)
    return true;
}

void BotActivityLeaseManager::Release(uint32_t guidLow, BotActivity expectedActivity,
    BotActivity restoreActivity)
{
    T4_GUARD_SERIAL("call BotActivityLeaseManager::Release");
    std::unique_lock<std::shared_mutex> write(s_leaseLock);
    auto it = m_leases.find(guidLow);
    if (it == m_leases.end() || it->second.activity != expectedActivity)
        return;

    if (restoreActivity == BotActivity::Grinding)
        it->second = ActivityLease{BotActivity::Grinding, m_elapsedMs, 0};
    else
        m_leases.erase(it);
}

void BotActivityLeaseManager::ClaimForMaster(uint32_t guidLow)
{
    T4_GUARD_SERIAL("call BotActivityLeaseManager::ClaimForMaster");
    if (!guidLow)
        return;
    BotActivity evicted = BotActivity::Idle;
    {
        std::unique_lock<std::shared_mutex> write(s_leaseLock);
        auto it = m_leases.find(guidLow);
        if (it != m_leases.end() && it->second.activity != BotActivity::Idle &&
            it->second.activity != BotActivity::PlayerMaster)
            evicted = it->second.activity;
        m_leases[guidLow] = ActivityLease{BotActivity::PlayerMaster, m_elapsedMs, 0};
    }
    // Outside the lock; the service's cleanup now runs just after the master claim is recorded (no service's
    // OnLeaseEvicted reads the lease).
    if (evicted != BotActivity::Idle)
        EvictService(guidLow, evicted);
}

void BotActivityLeaseManager::ReleaseMaster(uint32_t guidLow)
{
    T4_GUARD_SERIAL("call BotActivityLeaseManager::ReleaseMaster");
    std::unique_lock<std::shared_mutex> write(s_leaseLock);
    auto it = m_leases.find(guidLow);
    if (it != m_leases.end() && it->second.activity == BotActivity::PlayerMaster)
        m_leases.erase(it);
}

BotActivity BotActivityLeaseManager::GetActivity(uint32_t guidLow) const
{
    std::shared_lock<std::shared_mutex> read(s_leaseLock);
    auto it = m_leases.find(guidLow);
    if (it == m_leases.end())
        return BotActivity::Idle;
    return it->second.activity;
}

bool BotActivityLeaseManager::IsIdle(uint32_t guidLow) const
{
    return GetActivity(guidLow) == BotActivity::Idle;
}

bool BotActivityLeaseManager::IsAvailableForBackground(uint32_t guidLow) const
{
    BotActivity activity = GetActivity(guidLow);
    return activity == BotActivity::Idle || activity == BotActivity::Grinding;
}

uint32_t BotActivityLeaseManager::GetRemainingMs(uint32_t guidLow) const
{
    std::shared_lock<std::shared_mutex> read(s_leaseLock);
    auto it = m_leases.find(guidLow);
    if (it == m_leases.end() || !it->second.maxDurationMs)
        return 0;
    uint32_t elapsed = m_elapsedMs - it->second.acquiredTick;
    if (elapsed >= it->second.maxDurationMs)
        return 0;
    return it->second.maxDurationMs - elapsed;
}

void BotActivityLeaseManager::GetActivityCounts(uint32_t& grinding, uint32_t& trading,
    uint32_t& lft, uint32_t& bg, uint32_t& master) const
{
    std::shared_lock<std::shared_mutex> read(s_leaseLock);
    grinding = trading = lft = bg = master = 0;
    for (auto const& kv : m_leases)
    {
        switch (kv.second.activity)
        {
            case BotActivity::Grinding: ++grinding; break;
            case BotActivity::Trading: ++trading; break;
            case BotActivity::LftQueued: ++lft; break;
            case BotActivity::BgQueued: ++bg; break;
            case BotActivity::PlayerMaster: ++master; break;
            case BotActivity::Dungeon: break;
            case BotActivity::Parked: break;
            case BotActivity::Duel: break;
            case BotActivity::OpenGroup: break;
            case BotActivity::Idle: break;
        }
    }
}

std::vector<ActivityLeaseInfo> BotActivityLeaseManager::GetActiveLeases() const
{
    std::shared_lock<std::shared_mutex> read(s_leaseLock);
    std::vector<ActivityLeaseInfo> leases;
    leases.reserve(m_leases.size());
    for (auto const& kv : m_leases)
        leases.push_back(ActivityLeaseInfo{kv.first, kv.second});
    return leases;
}

void BotActivityLeaseManager::Update(uint32_t diff)
{
    // The expired leases are erased under the lock, and their services evicted after it (no lock across a service;
    // before, the eviction ran first and the erase second, in the same tick).
    std::vector<std::pair<uint32_t, BotActivity>> expired;
    {
        std::unique_lock<std::shared_mutex> write(s_leaseLock);
        m_elapsedMs += diff;
        m_earliest.Pass(diff);
        ++m_counts.updates;
        if (LeaseExpiry::ScanWhenDue().load(std::memory_order_relaxed) && !m_earliest.Due())
            return;
        ++m_counts.scans;
        m_earliest.Begin();
        for (auto it = m_leases.begin(); it != m_leases.end(); )
        {
            uint32_t const overMs = LeaseExpiry::OverMs(m_elapsedMs, it->second.acquiredTick, it->second.maxDurationMs);
            if (!overMs)
            {
                m_earliest.Left(m_elapsedMs, it->second.acquiredTick, it->second.maxDurationMs);
                ++it;
                continue;
            }
            ++m_counts.ends;
            if (overMs > diff)
                ++m_counts.late;
            // #404: an expiry is routine protection (a Trading trip that outran its lease), not an
            // operator event, so TB_LOG_DEBUG is enough.
            TB_LOG_DEBUG("TortoiseBots: activity lease %s for bot %u expired after %u ms, evicting",
                BotActivityName(it->second.activity), it->first, it->second.maxDurationMs);
            expired.emplace_back(it->first, it->second.activity);
            it = m_leases.erase(it);
        }
    }
    // Evicting cancels the owning service's native queue/teleport state; the lease is already back to Idle.
    for (auto const& lease : expired)
        EvictService(lease.first, lease.second);
}

void BotActivityLeaseManager::Clear()
{
    std::unique_lock<std::shared_mutex> write(s_leaseLock);
    m_leases.clear();
    m_elapsedMs = 0;
    m_earliest.Clear();
}

std::string BotActivityLeaseManager::TakePerfLine()
{
    size_t leases = 0;
    uint32_t overdue = 0;
    {
        std::shared_lock<std::shared_mutex> read(s_leaseLock);
        leases = m_leases.size();
        for (auto const& held : m_leases)
            overdue += LeaseExpiry::OverMs(m_elapsedMs, held.second.acquiredTick, held.second.maxDurationMs) ? 1 : 0;
    }
    std::string const line = LeaseExpiry::Line(m_counts, leases, overdue);
    m_counts = LeaseExpiry::Counts();
    return line;
}

void BotActivityLeaseManager::EvictService(uint32_t guidLow, BotActivity evictedActivity)
{
    T4_GUARD_SERIAL("call BotActivityLeaseManager::EvictService");
    // Active cleanup: a queued bot could pop a match before the evicted
    // service's next tick, so cancel synchronously. Hooks must not touch
    // the lease map (the manager owns the transition).
    switch (evictedActivity)
    {
        case BotActivity::LftQueued:
            LftBotFillService::Instance().OnLeaseEvicted(guidLow);
            break;
        case BotActivity::BgQueued:
            BattlegroundQueueService::Instance().OnLeaseEvicted(guidLow);
            break;
        case BotActivity::Trading:
            AhMarketService::Instance().OnLeaseEvicted(guidLow);
            break;
        case BotActivity::Grinding:
        case BotActivity::Idle:
        case BotActivity::PlayerMaster:
        case BotActivity::Dungeon:
        case BotActivity::Parked:
        case BotActivity::Duel:
        case BotActivity::OpenGroup:
            break;
    }
}

} // namespace TortoiseBots
