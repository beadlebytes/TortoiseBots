// A bot whose last errand was the mailbox gets a new goal 9 yd away with no NPC: it must walk there. Runs the real
// ServiceTrip.h (over small stand-ins for the AI classes) and the arrival rule of MoveToTravelTargetAction.
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra tools/test_leftover_errand.cpp -o /tmp/test_leftover_errand && /tmp/test_leftover_errand

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <map>
#include <string>
#include <vector>

using int32 = std::int32_t;

template <class T>
struct FakeValue
{
    T value{};
    T Get() { return value; }
    void Set(T to) { value = to; }
    void Reset() { value = T{}; }
};

namespace ai
{
struct GuidPosition { int member = 0; };
struct AiObjectContext
{
    template <class T>
    FakeValue<T>* GetValue(std::string const& name, std::string const& qualifier = "")
    {
        static std::map<std::string, FakeValue<T>> values;
        return &values[name + "::" + qualifier];
    }
};
struct TravelTarget
{
    int32 entry = 0;
    int status = 3; // TRAVEL_STATUS_TRAVEL
    std::vector<std::string> conditions;
    GuidPosition group;
    void SetConditions(std::vector<std::string> to) { conditions = to; }
    void SetGroupCopy(GuidPosition to) { group = to; }
    void SetForced(bool) {}
};
struct TravelMgr { void SetNullTravelTarget(TravelTarget*) {} };
}
struct PlayerbotAI
{
    ai::AiObjectContext context;
    ai::AiObjectContext* GetAiObjectContext() { return &context; }
    void ClearActionClock() {}
    void RequestTurnWake() {}
};
namespace MaNGOS { template <class T> struct Singleton { static T& Instance() { static T one; return one; } }; }
struct FakeConfig { std::string GetStringDefault(char const*, char const* fallback) { return fallback; } } sConfig;

#include "../ai/playerbot/TravelRepickPolicy.h"
#include "../ai/playerbot/policy/travel/ServiceTripPolicy.h"
#include "../runtime/ServiceTrip.h"

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

namespace
{
std::string Purpose(PlayerbotAI& bot)
{
    return bot.GetAiObjectContext()->GetValue<std::string>("manual string", "future travel purpose")->Get();
}

// The bot as its last own trip left it: on the way to a mailbox, with a flight plan.
void AfterMail(PlayerbotAI& bot, ai::TravelTarget& target)
{
    bot.GetAiObjectContext()->GetValue<std::string>("manual string", "future travel purpose")->Set("2048");
    bot.GetAiObjectContext()->GetValue<int32>("manual int", "flight from node")->Set(2);
    bot.GetAiObjectContext()->GetValue<int32>("manual int", "flight to node")->Set(6);
    target = ai::TravelTarget();
    target.conditions = {"should get mail"};
    target.group.member = 7;
}

// The part of the travel move that ended the walk (CheckServiceArrival, entry 0): 4 is TRAVEL_STATUS_WORK.
void Turn(PlayerbotAI& bot, ai::TravelTarget& target, float yards)
{
    if (ai::ServiceTripAtPoint(Purpose(bot), target.entry, true, yards))
        target.status = 4;
}
}

int main()
{
    PlayerbotAI bot;
    ai::TravelTarget target;

    AfterMail(bot, target);
    Turn(bot, target, 9.0f);
    CHECK(target.status == 4); // the fault: nothing dropped, the walk is over before its first step

    AfterMail(bot, target);
    TortoiseBots::ServiceTrip::DropErrand(&bot, &target); // the walk test
    Turn(bot, target, 9.0f);
    CHECK(target.status == 3);
    CHECK(target.conditions.empty() && target.group.member == 0);
    CHECK(bot.GetAiObjectContext()->GetValue<int32>("manual int", "flight from node")->Get() == 2); // TravelWalkTestCleanStart's

    AfterMail(bot, target);
    TortoiseBots::ServiceTrip::DropOld(&bot, &target); // the director
    Turn(bot, target, 9.0f);
    CHECK(target.status == 3);
    CHECK(target.conditions.empty() && target.group.member == 0);
    CHECK(bot.GetAiObjectContext()->GetValue<int32>("manual int", "flight from node")->Get() == 0);
    CHECK(bot.GetAiObjectContext()->GetValue<int32>("manual int", "flight to node")->Get() == 0);
    std::cout << "  [PASS] a new goal 9 yd away is walked to after a mail trip\n";

    // An errand of its own to a point still ends in counter range.
    CHECK(ai::ServiceTripAtPoint("order vendor", 0, true, 10.0f));
    CHECK(!ai::ServiceTripAtPoint("order vendor", 0, true, 10.1f));
    CHECK(!ai::ServiceTripAtPoint("order vendor", 0, false, 1.0f));
    CHECK(!ai::ServiceTripAtPoint("order vendor", 5, true, 1.0f)); // an NPC: looked up by its spawn
    CHECK(!ai::ServiceTripAtPoint("quest", 0, true, 1.0f));
    std::cout << "  [PASS] real errands arrive as before\n";

    // A dropped walk to a point is nobody's errand and must not close the quest errand (the empty key).
    CHECK(!ai::DropParksPurpose("", true));
    CHECK(ai::DropParksPurpose("", false)); // a quest trip whose purpose a reset wiped
    CHECK(ai::DropParksPurpose("order vendor", true));
    CHECK(ai::DropParksPurpose("2048", false));
    std::cout << "  [PASS] a dropped walk to a point parks no errand\n";
    std::cout << "leftover errand: OK\n";
    return 0;
}
