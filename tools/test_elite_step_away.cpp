// Standalone test for the step away from an elite and its wait (AiPlayerbot.EliteAvoidRetrySec).
// Build: cl /std:c++17 /EHsc /I. tools/test_elite_step_away.cpp

#include "../ai/playerbot/policy/travel/EliteStepAwayPolicy.h"

#include <iostream>
#include <string>
#include <vector>

using namespace ai::EliteStepAway;

static int s_checks = 0, s_failed = 0;
#define CHECK(c) do { ++s_checks; if (!(c)) { ++s_failed; std::cout << "FAILED line " << __LINE__ << ": " #c "\n"; } } while (0)

// AvoidEliteAction::Execute with directions that all fail and take costUs each: the directions one turn tries.
static std::vector<int> Turn(Round& round, Place const& place, std::uint32_t nowMs, std::uint32_t retrySec, std::uint32_t deadlineMs,
    std::uint64_t costUs, int works = -1)
{
    std::vector<int> tried;
    int const first = round.Begin(place, nowMs, retrySec);
    if (first == Round::kWait)
        return tried;
    std::uint64_t us = 1000000;
    std::uint64_t const stopAt = StopAtUs(retrySec, deadlineMs, 0, false, us);
    for (int i = first; i < kDirections; ++i)
    {
        tried.push_back(i);
        us += costUs;
        if (i == works)
        {
            round.Moved();
            return tried;
        }
        if (StopAfter(i, stopAt, us))
        {
            round.Stop(i + 1, place, nowMs);
            return tried;
        }
    }
    round.AllBlocked(place, nowMs);
    return tried;
}

int main()
{
    using V = std::vector<int>;
    V const all{ 0, 1, 2, 3, 4 };
    Place const at{ 7, 20.0f, 1, 100.0f, 100.0f, 10.0f };
    auto const with = [&at](auto change) { Place p = at; change(p); return p; };

    // The old directions in the old order.
    CHECK(kDirections == 5 && kTurns[0] == 0.0f && kTurns[1] == 0.6f && kTurns[2] == -0.6f && kTurns[3] == 1.2f && kTurns[4] == -1.2f);
    CHECK(ClampRetrySec(0) == 0 && ClampRetrySec(10) == 10 && ClampRetrySec(601) == 600);

    // The stop: the turn's own deadline, or the action's start plus the limit on a grace turn or without one.
    CHECK(StopAtUs(0, 20, 5000, false, 1000) == 0);
    CHECK(StopAtUs(10, 0, 5000, false, 1000) == 0);
    CHECK(StopAtUs(10, 20, 5000, false, 1000) == 5000);
    CHECK(StopAtUs(10, 20, 5000, true, 1000) == 21000);
    CHECK(StopAtUs(10, 20, 0, true, 1000) == 21000);
    CHECK(StopAtUs(10, 20, 0, false, 1000) == 21000);
    CHECK(!StopAfter(0, 0, 999999));
    CHECK(!StopAfter(0, 5000, 4999));
    CHECK(StopAfter(0, 5000, 5000) && StopAfter(3, 5000, 5001));
    CHECK(!StopAfter(4, 5000, 9999)); // the round is over, not stopped

    // At 0: all five every turn, whatever the time.
    {
        Round r;
        for (std::uint32_t t = 0; t < 5; ++t)
            CHECK(Turn(r, at, t * 1000, 0, 20, 55000) == all);
    }
    // No turn limit: all five, then the wait.
    {
        Round r;
        CHECK(Turn(r, at, 0, 10, 0, 55000) == all);
        CHECK(Turn(r, at, 1000, 10, 0, 55000).empty());
    }
    // The dry run: 12 ms a direction is two a turn, a round of three turns, then 10 s of rest.
    {
        Round r;
        CHECK(Turn(r, at, 0, 10, 20, 12000) == V({ 0, 1 }));
        CHECK(Turn(r, at, 1000, 10, 20, 12000) == V({ 2, 3 }));
        CHECK(Turn(r, at, 2000, 10, 20, 12000) == V({ 4 }));
        CHECK(Turn(r, at, 3000, 10, 20, 12000).empty());
        CHECK(Turn(r, at, 11999, 10, 20, 12000).empty());
        CHECK(Turn(r, at, 12000, 10, 20, 12000) == V({ 0, 1 }));
    }
    // One direction can take the whole turn: always one, never none.
    {
        Round r;
        for (int i = 0; i < kDirections; ++i)
            CHECK(Turn(r, at, i * 1000, 10, 20, 55000) == V({ i }));
        CHECK(Turn(r, at, 5000, 10, 20, 55000).empty());
    }
    // The three early ends of the wait, each just short of it and at it.
    auto const waiting = [&](Place const& now)
    {
        Round r;
        r.AllBlocked(at, 0);
        return r.Begin(now, 1000, 10) == Round::kWait;
    };
    CHECK(waiting(at));
    CHECK(waiting(with([](Place& p) { p.x += 4.9f; })));
    CHECK(!waiting(with([](Place& p) { p.x += 5.0f; })));
    CHECK(!waiting(with([](Place& p) { p.z -= 5.0f; })));
    CHECK(!waiting(with([](Place& p) { p.mapId = 0; })));
    CHECK(!waiting(with([](Place& p) { p.elite = 8; })));
    CHECK(waiting(with([](Place& p) { p.eliteYd = 15.1f; })));
    CHECK(!waiting(with([](Place& p) { p.eliteYd = 15.0f; })));
    CHECK(waiting(with([](Place& p) { p.eliteYd = 40.0f; }))); // further away is no reason
    // An early end starts a new round, which waits from its own place.
    {
        Round r;
        r.AllBlocked(at, 0);
        Place const near15 = with([](Place& p) { p.eliteYd = 15.0f; });
        CHECK(Turn(r, near15, 1000, 10, 0, 1000) == all);
        CHECK(Turn(r, near15, 10500, 10, 0, 1000).empty());
        CHECK(Turn(r, near15, 11000, 10, 0, 1000) == all);
    }
    // A stopped round starts over for another elite, a bot that moved, or after kResumeMs.
    auto const resumed = [&](Place const& now, std::uint32_t ms)
    {
        Round r;
        r.Stop(3, at, 0);
        return r.Begin(now, ms, 10);
    };
    CHECK(resumed(at, 1000) == 3);
    CHECK(resumed(with([](Place& p) { p.y += 4.9f; }), 1000) == 3);
    CHECK(resumed(with([](Place& p) { p.y += 5.0f; }), 1000) == 0);
    CHECK(resumed(with([](Place& p) { p.elite = 8; }), 1000) == 0);
    CHECK(resumed(at, kResumeMs - 1) == 3 && resumed(at, kResumeMs) == 0);
    // Small steps between the turns of a round add up: 3 yd is the same place, 6 yd from where it began is not.
    {
        Round r;
        CHECK(Turn(r, at, 0, 10, 20, 30000) == V({ 0 }));
        CHECK(Turn(r, with([](Place& p) { p.x += 3.0f; }), 1000, 10, 20, 30000) == V({ 1 }));
        CHECK(Turn(r, with([](Place& p) { p.x += 6.0f; }), 2000, 10, 20, 30000) == V({ 0 }));
        // and the new round began at 6 yd
        CHECK(Turn(r, with([](Place& p) { p.x += 9.0f; }), 3000, 10, 20, 30000) == V({ 1 }));
    }
    // A step away ends the round and the wait; so does the setting going back to 0.
    {
        Round r;
        CHECK(Turn(r, at, 0, 10, 20, 30000) == V({ 0 }));
        CHECK(Turn(r, at, 1000, 10, 20, 30000, 1) == V({ 1 }));
        CHECK(r.Begin(at, 2000, 10) == 0);
        r.AllBlocked(at, 3000);
        CHECK(r.Begin(at, 4000, 0) == 0);
        CHECK(r.Begin(at, 5000, 10) == 0);
    }
    // The clock wraps during a wait.
    {
        Round r;
        r.AllBlocked(at, 0xFFFFFF00u);
        CHECK(r.Begin(at, 100, 10) == Round::kWait);
        CHECK(r.Begin(at, 10000, 10) == 0);
    }

    // The line: the ends add up to the tries, the waits stand apart, and taking it clears it.
    {
        Stats s;
        Note(s, End::Moved, 12000);
        Note(s, End::Moved, 3000);
        Note(s, End::Stopped, 25900);
        Note(s, End::Stopped, 21000);
        Note(s, End::Stopped, 21000);
        Note(s, End::AllBlocked, 11000);
        NoteWait(s);
        NoteWait(s);
        CHECK(TakeLine(s, 300, 10) == "elite step away (300 s, EliteAvoidRetrySec 10): tries 6, moved 2, stopped at the limit 3, "
            "all blocked 1, waits 2, longest 25 ms");
        CHECK(TakeLine(s, 301, 0) == "elite step away (301 s, EliteAvoidRetrySec 0): tries 0, moved 0, stopped at the limit 0, "
            "all blocked 0, waits 0, longest 0 ms");
    }

    std::cout << "test_elite_step_away: " << (s_failed ? "FAILED" : std::to_string(s_checks) + " checks passed") << "\n";
    return s_failed ? 1 : 0;
}
