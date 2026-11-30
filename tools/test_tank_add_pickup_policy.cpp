#include "../ai/playerbot/MainTankPolicy.h"
#include "../ai/playerbot/TankAddPickupPolicy.h"

#include <cstdlib>
#include <iostream>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using ai::MainTankSticksToCurrent;
using ai::OffTankPeelsToAdds;
using ai::TankHoldsCurrentTarget;
using ai::TankLooseAddBetter;
using ai::TankSwitchesToTankTarget;

int main()
{
    std::cout << "Starting TortoiseBots tank add-pickup tests...\n";

    // (1) Holding follows the donor multi-tank rule: own mob is held, and —
    // anyone but the explicit main tank — so is a mob on another tank.
    {
        // Own mob: held, whoever the tank is.
        CHECK(TankHoldsCurrentTarget(true, false, false));
        CHECK(TankHoldsCurrentTarget(true, false, true));
        // Off-tank parked on the main tank's skull: still holding it.
        CHECK(TankHoldsCurrentTarget(false, true, false));
        // Explicit main tank: only its own mob counts.
        CHECK(!TankHoldsCurrentTarget(false, true, true));
        // Loose add on a healer: nobody holds it.
        CHECK(!TankHoldsCurrentTarget(false, false, false));
        CHECK(!TankHoldsCurrentTarget(false, false, true));
        std::cout << "  [PASS] off-tank on the MT skull counts as holding, MT needs its own mob\n";
    }

    // (2) The assist gate: a loose add is taken even while the tank's current
    // mob stands on somebody else; a candidate another tank holds keeps the
    // donor hold rule; a held mob at LowHealth is finished first.
    {
        // The healer's caster while the current mob is on a damage dealer: the
        // tank holds nothing it would give up, so it goes at once. This is the
        // case that waited for the melee pack to die.
        CHECK(TankSwitchesToTankTarget(false, false, 100.0f, 50.0f));
        CHECK(TankSwitchesToTankTarget(false, false, 10.0f, 50.0f));
        // A candidate another tank holds: leave it while holding nothing.
        CHECK(!TankSwitchesToTankTarget(false, true, 100.0f, 50.0f));
        CHECK(!TankSwitchesToTankTarget(false, true, 10.0f, 50.0f));
        // Holding the current mob: a loose add or another tank's mob can be
        // entered while the current one is healthy...
        CHECK(TankSwitchesToTankTarget(true, false, 100.0f, 50.0f));
        CHECK(TankSwitchesToTankTarget(true, false, 51.0f, 50.0f));
        CHECK(TankSwitchesToTankTarget(true, true, 100.0f, 50.0f));
        // ...but a held current mob at or below LowHealth is finished first.
        CHECK(!TankSwitchesToTankTarget(true, false, 50.0f, 50.0f));
        CHECK(!TankSwitchesToTankTarget(true, false, 10.0f, 50.0f));
        CHECK(!TankSwitchesToTankTarget(true, true, 10.0f, 50.0f));
        std::cout << "  [PASS] loose add taken without a hold, low held mob finished first\n";
    }

    // (2b) Loose-add order: the healer's attacker outranks a nearer add on a
    // damage dealer; distance only breaks ties within the same rank.
    {
        // A caster at 25 yd on the healer beats a loose mob at 4 yd on a DPS.
        CHECK(TankLooseAddBetter(true, 25.0f, false, 4.0f));
        CHECK(!TankLooseAddBetter(false, 4.0f, true, 25.0f));
        // Two mobs on the healer: the nearer one.
        CHECK(TankLooseAddBetter(true, 8.0f, true, 20.0f));
        CHECK(!TankLooseAddBetter(true, 20.0f, true, 8.0f));
        // Two mobs on non-healers: the nearer one.
        CHECK(TankLooseAddBetter(false, 3.0f, false, 12.0f));
        CHECK(!TankLooseAddBetter(false, 12.0f, false, 3.0f));
        std::cout << "  [PASS] healer's attacker first among loose adds\n";
    }

    // (3) Explicit main tank pins to its mob only with 2+ tanks; anyone else
    // peels. Explicit-only: no raid Main Tank flag, no pin, no split.
    {
        // Lone tank (or solo): normal tournament, no stick, no split.
        CHECK(!MainTankSticksToCurrent(true, 1));
        CHECK(!MainTankSticksToCurrent(true, 0));
        CHECK(!OffTankPeelsToAdds(true, 1));
        CHECK(!OffTankPeelsToAdds(true, 0));
        // Off-tank in a 2-tank group: peels to loose adds, never sticks.
        CHECK(!MainTankSticksToCurrent(false, 2));
        CHECK(OffTankPeelsToAdds(false, 2));
        CHECK(OffTankPeelsToAdds(false, 3));
        // Explicit main tank with an off-tank beside it: sticks, never peels.
        CHECK(MainTankSticksToCurrent(true, 2));
        CHECK(MainTankSticksToCurrent(true, 3));
        CHECK(!OffTankPeelsToAdds(true, 2));
        CHECK(!OffTankPeelsToAdds(true, 3));
        std::cout << "  [PASS] explicit MT sticks, off-tanks peel, lone tank unchanged\n";
    }

    std::cout << "All tank add-pickup checks PASSED!\n";
    return 0;
}
