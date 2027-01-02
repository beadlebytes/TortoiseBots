// Standalone test for what players see between two running jumps (runtime/policy/movement/JumpRunPolicy.h).
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra tools/test_jump_run_policy.cpp -o test_jump_run_policy
//   ./test_jump_run_policy

#include "../runtime/policy/movement/JumpRunPolicy.h"

#include <cstdio>
#include <cstdlib>

using namespace ai::JumpRunPolicy;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

static bool Close(float a, float b, float by = 0.01f) { return std::fabs(a - b) <= by; }

static void Config_()
{
    CHECK(Cfg().style.load() == 0 && !Cfg().used.load()); // off by default
    Config c;
    Apply(c, "", "", "", "", "");
    CHECK(c.leadMs == 0u && !c.placeAgain); // off by default
    CHECK(c.style == 0u && c.holdMs == 150u && c.heartbeatMs == 500u && !c.used);
    Apply(c, "2", "0", "250", "100", "1");
    CHECK(c.leadMs == 100u && c.placeAgain);
    CHECK(c.style == 2u && c.holdMs == 0u && c.heartbeatMs == 250u && c.used);
    Apply(c, "7", "99999", "1", "999", "0");
    CHECK(c.leadMs == kMaxLeadMs && !c.placeAgain);
    CHECK(c.style == 2u && c.holdMs == kMaxHoldMs && c.heartbeatMs == kMinHeartbeatMs);
    Apply(c, "-1", "-5", "99999", "-1", "-1");
    CHECK(c.leadMs == 0u && !c.placeAgain);
    CHECK(c.style == 0u && c.holdMs == 0u && c.heartbeatMs == kMaxHeartbeatMs);
    CHECK(c.used); // back to 0: the bots that still run hidden have to be put right
}

static void Route()
{
    // 10 yd east, then 10 yd north.
    std::vector<Point> const l = {{0, 0, 5}, {10, 0, 5}, {10, 10, 5}};
    CHECK(Close(Length(l), 20.0f));
    Place p = Along(l, 4.0f);
    CHECK(Close(p.at.x, 4.0f) && Close(p.at.y, 0.0f) && p.next == 1 && p.faces && Close(p.facing, 0.0f));
    p = Along(l, 10.0f); // on the bend itself: already looks along the next leg
    CHECK(Close(p.at.x, 10.0f) && p.next == 2 && Close(p.facing, 1.5708f));
    p = Along(l, 13.0f);
    CHECK(Close(p.at.x, 10.0f) && Close(p.at.y, 3.0f) && p.next == 2);
    p = Along(l, 99.0f);
    CHECK(Close(p.at.y, 10.0f) && p.next == 3 && !p.faces);
    p = Along(l, -1.0f);
    CHECK(Close(p.at.x, 0.0f) && p.next == 1);
    CHECK(Along({}, 1.0f).next == 0 && !Along({{1, 1, 1}}, 1.0f).faces);
    // A leg too short to have a direction borrows the next one's.
    p = Along({{0, 0, 0}, {0.01f, 0, 0}, {0.01f, -5, 0}}, 0.0f);
    CHECK(p.faces && Close(p.facing, 4.7124f));

    // The next place: the bend at 7 yd/s, else the heartbeat.
    CHECK(NextPlaceMs(l, Along(l, 8.6f), 7.0f, 500) == 200);
    CHECK(NextPlaceMs(l, Along(l, 0.0f), 7.0f, 500) == 500);
    CHECK(NextPlaceMs(l, Along(l, 9.9f), 7.0f, 500) == kMinPlaceMs);
    // So close to the bend that the bot already looks along the next leg: the bend is behind it.
    CHECK(Close(Along(l, 9.99f).facing, 1.5708f) && NextPlaceMs(l, Along(l, 9.99f), 7.0f, 500) == 500);
    CHECK(NextPlaceMs(l, Along(l, 0.0f), 0.0f, 500) == 500);
    CHECK(NextPlaceMs(l, Along(l, 20.0f), 7.0f, 500) == kMinPlaceMs);
    // Points on a straight line are no bend.
    std::vector<Point> const s = {{0, 0, 0}, {1, 0, 0}, {2, 0.01f, 0}, {30, 0.2f, 0}};
    CHECK(NextPlaceMs(s, Along(s, 0.0f), 7.0f, 500) == 500);
    // 45 degrees up: half a yard higher after 0.707 yd of way, also over several points and down.
    for (float up : {1.0f, -1.0f})
    {
        std::vector<Point> const h = {{0, 0, 0}, {0.3f, 0, 0.3f * up}, {20, 0, 20 * up}};
        std::uint32_t const ms = NextPlaceMs(h, Along(h, 0.0f), 7.0f, 500);
        CHECK(ms >= 100 && ms <= 103);
    }
    CHECK(Close(Between(0.1f, 6.2f), 0.1832f));
}

static void Lead()
{
    // 0.7 yd on, straight and flat: 45 degrees up is as far on the map, and higher.
    Place p;
    CHECK(LeadSpot({{0, 0, 0}, {10, 0, 10}}, 0.7f, p));
    CHECK(Close(p.at.x, 0.7f) && Close(p.at.y, 0.0f) && Close(p.at.z, 0.7f) && p.next == 1 && Close(p.facing, 0.0f));
    // Past a point on the line: the points ahead start after it.
    CHECK(LeadSpot({{0, 0, 0}, {0.5f, 0, 0}, {10, 0, 0}}, 0.7f, p) && p.next == 2 && Close(p.at.x, 0.7f));
    // A bend before the take-off: the client would run on straight.
    CHECK(!LeadSpot({{0, 0, 0}, {0.3f, 0, 0}, {0.3f, 10, 0}}, 0.7f, p));
    CHECK(LeadSpot({{0, 0, 0}, {0.3f, 0, 0}, {10, 0.5f, 0}}, 0.7f, p) && Close(p.at.y, 0.0f)); // hardly one: the client's own spot
    // The way is over by then, or there is none.
    CHECK(!LeadSpot({{0, 0, 0}, {0.5f, 0, 0}}, 0.7f, p));
    CHECK(!LeadSpot({{0, 0, 0}}, 0.7f, p) && !LeadSpot({}, 0.7f, p));
}

static void StopSpot()
{
    // Told at (10, 0), running east at 7 yd/s for 300 ms: players have the bot at 12.1.
    Point seen;
    CHECK(StopAhead({10, 0, 5}, 0.0f, 300, 7.0f, {13.2f, 0, 6}, seen) && Close(seen.x, 12.1f) && Close(seen.y, 0.0f) && Close(seen.z, 6.0f));
    CHECK(!StopAhead({10, 0, 5}, 0.0f, 300, 7.0f, {12.3f, 0, 5}, seen)); // as good as there
    CHECK(!StopAhead({10, 0, 5}, 0.0f, 300, 7.0f, {11.0f, 0, 5}, seen)); // behind: the server's spot stands
    CHECK(!StopAhead({10, 0, 5}, 0.0f, 300, 7.0f, {30.0f, 0, 5}, seen)); // moved there by something else
    CHECK(StopAhead({0, 0, 0}, 1.5708f, 0, 7.0f, {0, 1, 0}, seen) && Close(seen.y, 0.0f)); // north
    CHECK(StopAhead({0, 0, 0}, 0.0f, -50, 7.0f, {1, 0, 0}, seen) && Close(seen.x, 0.0f)); // stamped a little ahead

    // A rider, 14 yd/s, a whole slow update further.
    CHECK(StopAhead({0, 0, 0}, 0.0f, 100, 14.0f, {7.7f, 0, 0}, seen) && Close(seen.x, 1.4f));

    // The server arrived first: the stop waits for the clock, then goes out.
    std::uint32_t wait = 0;
    State s;
    Facts f;
    s.style = 2;
    s.clientRuns = f.arriving = true;
    s.pathEndMs = 1120;
    CHECK(Next(s, f, 1000, 150, wait) == Do::Nothing && wait == 120);
    f.arriving = false;
    CHECK(Next(s, f, 1120, 150, wait) == Do::SendStop);
    s.clientRuns = false; // a new path went out meanwhile
    f.arriving = true;
    CHECK(Next(s, f, 1000, 150, wait) == Do::Nothing && wait == 0);
}

static void Decide()
{
    std::uint32_t wait = 9;
    State s;
    Facts f;
    // A bot that never jumped this way: nothing, and no turn asked for.
    CHECK(Next(s, f, 1000, 150, wait) == Do::Nothing && wait == 0);

    // Style 1: held for 150 ms after the landing, then the path goes out.
    s.style = 1;
    s.landed = true;
    s.landMs = 1000;
    s.hold = s.clientRuns = true;
    s.nextPlaceMs = 1500;
    CHECK(Next(s, f, 1000, 150, wait) == Do::Nothing && wait == 150);
    CHECK(Next(s, f, 1149, 150, wait) == Do::Nothing && wait == 1);
    CHECK(Next(s, f, 1150, 150, wait) == Do::Resume);
    s.nextPlaceMs = 1060; // the route bends before that
    CHECK(Next(s, f, 1000, 150, wait) == Do::Nothing && wait == 60);
    CHECK(Next(s, f, 1060, 150, wait) == Do::SendPlace);
    s.clientRuns = false; // it landed standing: nothing to steer
    CHECK(Next(s, f, 1060, 150, wait) == Do::Nothing && wait == 90);
    s.clientRuns = true;
    f.airborne = true; // the next jump came first
    CHECK(Next(s, f, 1150, 150, wait) == Do::Nothing && wait == 0);
    f.airborne = false;
    f.holdGood = false; // rooted, dead or moved away: no path, but the client must hear that the bot stands
    CHECK(Next(s, f, 1010, 150, wait) == Do::SendStop);
    s.hold = false; // stopped
    f.holdGood = true;
    CHECK(Next(s, f, 1010, 150, wait) == Do::SendStop);
    f.sendable = false; // not while it is being teleported, but it is not forgotten
    CHECK(Next(s, f, 1010, 150, wait) == Do::Nothing && wait > 0);
    f.sendable = true;
    s.clientRuns = false; // a path or a stop of somebody else went out
    CHECK(Next(s, f, 1010, 150, wait) == Do::Nothing && wait == 0);

    // Style 2: hidden, places when due.
    s.style = 2;
    s.clientRuns = true;
    s.nextPlaceMs = 1300;
    f.hiddenRun = f.keepHidden = true;
    CHECK(Next(s, f, 1100, 150, wait) == Do::Nothing && wait == 200);
    CHECK(Next(s, f, 1300, 150, wait) == Do::SendPlace);
    // The burst ends, a fight starts or the setting goes back to 0: shown, not within the hold time of a landing.
    f.keepHidden = false;
    CHECK(Next(s, f, 1100, 150, wait) == Do::Nothing && wait == 50);
    CHECK(Next(s, f, 1150, 150, wait) == Do::ShowPath);
    // Hidden, but the client was never told to run (its landing could not be sent): shown too.
    f.keepHidden = true;
    s.clientRuns = false;
    CHECK(Next(s, f, 1200, 150, wait) == Do::ShowPath);
    // It arrived: the core sends nothing then.
    s.clientRuns = f.atEnd = true;
    CHECK(Next(s, f, 1200, 150, wait) == Do::SendStop);
    s.clientRuns = false;
    CHECK(Next(s, f, 1200, 150, wait) == Do::Nothing);
    s.clientRuns = true;
    f = Facts();
    CHECK(Next(s, f, 1200, 150, wait) == Do::SendStop);

    // The clock wraps.
    s = State();
    s.landed = s.hold = s.clientRuns = true;
    s.landMs = 4294967246u; // 50 ms before 0
    s.nextPlaceMs = 450;
    CHECK(Next(s, f, 20, 150, wait) == Do::Nothing && wait == 80);
    CHECK(Next(s, f, 100, 150, wait) == Do::Resume);
}

static void Line()
{
    Stats s;
    CHECK(TakeLine(s, 0) == "JUMPRUN style 0 | take-offs 0 (announced 0, placed again 0, cancelled 0), landings 0 (run on 0) | paths held 0 (never sent 0), hidden 0 (stops 0, spare 0), "
        "shown again 0 | places 0, stops 0 (moved back 0) | paths soon after a landing 0");
    static char const* const a = "TravelJumpResume";
    static char const* const b = "StopMoving";
    Soon(s, a);
    Soon(s, b);
    Soon(s, a);
    Soon(s, nullptr);
    Count(s.places);
    Count(s.announced);
    Count(s.announced);
    Count(s.placedAgain);
    std::string const line = TakeLine(s, 2);
    CHECK(line.find("(announced 2, placed again 1, cancelled 0)") != std::string::npos);
    CHECK(line.find("style 2 ") != std::string::npos && line.find("places 1, ") != std::string::npos);
    CHECK(line.find("after a landing 4 (TravelJumpResume 2, StopMoving 1, other 1)") != std::string::npos);
    CHECK(TakeLine(s, 2).back() == '0'); // taken, the names stay out
    static char const many[kNames + 3] = {};
    for (int i = 0; i < kNames + 3; ++i)
        Soon(s, many + i); // more names than slots: none is lost
    CHECK(TakeLine(s, 2).find("after a landing 11 (") != std::string::npos);
}

int main()
{
    Config_();
    Route();
    Lead();
    StopSpot();
    Decide();
    Line();
    std::printf("jump run policy: %d checks passed\n", checks);
    return 0;
}
