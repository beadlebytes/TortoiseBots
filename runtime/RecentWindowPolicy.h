#pragma once

// Planner diag, the long-stuck wave (2026-12-19: 14% of bots repop about 19 min after login): a bot's last 15 minutes,
// one slot a minute, for the UnstuckTrip row (UnstuckAction.cpp): how many AI updates (turns) it got, and where it was
// at the start of each minute, so the row can say how far it moved. Pure: kept by PlayerbotAI (one per bot, written
// only by its own turn), tested by tools/test_recent_window.cpp.

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

namespace TortoiseBots {

struct RecentWindow
{
    static constexpr std::uint32_t kMinutes = 15;

    std::uint32_t minute[kMinutes] = {}; // the minute + 1 the slot holds; 0 = empty
    std::uint16_t turns[kMinutes] = {};
    std::uint32_t mapId[kMinutes] = {};
    float x[kMinutes] = {};
    float y[kMinutes] = {};

    // One turn at minute nowMin (time / 60); the slot's position is the minute's first.
    void Note(std::uint32_t nowMin, std::uint32_t map, float px, float py)
    {
        std::uint32_t const s = nowMin % kMinutes;
        if (minute[s] != nowMin + 1)
        {
            minute[s] = nowMin + 1;
            turns[s] = 0;
            mapId[s] = map;
            x[s] = px;
            y[s] = py;
        }
        if (turns[s] < 0xFFFFu)
            ++turns[s];
    }

    // A slot of the last kMinutes minutes, this one included.
    bool Live(std::uint32_t i, std::uint32_t nowMin) const
    {
        return minute[i] && minute[i] <= nowMin + 1 && nowMin + 1 - minute[i] < kMinutes;
    }

    std::uint32_t Turns(std::uint32_t nowMin) const
    {
        std::uint32_t sum = 0;
        for (std::uint32_t i = 0; i < kMinutes; ++i)
            if (Live(i, nowMin))
                sum += turns[i];
        return sum;
    }

    // From the oldest live minute to (map, px, py): path = the minute starts' steps summed (a map change ends the sum
    // and starts again), net = the straight line from the oldest one on this map. -1 when no live slot is on this map.
    void Moved(std::uint32_t nowMin, std::uint32_t map, float px, float py, float& path, float& net) const
    {
        path = -1.0f;
        net = -1.0f;
        bool have = false;
        float lastX = 0.0f, lastY = 0.0f;
        for (std::uint32_t age = kMinutes; age-- > 0;)
        {
            if (age > nowMin)
                continue;
            std::uint32_t const m = nowMin - age;
            std::uint32_t const s = m % kMinutes;
            if (!Live(s, nowMin) || minute[s] != m + 1)
                continue;
            if (mapId[s] != map)
            {
                have = false;
                continue;
            }
            if (!have)
            {
                have = true;
                path = 0.0f;
                net = std::sqrt((px - x[s]) * (px - x[s]) + (py - y[s]) * (py - y[s]));
            }
            else
                path += std::sqrt((x[s] - lastX) * (x[s] - lastX) + (y[s] - lastY) * (y[s] - lastY));
            lastX = x[s];
            lastY = y[s];
        }
        if (have)
            path += std::sqrt((px - lastX) * (px - lastX) + (py - lastY) * (py - lastY));
    }
};

// Planner diag, H-mover (R145 split, 2026-12-19): what became of the travel mover, the travel chooser and the grind
// puller each time they were queued, over the bot's last 15 minutes. Executed, failed, impossible, vetoed (a
// multiplier zeroed it or a failure backoff dropped it), useless, prerequisites pushed first, and pre-empted (still
// queued when another action executed and ended the turn: counted once a turn).
constexpr std::uint32_t kWatchedActions = 3;
inline char const* WatchedActionKey(std::uint32_t a)
{
    static char const* const keys[kWatchedActions] = { "move", "choose", "attack" };
    return a < kWatchedActions ? keys[a] : "?";
}

// The watched action's index, -1 for any other name.
inline int WatchedAction(std::string const& name)
{
    if (name.empty())
        return -1;
    switch (name[0])
    {
        case 'm': return name == "move to travel target" ? 0 : -1;
        case 'c': return name == "choose travel target" ? 1 : -1;
        case 'a': return name == "attack anything" ? 2 : -1;
        default: return -1;
    }
}

enum RecentOutcome : std::uint8_t
{
    RO_EXECUTED, RO_FAILED, RO_IMPOSSIBLE, RO_VETOED, RO_USELESS, RO_PREREQ, RO_PREEMPTED, RO_COUNT
};

// The engine's outcome letter (Engine::NoteOutcome) as a RecentOutcome; zeroed = an 'I' whose action was possible
// (a multiplier made it 0). RO_COUNT for a letter it does not count.
inline RecentOutcome OutcomeOfLetter(char result, bool zeroed)
{
    switch (result)
    {
        case 'O': return RO_EXECUTED;
        case 'F': return RO_FAILED;
        case 'I': return zeroed ? RO_VETOED : RO_IMPOSSIBLE;
        case 'V': return RO_VETOED;
        case 'U': return RO_USELESS;
        case 'P': return RO_PREREQ;
        default: return RO_COUNT;
    }
}

struct RecentOutcomes
{
    static constexpr std::uint32_t kMinutes = RecentWindow::kMinutes;

    std::uint32_t minute[kMinutes] = {}; // the minute + 1 the slot holds; 0 = empty
    std::uint16_t counts[kMinutes][kWatchedActions][RO_COUNT] = {};

    void Note(std::uint32_t nowMin, std::uint32_t action, RecentOutcome outcome)
    {
        if (action >= kWatchedActions || outcome >= RO_COUNT)
            return;
        std::uint32_t const s = nowMin % kMinutes;
        if (minute[s] != nowMin + 1)
        {
            minute[s] = nowMin + 1;
            for (auto& perAction : counts[s])
                for (auto& n : perAction)
                    n = 0;
        }
        if (counts[s][action][outcome] < 0xFFFFu)
            ++counts[s][action][outcome];
    }

    bool Live(std::uint32_t i, std::uint32_t nowMin) const
    {
        return minute[i] && minute[i] <= nowMin + 1 && nowMin + 1 - minute[i] < kMinutes;
    }

    std::uint32_t Sum(std::uint32_t nowMin, std::uint32_t action, RecentOutcome outcome) const
    {
        std::uint32_t sum = 0;
        if (action >= kWatchedActions || outcome >= RO_COUNT)
            return 0;
        for (std::uint32_t i = 0; i < kMinutes; ++i)
            if (Live(i, nowMin))
                sum += counts[i][action][outcome];
        return sum;
    }

    // "move=x1/f0/i2/v0/u5/p0/q40 choose=... attack=..." (x executed, f failed, i impossible, v vetoed, u useless,
    // p prerequisites first, q pre-empted).
    std::string Format(std::uint32_t nowMin) const
    {
        std::string out;
        char part[96];
        for (std::uint32_t a = 0; a < kWatchedActions; ++a)
        {
            std::snprintf(part, sizeof(part), "%s%s=x%u/f%u/i%u/v%u/u%u/p%u/q%u", a ? " " : "", WatchedActionKey(a),
                Sum(nowMin, a, RO_EXECUTED), Sum(nowMin, a, RO_FAILED), Sum(nowMin, a, RO_IMPOSSIBLE),
                Sum(nowMin, a, RO_VETOED), Sum(nowMin, a, RO_USELESS), Sum(nowMin, a, RO_PREREQ),
                Sum(nowMin, a, RO_PREEMPTED));
            out += part;
        }
        return out;
    }
};

} // namespace TortoiseBots
