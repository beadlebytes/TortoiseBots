#pragma once

// Bots take the road, as a person does (AiPlayerbot.TravelRoads).
//
// The network is a file of road lines, a point every 15 yards or so, made outside the server from the ground textures. A
// yard off the road counts as TravelRoadsOffRoadCost yards, a yard on it as one, more where the creatures beside it are far
// above the bot (GetCreatureLevelRouteModifier). The cheapest way wins: to the road, along it, off it. The straight way
// competes as "all off the road", so the closer the goal, the straighter a bot heads for it.
// This header holds only the rules: no walking map, no bot, no lock. The walks are in TravelRoads.cpp. Tested in
// tools/test_road_network.cpp.

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <istream>
#include <limits>
#include <map>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace ai
{
namespace Roads
{
    constexpr std::size_t kMaxPoints = 200000;
    constexpr float kMaxStretchYd = 200.0f;   // two points of a line further apart: not a road file
    constexpr float kMapEdgeYd = 17000.0f;
    constexpr float kClosedAroundYd = 40.0f;  // a place where no walk led to (or from) the road closes the points this close to it
    constexpr float kStepYd = 8.0f;           // TravelPath::ClipPath cuts a path at a step over about 11 yards
    constexpr std::uint32_t kTries = 3;
    constexpr std::uint32_t kTriesOff = 2;    // two places of the road with no walk to the goal: the goal is the trouble
    constexpr std::uint32_t kStretchRetries = 12; // a piece of road stays closed this many times TravelRoadsRetrySec
    constexpr std::uint32_t kTurnTimeFullUs = 10000; // a plan that had this much of a turn had its chance
    constexpr std::uint32_t kNone = 0xFFFFFFFFu;
    constexpr float kRoundingYd = 1.0f;       // sums of some hundred stretches in float, far below this

    struct Point
    {
        float x = 0.0f, y = 0.0f, z = 0.0f;
    };

    // Highest level of the creatures close by: foes of both sides, of the Horde only, of the Alliance only (the order of
    // TravelNodePath::maxLevelCreature).
    struct Levels
    {
        std::uint32_t both = 0, allianceSide = 0, hordeSide = 0;
    };

    struct Stretch
    {
        std::uint32_t a = 0, b = 0; // points
        float yards = 0.0f;
        bool gap = false;           // a break in the paint that was joined: a bridge, most of the time
    };

    struct Network
    {
        std::vector<Point> points;
        std::vector<std::uint32_t> mapOf;
        std::vector<Levels> levels;
        std::vector<Stretch> stretches;
        // Per point: its ways out. Way = stretch * 2, + 1 from b to a.
        std::vector<std::vector<std::uint32_t>> waysOut;
        std::map<std::uint32_t, std::vector<std::uint32_t>> pointsOn; // map -> its points, in order

        std::uint32_t From(std::uint32_t way) const { return way & 1 ? stretches[way / 2].b : stretches[way / 2].a; }
        std::uint32_t To(std::uint32_t way) const { return way & 1 ? stretches[way / 2].a : stretches[way / 2].b; }
    };

    inline float Yards(Point const& a, Point const& b)
    {
        float const dx = a.x - b.x, dy = a.y - b.y;
        return std::sqrt(dx * dx + dy * dy);
    }

    // Reads "line kind seq map x y z" rows, tab or space separated; kind is road or gap, seq counts up by one within a line.
    // Lines share a point where they meet. A row that starts with the word "line" is a heading. One bad row refuses the whole
    // file: error says which.
    inline bool Parse(std::istream& in, Network& net, std::string& error)
    {
        net = Network();
        std::map<std::tuple<std::uint32_t, long, long, long>, std::uint32_t> known;
        std::string row, lastLine;
        std::uint32_t lastPoint = kNone, lastSeq = 0, rowNumber = 0;
        auto const refuse = [&](char const* why)
        {
            error = "row " + std::to_string(rowNumber) + ": " + why;
            net = Network();
            return false;
        };
        while (std::getline(in, row))
        {
            ++rowNumber;
            if (rowNumber == 1 && row.compare(0, 3, "\xEF\xBB\xBF") == 0)
                row.erase(0, 3); // the mark some editors put before the text
            std::istringstream words(row);
            std::string first;
            if (!(words >> first) || first[0] == '#' || first == "line")
                continue;
            words.clear();
            words.seekg(0);
            std::string line, kind;
            std::uint32_t seq = 0, map = 0;
            Point p;
            if (!(words >> line >> kind >> seq >> map >> p.x >> p.y >> p.z))
                return refuse("not seven fields");
            if (kind != "road" && kind != "gap")
                return refuse("the kind is neither road nor gap");
            if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z) || std::fabs(p.x) > kMapEdgeYd ||
                std::fabs(p.y) > kMapEdgeYd || std::fabs(p.z) > kMapEdgeYd)
                return refuse("a place off the map");
            // The tenth of a yard the file is written in; the height apart by 10 yards keeps a bridge off the road under it.
            auto const key = std::make_tuple(map, std::lround(p.x * 10.0f), std::lround(p.y * 10.0f), std::lround(p.z / 10.0f));
            auto const found = known.find(key);
            std::uint32_t const point = found != known.end() ? found->second : static_cast<std::uint32_t>(net.points.size());
            if (found == known.end())
            {
                if (net.points.size() >= kMaxPoints)
                    return refuse("too many points");
                known.emplace(key, point);
                net.points.push_back(p);
                net.mapOf.push_back(map);
                net.pointsOn[map].push_back(point);
            }
            if (line == lastLine && seq != lastSeq + 1)
                return refuse("not the next point of its line");
            if (line == lastLine && lastPoint != point)
            {
                if (net.mapOf[lastPoint] != map)
                    return refuse("a line that changes maps");
                Stretch stretch;
                stretch.a = lastPoint;
                stretch.b = point;
                stretch.yards = Yards(net.points[lastPoint], net.points[point]);
                stretch.gap = kind == "gap";
                if (stretch.yards > kMaxStretchYd)
                    return refuse("two points of a line too far apart");
                net.stretches.push_back(stretch);
            }
            lastLine = line;
            lastPoint = point;
            lastSeq = seq;
        }
        if (net.stretches.empty())
            return refuse("no road in the file");
        net.levels.resize(net.points.size());
        net.waysOut.resize(net.points.size());
        for (std::uint32_t i = 0; i < net.stretches.size(); ++i)
        {
            net.waysOut[net.stretches[i].a].push_back(i * 2);
            net.waysOut[net.stretches[i].b].push_back(i * 2 + 1);
        }
        return true;
    }

    // Never under 1: the road is never dearer than the open country, and nothing is free.
    inline float ClampOffRoadCost(float cost) { return !(cost > 1.0f) ? 1.0f : std::min(cost, 10.0f); }

    struct Ask
    {
        Point start, goal;
        std::uint32_t map = 0;
        float offRoadCost = 1.5f;
        std::vector<Point> closedOn, closedOff; // no walk led to these, or from these
    };

    struct Way
    {
        std::vector<std::uint32_t> ways; // in walking order, never empty for Choice::Road
        std::uint32_t on = kNone, off = kNone;
        float roadYd = 0.0f, offRoadYd = 0.0f;
        float cost = 0.0f;               // of the whole way, by air off the road
        std::uint32_t gaps = 0;
    };

    enum class Choice : std::uint8_t { Road, OffRoadCheaper, NoRoad };

    inline bool ClosedHere(std::vector<Point> const& closed, Point const& p)
    {
        for (Point const& c : closed)
            if (Yards(c, p) < kClosedAroundYd)
                return true;
        return false;
    }

    // The tables of one search, kept from search to search: a new search number makes every mark an old one.
    struct Scratch
    {
        struct Mark
        {
            float spent = 0.0f;
            std::uint32_t cameBy = kNone;
            std::uint32_t search = 0; // spent and cameBy hold for this search only
        };
        std::vector<Mark> marks;      // per point
        std::vector<std::pair<float, std::uint32_t>> open;
        std::uint32_t search = 0;

        void Begin(std::size_t points)
        {
            if (marks.size() < points)
                marks.resize(points);
            if (++search == 0)
            {
                std::fill(marks.begin(), marks.end(), Mark());
                search = 1;
            }
            open.clear();
        }
        float Spent(std::uint32_t point) const
        {
            return marks[point].search == search ? marks[point].spent : std::numeric_limits<float>::infinity();
        }
        void Set(std::uint32_t point, float spent, std::uint32_t cameBy) { marks[point] = { spent, cameBy, search }; }
    };

    // One per thread: danger, closedWay and closedLeg of Choose must not start another search.
    inline Scratch& ThreadScratch()
    {
        static thread_local Scratch scratch;
        return scratch;
    }

    // danger(Levels const&): what a yard costs beside these creatures, under 1 counts as 1. closedWay(way): it has no walk,
    // or must not be taken. closedLeg(point, toRoad): nor must the straight line from the start to it, or from it to the goal.
    template <class Danger, class ClosedWay, class ClosedLeg>
    Choice Choose(Network const& net, Ask const& ask, Danger const& danger, ClosedWay const& closedWay, ClosedLeg const& closedLeg, Way& way)
    {
        way = Way();
        auto const here = net.pointsOn.find(ask.map);
        if (here == net.pointsOn.end())
            return Choice::NoRoad;
        float const cost = ClampOffRoadCost(ask.offRoadCost);
        float best = cost * Yards(ask.start, ask.goal);
        // From a point the goal costs at least the yards by air: a stretch is as long as the air between its ends, and no
        // yard costs under 1. Where that is too much already, no search is needed.
        auto const hopeless = [&](float spent, std::uint32_t point)
        {
            return spent + Yards(net.points[point], ask.goal) >= best + kRoundingYd;
        };
        Scratch& scratch = ThreadScratch();
        scratch.Begin(net.points.size());
        auto& open = scratch.open;
        std::greater<std::pair<float, std::uint32_t>> const later{};
        bool inReach = false; // a road that is no help is not the same as no road
        for (std::uint32_t const i : here->second)
        {
            float const c = cost * Yards(ask.start, net.points[i]);
            if (c >= best)
                continue;
            bool const noHelp = hopeless(c, i);
            if ((noHelp && inReach) || ClosedHere(ask.closedOn, net.points[i]))
                continue;
            inReach = true;
            if (noHelp || closedLeg(net.points[i], true))
                continue;
            scratch.Set(i, c, kNone);
            open.emplace_back(c, i);
        }
        if (!inReach)
            return Choice::NoRoad;
        std::make_heap(open.begin(), open.end(), later);
        while (!open.empty())
        {
            std::pop_heap(open.begin(), open.end(), later);
            auto const [spent, at] = open.back();
            open.pop_back();
            if (spent > scratch.Spent(at))
                continue;
            if (spent >= best)
                break;
            // Off the road here, but only after some road: on and off at one point is the open country with a detour.
            float const all = spent + cost * Yards(net.points[at], ask.goal);
            if (scratch.marks[at].cameBy != kNone && all < best && !ClosedHere(ask.closedOff, net.points[at]) &&
                !closedLeg(net.points[at], false))
            {
                best = all;
                way.off = at;
            }
            for (std::uint32_t const out : net.waysOut[at])
            {
                std::uint32_t const to = net.To(out);
                float const yards = net.stretches[out / 2].yards;
                float const atLeast = spent + yards; // danger only adds to it
                if (atLeast >= scratch.Spent(to) || hopeless(atLeast, to) || closedWay(out))
                    continue;
                Levels const& a = net.levels[at];
                Levels const& b = net.levels[to];
                Levels worst;
                worst.both = std::max(a.both, b.both);
                worst.allianceSide = std::max(a.allianceSide, b.allianceSide);
                worst.hordeSide = std::max(a.hordeSide, b.hordeSide);
                float const c = spent + std::max(1.0f, danger(worst)) * yards;
                if (c < scratch.Spent(to) && c < best)
                {
                    scratch.Set(to, c, out);
                    open.emplace_back(c, to);
                    std::push_heap(open.begin(), open.end(), later);
                }
            }
        }
        if (way.off == kNone)
            return Choice::OffRoadCheaper;
        std::uint32_t at = way.off;
        for (std::uint32_t by = scratch.marks[at].cameBy; by != kNone; by = scratch.marks[at].cameBy)
        {
            Stretch const& stretch = net.stretches[by / 2];
            way.ways.push_back(by);
            way.roadYd += stretch.yards;
            way.gaps += stretch.gap ? 1 : 0;
            at = net.From(by);
        }
        std::reverse(way.ways.begin(), way.ways.end());
        way.on = at;
        way.cost = best;
        way.offRoadYd = Yards(ask.start, net.points[way.on]) + Yards(net.points[way.off], ask.goal);
        return Choice::Road;
    }

    // Whether a walk of the walking map is the stretch or leg that was asked for, not a long way round.
    inline bool StretchFits(float straightYd, float walkedYd) { return walkedYd <= 1.5f * straightYd + 10.0f; }
    inline bool LegFits(float straightYd, float walkedYd) { return walkedYd <= 2.0f * straightYd + 30.0f; }

    // What the way costs once it is walked: detours of the walking map cost what the yards there cost.
    inline float WalkedCost(Way const& way, float offRoadCost, float roadYd, float offRoadYd)
    {
        return way.cost + (roadYd - way.roadYd) + ClampOffRoadCost(offRoadCost) * (offRoadYd - way.offRoadYd);
    }

    // Whether the walked way still beats straight across, by air: so no way is longer than offRoadCost times straight.
    inline bool StillCheaper(float walkedCost, float straightYd, float offRoadCost)
    {
        return walkedCost <= ClampOffRoadCost(offRoadCost) * straightYd;
    }

    // How many equal steps a piece of path needs so that none is longer than kStepYd.
    inline std::uint32_t StepsFor(float yards) { return yards <= kStepYd ? 1u : static_cast<std::uint32_t>(std::ceil(yards / kStepYd)); }

    // ---- the settings, read live ---------------------------------------------

    struct Settings
    {
        std::atomic<bool> on{ false };
        std::atomic<float> offRoadCost{ 1.5f };
        std::atomic<std::uint32_t> minTripYd{ 100 }, maxTripYd{ 3000 }, retrySec{ 300 }, planMs{ 50 }, poolPlanMs{ 250 };
    };

    inline Settings& Live()
    {
        static Settings settings; // T4: locked (atomics)
        return settings;
    }

    // A plan on the think pool keeps a map swap waiting, and the swap opens its gate by force after a second: 1 to 500 ms.
    inline std::uint32_t ClampPoolPlanMs(std::uint32_t ms) { return ms == 0 || ms > 500 ? 500 : ms; }

    inline bool TripFits(float yards, std::uint32_t minYd, std::uint32_t maxYd)
    {
        return yards >= static_cast<float>(minYd) && yards <= static_cast<float>(maxYd);
    }

    // ---- the counters --------------------------------------------------------

    // Every plan that is asked ends in exactly one of these.
    enum class End : std::uint8_t
    {
        Taken,
        Cheaper,      // the open country is cheaper
        NoRoad,       // no road within reach
        NotOwn,       // not the bot's own trip (TravelPlanSnapshot::notOwnTrip says why)
        FailedBefore, // this trip failed less than TravelRoadsRetrySec ago
        LegOn,        // no walk to the road
        Stretch,      // no walk along the road
        LegOff,       // no walk from the road to the goal
        PlanTime,     // TravelRoadsPlanMs or TravelRoadsPoolPlanMs used up
        TurnTime,     // the bot's turn is over; it goes on next turn
        GraceTurn,    // a turn with extra time, after turns that were over: left to the plan without roads
        Count
    };

    inline char const* Name(End end)
    {
        switch (end)
        {
            case End::Taken:        return "taken";
            case End::Cheaper:      return "open country cheaper";
            case End::NoRoad:       return "no road in reach";
            case End::NotOwn:       return "not its own trip";
            case End::FailedBefore: return "failed before";
            case End::LegOn:        return "no walk to the road";
            case End::Stretch:      return "no walk along it";
            case End::LegOff:       return "no walk off it";
            case End::PlanTime:     return "plan time";
            case End::TurnTime:     return "turn time";
            case End::GraceTurn:    return "left out after turn times";
            default:                return "?";
        }
    }

    // Whether the trip goes without roads for TravelRoadsRetrySec. learned: walks (found or not) that the next plan need not
    // ask for, so it gets further. walkedLegs: the legs to and from the road were asked for.
    inline bool TripFailed(End end, std::uint32_t learned, bool walkedLegs, std::uint32_t planUs)
    {
        switch (end)
        {
            case End::LegOn:
            case End::LegOff:   return true;
            case End::Cheaper:  return walkedLegs;
            case End::Stretch:
            case End::PlanTime: return learned == 0;
            case End::TurnTime: return learned == 0 && planUs >= kTurnTimeFullUs;
            default:            return false;
        }
    }

    struct Stats
    {
        std::atomic<std::uint32_t> ends[static_cast<std::size_t>(End::Count)] = {};
        std::atomic<std::uint64_t> roadYd{ 0 }, offRoadYd{ 0 }, straightYd{ 0 }; // of the ways taken, as planned
        std::atomic<std::uint32_t> gaps{ 0 }, closed{ 0 };
        std::atomic<std::uint32_t> longestTurnUs{ 0 }, longestPoolUs{ 0 }; // of one plan's road part: the tick waits, or nobody
    };

    inline Stats& Counters()
    {
        static Stats stats; // T4: locked (atomics)
        return stats;
    }

    inline void NoteEnd(Stats& s, End end, std::uint32_t us, bool pool)
    {
        s.ends[static_cast<std::size_t>(end)].fetch_add(1, std::memory_order_relaxed);
        std::atomic<std::uint32_t>& longest = pool ? s.longestPoolUs : s.longestTurnUs;
        std::uint32_t seen = longest.load(std::memory_order_relaxed);
        while (us > seen && !longest.compare_exchange_weak(seen, us, std::memory_order_relaxed)) {}
    }

    // The five-minute line; takes (clears) every counter.
    inline std::string TakeLine(Stats& s, std::uint32_t seconds, bool on, std::size_t points)
    {
        std::uint32_t asked = 0;
        std::string parts;
        for (std::size_t i = 0; i < static_cast<std::size_t>(End::Count); ++i)
        {
            std::uint32_t const n = s.ends[i].exchange(0, std::memory_order_relaxed);
            asked += n;
            parts += std::string(", ") + Name(static_cast<End>(i)) + " " + std::to_string(n);
        }
        auto const take = [](auto& n) { return static_cast<unsigned long long>(n.exchange(0, std::memory_order_relaxed)); };
        unsigned long long const road = take(s.roadYd), offRoad = take(s.offRoadYd), straight = take(s.straightYd);
        unsigned long long const gaps = take(s.gaps), closed = take(s.closed);
        unsigned long long const turnUs = take(s.longestTurnUs), poolUs = take(s.longestPoolUs);
        char tail[320];
        std::snprintf(tail, sizeof(tail), "; planned road yards %llu, off road %llu, straight %llu; gaps crossed %llu, stretches closed %llu, longest plan in a turn %.1f ms, on the pool %.1f ms",
            road, offRoad, straight, gaps, closed, turnUs / 1000.0, poolUs / 1000.0);
        return "travel roads (" + std::to_string(seconds) + " s, TravelRoads " + (on ? "1" : "0") + ", " + std::to_string(points) +
            " points): asked " + std::to_string(asked) + parts + tail;
    }
}
}
