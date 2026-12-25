// Town visits (runtime/TownVisitPolicy.h): off = as today, who gets a longer pause, what ends it, the hold on a city spot and
// the distance from an object's middle. Standalone:
// cl /std:c++17 /EHsc /I. tools\test_town_visit_policy.cpp
#include "runtime/TownVisitPolicy.h"

#include <cstdio>

static int g_fail = 0;
#define CHECKR(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

namespace V = TortoiseBots::TownVisit;

int main()
{
    // Defaults change nothing: any place, any bot, first pause or not.
    V::Rules const off;
    V::Who const who{true, true, true, true};
    for (size_t i = 0; i < V::kPlaces; ++i)
        for (uint32_t today : {2000u, 10000u})
            CHECKR(V::PauseMs(off, who, static_cast<V::Place>(i), true, today, 0.7f) == today);
    CHECKR(!V::Holds(off, true, {1, 0, 0, 60000}, 10));
    float dx = 0.3f, dy = 0.4f;
    CHECKR(!V::StandOff(0.0f, 1.0f, dx, dy) && dx == 0.3f && dy == 0.4f);

    // Ranges: the ends, a maximum below the minimum.
    V::Rules on;
    on.stay[static_cast<size_t>(V::Place::Bank)] = V::ReadRange(6, 60);
    V::Range const bank = on.Of(V::Place::Bank);
    CHECKR(V::Draw(bank, 0.0f) == 6000 && V::Draw(bank, 1.0f) == 60000 && V::Draw(bank, 9.0f) == 60000);
    CHECKR(V::ReadRange(30, 5).maxMs == 30000 && !V::ReadRange(0, 0).On() && V::ReadRange(0, 5).On());

    // First pause only, never below today's, the other places untouched.
    CHECKR(V::PauseMs(on, who, V::Place::Bank, true, 2000, 0.5f) == 33000);
    CHECKR(V::PauseMs(on, who, V::Place::Bank, false, 2000, 0.5f) == 2000);
    CHECKR(V::PauseMs(on, who, V::Place::Bank, true, 10000, 0.0f) == 10000);
    CHECKR(V::PauseMs(on, who, V::Place::Mail, true, 2000, 0.5f) == 2000);

    // Who: the test half, alone, and near a player one way or the other.
    CHECKR(V::Applies({true, true, true, false}) && V::Applies({true, true, false, true}));
    CHECKR(!V::Applies({false, true, true, true}) && !V::Applies({true, false, true, true}) && !V::Applies({true, true, false, false}));
    CHECKR(V::TestHalf(4) && !V::TestHalf(5));
    // Every bot gets the settings, unless only the test half is asked for.
    V::Rules halves;
    CHECKR(V::Uses(halves, 4) && V::Uses(halves, 5));
    halves.halfOnly = true;
    CHECKR(V::Uses(halves, 4) && !V::Uses(halves, 5));

    // Places: one that offers several, and the city spots' own names.
    V::Offers inn;
    inn.innkeeper = inn.vendor = true;
    CHECKR(V::PlaceOf(inn) == V::Place::Inn && V::PlaceOf({}) == V::Place::Other);
    V::Offers smith;
    smith.repair = true;
    CHECKR(V::PlaceOf(smith) == V::Place::Vendor);
    CHECKR(V::PlaceOfSpot("auctioneer") == V::Place::Auction && V::PlaceOfSpot("banker") == V::Place::Bank &&
        V::PlaceOfSpot("mailbox") == V::Place::Mail && V::PlaceOfSpot("quest") == V::Place::Other &&
        V::PlaceOfSpot(nullptr) == V::Place::Other);

    // What ends a pause at once, and in which order.
    CHECKR(V::Interrupt({}) == V::End::None);
    CHECKR(V::Interrupt({true, true, true, true, true}) == V::End::Dead);
    CHECKR(V::Interrupt({false, true, false, true, true}) == V::End::Fight && V::Interrupt({false, false, true}) == V::End::Fight);
    CHECKR(V::Interrupt({false, false, false, true, true}) == V::End::Group);
    CHECKR(V::Interrupt({false, false, false, false, true}) == V::End::Order);

    // The hold: the walk, the stand, the longest hold, over the clock's wrap too.
    on.hold = true;
    on.holdMaxMs = 180000;
    for (uint32_t start : {1000u, 0xffffff00u})
    {
        V::Held held{7, start, 0, 30000};
        CHECKR(V::Holds(on, true, held, start) && V::Holds(on, true, held, start + 179999) && !V::Holds(on, true, held, start + 180000));
        held.arrivedMs = start + 60000;
        CHECKR(V::Holds(on, true, held, start + 89999) && !V::Holds(on, true, held, start + 90000));
        held.standMs = 170000; // the longest hold counts the walk
        CHECKR(V::Holds(on, true, held, start + 179999) && !V::Holds(on, true, held, start + 180000));
        CHECKR(!V::Holds(on, false, held, start + 1));
        held.spotId = 0;
        CHECKR(!V::Holds(on, true, held, start + 1));
    }

    // Out of the mailbox: the same line, never beyond the reach, no move when far enough.
    dx = 0.3f; dy = 0.4f;
    CHECKR(V::StandOff(2.0f, 1.0f, dx, dy) && std::fabs(dx - 1.2f) < 0.001f && std::fabs(dy - 1.6f) < 0.001f);
    CHECKR(!V::StandOff(1.9f, 1.0f, dx, dy));
    dx = dy = 0.0f;
    CHECKR(V::StandOff(9.0f, 1.0f, dx, dy) && std::fabs(std::sqrt(dx * dx + dy * dy) - V::kMaxStandYd) < 0.001f);

    // The step at the start of a visit: only from too near, only at objects, only for a bot that gets the settings, never at 0.
    CHECKR(V::StepsOut(2.0f, true, true, 0.0f) && V::StepsOut(2.0f, true, true, 1.7f) && !V::StepsOut(2.0f, true, true, 1.8f));
    CHECKR(!V::StepsOut(0.0f, true, true, 0.0f) && !V::StepsOut(2.0f, false, true, 0.0f) && !V::StepsOut(2.0f, true, false, 0.0f));
    CHECKR(V::StepsOut(9.0f, true, true, 3.7f) && !V::StepsOut(9.0f, true, true, 3.8f));
    CHECKR(V::StepFits(2.0f, 1.8f) && !V::StepFits(2.0f, 1.7f) && V::StepFits(2.0f, 4.5f) && !V::StepFits(2.0f, 4.6f));
    // It looks at a point 1.5 yards out on its own side, never at the middle, wherever a step may end.
    for (float yd : {1.75f, 2.0f, 4.5f})
        for (int i = 0; i < 16; ++i)
        {
            float const angle = float(i) * 0.392699f, cx = std::cos(angle), cy = std::sin(angle);
            float lx = cx * yd, ly = cy * yd;
            CHECKR(V::StepFits(2.0f, yd));
            V::StepLook(lx, ly);
            CHECKR(std::fabs(lx - cx * 1.5f) < 0.001f && std::fabs(ly - cy * 1.5f) < 0.001f);
        }
    float mx = 0.0f, my = 0.0f, nx = 1.5f, ny = 0.0f;
    V::StepLook(mx, my);
    V::StepLook(nx, ny);
    CHECKR(mx == 0.0f && my == 0.0f && nx == 0.0f && ny == 0.0f);
    for (int i = 0; i < V::kStepTries; ++i)
    {
        float px = 0.3f, py = 0.4f, qx = 0.0f, qy = 0.0f;
        V::StepPoint(2.0f, 9.0f, i, px, py);
        V::StepPoint(2.0f, 0.0f, i, qx, qy);
        CHECKR(std::fabs(std::sqrt(px * px + py * py) - 2.0f) < 0.001f && std::fabs(std::sqrt(qx * qx + qy * qy) - 2.0f) < 0.001f);
        if (!i)
            CHECKR(std::fabs(px - 1.2f) < 0.001f && std::fabs(py - 1.6f) < 0.001f && std::fabs(qx - 2.0f) < 0.001f);
        for (int j = 0; j < i; ++j) // eight different points
        {
            float ox = 0.0f, oy = 0.0f;
            V::StepPoint(2.0f, 0.0f, j, ox, oy);
            CHECKR(std::fabs(ox - qx) + std::fabs(oy - qy) > 0.5f);
        }
    }
    CHECKR(!std::strcmp(V::StepName(V::Step::None), "-") && !std::strcmp(V::StepName(V::Step::Walk), "walk") &&
        !std::strcmp(V::StepName(V::Step::Ok), "ok"));

    // Idle stands: held with the spot hold off, for the time drawn, never past the longest hold.
    {
        V::Rules idle;
        idle.holdMaxMs = 180000;
        V::Held h;
        h.spotId = 9;
        h.pickMs = 1000;
        h.standMs = 20000;
        CHECKR(!V::Holds(idle, true, h, 2000)); // a city spot, hold off
        h.idle = true;
        CHECKR(V::Holds(idle, true, h, 2000) && !V::Holds(idle, false, h, 2000));
        h.arrivedMs = 11000;
        CHECKR(V::Holds(idle, true, h, 30999) && !V::Holds(idle, true, h, 31000));
        h.standMs = 600000;
        CHECKR(V::Holds(idle, true, h, 180999) && !V::Holds(idle, true, h, 181000));

        CHECKR(!V::WantsIdle(idle, true, true, false, 0.0f)); // share 0: off, whatever the roll
        idle.idle = V::ReadRange(15, 60);
        CHECKR(!V::WantsIdle(idle, true, true, false, 0.0f));
        idle.idleShare = 0.15f;
        CHECKR(V::WantsIdle(idle, true, true, false, 0.14f) && !V::WantsIdle(idle, true, true, false, 0.15f));
        CHECKR(!V::WantsIdle(idle, false, true, false, 0.0f)); // odd ids
        CHECKR(!V::WantsIdle(idle, true, false, false, 0.0f)); // outside the city
        CHECKR(!V::WantsIdle(idle, true, true, true, 0.0f));   // two in a row
        idle.idle = V::ReadRange(0, 0);
        CHECKR(!V::WantsIdle(idle, true, true, false, 0.0f)); // no time to stand

        CHECKR(std::fabs(V::SegmentYd(5, 3, 0, 0, 10, 0) - 3.0f) < 0.001f);  // beside it
        CHECKR(std::fabs(V::SegmentYd(13, 4, 0, 0, 10, 0) - 5.0f) < 0.001f); // past the end
        CHECKR(std::fabs(V::SegmentYd(3, 4, 0, 0, 0, 0) - 5.0f) < 0.001f);   // no length
        V::Stand one;
        V::Seen seen{60, false, false, true, true, false};
        seen.idle = true;
        one.Add(seen);
        CHECKR(one.Text().find("bots=1 place=0 idle=1 elsewhere=0 moving=0 standPct=100") == 0);
    }

    // The minute line: standing splits by place, moving by indoors, mount and level; a rider to a spot is no walker.
    CHECKR(V::LevelGroup(17) == 0 && V::LevelGroup(18) == 1 && V::LevelGroup(39) == 1 && V::LevelGroup(40) == 2);
    V::Stand stand;
    CHECKR(stand.Text().find("standPct=-1") != std::string::npos);
    stand.Add({10, false, true, true, true, true});
    V::Seen waits{10, false, false};
    waits.still = V::Still::NoGoal;
    stand.Add(waits);
    stand.Add({17, true, false, true, false, true});
    stand.Add({39, true, false, true, false, false});
    stand.Add({60, true, false, true, true, true});
    stand.Add({60, true, true, false, false, true}); // indoors
    CHECKR(stand.Text() == "bots=6 place=1 idle=0 elsewhere=1 moving=4 standPct=33 outdoors foot/ride/footToSpot lvl1-17=1/0/1 "
        "lvl18-39=1/0/0 lvl40+=0/1/0 stopped=0 noGoal=1 goalStill=0 atGoal=0 other=0 "
        "whyFoot lvl18-39=0,0,0,0,0,0,0,1,0,0 lvl40+=0,0,0,0,0,0,0,0,0,0");

    // Why on foot: a bot that should ride, then each reason in the order of the check.
    {
        V::FootFacts ride;
        ride.canMount = ride.hasGoal = true;
        ride.goalYd = 54.0f;
        ride.breakEvenYd = 53.0f;
        ride.rpgNearYd = 20.0f;
        ride.rpgRideYd = 60.0f;
        CHECKR(V::WhyFoot(ride) == V::Why::Long);
        V::FootFacts f = ride;
        f.goalYd = 53.0f;
        CHECKR(V::WhyFoot(f) == V::Why::Short);
        f.barred = f.goalHeld = true;
        CHECKR(V::WhyFoot(f) == V::Why::Short);
        f = ride;
        f.barred = true;
        CHECKR(V::WhyFoot(f) == V::Why::Other);
        f = ride;
        f.goalHeld = true;
        CHECKR(V::WhyFoot(f) == V::Why::Other);
        f.hasRpg = true; // not held for an rpg target, once that is far enough
        f.rpgYd = 60.0f;
        CHECKR(V::WhyFoot(f) == V::Why::Other);
        f.rpgYd = 61.0f;
        CHECKR(V::WhyFoot(f) == V::Why::Long);
        // an rpg target: near, in between, far; and the longer of the two limits counts
        f = ride;
        f.hasGoal = false;
        CHECKR(V::WhyFoot(f) == V::Why::NoTarget);
        f.hasRpg = true;
        f.rpgYd = 19.0f;
        CHECKR(V::WhyFoot(f) == V::Why::RpgNear);
        f.rpgYd = 20.0f;
        CHECKR(V::WhyFoot(f) == V::Why::Short);
        f.rpgYd = 60.0f;
        CHECKR(V::WhyFoot(f) == V::Why::Short);
        f.rpgYd = 61.0f;
        CHECKR(V::WhyFoot(f) == V::Why::Long);
        f.breakEvenYd = 350.0f;
        CHECKR(V::WhyFoot(f) == V::Why::Short);
        // both targets: one far enough is enough, one near rpg target holds the bot
        f = ride;
        f.hasRpg = true;
        f.rpgYd = 30.0f;
        CHECKR(V::WhyFoot(f) == V::Why::Long);
        f.rpgYd = 10.0f;
        CHECKR(V::WhyFoot(f) == V::Why::RpgNear);
        // all at once: the first of the order wins, then the next
        f.toSpot = f.enemy = f.form = f.working = true;
        f.canMount = false;
        CHECKR(V::WhyFoot(f) == V::Why::Form);
        f.form = false;
        CHECKR(V::WhyFoot(f) == V::Why::NoMount);
        f.canMount = true;
        CHECKR(V::WhyFoot(f) == V::Why::Enemy);
        f.enemy = false;
        CHECKR(V::WhyFoot(f) == V::Why::Spot);
        f.toSpot = false;
        CHECKR(V::WhyFoot(f) == V::Why::Working);
        f.working = false;
        CHECKR(V::WhyFoot(f) == V::Why::RpgNear);

        // The line: one of each on foot in both groups, and riders, low levels, indoor and standing bots in none.
        V::Stand why;
        for (size_t i = 0; i < V::kWhys; ++i)
            for (uint32_t level : {17u, 18u, 40u, 60u})
                for (int how = 0; how < 4; ++how) // on foot, mounted, indoors, standing
                {
                    V::Seen s{level, how != 3, false, how != 2, how == 1, false};
                    s.why = static_cast<V::Why>(i);
                    why.Add(s);
                }
        why.Add({60, true, false, true, false, false, false, V::Still::Other, V::Why::Long});
        for (size_t g = 1; g < V::kLevelGroups; ++g)
        {
            uint32_t sum = 0;
            for (uint32_t n : why.whys[g])
                sum += n;
            CHECKR(sum == why.foot[g] && sum == (g == 1 ? 10u : 21u));
        }
        std::string const text = why.Text();
        std::string const tail = " whyFoot lvl18-39=1,1,1,1,1,1,1,1,1,1 lvl40+=2,2,2,2,2,3,2,2,2,2";
        CHECKR(text.size() > tail.size() && text.substr(text.size() - tail.size()) == tail);
    }
    CHECKR(!std::strcmp(V::EndName(V::End::Away), "away") && !std::strcmp(V::EndName(V::End::NoWay), "noway"));

    std::printf(g_fail ? "%d failed\n" : "town visit policy: passed\n", g_fail);
    return g_fail != 0;
}
