// Standalone test for what standing turns did and their own turn profile (runtime/StandingTurns.h).
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra -pthread tools/test_standing_turns.cpp -o /tmp/test_standing_turns
//   /tmp/test_standing_turns

#include "../runtime/StandingTurns.h"

#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <thread>

using namespace TortoiseBots::StandingTurns;
namespace prof = ai::turnprof;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

static uint64_t CallsOf(std::vector<prof::ReportLine> const& lines, char const* name)
{
    for (prof::ReportLine const& line : lines)
        if (line.name == name)
            return line.calls;
    return 0;
}

static void Turn(Profile& profile, bool standing, uint16_t& slot, char const* name)
{
    static uint16_t turnSlot = 0;
    ProfileScope split(profile, standing);
    prof::SectionScope turn(turnSlot, "turn");
    prof::SectionScope call(slot, name);
}

static void TestDid()
{
    Facts f;
    CHECK(DidOf(f) == Waited);
    f.busy = true;
    CHECK(DidOf(f) == Busy);
    f = Facts();
    f.thought = true;
    CHECK(DidOf(f) == Rest);
    f.casting = true;
    CHECK(DidOf(f) == Cast);
    f.routePending = true;
    CHECK(DidOf(f) == RouteWait);
    f.moving = true;
    CHECK(DidOf(f) == Walk);
    f.visitChosen = true;
    CHECK(DidOf(f) == Visit);
    f.tripChanged = true;
    CHECK(DidOf(f) == NoTrip); // the pause after a trip ran out
    f.tripWasOpen = true;
    CHECK(DidOf(f) == TripEnd);
    f.tripOpen = true;
    CHECK(DidOf(f) == Trip);
    f.routeLaunched = true;
    CHECK(DidOf(f) == RouteWait);
    f.routePlanned = true;
    CHECK(DidOf(f) == Route);
    f.cut = true;
    CHECK(DidOf(f) == Cut);
    f.fighting = true;
    CHECK(DidOf(f) == Fight);
    f.inWorld = false;
    CHECK(DidOf(f) == Left);
    // A search that goes on counts only when the engine ran.
    f = Facts();
    f.tripOpen = f.tripSearching = true;
    CHECK(DidOf(f) == Waited);
    f.thought = true;
    CHECK(DidOf(f) == Trip);
}

static void TestLine()
{
    Window window;
    window.Add(Route, 500);
    window.Add(Route, 300);
    window.Add(Rest, 40);
    window.routeUnread = 2;
    CHECK(window.TakeLine(4, 900) == "STANDING turns=3 us=840 kindTurns=4 kindUs=900 routeUnread=2 fight=0/0/0 "
        "cut=0/0/0 route=2/800/500 routeWait=0/0/0 trip=0/0/0 noTrip=0/0/0 tripEnd=0/0/0 visit=0/0/0 walk=0/0/0 "
        "busy=0/0/0 waited=0/0/0 cast=0/0/0 left=0/0/0 rest=1/40/40");
    CHECK(window.TakeLine(0, 0).find("STANDING turns=0 us=0 ") == 0);
}

static void TestProfile()
{
    Profile profile;
    uint16_t both = 0, standingOnly = 0, otherOnly = 0;
    uint64_t total = 0;

    // Off: nothing is swapped, nothing counted.
    Turn(profile, true, both, "both");
    CHECK(profile.Take(40, total).empty() && total == 0);

    prof::Begin(true);
    Turn(profile, true, both, "both");
    Turn(profile, true, standingOnly, "standing only"); // a name first seen in the second set
    Turn(profile, false, otherOnly, "other only");      // ... and one first seen in the first
    Turn(profile, false, both, "both");
    Turn(profile, true, both, "both");
    CHECK(both && standingOnly && otherOnly && both != standingOnly && standingOnly != otherOnly && both != otherOnly);

    // The last turn's top calls are named outside the scope too ("BOTPERF slow").
    CHECK(prof::GetState().slots[standingOnly].name == "standing only");

    std::vector<prof::ReportLine> const standing = profile.Take(40, total);
    CHECK(CallsOf(standing, "turn") == 3);
    CHECK(CallsOf(standing, "both") == 2);
    CHECK(CallsOf(standing, "standing only") == 1);
    CHECK(CallsOf(standing, "other only") == 0);
    std::vector<prof::ReportLine> const all = prof::TakeReport(40, total);
    CHECK(CallsOf(all, "turn") == 5);
    CHECK(CallsOf(all, "both") == 3);
    CHECK(CallsOf(all, "standing only") == 1);
    CHECK(CallsOf(all, "other only") == 1);
    CHECK(profile.Take(40, total).empty()); // both sets started again
    CHECK(prof::TakeReport(40, total).empty());

    // Never inside a timed call, never on another thread.
    {
        prof::SectionScope outer(both, "both");
        CHECK(!profile.Begin());
    }
    std::thread([&profile]() { CHECK(!profile.Begin()); }).join();

    // An exception out of a standing turn puts the slots back.
    prof::TakeReport(40, total);
    try
    {
        ProfileScope split(profile, true);
        prof::SectionScope call(both, "both");
        throw std::runtime_error("turn");
    }
    catch (std::runtime_error const&)
    {
    }
    Turn(profile, false, both, "both");
    CHECK(CallsOf(profile.Take(40, total), "both") == 1);
    CHECK(CallsOf(prof::TakeReport(40, total), "both") == 2);
    prof::End();
}

int main()
{
    TestDid();
    TestLine();
    TestProfile();
    std::printf("OK: %d checks\n", checks);
    return 0;
}
