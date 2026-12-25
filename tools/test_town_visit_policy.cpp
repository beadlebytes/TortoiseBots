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

    // The minute line: standing splits by place, moving by indoors, mount and level; a rider to a spot is no walker.
    CHECKR(V::LevelGroup(17) == 0 && V::LevelGroup(18) == 1 && V::LevelGroup(39) == 1 && V::LevelGroup(40) == 2);
    V::Stand stand;
    CHECKR(stand.Text().find("standPct=-1") != std::string::npos);
    stand.Add({10, false, true, true, true, true});
    stand.Add({10, false, false});
    stand.Add({17, true, false, true, false, true});
    stand.Add({39, true, false, true, false, false});
    stand.Add({60, true, false, true, true, true});
    stand.Add({60, true, true, false, false, true}); // indoors
    CHECKR(stand.Text() == "bots=6 place=1 elsewhere=1 moving=4 standPct=33 outdoors foot/ride/footToSpot lvl1-17=1/0/1 "
        "lvl18-39=1/0/0 lvl40+=0/1/0");
    CHECKR(!std::strcmp(V::EndName(V::End::Away), "away") && !std::strcmp(V::EndName(V::End::NoWay), "noway"));

    std::printf(g_fail ? "%d failed\n" : "town visit policy: passed\n", g_fail);
    return g_fail != 0;
}
