// Bots take the road (AiPlayerbot.TravelRoads): reading the lines, the cheapest way, the limits and the five-minute line.
// Build: cl /std:c++17 /EHsc /I. tools/test_road_network.cpp
// With a road file as argument it also prints the ways of "x y x y" trips read from standard input.

#include "ai/playerbot/policy/travel/RoadNetworkPolicy.h"

#include <cmath>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

using namespace ai::Roads;

static float Calm(Levels const&) { return 1.0f; }
static bool AllOpen(std::uint32_t) { return false; }
template <class Danger, class ClosedWay>
static Choice Choose(Network const& net, Ask const& ask, Danger const& danger, ClosedWay const& closedWay, Way& way)
{
    return Choose(net, ask, danger, closedWay, [](Point const&, bool) { return false; }, way);
}
static Choice Choose(Network const& net, Ask const& ask, Way& way) { return Choose(net, ask, Calm, AllOpen, way); }

static int s_checks = 0;
static bool s_failed = false;
#define CHECK(x) do { ++s_checks; if (!(x)) { s_failed = true; std::cout << "FAILED line " << __LINE__ << ": " #x "\n"; } } while (0)

// A made-up country: a road east from (0 0) to (300 0), a bridge (gap) to (360 0) and on to (660 0). A lane north from
// (150 0) to (150 150).
static std::string Country()
{
    std::ostringstream s;
    s << "line\tkind\tseq\tmap\tx\ty\tz\n";
    for (int i = 0; i <= 20; ++i)
        s << "0\troad\t" << i << "\t0\t" << i * 15 << ".0\t0.0\t10.0\n";
    for (int i = 0; i <= 20; ++i)
        s << "1\troad\t" << i << "\t0\t" << 360 + i * 15 << ".0\t0.0\t10.0\n";
    for (int i = 0; i <= 10; ++i)
        s << "2\troad\t" << i << "\t0\t150.0\t" << i * 15 << ".0\t10.0\r\n";
    s << "3\tgap\t0\t0\t300.0\t0.0\t10.0\n3\tgap\t1\t0\t360.0\t0.0\t10.0\n";
    return s.str();
}

static bool Read(std::string const& text, Network& net, std::string& error)
{
    std::istringstream in(text);
    return Parse(in, net, error);
}

static bool Is(float a, float b) { return std::fabs(a - b) < 0.5f; }

int main(int argc, char** argv)
{
    Network net;
    std::string error;
    CHECK(Read(Country(), net, error));
    CHECK(net.points.size() == 21 + 21 + 10); // the lane shares (150 0), the bridge both its ends
    CHECK(net.stretches.size() == 20 + 20 + 10 + 1);

    Ask ask;
    ask.start = { 0, 60, 0 };
    ask.goal = { 660, 60, 0 };
    Way way;

    // The road wins at 1.5. The cheapest way on is slanted: it joins at (60 0) and leaves at (600 0), 540 along and twice
    // 84.9 off = 794.6 against 990. It crosses the bridge.
    CHECK(Choose(net, ask, way) == Choice::Road);
    CHECK(way.gaps == 1 && way.ways.size() == 33);
    CHECK(Is(way.roadYd, 540) && Is(way.offRoadYd, 169.7f));
    for (std::size_t i = 1; i < way.ways.size(); ++i)
        CHECK(net.To(way.ways[i - 1]) == net.From(way.ways[i]));
    CHECK(net.From(way.ways.front()) == way.on && net.To(way.ways.back()) == way.off);

    // The way back is the same road.
    Ask back = ask;
    std::swap(back.start, back.goal);
    Way home;
    CHECK(Choose(net, back, home) == Choice::Road && Is(home.roadYd, way.roadYd) && home.gaps == 1);

    // Off the road costs the same as on it: straight on. A cost under 1, zero or negative is 1.
    for (float const cost : { 1.0f, 0.5f, 0.0f, -3.0f, std::nanf("") })
    {
        ask.offRoadCost = cost;
        CHECK(ClampOffRoadCost(cost) == 1.0f);
        CHECK(Choose(net, ask, way) == Choice::OffRoadCheaper);
    }
    CHECK(ClampOffRoadCost(1.5f) == 1.5f && ClampOffRoadCost(500.0f) == 10.0f);
    ask.offRoadCost = 1.5f;

    // A bridge with no walk closes the way over it; the other direction stays open.
    std::uint32_t gap = kNone;
    for (std::uint32_t i = 0; i < net.stretches.size(); ++i)
        if (net.stretches[i].gap)
            gap = i;
    std::uint32_t const east = net.points[net.stretches[gap].b].x > net.points[net.stretches[gap].a].x ? gap * 2 : gap * 2 + 1;
    auto const noWalkEast = [east](std::uint32_t w) { return w == east; };
    Choice const choice = Choose(net, ask, Calm, noWalkEast, way);
    CHECK(choice != Choice::Road || way.gaps == 0);
    CHECK(Choose(net, back, Calm, noWalkEast, home) == Choice::Road && home.gaps == 1);

    // No walk to where it would join the road: it joins further on.
    CHECK(Choose(net, ask, way) == Choice::Road);
    Point const first = net.points[way.on];
    ask.closedOn = { first };
    CHECK(Choose(net, ask, way) == Choice::Road && Yards(first, net.points[way.on]) >= kClosedAroundYd);
    ask.closedOn.clear();
    Point const last = net.points[way.off];
    ask.closedOff = { last };
    CHECK(Choose(net, ask, way) == Choice::Road && Yards(last, net.points[way.off]) >= kClosedAroundYd);
    ask.closedOff.clear();

    // The walked way: a detour off the road costs 1.5 a yard, one along it 1. The straight way is 660 yd, 990 at 1.5.
    // The way costs 794.6.
    CHECK(Choose(net, ask, way) == Choice::Road && Is(way.cost, 794.6f));
    CHECK(Is(WalkedCost(way, 1.5f, way.roadYd, way.offRoadYd), 794.6f));
    CHECK(Is(WalkedCost(way, 1.5f, way.roadYd + 40, way.offRoadYd + 100), 984.6f));
    CHECK(StillCheaper(794.6f, 660, 1.5f) && StillCheaper(989, 660, 1.5f) && !StillCheaper(991, 660, 1.5f));
    CHECK(!StillCheaper(794.6f, 660, 0.0f)); // a cost under 1 is 1 here too

    // Which plans make the trip go without roads for a while.
    CHECK(TripFailed(End::LegOn, 5, true, 0) && TripFailed(End::LegOff, 5, true, 0));
    CHECK(TripFailed(End::Cheaper, 5, true, 0) && !TripFailed(End::Cheaper, 0, false, 0)); // only once it was walked
    CHECK(!TripFailed(End::Stretch, 1, false, 0) && TripFailed(End::Stretch, 0, false, 0));
    CHECK(!TripFailed(End::PlanTime, 1, false, 60000) && TripFailed(End::PlanTime, 0, true, 60000));
    CHECK(TripFailed(End::TurnTime, 0, true, kTurnTimeFullUs) && !TripFailed(End::TurnTime, 0, true, kTurnTimeFullUs - 1) &&
        !TripFailed(End::TurnTime, 1, true, 20000));
    for (End const end : { End::Taken, End::NoRoad, End::NotOwn, End::FailedBefore, End::GraceTurn })
        CHECK(!TripFailed(end, 0, true, 60000));

    // Dangerous creatures make a road dearer, up to not taking it; a factor under 1 is 1.
    for (Levels& levels : net.levels)
        levels.hordeSide = 60;
    CHECK(Choose(net, ask, [](Levels const& levels) { return levels.hordeSide > 50 ? 4.0f : 1.0f; }, AllOpen, way) == Choice::OffRoadCheaper);
    // 200 yd north of the road its cheapest way costs 1107 and straight on 990. A road at 0 a yard would cost 600 and win.
    Ask high = ask;
    high.start = { 0, 200, 0 };
    high.goal = { 660, 200, 0 };
    CHECK(Choose(net, high, way) == Choice::OffRoadCheaper);
    CHECK(Choose(net, high, [](Levels const&) { return 0.0f; }, AllOpen, way) == Choice::OffRoadCheaper);

    // The closer the goal, the straighter: next to the goal the road is no help. Another map, or far away: none in reach.
    ask.start = { 640, 60, 0 };
    CHECK(Choose(net, ask, way) != Choice::Road);
    ask.map = 1;
    CHECK(Choose(net, ask, way) == Choice::NoRoad);
    ask.map = 0;
    ask.start = { 0, 5000, 0 };
    ask.goal = { 600, 5000, 0 };
    CHECK(Choose(net, ask, way) == Choice::NoRoad);
    // In reach, but on the far side from the goal: no help, which is not the same as no road.
    ask.start = { -200, 0, 0 };
    ask.goal = { -500, 0, 0 };
    CHECK(Choose(net, ask, way) == Choice::OffRoadCheaper);

    // The tables are kept from search to search: a search after others, and the one where the search number starts again
    // at 1, give the first answer.
    ask.start = { 0, 60, 0 };
    ask.goal = { 660, 60, 0 };
    CHECK(Choose(net, ask, way) == Choice::Road && way.gaps == 1 && way.ways.size() == 33 && Is(way.cost, 794.6f));
    ThreadScratch().search = kNone;
    CHECK(Choose(net, ask, home) == Choice::Road && home.ways == way.ways && home.cost == way.cost && ThreadScratch().search == 1);

    // One bad row refuses the file, and says where.
    std::string const head = "0\troad\t0\t0\t0.0\t0.0\t0.0\n";
    struct { char const* rows; char const* says; } const bad[] = {
        { "0\troad\t1\t0\t15.0\n", "row 2: not seven fields" },
        { "0\troad\t1\t0\tnan\t0.0\t0.0\n", "row 2" },
        { "0\troad\t2\t0\t15.0\t0.0\t0.0\n", "row 2: not the next point" },
        { "0\troad\t0\t0\t15.0\t0.0\t0.0\n", "row 2: not the next point" },
        { "0\triver\t1\t0\t15.0\t0.0\t0.0\n", "row 2: the kind" },
        { "0\troad\t1\t0\t15000000.0\t0.0\t0.0\n", "row 2: a place off the map" },
        { "0\troad\t1\t0\t900.0\t0.0\t0.0\n", "row 2: two points of a line too far apart" },
        { "0\troad\t1\t1\t15.0\t0.0\t0.0\n", "row 2: a line that changes maps" },
        { "", "no road in the file" } };
    for (auto const& b : bad)
    {
        Network refused;
        CHECK(!Read(head + b.rows, refused, error) && error.find(b.says) != std::string::npos);
        CHECK(refused.points.empty() && refused.stretches.empty());
    }
    Network none;
    CHECK(!Read("", none, error));
    // Headings, notes, empty rows, spaces for tabs and an editor's mark at the front are no trouble.
    CHECK(Read("\xEF\xBB\xBFline kind seq map x y z\r\n# a note\n \n\n0 road 7 0 0 0 0\n0 road 8 0 15 0 0\n", none, error) &&
        none.stretches.size() == 1);

    CHECK(StretchFits(15, 30) && !StretchFits(15, 33) && LegFits(100, 230) && !LegFits(100, 231));
    CHECK(StepsFor(0) == 1 && StepsFor(8) == 1 && StepsFor(8.1f) == 2 && StepsFor(66) == 9);
    CHECK(ClampPoolPlanMs(0) == 500 && ClampPoolPlanMs(1) == 1 && ClampPoolPlanMs(250) == 250 && ClampPoolPlanMs(4000) == 500);
    CHECK(TripFits(100, 100, 3000) && TripFits(3000, 100, 3000) && !TripFits(99, 100, 3000) && !TripFits(3001, 100, 3000));

    // The line: one end for each plan, and it starts again from 0.
    Stats stats;
    NoteEnd(stats, End::Taken, 1500, false);
    NoteEnd(stats, End::Cheaper, 212000, true);
    NoteEnd(stats, End::Taken, 900, false);
    NoteEnd(stats, End::Taken, 8000, true);
    stats.roadYd = 1700;
    stats.offRoadYd = 130;
    stats.straightYd = 1436;
    stats.gaps = 2;
    CHECK(TakeLine(stats, 300, true, 52) == "travel roads (300 s, TravelRoads 1, 52 points): asked 4, taken 3, open country cheaper 1, "
        "no road in reach 0, not its own trip 0, failed before 0, no walk to the road 0, no walk along it 0, no walk off it 0, plan time 0, "
        "turn time 0, left out after turn times 0; planned road yards 1700, off road 130, straight 1436; gaps crossed 2, stretches closed 0, "
        "longest plan in a turn 1.5 ms, on the pool 212.0 ms");
    std::string const empty = TakeLine(stats, 300, false, 0);
    CHECK(empty.find("TravelRoads 0, 0 points): asked 0, taken 0,") != std::string::npos);
    CHECK(empty.find("longest plan in a turn 0.0 ms, on the pool 0.0 ms") != std::string::npos);

    std::cout << "test_road_network: " << (s_failed ? "FAILED" : std::to_string(s_checks) + " checks passed") << "\n";

    if (argc > 1)
    {
        std::ifstream file(argv[1]);
        if (!Parse(file, net, error))
        {
            std::cout << error << "\n";
            return 1;
        }
        std::cout << net.points.size() << " points, " << net.stretches.size() << " stretches\n";
        Ask trip;
        while (std::cin >> trip.start.x >> trip.start.y >> trip.goal.x >> trip.goal.y)
        {
            Choice const c = Choose(net, trip, way);
            std::cout << "straight " << Yards(trip.start, trip.goal) << (c == Choice::Road ? " road " : c == Choice::NoRoad ? " none " : " cheaper off it ")
                      << way.roadYd << " off " << way.offRoadYd << " gaps " << way.gaps << "\n";
        }
    }
    return s_failed ? 1 : 0;
}
