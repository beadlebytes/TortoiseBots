// Standalone test for routes whose join point can't be reached (AiPlayerbot.RouteKeepOnBadJoin).
// Build: cl /std:c++17 /EHsc /I. tools/test_route_join.cpp

#include "../ai/playerbot/policy/travel/RouteJoinPolicy.h"

#include <iostream>

using namespace ai::RouteJoin;

static int s_checks = 0, s_failed = 0;
#define CHECK(c) do { ++s_checks; if (!(c)) { ++s_failed; std::cout << "FAILED line " << __LINE__ << ": " #c "\n"; } } while (0)

int main()
{
    CHECK(On().load() == 0);

    // Where the bot takes up its route, on a line of points along x (y and z 0).
    std::vector<float> xs;
    float botX = 0.0f, botY = 0.0f;
    std::size_t unusable = 99;
    std::vector<float> offs; // how far a step lies beside the line
    auto const take = [&]()
    {
        return FindTakeUp(xs.size(), 25.0f, [&](std::size_t i) { return i != unusable; },
            [&](std::size_t i) { return (xs[i] - botX) * (xs[i] - botX) + botY * botY; },
            [&](std::size_t i) { return xs[i] == xs[i + 1] ? 0.0f : (botX - xs[i]) / (xs[i + 1] - xs[i]); },
            [&](std::size_t i, float) { float const y = botY - (i < offs.size() ? offs[i] : 0.0f); return y * y; });
    };
    auto const is = [&](std::size_t held, std::size_t at, bool beside) { TakeUp const u = take(); return u.held == held && u.at == at && u.beside == beside; };
    xs = { 0.0f, 10.0f, 20.0f, 80.0f };
    botX = 10.5f;
    CHECK(is(1, 2, true)); // within 5 yd of a point and past it: on to the next
    botX = 9.0f;
    CHECK(is(1, 1, true) && !take().onStep); // before it
    botX = 41.0f;
    CHECK(is(2, 3, true)); // 21 yd behind it, on the line of the long step: goes on, not back
    botY = 8.0f;
    CHECK(is(2, 3, false)); // past it beside the line: a path to the next point, never back
    botY = 0.0f;
    botX = 51.0f;
    CHECK(is(3, 3, true)); // past the middle of the long step: on to its end, no search
    botX = 74.0f;
    CHECK(is(3, 3, true));
    xs = { 0.0f, 10.0f, 20.0f, 80.0f, 90.0f };
    botX = 60.0f;
    CHECK(is(3, 3, true));
    botY = 8.0f;
    CHECK(is(3, 3, false)); // beside the line there: a path to the step's end
    xs = { 0.0f, 10.0f, 10.4f, 37.0f };
    botX = 22.0f;
    botY = 1.0f;
    CHECK(is(2, 3, true)); // two points almost on one spot, then a long step
    xs = { 0.0f, 10.4f, 10.0f, 37.0f };
    CHECK(is(2, 3, true)); // the first of the two is the nearest: still the step, not back
    xs = { 0.0f, 60.0f, 0.0f };
    botX = 25.0f;
    CHECK(is(2, 2, true)); // out and back on one line: the way back
    offs = { 0.0f, 3.0f };
    CHECK(is(0, 1, true)); // a sharp bend: the step the bot is on, not the one that comes back near it
    offs = { 0.0f, 0.5f };
    CHECK(is(2, 2, true)); // the same road, half a yard beside
    offs = { 3.0f, 0.0f };
    CHECK(is(2, 2, true));
    offs.clear();
    unusable = 1;
    CHECK(!take().beside); // no step to or from a portal
    unusable = 99;
    xs = { 0.0f, 10.0f, 20.0f, 80.0f };
    botY = 8.0f;
    botX = -20.0f;
    CHECK(is(0, 0, false)); // before the route: a path to its first point
    botX = 95.0f;
    CHECK(is(3, 3, false)); // behind the end
    botX = 41.0f;
    unusable = 3;
    CHECK(is(2, 2, false)); // the next point is a portal or on another map
    unusable = 99;
    botY = 0.0f;
    xs = { 0.0f, 10.0f, 20.0f, 13.0f, 3.0f }; // out and back on the same road
    botX = 10.5f;
    CHECK(is(3, 4, true)); // the last point within 5 yd, not the nearest: no second trip out
    botX = -12.0f;
    xs = { 40.0f, 0.0f, 0.0f, 30.0f };
    CHECK(is(2, 2, false)); // twice the same point: the later one
    unusable = 0;
    xs = { -12.0f, 0.0f };
    CHECK(is(1, 1, false)); // a point that can't be walked to is never the one

    // From the join to the start of the move: a later stretch passes near the bot, behind a wall or a floor higher.
    struct P { float x, y; };
    std::vector<P> way;
    P bot{ 1, 0 };
    auto const sq = [&](P a) { return (a.x - bot.x) * (a.x - bot.x) + (a.y - bot.y) * (a.y - bot.y); };
    auto const along = [&](std::size_t i)
    {
        if (i + 1 >= way.size())
            return 0.0f;
        P const a = way[i], d{ way[i + 1].x - a.x, way[i + 1].y - a.y };
        return ((bot.x - a.x) * d.x + (bot.y - a.y) * d.y) / (d.x * d.x + d.y * d.y);
    };
    TakeUp up;
    auto const onWay = [&](std::size_t i, float t) { return P{ way[i].x + (way[i + 1].x - way[i].x) * t, way[i].y + (way[i + 1].y - way[i].y) * t }; };
    std::size_t startAt = 0; // moveStart's answer as an index into way
    // Where the move starts on the kept route: makeShortCut, then getNextPoint with maxDist 0.
    auto const moveStart = [&]
    {
        up = FindTakeUp(way.size(), 25.0f, [](std::size_t) { return true; }, [&](std::size_t i) { return sq(way[i]); }, along,
            [&](std::size_t i, float t) { return sq(onWay(i, t)); });
        std::size_t const at = up.at;
        if (up.onStep)
        {
            P const a = way[at - 1], b = way[at];
            float const t = AheadOnStep(along(at - 1), std::sqrt((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y)));
            std::vector<P> front{ bot };
            if (t < 1.0f)
                front.push_back(onWay(at - 1, t));
            way.erase(way.begin(), way.begin() + at);
            way.insert(way.begin(), front.begin(), front.end());
        }
        else
            way.erase(way.begin(), way.begin() + at);
        std::size_t first = 0; // the nearest of all, the later of two as near
        for (std::size_t i = 1; i < way.size(); ++i)
            if (sq(way[i]) <= sq(way[first]))
                first = i;
        if (sq(way[first]) == 0.0f && first + 1 < way.size()) // shouldMoveToNextPoint: on from a point at the bot's own place
            ++first;
        float const t = along(first);
        startAt = t > 0.0f && t < 1.0f ? first + 1 : first;
        return way[startAt];
    };
    auto const isAt = [](P a, float x, float y) { return std::fabs(a.x - x) < 0.01f && std::fabs(a.y - y) < 0.01f; };
    way = { { -40, 0 }, { -30, 0 }, { 30, 0 }, { 40, 0 }, { 40, 60 }, { 0, 60 }, { 0, 12 }, { 0, 70 } };
    CHECK(isAt(moveStart(), 2, 0) && up.onStep && up.held == 2 && up.at == 2 && std::fabs(up.nearestSq - 145.0f) < 0.1f);
    CHECK(way[2].x == 30.0f); // then the end of its step
    way = { { 0, 0 }, { 60, 0 }, { 20, 20 }, { 20, 80 } };
    bot = { 45, 2 };
    CHECK(isAt(moveStart(), 46, 0) && way[2].x == 60.0f); // a sharp bend behind the step: its end is not left out
    way = { { 0, 0 }, { 60, 0 }, { 20, 20 }, { 20, 80 } };
    bot = { 59.5f, -4.89f };
    CHECK(isAt(moveStart(), 60, 0) && !up.onStep); // a yard before the end: it is close to the end itself
    way = { { 0, 0 }, { 60, 0 }, { 20, 20 }, { 20, 80 } };
    bot = { 30, 4.95f };
    moveStart();
    CHECK(!up.beside); // the point ahead would lie over 5 yd off, and the next move might go back to it
    CHECK(AheadOnStep(0.5f, 10.0f) > 0.59f && AheadOnStep(0.5f, 10.0f) < 0.61f && std::fabs(AheadOnStep(0.95f, 10.0f) - 0.975f) < 0.0001f && AheadOnStep(0.0f, 0.0f) == 1.0f);

    std::size_t closed = 99;
    auto const apart = [](P a, P b) { return (a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y); };
    auto const has = [&](TakeUp const& u, P join)
    {
        return MoveHasAnotherPoint(way.size(), u, 125.0f, [&](std::size_t i) { return i != closed; },
            [&](std::size_t i) { return apart(way[i], way[i + 1]); }, [&](std::size_t i) { return apart(way[i], join); });
    };
    auto const another = [&](std::size_t next, P join) // the bot on the step that ends at next
    {
        TakeUp u;
        u.onStep = true;
        u.at = next;
        return has(u, join);
    };
    way = { { 0, 0 }, { 60, 0 } };
    CHECK(!another(1, { 60, 0 })); // the route ends at the point without a path: dropped
    CHECK(another(1, { 90, 0 })); // another join: kept
    way = { { 0, 0 }, { 60, 0 }, { 59.2f, 0 } };
    CHECK(!another(1, { 60, 0 }) && !another(1, { 59.2f, 0 })); // two points on one spot, then the end; the join is either
    way = { { 0, 0 }, { 60, 0 }, { 60, 0 }, { 60.8f, 0 }, { 90, 0 } };
    CHECK(!another(1, { 60, 0 })); // three points close together, then a long step
    way = { { 0, 0 }, { 60, 0 }, { 62, 0 }, { 64, 0 } };
    CHECK(!another(1, { 62, 0 })); // the join between two others
    way = { { 0, 0 }, { 60, 0 }, { 60, 0 }, { 66, 0 }, { 90, 0 } };
    CHECK(another(1, { 60, 0 })); // a real later point behind the twin
    closed = 3;
    CHECK(!another(1, { 60, 0 })); // not walked to
    way = { { 0, 0 }, { 60, 0 }, { 72, 0 } };
    CHECK(!another(1, { 60, 0 })); // a long step right behind it
    closed = 99;
    way = { { -10, 0 }, { 0, 0 }, { 14, 0 }, { 14.8f, 0 }, { 40, 0 } };
    bot = { 4.5f, 0 };
    moveStart();
    CHECK(up.beside && up.onStep && up.held == 1 && up.at == 2); // close to the point it has just left: it makes for the next one
    way = { { -10, 0 }, { 0, 0 }, { 14, 0 }, { 40, 0 } };
    CHECK(!has(up, { 14, 0 })); // the move ends at the long step behind the one it makes for
    way = { { -10, 0 }, { 0, 0 }, { 14, 0 }, { 14.8f, 0 }, { 40, 0 } };
    CHECK(!has(up, { 14, 0 })); // nor behind its twin
    way = { { -10, 0 }, { 0, 0 }, { 14, 0 } };
    CHECK(!has(up, { 14, 0 }) && has(up, { 40, 0 })); // one point left: the join, or not
    bot = { -4, 0 };
    moveStart();
    CHECK(up.at == 1 && !up.onStep); // close to the point before it
    way = { { -10, 0 }, { 0, 0 }, { 14, 0 } };
    CHECK(has(up, { 0, 0 })); // it goes over the step behind that one

    // The place where a bot beside its route takes it up: what it must see, or get to by a path.
    auto const length = [&](std::size_t i) { return std::sqrt(apart(way[i], way[i + 1])); };
    auto const placeOf = [&](std::vector<P> const& route, P at)
    {
        way = route;
        bot = at;
        moveStart(); // cuts way
        way = route;
        float const t = up.onStep ? PlaceOnStep(up, along(up.at - 1), length(up.at - 1)) : 1.0f;
        return t < 1.0f ? onWay(up.at - 1, t) : way[up.at];
    };
    CHECK(isAt(placeOf({ { 0, 0 }, { 20, 0 }, { 40, 0 } }, { 10, 4 }), 11, 0) && up.onStep); // on a step: its own place, a yard on
    CHECK(isAt(placeOf({ { 0, 0 }, { 20, 0 }, { 40, 0 } }, { -3, 2 }), 0, 0) && !up.onStep); // before a point: the point
    CHECK(isAt(placeOf({ { 0, 0 }, { 20, 0 }, { 40, 0 } }, { 22, 3 }), 23, 0) && up.onStep && up.held == 1); // past it: on the step behind it
    CHECK(isAt(placeOf({ { 0, 0 }, { 20, 0 }, { 40, 0 } }, { 20, 0 }), 21, 0) && up.at == 2); // at the very point
    CHECK(isAt(placeOf({ { 0, 0 }, { 20, 0 } }, { 21, 3 }), 20, 0) && !up.onStep); // behind the route's end
    // Stormwind, 2051>2047: the bots stood behind a house, 3 to 5 yd from this step.
    P const house = placeOf({ { -8714.7f, 728.5f }, { -8699.8f, 715.8f } }, { -8708.0f, 716.8f });
    CHECK(up.beside && up.onStep && std::sqrt(apart(house, { -8705.1f, 720.4f })) < 1.2f); // a yard on from its own place on the step

    // A way round a wall: getNextPoint starts at the bot's own place and leaves the next point out when the bot is beside the step
    // behind it. With a point more on the first stretch it goes to that one.
    auto const second = [&](bool lead)
    {
        std::vector<P> const& w = way;
        P const a = w[0], b = w[1];
        float const t = LeadShare(length(0));
        P const first = lead ? P{ a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t } : b, then = lead ? b : w[2];
        P const d{ then.x - first.x, then.y - first.y };
        float const on = ((bot.x - first.x) * d.x + (bot.y - first.y) * d.y) / (d.x * d.x + d.y * d.y);
        return !(on > 0.0f && on < 1.0f); // the first one is not left out
    };
    bot = { 0, 0 };
    way = { { 0, 0 }, { -8, 0.5f }, { -0.4f, 3 }, { 1, 3.5f } };
    CHECK(!second(false) && second(true));
    way = { { 0, 0 }, { -2, 0.2f }, { -0.65f, 1.7f }, { 1, 3.5f } };
    CHECK(!second(false) && second(true));
    way = { { 0, 0 }, { 0.6f, 0 }, { 0, 1 } };
    CHECK(second(true) && LeadShare(0.6f) == 0.5f && LeadShare(0.0f) == 0.0f && LeadShare(4.0f) == 0.25f);

    // The limit on the distance.
    CHECK(MaxYd().load() == 15.0f && IsNearEnough(15.0f, 15.0f) && !IsNearEnough(15.1f, 15.0f) && IsNearEnough(300.0f, 0.0f));
    CHECK(ClampMaxYd(-1.0f) == 0.0f && ClampMaxYd(std::nanf("")) == 0.0f && ClampMaxYd(20.0f) == 20.0f && ClampMaxYd(5000.0f) == 1000.0f);

    // Any short route, bot and join point without a path, against the move itself: getNextPoint's start, ClipPath's end (the first
    // step is never too long), and the map is asked for any point but the first. Kept when one of those lies away from the join.
    unsigned seed = 7;
    auto const roll = [&](unsigned n) { seed = seed * 1103515245u + 12345u; return static_cast<float>((seed >> 16) % n); };
    int kept = 0, dropped = 0, keptBlind = 0, droppedGood = 0;
    for (int round = 0; round < 200000; ++round)
    {
        static float const steps[] = { 0.0f, 0.8f, 2.0f, 6.0f, 10.0f, 14.0f, 30.0f };
        way = { { 0, 0 } };
        for (int i = 0; i < 5; ++i)
        {
            float const turn = roll(8) * 0.785398f, len = steps[static_cast<int>(roll(7))];
            way.push_back({ way.back().x + std::cos(turn) * len, way.back().y + std::sin(turn) * len });
        }
        P const by = way[static_cast<std::size_t>(roll(6))];
        bot = { by.x + roll(21) - 10.0f, by.y + roll(21) - 10.0f };
        std::vector<P> const all = way;
        P const join = all[static_cast<std::size_t>(roll(6))];
        if (sq(join) < 25.0f)
            continue; // the bot is at it: no search
        moveStart(); // cuts way, sets up and startAt
        if (!up.beside)
            continue; // needs a path of its own
        std::vector<P> move{ way[startAt] };
        for (std::size_t i = startAt + 1; i < way.size() && (i == startAt + 1 || apart(way[i - 1], way[i]) <= 125.0f); ++i)
            move.push_back(way[i]);
        bool away = move.size() == 1 && apart(move[0], join) > 9.0f; // a move of one point: a search to that
        for (std::size_t i = 1; i < move.size(); ++i)
            away = away || apart(move[i], join) > 9.0f;
        way = all;
        bool const keep = has(up, join);
        ++(keep ? kept : dropped);
        keptBlind += keep && !away;
        droppedGood += !keep && away;
    }
    CHECK(kept > 1000 && dropped > 1000);
    CHECK(keptBlind == 0 && droppedGood == 0);
    if (keptBlind || droppedGood)
        std::cout << keptBlind << " blind of " << kept << " kept, " << droppedGood << " good of " << dropped << " dropped\n";

    Stats s;
    Result r;
    Count(s, r); // a good join is not counted
    CHECK(TakeLine(s, 300, 0) == "routes with a bad join (300 s, RouteKeepOnBadJoin 0): dropped, no path to a far join 0, no path to the nearest point 0, "
        "out of reach 0, kept, far join 0, nearest point 0, with the bot beside its route 0");
    r.bad = kFar;
    r.straightYd = 131.0f;
    r.alongYd = 4232.0f;
    r.nearestYd = 0.6f;
    r.beside = true;
    r.joinX = -8512.7f;
    r.joinY = 959.7f;
    r.joinZ = 96.6f;
    Count(s, r);
    CHECK(Detail(r) == "no path to a far join, join -8513 960 97, straight 131 yd, along the route 4232 yd, the point it is at 0.6 yd, dropped");
    r.kept = true;
    Count(s, r);
    CHECK(Detail(r).find(" at 0.6 yd, on a step, kept") != std::string::npos);
    r.pathYd = 12.4f;
    CHECK(Detail(r).find(" at 0.6 yd, by a path of 12 yd, kept") != std::string::npos);
    r.pathYd = -1.0f;
    r.kept = false;
    r.beside = false; // a far join, but the bot is off its route
    Count(s, r);
    r.bad = kNearest;
    r.beside = true;
    Count(s, r);
    r.kept = true;
    Count(s, r); // the nearest point without a path, and the bot on its route
    r.kept = false;
    r.bad = kOutOfReach;
    r.beside = false;
    Count(s, r);
    Count(s, r);
    CHECK(TakeLine(s, 301, 1) == "routes with a bad join (301 s, RouteKeepOnBadJoin 1): dropped, no path to a far join 2, no path to the nearest point 1, "
        "out of reach 2, kept, far join 1, nearest point 1, with the bot beside its route 4");
    CHECK(TakeLine(s, 300, 1).find("far join 0, no path to the nearest point 0, out of reach 0, kept, far join 0, nearest point 0, with the bot beside its route 0") != std::string::npos);
    for (auto& n : s.dropped)
        n = 4294967295u;
    s.kept = s.keptNearest = s.beside = 4294967295u;
    CHECK(TakeLine(s, 4294967295u, 1).find("beside its route 4294967295") != std::string::npos); // the longest line fits

    // Places: squares of 60 yd, most first, five at most, then forgotten.
    Places p;
    CHECK(p.TakeLine(3600, 0) == "places of routes with a bad join (3600 s, RouteKeepOnBadJoin 0): 0 places, beyond the limit 0, top -");
    Result far1, kept1, other, near1;
    far1.bad = kept1.bad = kFar;
    kept1.kept = true;
    other.bad = kNearest;
    for (int i = 0; i < 7; ++i)
        for (int n = 0; n <= i; ++n)
            p.Add(1, 100.0f * i + 5.0f, -30.0f, 10.0f, n == 0 ? far1 : n < 3 ? kept1 : other);
    near1.bad = kNearest;
    near1.kept = true;
    p.Add(1, 605.0f, -30.0f, 10.0f, near1);
    p.Add(0, 605.0f, -30.0f, 10.0f, other); // the same square on another map is another place
    std::string const line = p.TakeLine(3600, 1);
    CHECK(line == "places of routes with a bad join (3600 s, RouteKeepOnBadJoin 1): 8 places, beyond the limit 0, top map 1 605 -30 10 x8 (dropped far 1, kept far 2, kept nearest 1), "
        "map 1 505 -30 10 x6 (dropped far 1, kept far 2, kept nearest 0), map 1 405 -30 10 x5 (dropped far 1, kept far 2, kept nearest 0), map 1 305 -30 10 x4 (dropped far 1, kept far 2, kept nearest 0), map 1 205 -30 10 x3 (dropped far 1, kept far 2, kept nearest 0)");
    CHECK(p.TakeLine(3600, 1).find("0 places") != std::string::npos);
    for (std::size_t i = 0; i < kMaxPlaces + 3; ++i)
        p.Add(0, 60.0f * i + 1.0f, 0.0f, 0.0f, far1);
    p.Add(0, 1.0f, 0.0f, 0.0f, far1); // a known square still counts at the limit
    CHECK(p.TakeLine(1, 0).find("2000 places, beyond the limit 3, top map 0 1 0 0 x2 (dropped far 2, kept far 0, kept nearest 0)") != std::string::npos);

    // One line per bot and minute, also over the wrap of the clock.
    std::uint32_t last = 0;
    CHECK(LineDue(last, 0) && last == 1);
    CHECK(!LineDue(last, 60000) && LineDue(last, 60001));
    last = 4294967000u;
    CHECK(!LineDue(last, 100) && LineDue(last, 60000));

    std::cout << "test_route_join: " << (s_failed ? "FAILED" : std::to_string(s_checks) + " checks passed") << "\n";
    return s_failed ? 1 : 0;
}
