#pragma once
// T5.0 (01 Tasks/Bot module - T5 parallel world bot turns.md): the "BOTPERF world" baseline, measurement only.
// World (non-instanced map) bot turns in one BOTPERF window: how many, their cost and lateness, and how they spread
// over continents and over the core's MTCells bands, the batch-key candidate of T5.2. Pure (no core types):
// BotManager feeds it and prints Line(); tools/test_world_turn_perf.cpp.
//
// The band is the core's own maths (Map::UpdateActiveCellsCallback, Map.cpp:815-865): a cell row y belongs to band
// y / safeDistCells, with safeDistCells = MapUpdate.Continents.MTCells.SafeDistance / SIZE_OF_GRID_CELL + 1 (float
// division, then truncated to int). The core runs the bands in two steps, even then odd, so neighbouring bands never
// update together; the even/odd split below is that step.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace TortoiseBots
{
namespace WorldTurnPerf
{

// The core's band of a cell row (cellY in [0, TOTAL_NUMBER_OF_CELLS_PER_MAP)). cellSizeYd: SIZE_OF_GRID_CELL.
inline uint32_t MtCellsBand(uint32_t cellY, uint32_t safeDistanceYd, float cellSizeYd)
{
    int const safeDistCells = static_cast<int>(safeDistanceYd / cellSizeYd + 1);
    return safeDistCells > 0 ? cellY / static_cast<uint32_t>(safeDistCells) : 0;
}

// A world turn's key for the window, carried on the due turn: 0 = not a world turn (or the line is off); else
// (map id << 16) | (band + 1). Map ids and bands both fit 16 bits (bands: at most 512 cell rows).
inline uint32_t PackKey(uint32_t mapId, uint32_t band)
{
    return ((mapId & 0xFFFFu) << 16) | ((band + 1) & 0xFFFFu);
}
inline uint32_t KeyMap(uint32_t key) { return key >> 16; }
inline uint32_t KeyBand(uint32_t key) { return (key & 0xFFFFu) - 1; }

struct Window
{
    uint32_t turns = 0;
    uint64_t usSum = 0;
    uint32_t usMax = 0;
    uint64_t lateMsSum = 0;
    uint32_t lateMsMax = 0;
    uint64_t botPasses = 0;                  // world bots counted each pass (live world bots = botPasses / passes)
    std::map<uint32_t, uint32_t> mapTurns;   // map id -> turns
    std::map<uint32_t, uint32_t> bandTurns;  // key (map, band) -> turns
    uint32_t evenTurns = 0;                  // turns in even bands (the core's step 0), the rest are odd
    // T5.2's revised key (planner): the Map object, the core's continent part (MapManager GetContinentInstanceId):
    // (map id << 32 | instance id) -> turns.
    std::map<uint64_t, uint32_t> mapObjTurns;

    void AddTurn(uint32_t key, uint32_t turnUs, uint32_t lateMs, uint32_t instanceId = 0)
    {
        if (!key)
            return;
        ++turns;
        usSum += turnUs;
        usMax = std::max(usMax, turnUs);
        lateMsSum += lateMs;
        lateMsMax = std::max(lateMsMax, lateMs);
        ++mapTurns[KeyMap(key)];
        ++bandTurns[key];
        ++mapObjTurns[(static_cast<uint64_t>(KeyMap(key)) << 32) | instanceId];
        if (KeyBand(key) % 2 == 0)
            ++evenTurns;
    }

    void Reset() { *this = Window(); }

    // One line. passes: the window's passes; passUsSum: the window's whole pass time (the world share's base);
    // topBands: how many of the busiest bands to name.
    std::string Line(uint32_t passes, uint64_t passUsSum, std::size_t topBands = 8) const
    {
        char buf[512];
        uint32_t const share10 = passUsSum ? static_cast<uint32_t>(usSum * 1000 / passUsSum) : 0; // per mille
        std::vector<std::pair<uint32_t, uint32_t>> bands(bandTurns.begin(), bandTurns.end());
        std::sort(bands.begin(), bands.end(), [](auto const& a, auto const& b)
            { return a.second != b.second ? a.second > b.second : a.first < b.first; });
        uint32_t const bandMax = bands.empty() ? 0 : bands.front().second;
        std::snprintf(buf, sizeof(buf),
            "BOTPERF world bots=%u turns=%u usPerTurn=%u usMax=%u worldUs=%llu passShare=%u.%u%% turnLateAvgMs=%u "
            "turnLateMaxMs=%u bands=%u bandMaxPct=%u evenTurns=%u oddTurns=%u",
            passes ? static_cast<uint32_t>(botPasses / passes) : 0u, turns,
            turns ? static_cast<uint32_t>(usSum / turns) : 0u, usMax, static_cast<unsigned long long>(usSum),
            share10 / 10, share10 % 10, turns ? static_cast<uint32_t>(lateMsSum / turns) : 0u, lateMsMax,
            static_cast<uint32_t>(bandTurns.size()), turns ? bandMax * 100 / turns : 0u, evenTurns,
            turns - evenTurns);
        std::string line = buf;
        line += " maps=";
        bool first = true;
        for (auto const& m : mapTurns)
        {
            line += (first ? "" : ",") + std::to_string(m.first) + ":" + std::to_string(m.second);
            first = false;
        }
        if (first)
            line += "-";
        line += " topBands=";
        first = true;
        for (std::size_t i = 0; i < bands.size() && i < topBands; ++i)
        {
            line += (first ? "" : ",") + std::to_string(KeyMap(bands[i].first)) + "/" +
                std::to_string(KeyBand(bands[i].first)) + ":" + std::to_string(bands[i].second);
            first = false;
        }
        if (first)
            line += "-";
        // The Map objects (T5.2's key): how many, the busiest one's share, and the busiest (map/instance:turns).
        std::vector<std::pair<uint64_t, uint32_t>> objs(mapObjTurns.begin(), mapObjTurns.end());
        std::sort(objs.begin(), objs.end(), [](auto const& a, auto const& b)
            { return a.second != b.second ? a.second > b.second : a.first < b.first; });
        uint32_t const objMax = objs.empty() ? 0 : objs.front().second;
        line += " mapObjCount=" + std::to_string(objs.size()) + " mapObjMaxPct=" +
            std::to_string(turns ? objMax * 100 / turns : 0u) + " mapObjs=";
        first = true;
        for (std::size_t i = 0; i < objs.size() && i < topBands; ++i)
        {
            line += (first ? "" : ",") + std::to_string(objs[i].first >> 32) + "/" +
                std::to_string(objs[i].first & 0xFFFFFFFFu) + ":" + std::to_string(objs[i].second);
            first = false;
        }
        if (first)
            line += "-";
        return line;
    }
};

} // namespace WorldTurnPerf
} // namespace TortoiseBots
