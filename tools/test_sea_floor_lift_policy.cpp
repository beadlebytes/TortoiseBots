// Ways lifted off the sea floor: which points move, and that a way without deep water stays as it is.
//   cl /EHsc /std:c++17 /I. tools\test_sea_floor_lift_policy.cpp
#include "../ai/playerbot/policy/travel/SeaFloorLiftPolicy.h"

#include <cstdlib>
#include <iostream>

using namespace ai::SeaFloorLift;

namespace
{
    void Check(bool ok, const char* what)
    {
        if (ok)
            return;
        std::cerr << "FAIL: " << what << "\n";
        std::exit(1);
    }

    struct P
    {
        float x, y, z;
        float getX() const { return x; }
        float getZ() const { return z; }
        void setZ(float v) { z = v; }
        float sqDistance2d(P const& o) const { return (x - o.x) * (x - o.x) + (y - o.y) * (y - o.y); }
        float distance(P const& o) const { return std::sqrt(sqDistance2d(o) + (z - o.z) * (z - o.z)); }
        bool operator==(P const& o) const { return x == o.x && y == o.y && z == o.z; }
    };

    // Points every 4 yd along x; the floor is given, the surface is at 0.
    template <class Floor>
    std::vector<P> Way(std::size_t points, Floor&& floor)
    {
        std::vector<P> way;
        for (std::size_t i = 0; i < points; ++i)
            way.push_back({ 4.0f * i, 0.0f, floor(4.0f * i) });
        return way;
    }
    auto const sea = [](P const& p) { Water w; w.any = p.z < 0.0f; w.ground = true; w.level = 0.0f; w.floor = p.z; return w; };
    auto const yes = [](P const&, P const&) { return true; };
    auto const no = [](P const&, P const&) { return false; };
    auto const between = [](P const& a, P const& b, float t) { return P{ a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t }; };
    P const kFar{ 1000.0f, 0.0f, 0.0f };
    float Beach(float x) { return x < 12.0f ? 2.0f : x < 20.0f ? -2.0f : -10.0f; }

    void TestWithoutDeepWaterNothingMoves()
    {
        for (auto floor : { +[](float) { return 5.0f; }, +[](float x) { return x < 20.0f ? 1.0f : -2.9f; } })
        {
            std::vector<P> const before = Way(40, floor);
            std::vector<P> way = before;
            Result const r = Lift(way, kFar, true, sea, yes, yes, between);
            Check(way == before && !r.deep && !r.lifted, "a way on land or through shallows stays as it is");
            Check(!MeetsDeepWater(before, [](P const& p) { return p.z <= -2.5f - 0.5f; }), "and is not asked further");
        }
        // Water high above the floor in name only: none there.
        std::vector<P> way = Way(40, [](float) { return -50.0f; }), before = way;
        Check(!Lift(way, kFar, true, [](P const&) { return Water{}; }, yes, yes, between).deep && way == before, "a deep valley without water");
    }

    void TestABeachIsLifted()
    {
        std::vector<P> const before = Way(20, Beach);
        std::vector<P> way = before;
        Result const r = Lift(way, kFar, true, sea, yes, yes, between);
        Check(r.deep == 15 && r.lifted == 15 && r.deepestYd == 10.0f, "all 15 deep points, 10 yd deep");
        for (std::size_t i = 0; i < way.size(); ++i)
        {
            Check(way[i].x == before[i].x && way[i].y == before[i].y, "only the height changes");
            Check(way[i].z == (i < 5 ? before[i].z : -1.0f), "the beach and the shallows stay, the rest is 1 yd under the surface");
        }
        Check(MeetsDeepWater(before, [](P const& p) { return p.z <= -3.0f; }), "the first look finds it");
    }

    void TestWhatEndsTheLift()
    {
        std::vector<P> way = Way(60, Beach);
        Lift(way, kFar, true, sea, yes, yes, between);
        Check(way[28].z == -1.0f && way[29].z == -10.0f, "nothing past 120 yd along the way, the slope counted");

        way = Way(40, Beach);
        Lift(way, P{ 100.0f, 0.0f, -10.0f }, true, sea, yes, yes, between);
        Check(way[12].z == -1.0f && way[13].z == -10.0f, "the last 50 yd before the end stay: the bot may have to dive to it");

        way = Way(25, [](float x) { return x < 12.0f ? 2.0f : x > 39.0f && x < 45.0f ? -1.0f : -10.0f; });
        Result const r = Lift(way, kFar, true, sea, yes, yes, between);
        Check(r.deep == 7 && way[9].z == -1.0f && way[12].z == -10.0f, "only the first stretch");
    }

    // Sea from 20 to 76 yd, then a beach up to the goal at 100.
    void TestTheLastYardsBeforeTheGoal()
    {
        std::vector<P> const before = Way(26, [](float x) { return x < 20.0f ? 1.0f : x < 78.0f ? -10.0f : x < 90.0f ? -2.0f : 2.0f; });
        auto const lifted = [&](P goal, bool toDryGoal) { std::vector<P> way = before; return Lift(way, goal, toDryGoal, sea, yes, yes, between).lifted; };
        Check(lifted({ 100.0f, 0.0f, 2.0f }, true) == 15, "a goal on dry ground: lifted up to the beach");
        Check(lifted({ 100.0f, 0.0f, 2.0f }, false) == 8, "off: the last 50 yd stay, as swimmers had it before");
        std::vector<P> way = before;
        Lift(way, P{ 100.0f, 0.0f, 2.0f }, true, sea, yes, yes, between);
        Check(way[19].z == -1.0f && way[20].z == -2.0f && way[25].z == 2.0f, "the shallows and the beach stay");
        auto const deepSea = [](P const&) { Water w; w.any = w.ground = true; w.level = 0.0f; w.floor = -10.0f; return w; };
        auto const over = [&](float goalZ) { std::vector<P> r = Way(26, [](float) { return -10.0f; }); return Lift(r, P{ 100.0f, 0.0f, goalZ }, true, deepSea, yes, yes, between).lifted; };
        Check(over(0.0f) == 25 && over(-2.9f) == 25, "a goal at the surface over deep water: lifted all the way");
        Check(over(5.0f) == 25, "a goal on a pier too");
        Check(over(-3.0f) == 12 && over(-10.0f) == 12, "3 yd under the surface or on the sea floor: the bot still dives");
    }

    void TestALegThatIsNoSwim()
    {
        std::vector<P> const before = Way(20, Beach);
        std::vector<P> way = before;
        Result r = Lift(way, kFar, true, sea, no, yes, between);
        Check(r.deep == 15 && !r.lifted && way == before, "the first leg is blocked: nothing moves");
        way = before;
        r = Lift(way, kFar, true, sea, [](P const& a, P const&) { return a.x < 40.0f; }, yes, between);
        Check(r.lifted == 6 && way[10].z == -1.0f && way[11].z == -10.0f, "the part before the blocked leg");
        way = before;
        r = Lift(way, kFar, true, sea, [](P const& a, P const&) { return a.x < 40.0f; }, [](P const& a, P const&) { return a.x < 33.0f; }, between);
        Check(r.lifted == 4 && way[8].z == -1.0f && way[9].z == -10.0f, "shorter until the next point on the floor is in sight");
        way = before;
        Check(!Lift(way, kFar, true, sea, [](P const& a, P const&) { return a.x < 40.0f; }, no, between).lifted && way == before, "never in sight: nothing moves");
    }

    // Points 8 yd apart on a shore of 45 degrees: 4 yd above the surface, then 4 yd under it.
    void TestASteepShore()
    {
        std::vector<P> before;
        for (int i = 0; i < 10; ++i)
            before.push_back({ 8.0f * i, 0.0f, i < 2 ? 12.0f - 8.0f * i : i == 2 ? -4.0f : -12.0f });
        std::vector<P> way = before;
        P in{ 0.0f, 0.0f, 0.0f };
        auto const wet = [&](P const& a, P const& b) { if (b.x == 16.0f) in = a; return a.z <= 0.0f && b.z <= 0.0f; };
        Result r = Lift(way, kFar, true, sea, wet, yes, between);
        Check(r.deep == 8 && r.lifted == 8 && way[1].z == 4.0f && way[2].z == -1.0f, "the bot goes in from the dry point");
        Check(std::fabs(in.z + 0.05f) < 0.001f && std::fabs(in.x - (8.0f + 8.0f * 4.05f / 5.0f)) < 0.001f, "and swims from where the leg meets the water");
        way = before;
        Check(!Lift(way, kFar, false, sea, wet, yes, between).lifted && way == before, "off: no swim line from dry ground, as swimmers had it before");
        way = before;
        Check(!Lift(way, kFar, true, sea, wet, no, between).lifted && way == before, "something solid before the water: nothing moves");
        way = before;
        Check(!Lift(way, kFar, true, sea, no, yes, between).lifted && way == before, "the rest of the leg is no swim line: nothing moves");
    }

    void TestTheFirstLookMissesNoLongStretch()
    {
        for (float const step : { 2.0f, 4.0f, 5.0f, 6.5f, 8.0f, 20.0f })
            for (float from = 1.0f; from < 90.0f; from += 0.5f)
            {
                std::vector<P> way;
                for (float x = 0.0f; x <= 110.0f; x += step)
                    way.push_back({ x, 0.0f, 0.0f });
                // All the points of a stretch of 12 yd and over are deep: at least one of them is asked.
                bool any = false;
                auto const deep = [&](P const& p) { return p.x >= from && p.x <= from + 12.0f; };
                for (std::size_t i = 1; i < way.size(); ++i)
                    any = any || deep(way[i]);
                Check(MeetsDeepWater(way, deep) == any, "12 yd of deep water are found at every spacing");
            }
    }

    void TestUnknownFloorIsDeep()
    {
        std::vector<P> way = Way(20, Beach);
        auto const bottomless = [](P const& p) { Water w = sea(p); w.ground = false; return w; };
        Check(Lift(way, kFar, true, bottomless, yes, yes, between).deep == 17, "no floor found under the water counts as deep");
        std::vector<P> one{ P{ 0, 0, 0 } };
        Check(!Lift(one, kFar, true, sea, yes, yes, between).deep && one.size() == 1, "one point");
        std::vector<P> none;
        Check(!Lift(none, kFar, true, sea, yes, yes, between).deep && !MeetsDeepWater(none, [](P const&) { return true; }), "no point");
    }

    void TestTheFirstLookStopsInTime()
    {
        std::vector<P> const way = Way(100, [](float x) { return x < 130.0f ? 5.0f : -10.0f; });
        std::size_t asked = 0;
        Check(!MeetsDeepWater(way, [&](P const& p) { ++asked; return p.z < -3.0f; }), "deep water past 120 yd is another walk's");
        Check(asked == 10, "one point every 12 yd, as far as the lift looks");
    }

    void TestTheLine()
    {
        Stats s;
        Count(s, Result{}, 4000);
        Count(s, Result{ 10, 10, 11.64f }, 30000);
        Count(s, Result{ 10, 4, 3.0f }, 26000);
        Count(s, Result{ 10, 0, 5.0f }, 20000);
        Check(TakeLine(s, 300, 1) == "ways into deep water (300 s, LiftWalkIntoWater 1): ways from dry ground 4, over deep water 3, lifted whole 1, "
            "in part 1, not 1; deepest 11.6 yd; 20.0 us a way, longest 30 us", "the line at 1");
        Check(TakeLine(s, 301, 0) == "ways into deep water (301 s, LiftWalkIntoWater 0): ways from dry ground 0, over deep water 0, would be lifted whole 0, "
            "in part 0, not 0; deepest 0.0 yd; 0.0 us a way, longest 0 us", "the line at 0, and every count is back to 0");
    }
}

int main()
{
    TestWithoutDeepWaterNothingMoves();
    TestABeachIsLifted();
    TestWhatEndsTheLift();
    TestTheLastYardsBeforeTheGoal();
    TestALegThatIsNoSwim();
    TestASteepShore();
    TestTheFirstLookMissesNoLongStretch();
    TestUnknownFloorIsDeep();
    TestTheFirstLookStopsInTime();
    TestTheLine();
    std::cout << "ok\n";
    return 0;
}
