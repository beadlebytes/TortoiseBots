#pragma once
// Director phase 0, the census (living-world population plan, phase 0; planner 2026-12-19). Read-only: every
// AiPlayerbot.LivingCensusLogMinutes (0 = off) one summary line and one line per zone with bots:
//   "census bots=<n> a=<n> h=<n> zones=<n> players=<name>@<zone>(<id>),... top10=<zone>(<id>):<n>,..."
//   "census zone=<id> name=<zone> bots=<n> a=<n> h=<n> bands=1-5:<a>/<h>,6-10:<a>/<h>,..."
// Zone names have spaces as '_'. Level bands: 1-5, 6-10, ... 56-59, and 60 alone (13 bands, the plan's supply
// target); only bands with bots are listed. Zones are sorted by bots, most first. Plain C++
// (tools/test_population_census.cpp); BotManager fills it on the world thread.

#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace TortoiseBots {
namespace Census {

constexpr uint32_t kBands = 13;

inline uint32_t BandOf(uint32_t level)
{
    if (level >= 60)
        return 12;
    if (level < 1)
        level = 1;
    return (level - 1) / 5;
}

inline std::string BandName(uint32_t band)
{
    if (band >= 12)
        return "60";
    return std::to_string(band * 5 + 1) + "-" + std::to_string(band == 11 ? 59 : band * 5 + 5);
}

struct ZoneCount
{
    uint32_t alliance = 0, horde = 0;
    uint32_t bands[kBands][2] = {}; // [band][0 alliance, 1 horde]
    uint32_t Total() const { return alliance + horde; }
};

struct Snapshot
{
    std::map<uint32_t, ZoneCount> zones;
    std::vector<std::pair<std::string, uint32_t>> players; // real player name, zone id

    void AddBot(uint32_t zone, bool horde, uint32_t level)
    {
        ZoneCount& z = zones[zone];
        (horde ? z.horde : z.alliance) += 1;
        z.bands[BandOf(level)][horde ? 1 : 0] += 1;
    }
    void AddPlayer(std::string const& name, uint32_t zone) { players.emplace_back(name, zone); }

    // The lines, the summary first. zoneName: the zone's name ("-" when unknown).
    std::vector<std::string> Lines(std::function<std::string(uint32_t)> const& zoneName) const
    {
        auto clean = [](std::string s)
        {
            std::replace(s.begin(), s.end(), ' ', '_');
            return s.empty() ? std::string("-") : s;
        };
        std::vector<std::pair<uint32_t, uint32_t>> order; // bots, zone
        uint32_t a = 0, h = 0;
        for (auto const& kv : zones)
        {
            order.emplace_back(kv.second.Total(), kv.first);
            a += kv.second.alliance;
            h += kv.second.horde;
        }
        std::sort(order.begin(), order.end(), [](auto const& x, auto const& y)
            { return x.first != y.first ? x.first > y.first : x.second < y.second; });
        std::string head = "census bots=" + std::to_string(a + h) + " a=" + std::to_string(a) + " h=" +
            std::to_string(h) + " zones=" + std::to_string(zones.size()) + " players=";
        for (size_t i = 0; i < players.size(); ++i)
            head += (i ? "," : "") + clean(players[i].first) + "@" + clean(zoneName(players[i].second)) + "(" +
                std::to_string(players[i].second) + ")";
        if (players.empty())
            head += "-";
        head += " top10=";
        for (size_t i = 0; i < order.size() && i < 10; ++i)
            head += (i ? "," : "") + clean(zoneName(order[i].second)) + "(" + std::to_string(order[i].second) + "):" +
                std::to_string(order[i].first);
        if (order.empty())
            head += "-";
        std::vector<std::string> out{head};
        for (auto const& o : order)
        {
            ZoneCount const& z = zones.at(o.second);
            std::string line = "census zone=" + std::to_string(o.second) + " name=" + clean(zoneName(o.second)) +
                " bots=" + std::to_string(z.Total()) + " a=" + std::to_string(z.alliance) + " h=" +
                std::to_string(z.horde) + " bands=";
            bool first = true;
            for (uint32_t b = 0; b < kBands; ++b)
            {
                if (!z.bands[b][0] && !z.bands[b][1])
                    continue;
                line += (first ? "" : ",") + BandName(b) + ":" + std::to_string(z.bands[b][0]) + "/" +
                    std::to_string(z.bands[b][1]);
                first = false;
            }
            out.push_back(line);
        }
        return out;
    }
};

} // namespace Census
} // namespace TortoiseBots
