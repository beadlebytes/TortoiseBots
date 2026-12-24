// Air arrivals (runtime/AirArrivalPolicy.h): settings, route rules, start point, landing gap and route choice. Standalone:
// cl /std:c++17 /EHsc /I. tools\test_air_arrival_policy.cpp
#include "runtime/AirArrivalPolicy.h"

#include <cstdio>

static int g_fail = 0;
#define CHECKR(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

namespace A = TortoiseBots::AirArrive;

static bool Near(float a, float b) { return std::fabs(a - b) < 0.5f; }

static A::Route MakeRoute(uint32_t path, float fromX, bool alliance, bool horde)
{
    A::Route r;
    r.path = path;
    r.alliance = alliance;
    r.horde = horde;
    r.points = {{0, fromX, 0, 100}, {0, fromX / 2, 0, 100}, {0, 0, 0, 100}};
    return r;
}

int main()
{
    // Settings: defaults, limits, the hub list.
    A::Conf conf = A::ReadConf(0, 25, 1500, 60, 300, "");
    CHECKR(!conf.on && conf.allHubs && conf.gapMs == 60000);
    CHECKR(A::ConfText(conf) == "0 pct=25 startYd=1500 gapSec=60 hubYd=300 hubs=all");
    A::Conf const wild = A::ReadConf(7, 400, 1, -5, 99999, " 2, 6;23 ");
    CHECKR(wild.on && wild.pct == 100 && wild.startYd == 100.0f && wild.gapMs == 0 && wild.hubYd == 2000.0f);
    CHECKR(!wild.allHubs && wild.hubs == std::vector<uint32_t>({2, 6, 23}));
    CHECKR(A::ConfText(wild) == "1 pct=100 startYd=100 gapSec=0 hubYd=2000 hubs=2,6,23");
    A::Conf const wrong = A::ReadConf(1, 25, 1500, 60, 300, "Stormwind");
    CHECKR(!wrong.allHubs && wrong.hubs.empty());

    // Route rules.
    A::Point const master{0, 0, 0, 95};
    CHECKR(A::FaultOf({{0, 0, 0, 100}}, master) == A::RouteFault::Points);
    CHECKR(A::FaultOf({{1, 500, 0, 100}, {0, 0, 0, 100}}, master) == A::RouteFault::Maps);
    CHECKR(A::FaultOf({{0, 500, 0, 100}, {0, 27, 0, 100}}, master) == A::RouteFault::End);
    CHECKR(A::FaultOf({{0, 4159, 0, 100}, {0, 0, 0, 100}}, master) == A::RouteFault::Hole);
    CHECKR(A::FaultOf({{0, 500, 0, 100}, {0, 19, 0, 100}}, master) == A::RouteFault::None);

    // Start point: between two points, on a point, and the whole route when it is shorter.
    std::vector<A::Point> const line = {{0, 1000, 0, 200}, {0, 600, 0, 200}, {0, 0, 0, 200}};
    A::Start s = A::StartOf(line, 800);
    CHECKR(Near(s.at.x, 800) && Near(s.at.z, 200) && s.segment == 0 && Near(s.leftYd, 800));
    s = A::StartOf(line, 150);
    CHECKR(Near(s.at.x, 150) && s.segment == 1 && Near(s.leftYd, 150));
    s = A::StartOf(line, 600);
    CHECKR(Near(s.at.x, 600) && s.segment == 1);
    s = A::StartOf(line, 5000);
    CHECKR(Near(s.at.x, 1000) && s.segment == 0 && Near(s.leftYd, 1000));
    // The point before the start always has one after it: a flight is never started from the last point.
    for (float left = 0; left < 1200; left += 50)
        CHECKR(A::StartOf(line, left).segment + 1 < line.size());
    // Two points on the same spot do not divide by zero.
    s = A::StartOf({{0, 100, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}}, 50);
    CHECKR(Near(s.at.x, 50) && s.segment == 0);
    CHECKR(A::FlightMs(1600) == 50000);

    // The gap between landings, also over the wrap of the clock and long after the last one.
    A::Hub hub;
    CHECKR(A::GapOk(hub, 5, 60000));
    hub.planned = true;
    hub.landMs = 100000;
    CHECKR(!A::GapOk(hub, 159999, 60000) && A::GapOk(hub, 160000, 60000));
    CHECKR(!A::GapOk(hub, 90000, 60000)); // before the last one
    CHECKR(!A::GapOk(hub, 100000, 60000) && A::GapOk(hub, 100000, 0));
    CHECKR(A::GapOk(hub, 100000u + 3000000000u, 60000)); // 35 days later
    hub.landMs = 0xFFFFFFFFu - 9999; // 10 s before the wrap
    CHECKR(!A::GapOk(hub, 49999, 60000) && A::GapOk(hub, 50000, 60000));

    // The flight master near the player: in reach, on the list, with a route for the side.
    std::vector<A::Hub> hubs(2);
    hubs[0].node = 2;
    hubs[0].at = {0, 0, 0, 95};
    hubs[0].routes = {MakeRoute(10, 2000, true, false), MakeRoute(11, -2000, true, false), MakeRoute(12, 1000, false, true)};
    hubs[1].node = 6;
    hubs[1].at = {0, 100, 0, 95};
    hubs[1].routes = {MakeRoute(20, 2000, false, true)};
    CHECKR(A::HubNear(hubs, conf, false, 0, 90, 0) == &hubs[0]); // the nearer one has no Alliance route
    CHECKR(A::HubNear(hubs, conf, true, 0, 90, 0) == &hubs[1]);
    CHECKR(!A::HubNear(hubs, conf, false, 0, 301, 0) && !A::HubNear(hubs, conf, false, 1, 0, 0));
    CHECKR(!A::HubNear(hubs, A::ReadConf(1, 25, 1500, 60, 300, "6"), false, 0, 0, 0));
    CHECKR(!A::HubNear(hubs, wrong, false, 0, 0, 0));

    CHECKR(A::HubsText(hubs, false) == "2=2" && A::HubsText(hubs, true) == "2=1 6=1" && A::HubsText({}, true) == "-");

    // The route used longest ago, never the other side's.
    A::Hub& sw = hubs[0];
    std::vector<TortoiseBots::FarPark::Viewer> viewers = {{0, 0.0f, 0.0f, 95.0f, false}};
    A::Choice c = A::PickRoute(sw, conf, false, viewers, 300, 1000, 0);
    CHECKR(c.route && c.route->path == 10 && Near(c.start.at.x, 1500) && c.flightMs == 46875);
    CHECKR(A::PickRoute(sw, conf, false, viewers, 300, 1000, 1).route->path == 11); // the roll, both never used
    sw.routes[0].used = 1;
    CHECKR(A::PickRoute(sw, conf, false, viewers, 300, 1000, 0).route->path == 11);
    sw.routes[1].used = 2;
    CHECKR(A::PickRoute(sw, conf, false, viewers, 300, 1000, 1).route->path == 10);
    // A shorter route starts at its beginning.
    c = A::PickRoute(sw, conf, true, viewers, 300, 1000, 0);
    CHECKR(c.route && c.route->path == 12 && Near(c.start.leftYd, 1000) && c.flightMs == 31250);
    // Another player near the start: the other route; near both: none, and the reason.
    viewers.push_back({0, 1500.0f, 299.0f, 0.0f, false});
    CHECKR(A::PickRoute(sw, conf, false, viewers, 300, 1000, 0).route->path == 11);
    viewers.push_back({0, -1500.0f, 0.0f, 0.0f, true}); // a flying player counts too
    c = A::PickRoute(sw, conf, false, viewers, 300, 1000, 0);
    CHECKR(!c.route && c.why == A::Refusal::PlayerNear);
    viewers.resize(1);
    sw.planned = true;
    sw.landMs = 1000 + 46875;
    c = A::PickRoute(sw, conf, false, viewers, 300, 1000, 0);
    CHECKR(!c.route && c.why == A::Refusal::Gap);
    CHECKR(A::PickRoute(sw, conf, false, viewers, 300, 61000, 0).route);

    // The minute line.
    A::Counts counts;
    counts.Refused(A::Refusal::Gap);
    counts.Refused(A::Refusal::None);
    CHECKR(A::Line(counts, 2) == "air arrivals flying=2 started=0 landed=0 lost=0 due=0 tried=0 noHub=0 zone=0 unfit=0 gap=1 "
        "playerNear=0 failed=0");

    std::printf(g_fail ? "%d FAILED\n" : "air arrival policy: passed\n", g_fail);
    return g_fail ? 1 : 0;
}
