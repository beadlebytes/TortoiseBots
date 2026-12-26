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
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "TestAnchor.h"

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

// N1, near density (living world near density plan; Jeff 2026-12-19: 10-15 bots within 200 yd of each real
// player). Counted each director pass, 2D, same map, no grid queries. Near demand goes first in the budget.
struct NearBand
{
    uint32_t min = 10;
    uint32_t max = 15;
};

// LivingNearMin and LivingNearMax as asked: one outside 0-200 counts as its default, a max below the min as the min.
inline NearBand ReadNearBand(long min, long max)
{
    NearBand band;
    if (min >= 0 && min <= 200)
        band.min = static_cast<uint32_t>(min);
    if (max >= 0 && max <= 200)
        band.max = static_cast<uint32_t>(max);
    band.max = std::max(band.min, band.max);
    return band;
}

// Bots a player still wants pulled in: min - near - enRouteNear, and none at or above max (nothing is pushed away).
inline uint32_t NearShort(uint32_t nearNow, uint32_t enRouteNear, NearBand band)
{
    if (nearNow >= band.max)
        return 0;
    uint32_t const have = nearNow + enRouteNear;
    if (have >= band.min)
        return 0;
    // Never past max, whatever min says.
    return std::min(band.min - have, band.max > have ? band.max - have : 0u);
}

// A capital's own band (AiPlayerbot.LivingNearCityMin/Max/Zones): a village stays at LivingNearMin/Max.
struct CityCrowd
{
    NearBand band{0, 0};       // min 0: off, a capital is like any other place
    bool all = true;           // no list: every capital
    std::set<uint32_t> zones;  // the listed capitals (all: empty)
    std::string leftOut;       // list entries that are no capital's zone id, "," between them
};

// zones: zone ids with "," or a space between them. A list with nothing usable in it holds for no capital, not for all.
inline CityCrowd ReadCityCrowd(uint32_t min, uint32_t max, std::string const& zones,
    std::function<bool(uint32_t zone)> const& isCapital)
{
    CityCrowd city;
    city.band.min = min;
    city.band.max = std::max(min, max);
    char const* const between = ", \t\r\n\"";
    for (size_t at = zones.find_first_not_of(between); at != std::string::npos;)
    {
        size_t const end = std::min(zones.find_first_of(between, at), zones.size());
        std::string const entry = zones.substr(at, end - at);
        at = zones.find_first_not_of(between, end);
        city.all = false;
        bool const number = entry.size() <= 9 && entry.find_first_not_of("0123456789") == std::string::npos;
        uint32_t const zone = number ? static_cast<uint32_t>(std::stoul(entry)) : 0;
        if (zone && isCapital(zone))
            city.zones.insert(zone);
        else
            city.leftOut += (city.leftOut.empty() ? "" : ",") + entry;
    }
    return city;
}

// The band a player (or test anchor) in this zone gets.
inline NearBand BandFor(uint32_t zone, bool capital, NearBand village, CityCrowd const& city)
{
    return city.band.min && capital && (city.all || city.zones.count(zone)) ? city.band : village;
}

// The run-switch line's text: "0 (...)" when off, else "<min>-<max> in <every capital|zone ids|no capital> (...)".
inline std::string CityCrowdText(CityCrowd const& city, NearBand village)
{
    std::string const rest = std::to_string(village.min) + "-" + std::to_string(village.max);
    if (!city.band.min)
        return "0 (off: a player in a capital gets " + rest + " bots like anywhere else)";
    std::string in;
    for (uint32_t const zone : city.zones)
        in += (in.empty() ? "zone " : ",") + std::to_string(zone);
    return std::to_string(city.band.min) + "-" + std::to_string(city.band.max) + " in " +
        (city.all ? "every capital" : in.empty() ? "no capital" : in) + " (bots near a player there; " + rest + " elsewhere" +
        (city.leftOut.empty() ? "" : "; not a capital's zone id, left out: " + city.leftOut) + ")";
}

// One toss of LivingNearNeutralSplit: the side one bot is to come from.
struct SideToss
{
    uint32_t id = 0;
    bool horde = false;
};
// Whose bots a player gets next (AiPlayerbot.LivingNearNeutralSplit). None: whoever is next in the order, as without it.
struct SideWish
{
    enum class Rule : uint8_t
    {
        None,
        Split,   // by a toss for each bot (SideTosses); the other one when none of that side can be taken
        Own,     // that side alone: inside a town of one side
        OwnFirst // that side, and the other one when none of it can be taken: around such a town
    };
    Rule rule = Rule::None;
    bool horde = false;        // Own, OwnFirst
    uint32_t alliancePct = 50;    // Split: the odds of the Alliance, 1 to 100
    std::vector<SideToss> tosses; // Split: the open ones, first one first
    // For the n-th bot of a pass (from 0). Without a toss for it none is asked for.
    bool Asks(size_t n) const { return rule != Rule::Split || n < tosses.size(); }
    bool Horde(size_t n) const { return rule == Rule::Split ? tosses[n].horde : horde; }
    uint32_t Toss(size_t n) const { return rule == Rule::Split ? tosses[n].id : 0; }
};

struct NearPlayer
{
    uint32_t guid = 0; // guidLow (0: the test anchor)
    uint32_t map = 0;
    float x = 0, y = 0;
    uint32_t zone = 0;
    uint32_t shortBy = 0; // NearShort
    float z = 0;
    uint32_t ofMin = 0; // the minimum it is short of, to serve by the share missing (LivingNearTowns); 0: by the number
    SideWish wish;
    uint32_t openTown = 0; // he stands in this neutral town: the home land rule does not count there (OpenTowns.h)
};

// Who is served first: the larger number missing, or with a town list the larger share of its minimum. (A crowd of 120
// that lacks 20 would otherwise go before one of 12 that lacks them all.)
inline bool ServedFirst(NearPlayer const& a, NearPlayer const& b)
{
    if (a.ofMin && b.ofMin)
        return static_cast<uint64_t>(a.shortBy) * b.ofMin > static_cast<uint64_t>(b.shortBy) * a.ofMin;
    return a.shortBy > b.shortBy;
}

struct NearBot
{
    uint32_t guid = 0;
    uint32_t map = 0;
    float x = 0, y = 0;
    uint32_t level = 0;
    bool horde = false;
};

struct NearMove
{
    uint32_t guid = 0;   // the bot
    uint32_t player = 0; // NearPlayer::guid
    size_t playerIndex = 0;
    float fromYd = 0;
    bool horde = false;  // the bot's side: its goals may be others (LivingNearGuardYd)
    uint32_t toss = 0;   // SideToss::id it was picked for; 0: none
};

inline float Dist2D(float ax, float ay, float bx, float by)
{
    float const dx = ax - bx, dy = ay - by;
    return std::sqrt(dx * dx + dy * dy);
}

// LivingNearNeutralSplit: the tosses of each player or anchor, one for each bot he is short of. One stays open until a bot has
// really come for it. Walking bots are asked first and parked ones second: a toss forgotten in between would favour the side
// that happens to walk nearby.
class SideTosses
{
public:
    static constexpr float kMovedYd = 100.0f; // farther than this from where the list was begun: another place

    // Once a pass, with shortBy as the planners get it: drops the lists that no longer hold (the player is gone or has moved
    // on, the split does not hold where he is, or its odds changed), tosses for the bots still missing, and hands the open ones
    // to NearPlayer::wish. roll: 0 to 99.
    void Fill(std::vector<NearPlayer>& players, std::function<uint32_t()> const& roll)
    {
        for (auto it = m_lists.begin(); it != m_lists.end();)
            it = std::any_of(players.begin(), players.end(), [&it](NearPlayer const& p)
                { return p.guid == it->first && p.wish.rule == SideWish::Rule::Split && it->second.Holds(p); }) ?
                std::next(it) : m_lists.erase(it);
        for (NearPlayer& p : players)
        {
            if (p.wish.rule != SideWish::Rule::Split)
                continue;
            List& list = m_lists[p.guid];
            if (list.open.empty())
                list = {p.map, p.x, p.y, p.wish.alliancePct, {}};
            while (list.open.size() < p.shortBy)
                list.open.push_back({NextId(), roll() >= p.wish.alliancePct});
            p.wish.tosses = list.open;
        }
    }
    // A bot of that side walks to him or has landed for him.
    void Came(uint32_t player, uint32_t toss, bool horde)
    {
        SideToss const used = Take(player, toss);
        if (!used.id)
            return;
        Count& count = m_counts[player];
        ++count.used[used.horde ? 1 : 0];
        count.other += used.horde != horde;
    }
    // A landing was tried and failed. Kept, a side that can never land would hold the place empty.
    void Failed(uint32_t player, uint32_t toss)
    {
        SideToss const lost = Take(player, toss);
        if (lost.id)
            ++m_counts[player].lost[lost.horde ? 1 : 0];
    }
    std::vector<SideToss> Open(uint32_t player) const
    {
        auto const it = m_lists.find(player);
        return it == m_lists.end() ? std::vector<SideToss>() : it->second.open;
    }
    // The minute line's part: " toss=<guidLow>:<A>/<H>/<other>,... tossLost=<guidLow>:<A>/<H>,...": the tosses used up for each
    // side, how many of these the other side filled, and those a failed landing threw away. Only players with one; "-": none.
    std::string Part() const
    {
        std::string used, lost;
        for (auto const& [player, count] : m_counts)
        {
            std::string const who = std::to_string(player) + ":";
            if (count.used[0] || count.used[1])
                used += (used.empty() ? "" : ",") + who + std::to_string(count.used[0]) + "/" + std::to_string(count.used[1]) +
                    "/" + std::to_string(count.other);
            if (count.lost[0] || count.lost[1])
                lost += (lost.empty() ? "" : ",") + who + std::to_string(count.lost[0]) + "/" + std::to_string(count.lost[1]);
        }
        return " toss=" + (used.empty() ? "-" : used) + " tossLost=" + (lost.empty() ? "-" : lost);
    }
    void NextLine() { m_counts.clear(); }

private:
    struct List
    {
        uint32_t map = 0;
        float x = 0, y = 0;
        uint32_t alliancePct = 0;
        std::vector<SideToss> open;
        bool Holds(NearPlayer const& p) const
        {
            return map == p.map && alliancePct == p.wish.alliancePct && Dist2D(x, y, p.x, p.y) <= kMovedYd;
        }
    };
    struct Count
    {
        uint32_t used[2] = {}, other = 0, lost[2] = {}; // [Alliance, Horde], by the toss
    };
    uint32_t NextId() { return ++m_lastId ? m_lastId : ++m_lastId; } // 0 means none
    // Out of the open ones; id 0: it was not there any more.
    SideToss Take(uint32_t player, uint32_t toss)
    {
        auto const it = m_lists.find(player);
        if (!toss || it == m_lists.end())
            return {};
        std::vector<SideToss>& open = it->second.open;
        auto const at = std::find_if(open.begin(), open.end(), [toss](SideToss const& one) { return one.id == toss; });
        if (at == open.end())
            return {};
        SideToss const taken = *at;
        open.erase(at);
        return taken;
    }

    std::map<uint32_t, List> m_lists;   // NearPlayer::guid
    std::map<uint32_t, Count> m_counts; // since the minute line
    uint32_t m_lastId = 0;
};

// A way as points at most stepYd apart, measured along it, with both its ends.
inline std::vector<std::pair<float, float>> WaySamples(std::vector<std::pair<float, float>> const& way, float stepYd)
{
    std::vector<std::pair<float, float>> samples;
    if (way.empty())
        return samples;
    samples.push_back(way.front());
    float next = stepYd; // from way[i - 1] to the next sample
    for (size_t i = 1; i < way.size(); ++i)
    {
        auto const& a = way[i - 1];
        auto const& b = way[i];
        float const yd = Dist2D(a.first, a.second, b.first, b.second);
        for (; next < yd; next += stepYd)
            samples.emplace_back(a.first + (b.first - a.first) * next / yd, a.second + (b.second - a.second) * next / yd);
        next -= yd;
    }
    if (way.size() > 1)
        samples.push_back(way.back());
    return samples;
}

// Why a short player got no bot (FL-b commit 1, log only): each pool bot of a pass counts once per short player, at the
// first check it fails, in the code's own order (the pass's scan, then PlanNear), so the counts add up to `checked`.
enum DonorCheck : uint8_t
{
    DonorOffworld,  // not logged in, no AI, or not in the world
    DonorParked,    // parked far away (LivingFarLod): a donor of its own pass, after the lit bots
    DonorEnRoute,   // on a director trip already
    DonorState,     // dead, in combat, on a taxi, teleporting or grouped
    DonorMap,       // another map, an instance, or no zone
    DonorLease,     // hired, pinned, leased, or held by a run
    DonorRoutine,   // no travel strategy, or in downtime
    DonorTarget,    // no travel target, a forced one, or one with conditions
    DonorTaken,     // taken for another player this pass
    DonorBand,      // already in some player's radius
    DonorCapital,   // the player's zone is a capital (DirectorFits)
    DonorClosed,    // ... closed
    DonorEnemy,     // ... the other faction's home
    DonorLevel,     // ... does not fit the bot's level
    DonorUnknown,   // ... has no travel node or no known level
    DonorGuards,    // guards close every goal near the player to its side, or its way there (LivingNearGuardYd)
    DonorFar,       // past the pull cap
    DonorSide,      // fits, but only the other side's bots were asked for (LivingNearNeutralSplit)
    DonorEnough,    // fits, but nearer bots covered the shortage
    DonorBudget,    // fits, but the pass's moves were spent
    DonorNoGoal,    // picked, but no travel node on the player's map
    DonorSteerNull, // picked, but the steer found no bot or target
    DonorOk,        // steered
    DonorCheckCount
};

inline char const* DonorCheckName(uint8_t check)
{
    static char const* const names[DonorCheckCount] = {"offworld", "parked", "enroute", "state", "map", "lease", "routine",
        "target", "taken", "band", "capital", "closed", "enemy", "level", "unknown", "guards", "far", "side", "enough", "budget",
        "noGoal", "steerNull", "ok"};
    return check < DonorCheckCount ? names[check] : "?";
}

// Why bots of one side do not come to a place, walking or parked (log only).
enum Refusal : uint8_t
{
    RefusedLevel,  // its level does not fit the zone
    RefusedHome,   // the zone is the other side's home
    RefusedDanger, // the mobs at every landing spot are too strong for it (LivingNearDangerLevels)
    RefusedClosed, // the zone takes no bots, or is not known
    RefusedGuards, // LivingNearGuardYd
    RefusedSpot,   // no landing spot
    RefusalCount
};
// RefusalCount: that check says nothing of a side.
inline Refusal RefusalOf(DonorCheck check)
{
    switch (check)
    {
        case DonorLevel: return RefusedLevel;
        case DonorEnemy: return RefusedHome;
        case DonorCapital:
        case DonorClosed:
        case DonorUnknown: return RefusedClosed;
        case DonorGuards: return RefusedGuards;
        default: return RefusalCount;
    }
}

struct DonorTally
{
    uint32_t counts[DonorCheckCount] = {};
    uint32_t passes = 0;   // passes counted
    uint32_t noBudget = 0; // passes with a shortage but no move to spend: no bot was looked at
    uint32_t refused[2][RefusalCount] = {}; // Alliance, Horde
    bool bySide = false; // the guard rule or the split holds there: `refused` is written

    void Add(DonorCheck check) { ++counts[check]; }
    void Refuse(bool horde, Refusal why)
    {
        if (why != RefusalCount)
            ++refused[horde ? 1 : 0][why];
    }
    // A picked bot that was not steered after all.
    void Recount(DonorCheck from, DonorCheck to)
    {
        if (counts[from])
        {
            --counts[from];
            ++counts[to];
        }
    }
    void Merge(DonorTally const& other)
    {
        for (uint8_t i = 0; i < DonorCheckCount; ++i)
            counts[i] += other.counts[i];
        passes += other.passes;
        noBudget += other.noBudget;
        for (size_t side = 0; side < 2; ++side)
            for (uint8_t i = 0; i < RefusalCount; ++i)
                refused[side][i] += other.refused[side][i];
        bySide = bySide || other.bySide;
    }
    uint32_t Checked() const
    {
        uint32_t sum = 0;
        for (uint32_t const n : counts)
            sum += n;
        return sum;
    }
};

// "director donors player=<guidLow> zone=<id> anchor=<0/1> passes=<n> noBudget=<n> checked=<n> offworld=<n> ... ok=<n>"
// (anchor=1: a test anchor, TestAnchor::DirectorId). Summed over the minute's passes: divide by passes for one pass.
// DonorTally::bySide: ends with " refusedA=level:<n>,home:<n>,danger:<n>,closed:<n>,guards:<n>,spot:<n> refusedH=...".
inline std::string DonorLine(uint32_t player, uint32_t zone, DonorTally const& tally)
{
    std::string line = "director donors player=" + std::to_string(player) + " zone=" + std::to_string(zone) +
        " anchor=" + (TestAnchor::IsAnchorId(player) ? "1" : "0") + " passes=" + std::to_string(tally.passes) + " noBudget=" +
        std::to_string(tally.noBudget) + " checked=" + std::to_string(tally.Checked());
    for (uint8_t i = 0; i < DonorCheckCount; ++i)
        line += std::string(" ") + DonorCheckName(i) + "=" + std::to_string(tally.counts[i]);
    static char const* const refusals[RefusalCount] = {"level:", ",home:", ",danger:", ",closed:", ",guards:", ",spot:"};
    for (size_t side = 0; tally.bySide && side < 2; ++side)
    {
        line += side ? " refusedH=" : " refusedA=";
        for (uint8_t i = 0; i < RefusalCount; ++i)
            line += refusals[i] + std::to_string(tally.refused[side][i]);
    }
    return line;
}

// Players by shortfall (largest first, then list order); each takes free bots on its map, outside its radius, that
// fit its zone, nearest first; never a bot inside any player's radius (no tug of war). A bot moves once a plan; at most `budget` moves.
// pullMaxYd (LivingNearPullMaxYd, planner 2026-12-19): a bot farther than this from the player is never its donor
// (N2's relocation is for those); it also bounds how long a steered bot stays always-active ("travel once").
// tallies (one per player, log only): counts each free bot on the player's map once; why() names the fit check that failed.
// sideOk: false when guards leave that side no goal near that player (players' index, horde); only its bots are left out.
// wayOk: false when guards stand on every way of that bot to its goals; asked last, of the nearest first.
// otherOk: with NearPlayer::wish, may the other side walk in when none of the wanted one (horde) is left? False while a parked
// bot of the wanted side could come: FarPark::PlanWakes asks those first.
// walkersLeft (one per player: Alliance, Horde): the bots that fit him and were not asked.
inline std::vector<NearMove> PlanNear(std::vector<NearPlayer> const& players, std::vector<NearBot> const& free,
    float radiusYd, std::function<bool(NearPlayer const&, uint32_t, bool)> const& fits, uint32_t budget, float pullMaxYd = 1e9f,
    std::vector<DonorTally>* tallies = nullptr, std::function<DonorCheck(NearPlayer const&, uint32_t, bool)> const& why = {},
    std::function<bool(size_t, bool)> const& sideOk = {}, std::function<bool(size_t, NearBot const&)> const& wayOk = {},
    std::function<bool(size_t, bool)> const& otherOk = {}, std::vector<std::array<uint32_t, 2>>* walkersLeft = nullptr)
{
    std::vector<NearMove> moves;
    std::vector<size_t> order;
    for (size_t i = 0; i < players.size(); ++i)
        if (players[i].shortBy)
            order.push_back(i);
    std::stable_sort(order.begin(), order.end(),
        [&players](size_t a, size_t b) { return ServedFirst(players[a], players[b]); });
    std::set<uint32_t> used;
    for (size_t const pi : order)
    {
        NearPlayer const& p = players[pi];
        DonorTally* const tally = tallies && pi < tallies->size() ? &(*tallies)[pi] : nullptr;
        auto const count = [tally](DonorCheck check)
        {
            if (tally)
                tally->Add(check);
        };
        auto const refuse = [tally](DonorCheck check, bool horde)
        {
            if (!tally)
                return;
            tally->Add(check);
            tally->Refuse(horde, RefusalOf(check));
        };
        std::vector<std::pair<float, size_t>> cands; // distance, index in free
        for (size_t i = 0; i < free.size(); ++i)
        {
            NearBot const& b = free[i];
            if (b.map != p.map)
                continue; // counted by the caller's scan
            if (used.count(b.guid))
            {
                count(DonorTaken);
                continue;
            }
            // Not from any player's band (else two players on one map pull bots back and forth).
            bool inBand = false;
            for (NearPlayer const& q : players)
                if (q.map == b.map && Dist2D(b.x, b.y, q.x, q.y) <= radiusYd)
                {
                    inBand = true;
                    break;
                }
            if (inBand)
            {
                count(DonorBand);
                continue;
            }
            if (!fits(p, b.level, b.horde))
            {
                if (tally)
                    refuse(why ? why(p, b.level, b.horde) : DonorLevel, b.horde);
                continue;
            }
            if (sideOk && !sideOk(pi, b.horde))
            {
                refuse(DonorGuards, b.horde);
                continue;
            }
            float const d = Dist2D(b.x, b.y, p.x, p.y);
            if (d > pullMaxYd)
            {
                count(DonorFar);
                continue;
            }
            cands.emplace_back(d, i);
        }
        std::sort(cands.begin(), cands.end(), [&free](auto const& a, auto const& b)
            { return a.first != b.first ? a.first < b.first : free[a.second].guid < free[b.second].guid; });
        uint32_t taken = 0;
        SideWish const& wish = p.wish;
        std::vector<bool> asked(cands.size(), false);
        // Takes the nearest one left, of that side or (any) of either. False: there is none.
        auto const take = [&](bool any, bool horde)
        {
            for (size_t i = 0; i < cands.size(); ++i)
            {
                NearBot const& b = free[cands[i].second];
                if (asked[i] || (!any && b.horde != horde))
                    continue;
                asked[i] = true;
                if (wayOk && !wayOk(pi, b))
                {
                    refuse(DonorGuards, b.horde);
                    continue;
                }
                count(DonorOk);
                used.insert(b.guid);
                moves.push_back({b.guid, p.guid, pi, cands[i].first, b.horde, wish.Toss(taken)});
                ++taken;
                return true;
            }
            return false;
        };
        for (bool more = true; more && taken < p.shortBy && moves.size() < budget && wish.Asks(taken);)
        {
            bool const horde = wish.Horde(taken); // stops at the first toss nobody can come for: PlanWakes goes on with it
            if (wish.rule == SideWish::Rule::None)
                more = take(true, false);
            else
                more = take(false, horde) || (wish.rule != SideWish::Rule::Own && (!otherOk || otherOk(pi, horde)) &&
                    take(false, !horde));
        }
        if (walkersLeft && pi < walkersLeft->size())
            for (size_t i = 0; i < cands.size(); ++i)
                (*walkersLeft)[pi][free[cands[i].second].horde ? 1 : 0] += !asked[i];
        if (tally)
            for (bool const was : asked)
                if (!was)
                    count(taken >= p.shortBy ? DonorEnough : moves.size() >= budget ? DonorBudget : DonorSide);
        if (moves.size() >= budget && !tallies)
            break; // with tallies the players left are still counted; they get no move
    }
    return moves;
}

// A planned walk that fails (no goal, no steer) leaves moves of the budget unused. The players behind it, not reached because
// the budget was planned out, would have FarPark::PlanWakes wait for their walking bots, pass after pass if it always fails.
// So in this pass nobody's parked ones wait. Tosses the walking ones can fill were asked already for everybody else.
inline void WalkFailed(std::vector<std::array<uint32_t, 2>>& walkersLeft)
{
    std::fill(walkersLeft.begin(), walkersLeft.end(), std::array<uint32_t, 2>{0, 0});
}

// The destination for a steer to (px, py): up to 3 nodes within radiusYd, nearest first (the caller picks one at
// random against ganging); none in reach: the single nearest node (fallback), else none. xy: the nodes on the
// player's map. Indices.
inline std::vector<size_t> NearNodes(std::vector<std::pair<float, float>> const& xy, float px, float py, float radiusYd,
    bool fallback = true)
{
    std::vector<std::pair<float, size_t>> byDist;
    byDist.reserve(xy.size());
    for (size_t i = 0; i < xy.size(); ++i)
        byDist.emplace_back(Dist2D(xy[i].first, xy[i].second, px, py), i);
    size_t const top = byDist.size() < 3 ? byDist.size() : 3;
    std::partial_sort(byDist.begin(), byDist.begin() + top, byDist.end());
    std::vector<size_t> pick;
    for (auto const& e : byDist)
    {
        if (e.first > radiusYd || pick.size() >= 3)
            break;
        pick.push_back(e.second);
    }
    if (fallback && pick.empty() && !byDist.empty())
        pick.push_back(byDist.front().second);
    return pick;
}

// NearNodes for one side: without the nodes closed to it (closed: one per xy). The fallback is only for a place where no
// node at all is in reach: guards are no reason to walk to a farther one. None closed: the same as NearNodes.
inline std::vector<size_t> NearOpenNodes(std::vector<std::pair<float, float>> const& xy, std::vector<bool> const& closed,
    float px, float py, float radiusYd, bool fallback)
{
    std::vector<std::pair<float, float>> open;
    std::vector<size_t> index;
    for (size_t i = 0; i < xy.size(); ++i)
        if (!closed[i])
        {
            open.push_back(xy[i]);
            index.push_back(i);
        }
    std::vector<size_t> pick = NearNodes(open, px, py, radiusYd, fallback && NearNodes(xy, px, py, radiusYd, false).empty());
    for (size_t& i : pick)
        i = index[i];
    return pick;
}

// One player at the last pass: how many bots are near, and the band that held there.
struct NearCount
{
    uint32_t guid = 0; // NearPlayer::guid
    uint32_t bots = 0;
    NearBand band;
    uint32_t horde = 0; // of them
};

// The minute line's near part: " near=<guidLow>:<n>/<min>-<max>,... steerNear=<n> relocated=<n> nearA=<guidLow>:<n>,...
// nearH=<guidLow>:<n>,..." (the same bots by side); near=-, nearA=- and nearH=- with no player.
inline std::string NearPart(std::vector<NearCount> const& counts, uint32_t steerNear, uint32_t relocated)
{
    std::string s = " near=", alliance, horde;
    bool first = true;
    for (NearCount const& c : counts)
    {
        s += (first ? "" : ",") + std::to_string(c.guid) + ":" + std::to_string(c.bots) + "/" +
            std::to_string(c.band.min) + "-" + std::to_string(c.band.max);
        std::string const who = (first ? "" : ",") + std::to_string(c.guid) + ":";
        alliance += who + std::to_string(c.bots - std::min(c.bots, c.horde));
        horde += who + std::to_string(c.horde);
        first = false;
    }
    if (first)
        s += "-", alliance = horde = "-";
    s += " steerNear=" + std::to_string(steerNear) + " relocated=" + std::to_string(relocated);
    s += " nearA=" + alliance + " nearH=" + horde;
    return s;
}

// LivingMovesPerSecond as asked: above 0 and up to 50, anything else counts as the default 1.
inline double ReadMovesPerSec(double asked)
{
    return asked > 0.0 && asked <= 50.0 ? asked : 1.0;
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
