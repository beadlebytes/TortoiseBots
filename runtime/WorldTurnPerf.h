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


// --- The zone sample (planner, T5.2's zone variant, 2026-12-18 ~8:00 PM): once a minute, on the world thread ---
// A world bot is "interior" at R when 8 compass points at R yd all read its zone (an unloaded point: not known). Turns
// are put on the zone the last sample read for the bot. The expected parallel factor: interior turns / the largest
// zone's interior turns. And three kinds of event from inside a world bot turn (InWorldTurn, the world thread):
// creature kills by a bot (any thread, on a continent: WorldBotKillCount), casts that add a creature or a game object to the Map (Map::Add's proxy: the core has no
// add hook without Eluna), and teleports (far, near past 533 yd, taxi).

constexpr float kInteriorNearYd = 250.0f;
constexpr float kInteriorFarYd = 533.0f;

// The world thread is inside a world bot's turn (BotManager's serveTurn sets it; thread-local, so a map thread's
// event never counts).
inline bool& InWorldTurn()
{
    thread_local bool inTurn = false;
    return inTurn;
}

// What a spell effect adds to the Map: 0 nothing, 1 a creature (summons, pets, totems, a tamed pet), 2 a game object.
// SpellDefines.h numbers.
inline uint32_t MapAddOfEffect(uint32_t effect)
{
    switch (effect)
    {
        case 28: case 41: case 42: case 55: case 56: case 73: case 74: case 87: case 88: case 89: case 90: case 97:
        case 109: case 112:
            return 1; // SUMMON, SUMMON_WILD, SUMMON_GUARDIAN, TAME_CREATURE, SUMMON_PET, SUMMON_POSSESSED, SUMMON_TOTEM,
                      // SUMMON_TOTEM_SLOT1-4, SUMMON_CRITTER, SUMMON_DEAD_PET, SUMMON_DEMON
        case 50: case 76: case 81: case 83: case 104: case 105: case 106: case 107:
            return 2; // TRANS_DOOR, SUMMON_OBJECT_WILD, CREATE_HOUSE, DUEL (the flag), SUMMON_OBJECT_SLOT1-4
        default:
            return 0;
    }
}

// What a probe reads at a point whose grid is not loaded (Terrain.Preload 0: nothing loads terrain for the probe).
constexpr uint32_t kUnloadedZone = 0xFFFFFFFFu;

// A ring of 8 compass points at R: Edge, a loaded point reads another zone (the first one ends the ring); Interior,
// all 8 read the bot's zone; Unloaded, every loaded point reads the bot's zone but at least one is not loaded (not
// known: the planner reads the interior share as a floor, and among loaded rings as the estimate).
enum class Ring : uint8_t { Edge, Interior, Unloaded };

// probe(i) reads the zone at compass point i (0-7), or kUnloadedZone; probes counts the reads.
template <class Probe>
inline Ring RingAt(uint32_t zone, Probe&& probe, uint32_t& probes)
{
    if (!zone)
        return Ring::Edge;
    bool unloaded = false;
    for (int i = 0; i < 8; ++i)
    {
        ++probes;
        uint32_t const read = probe(i);
        if (read == kUnloadedZone)
            unloaded = true;
        else if (read != zone)
            return Ring::Edge;
    }
    return unloaded ? Ring::Unloaded : Ring::Interior;
}

struct BotZone
{
    uint32_t mapId = 0;
    uint32_t zone = 0;
    Ring nearRing = Ring::Edge; // at kInteriorNearYd
    Ring farRing = Ring::Edge;  // at kInteriorFarYd: only probed when the near ring is Interior (the far disk holds the
                                // near one); an Unloaded near ring makes it Unloaded (not known), an Edge one Edge
};

// The far ring from the near one: probe(...) only when the near ring is Interior.
template <class Probe>
inline Ring FarRingAt(Ring nearRing, uint32_t zone, Probe&& probe, uint32_t& probes)
{
    if (nearRing != Ring::Interior)
        return nearRing;
    return RingAt(zone, probe, probes);
}

struct ZoneWindow
{
    // The sample (replaced each minute) and the turns since.
    std::map<uint32_t, BotZone> bots;            // guid low -> its zone
    uint32_t probes = 0;
    std::map<uint32_t, uint32_t> mapBots;        // map id -> world bots in the sample
    std::map<uint32_t, uint32_t> mapTurns;       // map id -> world turns
    std::map<uint32_t, uint32_t> zoneTurns;      // zone -> turns (0: not sampled yet)
    std::map<uint32_t, uint32_t> zoneNearTurns;  // zone -> interior turns at the near R
    std::map<uint32_t, uint32_t> zoneFarTurns;   // ... at the far R
    uint32_t turns = 0, nearTurns = 0, farTurns = 0;
    uint32_t nearUnloadedTurns = 0, farUnloadedTurns = 0; // turns of bots whose ring is not known (unloaded points)
    uint32_t kills = 0, addCreature = 0, addObject = 0, tpFar = 0, tpNearFar = 0, taxi = 0;

    void AddTurn(uint32_t guidLow, uint32_t mapId)
    {
        ++turns;
        ++mapTurns[mapId];
        auto const it = bots.find(guidLow);
        uint32_t const zone = it == bots.end() ? 0 : it->second.zone;
        ++zoneTurns[zone];
        if (it == bots.end())
            return;
        if (it->second.nearRing == Ring::Interior)
        {
            ++nearTurns;
            ++zoneNearTurns[zone];
        }
        else if (it->second.nearRing == Ring::Unloaded)
            ++nearUnloadedTurns;
        if (it->second.farRing == Ring::Interior)
        {
            ++farTurns;
            ++zoneFarTurns[zone];
        }
        else if (it->second.farRing == Ring::Unloaded)
            ++farUnloadedTurns;
    }

    // A new sample starts: the turn counts and events of the last minute go (Line read them first).
    void StartSample()
    {
        bots.clear();
        mapBots.clear();
        probes = 0;
        mapTurns.clear();
        zoneTurns.clear();
        zoneNearTurns.clear();
        zoneFarTurns.clear();
        turns = nearTurns = farTurns = 0;
        nearUnloadedTurns = farUnloadedTurns = 0;
        kills = addCreature = addObject = tpFar = tpNearFar = taxi = 0;
    }

    void AddBot(uint32_t guidLow, BotZone const& z)
    {
        bots[guidLow] = z;
        ++mapBots[z.mapId];
    }

    static uint32_t MaxOf(std::map<uint32_t, uint32_t> const& m)
    {
        uint32_t best = 0;
        for (auto const& e : m)
            best = std::max(best, e.second);
        return best;
    }

    // factor x10: interior turns / the largest zone's interior turns (0 when none).
    static uint32_t Factor10(uint32_t interior, std::map<uint32_t, uint32_t> const& byZone)
    {
        uint32_t const top = MaxOf(byZone);
        return top ? interior * 10 / top : 0;
    }

    std::string Line() const
    {
        std::string line = "BOTPERF world zones bots=" + std::to_string(bots.size()) + " maps=";
        bool first = true;
        std::map<uint32_t, std::pair<uint32_t, uint32_t>> perMap; // map -> bots, turns
        for (auto const& m : mapBots)
            perMap[m.first].first = m.second;
        for (auto const& m : mapTurns)
            perMap[m.first].second = m.second;
        for (auto const& m : perMap)
        {
            line += (first ? "" : ",") + std::to_string(m.first) + ":" + std::to_string(m.second.first) + "/" +
                std::to_string(m.second.second);
            first = false;
        }
        if (first)
            line += "-";
        std::vector<std::pair<uint32_t, uint32_t>> zones(zoneTurns.begin(), zoneTurns.end());
        std::sort(zones.begin(), zones.end(), [](auto const& a, auto const& b)
            { return a.second != b.second ? a.second > b.second : a.first < b.first; });
        auto pct = [&](uint32_t part) { return std::to_string(turns ? part * 100 / turns : 0u); };
        auto tenth = [](uint32_t x10) { return std::to_string(x10 / 10) + "." + std::to_string(x10 % 10); };
        line += " turns=" + std::to_string(turns) + " zones=" + std::to_string(zones.size()) + " zoneMaxPct=" +
            pct(zones.empty() ? 0u : zones.front().second) + " topZones=";
        first = true;
        for (std::size_t i = 0; i < zones.size() && i < 10; ++i)
        {
            line += (first ? "" : ",") + std::to_string(zones[i].first) + ":" + std::to_string(zones[i].second);
            first = false;
        }
        if (first)
            line += "-";
        // The share among turns whose ring is known (all 8 points loaded or a real mismatch): the estimate.
        auto pctOf = [](uint32_t part, uint32_t whole) { return std::to_string(whole ? part * 100 / whole : 0u); };
        uint32_t unloadedNear = 0, unloadedFar = 0;
        for (auto const& b : bots)
        {
            unloadedNear += b.second.nearRing == Ring::Unloaded ? 1u : 0u;
            unloadedFar += b.second.farRing == Ring::Unloaded ? 1u : 0u;
        }
        line += " interior250Pct=" + pct(nearTurns) + " interior533Pct=" + pct(farTurns) + " unloaded250=" +
            std::to_string(unloadedNear) + " unloaded533=" + std::to_string(unloadedFar) + " loaded250Pct=" +
            pctOf(nearTurns, turns - nearUnloadedTurns) + " loaded533Pct=" + pctOf(farTurns, turns - farUnloadedTurns) +
            " factor250=" +
            tenth(Factor10(nearTurns, zoneNearTurns)) + " factor533=" + tenth(Factor10(farTurns, zoneFarTurns)) +
            " kills=" + std::to_string(kills) + " addCreature=" + std::to_string(addCreature) + " addObject=" +
            std::to_string(addObject) + " tpFar=" + std::to_string(tpFar) + " tpNear533=" + std::to_string(tpNearFar) +
            " taxi=" + std::to_string(taxi) + " probesPerBot=" +
            tenth(bots.empty() ? 0u : static_cast<uint32_t>(probes * 10 / bots.size()));
        return line;
    }
};

} // namespace WorldTurnPerf
} // namespace TortoiseBots
