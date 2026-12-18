// `.bot run system <Lead> reset [plan]` (runtime/RunResetPolicy.h, planner Track T3): the refusals in order, the
// settle clock, the transit words and the one log line.
#include "../runtime/RunResetPolicy.h"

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

using namespace TortoiseBots::RunReset;

static Facts Ready()
{
    Facts f;
    f.bound = true;
    f.planKnown = true;
    f.entranceKnown = true;
    return f;
}

static void TestDecide()
{
    CHECK(Decide(Ready()) == Refusal::None);
    Facts f = Ready();
    f.bound = false;
    CHECK(Decide(f) == Refusal::NotBound);
    f = Ready();
    f.runRunning = true;
    CHECK(Decide(f) == Refusal::Running);
    f = Ready();
    f.runPaused = true;
    CHECK(Decide(f) == Refusal::Paused);
    f = Ready();
    f.anyMoving = true;
    CHECK(Decide(f) == Refusal::Moving);
    // A member between maps or offline (wow review): refused, after the moving check.
    f = Ready();
    f.memberAway = true;
    CHECK(Decide(f) == Refusal::MemberAway);
    CHECK(std::string(RefusalCode(Refusal::MemberAway)) == "member-away");
    f.anyMoving = true;
    CHECK(Decide(f) == Refusal::Moving);
    // The settle clock: under 30 s refused, at 30 s and with no transit ever seen allowed.
    f = Ready();
    f.sinceTransitMs = kSettleMs - 1;
    CHECK(Decide(f) == Refusal::Settling);
    CHECK(RefusalText(Refusal::Settling, kSettleMs - 1).find("try again in 1 s") != std::string::npos);
    CHECK(RefusalText(Refusal::Settling, 0).find("try again in 30 s") != std::string::npos);
    f.sinceTransitMs = kSettleMs;
    CHECK(Decide(f) == Refusal::None);
    f.sinceTransitMs = kNoTransit;
    CHECK(Decide(f) == Refusal::None);
    f = Ready();
    f.planKnown = false;
    CHECK(Decide(f) == Refusal::NoPlan);
    f = Ready();
    f.entranceKnown = false;
    CHECK(Decide(f) == Refusal::NoEntrance);
    // Safety first: a moving party is refused before the plan is even looked at.
    Facts busy;
    busy.bound = true;
    busy.anyMoving = true;
    CHECK(Decide(busy) == Refusal::Moving);
    CHECK(std::string(RefusalCode(Refusal::Settling)) == "settling");
}

static void TestTransitWords()
{
    CHECK(IsTransitNote("summon Bob: portal up"));
    CHECK(IsTransitNote("the lead bot is teleported to a safe point"));
    CHECK(IsTransitNote("regroup: waiting for 2"));
    CHECK(IsTransitNote("Ana revived"));
    CHECK(IsTransitNote("rescue due"));
    CHECK(!IsTransitNote("pull 3: Defias Pirate"));
    CHECK(IsTransitOrder("summon Bob"));
    CHECK(IsTransitOrder("ENTER near"));
    CHECK(!IsTransitOrder("follow"));
    CHECK(!IsTransitOrder("summoner"));
}

static void TestLine()
{
    Done d;
    d.members = 5;
    d.revived = 2;
    d.repaired = 5;
    d.restocked = 5;
    d.teleported = 5;
    d.botBinds = 5;
    d.groupBind = true;
    std::string const line = Line("Tanky", "deadmines", 0, -11208.0f, 1672.0f, 24.6f, d);
    CHECK(line == "party of Tanky (deadmines): 5 bots, revived 2, repaired 5, restocked 5, teleported 5/5 to the "
        "entrance (map 0 -11208.0 1672.0 24.6), instance binds removed: 5 bots, group yes; next: bind again, cmd enter "
        "near, start");
    d.teleported = 4;
    d.bindsKept = true;
    d.botBinds = 0;
    d.groupBind = false;
    CHECK(Line("Tanky", "deadmines", 0, 0, 0, 0, d).find("teleported 4/5") != std::string::npos);
    CHECK(Line("Tanky", "deadmines", 0, 1, 2, 3, d, true).find("to the staging point at= (map 0 1.0 2.0 3.0)") !=
        std::string::npos);
    CHECK(Line("Tanky", "deadmines", 0, 1, 2, 3, d).find("to the entrance (map 0 1.0 2.0 3.0)") != std::string::npos);
    CHECK(Line("Tanky", "deadmines", 0, 0, 0, 0, d).find("instance binds kept (a teleport was refused): reset again") !=
        std::string::npos);
}

static void TestArgs()
{
    Args a = ParseArgs("");
    CHECK(a.error.empty() && a.plan.empty() && !a.atSet);
    a = ParseArgs("deadmines");
    CHECK(a.error.empty() && a.plan == "deadmines" && !a.atSet);
    a = ParseArgs("deadmines at=0,-10508.5,1042,41.2");
    CHECK(a.error.empty() && a.plan == "deadmines" && a.atSet && a.map == 0);
    CHECK(std::fabs(a.x + 10508.5f) < 0.01f && std::fabs(a.y - 1042.0f) < 0.01f && std::fabs(a.z - 41.2f) < 0.01f);
    a = ParseArgs("  AT=0,-10508,1042,41   ");
    CHECK(a.error.empty() && a.plan.empty() && a.atSet);
    a = ParseArgs("at=0,-10508,1042,41 deadmines");
    CHECK(a.error.empty() && a.plan == "deadmines" && a.atSet);
    CHECK(!ParseArgs("at=0,-10508,1042").error.empty());
    CHECK(!ParseArgs("at=0,-10508,1042,41,5").error.empty());
    CHECK(!ParseArgs("at=0,-10508,x,41").error.empty());
    CHECK(!ParseArgs("at=0.5,-10508,1042,41").error.empty());
    CHECK(!ParseArgs("at=-1,-10508,1042,41").error.empty());
    CHECK(!ParseArgs("at=0,,1042,41").error.empty());
    CHECK(!ParseArgs("at=").error.empty());
    CHECK(!ParseArgs("at=0,1,2,3 at=0,1,2,3").error.empty());
    CHECK(!ParseArgs("deadmines wailing").error.empty());

    // The checks: map, range, distance from the Deadmines go-back spot.
    Args s = ParseArgs("at=0,-10508,1042,41");
    CHECK(AtRefusal(s, 0, -11208.7f, 1675.9f, 24.6f, true).empty()); // Sentinel Hill: ~945 yd
    CHECK(!AtRefusal(s, 1, -11208.7f, 1675.9f, 24.6f, true).empty());
    CHECK(!AtRefusal(s, 0, -11208.7f, 1675.9f, 24.6f, false).empty());
    Args far = ParseArgs("at=0,-8913,554,94"); // Stormwind: ~2400 yd
    CHECK(AtRefusal(far, 0, -11208.7f, 1675.9f, 24.6f, true).find("yd from the entrance") != std::string::npos);
    CHECK(AtRefusal(ParseArgs("deadmines"), 1, 0, 0, 0, false).empty()); // no at=: nothing to check
}

int main()
{
    TestArgs();
    TestDecide();
    TestTransitWords();
    TestLine();
    std::printf("test_run_reset_policy: ok (%d checks)\n", checks);
    return 0;
}
