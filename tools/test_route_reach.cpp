// Standalone test for the kept list of a node search that ran out
// (ai/playerbot/policy/travel/RouteReachPolicy.h, AiPlayerbot.RouteReachKeep).
// The pair loop and the search below are a small copy of TravelNodeMap::getNodeRoute / getRoute: the cheapest way
// first, a flight refused when the gold left does not cover it, a node with no known way to the goal's map refused.
// Covers: a poor bot with 5 end nodes it can not reach does far fewer than 25 searches; an end node that only a costly
// flight reaches, or one on another map, is never skipped; no route is lost against searching every pair; a goal in a
// dungeon never finishes the list; the log line prints all fields also when 0.
//
// Build and run:
//   cl /std:c++17 /W4 /EHsc tools/test_route_reach.cpp   (or g++ -std=c++17 -Wall -Wextra)
//   test_route_reach

#include "../ai/playerbot/policy/travel/RouteReachPolicy.h"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>
#include <set>

using namespace ai::routereach;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

struct Link { int to; uint32_t cost; uint32_t fare; };

struct Graph
{
    std::map<int, std::vector<Link>> links;
    std::map<int, int> mapOf;                 // a node not listed is on map 0
    std::set<std::pair<int, int>> noWayToMap; // (node, map): the search refuses the node for a goal on that map

    int MapOf(int node) const { auto it = mapOf.find(node); return it == mapOf.end() ? 0 : it->second; }
};

struct Result { bool found = false; bool hasList = false; std::unordered_set<int> reached; };

static Result Search(Graph const& graph, int start, int goal, uint32_t gold, bool keep, bool dungeonGoal)
{
    struct State { uint32_t cost; uint32_t gold; };
    std::map<int, State> open{ { start, { 0, gold } } };
    std::set<int> closed;
    std::vector<int> refused;
    uint32_t priceRefusals = 0, mapRefusals = 0;
    Result result;
    while (!open.empty())
    {
        auto best = open.begin();
        for (auto it = open.begin(); it != open.end(); ++it)
            if (it->second.cost < best->second.cost)
                best = it;
        int const node = best->first;
        State const state = best->second;
        open.erase(best);
        closed.insert(node);
        if (node == goal)
        {
            result.found = true;
            return result;
        }
        auto it = graph.links.find(node);
        if (it == graph.links.end())
            continue;
        for (Link const& link : it->second)
        {
            if (link.fare > state.gold)
            {
                ++priceRefusals;
                refused.push_back(link.to);
                continue;
            }
            if (graph.noWayToMap.count({ link.to, graph.MapOf(goal) }))
            {
                ++mapRefusals;
                refused.push_back(link.to);
                continue;
            }
            if (closed.count(link.to))
                continue;
            State const next{ state.cost + link.cost, state.gold - link.fare };
            auto const known = open.find(link.to);
            if (known == open.end() || next.cost < known->second.cost)
                open[link.to] = next;
        }
    }
    Outcome const outcome = Judge(priceRefusals, mapRefusals, dungeonGoal);
    NoteOutcome(outcome);
    result.reached.insert(closed.begin(), closed.end());
    result.hasList = outcome == Outcome::SameForAnyGoal;
    if (keep && MayFinish(outcome))
    {
        Flood(result.reached, refused, [&graph](int node, auto&& visit)
        {
            auto const from = graph.links.find(node);
            if (from != graph.links.end())
                for (Link const& link : from->second)
                    visit(link.to);
        });
        result.hasList = true;
        NoteFinished(1);
    }
    return result;
}

struct Pairs { int searches = 0; bool found = false; int end = 0; };

static Pairs FindRoute(Graph const& graph, std::vector<int> const& starts, std::vector<int> const& ends, uint32_t gold,
    bool keep, bool dungeonGoal = false)
{
    Pairs pairs;
    std::map<int, std::unordered_set<int>> known;
    for (int const end : ends)
        for (int const start : starts)
        {
            auto const list = known.find(start);
            if (list != known.end() && !list->second.count(end))
            {
                NoteSkipped();
                continue;
            }
            ++pairs.searches;
            Result result = Search(graph, start, end, gold, keep, dungeonGoal);
            if (result.found)
            {
                pairs.found = true;
                pairs.end = end;
                return pairs;
            }
            if (result.hasList)
                known[start] = std::move(result.reached);
        }
    return pairs;
}

// Five start nodes in one ring, a costly flight to a far town (10), five end nodes (20-24) nothing leads to.
static Graph PoorBotGraph()
{
    Graph graph;
    for (int node = 0; node < 5; ++node)
        graph.links[node] = { { (node + 1) % 5, 10, 0 }, { 10, 5, 100 } };
    graph.links[10] = { { 11, 1, 0 } };
    graph.links[20] = { { 21, 1, 0 } };
    return graph;
}

static std::vector<int> const kStarts{ 0, 1, 2, 3, 4 };
static std::vector<int> const kEnds{ 20, 21, 22, 23, 24 };

static void TestPoorBot()
{
    Graph const graph = PoorBotGraph();
    Pairs const before = FindRoute(graph, kStarts, kEnds, 0, false);
    CHECK(!before.found && before.searches == 25);        // today: every pair is searched
    TakeLine();
    Pairs const after = FindRoute(graph, kStarts, kEnds, 0, true);
    CHECK(!after.found && after.searches == 5);           // one per start node
    std::string const line = TakeLine();
    CHECK(line.find(" price=5 ") != std::string::npos);
    CHECK(line.find(" finished=5 ") != std::string::npos);
    CHECK(line.find(" pairsSkipped=20") != std::string::npos);
    CHECK(FindRoute(graph, kStarts, kEnds, 1000, false).searches == 5); // a rich bot: kept today already
}

static void TestCostlyFlightNeverSkipped()
{
    // 11 lies behind the flight. The poor bot can not get there, but the list may not say so: other gold could.
    Graph const graph = PoorBotGraph();
    Result const list = Search(graph, 0, 20, 0, true, false);
    CHECK(list.hasList && list.reached.count(10) && list.reached.count(11));
    CHECK(!list.reached.count(20));
    CHECK(FindRoute(graph, kStarts, { 20, 11 }, 0, true).searches == 10); // 11 is searched from all five
    Pairs const rich = FindRoute(graph, kStarts, { 20, 11 }, 1000, true);
    CHECK(rich.found && rich.end == 11);
}

static void TestOtherMapNeverSkipped()
{
    // Node 5 has no known way to map 0 but leads to the end node on map 1.
    Graph graph;
    graph.links[0] = { { 5, 1, 0 } };
    graph.links[5] = { { 30, 1, 0 } };
    graph.mapOf[30] = 1;
    graph.noWayToMap.insert({ 5, 0 });
    TakeLine();
    Pairs const pairs = FindRoute(graph, { 0 }, { 20, 30 }, 0, true);
    CHECK(pairs.found && pairs.end == 30);
    CHECK(TakeLine().find(" noWayToMap=1 ") != std::string::npos);
}

static void TestDungeonGoalDropped()
{
    CHECK(Judge(0, 0, true) == Outcome::SameForAnyGoal);
    CHECK(Judge(1, 0, true) == Outcome::DungeonGoal && !MayFinish(Outcome::DungeonGoal));
    CHECK(Judge(1, 0, false) == Outcome::Price && Judge(0, 1, false) == Outcome::NoWayToMap);
    CHECK(Judge(2, 3, false) == Outcome::PriceAndMap);
    CHECK(!MayFinish(Outcome::SameForAnyGoal));           // already kept, nothing to finish
    Pairs const pairs = FindRoute(PoorBotGraph(), kStarts, kEnds, 0, true, true);
    CHECK(pairs.searches == 25);
}

// Random graphs: with the list kept, the same end node is found as when every pair is searched, never more searches.
static void TestNoRouteLost()
{
    std::mt19937 random(20261224);
    auto roll = [&random](int below) { return static_cast<int>(random() % static_cast<unsigned>(below)); };
    int fewer = 0, routes = 0;
    for (int round = 0; round < 2000; ++round)
    {
        Graph graph;
        for (int node = 0; node < 24; ++node)
        {
            if (roll(4) == 0)
                graph.mapOf[node] = 1;
            if (roll(8) == 0)
                graph.noWayToMap.insert({ node, roll(2) });
            for (int link = roll(3); link > 0; --link)
                graph.links[node].push_back({ roll(24), static_cast<uint32_t>(1 + roll(20)),
                    roll(3) == 0 ? static_cast<uint32_t>(roll(60)) : 0u });
        }
        std::vector<int> const starts{ roll(24), roll(24), roll(24) };
        std::vector<int> const ends{ roll(24), roll(24), roll(24), roll(24) };
        uint32_t const gold = static_cast<uint32_t>(roll(80));
        Pairs const before = FindRoute(graph, starts, ends, gold, false);
        Pairs const after = FindRoute(graph, starts, ends, gold, true);
        CHECK(before.found == after.found && before.end == after.end);
        CHECK(after.searches <= before.searches);
        fewer += after.searches < before.searches;
        routes += before.found;
    }
    CHECK(fewer > 100 && routes > 100);                   // the rounds did exercise both cases
}

// A start node that has a list makes no second one with the setting on; at 0 every search makes its own, as before.
static void TestOneListPerStart()
{
    Keep() = 0;
    CHECK(WantList(false) && WantList(true));
    Keep() = 1;
    CHECK(WantList(false) && !WantList(true));
    Keep() = 0;
}

static void TestLineAtZero()
{
    TakeLine();
    CHECK(TakeLine() == "BOTPERF routeReach: keep=0 sameForAny=0 price=0 noWayToMap=0 priceAndMap=0 dungeonGoal=0 "
        "finished=0 finishMaxMs=0.0 pairsSkipped=0");
}

int main()
{
    TestPoorBot();
    TestCostlyFlightNeverSkipped();
    TestOtherMapNeverSkipped();
    TestDungeonGoalDropped();
    TestNoRouteLost();
    TestOneListPerStart();
    TestLineAtZero();
    std::printf("route reach: %d checks passed\n", checks);
    return 0;
}
