// Tests of RoadWalksPolicy.h: what the road plans have learned, and when it is dropped.
// cl /std:c++17 /EHsc /I. tools/test_road_walks.cpp

#include "ai/playerbot/policy/travel/RoadWalksPolicy.h"

#include <iostream>

static int s_checks = 0;
static bool s_failed = false;
#define CHECK(x) do { ++s_checks; if (!(x)) { s_failed = true; std::cout << "FAILED line " << __LINE__ << ": " #x "\n"; } } while (0)

using Walks = ai::Roads::LearnedWalks<int>;

static std::vector<bool> Closed(Walks& walks, std::uint64_t nowUs, std::uint32_t rule)
{
    std::vector<bool> closed(6, false);
    walks.MarkClosed(nowUs, rule, closed);
    return closed;
}
static std::vector<bool> const kNoneClosed(6, false);

int main()
{
    Walks walks;
    walks.Begin(6, 10);
    auto const one = std::make_shared<int const>(1), two = std::make_shared<int const>(2);

    // A walk is there for the next plan, a way without one is closed for its time.
    CHECK(!walks.Find(3, 10));
    CHECK(walks.Learn(3, one, 0, 10, 10) && walks.Find(3, 10) == one);
    CHECK(walks.Learn(1, nullptr, 500, 10, 10) && walks.Learn(4, nullptr, 900, 10, 10) && walks.Learn(5, nullptr, 700, 10, 10));
    CHECK(!walks.Find(1, 10));
    CHECK((Closed(walks, 100, 10) == std::vector<bool>{ false, true, false, false, true, true }));
    CHECK((Closed(walks, 500, 10) == std::vector<bool>{ false, false, false, false, true, true }));
    CHECK((Closed(walks, 100, 10) == std::vector<bool>{ false, false, false, false, true, true })); // open once is open
    // Closed again for longer, and found after all.
    CHECK(walks.Learn(4, nullptr, 2000, 10, 10));
    CHECK((Closed(walks, 1000, 10) == std::vector<bool>{ false, false, false, false, true, false }));
    CHECK(walks.Learn(4, two, 0, 10, 10) && walks.Find(4, 10) == two);
    CHECK(Closed(walks, 1000, 10) == kNoneClosed);

    // Trips.
    walks.NoteFailedTrip("a", 500, 10, 10);
    CHECK(walks.TripFailedBefore("a", 499) && !walks.TripFailedBefore("b", 499));
    CHECK(!walks.TripFailedBefore("a", 500) && !walks.TripFailedBefore("a", 499));

    // A reload tries failures again and keeps the walks.
    walks.Learn(1, nullptr, 9000, 10, 10);
    walks.NoteFailedTrip("a", 9000, 10, 10);
    walks.ForgetFailures();
    CHECK(Closed(walks, 100, 10) == kNoneClosed && !walks.TripFailedBefore("a", 100) && walks.Find(3, 10) == one);
    CHECK(walks.Learn(1, nullptr, 9000, 10, 10) && Closed(walks, 100, 10)[1]);

    // The same rule drops nothing; another one drops all, and learning goes on under it.
    walks.NoteFailedTrip("a", 9000, 10, 10);
    walks.UseRule(10);
    CHECK(walks.Find(3, 10) == one && Closed(walks, 100, 10)[1] && walks.TripFailedBefore("a", 100));
    walks.UseRule(12);
    CHECK(!walks.Find(3, 12) && !walks.Find(3, 10) && !walks.Find(4, 12));
    CHECK(Closed(walks, 100, 12) == kNoneClosed && !walks.TripFailedBefore("a", 100));
    CHECK(walks.Learn(3, two, 0, 12, 12) && walks.Find(3, 12) == two);
    CHECK(walks.Learn(2, nullptr, 9000, 12, 12));

    // A plan begun under the old rule neither takes nor leaves anything.
    CHECK(!walks.Find(3, 10) && Closed(walks, 100, 10) == kNoneClosed);
    CHECK(!walks.Learn(3, one, 0, 10, 12) && walks.Find(3, 12) == two);
    walks.NoteFailedTrip("c", 9000, 10, 12);
    CHECK(!walks.TripFailedBefore("c", 100));
    // The rule changed during the plan, and no newer plan has come by yet.
    CHECK(!walks.Learn(0, one, 0, 12, 14) && !walks.Find(0, 12));
    walks.NoteFailedTrip("c", 9000, 12, 14);
    CHECK(!walks.TripFailedBefore("c", 100));

    // The list of trips has an end: full, it starts again.
    for (std::size_t i = 0; i <= ai::Roads::kMaxFailedTrips; ++i)
        walks.NoteFailedTrip(std::to_string(i), 9000, 12, 12);
    CHECK(!walks.TripFailedBefore("0", 100) && walks.TripFailedBefore(std::to_string(ai::Roads::kMaxFailedTrips), 100));

    // A new file starts empty.
    walks.Begin(6, 12);
    CHECK(!walks.Find(3, 12) && Closed(walks, 100, 12) == kNoneClosed);

    std::cout << "test_road_walks: " << s_checks << (s_failed ? " checks, FAILED\n" : " checks passed\n");
    return s_failed ? 1 : 0;
}
