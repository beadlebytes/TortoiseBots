#pragma once
// M-near (planner 2026-12-19, T5 "World north star": the illusion of a 10k-player server, so the bots near a player
// matter and far bots should be cheap). Measurement only, AiPlayerbot.BotPerfNear (default 0).
// Once a minute, one line per real (network) player:
//   "MNEAR player=<name> map=<id> zone=<id> nearYd=<yd> bots=<avg> active=<pct> turnsPerS=<n.n> usPerTurn=<us>
//    lateAvgMs=<ms> lateMaxMs=<ms>"
// bots= the average count of pool bots within nearYd of the player AND in its zone, sampled once a second;
// active= their share whose turn kind is not idle (TurnKinds::StateOf != StateIdle: combat, run, busy, other);
// turnsPerS, usPerTurn, late*: the turns those bots took in the window (a bot near two players counts for the first).
// World thread only (BotManager's pool pass). Plain C++ (tools/test_near_perf.cpp).

#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace TortoiseBots {
namespace NearPerf {

constexpr uint32_t kDefaultNearYd = 250;

struct PlayerStats
{
    std::string name;
    uint32_t mapId = 0;
    uint32_t zone = 0;
    uint32_t samples = 0;       // once-a-second samples the player was in
    uint64_t botSamples = 0;    // near bots summed over the samples
    uint64_t activeSamples = 0; // ... of them not idle
    uint64_t turns = 0;
    uint64_t turnUs = 0;
    uint64_t lateMsSum = 0;
    uint32_t lateMsMax = 0;
};

struct Window
{
    std::map<uint32_t, PlayerStats> players; // by the real player's guid low

    // A sample starts for this player (once per player per sample).
    void Seen(uint32_t player, std::string const& name, uint32_t mapId, uint32_t zone)
    {
        PlayerStats& p = players[player];
        p.name = name;
        p.mapId = mapId;
        p.zone = zone;
        ++p.samples;
    }
    void SampleBot(uint32_t player, bool active)
    {
        PlayerStats& p = players[player];
        ++p.botSamples;
        if (active)
            ++p.activeSamples;
    }
    void AddTurn(uint32_t player, uint32_t turnUs, uint32_t lateMs)
    {
        if (!player)
            return;
        PlayerStats& p = players[player];
        ++p.turns;
        p.turnUs += turnUs;
        p.lateMsSum += lateMs;
        if (lateMs > p.lateMsMax)
            p.lateMsMax = lateMs;
    }
    std::vector<std::string> Lines(uint32_t windowMs, uint32_t nearYd) const
    {
        std::vector<std::string> out;
        for (auto const& kv : players)
        {
            PlayerStats const& p = kv.second;
            if (!p.samples)
                continue; // turns of a bot whose player left before any sample: nothing to say
            double const bots = static_cast<double>(p.botSamples) / p.samples;
            uint32_t const active = p.botSamples ? static_cast<uint32_t>(p.activeSamples * 100 / p.botSamples) : 0;
            double const perS = windowMs ? p.turns * 1000.0 / windowMs : 0.0;
            char buf[320];
            std::snprintf(buf, sizeof(buf),
                "MNEAR player=%s map=%u zone=%u nearYd=%u bots=%.1f active=%u%% turnsPerS=%.1f usPerTurn=%u "
                "lateAvgMs=%u lateMaxMs=%u",
                p.name.c_str(), p.mapId, p.zone, nearYd, bots, active, perS,
                p.turns ? static_cast<uint32_t>(p.turnUs / p.turns) : 0u,
                p.turns ? static_cast<uint32_t>(p.lateMsSum / p.turns) : 0u, p.lateMsMax);
            out.push_back(buf);
        }
        return out;
    }
    void Reset() { players.clear(); }
};

} // namespace NearPerf
} // namespace TortoiseBots
