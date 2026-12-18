#include "../runtime/MapNoAssert.h"

#include <cstdlib>
#include <iostream>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

// Stand-ins for two core object types: FindMap() gives the map or null, as WorldObject's does.
struct FakeMap {};
struct FakePlayer { FakeMap* map = nullptr; FakeMap* FindMap() const { return map; } };
struct FakeUnit { FakeMap* map = nullptr; FakeMap* FindMap() const { return map; } };

int main()
{
    FakeMap deadmines, stormwind;
    FakePlayer bot, lead;
    FakeUnit mob;
    // An object in no map (mid-teleport) is on no one's map: not even on another mapless object's.
    CHECK(!SameMapNoAssert(&bot, &lead));
    bot.map = &deadmines;
    CHECK(!SameMapNoAssert(&bot, &lead));
    CHECK(!SameMapNoAssert(&lead, &bot));
    lead.map = &stormwind;
    CHECK(!SameMapNoAssert(&bot, &lead));
    lead.map = &deadmines;
    CHECK(SameMapNoAssert(&bot, &lead));
    // Mixed types, and null pointers.
    mob.map = &deadmines;
    CHECK(SameMapNoAssert(&mob, &bot));
    CHECK(!SameMapNoAssert(static_cast<FakePlayer*>(nullptr), &bot));
    CHECK(!SameMapNoAssert(&bot, static_cast<FakeUnit*>(nullptr)));
    std::cout << "test_map_no_assert: ok\n";
    return 0;
}
