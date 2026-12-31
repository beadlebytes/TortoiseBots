// Tests of RoadTownsPolicy.h: no road past the guards of an enemy town, neither along it nor on the way to it or off it.
// cl /std:c++17 /EHsc /I. /Iai tools/test_road_towns.cpp

#include "playerbot/policy/travel/RoadTownsPolicy.h"

#include <iostream>
#include <random>
#include <sstream>

using namespace ai::Roads;

static int s_checks = 0;
static bool s_failed = false;
#define CHECK(x) do { ++s_checks; if (!(x)) { s_failed = true; std::cout << "FAILED line " << __LINE__ << ": " #x "\n"; } } while (0)

static float Calm(Levels const&) { return 1.0f; }

// As MakePlan asks.
static Choice Ways(Network const& net, Ask const& ask, EnemyTowns const& towns, Way& way)
{
    return Choose(net, ask, Calm,
        [&](std::uint32_t w) { return towns.ClosedPiece(net.points[net.From(w)], net.points[net.To(w)]); },
        [&](Point const& road, bool toRoad) { return towns.ClosedLeg(road, toRoad); }, way);
}

// The slow way to know it: every yard of the line, every post.
static bool Clear(std::vector<Point> const& posts, Point const& a, Point const& b)
{
    int const steps = static_cast<int>(Yards(a, b)) + 1;
    for (int i = 0; i <= steps; ++i)
        for (Point const& post : posts)
            if (Yards({ a.x + (b.x - a.x) * i / steps, a.y + (b.y - a.y) * i / steps, 0 }, post) < 59.9f)
                return false;
    return true;
}

int main()
{
    // Posts: sorted, each place once.
    std::vector<Point> posts{ { 500, 0, 9 }, { 100, 5, 0 }, { 500, 0, 0 }, { 100, -5, 0 } };
    SortPosts(posts);
    CHECK(posts.size() == 3 && posts[0].y == -5 && posts[1].y == 5 && posts[2].x == 500);

    // A line past a post: beside its middle, its ends, and a line that is a point.
    std::vector<Point> const one{ { 0, 0, 0 } };
    CHECK(NearPost(one, { -500, 59, 0 }, { 500, 59, 0 }, 60) && !NearPost(one, { -500, 61, 0 }, { 500, 61, 0 }, 60));
    CHECK(NearPost(one, { 59, 0, 0 }, { 500, 0, 0 }, 60) && !NearPost(one, { 61, 0, 0 }, { 500, 0, 0 }, 60));
    CHECK(!NearPost(one, { 50, 50, 0 }, { 50, 50, 0 }, 60) && NearPost(one, { 40, 40, 0 }, { 40, 40, 0 }, 60));
    CHECK(NearPost(one, { 0, 500, 0 }, { 0, -500, 0 }, 60) && !NearPost({}, { 0, 0, 0 }, { 0, 0, 0 }, 60));

    // Without posts nothing is closed.
    EnemyTowns const none;
    CHECK(!none.ClosedPiece({ 0, 0, 0 }, { 9, 9, 0 }) && !none.ClosedLeg({ 0, 0, 0 }, true) && !none.ClosedStep({ 0, 0, 0 }, { 9, 9, 0 }));

    // From outside: 60 yards for lines, 50 for the steps of a walk.
    EnemyTowns const outside(one, { -400, 0, 0 }, { 400, 100, 0 });
    CHECK(outside.ClosedPiece({ -10, 55, 0 }, { 10, 55, 0 }) && !outside.ClosedPiece({ -10, 65, 0 }, { 10, 65, 0 }));
    CHECK(!outside.ClosedStep({ -10, 55, 0 }, { 10, 55, 0 }) && outside.ClosedStep({ -10, 45, 0 }, { 10, 45, 0 }));
    CHECK(outside.ClosedPiece({ -100, 0, 0 }, { 100, 0, 0 })); // its ends are clear, its middle is not
    CHECK(outside.ClosedLeg({ 200, 0, 0 }, true) && !outside.ClosedLeg({ 200, 0, 0 }, false));
    CHECK(!outside.ClosedLeg({ -200, 0, 0 }, true) && outside.ClosedLeg({ -200, -100, 0 }, false));

    // From inside: out of the town, up to 300 yards from the start. A second town further on is still one.
    std::vector<Point> two{ { 0, 0, 0 }, { 290, 0, 0 }, { 900, 0, 0 } };
    EnemyTowns const inside(two, { 20, 0, 0 }, { 1500, 0, 0 });
    CHECK(!inside.ClosedPiece({ 0, 0, 0 }, { 40, 0, 0 }) && !inside.ClosedStep({ 0, 0, 0 }, { 40, 0, 0 }));
    CHECK(!inside.ClosedLeg({ 20, 700, 0 }, true));                        // straight out
    CHECK(!inside.ClosedLeg({ 20, 299, 0 }, true) && inside.ClosedLeg({ 700, 0, 0 }, true)); // at 320 the post at 290 is near
    CHECK(inside.ClosedPiece({ 700, 0, 0 }, { 20, 0, 0 }) && !inside.ClosedPiece({ 20, 700, 0 }, { 20, 0, 0 })); // both ways round
    CHECK(inside.ClosedPiece({ 850, 0, 0 }, { 860, 0, 0 }) && inside.ClosedLeg({ 800, 30, 0 }, false));

    // A road east with a town at its middle, start and goal beside it on two sides: the way on or off must not cut through.
    std::ostringstream rows;
    for (int i = 0; i <= 200; ++i)
        rows << "0 road " << i << " 0 " << i * 15 << ".0 0.0 0.0\n";
    for (int i = 0; i <= 40; ++i)
        rows << "1 road " << i << " 0 900.0 " << i * 15 << ".0 0.0\n";
    std::istringstream in(rows.str());
    Network net;
    std::string error;
    CHECK(Parse(in, net, error));
    std::vector<Point> town{ { 1500, 0, 0 }, { 1460, 0, 0 }, { 1540, 0, 0 }, { 1500, 40, 0 }, { 1500, -40, 0 } };
    // As the server reads them: which pieces are marked. From 1400 to 1600, and nothing of the other map.
    TownGuards guards;
    for (Point const& post : { Point{ 1540, 0, 0 }, Point{ 1460, 0, 0 }, Point{ 1500, 0, 0 } })
        guards.Add(0, post);
    guards.Add(1, { 300, 0, 0 });
    std::uint32_t const count = guards.Close(net);
    std::uint32_t marked = 0;
    bool right = guards.pieces.size() == net.stretches.size();
    for (std::size_t i = 0; right && i < net.stretches.size(); ++i)
    {
        Point const& a = net.points[net.stretches[i].a];
        Point const& b = net.points[net.stretches[i].b];
        right = guards.pieces[i] == (a.y == 0 && b.y == 0 && std::max(a.x, b.x) >= 1400 && std::min(a.x, b.x) <= 1600);
        marked += guards.pieces[i] ? 1 : 0;
    }
    CHECK(right && count == marked && count > 10);
    CHECK(guards.posts[0].size() == 3 && guards.posts[0][0].x == 1460 && guards.posts[0][2].x == 1540);

    SortPosts(town);
    std::mt19937 r(20261230);
    auto const pick = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(r); };
    int roads = 0, cut = 0, bad = 0;
    for (int i = 0; i < 20000; ++i)
    {
        Ask ask;
        ask.start = { pick(600, 2400), pick(-500, 500), 0 };
        ask.goal = { pick(600, 2400), pick(-500, 500), 0 };
        if (!Clear(town, ask.start, ask.start))
            continue;
        Way way, free;
        // What it would do without the rule.
        if (Ways(net, ask, none, free) == Choice::Road && (!Clear(town, ask.start, net.points[free.on]) || !Clear(town, net.points[free.off], ask.goal)))
            ++cut;
        EnemyTowns const towns(town, ask.start, ask.goal);
        if (Ways(net, ask, towns, way) != Choice::Road)
            continue;
        ++roads;
        bool clear = Clear(town, ask.start, net.points[way.on]) && Clear(town, net.points[way.off], ask.goal);
        for (std::uint32_t const w : way.ways)
            clear = clear && Clear(town, net.points[net.From(w)], net.points[net.To(w)]);
        bad += clear ? 0 : 1;
    }
    CHECK(roads > 1000 && cut > 100 && bad == 0);

    std::cout << "test_road_towns: " << s_checks << (s_failed ? " checks, FAILED" : " checks passed") << " (" << roads << " ways by road, "
              << cut << " would have cut through the town)\n";
    return s_failed ? 1 : 0;
}
