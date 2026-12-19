#pragma once

// Planner diag, the long-stuck wave (2026-12-19: 14% of bots repop about 19 min after login): a bot's last 15 minutes,
// one slot a minute, for the UnstuckTrip row (UnstuckAction.cpp): how many AI updates (turns) it got, and where it was
// at the start of each minute, so the row can say how far it moved. Pure: kept by PlayerbotAI (one per bot, written
// only by its own turn), tested by tools/test_recent_window.cpp.

#include <cmath>
#include <cstdint>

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

} // namespace TortoiseBots
