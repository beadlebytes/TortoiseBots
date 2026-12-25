// Standalone test for the bot that stands still on a trip (AiPlayerbot.TravelStandCountSec).
// Build: cl /std:c++17 /EHsc /I. tools/test_travel_stand.cpp

#include "../ai/playerbot/policy/travel/TravelStandPolicy.h"

#include <iostream>
#include <string>
#include <vector>

using namespace ai::TravelStand;

static int s_checks = 0, s_failed = 0;
#define CHECK(c) do { ++s_checks; if (!(c)) { ++s_failed; std::cout << "FAILED line " << __LINE__ << ": " #c "\n"; } } while (0)

// The watchdog as it was before the setting, to compare with 0.
struct OldWatch
{
    float ax = 0, ay = 0;
    std::int64_t since = 0;
    bool armed = false;
    bool NoProgress(float x, float y, std::int64_t now)
    {
        float const dx = x - ax, dy = y - ay;
        if (!(armed && dx * dx + dy * dy <= 4.0f))
        {
            armed = true; ax = x; ay = y; since = now;
            return false;
        }
        if (now - since < 5)
            return false;
        since = now;
        return true;
    }
};

// One bot on one trip, four travel moves a second, with the counting of MoveToTravelTargetAction::Execute.
struct Bot
{
    std::uint32_t countSec;
    Stats& s;
    Watch watch;
    Stands stands;
    int count = 0;           // TravelTarget's move retries
    std::uint32_t ms = 1000000;
    float x = 100, y = 100;
    Spot goal{ 0, 500, 500, 0 };

    Bot(std::uint32_t sec, Stats& stats) : countSec(sec), s(stats) {}
    Spot At() const { return { 0, x, y, 0 }; }

    // Moves for this long at this speed; true when the target is given up (more than 10 on the count).
    bool Go(std::uint32_t forMs, float yardsPerSec)
    {
        for (std::uint32_t t = 0; t < forMs; t += 250)
        {
            ms += 250;
            x += yardsPerSec / 4;
            Move const move = watch.Check(x, y, ms / 1000, countSec);
            stands.Note(s, At(), goal, ms, move == Move::Failed);
            if (move == Move::Failed)
                count += 2;
            else if (TakesFailureOff(move, countSec))
                count = count > 0 ? count - 1 : 0;
            if (count > 10)
                return true;
        }
        return false;
    }
};

int main()
{
    // The setting and the sight range.
    CHECK(CountSec().load() == 0);
    CHECK(ClampCountSec(0) == 0 && ClampCountSec(1) == 2 && ClampCountSec(5) == 5 && ClampCountSec(1000) == kMaxCountSec);
    CHECK(SightYd(150, 250) == 265);
    CHECK(SightYd(300, 250) == 300);
    // A player far above or below still sees the bot: only the flat distance counts, unlike the old check.
    CHECK(Within(200, 0, 0, 265, true) && Within(200, 0, 0, 265, false));
    CHECK(Within(200, 0, 200, 265, true) && !Within(200, 0, 200, 265, false));
    CHECK(Within(0, 0, -700, 265, true) && !Within(0, 0, -700, 265, false));
    CHECK(!Within(200, 200, 0, 265, true) && !Within(265, 0, 0, 265, true));

    // At 0 every check and every count is the old one: walk, stand, pause, small steps, disarm.
    {
        Watch now;
        OldWatch old;
        float x = 0;
        std::int64_t sec = 1000;
        int same = 0, fails = 0, oldCount = 0, newCount = 0;
        for (int i = 0; i < 4000; ++i)
        {
            int const part = (i / 40) % 5;
            x += part == 0 ? 1.75f : part == 2 ? 0.05f : 0.0f;
            sec += part == 4 && i % 40 == 0 ? 30 : i % 4 == 0;
            if (i % 700 == 699)
            {
                now.Disarm();
                old.armed = false;
            }
            bool const oldFailed = old.NoProgress(x, 0, sec);
            Move const move = now.Check(x, 0, sec, 0);
            oldCount = oldFailed ? oldCount + 2 : oldCount > 0 ? oldCount - 1 : 0;
            newCount = move == Move::Failed ? newCount + 2 : TakesFailureOff(move, 0) && newCount > 0 ? newCount - 1 : newCount;
            same += (move == Move::Failed) == oldFailed && oldCount == newCount;
            fails += oldFailed;
        }
        CHECK(same == 4000);
        CHECK(fails > 50);
        CHECK(TakesFailureOff(Move::Exempt, 0) && TakesFailureOff(Move::Standing, 0) && !TakesFailureOff(Move::Failed, 0));
    }

    // Standing: never gives up at 0, after about six times the setting above it.
    {
        Stats s;
        Bot bot(0, s);
        CHECK(!bot.Go(30 * 60000, 0));
        CHECK(s.stands == 1 && s.longStands == 1 && s.longestMs > 29 * 60000);
        for (std::uint32_t sec : { 5u, 10u })
        {
            Stats on;
            Bot b(sec, on);
            std::uint32_t const start = b.ms;
            CHECK(b.Go(10 * 60000, 0));
            CHECK(b.ms - start >= sec * 6000 - 1000 && b.ms - start <= sec * 6000 + 1000);
            b.stands.GaveUp(on, b.ms);
            CHECK(on.stands == 1 && on.gaveUp == 1 && on.again == 0);
            CHECK(sec != 5 || on.longStands == 0);
        }
    }

    // Walking: no failure. A slow walk in the circle is no walk.
    {
        Stats s;
        Bot bot(5, s);
        CHECK(!bot.Go(20 * 60000, 7));
        CHECK(bot.count == 0 && s.stands == 0 && s.longestMs == 0);
        CHECK(!bot.Go(20 * 60000, 2.5f));
        CHECK(bot.count == 0);
    }

    // A pause (vendor, fight), then walking: one failure at the first move, gone after the next steps, and no stand.
    {
        Stats s;
        Bot bot(5, s);
        bot.Go(5000, 7);
        bot.ms += 60000;
        bot.Go(250, 0);
        CHECK(bot.count == 2);
        CHECK(!bot.Go(5000, 7));
        CHECK(bot.count == 0 && s.stands == 0);
    }

    // Standing keeps the count, walking takes it off, the first check after a disarm does neither.
    {
        Watch w;
        CHECK(w.Check(0, 0, 100, 5) == Move::Standing);
        CHECK(w.Check(1, 1, 104, 5) == Move::Standing);
        CHECK(w.Check(1, 1, 105, 5) == Move::Failed);
        CHECK(w.Check(1, 1, 106, 5) == Move::Standing);
        CHECK(w.Check(3, 0, 106, 5) == Move::Walked);
        w.Disarm();
        CHECK(w.Check(90, 0, 200, 5) == Move::Standing);
        CHECK(!TakesFailureOff(Move::Standing, 5) && !TakesFailureOff(Move::Failed, 5));
        CHECK(TakesFailureOff(Move::Walked, 5) && TakesFailureOff(Move::Exempt, 5));
    }

    // A new target in place: its count starts at 0 (TravelTarget), and it is a stand of its own.
    {
        Stats s;
        Bot bot(5, s);
        bot.Go(12000, 0);
        CHECK(s.stands == 1);
        bot.goal.x = 900;
        bot.count = 0;
        CHECK(!bot.Go(20000, 0));
        CHECK(s.stands == 2 && s.longestMs < 21000);
        CHECK(bot.Go(20000, 0));
    }

    // Ten seconds without a travel move end a stand; so does a boat.
    {
        Stats s;
        Bot bot(5, s);
        bot.Go(12000, 0);
        bot.ms += 11000;
        bot.Go(12000, 0);
        CHECK(s.stands == 2);
        bot.stands.End();
        bot.Go(12000, 0);
        CHECK(s.stands == 3 && s.longestMs < 13000);
        // Nothing stands now: a drop is not a give-up of a stand.
        bot.stands.End();
        bot.stands.GaveUp(s, bot.ms);
        CHECK(s.gaveUp == 0);
        // Nor is the drop of a later trip whose moves were all refused.
        bot.count = 0;
        CHECK(!bot.Go(12000, 0));
        bot.stands.GaveUp(s, bot.ms + 30000);
        CHECK(s.gaveUp == 0);
        bot.stands.GaveUp(s, bot.ms + 5000);
        CHECK(s.gaveUp == 1);
    }

    // A watched bot gets one step per place and goal; at 0 always.
    {
        Stands st;
        Spot const here{ 1, 10, 10, 0 }, near5{ 1, 15, 10, 0 }, off{ 1, 60, 10, 0 }, goal{ 1, 500, 0, 0 }, other{ 1, 501, 0, 0 };
        CHECK(st.MayStep(here, goal, 1000, 5));
        st.Stepped(here, goal, 1000);
        CHECK(!st.MayStep(here, goal, 31000, 5));
        CHECK(!st.MayStep(near5, goal, 31000, 5));
        CHECK(st.MayStep(here, goal, 31000, 0));
        CHECK(st.MayStep(off, goal, 31000, 5));
        CHECK(st.MayStep(here, other, 31000, 5));
        CHECK(st.MayStep(here, goal, 1000 + kAgainMs, 5));
    }

    // "again": within 10 yd and 10 minutes of the last give-up.
    {
        Stats s;
        Bot bot(5, s);
        CHECK(bot.Go(60000, 0));
        bot.stands.GaveUp(s, bot.ms);
        bot.goal.x = 700;
        bot.count = 0;
        bot.x += 5;
        CHECK(bot.Go(60000, 0));
        CHECK(s.again == 1);
        bot.stands.GaveUp(s, bot.ms);
        bot.count = 0;
        bot.x += 50;
        bot.Go(12000, 0);
        CHECK(s.again == 1);
        bot.count = 0;
        bot.x -= 50;
        bot.ms += kAgainMs;
        bot.Go(12000, 0);
        CHECK(s.again == 1 && s.stands == 4 && s.gaveUp == 2);
    }

    // The line, and that it clears the counters.
    {
        Stats s;
        s.stands = 7;
        s.longStands = 1;
        s.longestMs = 61500;
        s.gaveUp = 5;
        s.again = 2;
        CHECK(TakeLine(s, 300, 5) == "travel stands (300 s, TravelStandCountSec 5): stands 7, over 60 s 1, longest 61 s, gave up 5, again 2");
        CHECK(TakeLine(s, 301, 0) == "travel stands (301 s, TravelStandCountSec 0): stands 0, over 60 s 0, longest 0 s, gave up 0, again 0");
    }

    std::cout << "test_travel_stand: " << (s_failed ? "FAILED" : std::to_string(s_checks) + " checks passed") << "\n";
    return s_failed ? 1 : 0;
}
