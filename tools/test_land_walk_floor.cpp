// AiPlayerbot.LandWalkFloor: which walk a stop came from, the counts and the five-minute line.
//   cl /EHsc /std:c++17 /I. tools\test_land_walk_floor.cpp
#include "../ai/playerbot/policy/travel/LandWalkFloorPolicy.h"

#include <cstdio>

static int fails = 0, checks = 0;
#define CHECK(c) do { ++checks; if (!(c)) { ++fails; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

using namespace ai::LandWalkFloor;

int main()
{
    CHECK(On().load() == 0); // off until the setting is read

    // One look per path, and only once it has ended.
    Mark m;
    CHECK(!m.NewStop(0, true)); // never moved
    CHECK(!m.NewStop(7, false));
    CHECK(m.NewStop(7, true));
    CHECK(!m.NewStop(7, true));
    CHECK(m.NewStop(8, true));

    // Which walk it came from.
    CHECK(m.From(8, 0.0f, 0.0f) == kStopOther); // no walk of the module yet
    m.Walk(kLand, 10, 11, 100.0f, 50.0f);
    CHECK(m.From(11, 100.0f, 50.0f) == kStopLand);
    CHECK(m.From(12, 100.5f, 50.5f) == kStopLandAgain);
    CHECK(m.From(12, 101.1f, 50.0f) == kStopOther);
    m.Walk(kMain, 12, 13, -20.0f, 5.0f);
    CHECK(m.From(13, 0.0f, 0.0f) == kStopMain); // its own path, wherever it ends
    CHECK(m.From(14, -20.0f, 5.9f) == kStopMainAgain);
    // The core refused the walk's own path: the bot is on the point movement's path.
    m.Walk(kLand, 20, 20, 1.0f, 1.0f);
    CHECK(m.From(20, 1.0f, 1.0f) == kStopLandAgain);

    // One line a minute per bot, also when the clock is at 0 or goes round.
    Mark l;
    CHECK(l.LineDue(0));
    CHECK(!l.LineDue(59999));
    CHECK(l.LineDue(60001));
    l.lineMs = 0xFFFFFF00u;
    CHECK(!l.LineDue(100));
    CHECK(l.LineDue(60000));

    // Heights: the core's half yard is high, a floor over 4 yd down is no floor.
    Stats s;
    CHECK(!CountStop(s, kStopMain, 0.0f));
    CHECK(!CountStop(s, kStopMain, -0.5f)); // below the floor is not high
    CHECK(!CountStop(s, kStopMain, 0.39f));
    CHECK(CountStop(s, kStopLand, 0.5f));
    CHECK(CountStop(s, kStopLandAgain, 0.41f));
    CHECK(CountStop(s, kStopOther, 4.0f));
    CHECK(!CountStop(s, kStopOther, 4.1f));
    CHECK(!CountStop(s, kStops, 1.0f));

    // Shallow water: ground at 10, map point half a yard up, the core answers 2 yd under the surface.
    CHECK(OutOfTheGround(8.3f, 10.5f, 10.0f) == 10.0f);  // .3 yd of water
    CHECK(OutOfTheGround(9.9f, 10.5f, 10.0f) == 10.0f);  // 1.9 yd
    CHECK(OutOfTheGround(10.2f, 10.5f, 10.0f) == 10.2f); // 2.2 yd: swims, as the core says
    CHECK(OutOfTheGround(10.0f, 10.5f, 10.0f) == 10.0f); // dry
    CHECK(OutOfTheGround(9.0f, 10.0f, 10.4f) == 10.4f);  // the map a little under the ground
    CHECK(OutOfTheGround(3.0f, 10.0f, 5.0f) == 3.0f);    // ground 5 yd down: a missed lookup
    CHECK(OutOfTheGround(8.3f, 10.5f, -200000.0f) == 8.3f);

    // Under the ground: ground at 10, the core's answer is the surface less 2 yd.
    CHECK(UnderTheGround(8.3f, 8.3f, 10.5f, 10.0f) == kUnderShallow);  // .3 yd of water
    CHECK(UnderTheGround(9.6f, 9.6f, 10.5f, 10.0f) == kUnderShallow);  // 1.6 yd
    CHECK(UnderTheGround(9.8f, 9.8f, 10.5f, 10.0f) == kNotUnder);      // 1.8 yd: .2 under, too little to count
    CHECK(UnderTheGround(10.2f, 10.2f, 10.5f, 10.0f) == kNotUnder);    // 2.2 yd
    CHECK(UnderTheGround(7.0f, 7.0f, 10.5f, 10.0f) == kUnderFloor);    // a floor 1 yd over the surface
    CHECK(UnderTheGround(10.0f, 8.3f, 10.5f, 10.0f) == kNotUnder);     // stays on the ground there
    CHECK(UnderTheGround(9.0f, 10.0f, 10.5f, 10.0f) == kNotUnder);     // dry: another fault, not this one
    CHECK(UnderTheGround(3.0f, 3.0f, 10.0f, 5.0f) == kNotUnder);       // ground 5 yd down: a missed lookup
    Stats w;
    CHECK(CountWaterStop(w, 8.3f, 8.3f, 10.0f));
    CHECK(CountWaterStop(w, 7.0f, 7.0f, 10.0f));
    CHECK(!CountWaterStop(w, 10.0f, 8.3f, 10.0f));  // feet on the bottom: counted, not under
    CHECK(!CountWaterStop(w, 12.0f, 12.0f, 10.0f)); // swims in deep water: not counted
    CHECK(!CountWaterStop(w, 10.0f, 10.0f, 10.0f)); // dry
    // A dock at 10, 1 yd over the surface, sea bed at 0: the first look from 7 finds the bed, the second the dock.
    CHECK(!CountWaterStop(w, 7.0f, 7.0f, 0.0f));
    CHECK(LookAgain(7.0f, 7.0f, 0.0f));
    CHECK(7.0f + kLookAgainYd + 2.0f > 10.5f);     // the second look starts over it
    CHECK(LookAgain(8.3f, 8.3f, 10.0f));            // under the bottom: a dock may be over it too
    CHECK(!LookAgain(10.0f, 8.3f, 10.0f));          // wades on the bottom
    // On that dock, dry: the core's answer is 7, the floor is the dock.
    CHECK(OutOfTheGround(7.0f, 10.0f, 10.0f) == 10.0f);
    CHECK(OutOfTheGround(5.5f, 10.5f, 10.0f) == 10.0f);
    Points u;
    u.underShallow = 5; u.underFloor = 2;
    CountUnder(w, u);
    std::string const under = TakeLine(w, 300, 0);
    CHECK(under.find("no floor 0; under the ground: main points 5 in shallow water, 2 under a floor over water, stops 1 and 1 of 3") != std::string::npos);

    Points p;
    p.all = 9; p.lowered = 7; p.tooBig = 1; p.overMagma = 1; p.shallow = 2;
    CountPath(s, p);
    CountPath(s, p);
    Add(s.walks, 3);
    Add(s.asBefore);
    CHECK(TakeLine(s, 300, 1) == "walks on the floor (300 s, LandWalkFloor 1): short walks 3, points 18, lowered 14, too far down 2, "
        "over magma 2, in shallow water 4, as before 1; high of stops: main 0 of 3, main again 0 of 0, short 1 of 1, short again 1 of 1, other 1 of 1, no floor 1; under the ground: main points 0 in shallow water, 0 under a floor over water, stops 0 and 0 of 0");
    CHECK(TakeLine(s, 301, 0) == "walks on the floor (301 s, LandWalkFloor 0): short walks 0, points 0, lowered 0, too far down 0, "
        "over magma 0, in shallow water 0, as before 0; high of stops: main 0 of 0, main again 0 of 0, short 0 of 0, short again 0 of 0, other 0 of 0, no floor 0; under the ground: main points 0 in shallow water, 0 under a floor over water, stops 0 and 0 of 0");

    std::printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
