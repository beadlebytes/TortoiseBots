// Standalone test for the area triggers a bot may not use and the travel route lines (AiPlayerbot.TravelTriggerCheck).
// Build: cl /std:c++17 /EHsc /I. tools/test_travel_trigger.cpp

#include "../ai/playerbot/policy/travel/TravelTriggerPolicy.h"

#include <iostream>
#include <string>
#include <vector>

using namespace ai::TravelTrigger;

static int s_checks = 0, s_failed = 0;
#define CHECK(c) do { ++s_checks; if (!(c)) { ++s_failed; std::cout << "FAILED line " << __LINE__ << ": " #c "\n"; } } while (0)

struct FakeMap { std::uint32_t id; };

struct Trigger
{
    std::uint32_t id, mapId, condition;
    bool round; // no box: 0,0,0
};

struct FakeBot
{
    std::uint32_t mapId;
    FakeMap* map;
    bool meets; // has the item or the quest
};

// ai::AskAreaTrigger with the core's calls faked.
struct World
{
    int asked = 0, lookups = 0;

    Answer AskAs(std::uint32_t setting, Trigger const& t, FakeBot const& bot)
    {
        return Ask(setting, t.mapId == bot.mapId, t.condition,
            [&]() -> FakeMap* { ++lookups; return t.round ? nullptr : bot.map; },
            [&]() { return bot.map; },
            [&](FakeMap*) { ++asked; return bot.meets; });
    }
};

// The check as it was written before the setting.
static bool OldRefuses(Trigger const& t, FakeBot const& bot)
{
    if (t.mapId != bot.mapId)
        return false;
    FakeMap* map = t.round ? nullptr : bot.map;
    return map && t.condition && !bot.meets;
}

static PlanNote Made(std::uint32_t from, std::vector<Link> stubs = {}, bool refused = false)
{
    PlanNote note;
    note.made = true;
    note.fromNode = from;
    note.stubs = std::move(stubs);
    note.refused = refused;
    return note;
}

int main()
{
    // The five round triggers with their conditions, on map 0 and on map 1, round and with a box, with and without the item.
    std::uint32_t const triggers[5][2] = { { 1103, 36 }, { 1104, 36 }, { 3529, 7848 }, { 2848, 16309 }, { 5017, 30003 } };
    for (auto const& row : triggers)
        for (std::uint32_t mapId = 0; mapId < 2; ++mapId)
            for (bool round : { true, false })
                for (bool meets : { true, false })
                {
                    FakeMap map{ mapId };
                    Trigger const t{ row[0], mapId, row[1], round };
                    FakeBot const bot{ mapId, &map, meets };
                    World w;
                    Answer const off = w.AskAs(0, t, bot);
                    CHECK(off.refused == OldRefuses(t, bot));
                    CHECK(off.refused == (!round && !meets));
                    CHECK(off.forbidden == !meets); // the count is right with the setting off too
                    Answer const on = w.AskAs(1, t, bot);
                    CHECK(on.refused == !meets);
                    CHECK(on.forbidden == !meets);

                    // From the other continent the trigger is not asked, with either setting.
                    FakeMap other{ 1 - mapId };
                    FakeBot const away{ 1 - mapId, &other, meets };
                    for (std::uint32_t setting : { 0u, 1u })
                    {
                        Answer const far_ = w.AskAs(setting, t, away);
                        CHECK(!far_.refused && !far_.forbidden);
                    }
                }

    // No condition: usable, never asked; 0 keeps the old map lookup, 1 has none.
    {
        FakeMap map{ 0 };
        FakeBot const bot{ 0, &map, false };
        World w;
        CHECK(!w.AskAs(0, { 1, 0, 0, false }, bot).refused && w.lookups == 1);
        CHECK(!w.AskAs(1, { 1, 0, 0, false }, bot).refused && w.lookups == 1);
        CHECK(w.asked == 0);
        // One question, not two, when both maps are the same.
        w.AskAs(0, { 1, 0, 36, false }, bot);
        CHECK(w.asked == 1);
        // A bot between maps is not refused.
        FakeBot const nowhere{ 0, nullptr, false };
        CHECK(!w.AskAs(1, { 1103, 0, 36, true }, nowhere).refused && !w.AskAs(1, { 1103, 0, 36, true }, nowhere).forbidden);
    }

    // A stub link: more than 20 yd short, or on another map.
    CHECK(!IsStub(true, 20.0f, 0, 0));
    CHECK(IsStub(true, 20.1f, 0, 0));
    CHECK(IsStub(true, 12.0f, 12.0f, 12.0f));
    CHECK(IsStub(false, 0, 0, 0));

    // The line: all 0, then counts, the five links used most, and cleared by reading.
    {
        Stats s;
        CHECK(TakeLine(s, 300, 0) == "travel routes (300 s, TravelTriggerCheck 0): plans 0, over a stub link 0, bots 0, top -, "
            "over a trigger on the bot's map it may not use 0, refused by the check 0");
        CountPlan(s, 1, Made(5), false);
        CountPlan(s, 1, Made(5, { { 5, 6 }, { 8, 9 } }), true);
        CountPlan(s, 1, Made(5, { { 5, 6 } }), false);
        CountPlan(s, 2, Made(5, { { 5, 6 }, { 1, 2 }, { 2, 3 }, { 3, 4 }, { 4, 5 } }, true), false);
        CHECK(TakeLine(s, 301, 1) == "travel routes (301 s, TravelTriggerCheck 1): plans 4, over a stub link 3, bots 2, "
            "top 5-6 x3 1-2 x1 2-3 x1 3-4 x1 4-5 x1, over a trigger on the bot's map it may not use 1, refused by the check 1");
        CHECK(TakeLine(s, 300, 1) == "travel routes (300 s, TravelTriggerCheck 1): plans 0, over a stub link 0, bots 0, top -, "
            "over a trigger on the bot's map it may not use 0, refused by the check 0");
    }

    // What is left of a route.
    {
        std::vector<Point> const route{ { 0, 0, 0, 0 }, { 0, 100, 0, 0 }, { 0, 200, 0, 0 } };
        CHECK(RouteLeft(route, { 0, 0, 0, 0 }, { 0, 200, 0, 0 }) == 200.0f);
        CHECK(RouteLeft(route, { 0, 100, 10, 0 }, { 0, 200, 0, 0 }) == 110.0f);
        CHECK(RouteLeft(route, { 0, 200, 0, 0 }, { 0, 200, 50, 0 }) == 50.0f);  // it ends short of the target
        CHECK(RouteLeft(route, { 0, 200, 0, 0 }, { 1, 200, 50, 0 }) == 0.0f);   // the target is on another map
        CHECK(RouteLeft(route, { 1, 0, 0, 0 }, { 0, 200, 0, 0 }) == -1.0f);
        CHECK(RouteLeft({}, { 0, 0, 0, 0 }, { 0, 200, 0, 0 }) == -1.0f);
        // Through a trigger: the way between its two ends is not walked.
        std::vector<Point> const pad{ { 0, 0, 0, 0 }, { 0, 10, 0, 0, true }, { 0, 5010, 0, 0, true }, { 0, 5020, 0, 0 } };
        CHECK(RouteLeft(pad, { 0, 0, 0, 0 }, { 0, 5020, 0, 0 }) == 20.0f);
        std::vector<Point> const boat{ { 0, 0, 0, 0 }, { 0, 10, 0, 0 }, { 1, 9000, 0, 0 }, { 1, 9030, 0, 0 } };
        CHECK(RouteLeft(boat, { 0, 0, 0, 0 }, { 1, 9030, 0, 0 }) == 40.0f);
    }

    // The third plan for one target gets a line, then one a minute; another target or a long pause starts again.
    {
        Replans r;
        int asked = 0;
        auto const normal = [&asked]() { ++asked; return false; };
        auto const test = []() { return true; };
        Point const a{ 0, 10, 10, 0 }, b{ 0, 400, 10, 0 };
        std::uint32_t ms = 4294960000u; // the clock runs over on the way
        Replans::Due due = r.Plan(a, 11, ms, normal);
        CHECK(!due.line && due.plan == 1 && due.lastFrom == 0);
        due = r.Plan(a, 12, ms += 5000, normal);
        CHECK(!due.line && due.plan == 2 && due.lastFrom == 11);
        due = r.Plan(a, 13, ms += 5000, normal);
        CHECK(due.line && due.plan == 3 && due.lastFrom == 12);
        due = r.Plan(a, 12, ms += 59999, normal);
        CHECK(!due.line && due.plan == 4 && due.lastFrom == 13);
        due = r.Plan(a, 13, ms += 1, normal);
        CHECK(due.line && due.plan == 5 && due.lastFrom == 12);
        due = r.Plan(b, 20, ms += 5000, normal);
        CHECK(!due.line && due.plan == 1 && due.lastFrom == 0);
        r.Plan(b, 21, ms += 100, normal);
        due = r.Plan(b, 22, ms += 100, normal); // one line a minute per bot, not per target
        CHECK(!due.line && due.plan == 3);
        due = r.Plan(b, 23, ms += 600000, normal);
        CHECK(!due.line && due.plan == 1);
        due = r.Plan({ 1, 400, 10, 0 }, 23, ms += 100, normal);
        CHECK(due.plan == 1);
        CHECK(asked == 1); // at a second plan only, and not when this minute had its line

        Replans w; // a bot of the walk test: from the second plan on, still one line a minute
        CHECK(!w.Plan(a, 11, ms, test).line);
        due = w.Plan(a, 12, ms += 5000, test);
        CHECK(due.line && due.plan == 2 && due.lastFrom == 11);
        CHECK(!w.Plan(a, 13, ms += 5000, test).line);
        CHECK(w.Plan(a, 13, ms += 60000, test).line);
    }

    std::cout << "test_travel_trigger: " << (s_failed ? "FAILED" : std::to_string(s_checks) + " checks passed") << "\n";
    return s_failed ? 1 : 0;
}
