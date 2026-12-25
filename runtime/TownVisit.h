/*
 * TownVisit: the open visits of the bots at town places, for the longer first pause, the city spot hold
 * (runtime/TownVisitPolicy.h) and the TownVisit line in bot_events.csv.
 *
 * Threads: a bot turn (which can run on a T4 runner thread) opens, reads and closes the visits of its own bot. The world
 * thread sets the rules, notes the arrival at a city spot, reads the visits for TOWNSTAND and closes the ones a bot left
 * without a word. One mutex around all of it; every function hands out copies and calls nothing while it holds the lock.
 * MayHave answers without the lock: false is certain, true means look.
 */
#ifndef TORTOISEBOTS_TOWN_VISIT_H
#define TORTOISEBOTS_TOWN_VISIT_H

#include "TownVisitPolicy.h"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace TortoiseBots
{
namespace TownVisit
{
// Where a walk to an object was aimed (MoveToRpgTargetAction).
struct Aim
{
    uint64_t target = 0;
    float yd = -1.0f;      // from the object's middle; -1: this walk was not seen
    char const* way = "-"; // close: it was within 5 yd already, side: on the bot's side, circle: anywhere around it (no line of sight)
};

struct Visit
{
    uint64_t target = 0;      // the rpg target's guid; the spot id for a city spot
    Place place = Place::Other;
    std::string what;         // kind:entry; idle:x/y/z for an idle stand
    uint32_t map = 0;
    float x = 0.0f, y = 0.0f; // the target's middle
    float atX = 0.0f, atY = 0.0f; // where the bot stood when it began, or after its step
    uint32_t startMs = 0;     // the first pause there; for a city spot the arrival, 0 while the bot walks
    uint32_t longMs = 0;      // the first pause when a setting made it longer, else 0
    float yd = -1.0f;         // from the middle, at startMs
    bool nearStay = false;
    Aim aim;
    Step step = Step::None;   // the walk out of the object's middle
    float fromYd = -1.0f;     // yd before that walk
    uint32_t stepMaxMs = 0;   // how long it may take: the first pause
    Held held;                // city spots only

    bool LongPauseRuns(uint32_t nowMs) const { return longMs && nowMs - startMs < longMs; }
};
using Closed = std::optional<Visit>;

class Service
{
public:
    static Service& Instance()
    {
        static Service instance; // T4: own mutex
        return instance;
    }

    void SetRules(Rules const& rules)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_rules = rules;
        m_hold.store(rules.hold || rules.idleShare > 0.0f, std::memory_order_relaxed);
    }
    Rules GetRules() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_rules;
    }

    bool MayHave(uint32_t guid) const { return m_hint[guid % kHints].load(std::memory_order_relaxed) != 0; }

    // Rpg targets.
    void SetAim(uint32_t guid, Aim const& aim)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_aims[guid] = aim;
    }
    bool IsAt(uint32_t guid, uint64_t target) const
    {
        if (!MayHave(guid))
            return false;
        std::lock_guard<std::mutex> lock(m_mutex);
        auto const it = m_visits.find(guid);
        return it != m_visits.end() && it->second.target == target;
    }
    // Takes the aim of the walk there with it. Gives back the visit that was still open.
    Closed Open(uint32_t guid, Visit visit)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto const aim = m_aims.find(guid);
        if (aim != m_aims.end())
        {
            if (aim->second.target == visit.target)
                visit.aim = aim->second;
            m_aims.erase(aim);
        }
        return Put(m_visits, guid, std::move(visit));
    }
    // The visit of a bot that walks out of an object, until StepEnd.
    std::optional<Visit> StepRuns(uint32_t guid) const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto const it = m_visits.find(guid);
        return it != m_visits.end() && it->second.step == Step::Unseen ? std::optional<Visit>(it->second) : std::nullopt;
    }
    void StepEnd(uint32_t guid, Step step, float yd, float atX, float atY)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto const it = m_visits.find(guid);
        if (it == m_visits.end())
            return;
        it->second.step = step;
        it->second.yd = yd;
        it->second.atX = atX;
        it->second.atY = atY;
    }
    Closed Close(uint32_t guid) { return MayHave(guid) ? Remove(m_visits, guid) : std::nullopt; }

    // City spots. Opened at the pick; Arrive starts the stand.
    Closed OpenSpot(uint32_t guid, Visit spot)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return Put(m_spots, guid, std::move(spot));
    }
    // Gives back how long an idle stand lasts from now on; 0: this is none, or it was there already.
    uint32_t Arrive(uint32_t guid, uint32_t spotId, uint32_t nowMs, float yd, float atX, float atY)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto const it = m_spots.find(guid);
        if (it == m_spots.end() || it->second.held.spotId != spotId || it->second.startMs)
            return 0;
        it->second.startMs = it->second.held.arrivedMs = nowMs ? nowMs : 1;
        it->second.yd = yd;
        it->second.atX = atX;
        it->second.atY = atY;
        return it->second.held.idle ? it->second.held.standMs : 0;
    }
    Closed CloseSpot(uint32_t guid) { return MayHave(guid) ? Remove(m_spots, guid) : std::nullopt; }

    // LivingSpotHold: no leisure trip now. arrived: it stands at its spot already.
    bool Holding(uint32_t guid, uint32_t nowMs, bool* arrived = nullptr) const
    {
        if (!m_hold.load(std::memory_order_relaxed) || !TestHalf(guid) || !MayHave(guid))
            return false;
        std::lock_guard<std::mutex> lock(m_mutex);
        auto const it = m_spots.find(guid);
        if (it == m_spots.end() || !Holds(m_rules, true, it->second.held, nowMs))
            return false;
        if (arrived)
            *arrived = it->second.held.arrivedMs != 0;
        return true;
    }
    bool LongPauseRuns(uint32_t guid, uint32_t nowMs) const
    {
        if (!MayHave(guid))
            return false;
        std::lock_guard<std::mutex> lock(m_mutex);
        auto const it = m_visits.find(guid);
        return it != m_visits.end() && it->second.LongPauseRuns(nowMs);
    }

    // World thread, every sample.
    struct All
    {
        std::unordered_map<uint32_t, Visit> visits, spots;
    };
    All Snapshot() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return All{m_visits, m_spots};
    }
    // Walks to objects that never became a visit; the next walk writes its own. Seldom, so no time per aim is kept.
    void DropAims()
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_aims.clear();
    }

private:
    using Visits = std::unordered_map<uint32_t, Visit>;
    static constexpr size_t kHints = 8192;

    Closed Put(Visits& visits, uint32_t guid, Visit&& visit)
    {
        Closed old;
        auto const it = visits.find(guid);
        if (it != visits.end())
        {
            old = std::move(it->second);
            it->second = std::move(visit);
            return old;
        }
        visits.emplace(guid, std::move(visit));
        m_hint[guid % kHints].fetch_add(1, std::memory_order_relaxed);
        return old;
    }
    Closed Remove(Visits& visits, uint32_t guid)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto const it = visits.find(guid);
        if (it == visits.end())
            return std::nullopt;
        Closed old = std::move(it->second);
        visits.erase(it);
        m_hint[guid % kHints].fetch_sub(1, std::memory_order_relaxed);
        return old;
    }

    mutable std::mutex m_mutex;
    Rules m_rules;
    Visits m_visits, m_spots;
    std::unordered_map<uint32_t, Aim> m_aims;
    std::atomic<bool> m_hold{false};
    std::atomic<uint16_t> m_hint[kHints] = {}; // open visits and spots of the guids that share a slot
};
} // namespace TownVisit
} // namespace TortoiseBots

#endif
