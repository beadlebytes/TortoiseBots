#pragma once
// Air arrivals (AiPlayerbot.LivingAirArrive, default 0): some of the parked bots woken for a player come in by gryphon. The
// bot enters the world on a taxi route into a flight master near that player, LivingAirStartYd before the end and out of
// everybody's sight, and flies the rest. This header picks the route, the start point and the moment; the world side is
// BotManager::WakeFarParkedByAir. World thread only, nothing here is shared with bot turns.

#include "FarParkPolicy.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

namespace TortoiseBots {
namespace AirArrive {

constexpr float kFlightYdPerSec = 32.0f;       // the core's PLAYER_FLIGHT_SPEED
constexpr float kHubEndYd = 20.0f;             // a route that ends farther from the flight master is not used
constexpr float kMaxLegYd = 2000.0f;           // two route points farther apart: a hole in the route (Alah'Thalas: 4159)
constexpr uint32_t kMaxAheadMs = 10 * 60 * 1000; // no landing is planned farther ahead than this

struct Conf
{
    bool on = false;
    int pct = 25;
    float startYd = 1500.0f;
    uint32_t gapMs = 60 * 1000;
    float hubYd = 300.0f;
    bool allHubs = true;
    std::vector<uint32_t> hubs; // taxi node numbers, if not allHubs
};

// The settings as read; hubs: numbers with anything between them, empty = every flight master. Text without a number is a
// mistake and means none, not all.
inline Conf ReadConf(int on, int pct, int startYd, int gapSec, int hubYd, std::string const& hubs)
{
    Conf conf;
    conf.on = on != 0;
    conf.pct = std::min(100, std::max(0, pct));
    conf.startYd = static_cast<float>(std::min(5000, std::max(100, startYd)));
    conf.gapMs = static_cast<uint32_t>(std::min(3600, std::max(0, gapSec))) * 1000;
    conf.hubYd = static_cast<float>(std::min(2000, std::max(10, hubYd)));
    conf.allHubs = hubs.find_first_not_of(" \t\r\n\"") == std::string::npos;
    for (size_t i = 0; i < hubs.size();)
    {
        if (hubs[i] < '0' || hubs[i] > '9')
        {
            ++i;
            continue;
        }
        size_t end = i;
        while (end < hubs.size() && hubs[end] >= '0' && hubs[end] <= '9')
            ++end;
        conf.hubs.push_back(static_cast<uint32_t>(std::strtoul(hubs.substr(i, end - i).c_str(), nullptr, 10)));
        i = end;
    }
    return conf;
}

inline std::string ConfText(Conf const& conf)
{
    std::string hubs = conf.allHubs ? "all" : conf.hubs.empty() ? "none (no number in the list)" : "";
    for (uint32_t hub : conf.hubs)
        hubs += (hubs.empty() ? "" : ",") + std::to_string(hub);
    return std::string(conf.on ? "1" : "0") + " pct=" + std::to_string(conf.pct) + " startYd=" +
        std::to_string(std::lround(conf.startYd)) + " gapSec=" + std::to_string(conf.gapMs / 1000) + " hubYd=" +
        std::to_string(std::lround(conf.hubYd)) + " hubs=" + hubs;
}

struct Point
{
    uint32_t map = 0;
    float x = 0, y = 0, z = 0;
};

inline float Dist3D(Point const& a, Point const& b)
{
    return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z));
}

// Why a route is not in the table. The crash guard is asked by the caller (BotTaxiRouteAllowed).
enum class RouteFault { None, Points, Maps, End, Hole, Guard, Count };
inline RouteFault FaultOf(std::vector<Point> const& points, Point const& hub)
{
    if (points.size() < 2)
        return RouteFault::Points;
    for (Point const& p : points)
        if (p.map != hub.map)
            return RouteFault::Maps;
    if (Director::Dist2D(points.back().x, points.back().y, hub.x, hub.y) > kHubEndYd)
        return RouteFault::End;
    for (size_t i = 1; i < points.size(); ++i)
        if (Dist3D(points[i - 1], points[i]) > kMaxLegYd)
            return RouteFault::Hole;
    return RouteFault::None;
}

struct Route
{
    uint32_t path = 0;
    uint32_t from = 0;                   // the taxi node it comes from
    bool alliance = false, horde = false; // who may fly it
    std::vector<Point> points;
    uint32_t used = 0;                   // the wake number of its last use, 0: never
    bool For(bool hordeBot) const { return hordeBot ? horde : alliance; }
};

struct Hub
{
    uint32_t node = 0;
    std::string name;
    uint32_t zone = 0;
    Point at;
    std::vector<Route> routes;
    bool planned = false;                // landMs is set
    uint32_t landMs = 0;                 // the last planned landing
};

inline uint32_t RoutesFor(Hub const& hub, bool horde)
{
    return static_cast<uint32_t>(std::count_if(hub.routes.begin(), hub.routes.end(),
        [&](Route const& r) { return r.For(horde); }));
}

// "2=8 4=5": each flight master's node number and how many routes that side has into it, "-" for none.
inline std::string HubsText(std::vector<Hub> const& hubs, bool horde)
{
    std::string text;
    for (Hub const& hub : hubs)
        if (uint32_t const routes = RoutesFor(hub, horde))
            text += (text.empty() ? "" : " ") + std::to_string(hub.node) + "=" + std::to_string(routes);
    return text.empty() ? "-" : text;
}

// The nearest flight master with a route for that side, at most LivingAirHubYd from the player; null: none.
inline Hub* HubNear(std::vector<Hub>& hubs, Conf const& conf, bool horde, uint32_t map, float x, float y)
{
    Hub* best = nullptr;
    float bestYd = conf.hubYd;
    for (Hub& hub : hubs)
    {
        if (hub.at.map != map ||
            (!conf.allHubs && std::find(conf.hubs.begin(), conf.hubs.end(), hub.node) == conf.hubs.end()))
            continue;
        float const yd = Director::Dist2D(hub.at.x, hub.at.y, x, y);
        if (yd <= bestYd && RoutesFor(hub, horde))
        {
            best = &hub;
            bestYd = yd;
        }
    }
    return best;
}

// Where the flight starts: leftYd before the end along the route (its points lie hundreds of yards apart, so mostly between
// two of them), or at its beginning if it is shorter. segment is the point before the start: the core puts the bot's own
// place in place of the first point it is given, so the flight is started from there and goes on to segment + 1.
struct Start
{
    Point at;
    uint32_t segment = 0;
    float leftYd = 0;
};
inline Start StartOf(std::vector<Point> const& points, float leftYd)
{
    Start start;
    if (points.empty())
        return start;
    for (size_t i = points.size() - 1; i > 0; --i)
    {
        Point const& a = points[i - 1];
        Point const& b = points[i];
        float const leg = Dist3D(a, b);
        if (leg > 0.0f && start.leftYd + leg >= leftYd)
        {
            float const t = (leftYd - start.leftYd) / leg; // from b back to a
            start.at = {b.map, b.x + (a.x - b.x) * t, b.y + (a.y - b.y) * t, b.z + (a.z - b.z) * t};
            start.segment = static_cast<uint32_t>(i - 1);
            start.leftYd = leftYd;
            return start;
        }
        start.leftYd += leg;
    }
    start.at = points.front();
    return start;
}

inline uint32_t FlightMs(float yd) { return static_cast<uint32_t>(std::lround(yd / kFlightYdPerSec * 1000.0f)); }

// Is a landing at landMs at least gapMs after the hub's last planned one? Safe over the wrap of the millisecond clock.
inline bool GapOk(Hub const& hub, uint32_t landMs, uint32_t gapMs)
{
    if (!hub.planned)
        return true;
    uint32_t const before = hub.landMs - landMs; // small: this one would land before the last one
    if (before && before <= kMaxAheadMs)
        return false;
    return landMs - hub.landMs >= gapMs;
}

// What became of a wake that could have come by air, each on the minute line under its own name.
enum class Refusal { None, NoHub, Zone, Unfit, Gap, PlayerNear };

struct Choice
{
    Refusal why = Refusal::None;
    Route* route = nullptr;
    Start start;
    uint32_t flightMs = 0;
};

// The route used longest ago whose landing keeps the gap and whose start is hiddenYd from every player and test anchor. roll
// decides between those never used, so that the first ones after a restart are not always the same.
inline Choice PickRoute(Hub& hub, Conf const& conf, bool horde, std::vector<FarPark::Viewer> const& viewers, float hiddenYd,
    uint32_t nowMs, uint32_t roll)
{
    Choice best;
    bool playerNear = false;
    size_t const count = hub.routes.size();
    for (size_t n = 0; n < count; ++n)
    {
        Route& route = hub.routes[(roll % count + n) % count];
        if (!route.For(horde) || (best.route && best.route->used <= route.used))
            continue;
        Start const start = StartOf(route.points, conf.startYd);
        uint32_t const flightMs = FlightMs(start.leftYd);
        if (!GapOk(hub, nowMs + flightMs, conf.gapMs))
            continue;
        if (FarPark::NearestViewerYd(viewers, start.at.map, start.at.x, start.at.y) < hiddenYd)
        {
            playerNear = true;
            continue;
        }
        best.route = &route;
        best.start = start;
        best.flightMs = flightMs;
    }
    if (!best.route)
        best.why = playerNear ? Refusal::PlayerNear : Refusal::Gap;
    return best;
}

// A bot in the air, until it is down.
struct Flight
{
    std::string hub;
    Point at;               // the flight master
    uint32_t path = 0;
    uint32_t startMs = 0;
    uint32_t plannedMs = 0;
    bool overdue = false;   // said once
    uint32_t downMs = 0;    // first seen no longer flying (its place is right a turn later, after the core's last teleport)
};
constexpr uint32_t kOverdueMs = 60 * 1000; // still flying this long after the plan: logged

struct Counts
{
    uint32_t due = 0;       // wakes for a player near a flight master with a route for the bot
    uint32_t tried = 0;     // ... that LivingAirPct sent by air
    uint32_t noHub = 0, zone = 0, unfit = 0, gap = 0, playerNear = 0; // the others and why they landed on the ground
    uint32_t failed = 0;    // it was let into the world and no flight began
    uint32_t started = 0, landed = 0, lost = 0;
    void Refused(Refusal why)
    {
        switch (why)
        {
            case Refusal::NoHub: ++noHub; break;
            case Refusal::Zone: ++zone; break;
            case Refusal::Unfit: ++unfit; break;
            case Refusal::Gap: ++gap; break;
            case Refusal::PlayerNear: ++playerNear; break;
            case Refusal::None: break;
        }
    }
};

// "air arrivals flying=2 started=1 landed=1 lost=0 due=5 tried=2 noHub=30 zone=0 unfit=0 gap=1 playerNear=0 failed=0"
inline std::string Line(Counts const& c, uint32_t flying)
{
    auto const field = [](char const* name, uint32_t value) { return std::string(" ") + name + "=" + std::to_string(value); };
    return "air arrivals" + field("flying", flying) + field("started", c.started) + field("landed", c.landed) +
        field("lost", c.lost) + field("due", c.due) + field("tried", c.tried) + field("noHub", c.noHub) +
        field("zone", c.zone) + field("unfit", c.unfit) + field("gap", c.gap) + field("playerNear", c.playerNear) +
        field("failed", c.failed);
}

} // namespace AirArrive
} // namespace TortoiseBots
