// AiPlayerbot.BlindWalkLineSec: which walks are blind, where they climb, which saved links lie under them, the lines.
//   cl /EHsc /std:c++17 /W4 /I. tools\test_blind_walk_policy.cpp
#include "../ai/playerbot/policy/travel/BlindWalkPolicy.h"

#include <cstdio>
#include <set>

static int fails = 0, checks = 0;
#define CHECK(c) do { ++checks; if (!(c)) { ++fails; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

using namespace ai::BlindWalk;

static Look Run(Course course, std::vector<Point> const& points, std::set<std::size_t> const& road = {})
{
    if (!road.empty())
        course.roadAt = *road.begin();
    return LookAt(course, points.size(), [&](std::size_t i) -> Point const& { return points[i]; },
        [&](std::size_t k) { return road.count(k) != 0; });
}

static Course Map(std::size_t mapPoints, std::size_t goal)
{
    Course course;
    course.asked = true;
    course.mapPoints = mapPoints;
    course.shift = static_cast<std::ptrdiff_t>(mapPoints) - static_cast<std::ptrdiff_t>(goal + 1);
    return course;
}

int main()
{
    CHECK(LineSec().load() == 0); // nothing before the setting is read
    CHECK(ClampLineSec(0) == 0 && ClampLineSec(5) == 30 && ClampLineSec(300) == 300 && ClampLineSec(99999) == 3600);

    std::vector<Point> const flat = { {0, 0, 0}, {10, 0, 0}, {20, 0, 0}, {30, 0, 0} };
    Course stored;
    stored.asked = true;

    // Led to the end: all points are the map's. Part: a saved tail after them. Blind: none of them.
    CHECK(Run(Map(4, 9), flat).kind == kLed);
    Look look = Run(Map(3, 1), flat); // the map to saved point 1, saved point 2 after it
    CHECK(look.kind == kPart && look.first == 2 && look.last == 3);
    look = Run(stored, flat);
    CHECK(look.kind == kBlind && look.first == 0 && look.last == 3 && look.climb == 0.0f);

    // The map ends far down the leg: the saved point after goal 3 is point 2 of the walk.
    look = Run(Map(2, 3), flat, {4, 5});
    CHECK(look.kind == kPart && look.first == 1 && look.last == 2); // 3 to 4 blind, 4 to 5 road

    // Road points. Bot on the road, with and without its own place put before them.
    Course road = stored;
    road.onRoad = true;
    CHECK(Run(road, flat, {0, 1, 2, 3}).kind == kRoad);
    road.shift = 1;
    CHECK(Run(road, flat, {0, 1, 2}).kind == kRoad);
    look = Run(road, flat, {0, 1}); // the last point is no road point
    CHECK(look.kind == kOffRoad);
    // Within 5 yd of the road's first point, which is not the leg's first: it joins the road, and may leave it later.
    CHECK(Run(road, flat, {1, 2}).kind == kRoad && Run(road, flat, {1}).kind == kOffRoad);
    CHECK(Run(road, flat, {0}).kind == kOffRoad); // the bot stands before the road's last point
    road.shift = 0;
    CHECK(Run(road, flat, {0}).kind == kOffRoad); // and on it: its first step leaves the road
    CHECK(Run(Map(3, 0), flat, {0, 1}).kind == kRoad); // the map up to the road, then along it
    // Off a road the walk to the goal is the road planner's own: no climb of it counts, whatever led to the road.
    std::vector<Point> const hill = { {0, 0, 0}, {10, 0, 0}, {20, 0, 0}, {21, 0, 9} };
    look = Run(Map(2, 0), hill, {0, 1});
    CHECK(look.kind == kOffRoad && look.climb == 0.0f);
    CHECK(Run(Map(3, 0), hill, {0}).kind == kOffRoad); // the map up to the road's last point
    CHECK(Run(Map(2, 3), flat, {0, 1}).kind == kOffRoad); // the map found no way to the road, but one to a point behind it
    CHECK(Run(Map(4, 3), flat, {0, 1}).kind == kLed);
    look = Run(stored, hill, {2}); // blind up to it
    CHECK(look.kind == kBlind && look.last == 2 && look.climb == 0.0f);
    look = Run(stored, hill, {1, 2}); // blind up to the road, along it, off it
    CHECK(look.kind == kBlind && look.first == 0 && look.last == 1 && look.climb == 0.0f);
    // The bot stands off the road and the map found no way to it: its first step is blind, the road is not.
    look = Run(stored, flat, {0, 1, 2, 3});
    CHECK(look.kind == kBlind && look.first == 0 && look.last == 1);
    // The map stops before the road: blind up to it.
    look = Run(Map(2, 0), flat, {1, 2});
    CHECK(look.kind == kPart && look.first == 1 && look.last == 2);

    // Climbs. 50 degrees is the limit; steep steps in a row add up, a flatter one or a way down ends them.
    CHECK(Run(stored, { {0, 0, 0}, {10, 0, 11.9f} }).climb == 0.0f);
    CHECK(Run(stored, { {0, 0, 0}, {10, 0, 12.0f} }).climb == 12.0f);
    look = Run(stored, { {0, 0, 0}, {1, 0, 2}, {2, 0, 4}, {3, 0, 4.1f}, {4, 0, 7} });
    CHECK(look.climb == 4.0f && look.climbFrom == 0 && look.climbTo == 2);
    look = Run(stored, { {0, 0, 0}, {1, 0, 2}, {2, 0, 1}, {3, 0, 4} });
    CHECK(look.climb == 3.0f && look.climbFrom == 2 && look.climbTo == 3);
    CHECK(Run(stored, { {0, 0, 0}, {0, 0, 5} }).climb == 5.0f); // straight up
    CHECK(Run(stored, { {0, 0, 5}, {0, 0, 0} }).climb == 0.0f); // a drop is no climb
    // A steep step of the map's own way is not counted, and does not join a blind one.
    look = Run(Map(3, 1), { {0, 0, 0}, {1, 0, 0}, {2, 0, 5}, {3, 0, 7} });
    CHECK(look.kind == kPart && look.climb == 2.0f && look.climbFrom == 2 && look.climbTo == 3);

    // Every kind counts once, so the parts make the sum. Dungeons apart.
    Stats& world = Counters(kWorld);
    for (std::uint32_t k = 0; k < kKinds; ++k)
    {
        Look one;
        one.kind = static_cast<Kind>(k);
        one.climb = 2.0f; // counts for part and blind only
        world.sent.Add(k == kBlind);
        Count(world, one, k == kBlind);
    }
    Look low;
    low.kind = kBlind;
    low.climb = kClimbYd; // not over it
    Counters(kDungeon).sent.Add(false);
    Count(Counters(kDungeon), low, false);
    std::string const line = TakeLine(300);
    CHECK(line == "walks on saved points (300 s, in brackets with a player close by): sent 9 (1): led by the map to the end 1 (0), "
        "part of the way, then blind 1 (0), blind from the start 1 (1); left out: road 1 (0), off a road 1 (0), water 1 (0), around a hazard 1 (0), "
        "one point 1 (0), refused by the core 1 (0); blind and steep climbs 2 (1), highest 2.0 yd | dungeons: "
        "sent 1 (0): led by the map to the end 0 (0), part of the way, then blind 0 (0), blind from the start 1 (0); left out: "
        "road 0 (0), off a road 0 (0), water 0 (0), around a hazard 0 (0), one point 0 (0), refused by the core 0 (0); "
        "blind and steep climbs 0 (0), highest 0.0 yd");
    CHECK(TakeLine(300).find("sent 0 (0)") != std::string::npos); // taken

    // The worst place: the highest climb wins, and a place just named is passed over.
    Worst worst;
    Place place, out;
    CHECK(!worst.Take(out));
    Point const here{ 100, 200, 30 }, there{ 500, 200, 30 };
    CHECK(!worst.Wants(1.2f, 0, here));
    CHECK(worst.Wants(3.0f, 0, here));
    place.bot = "Ann";
    place.climb = 3.0f;
    place.climbAt = here;
    worst.Offer(std::move(place));
    CHECK(!worst.Wants(2.0f, 0, there) && worst.Wants(4.0f, 0, there));
    Place lower;
    lower.bot = "Bob";
    lower.climb = 2.0f;
    worst.Offer(std::move(lower)); // lost the race
    CHECK(worst.Take(out) && out.bot == "Ann");
    CHECK(!worst.Take(out));
    CHECK(!worst.Wants(9.0f, 0, here) && worst.Wants(9.0f, 1, here) && worst.Wants(2.0f, 0, there));
    for (int i = 0; i < 16; ++i)
    {
        Place next;
        next.climb = 2.0f;
        next.climbAt = { 1000.0f + 50.0f * i, 0, 0 };
        worst.Offer(std::move(next));
        CHECK(worst.Take(out));
    }
    CHECK(worst.Wants(9.0f, 0, here)); // sixteen others since

    // Dropped unnamed: the same place may still be named.
    Worst again;
    Place kept;
    kept.climb = 3.0f;
    kept.climbAt = here;
    again.Offer(std::move(kept));
    again.Drop();
    CHECK(!again.Take(out) && again.Wants(2.0f, 0, here));

    // The kept part of a long stretch holds the climb.
    CHECK((Window(10, 3, 5) == std::pair<std::size_t, std::size_t>{ 0, 10 }));
    CHECK((Window(200, 3, 5) == std::pair<std::size_t, std::size_t>{ 0, 64 }));
    CHECK((Window(200, 150, 152) == std::pair<std::size_t, std::size_t>{ 150, 200 }));

    // Links under a walk. The walk leaves out link one's last point; link two begins 2 yd from it, and only it says so.
    std::vector<Point> const one = { {0, 0, 0}, {10, 0, 0}, {20, 0, 0} }, two = { {22, 0, 0}, {30, 0, 0}, {40, 0, 0} };
    std::vector<Point> const walk = { {0, 0, 0}, {10, 0, 0}, {22, 0, 0}, {30, 0, 0} };
    auto const on = [](std::vector<Point> const& way, bool stand, std::vector<Point> const& link, std::vector<Point> const& next)
    {
        std::set<std::size_t> hits;
        StepsOnLink(way, stand, link.size(), [&](std::size_t k) { return link[k]; },
            [&](Point const& p) { return !next.empty() && BeginsAt(p, next.size(), 0, next.data()); }, [&](std::size_t i, Point const&) { hits.insert(i); });
        return hits;
    };
    auto const steps = [&](std::vector<Point> const& link, std::vector<Point> const& next = {}) { return on(walk, false, link, next); };
    CHECK((steps(one, two) == std::set<std::size_t>{ 0, 1 }));
    CHECK((steps(one) == std::set<std::size_t>{ 0 })); // nothing goes on from there: not its last step
    // However far off the next link begins.
    std::vector<Point> const top = { {15, 0, 90}, {30, 0, 90}, {40, 0, 90} };
    CHECK((on({ {10, 0, 0}, {15, 0, 90}, {30, 0, 90} }, false, one, top) == std::set<std::size_t>{ 0 }));
    // The bot's own place first: within 5 yd of the point it came from.
    CHECK((on({ {12, 0, 1}, {15, 0, 90}, {30, 0, 90} }, true, one, top) == std::set<std::size_t>{ 0 }));
    CHECK(on({ {12, 0, 1}, {15, 0, 90}, {30, 0, 90} }, false, one, top).empty());
    CHECK(on({ {10, 0, 8}, {15, 0, 90}, {30, 0, 90} }, true, one, top).empty());
    // Which links the climb is booked on: the link's own step decides.
    Place climbing;
    climbing.standFirst = true;
    climbing.climbTo = 2;
    climbing.points = { {1, 0, 0.5f}, {4, 0, 5}, {8, 0, 5} }; // the bot stands under a flat link
    CHECK(!OnClimb(climbing, 0, { 0, 0, 5 }) && !OnClimb(climbing, 1, { 4, 0, 5 }));
    CHECK(OnClimb(climbing, 0, { 1, 0, 0 })); // the link before ends in that climb
    climbing.points = { {4, 0, 4.7f}, {4, 0, 5}, {5, 0, 97} }; // inches under the joint, the climb after it
    CHECK(!OnClimb(climbing, 0, { 3.9f, 0, 4.5f }) && OnClimb(climbing, 1, { 4, 0, 5 }));
    climbing.standFirst = false;
    climbing.climbFrom = climbing.climbTo = 1;
    CHECK(!OnClimb(climbing, 1, { 4, 0, 5 })); // steep, but not the climb of the line
    // Points left out at a portal or a transport stop, but one always stays.
    CHECK(BeginsAt(two[1], 3, 1, two.data()) && !BeginsAt(two[0], 3, 1, two.data()));
    CHECK(BeginsAt(two[0], 2, 1, two.data()) && BeginsAt(two[0], 1, 1, two.data()));
    CHECK(BeginsAt(two[0], 3, 0, two.data()) && !BeginsAt(two[1], 3, 0, two.data()));
    CHECK(Steep(one[0], top[0]) && !Steep(top[0], one[0]) && !Steep(one[0], one[1]));
    CHECK((steps(two) == std::set<std::size_t>{ 2 }));
    CHECK(steps({ {30, 0, 0}, {22, 0, 0}, {10, 0, 0} }).empty());   // the way back is another link
    CHECK(steps({ {0, 0, 0}, {0, 10, 0}, {0, 20, 0} }).empty());    // shares its first point only
    CHECK(steps({ {0, 0, 9}, {10, 0, 9}, {20, 0, 9} }).empty());    // the floor above

    out = Place();
    out.bot = "Ann";
    out.map = 1;
    out.kind = kPart;
    out.player = true;
    out.stand = { 1, 2, 3 };
    out.end = { 4, 5, 6 };
    out.climbAt = { 7, 8, 9 };
    out.climb = 5.2f;
    out.savedRise = 0.1f;
    CHECK(PlaceLine(out, "links 1381>1382, climb on 1381>1382") == "worst walk on saved points: Ann: map 1 from 1.0 2.0 3.0 to 4.0 5.0 6.0, "
        "blind after a part, climb 5.2 yd (saved points rise 0.1 there) at 7.0 8.0 9.0, player 1, links 1381>1382, climb on 1381>1382, goal none");
    auto const ending = [&out] { std::string const line = PlaceLine(out, "links -"); return line.substr(line.find("links -")); };
    out.hasGoal = true;
    out.goal = { -14400.5f, 400.25f, 20 };
    CHECK(ending() == "links -, goal 0 -14400.5 400.2 20.0");
    out.goalKind = "vendor";
    out.goalEntry = 2482;
    CHECK(ending() == "links -, goal 0 -14400.5 400.2 20.0 vendor 2482");
    out.goalMap = 1;
    out.goalKind = "mail";
    out.goalEntry = -142102;
    CHECK(ending() == "links -, goal 1 -14400.5 400.2 20.0 mail -142102");

    if (fails)
        std::printf("%d of %d checks failed\n", fails, checks);
    else
        std::printf("blind walk policy: all %d checks passed\n", checks);
    return fails ? 1 : 0;
}
