#pragma once

#include "NearStayPolicy.h"
#include "NearStayStuck.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// The bots on a near stay (LivingNearStay). The rules are in NearStayPolicy.h.
//
// Threads: the director (world thread) sets and ends the marks. A bot's own turn reads its mark and adds to it, and that
// turn may run on a T4 runner thread. So every access takes m_mutex and hands out a copy, never a pointer; the lock is held
// for the map access only, never across a log line or a call out. With no marks (always so at LivingNearStay 0) a bot's turn
// reads one atomic and takes no lock. The spot rules are the same: the world thread sets them, a bot's turn reads them, both
// under m_mutex.
namespace TortoiseBots
{
namespace NearStay
{
struct Mark
{
    std::string name; // the bot's, for the end line of one that has left the world
    Centre centre;
    float radiusYd = 0.0f;
    uint32_t startMs = 0;
    uint32_t stayMs = 0;
    uint32_t lastGoalMs = 0;      // the director last saw it busy: getting nearer to a goal, at one, or fighting
    GoalClock goal;               // the goal it saw last
    uint32_t lastWorkMs = 0;      // it last got something done (IsWork); the start until then
    std::string lastWork;         // ... and what, "" for nothing yet
    std::string lastGoal;         // its last search and how that went, for the end line
    uint32_t goals = 0;           // goals taken
    float farYd = 0.0f;           // the furthest of them from the centre
    End asked = End::None;        // what the bot must go away for; the director ends the stay at its next check
    std::set<std::string> blocks; // the kinds of goal the stay blocked ("no travel purpose until::" keys)

    // The city routine.
    std::shared_ptr<std::vector<Spot> const> spots; // those in reach of the centre
    Spot spot;                      // the one it holds, id 0 for none
    float standX = 0.0f, standY = 0.0f, standZ = 0.0f; // where it stands there
    float leftYd = 0.0f;            // the way left when its last leg began
    uint32_t legMs = 0;             // when that was
    uint32_t spotUntilMs = 0;
    bool atSpot = false;
    uint32_t lastSpot = 0;          // the last one it set out for
    std::set<uint32_t> failedSpots; // no way there, not tried again
    std::set<uint32_t> nopathSpots; // no path there once
    uint32_t spotsSeen = 0;

    // LivingNearStayKeepBusy.
    int keepBusy = 0;               // 2: the city routine steps in too (MayStepIn)
    bool stepIn = false;            // the director wants it to, the bot's next turn does it
    std::vector<Place> emptyPlaces; // had nothing for it, not gone to again
    uint32_t skipMs = 0;            // it last skipped a cooldown
    uint32_t skips = 0;

    // LivingNearStayStranded.
    bool stranded = false;          // the routine also helps a bot outside the capital
    bool noWayIn = false;           // no path to a city spot from outside: it only wanders there
    OutsideAct outside = OutsideAct::None;
    uint32_t outsideMs = 0;         // when it first did
    int32_t citySec = -1;           // ... and how long after that it stood in the capital
    Stuck stuck;                    // no path to any spot from where it stands

    // For the end line.
    QuietCount quiet;
    std::string landNode;           // the travel node it landed at
    Moves moves;

    // Do its goals have to be near? Not once it has asked to go.
    bool Limits() const { return asked == End::None; }
    bool Allows(uint32_t map, float x, float y) const { return Allowed(centre, radiusYd, map, x, y); }
    bool HadNothing(uint32_t map, float x, float y) const { return HasPlace(emptyPlaces, map, x, y); }
};

class Service
{
public:
    static Service& Instance()
    {
        static Service instance; // T4: own mutex
        return instance;
    }

    // --- a bot's own turn, for its own mark ---
    // The mark of a bot whose goals have to be near.
    bool FindLimit(uint32_t guid, Mark& out) const
    {
        if (!m_size.load(std::memory_order_relaxed))
            return false;
        std::lock_guard<std::mutex> guard(m_mutex);
        auto const it = m_marks.find(guid);
        if (it == m_marks.end() || !it->second.Limits())
            return false;
        out = it->second;
        return true;
    }
    // Does it stand at a city spot or idle stand it holds? Then which stop that is: the stay's start and its number.
    bool AtStop(uint32_t guid, uint32_t nowMs, uint32_t& stayMs, uint32_t& stop) const
    {
        if (!m_size.load(std::memory_order_relaxed))
            return false;
        std::lock_guard<std::mutex> guard(m_mutex);
        auto const it = m_marks.find(guid);
        if (it == m_marks.end() || !it->second.Limits() || !it->second.atSpot ||
            !OnSpot(it->second.spot.id, it->second.spotUntilMs, nowMs))
            return false;
        stayMs = it->second.startMs;
        stop = it->second.spotsSeen;
        return true;
    }
    // Is it on a stay at all, going away or not?
    bool Has(uint32_t guid) const
    {
        if (!m_size.load(std::memory_order_relaxed))
            return false;
        std::lock_guard<std::mutex> guard(m_mutex);
        return m_marks.count(guid) != 0;
    }
    // It has to go away. The first reason stands.
    void Ask(uint32_t guid, End why)
    {
        Change(guid, [why](Mark& mark) { if (mark.asked == End::None) mark.asked = why; });
    }
    void NoteGoal(uint32_t guid, uint32_t map, float x, float y)
    {
        Change(guid, [=](Mark& mark)
        {
            ++mark.goals;
            mark.farYd = std::max(mark.farYd, Yd(mark.centre, map, x, y));
            mark.spot = Spot(); // a goal wins; the spot is free for another
        });
    }
    void NoteBlock(uint32_t guid, std::string const& key)
    {
        Change(guid, [&key](Mark& mark) { mark.blocks.insert(key); });
    }

    // LivingNearStayKeepBusy: there was nothing to do at this place. The end of the stay forgets it with the mark.
    void NoteNothingHere(uint32_t guid, uint32_t map, float x, float y)
    {
        Change(guid, [=](Mark& mark)
        {
            if (mark.keepBusy)
                AddPlace(mark.emptyPlaces, map, x, y);
        });
    }
    // LivingNearStayKeepBusy: its goal is gone. May it look for another at once?
    bool SkipCooldown(uint32_t guid, uint32_t nowMs)
    {
        bool skip = false;
        Change(guid, [&](Mark& mark)
        {
            if (!mark.keepBusy || !mark.Limits() || !MaySkip(mark.skipMs, nowMs))
                return;
            mark.skipMs = nowMs;
            ++mark.skips;
            skip = true;
        });
        return skip;
    }

    // Is the city routine to step in? Asked every turn of every bot, so without anyone waiting it is one atomic read.
    bool TakeStepIn(uint32_t guid)
    {
        if (!m_stepIns.load(std::memory_order_relaxed))
            return false;
        bool due = false;
        Change(guid, [&](Mark& mark)
        {
            due = mark.stepIn;
            mark.stepIn = false;
            if (due)
                --m_stepIns;
        });
        return due;
    }

    // Is it stuck, with work for this turn? Like TakeStepIn: one atomic read while no bot is.
    bool StuckDue(uint32_t guid, uint32_t nowMs)
    {
        if (!m_stucks.load(std::memory_order_relaxed))
            return false;
        bool due = false;
        Change(guid, [&](Mark& mark) { due = mark.stuck.Due(nowMs); });
        return due;
    }

    // A bot_events.csv row of this bot. Any turn writes them, a map or runner thread's too.
    void NoteEvent(uint32_t guid, std::string const& event, uint32_t nowMs)
    {
        if (!IsWork(event))
            return;
        Change(guid, [&](Mark& mark)
        {
            mark.lastWorkMs = nowMs;
            mark.lastWork = event;
        });
    }
    // A search for a kind of goal: how = "picked", "empty" or "failed".
    void NoteSearch(uint32_t guid, std::string const& kind, char const* how)
    {
        Change(guid, [&](Mark& mark) { mark.lastGoal = kind + ":" + how; });
    }

    // Gives back the spot it holds and takes another (PickSpot). SpotStart, SpotFailed or SpotNoPath must follow.
    bool TakeSpot(uint32_t guid, uint32_t roll, Spot& out)
    {
        bool taken = false;
        Change(guid, [&](Mark& mark)
        {
            mark.spot = Spot();
            if (!mark.spots)
                return;
            std::unordered_map<uint32_t, uint32_t> held;
            for (auto const& [other, theirs] : m_marks)
                if (theirs.spot.id)
                    ++held[theirs.spot.id];
            Spot const* const pick = PickSpot(*mark.spots, mark.lastSpot, mark.failedSpots, held, roll, m_spotRules.bots);
            if (!pick)
                return;
            out = mark.spot = *pick;
            mark.spotUntilMs = 0;
            mark.atSpot = false;
            taken = true;
        });
        return taken;
    }
    // An idle stand instead of a spot from the list. false: within 3 yd of where another bot stands or walks to; the bot
    // then has no spot. SpotStart or SpotFailed must follow a true one, as after TakeSpot.
    bool TakeIdle(uint32_t guid, Spot const& spot)
    {
        bool taken = false;
        Change(guid, [&](Mark& mark)
        {
            mark.spot = Spot();
            for (auto const& [other, theirs] : m_marks)
            {
                if (other == guid || !theirs.spot.id || theirs.spot.map != spot.map)
                    continue;
                float const dx = theirs.standX - spot.x, dy = theirs.standY - spot.y;
                if (dx * dx + dy * dy < kIdleApartYd * kIdleApartYd)
                    return;
            }
            mark.spot = spot;
            mark.standX = spot.x;
            mark.standY = spot.y;
            mark.standZ = spot.z;
            mark.spotUntilMs = 0;
            mark.atSpot = false;
            taken = true;
        });
        return taken;
    }
    // A copy: for SpotMs, right before SpotStart.
    SpotRules Rules() const
    {
        std::lock_guard<std::mutex> guard(m_mutex);
        return m_spotRules;
    }
    // It set out for the spot it took, to stand at x, y, z.
    void SpotStart(uint32_t guid, float x, float y, float z, float leftYd, uint32_t untilMs, uint32_t nowMs)
    {
        Change(guid, [=](Mark& mark)
        {
            mark.lastSpot = mark.spot.id;
            mark.standX = x;
            mark.standY = y;
            mark.standZ = z;
            mark.leftYd = leftYd;
            mark.legMs = nowMs;
            mark.spotUntilMs = untilMs;
        });
    }
    void SpotLeg(uint32_t guid, float leftYd, uint32_t nowMs)
    {
        Change(guid, [=](Mark& mark) { mark.leftYd = leftYd; mark.legMs = nowMs; });
    }
    void SpotFailed(uint32_t guid, uint32_t spotId)
    {
        Change(guid, [spotId](Mark& mark)
        {
            if (spotId != kIdleSpotId)
                mark.failedSpots.insert(spotId);
            mark.spot = Spot();
        });
    }
    // No path there. That is often the place the bot stands at, not the spot: it is given up the second time only.
    // LivingNearStayKeepBusy 2: the first time, the next spot is tried at once.
    void SpotNoPath(uint32_t guid, uint32_t spotId)
    {
        Change(guid, [spotId](Mark& mark)
        {
            if (spotId != kIdleSpotId && (mark.keepBusy == 2 || !mark.nopathSpots.insert(spotId).second))
                mark.failedSpots.insert(spotId);
            mark.spot = Spot();
        });
    }

    // Why the city routine did nothing. Also the director's.
    void Quieted(uint32_t guid, Quiet why)
    {
        if (why != Quiet::None)
            Change(guid, [why](Mark& mark) { mark.quiet.Add(why); });
    }
    void Outside(uint32_t guid, OutsideAct act, uint32_t nowMs)
    {
        Change(guid, [act, nowMs](Mark& mark)
        {
            if (mark.outside == OutsideAct::None)
                mark.outsideMs = nowMs;
            mark.outside = act;
            if (act == OutsideAct::Wander)
                mark.noWayIn = true;
        });
    }

    // LivingNearStayStranded with KeepBusy 2: no path from where the bot stands to a city spot. True for a new spot here.
    bool StuckNoPath(uint32_t guid, uint32_t map, float x, float y, float z, uint32_t spotId)
    {
        bool fresh = false;
        ChangeStuck(guid, [&](Mark& mark)
        {
            if (mark.stranded && mark.keepBusy == 2)
                fresh = mark.stuck.NoPath(map, x, y, z, spotId);
        });
        return fresh;
    }
    // The streak says it is the place, not the spots: they are given back and the cure begins.
    void StuckBegin(uint32_t guid)
    {
        ChangeStuck(guid, [](Mark& mark)
        {
            for (uint32_t const id : mark.stuck.spots)
            {
                mark.failedSpots.erase(id);
                mark.nopathSpots.erase(id);
            }
            mark.stuck.Begin();
        });
    }
    // Only the bot's own turn changes it, so that turn works on a copy and puts it back. Not into another stay.
    void StuckPut(uint32_t guid, uint32_t startMs, Stuck const& stuck)
    {
        ChangeStuck(guid, [&](Mark& mark)
        {
            if (mark.startMs == startMs)
                mark.stuck = stuck;
        });
    }
    // The first path tried after a hop. How many seconds later, or -1 if no hop waits for it.
    int32_t HopResult(uint32_t guid, uint32_t nowMs)
    {
        int32_t sec = -1;
        Change(guid, [&](Mark& mark)
        {
            if (mark.stuck.hopped)
                sec = static_cast<int32_t>(SinceMs(mark.stuck.hopMs, nowMs) / 1000);
            mark.stuck.hopped = false;
        });
        return sec;
    }

    // --- the director, world thread ---
    // Holds from each bot's next spot on: one that is at a spot now stays there as long as it was told.
    void SetRules(SpotRules const& rules)
    {
        std::lock_guard<std::mutex> guard(m_mutex);
        m_spotRules = rules;
    }
    void Set(uint32_t guid, Mark const& mark)
    {
        std::lock_guard<std::mutex> guard(m_mutex);
        Mark& held = m_marks[guid];
        if (held.stepIn)
            --m_stepIns;
        if (held.stuck.On())
            --m_stucks;
        held = mark;
        held.stuck = Stuck();
        held.stepIn = false;
        m_size.store(m_marks.size(), std::memory_order_relaxed);
    }
    bool Find(uint32_t guid, Mark& out) const
    {
        std::lock_guard<std::mutex> guard(m_mutex);
        auto const it = m_marks.find(guid);
        if (it == m_marks.end())
            return false;
        out = it->second;
        return true;
    }
    void SawGoal(uint32_t guid, uint32_t nowMs)
    {
        Change(guid, [nowMs](Mark& mark)
        {
            mark.lastGoalMs = nowMs;
            mark.quiet = QuietCount();
        });
    }
    void InCity(uint32_t guid, uint32_t nowMs)
    {
        Change(guid, [nowMs](Mark& mark)
        {
            if (mark.outside != OutsideAct::None && mark.citySec < 0)
                mark.citySec = static_cast<int32_t>(SinceMs(mark.outsideMs, nowMs) / 1000);
        });
    }
    void StepIn(uint32_t guid)
    {
        Change(guid, [this](Mark& mark)
        {
            if (!mark.stepIn)
                ++m_stepIns;
            mark.stepIn = true;
        });
    }
    void Moved(uint32_t guid, Step const& step)
    {
        Change(guid, [&step](Mark& mark) { mark.moves.Add(step); });
    }
    // Is it busy with its goal (GoalBusy)?
    bool LookAtGoal(uint32_t guid, GoalSeen const& seen, uint32_t nowMs)
    {
        bool busy = false;
        Change(guid, [&](Mark& mark) { busy = GoalBusy(mark.goal, seen, nowMs); });
        return busy;
    }
    // It stands at the spot. false: it holds another by now.
    bool AtSpot(uint32_t guid, uint32_t spotId)
    {
        bool there = false;
        Change(guid, [&](Mark& mark)
        {
            if (mark.spot.id != spotId || mark.atSpot)
                return;
            mark.atSpot = there = true;
            ++mark.spotsSeen;
        });
        return there;
    }
    // The director, when a bot arrives at its idle stand: how long it lasts is counted from there.
    void SpotUntil(uint32_t guid, uint32_t spotId, uint32_t untilMs)
    {
        Change(guid, [&](Mark& mark)
        {
            if (mark.spot.id == spotId)
                mark.spotUntilMs = untilMs;
        });
    }
    // Takes the mark away and hands it over as it was at that moment.
    bool Take(uint32_t guid, Mark& out)
    {
        std::lock_guard<std::mutex> guard(m_mutex);
        auto const it = m_marks.find(guid);
        if (it == m_marks.end())
            return false;
        if (it->second.stepIn)
            --m_stepIns;
        if (it->second.stuck.On())
            --m_stucks;
        out = std::move(it->second);
        m_marks.erase(it);
        m_size.store(m_marks.size(), std::memory_order_relaxed);
        return true;
    }
    std::vector<std::pair<uint32_t, Mark>> Snapshot() const
    {
        std::lock_guard<std::mutex> guard(m_mutex);
        return {m_marks.begin(), m_marks.end()};
    }
    size_t Size() const { return m_size.load(std::memory_order_relaxed); }

private:
    template <class F>
    void Change(uint32_t guid, F&& change)
    {
        if (!m_size.load(std::memory_order_relaxed))
            return;
        std::lock_guard<std::mutex> guard(m_mutex);
        auto const it = m_marks.find(guid);
        if (it != m_marks.end())
            change(it->second);
    }

    // Change, and keeps m_stucks right.
    template <class F>
    void ChangeStuck(uint32_t guid, F&& change)
    {
        Change(guid, [&](Mark& mark)
        {
            bool const was = mark.stuck.On();
            change(mark);
            if (mark.stuck.On() && !was)
                ++m_stucks;
            else if (!mark.stuck.On() && was)
                --m_stucks;
        });
    }

    mutable std::mutex m_mutex;
    std::unordered_map<uint32_t, Mark> m_marks; // guidLow
    SpotRules m_spotRules;
    std::atomic<size_t> m_size{0};
    std::atomic<size_t> m_stepIns{0}; // marks with stepIn, changed under m_mutex
    std::atomic<size_t> m_stucks{0};  // marks with stuck.On(), the same
};
} // namespace NearStay
} // namespace TortoiseBots
