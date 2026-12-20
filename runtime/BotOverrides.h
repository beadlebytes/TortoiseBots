#pragma once

// The bot override registry (rules: BotOverridePolicy.h). Owners register when they steer a bot and release when
// they let go; BotManager's director pass ends what is over or too old and writes the counts on the minute line.
//
// Telemetry alone while AiPlayerbot.StateGuard is 0: nothing reads it to decide what a bot does.
// At 1 (O2) the same pass also gives back what an owner left behind (Restore).
//
// Threads: GoAction, UnstuckAction and the travel choice register from inside bot turns (parallel at BotThreadMode
// 2), the rest from the world thread. Own mutex, held for the map access only: never across a log line or a call out.
// On from the config load when AiPlayerbot.LivingWorld is 1 (ReadSwitches), so the first bot turns register too; off
// without it, so nothing piles up with no pass to end it.

#include "BotOverridePolicy.h"
#include "../host/ModuleLog.h"

#include <atomic>
#include <mutex>

class PlayerbotAI;

namespace TortoiseBots {
namespace Overrides {

constexpr std::uint32_t kGoMaxMs = 60 * 60 * 1000;      // a forced trip never expires by itself (CheckStatus)
constexpr std::uint32_t kRoutineMaxMs = 60 * 60 * 1000; // the expiry the travel choice itself sets
constexpr std::uint32_t kUnstuckMaxMs = 20 * 60 * 1000;

// Takes undo back from the bot (defined in BotManager.cpp): -travel once, the forced target, its flags. World thread
// outside the bots' turns, or the bot's own turn. False: there was nothing to do.
bool Restore(PlayerbotAI* ai, Undo const& undo);
// What record's owner left on the bot (null: an orphan).
Undo UndoNow(PlayerbotAI* ai, Record const* record, How how);

// Reads the switches and turns the registry on (defined in BotManager.cpp). Once, right after the module's config is
// loaded and before any bot logs in.
void ReadSwitches();

class Service
{
public:
    static Service& Instance()
    {
        static Service instance; // T4: own mutex
        return instance;
    }

    void Enable() { m_on.store(true, std::memory_order_relaxed); }
    bool On() const { return m_on.load(std::memory_order_relaxed); }

    // AiPlayerbot.StateGuard (ReadSwitches).
    void SetGuard(bool on) { m_guard.store(on, std::memory_order_relaxed); }

    // travelOnce: the owner adds "travel once" itself. True (StateGuard only): it replaced an owner that had added
    // "travel once"; the caller takes that back before it sets its own.
    bool Register(std::uint32_t guid, char const* bot, Owner owner, char const* reason, std::uint32_t nowMs,
        std::uint32_t maxMs, bool ifFree = false, bool travelOnce = false)
    {
        if (!On())
            return false;
        Record record;
        record.owner = owner;
        record.reason = reason;
        record.sinceMs = nowMs;
        record.maxMs = maxMs;
        record.bot = bot;
        record.travelOnce = travelOnce;
        Record former;
        Took took;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            took = m_registry.Register(guid, std::move(record), ifFree, former);
        }
        if (took != Took::Replaced)
            return false;
        Log(former, How::Replaced, nowMs);
        return former.travelOnce && m_guard.load(std::memory_order_relaxed);
    }

    bool Release(std::uint32_t guid, Owner owner, How how, std::uint32_t nowMs)
    {
        if (!On())
            return false;
        Record released;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (!m_registry.Release(guid, owner, released))
                return false;
        }
        Log(released, how, nowMs);
        return true;
    }

    bool Find(std::uint32_t guid, Record& record) const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_registry.Find(guid, record);
    }

    std::vector<std::pair<std::uint32_t, Record>> All() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_registry.All();
    }

    Counts Count() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_registry.Count();
    }

private:
    static void Log(Record const& record, How how, std::uint32_t nowMs)
    {
        TB_LOG_DETAIL("TortoiseBots: %s", ReleaseLine(record, how, nowMs).c_str());
    }

    mutable std::mutex m_mutex;
    Registry m_registry;
    std::atomic<bool> m_on{false};
    std::atomic<bool> m_guard{false};
};

} // namespace Overrides
} // namespace TortoiseBots
