// AiPlayerbot.PathFloorLookUpYd: the floor of a path point with a lower start of the search, and the five-minute line.
//   cl /EHsc /std:c++17 /I. tools\test_path_floor_look.cpp
#include "../ai/playerbot/policy/travel/LandWalkFloorPolicy.h"
#include "../ai/playerbot/policy/travel/PathFloorLookPolicy.h"

#include <cmath>
#include <cstdio>
#include <limits>
#include <vector>

static int fails = 0, checks = 0;
#define CHECK(c) do { ++checks; if (!(c)) { ++fails; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

using namespace ai::PathFloorLook;
constexpr float kNone = -200000.0f;

// Building surfaces, open ground and a water surface (kNone = dry), looked up as the core does.
struct Place
{
    std::vector<float> surfaces;
    float mapZ = kNone;
    float water = kNone;
    mutable int searches = 0;

    float Below(float start, float dist) const
    {
        float best = kNone;
        for (float s : surfaces)
            if (s <= start && s >= start - dist && s > best)
                best = s;
        return best;
    }
    float CoreGround(float z) const // GetHeightStatic
    {
        float const v = Below(z + 2.0f, 10000.0f);
        if (v <= kNoHeight)
            return mapZ;
        return mapZ <= kNoHeight || z < mapZ || v > mapZ ? v : mapZ;
    }
    float Water(float floorZ) const { return water > floorZ ? water - 2.0f : floorZ; }
    Answer At(float z, float up) const
    {
        searches = 0;
        float const ground = CoreGround(z);
        return Look(z, up, Water(ground), ground, [&] { return mapZ; }, [&](float s, float d) { ++searches; return Below(s, d); },
            [&](float f) { return Water(f); });
    }
};

static bool Near(float a, float b) { return std::fabs(a - b) < 0.005f; }

int main()
{
    CHECK(UpYd().load() == 2.0f); // the core's own until the setting is read
    CHECK(ClampUpYd(1.0f) == 1.0f && ClampUpYd(0.1f) == 0.5f && ClampUpYd(3.0f) == 2.0f);
    CHECK(ClampUpYd(0.0f) == 2.0f && ClampUpYd(-1.0f) == 2.0f && ClampUpYd(std::numeric_limits<float>::quiet_NaN()) == 2.0f);

    // The dock house of Lakeshire: ground 7.06, planks of the upper floor 9.35 to 10.2, path point 7.69.
    Place dock{{7.06f, 9.35f, 10.2f}, 5.0f};
    Answer a = dock.At(7.69f, 2.0f);
    CHECK(Near(a.z, 9.35f) && !a.again && !a.other && dock.searches == 0);
    a = dock.At(7.69f, 1.0f);
    CHECK(Near(a.z, 7.06f) && Near(a.ground, 7.06f) && a.again && a.other && Near(a.byYd, 2.29f) && dock.searches == 1);
    // A beam 1.1 yd over the ground is still in reach of 1.
    CHECK(Near(Place{{7.06f, 8.18f, 9.35f}, 5.0f}.At(7.75f, 1.0f).z, 8.18f));

    // The usual point: same floor, no second search.
    Place room{{10.0f, 14.0f}, 9.5f};
    a = room.At(10.5f, 1.0f);
    CHECK(Near(a.z, 10.0f) && !a.again && room.searches == 0);
    // A step or a walking map under the floor: raised as before.
    CHECK(Near(Place{{10.9f}, 5.0f}.At(10.1f, 1.0f).z, 10.9f));

    // A cave mouth: a hole in the ground, which the core does not know. The ground over the point is not there; the floor
    // under it counts, as in the core, also where a ceiling over the start makes a second search.
    Place hole{{9.0f}, 10.8f};
    CHECK(Near(hole.At(10.5f, 2.0f).z, 9.0f));
    a = hole.At(10.5f, 1.0f);
    CHECK(Near(a.z, 9.0f) && !a.again && hole.searches == 0);
    a = Place{{9.0f, 12.0f}, 10.8f}.At(10.5f, 1.0f);
    CHECK(Near(a.z, 9.0f) && a.again && a.other);
    // No surface under it: the point is a little under the ground and goes up on it, not onto the ceiling.
    CHECK(Near(Place{{12.0f}, 10.8f}.At(10.5f, 1.0f).z, 10.8f));
    // Higher than the start: it does not count, and nothing is searched.
    CHECK(Near(Place{{10.0f}, 11.6f}.At(10.5f, 1.0f).z, 10.0f));

    // Only a floor above the start and none within 4 yd below: the core's stands, the walking map lies under that floor.
    a = Place{{12.0f, 3.0f}, 1.0f}.At(10.5f, 1.0f);
    CHECK(Near(a.z, 12.0f) && Near(a.ground, 12.0f) && a.again && !a.other);
    a = Place{{}, 13.0f}.At(10.5f, 1.0f);
    CHECK(Near(a.z, 13.0f) && !a.other);
    // No height at all.
    a = Place{}.At(10.5f, 1.0f);
    CHECK(a.z == 10.5f && !a.again);

    // Water under a low dock at 12.3, bed at 10: the core puts the point 2 yd under the surface but calls the dock the
    // ground; with the lower start the bed is the ground.
    Place pier{{12.3f}, 10.0f, 12.35f};
    Answer const wetCore = pier.At(10.5f, 2.0f), wet = pier.At(10.5f, 1.0f);
    CHECK(Near(wetCore.z, 10.35f) && Near(wetCore.ground, 12.3f));
    CHECK(Near(wet.z, 10.35f) && Near(wet.ground, 10.0f) && Near(wet.maxZ, 10.35f) && wet.again && !wet.other);

    // A low dock at 11.7 over deep water: the core goes on the dock; under it the point is 2 yd under the surface, as in
    // open water. With the bed as deep and no water over it the dock is the only floor.
    Place deep{{11.7f}, 0.0f, 10.0f};
    CHECK(Near(deep.At(10.5f, 2.0f).z, 11.7f));
    a = deep.At(10.5f, 1.0f);
    CHECK(Near(a.z, 8.0f) && Near(a.ground, 0.0f) && Near(a.maxZ, 8.0f) && a.again && a.other);
    CHECK(Near(Place{{11.7f}, 0.0f}.At(10.5f, 1.0f).z, 11.7f));
    // A path on that dock stays on it at both: the walking map on the planks, .5 over them, .5 and 1.3 under them.
    for (float mapUnder : {0.0f, -0.5f, 0.5f, 1.3f})
        for (float up : {1.0f, 2.0f})
        {
            a = deep.At(11.7f - mapUnder + 0.5f, up);
            CHECK(Near(a.z, 11.7f) && Near(a.ground, 11.7f) && !a.again);
        }

    // The short walk's shallow-water step comes after the search (PutPathOnFloor): it lifts a point under its ground.
    auto const step = [](Answer const& found, float z, float ground)
    {
        return found.z < z ? ai::LandWalkFloor::OutOfTheGround(found.z, z, ground) : found.z;
    };
    // The dock house: with the floor of the search the point stays down; the core's ground, asked again, is the planks.
    a = dock.At(7.69f, 1.0f);
    CHECK(Near(step(a, 7.69f, a.ground), 7.06f));
    CHECK(Near(step(a, 7.69f, dock.CoreGround(7.69f)), 9.35f)); // what the step did with a second call
    a = dock.At(7.69f, 2.0f);
    CHECK(Near(step(a, 7.69f, a.ground), 9.35f)); // as today
    // Under the dock in water: today the step lifts the point onto the dock, with 1 it stays under it.
    CHECK(Near(step(wetCore, 10.5f, wetCore.ground), 12.3f));
    CHECK(Near(step(wet, 10.5f, wet.ground), 10.35f));
    // Shallow water on open ground: up on the bed at both.
    Place const ford{{}, 10.0f, 11.0f};
    for (float up : {1.0f, 2.0f})
    {
        a = ford.At(10.5f, up);
        CHECK(Near(a.z, 9.0f));
        CHECK(Near(step(a, 10.5f, a.ground), 10.0f));
    }

    // Every place with two surfaces and ground on a grid: 2 is the core, 1 is the core on a place
    // without the surfaces more than 1 yd over the point, if that leaves a floor in reach.
    int wrong = 0, places = 0;
    for (int i = -60; i <= 30; ++i)
        for (int j = i; j <= 30; ++j)
            for (int k = -60; k <= 30; k += 3)
            {
                float const z = 100.0f, s = z + i * 0.1f + 0.05f, t = z + j * 0.1f + 0.05f, m = z + k * 0.1f + 0.02f;
                Place const p{{s, t}, m};
                Place low{{}, m};
                for (float h : {s, t})
                    if (h <= z + 1.0f)
                        low.surfaces.push_back(h);
                float want = low.CoreGround(z);
                if (want < z - kDownYd || want > z + 1.0f)
                    want = p.CoreGround(z); // none in reach: the core's
                if (want < z - kDownYd)
                    want = z;
                Answer const one = p.At(z, 1.0f), two = p.At(z, 2.0f);
                float const got = z - one.z > kDownYd ? z : one.z; // the stairs rule follows in PutPathOnFloor
                ++places;
                wrong += std::fabs(got - want) > 0.001f || p.searches > 1 || two.again || two.z != p.CoreGround(z);
            }
    CHECK(places > 100000 && wrong == 0);

    // PathFloorMaxUpYd. The wall of the dwarf barracks (map 0, 393.2 -2091.8): no building floor, the hill at 224.
    // mapZ: the walking map's floor there, kNone for none.
    auto const last = [](Place const& p, float z, float up, float maxUp, float mapZ, bool dungeon = false)
    {
        float const got = p.At(z, up).z;
        return FarUp(z, got, maxUp) && KeepDown(mapZ != kNone && OnMap(0.0f, 0.0f, mapZ - z), maxUp, dungeon) ? z : got;
    };
    Place const wall{{}, 224.0f};
    for (float up : {1.0f, 2.0f})
    {
        CHECK(Near(last(wall, 122.5f, up, 0.0f, 122.0f), 224.0f)); // as before
        CHECK(Near(last(wall, 122.5f, up, 4.0f, 122.0f), 122.5f));
        CHECK(FarUp(122.5f, wall.At(122.5f, up).z, 0.0f)); // counted at 0
        // The same hill with the building's floor under it: a cellar, a cave of building parts.
        CHECK(Near(last(Place{{122.0f}, 224.0f}, 122.5f, up, 4.0f, 122.0f), 122.0f));
        // Three places read from the live map files (2026-12-30): the point, the open ground, the walking map's floor nearest
        // in height within 2 yd sideways. A wall in a hill keeps its point down; a straight line through an open hill doesn't.
        CHECK(Near(last(Place{{}, 223.9f}, 122.0f, up, 4.0f, 121.9f), 122.0f)); // dwarf barracks, map 0, 393.2 -2091.8
        CHECK(Near(last(Place{{}, 437.2f}, 209.0f, up, 4.0f, 208.6f), 209.0f)); // Uldaman, map 0, -6073 -2956
        CHECK(Near(last(Place{{}, 37.2f}, 31.7f, up, 4.0f, 35.0f), 37.2f));     // graveyard, map 0, -14295.6 293.0
        CHECK(Near(last(Place{{}, 37.2f}, 31.7f, up, 4.0f, kNone), 37.2f));     // no walking map loaded
        CHECK(Near(last(Place{{}, 437.2f}, 209.0f, up, 4.0f, 208.6f, true), 437.2f)); // in a dungeon as before
    }
    CHECK(OnMap(0.0f, 0.0f, -0.5f) && OnMap(2.0f, 0.0f, 2.0f) && OnMap(0.0f, -2.0f, -2.0f) && OnMap(1.4f, 1.4f, 0.0f));
    CHECK(!OnMap(2.1f, 0.0f, 0.0f) && !OnMap(1.5f, 1.5f, 0.0f) && !OnMap(0.0f, 0.0f, 2.1f) && !OnMap(0.0f, 0.0f, -2.1f));
    CHECK(KeepDown(true, 4.0f, false) && !KeepDown(false, 4.0f, false) && !KeepDown(true, 0.0f, false) && !KeepDown(true, 4.0f, true));
    // Stairs, bridges and ramps: a floor up to 4 yd above the point is taken as before (one floor and the open ground).
    int moved = 0, bridges = 0;
    for (int i = -60; i <= 60; ++i)
        for (int k = -60; k <= 40; ++k)
            for (float up : {1.0f, 2.0f})
            {
                Place const p{{100.0f + i * 0.1f}, 100.0f + k * 0.1f - 0.01f};
                ++bridges;
                moved += last(p, 100.0f, up, 4.0f, 99.5f) != p.At(100.0f, up).z;
            }
    CHECK(bridges > 20000 && moved == 0);
    CHECK(!FarUp(100.0f, 104.0f, 4.0f) && FarUp(100.0f, 104.1f, 4.0f) && !FarUp(100.0f, 104.1f, 8.0f));
    CHECK(!FarUp(100.0f, kNone, 4.0f) && !FarUp(100.0f, 20.0f, 0.0f));
    CHECK(ClampMaxUpYd(0.0f) == 0.0f && ClampMaxUpYd(-3.0f) == 0.0f && ClampMaxUpYd(std::numeric_limits<float>::quiet_NaN()) == 0.0f);
    CHECK(ClampMaxUpYd(0.1f) == 2.5f && ClampMaxUpYd(2.4f) == 2.5f && ClampMaxUpYd(4.0f) == 4.0f && MaxUpYd().load() == 0.0f);
    std::atomic<std::uint64_t> next{0};
    CHECK(TakeFarUpLine(next, 5000) && !TakeFarUpLine(next, 5001) && !TakeFarUpLine(next, 64999) && TakeFarUpLine(next, 65000));

    Stats s;
    {
        PathCount c(s);
        c.points = 3;
        c.Note(dock.At(7.69f, 1.0f));
        c.Note(room.At(10.5f, 1.0f));
        c.Note(wet);
        c.NoteFarUp(101.5f, true, true);
        c.NoteFarUp(5.0f, false, false);
    }
    { PathCount c(s); c.points = 1; c.Note(deep.At(10.5f, 1.0f)); c.NoteFarUp(60.0f, true, false); }
    CHECK(s.ns.load() > 0);
    s.ns = 6000;
    CHECK(TakeLine(s, 300, 1.0f, 4.0f) == "path floor lookups (300 s, PathFloorLookUpYd 1.00): points 4, searched again 3, other floor 2, "
        "at most 3.70 yd; 1500 us per 1000 points; far up (PathFloorMaxUpYd 4.00) 3, at most 101.50 yd, kept down 1, on the walking map 2, off it 1");
    CHECK(TakeLine(s, 301, 2.0f, 0.0f) == "path floor lookups (301 s, PathFloorLookUpYd 2.00): points 0, searched again 0, other floor 0, "
        "at most 0.00 yd; 0 us per 1000 points; far up (PathFloorMaxUpYd 0.00) 0, at most 0.00 yd, kept down 0, on the walking map 0, off it 0");

    std::printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
