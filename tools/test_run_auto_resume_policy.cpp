// Auto-resume of known-safe run pauses (runtime/RunAutoResumePolicy.h, AiPlayerbot.DungeonRunAutoResume): the
// planner's pick of 2026-12-18 from the analyst's pause list (R92, R100).
#include "../runtime/RunAutoResumePolicy.h"

#include <cstdio>
#include <cstdlib>

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

using namespace TortoiseBots::RunAutoResume;

// The example lines of pause-reasons-2026-12-18.md.
static char const* const kLeadUnavailable =
    "cmd move -110.6 -653.5 7.8 refused: lead-unavailable: The lead bot is dead, on a taxi or teleporting.";
static char const* const kOpenUnavailable =
    "cmd open entry:17154@-243.0,-578.6,51.1 Faelan refused: unavailable: That bot is dead, on a taxi or teleporting.";
static char const* const kLootUnavailable = "loot failed: unavailable: The bot died, left the map or is teleporting. "
    "(item 5397 missing: .bot run skip leaves out the steps that need it)";
static char const* const kLootCast = "loot failed: failed: The opening cast failed (spell check 61). (item 5397 missing: "
    ".bot run skip leaves out the steps that need it)";
static char const* const kOpenNoChange = "open failed: failed: The object showed no change after the bot used it.";

static void TestClassify()
{
    CHECK(Classify(kLeadUnavailable) == Kind::BotUnavailable);
    CHECK(Classify(kOpenUnavailable) == Kind::BotUnavailable);
    CHECK(Classify(kLootUnavailable) == Kind::BotUnavailable);
    // R105: the open order's form of the same refusal.
    CHECK(Classify("open failed: unavailable: The bot died, left the map or is teleporting.") == Kind::BotUnavailable);
    CHECK(Classify("cmd loot entry:17155@-106.4,-617.3,13.8 Firemane 5397 refused: unavailable: That bot is dead, on a "
        "taxi or teleporting. (item 5397 missing)") == Kind::BotUnavailable);
    CHECK(Classify(kLootCast) == Kind::RetryOnce);
    // Planner 2026-12-18: a pull's gather resumes once gathered; a regroup's stays manual (below).
    CHECK(Classify("the party did not gather within 30 s (a bot is 54.1 yd from the lead bot)") == Kind::Gather);
    CHECK(Classify("the party did not gather within 30 s before a direct step (a bot is 40.0 yd from the lead bot)") ==
        Kind::Gather);
    CHECK(Classify(kOpenNoChange) == Kind::RetryOnce);
    // Stays paused: a signal for a person or the plan.
    for (char const* note : {
             "the lead bot is stuck 32.2 yd from -73.0 -404.0 56.3 (lead in water: no)",
             "regroup: the party did not gather within 60 s (a bot is 50.3 yd from the lead bot)",
             "pack not cleared: 634 0xf13 of this pack is 56.6 yd out and did not come within 60 s",
             "the lead bot is not on the plan's map (36)",
             "boss 61961 is alive by his spot, 19.5 yd from the lead bot, and 2 pulls drew no fight with him"})
        CHECK(Classify(note) == Kind::None);
}

static Facts Paused(std::size_t step, char const* note, bool ready)
{
    Facts f;
    f.paused = true;
    f.step = step;
    f.note = note;
    f.partyReady = ready;
    return f;
}

static void TestBotUnavailableWaitsForTheParty()
{
    State s;
    std::string why;
    CHECK(Tick(s, Paused(10, kLeadUnavailable, false), 1000, why) == Act::None);
    CHECK(Tick(s, Paused(10, kLeadUnavailable, false), 1000, why) == Act::None);
    CHECK(Tick(s, Paused(10, kLeadUnavailable, true), 1000, why) == Act::Resume);
    CHECK(why.find("every bot is up and on the plan's map after 3 s") != std::string::npos);
    CHECK(s.resumes == 1);
    // Decided: no second act while it stays paused (the glue's resume ends it).
    CHECK(Tick(s, Paused(10, kLeadUnavailable, true), 1000, why) == Act::None);

    // Never up within 90 s: given up once, then quiet.
    State late;
    for (std::uint32_t t = 0; t + 1000 < kWaitBotMs; t += 1000)
        CHECK(Tick(late, Paused(10, kLootUnavailable, false), 1000, why) == Act::None);
    CHECK(Tick(late, Paused(10, kLootUnavailable, false), 1000, why) == Act::GiveUp);
    CHECK(why.find("within 90 s") != std::string::npos && late.resumes == 0);
    CHECK(Tick(late, Paused(10, kLootUnavailable, true), 1000, why) == Act::None);
}

// Planner 2026-12-18: a gather pause resumes only once every bot is gathered, read live; never on the clock alone.
static void TestGatherResumesOnlyWhenGathered()
{
    char const* const note = "the party did not gather within 30 s (a bot is 54.1 yd from the lead bot)";
    State s;
    std::string why;
    Facts away = Paused(26, note, true);
    away.partyGathered = false;
    away.farBot = "Alyria";
    away.farYd = 54.1f;
    for (int i = 0; i < 60; ++i)
        CHECK(Tick(s, away, 1000, why) == Act::None);
    // In range but a bot teleporting (partyReady false): still no resume.
    Facts porting = away;
    porting.partyReady = false;
    porting.partyGathered = false;
    porting.farYd = 12.0f;
    CHECK(Tick(s, porting, 1000, why) == Act::None);
    Facts in = away;
    in.partyGathered = true;
    in.farYd = 12.3f;
    CHECK(Tick(s, in, 1000, why) == Act::Resume);
    CHECK(why == "gathered: Alyria 12.3 yd" && s.resumes == 1);
    CHECK(ResumedTag(s.kind, why) == "gathered: Alyria 12.3 yd");
    CHECK(ResumedTag(Kind::BotUnavailable, why) == "a bot was dead, on a taxi or teleporting");

    // The marker: pending while the wait runs, gone once decided.
    {
        State m;
        CHECK(Marker(m).empty());
        Tick(m, away, 1000, why);
        CHECK(Pending(m) && Marker(m) == "auto resume pending (gather, 89s left)");
        Tick(m, in, 1000, why);
        CHECK(!Pending(m) && Marker(m).empty());
        State n;
        Tick(n, Paused(4, "the lead bot is stuck 32.2 yd from -73.0 -404.0 56.3", true), 1000, why);
        CHECK(!Pending(n) && Marker(n).empty());
    }
    // Never gathered within 90 s: given up once, the run stays paused.
    State late;
    for (std::uint32_t t = 0; t + 1000 < kWaitBotMs; t += 1000)
        CHECK(Tick(late, away, 1000, why) == Act::None);
    CHECK(Tick(late, away, 1000, why) == Act::GiveUp);
    CHECK(why.find("not gathered within 90 s") != std::string::npos && late.resumes == 0);
    CHECK(Tick(late, in, 1000, why) == Act::None);

    // Past the wait with the rescue on and the bot summonable: summoned, and counted.
    State sum;
    Facts awaySum = away;
    awaySum.summonOn = true;
    awaySum.farSummonable = true;
    for (std::uint32_t t = 0; t + 1000 < kWaitBotMs; t += 1000)
        CHECK(Tick(sum, awaySum, 1000, why) == Act::None);
    CHECK(Tick(sum, awaySum, 1000, why) == Act::Summon);
    CHECK(why == "summoned Alyria from 54.1 yd" && sum.resumes == 1);
    CHECK(ResumedTag(sum.kind, why) == "summoned Alyria from 54.1 yd");
    // The rescue on but the bot in combat (or off the map): stays paused, and says why.
    State fight;
    Facts awayFight = awaySum;
    awayFight.farSummonable = false;
    for (std::uint32_t t = 0; t + 1000 < kWaitBotMs; t += 1000)
        Tick(fight, awayFight, 1000, why);
    CHECK(Tick(fight, awayFight, 1000, why) == Act::GiveUp);
    CHECK(why.find("could not be summoned") != std::string::npos && fight.resumes == 0);
    // A summon refused by the glue gives its count back.
    ResumeRefused(sum);
    CHECK(sum.resumes == 0);

    // Counts toward the two a run.
    State two;
    two.resumes = kMaxPerRun;
    CHECK(Tick(two, in, 1000, why) == Act::GiveUp);
}

static void TestRetryOnceAStep()
{
    State s;
    std::string why;
    CHECK(Tick(s, Paused(195, kLootCast, true), kRetryMs - 1, why) == Act::None);
    CHECK(Tick(s, Paused(195, kLootCast, true), 1, why) == Act::Resume);
    CHECK(s.retriedStep == 195 && s.resumes == 1);
    // Running again, then the same failure on the same step: stays paused, said once.
    Facts running;
    CHECK(Tick(s, running, 1000, why) == Act::None);
    CHECK(Tick(s, Paused(195, kLootCast, true), 1000, why) == Act::GiveUp);
    CHECK(why.find("failed again after its one retry at step 196") != std::string::npos);
    CHECK(Tick(s, Paused(195, kLootCast, true), 60000, why) == Act::None);
    CHECK(s.resumes == 1);
}

static void TestAtMostTwoARun()
{
    State s;
    std::string why;
    Facts running;
    CHECK(Tick(s, Paused(10, kLeadUnavailable, true), 1000, why) == Act::Resume);
    CHECK(Tick(s, running, 1000, why) == Act::None);
    CHECK(Tick(s, Paused(20, kOpenNoChange, true), kRetryMs, why) == Act::Resume);
    CHECK(Tick(s, running, 1000, why) == Act::None);
    CHECK(s.resumes == kMaxPerRun);
    CHECK(Tick(s, Paused(30, kLeadUnavailable, true), 1000, why) == Act::GiveUp);
    CHECK(why.find("had its 2 auto resumes") != std::string::npos);
    CHECK(Tick(s, Paused(30, kLeadUnavailable, true), 1000, why) == Act::None);
}

static void TestNotOursAndRefused()
{
    State s;
    std::string why;
    CHECK(Tick(s, Paused(17, "the lead bot is stuck 32.2 yd from -73.0 -404.0 56.3", true), 600000, why) == Act::None);
    CHECK(s.resumes == 0);
    // A new pause on the same step with another note is watched afresh.
    CHECK(Tick(s, Paused(17, kLeadUnavailable, true), 1000, why) == Act::Resume);
    // The glue's resume refused (ResumeChecked): it does not count.
    ResumeRefused(s);
    CHECK(s.resumes == 0);
    State r;
    CHECK(Tick(r, Paused(195, kLootCast, true), kRetryMs, why) == Act::Resume);
    ResumeRefused(r);
    CHECK(r.resumes == 0 && r.retriedStep == kNoStep);
}

int main()
{
    TestClassify();
    TestBotUnavailableWaitsForTheParty();
    TestGatherResumesOnlyWhenGathered();
    TestRetryOnceAStep();
    TestAtMostTwoARun();
    TestNotOursAndRefused();
    std::printf("test_run_auto_resume_policy: ok (%d checks)\n", checks);
    return 0;
}
