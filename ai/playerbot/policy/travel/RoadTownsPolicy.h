#pragma once

// Roads and the towns of the other side (AiPlayerbot.TravelRoads with AvoidHostileTowns). The trip was only checked along the
// way without roads (RouteVerdict), so a way over the road must keep clear of enemy guards by itself: the pieces of road, the
// line to the road and the line off it. A bot that starts in such a town may walk out of it.
// Tested in tools/test_road_towns.cpp.

#include "playerbot/policy/travel/RoadNetworkPolicy.h"
#include "playerbot/policy/travel/TravelRouteDangerPolicy.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

namespace ai
{
namespace Roads
{
    // A walk of the walking map bends a little beside the line that was checked at TRAVEL_ROUTE_SAMPLE_RADIUS_YD. Guards see
    // a bot from 45 yards at most.
    constexpr float kWalkToGuardYd = 50.0f;
    // The walk of a shorter piece of road (at most half as long again and 10 yards) cannot bend much towards a guard.
    constexpr float kStraightPieceYd = 20.0f;

    inline void SortPosts(std::vector<Point>& posts)
    {
        auto const place = [](Point const& p) { return std::make_pair(p.x, p.y); };
        std::sort(posts.begin(), posts.end(), [&](Point const& a, Point const& b) { return place(a) < place(b); });
        posts.erase(std::unique(posts.begin(), posts.end(), [&](Point const& a, Point const& b) { return place(a) == place(b); }), posts.end());
    }

    // Whether the line from a to b comes within yards of a post. posts: after SortPosts.
    inline bool NearPost(std::vector<Point> const& posts, Point const& a, Point const& b, float yards)
    {
        float const dx = b.x - a.x, dy = b.y - a.y, length2 = dx * dx + dy * dy;
        float const lowX = std::min(a.x, b.x) - yards, highX = std::max(a.x, b.x) + yards;
        float const lowY = std::min(a.y, b.y) - yards, highY = std::max(a.y, b.y) + yards;
        auto at = std::lower_bound(posts.begin(), posts.end(), lowX, [](Point const& p, float x) { return p.x < x; });
        for (; at != posts.end() && at->x <= highX; ++at)
        {
            if (at->y < lowY || at->y > highY)
                continue;
            float const along = length2 > 0.0f ? ((at->x - a.x) * dx + (at->y - a.y) * dy) / length2 : 0.0f;
            float const t = std::max(0.0f, std::min(1.0f, along));
            float const ex = a.x + t * dx - at->x, ey = a.y + t * dy - at->y;
            if (ex * ex + ey * ey <= yards * yards)
                return true;
        }
        return false;
    }

    // The town guards that attack one side's bots: read once with the road file, never changed after Close.
    struct TownGuards
    {
        std::map<std::uint32_t, std::vector<Point>> posts; // by map
        std::vector<bool> pieces;                          // by stretch: it comes near one

        void Add(std::uint32_t map, Point const& post) { posts[map].push_back(post); }

        // After the last Add. Returns how many pieces of road are closed to that side.
        std::uint32_t Close(Network const& net)
        {
            for (auto& onMap : posts)
                SortPosts(onMap.second);
            pieces.assign(net.stretches.size(), false);
            std::uint32_t count = 0;
            for (std::size_t i = 0; i < net.stretches.size(); ++i)
            {
                Stretch const& piece = net.stretches[i];
                auto const found = posts.find(net.mapOf[piece.a]);
                if (found == posts.end() || !NearPost(found->second, net.points[piece.a], net.points[piece.b], TRAVEL_ROUTE_SAMPLE_RADIUS_YD))
                    continue;
                pieces[i] = true;
                ++count;
            }
            return count;
        }
    };

    // The enemy guards of one plan. Made without posts it closes nothing.
    class EnemyTowns
    {
    public:
        EnemyTowns() = default;

        // posts: all of the map whose guards attack the bot's side, after SortPosts; they must outlive this.
        EnemyTowns(std::vector<Point> const& posts, Point const& start, Point const& goal) : all(&posts), start(start), goal(goal)
        {
            startsInTown = NearPost(posts, start, start, TRAVEL_ROUTE_SAMPLE_RADIUS_YD);
            // No line to or from the road that Choose looks at is longer than the straight way.
            float const reach = Yards(start, goal) + TRAVEL_ROUTE_SAMPLE_RADIUS_YD;
            for (Point const& post : posts)
                if (Yards(start, post) <= reach || Yards(goal, post) <= reach)
                    legs.push_back(post);
        }

        // For Choose: the straight line from the start to a point of the road, or from there to the goal.
        bool ClosedLeg(Point const& road, bool toRoad) const
        {
            return !legs.empty() && Past(legs, toRoad ? start : road, toRoad ? road : goal, TRAVEL_ROUTE_SAMPLE_RADIUS_YD);
        }
        bool ClosedPiece(Point const& a, Point const& b) const { return all && Past(*all, a, b, TRAVEL_ROUTE_SAMPLE_RADIUS_YD); }
        // A step of a walk that was found.
        bool ClosedStep(Point const& a, Point const& b) const { return all && Past(*all, a, b, kWalkToGuardYd); }

    private:
        bool Past(std::vector<Point> const& posts, Point a, Point b, float yards) const
        {
            if (startsInTown)
            {
                bool const aOut = TravelRouteWaypointInWalkout(Yards(start, a)), bOut = TravelRouteWaypointInWalkout(Yards(start, b));
                if (aOut && bOut)
                    return false;
                if (aOut)
                    a = Edge(a, b);
                else if (bOut)
                    b = Edge(b, a);
            }
            return NearPost(posts, a, b, yards);
        }

        // Where the line from inside the walk-out ground to outside leaves it.
        Point Edge(Point const& inside, Point const& outside) const
        {
            float const dx = outside.x - inside.x, dy = outside.y - inside.y, fx = inside.x - start.x, fy = inside.y - start.y;
            float const a = dx * dx + dy * dy, b = fx * dx + fy * dy;
            float const c = fx * fx + fy * fy - TRAVEL_ROUTE_TOWN_WALKOUT_YD * TRAVEL_ROUTE_TOWN_WALKOUT_YD;
            float const t = (std::sqrt(std::max(0.0f, b * b - a * c)) - b) / a; // a > 0: one end is inside, one outside
            return { inside.x + t * dx, inside.y + t * dy, inside.z };
        }

        std::vector<Point> const* all = nullptr;
        std::vector<Point> legs; // the posts a line to or from the road can come near
        Point start, goal;
        bool startsInTown = false;
    };
}
}
