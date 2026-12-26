#pragma once

#include <atomic>
#include <cmath>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <utility>

// Neutral towns inside one side's home land (Ratchet in the Barrens): with LivingNearTowns and LivingNearNeutralSplit both
// sides come to a player there, though the land around stays closed to the other side. A town is known by its areas, never by
// a whole zone, so the rest of the zone (the Crossroads) is as before. "Open" says only that the home land rule does not
// count there: levels, closed zones, capitals and guards still do.
//
// Threads: the world thread writes the list when the settings are read; bot turns and their travel searches read it. Every
// access takes m_mutex and hands out a number; with an empty list (always so at LivingNearNeutralSplit 0) a reader looks at
// one atomic and takes no lock.
namespace TortoiseBots
{
namespace OpenTowns
{
using Ids = std::map<uint32_t, uint32_t>; // area: the town, by its first id

class Store
{
public:
    static Store& Instance()
    {
        static Store store; // T4: locked
        return store;
    }

    void Set(Ids ids)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_ids = std::move(ids);
        m_size.store(m_ids.size(), std::memory_order_release);
    }

    // The town this area belongs to; 0: none, or the area is the whole zone.
    uint32_t Of(uint32_t area, uint32_t zone) const
    {
        if (!m_size.load(std::memory_order_acquire) || area == zone)
            return 0;
        std::lock_guard<std::mutex> lock(m_mutex);
        auto const it = m_ids.find(area);
        return it == m_ids.end() ? 0 : it->second;
    }

    bool Any() const { return m_size.load(std::memory_order_acquire) != 0; }

private:
    mutable std::mutex m_mutex;
    std::atomic<size_t> m_size{0};
    Ids m_ids;
};

// How a bot of the other side leaves the home land once its stay is over (log only).
enum class Way : uint8_t { Here, Flight, Boat, Foot, Jump, Dead, Parked, Gone, Late };
inline char const* WayName(Way way)
{
    static char const* const names[] = {"here", "flight", "boat", "foot", "jump", "dead", "parked", "gone", "late"};
    return names[static_cast<uint8_t>(way)];
}

struct Seen
{
    bool found = false, parked = false, alive = false, flying = false, aboard = false;
    uint32_t map = 0;
    float x = 0, y = 0;
};

struct Leaver
{
    std::string name;
    bool horde = false;
    uint32_t map = 0;
    float x = 0, y = 0;                     // where the stay ended
    uint32_t startMs = 0;
    float lastX = 0, lastY = 0;             // where it was at the last look
    uint32_t lastMs = 0;
};

constexpr float kLeftYd = 500.0f;           // that far from where the stay ended it has left
constexpr float kFastestYdPerSec = 30.0f;   // faster than any mount: it was moved, it did not run
constexpr uint32_t kWatchMs = 30 * 60 * 1000;

// One look, at every pass of the director. Here: not gone yet, look again.
inline Way Look(Leaver& leaver, Seen const& seen, uint32_t nowMs)
{
    if (seen.parked)
        return Way::Parked;
    if (!seen.found)
        return Way::Gone;
    if (!seen.alive)
        return Way::Dead;
    if (seen.flying)
        return Way::Flight;
    if (seen.aboard)
        return Way::Boat;
    float const stepYd = std::hypot(seen.x - leaver.lastX, seen.y - leaver.lastY);
    if (seen.map != leaver.map || stepYd > 100.0f + kFastestYdPerSec * static_cast<float>(nowMs - leaver.lastMs) / 1000.0f)
        return Way::Jump;
    leaver.lastX = seen.x;
    leaver.lastY = seen.y;
    leaver.lastMs = nowMs;
    if (std::hypot(seen.x - leaver.x, seen.y - leaver.y) > kLeftYd)
        return Way::Foot;
    return nowMs - leaver.startMs > kWatchMs ? Way::Late : Way::Here;
}
} // namespace OpenTowns
} // namespace TortoiseBots
