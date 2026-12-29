// AiPlayerbot.RpgSkipHoldSec: which holds are too long, and how often the line comes.
//   cl /EHsc /std:c++17 /I. tools\test_hold_object.cpp
#include "../ai/playerbot/policy/rpg/HoldObjectPolicy.h"

#include <cstdio>

static int fails = 0, checks = 0;
#define CHECK(c) do { ++checks; if (!(c)) { ++fails; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

using namespace ai::HoldObject;

int main()
{
    CHECK(LimitSec() == 0); // off until the conf says otherwise
    CHECK(ClampSec(0) == 0 && ClampSec(60) == 60 && ClampSec(4000000000u) == 3600);
    // The placed objects of turtle_world that hold their user, at 60 s: only the console (300 s).
    CHECK(TooLong({ 24935, 300000 }, 60));
    CHECK(!TooLong({ 24170, 18000 }, 60)); // Whipweed
    CHECK(!TooLong({ 22800, 9000 }, 60));
    CHECK(!TooLong({ 10017, 10000 }, 60)); // the Punisher
    CHECK(!TooLong({ 15252, 2000 }, 60));  // Keg Trap
    // Exactly the limit counts, no end counts, no spell and 0 = off never.
    CHECK(TooLong({ 1, 60000 }, 60) && !TooLong({ 1, 59999 }, 60));
    CHECK(TooLong({ 1, -1 }, 60) && TooLong({ 1, -1 }, 3600));
    CHECK(!TooLong({ 1, 0 }, 60) && !TooLong({ 0, 300000 }, 60) && !TooLong({ 0, -1 }, 60));
    CHECK(!TooLong({ 24935, 300000 }, 0) && !TooLong({ 1, -1 }, 0));
    // The object's own spell and its trap's: the longer one, no end above all.
    CHECK(Longer({ 1, 5000 }, { 2, 6000 }).spell == 2 && Longer({ 1, 7000 }, { 2, 6000 }).spell == 1);
    CHECK(Longer({ 1, -1 }, { 2, 6000 }).spell == 1 && Longer({ 1, 5000 }, { 2, -1 }).spell == 2);
    CHECK(Longer({ 0, 0 }, { 2, 0 }).spell == 2 && Longer({ 1, 0 }, { 0, 0 }).spell == 1 && Longer({}, {}).spell == 0);
    CHECK(Seconds(300000) == 300 && Seconds(-1) == -1 && Seconds(0) == 0);
    // One line a minute for an entry and a place, over the clock's wrap too.
    {
        LineGate gate;
        CHECK(gate.Due(180524, From::Choose, 1000));
        CHECK(!gate.Due(180524, From::Choose, 1000) && !gate.Due(180524, From::Choose, 60999));
        CHECK(gate.Due(180524, From::Use, 2000));     // a frequent "choose" does not hide it
        CHECK(gate.Due(180525, From::Choose, 2000));
        CHECK(gate.Due(180524, From::Choose, 61000));
        CHECK(!gate.Due(180524, From::Choose, 62000));
        CHECK(gate.Due(1, From::Use, 0xFFFFFFFFu - 9999u));
        CHECK(!gate.Due(1, From::Use, 5000) && gate.Due(1, From::Use, 50000));
    }
    CHECK(std::string(Name(From::Choose)) == "choose" && std::string(Name(From::Trigger)) == "trigger");
    CHECK(std::string(Name(From::Use)) == "use" && std::string(Name(From::Count)) == "?");
    CHECK(std::string(Name(From::Loot)) == "loot");
    CHECK(std::string(Name(From::Cast)) == "cast" && std::string(Name(From::Item)) == "item");
    // The "used" line: at the limit, or at 60 s with the setting off.
    CHECK(ReportSec(0) == 60 && ReportSec(30) == 30 && ReportSec(600) == 600);
    CHECK(TooLong({ 24935, 300000 }, ReportSec(0)) && !TooLong({ 24170, 18000 }, ReportSec(0)));
    std::printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
