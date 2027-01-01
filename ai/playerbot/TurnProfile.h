#pragma once

// Turn profile: where the time of bot AI turns goes, by value, trigger and
// action name (AiPlayerbot.TurnProfile, off by default).
//
// BOTPERF says how long a turn takes; this says what the turn spent it on.
// Each Calculate() of a value, Check() of a trigger and Execute() of an
// action is timed and booked under its name, as *self* time (its own time
// minus the timed calls it made, so the figures add up to the whole) and as
// inclusive time. Everything inside a turn that is none of those (engine
// bookkeeping, packet handlers, movement upkeep) stays in the self time of
// the "turn" section that BotManager opens around each AI update.
//
// Cost: off, one branch per timed call. On, two clock reads and a few adds
// per call; the name is looked up once per object and then kept in the
// object (AiNamedObject::turnProfSlot).
//
// World-thread only: a call from any other thread is not timed (the on flag
// and the owner are atomic, so such a call may safely ask). The state is
// module-global (inline), touched only by the thread BotManager names in
// Begin().

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace ai
{
namespace turnprof
{

enum Kind : uint8_t
{
    KIND_VALUE,
    KIND_TRIGGER,
    KIND_ACTION,
    KIND_SECTION,
};

inline char KindLetter(Kind kind)
{
    switch (kind)
    {
        case KIND_VALUE:   return 'V';
        case KIND_TRIGGER: return 'T';
        case KIND_ACTION:  return 'A';
        case KIND_SECTION: break;
    }
    return 'S';
}

struct Slot
{
    std::string name;
    Kind kind = KIND_SECTION;
    uint64_t calls = 0;
    uint64_t selfNs = 0;
    uint64_t inclusiveNs = 0;
    uint64_t maxNs = 0;
};

struct Frame
{
    uint16_t slot = 0;
    int64_t startNs = 0;
    int64_t childNs = 0;
};

struct State
{
    // Read by any thread that calculates a value (async travel planning,
    // packets handed over off the world thread), written by the world thread.
    std::atomic<bool> on{false};
    std::atomic<std::thread::id> owner{std::thread::id()};
    // Slot 0 is "not resolved yet"; real slots start at 1.
    std::vector<Slot> slots = std::vector<Slot>(1);
    std::unordered_map<std::string, uint16_t> index;
    static constexpr int kMaxDepth = 64;
    Frame stack[kMaxDepth];
    int depth = 0;
    // C0a ("BOTPERF slow"): the three longest calls made straight from the outermost frame (the "turn" section),
    // by inclusive time, since that frame was entered. Kept for the slow tick's worst turn.
    struct TopCall
    {
        uint16_t slot = 0;
        uint64_t ns = 0;
    };
    TopCall turnTop[3];
};

inline State& GetState()
{
    static State state;
    return state;
}

inline int64_t NowNs()
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

// The slot of a name, created on first use. 0 when the table is full, which
// leaves the call untimed.
inline uint16_t Resolve(Kind kind, std::string const& name)
{
    State& state = GetState();
    std::string key;
    key.reserve(name.size() + 2);
    key.push_back(KindLetter(kind));
    key.push_back(':');
    key.append(name);
    auto it = state.index.find(key);
    if (it != state.index.end())
        return it->second;
    if (state.slots.size() >= 65535)
        return 0;
    uint16_t const slot = static_cast<uint16_t>(state.slots.size());
    state.slots.emplace_back();
    state.slots.back().name = name;
    state.slots.back().kind = kind;
    state.index.emplace(std::move(key), slot);
    return slot;
}

// Called by BotManager at the start of each pass, on the world thread.
inline void Begin(bool on)
{
    State& state = GetState();
    std::thread::id const self = std::this_thread::get_id();
    if (state.owner.load(std::memory_order_relaxed) != self)
        state.owner.store(self, std::memory_order_relaxed);
    state.depth = 0;
    state.on.store(on, std::memory_order_relaxed);
}

// Called by BotManager when the pass ends, so nothing outside it is timed.
inline void End()
{
    GetState().on.store(false, std::memory_order_relaxed);
}

inline bool Enter(uint16_t slot)
{
    State& state = GetState();
    if (!slot || state.depth >= State::kMaxDepth)
        return false;
    if (state.depth == 0)
        for (State::TopCall& top : state.turnTop)
            top = State::TopCall();
    Frame& frame = state.stack[state.depth++];
    frame.slot = slot;
    frame.childNs = 0;
    frame.startNs = NowNs();
    return true;
}

inline void Leave()
{
    State& state = GetState();
    if (state.depth <= 0)
        return;
    int64_t const now = NowNs();
    Frame const frame = state.stack[--state.depth];
    int64_t const elapsed = now > frame.startNs ? now - frame.startNs : 0;
    int64_t const self = elapsed > frame.childNs ? elapsed - frame.childNs : 0;
    Slot& slot = state.slots[frame.slot];
    ++slot.calls;
    slot.selfNs += static_cast<uint64_t>(self);
    slot.inclusiveNs += static_cast<uint64_t>(elapsed);
    if (static_cast<uint64_t>(elapsed) > slot.maxNs)
        slot.maxNs = static_cast<uint64_t>(elapsed);
    if (state.depth > 0)
        state.stack[state.depth - 1].childNs += elapsed;
    if (state.depth == 1)
    {
        // A call made straight from the outermost frame: keep the three longest (C0a).
        State::TopCall call{frame.slot, static_cast<uint64_t>(elapsed)};
        for (State::TopCall& top : state.turnTop)
            if (call.ns > top.ns)
                std::swap(call, top);
    }
}

// C0a: "name:us,name:us,name:us" for the three longest calls of the last outermost frame (the last turn), or "-"
// (turn profile off, or no timed call). World thread only, right after the turn.
inline std::string TurnTopCalls()
{
    State const& state = GetState();
    std::string text;
    for (State::TopCall const& top : state.turnTop)
    {
        if (!top.slot || !top.ns || top.slot >= state.slots.size())
            continue;
        if (!text.empty())
            text += ",";
        text += state.slots[top.slot].name + ":" + std::to_string(top.ns / 1000);
    }
    return text.empty() ? std::string("-") : text;
}

inline bool Active()
{
    State const& state = GetState();
    return state.on.load(std::memory_order_relaxed) &&
        std::this_thread::get_id() == state.owner.load(std::memory_order_relaxed);
}

// Times one call of a named AI object (value, trigger, action). The object
// keeps its slot in turnProfSlot, so its name is read only once.
class ObjectScope
{
public:
    template <class Object>
    ObjectScope(Object* object, Kind kind)
    {
        if (!Active())
            return;
        if (!object->turnProfSlot)
            object->turnProfSlot = Resolve(kind, object->getName());
        m_entered = Enter(object->turnProfSlot);
    }
    ~ObjectScope()
    {
        if (m_entered)
            Leave();
    }
    ObjectScope(ObjectScope const&) = delete;
    ObjectScope& operator=(ObjectScope const&) = delete;

private:
    bool m_entered = false;
};

// Adds `count` to a named line's call count without timing anything: for counting things a
// loop already walks ("count ..." lines, only the call counts mean anything). The caller keeps
// the slot (a static). Call only while Active().
inline void AddCount(uint16_t& slot, char const* name, uint64_t count)
{
    if (!slot)
        slot = Resolve(KIND_SECTION, name);
    if (slot)
        GetState().slots[slot].calls += count;
}

// Times a named stretch of code. The caller keeps the slot (a static).
class SectionScope
{
public:
    SectionScope(uint16_t& slot, char const* name)
    {
        if (!Active())
            return;
        if (!slot)
            slot = Resolve(KIND_SECTION, name);
        m_entered = Enter(slot);
    }
    ~SectionScope()
    {
        if (m_entered)
            Leave();
    }
    // Books the whole call under another name, once its outcome is known. Only while this scope is the innermost one.
    void Rename(uint16_t& slot, char const* name)
    {
        if (!m_entered)
            return;
        if (!slot)
            slot = Resolve(KIND_SECTION, name);
        State& state = GetState();
        if (slot && state.depth > 0)
            state.stack[state.depth - 1].slot = slot;
    }
    SectionScope(SectionScope const&) = delete;
    SectionScope& operator=(SectionScope const&) = delete;

private:
    bool m_entered = false;
};

// Nothing below it is timed while it lives (a test that times the same code itself).
class Pause
{
public:
    Pause() : m_paused(Active())
    {
        if (m_paused)
            GetState().on.store(false, std::memory_order_relaxed);
    }
    ~Pause()
    {
        if (m_paused)
            GetState().on.store(true, std::memory_order_relaxed);
    }
    Pause(Pause const&) = delete;
    Pause& operator=(Pause const&) = delete;

private:
    bool m_paused;
};

// Times consecutive stretches of one long function: each Next() ends the
// stretch before it and starts the next one; the destructor (any return) or
// Stop() ends the last. Call Next() only at the function's top level, never
// inside a block that holds another scope open.
class SectionSequence
{
public:
    SectionSequence() : m_active(Active()) {}
    ~SectionSequence() { Stop(); }
    SectionSequence(SectionSequence const&) = delete;
    SectionSequence& operator=(SectionSequence const&) = delete;

    void Next(uint16_t& slot, char const* name)
    {
        if (!m_active)
            return;
        Stop();
        if (!slot)
            slot = Resolve(KIND_SECTION, name);
        m_entered = Enter(slot);
    }

    void Stop()
    {
        if (m_entered)
        {
            Leave();
            m_entered = false;
        }
    }

private:
    bool m_active;
    bool m_entered = false;
};

struct ReportLine
{
    char kind;
    std::string name;
    uint64_t calls;
    uint64_t selfUs;
    uint64_t inclusiveUs;
    uint64_t maxUs;
};

// A slot that is listed also when it is not among the `top` costliest.
struct AlwaysListed
{
    char kind; // as in ReportLine
    char const* name;
};

// The window's lines, largest self time first, at most `top` of them plus those in
// `always` that ran, then the counters start again. totalSelfUs is the sum over every slot, listed
// or not, so a reader can tell how much the listed lines cover.
inline std::vector<ReportLine> TakeReport(uint32_t top, uint64_t& totalSelfUs,
    std::vector<AlwaysListed> const& always = {})
{
    State& state = GetState();
    std::vector<ReportLine> lines;
    totalSelfUs = 0;
    for (std::size_t i = 1; i < state.slots.size(); ++i)
    {
        Slot& slot = state.slots[i];
        if (slot.calls)
        {
            totalSelfUs += slot.selfNs / 1000;
            lines.push_back({KindLetter(slot.kind), slot.name, slot.calls,
                slot.selfNs / 1000, slot.inclusiveNs / 1000, slot.maxNs / 1000});
        }
        slot.calls = 0;
        slot.selfNs = 0;
        slot.inclusiveNs = 0;
        slot.maxNs = 0;
    }
    std::sort(lines.begin(), lines.end(), [](ReportLine const& a, ReportLine const& b)
    {
        if (a.selfUs != b.selfUs)
            return a.selfUs > b.selfUs;
        return a.name < b.name;
    });
    if (lines.size() > top)
        lines.erase(std::remove_if(lines.begin() + top, lines.end(), [&always](ReportLine const& line)
        {
            return std::none_of(always.begin(), always.end(), [&line](AlwaysListed const& listed)
            {
                return listed.kind == line.kind && line.name == listed.name;
            });
        }), lines.end());
    return lines;
}

} // namespace turnprof
} // namespace ai
