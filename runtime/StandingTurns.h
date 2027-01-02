#pragma once
// What the turns of standing bots are spent on (TurnKinds::Idle: alive, in the world, standing, no fight, no dungeon run,
// no master). The kind is set at the scan BEFORE the turn, so a standing turn may start a trip, plan a route or pull a
// mob; "BOTPERF kinds" can't tell those from a turn that did nothing. Log only, two parts:
//   "STANDING ..."      (on the BOTPERF host switch): the standing turns by what they did, with their time.
//   "STANDPROF ..."     (AiPlayerbot.TurnProfile 1 too): the BOTPROF list for the standing turns alone.
#include "../ai/playerbot/TurnProfile.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace TortoiseBots {
namespace StandingTurns {

// What a standing bot's turn did, read from the bot before and after it. One per turn, the first that fits; the enum is
// in the log's order, DidOf() in the order that decides.
enum Did : uint8_t
{
    Fight,     // in a fight or with a victim after the turn
    Cut,       // stopped at the turn deadline (AiPlayerbot.BotTurnDeadlineMs) or the grace limit after it
    Route,     // planned a route, or put one from the think pool in place: any walk whose route was not kept, short ones too
    RouteWait, // gave a route to the think pool (AiPlayerbot.AsyncMovePlan), or asked for it and it was not ready
    Trip,      // searched for, chose or set off on a trip (travel target now PREPARE, READY or TRAVEL)
    NoTrip,    // a search ended without a trip, or a pause between trips began or ended
    TripEnd,   // arrived, or its trip was dropped (travel target was READY or TRAVEL and is no longer)
    Visit,     // chose the next person or thing to visit (rpg target)
    Walk,      // moves now (a flight or a jump too), for none of the reasons above
    Busy,      // held by a cast, a reaction or a wait order
    Waited,    // the engine did not run: waiting out its delay, or the turn returned before it
    Cast,      // started a cast that takes time
    Left,      // not in the world after the turn (a teleport)
    Rest,      // the engine ran and left none of these traces: nothing to do, but also loot, a quest hand-in, an emote
    DidCount
};

inline char const* DidName(Did did)
{
    static char const* const names[DidCount] = { "fight", "cut", "route", "routeWait", "trip", "noTrip", "tripEnd",
        "visit", "walk", "busy", "waited", "cast", "left", "rest" };
    return did < DidCount ? names[did] : "?";
}

struct Facts
{
    bool inWorld = true, fighting = false, moving = false, casting = false; // after the turn
    bool cut = false;            // the deadline stopped it
    bool routePlanned = false;   // during it
    bool routeLaunched = false;  // a plan went to the think pool in this turn and is still out
    bool routePending = false;   // the turn asked for a plan sent earlier and it was not ready
    bool tripChanged = false;    // the travel target's status differs from before the turn
    bool tripOpen = false;       // that status is now PREPARE, READY or TRAVEL
    bool tripSearching = false;  // ... and it is PREPARE: a search goes on, changed or not
    bool tripWasOpen = false;    // it was READY or TRAVEL before the turn
    bool visitChosen = false;    // another rpg target than before, not none
    bool thought = false, busy = false; // Cadence::TurnOutcome
};

inline Did DidOf(Facts const& f)
{
    if (!f.inWorld)
        return Left;
    if (f.fighting)
        return Fight;
    if (f.cut)
        return Cut;
    if (f.routePlanned)
        return Route;
    if (f.routeLaunched)
        return RouteWait;
    if ((f.tripChanged && f.tripOpen) || (f.thought && f.tripSearching))
        return Trip;
    if (f.tripChanged)
        return f.tripWasOpen ? TripEnd : NoTrip;
    if (f.visitChosen)
        return Visit;
    if (f.moving)
        return Walk;
    if (f.busy)
        return Busy;
    if (!f.thought)
        return Waited;
    if (f.routePending)
        return RouteWait;
    return f.casting ? Cast : Rest;
}

// Atomic: a world phase may run standing turns on runner threads (AiPlayerbot.ParallelWorldTurns 2).
struct Window
{
    std::atomic<uint64_t> turns[DidCount];
    std::atomic<uint64_t> us[DidCount];
    std::atomic<uint64_t> maxUs[DidCount];
    std::atomic<uint64_t> routeUnread{0}; // turns in a parallel phase, where Route can't be told (its count is global)

    Window()
    {
        for (int i = 0; i < DidCount; ++i)
        {
            turns[i] = 0;
            us[i] = 0;
            maxUs[i] = 0;
        }
    }

    void Add(Did did, uint64_t turnUs)
    {
        turns[did].fetch_add(1, std::memory_order_relaxed);
        us[did].fetch_add(turnUs, std::memory_order_relaxed);
        uint64_t seen = maxUs[did].load(std::memory_order_relaxed);
        while (turnUs > seen && !maxUs[did].compare_exchange_weak(seen, turnUs, std::memory_order_relaxed))
        {
        }
    }

    // "STANDING turns= us= kindTurns= kindUs= routeUnread= fight=<turns>/<us>/<longest us> cut=.." and start again. Sums, not
    // averages, so windows can be added up. kindTurns and kindUs are "BOTPERF kinds"' own numbers for the kind (without
    // the passive turns its state i adds): they also hold turns that returned before the AI update and the work around it.
    std::string TakeLine(uint64_t kindTurns, uint64_t kindUs)
    {
        uint64_t allTurns = 0, allUs = 0;
        std::string parts;
        for (int i = 0; i < DidCount; ++i)
        {
            uint64_t const n = turns[i].exchange(0, std::memory_order_relaxed);
            uint64_t const sum = us[i].exchange(0, std::memory_order_relaxed);
            uint64_t const longest = maxUs[i].exchange(0, std::memory_order_relaxed);
            allTurns += n;
            allUs += sum;
            parts += std::string(" ") + DidName(static_cast<Did>(i)) + "=" + std::to_string(n) + "/" +
                std::to_string(sum) + "/" + std::to_string(longest);
        }
        return "STANDING turns=" + std::to_string(allTurns) + " us=" + std::to_string(allUs) + " kindTurns=" +
            std::to_string(kindTurns) + " kindUs=" + std::to_string(kindUs) + " routeUnread=" +
            std::to_string(routeUnread.exchange(0, std::memory_order_relaxed)) + parts;
    }
};

// The turn profile of the standing turns alone. While one runs, the profile writes into a second set of slots (a swap
// of two vectors, no copy); Take() adds that set to the whole again, so BOTPROF still covers every turn. Slot numbers
// are shared: a name first seen in either set gets its place in the other one right after. World thread only.
class Profile
{
public:
    // False when nothing was swapped (profile off, another thread, or inside a timed call): then no End().
    bool Begin()
    {
        ai::turnprof::State& state = ai::turnprof::GetState();
        if (!ai::turnprof::Active() || state.depth != 0)
            return false;
        AddNames(state.slots, m_slots);
        state.slots.swap(m_slots);
        return true;
    }
    void End()
    {
        ai::turnprof::State& state = ai::turnprof::GetState();
        state.slots.swap(m_slots);
        AddNames(m_slots, state.slots);
    }

    // The standing turns' lines. Call before the report of the whole (TakeReport), and not between Begin() and End().
    std::vector<ai::turnprof::ReportLine> Take(uint32_t top, uint64_t& totalSelfUs)
    {
        ai::turnprof::State& state = ai::turnprof::GetState();
        AddNames(state.slots, m_slots);
        for (std::size_t i = 1; i < m_slots.size(); ++i)
        {
            ai::turnprof::Slot const& from = m_slots[i];
            ai::turnprof::Slot& to = state.slots[i];
            to.calls += from.calls;
            to.selfNs += from.selfNs;
            to.inclusiveNs += from.inclusiveNs;
            if (from.maxNs > to.maxNs)
                to.maxNs = from.maxNs;
        }
        state.slots.swap(m_slots);
        std::vector<ai::turnprof::ReportLine> lines = ai::turnprof::TakeReport(top, totalSelfUs,
            {{'S', "turn"}}); // always listed: its calls are the number of turns
        state.slots.swap(m_slots);
        return lines;
    }

private:
    static void AddNames(std::vector<ai::turnprof::Slot> const& from, std::vector<ai::turnprof::Slot>& to)
    {
        while (to.size() < from.size())
        {
            ai::turnprof::Slot slot;
            slot.name = from[to.size()].name;
            slot.kind = from[to.size()].kind;
            to.push_back(std::move(slot));
        }
    }

    std::vector<ai::turnprof::Slot> m_slots = std::vector<ai::turnprof::Slot>(1); // slot 0: not resolved, as there
};

// One turn inside it; an exception out of the turn puts the slots back too.
class ProfileScope
{
public:
    ProfileScope(Profile& profile, bool on) : m_profile(on && profile.Begin() ? &profile : nullptr) {}
    ~ProfileScope()
    {
        if (m_profile)
            m_profile->End();
    }
    ProfileScope(ProfileScope const&) = delete;
    ProfileScope& operator=(ProfileScope const&) = delete;

private:
    Profile* m_profile;
};

} // namespace StandingTurns
} // namespace TortoiseBots
