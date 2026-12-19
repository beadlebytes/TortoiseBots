#pragma once
// Director phase 1, steering (living-world population plan, phase 1; planner 2026-12-19). The policy, plain C++
// (tools/test_population_director.cpp); BotManager gathers the inputs on the world thread and hands the moves to the
// bots' travel targets. AiPlayerbot.LivingWorld (default 0).
// - Adjacency: two zones are neighbours when a walk link of the travel-node graph crosses between them (built in
//   memory at startup, no DB write).
// - Demand: a real player's zone Z wants zoneTarget bots, each neighbour of Z neighbourTarget; several players: the
//   max per zone.
// - Plan: player zones first (largest shortfall first), then the neighbour zones. A player zone draws free bots from
//   its neighbours. A neighbour zone draws from its own neighbours that are not demand zones at or under their own
//   target (so it never takes from the player's zone). Every bot moves once a plan; a bot must fit the zone (fits()).
//   At most `budget` moves.

#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace TortoiseBots {
namespace Director {

using Adjacency = std::map<uint32_t, std::set<uint32_t>>;

inline void AddLink(Adjacency& adj, uint32_t a, uint32_t b)
{
    if (!a || !b || a == b)
        return;
    adj[a].insert(b);
    adj[b].insert(a);
}

inline uint32_t PairCount(Adjacency const& adj)
{
    uint32_t n = 0;
    for (auto const& kv : adj)
        n += static_cast<uint32_t>(kv.second.size());
    return n / 2;
}

struct Targets
{
    uint32_t zone = 60;
    uint32_t neighbour = 25;
};

// zone -> wanted bots. Player zones get Targets::zone, their neighbours Targets::neighbour; the max wins.
inline std::map<uint32_t, uint32_t> Demand(std::vector<uint32_t> const& playerZones, Adjacency const& adj, Targets t)
{
    std::map<uint32_t, uint32_t> demand;
    auto want = [&demand](uint32_t zone, uint32_t n)
    {
        if (!zone)
            return;
        uint32_t& d = demand[zone];
        d = std::max(d, n);
    };
    for (uint32_t z : playerZones)
    {
        want(z, t.zone);
        auto const it = adj.find(z);
        if (it != adj.end())
            for (uint32_t n : it->second)
                want(n, t.neighbour);
    }
    return demand;
}

struct FreeBot
{
    uint32_t guid = 0;
    uint32_t zone = 0;
    uint32_t level = 0;
    bool horde = false;
};

struct Move
{
    uint32_t guid = 0;
    uint32_t from = 0;
    uint32_t to = 0;
};

// fits(zone, level, horde): may a bot of this level and faction be sent to zone (level band, no capital, not an
// enemy home zone). have: bots in each zone now, plus those already on their way.
inline std::vector<Move> Plan(std::map<uint32_t, uint32_t> const& demand, std::set<uint32_t> const& playerZones,
    std::map<uint32_t, uint32_t> have, std::vector<FreeBot> const& free, Adjacency const& adj,
    std::function<bool(uint32_t, uint32_t, bool)> const& fits, uint32_t budget)
{
    std::vector<Move> moves;
    if (!budget)
        return moves;
    auto haveOf = [&have](uint32_t z) { auto const it = have.find(z); return it == have.end() ? 0u : it->second; };
    auto wantOf = [&demand](uint32_t z) { auto const it = demand.find(z); return it == demand.end() ? 0u : it->second; };
    // Order: player zones, then neighbours (their shortfall read after the player zones took their bots); each by
    // shortfall, largest first, then zone id.
    std::set<uint32_t> used;
    for (int tierIndex = 0; tierIndex < 2; ++tierIndex)
    {
        std::vector<std::pair<uint32_t, uint32_t>> tier; // shortfall, zone
        for (auto const& kv : demand)
        {
            uint32_t const h = haveOf(kv.first);
            if (h < kv.second && (playerZones.count(kv.first) != 0) == (tierIndex == 0))
                tier.emplace_back(kv.second - h, kv.first);
        }
        std::sort(tier.begin(), tier.end(), [](auto const& a, auto const& b)
            { return a.first != b.first ? a.first > b.first : a.second < b.second; });
        for (auto const& entry : tier)
        {
            uint32_t const to = entry.second;
            bool const isPlayerZone = playerZones.count(to) != 0;
            auto const adjIt = adj.find(to);
            if (adjIt == adj.end())
                continue;
            // Donor zones, the fullest first.
            std::vector<std::pair<uint32_t, uint32_t>> donors; // have, zone
            for (uint32_t n : adjIt->second)
            {
                if (playerZones.count(n))
                    continue; // never take from a player's zone
                if (!isPlayerZone && demand.count(n) && haveOf(n) <= wantOf(n))
                    continue; // a neighbour zone keeps its own share
                donors.emplace_back(haveOf(n), n);
            }
            std::sort(donors.begin(), donors.end(), [](auto const& a, auto const& b)
                { return a.first != b.first ? a.first > b.first : a.second < b.second; });
            for (auto const& donor : donors)
            {
                for (FreeBot const& bot : free)
                {
                    if (haveOf(to) >= wantOf(to) || moves.size() >= budget)
                        break;
                    if (bot.zone != donor.second || used.count(bot.guid) || !fits(to, bot.level, bot.horde))
                        continue;
                    if (!isPlayerZone && demand.count(donor.second) && haveOf(donor.second) <= wantOf(donor.second))
                        break; // the donor neighbour reached its own share
                    used.insert(bot.guid);
                    moves.push_back({bot.guid, donor.second, to});
                    ++have[to];
                    if (have[donor.second])
                        --have[donor.second];
                }
            }
            if (moves.size() >= budget)
                return moves;
        }
    }
    return moves;
}

// The minute's "director demand=<zone>:<target>/<have>,... steered=<n> arrived=<n> expired=<n> enRoute=<n> left=<n>
// stayed=<n>" (have includes the bots on their way; left/stayed: arrivals that left the zone within kWatchMs, or
// were still in it then; planner's phase 1b gate: build "stay" if left > 30% of left+stayed).
constexpr uint32_t kWatchMs = 20 * 60 * 1000;
inline std::string Line(std::map<uint32_t, uint32_t> const& demand, std::map<uint32_t, uint32_t> const& have,
    uint32_t steered, uint32_t arrived, uint32_t expired, uint32_t enRoute, uint32_t left = 0, uint32_t stayed = 0)
{
    std::string line = "director demand=";
    bool first = true;
    for (auto const& kv : demand)
    {
        auto const it = have.find(kv.first);
        line += (first ? "" : ",") + std::to_string(kv.first) + ":" + std::to_string(kv.second) + "/" +
            std::to_string(it == have.end() ? 0 : it->second);
        first = false;
    }
    if (first)
        line += "-";
    line += " steered=" + std::to_string(steered) + " arrived=" + std::to_string(arrived) + " expired=" +
        std::to_string(expired) + " enRoute=" + std::to_string(enRoute) + " left=" + std::to_string(left) + " stayed=" +
        std::to_string(stayed);
    return line;
}

// Moves earned since the last plan: credit grows by perSecond each second, capped at capMoves; whole moves are taken.
inline uint32_t TakeBudget(double& credit, double perSecond, uint32_t elapsedMs, double capMoves)
{
    credit = std::min(capMoves, credit + perSecond * elapsedMs / 1000.0);
    if (credit < 1.0)
        return 0;
    uint32_t const whole = static_cast<uint32_t>(credit);
    credit -= whole;
    return whole;
}

} // namespace Director
} // namespace TortoiseBots
