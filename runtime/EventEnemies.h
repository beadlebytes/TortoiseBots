#pragma once
// Which enemies belong to the event a pool bot helps at (EventHelpService). The elite rules let the bot stay near these and,
// once the fight is on, attack them; every other elite stays forbidden. It never loots them, also for a while afterwards.
// Written by EventHelpService on the world thread; read by the bots' turns, which may run on other threads. Own lock; while no
// bot helps, a question costs one atomic read.

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

namespace TortoiseBots
{

class EventEnemies
{
public:
    enum class Touch : uint8_t { None, Waiting, Fighting }; // no enemy of its event; not yet to be attacked; may be attacked

    static constexpr int64_t kNoLootSeconds = 10 * 60; // after the bot was let go

    static EventEnemies& Instance()
    {
        static EventEnemies instance; // T4: locked (its own mutex)
        return instance;
    }

    // Enemies named before stay in: the event drops the dead ones from its list.
    void Set(uint32_t bot, uint32_t number, std::vector<uint64_t> const& enemies, bool fighting)
    {
        std::lock_guard<std::mutex> guard(m_lock);
        Entry& entry = m_bots[bot];
        if (entry.number != number)
        {
            Entry next;
            if (entry.until) // helps again soon: the loot rule for the last event's enemies runs on
            {
                next.past.swap(entry.past);
                next.past.insert(next.past.end(), entry.enemies.begin(), entry.enemies.end());
                next.pastUntil = entry.until;
            }
            entry = std::move(next);
        }
        entry.number = number;
        entry.fighting = fighting;
        entry.until = 0;
        for (uint64_t const enemy : enemies)
            if (std::find(entry.enemies.begin(), entry.enemies.end(), enemy) == entry.enemies.end())
                entry.enemies.push_back(enemy);
        m_size.store(m_bots.size(), std::memory_order_release);
    }

    void LetGo(uint32_t bot, int64_t now)
    {
        std::lock_guard<std::mutex> guard(m_lock);
        auto const it = m_bots.find(bot);
        if (it != m_bots.end())
            it->second.until = now + kNoLootSeconds;
    }

    void DropOld(int64_t now)
    {
        if (!m_size.load(std::memory_order_acquire))
            return;
        std::lock_guard<std::mutex> guard(m_lock);
        for (auto& bot : m_bots)
            if (bot.second.pastUntil <= now)
                bot.second.past.clear();
        for (auto it = m_bots.begin(); it != m_bots.end();)
            it = it->second.until && it->second.until <= now ? m_bots.erase(it) : std::next(it);
        m_size.store(m_bots.size(), std::memory_order_release);
    }

    Touch Of(uint32_t bot, uint64_t enemy) const
    {
        Entry entry;
        if (!Find(bot, enemy, entry) || entry.until)
            return Touch::None;
        return entry.fighting ? Touch::Fighting : Touch::Waiting;
    }

    bool NoLoot(uint32_t bot, uint64_t enemy) const
    {
        Entry entry;
        return Find(bot, enemy, entry) || IsPast(bot, enemy);
    }

private:
    struct Entry
    {
        uint32_t number = 0; // of the event's turn
        bool fighting = false;
        int64_t until = 0; // let go: only its loot rule is left, until then
        std::vector<uint64_t> enemies;
        std::vector<uint64_t> past; // of the events before: never its loot, until then
        int64_t pastUntil = 0;
    };

    bool IsPast(uint32_t bot, uint64_t enemy) const
    {
        if (!m_size.load(std::memory_order_acquire))
            return false;
        std::lock_guard<std::mutex> guard(m_lock);
        auto const it = m_bots.find(bot);
        return it != m_bots.end() && std::find(it->second.past.begin(), it->second.past.end(), enemy) != it->second.past.end();
    }

    // out without the list of enemies.
    bool Find(uint32_t bot, uint64_t enemy, Entry& out) const
    {
        if (!m_size.load(std::memory_order_acquire))
            return false;
        std::lock_guard<std::mutex> guard(m_lock);
        auto const it = m_bots.find(bot);
        if (it == m_bots.end() || std::find(it->second.enemies.begin(), it->second.enemies.end(), enemy) == it->second.enemies.end())
            return false;
        out.fighting = it->second.fighting;
        out.until = it->second.until;
        return true;
    }

    mutable std::mutex m_lock;
    std::atomic<size_t> m_size{0};
    std::unordered_map<uint32_t, Entry> m_bots; // by low guid
};

} // namespace TortoiseBots
