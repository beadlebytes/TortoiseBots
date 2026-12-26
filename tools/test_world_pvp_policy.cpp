// Standalone test for the open-world PvP level-gap odds: never 5+ levels
// above the bot, 25 % at 4 apart or 5+ below, 50 % at 3, 75 % at 2,
// always closer, with the per-pair decision stable for about two minutes.
//
// Those are the odds with AiPlayerbot.WorldPvpOddsSameLevel unset. The second part
// tests the settings' curve and its one answer per meeting.
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra tools/test_world_pvp_policy.cpp -o /tmp/test_world_pvp_policy
//   /tmp/test_world_pvp_policy

#include "../runtime/WorldPvpPolicy.h"

#include <cstdio>
#include <cstdlib>
#include <random>

using namespace TortoiseBots;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

struct Slot
{
    std::uint32_t targetGuidLow = 0;
    std::uint32_t decidedAtSec = 0;
    bool accept = false;
    std::uint32_t lastSeenSec = 0;
};

static constexpr std::uint32_t KEEP = 600;

// One bot with 16 answers; `next` is what the next roll gives.
struct Bot
{
    Slot slots[16];
    int next = 0;
    int asked = 0;

    WorldPvpAnswer Ask(std::uint32_t target, std::uint32_t now, std::int32_t gap = 0, std::uint32_t odds = 60, bool chasing = false)
    {
        return WorldPvpAskMeeting(slots, 16, target, now, KEEP, gap, odds, chasing, [this] { ++asked; return next; });
    }
};

static void TestCurve()
{
    struct { std::int32_t gap; std::uint32_t odds; } const table[] = {
        {60, 0}, {6, 0}, {5, 0}, {4, 20}, {3, 30}, {2, 40}, {1, 50}, {0, 60},
        {-1, 50}, {-2, 40}, {-3, 30}, {-4, 20}, {-5, 10}, {-6, 5}, {-7, 5}, {-59, 5}};
    std::mt19937 rng(20261225);
    std::uniform_int_distribution<int> d100(0, 99);
    for (auto const& line : table)
    {
        std::uint32_t const odds = WorldPvpCurveOdds(line.gap, 60, 10, 5);
        CHECK(odds == line.odds);
        int yes = 0;
        for (int i = 0; i < 10000; ++i)
        {
            Bot bot;
            yes += WorldPvpAskMeeting(bot.slots, 16, 7, 5000, KEEP, line.gap, odds, false, [&] { return d100(rng); }).accept;
        }
        CHECK(std::abs(yes - int(line.odds) * 100) <= 200);
        if (line.odds == 0)
            CHECK(yes == 0);
    }

    // The floor is for lower targets only and never lifts "5 or more above".
    CHECK(WorldPvpCurveOdds(5, 100, 0, 100) == 0);
    CHECK(WorldPvpCurveOdds(4, 10, 10, 50) == 0);
    CHECK(WorldPvpCurveOdds(-4, 10, 10, 50) == 50);
    CHECK(WorldPvpCurveOdds(0, 0, 10, 5) == 0);
    CHECK(WorldPvpCurveOdds(0, 100, 10, 5) == 100);
    CHECK(WorldPvpCurveOdds(-59, 100, 100, 0) == 0);

    // Unset is off; 0 is a value.
    CHECK(WorldPvpOddsConfig().sameLevel.load() == -1);
    CHECK(WorldPvpClampSameLevel(-1) == -1 && WorldPvpClampSameLevel(-7) == -1);
    CHECK(WorldPvpClampSameLevel(0) == 0 && WorldPvpClampSameLevel(250) == 100);
    CHECK(WorldPvpClampPoints(-1) == 0 && WorldPvpClampPoints(101) == 100);
    CHECK(WorldPvpClampKeepMinutes(0) == 1 && WorldPvpClampKeepMinutes(10) == 10 && WorldPvpClampKeepMinutes(9999) == 1440);
}

static void TestMeeting()
{
    // A no holds for an hour in sight, whatever the next roll would give.
    Bot bot;
    bot.next = 99;
    WorldPvpAnswer const first = bot.Ask(7, 1000);
    CHECK(first.rolled && !first.accept && !first.dropped);
    bot.next = 0;
    std::uint32_t now = 1000;
    for (; now <= 1000 + 3600; now += 3)
    {
        WorldPvpAnswer const again = bot.Ask(7, now);
        CHECK(!again.rolled && !again.accept);
    }
    CHECK(bot.asked == 1);
    // Seen without being attackable (out of reach, no line of sight) keeps it too.
    for (; now <= 9000; now += 300)
        WorldPvpMeetingSeen(bot.slots, 16, 7, now, KEEP);
    std::uint32_t const last = bot.slots[0].lastSeenSec;
    CHECK(last > 8000);
    CHECK(!bot.Ask(7, last + KEEP - 1).rolled);
    // 10 minutes after the last sight it is a new meeting; seeing the target first does not bring the old one back.
    std::uint32_t const later = last + KEEP - 1 + KEEP;
    WorldPvpMeetingSeen(bot.slots, 16, 7, later, KEEP);
    WorldPvpAnswer const second = bot.Ask(7, later);
    CHECK(second.rolled && second.accept && !second.dropped);
    CHECK(bot.asked == 2);
    CHECK(bot.slots[1].targetGuidLow == 0); // the same slot again
    // A yes holds the same way, also at other odds.
    bot.next = 99;
    CHECK(!bot.Ask(7, later + 60, 0, 5).rolled);
    CHECK(bot.Ask(7, later + 60, 0, 5).accept);
    // Not even a yes attacks a target that is now 5 above.
    CHECK(!bot.Ask(7, later + 61, 5, 0).accept);
}

static void TestChase()
{
    // A running chase stays a yes with no answer stored, at any odds, and that is not a roll.
    Bot bot;
    bot.next = 99;
    WorldPvpAnswer const chase = bot.Ask(7, 1000, 0, 0, true);
    CHECK(chase.accept && !chase.rolled && bot.asked == 0);
    CHECK(bot.Ask(7, 1010).accept);
    CHECK(!bot.Ask(8, 1000, 5, 0, true).accept);
    // Odds 0: no roll and nothing stored.
    WorldPvpAnswer const never = bot.Ask(9, 1000, 0, 0);
    CHECK(!never.accept && !never.rolled && bot.slots[1].targetGuidLow == 0);
}

static void TestKill()
{
    // Yes, kill, peace over: a new roll, and only for the one killed.
    Bot bot;
    CHECK(bot.Ask(6, 1000).accept && bot.Ask(7, 1000).accept && bot.Ask(8, 1000).accept);
    CHECK(!bot.Ask(7, 1050).rolled);
    WorldPvpMeetingEnds(bot.slots, 16, 7);
    WorldPvpMeetingSeen(bot.slots, 16, 7, 1055, KEEP); // the corpse in sight brings nothing back
    bot.next = 99;
    WorldPvpAnswer const after = bot.Ask(7, 1200);
    CHECK(after.rolled && !after.accept && !after.dropped);
    CHECK(!bot.Ask(6, 1200).rolled && !bot.Ask(8, 1200).rolled);
    // A no ends too.
    WorldPvpMeetingEnds(bot.slots, 16, 7);
    bot.next = 0;
    CHECK(bot.Ask(7, 1300).accept);
    // A freed slot in front: a target rolled again after 10 minutes keeps its own, so it never stands there twice.
    WorldPvpMeetingEnds(bot.slots, 16, 6);
    CHECK(bot.Ask(8, 5000).rolled && bot.slots[0].targetGuidLow == 0 && bot.slots[2].lastSeenSec == 5000);
    // Nothing stored: nothing happens.
    WorldPvpMeetingEnds(bot.slots, 16, 99);
    WorldPvpMeetingEnds(bot.slots, 16, 0);
    CHECK(!bot.Ask(8, 5001).rolled);
}

static void TestDrops()
{
    Bot bot;
    for (std::uint32_t t = 1; t <= 16; ++t)
        CHECK(!bot.Ask(t, 1000 + t).dropped);
    // Target 1 was answered first but seen last: 2 is the one not seen for longest.
    WorldPvpMeetingSeen(bot.slots, 16, 1, 1100, KEEP);
    CHECK(bot.Ask(17, 1101).dropped);
    CHECK(!bot.Ask(1, 1102).rolled);
    CHECK(bot.Ask(2, 1103).rolled);
    // An answer that had run out is no loss.
    CHECK(!bot.Ask(50, 9000).dropped);
}

static void TestLine()
{
    WorldPvpMinute counts;
    WorldPvpOddsConfig conf;
    conf.sameLevel = 60;
    counts.rolls = 5;
    counts.yes = 3;
    counts.engaged = 2;
    counts.dropped = 1;
    CHECK(WorldPvpTakeLine(counts, conf) == "pvp minute rolls=5 yes=3 engaged=2 dropped=1 sameLevel=60 perLevel=10 floor=5 keepMin=10");
    CHECK(WorldPvpTakeLine(counts, conf).find("rolls=0 yes=0 engaged=0 dropped=0") != std::string::npos);
}

static void TestGrindPick()
{
    CHECK(!GrindSkipPlayers().load());
    // A list as the pick walks it: an enemy player (or its pet) first, a mob behind it. Returns the place picked.
    int asked = 0;
    auto const pick = [&asked](bool skip, bool battleGround, bool attacksBot = false)
    {
        bool const ofAPlayer[] = {true, false};
        for (int i = 0; i < 2; ++i)
            if (!GrindPassesOver(skip, battleGround, ofAPlayer[i], [&] { ++asked; return attacksBot; }))
                return i;
        return -1;
    };
    CHECK(pick(true, false) == 1);
    CHECK(asked == 1); // the player only, never the mob
    CHECK(pick(true, false, true) == 0);
    asked = 0;
    CHECK(pick(true, true) == 0);
    CHECK(pick(false, false) == 0);
    CHECK(pick(false, true) == 0);
    CHECK(asked == 0);
}

static void TestGuards()
{
    CHECK(PvpKeepFromGuardsYd().load() == 0);
    CHECK(PvpClampGuardsYd(80) == 80 && PvpClampGuardsYd(301) == 300);
    CHECK(PvpGuardsCountYd(0) == 80 && PvpGuardsCountYd(120) == 120);
    int asked = 0;
    // The bot and its target, so many yards from the nearest neutral guard's post.
    auto const refused = [&asked](std::uint32_t yd, float bot, float target, bool fightsBot = false)
    {
        auto const near1 = [&](float at) { ++asked; return at <= float(yd); };
        return PvpTooNearGuards(yd, [&] { return near1(bot); }, [&] { return near1(target); }, [&] { return fightsBot; });
    };
    CHECK(refused(80, 79, 200));
    CHECK(refused(80, 200, 79));
    CHECK(!refused(80, 81, 81));
    CHECK(!refused(80, 79, 79, true)); // it already fights the bot
    asked = 0;
    CHECK(!refused(0, 0, 0));
    CHECK(asked == 0);
}

static void TestStartsLine()
{
    PvpStartsMinute counts;
    counts.grindPlayers = 7;
    counts.guardsNear = 4;
    PvpStartsNoteHunter(counts, false, false, false);
    PvpStartsNoteHunter(counts, false, false, true);
    PvpStartsNoteHunter(counts, false, false, true);
    PvpStartsNoteHunter(counts, false, true, false);
    PvpStartsNoteHunter(counts, true, true, true); // attacked at a graveyard: no start of its own
    CHECK(PvpStartsTakeLine(counts, true, 80) == "pvp starts grindPlayers=7 guardsNear=4 hunters=4 huntersBack=1 huntersGrave=1 "
        "huntersGuard=2 skipPlayers=1 guardsYd=80");
    CHECK(PvpStartsTakeLine(counts, false, 0) == "pvp starts grindPlayers=0 guardsNear=0 hunters=0 huntersBack=0 huntersGrave=0 "
        "huntersGuard=0 skipPlayers=0 guardsYd=0");
}

int main()
{
    // AiPlayerbot.WorldPvpOddsSameLevel unset: the old numbers.
    // Never at 5 or more levels above the bot.
    CHECK(WorldPvpLevelGapOdds(5) == 0);
    CHECK(WorldPvpLevelGapOdds(6) == 0);
    CHECK(WorldPvpLevelGapOdds(60) == 0);

    // 4 apart (either way) or 5+ below: 25 %.
    CHECK(WorldPvpLevelGapOdds(4) == 25);
    CHECK(WorldPvpLevelGapOdds(-4) == 25);
    CHECK(WorldPvpLevelGapOdds(-5) == 25);
    CHECK(WorldPvpLevelGapOdds(-10) == 25);
    CHECK(WorldPvpLevelGapOdds(-59) == 25);

    // 3 apart: 50 %.
    CHECK(WorldPvpLevelGapOdds(3) == 50);
    CHECK(WorldPvpLevelGapOdds(-3) == 50);

    // 2 apart: 75 %.
    CHECK(WorldPvpLevelGapOdds(2) == 75);
    CHECK(WorldPvpLevelGapOdds(-2) == 75);

    // Closer: always.
    CHECK(WorldPvpLevelGapOdds(1) == 100);
    CHECK(WorldPvpLevelGapOdds(0) == 100);
    CHECK(WorldPvpLevelGapOdds(-1) == 100);

    // The decision for one pair stays stable for the window.
    CHECK(WorldPvpLevelGapStabilitySeconds() == 120);
    CHECK(WorldPvpLevelGapDecisionFresh(1000, 1000));
    CHECK(WorldPvpLevelGapDecisionFresh(1000, 1119));
    CHECK(!WorldPvpLevelGapDecisionFresh(1000, 1120));
    CHECK(!WorldPvpLevelGapDecisionFresh(1000, 5000));
    CHECK(WorldPvpLevelGapDecisionFresh(2000, 1000));

    TestCurve();
    TestMeeting();
    TestKill();
    TestChase();
    TestDrops();
    TestLine();
    TestGrindPick();
    TestGuards();
    TestStartsLine();

    std::printf("test_world_pvp_policy: %d checks passed\n", checks);
    return 0;
}
