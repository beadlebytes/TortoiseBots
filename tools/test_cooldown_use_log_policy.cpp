#include "../ai/playerbot/policy/combat/CooldownUseLogPolicy.h"

#include <cstdlib>
#include <cstring>
#include <iostream>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using ai::CooldownUseEvent;

int main()
{
    CHECK(!std::strcmp(CooldownUseEvent("kick"), "InterruptCast"));
    CHECK(!std::strcmp(CooldownUseEvent("shield bash"), "InterruptCast"));
    CHECK(!std::strcmp(CooldownUseEvent("counterspell"), "InterruptCast"));
    CHECK(!std::strcmp(CooldownUseEvent("shield wall"), "DefensiveCast"));
    CHECK(!std::strcmp(CooldownUseEvent("lay on hands"), "DefensiveCast"));
    CHECK(!std::strcmp(CooldownUseEvent("divine protection"), "DefensiveCast"));
    CHECK(!std::strcmp(CooldownUseEvent("redemption"), "RezCast"));
    CHECK(!std::strcmp(CooldownUseEvent("ancestral spirit"), "RezCast"));
    CHECK(!CooldownUseEvent("revive")); // a hunter's pet revive is no party resurrection
    // No row: a damage spell, a spammed shock, a different case, an empty name.
    CHECK(!CooldownUseEvent("frostbolt"));
    CHECK(!CooldownUseEvent("earth shock"));
    CHECK(!CooldownUseEvent("Kick"));
    CHECK(!CooldownUseEvent(""));
    std::cout << "test_cooldown_use_log_policy: ok\n";
    return 0;
}
