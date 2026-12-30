// Standalone policy test for the city lifts: a bot below Freewind Post or
// Thunder Bluff with a destination on top takes the nearest lift up, a bot in
// Undercity with a destination outside goes up, the way back goes down,
// everything else walks; the car schedule follows the client animation.
// Mirrors ai/playerbot/policy/travel/MesaLiftPolicy.h; no server headers needed.
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra tools/test_mesa_lift_policy.cpp -o /tmp/test_mesa_lift_policy && /tmp/test_mesa_lift_policy

#include "../ai/playerbot/policy/travel/MesaLiftPolicy.h"

#include <string>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>

namespace
{
int failures = 0;
#define CHECK(cond) do { \
    if (!(cond)) { \
        std::cerr << "FAIL line " << __LINE__ << ": " #cond "\n"; \
        ++failures; \
    } \
} while (0)

bool Named(ai::MesaLiftPick const& pick, char const* name)
{
    return pick.lift && std::strcmp(pick.lift->name, name) == 0;
}
} // namespace

using ai::MesaLiftDir;

// Every trip tested through this must give the same lift with the old borders and the new ones.
static ai::MesaLiftPick MesaLiftFor(uint32_t bm, float bx, float by, float bz, uint32_t bzone,
    uint32_t gm, float gx, float gy, float gz, uint32_t gzone)
{
    ai::MesaLiftPick const before = ai::MesaLiftFor(bm, bx, by, bz, bzone, gm, gx, gy, gz, gzone, false);
    ai::MesaLiftPick const after = ai::MesaLiftFor(bm, bx, by, bz, bzone, gm, gx, gy, gz, gzone, true);
    CHECK(before.dir == after.dir && before.lift == after.lift);
    return after;
}

int main()
{
    // Foot of Freewind (the #1478 stuck spot) -> trade vendor on top: up.
    ai::MesaLiftPick p = MesaLiftFor(1, -5356.7f, -2487.1f, -45.9f, 0, 1, -5441.9f, -2432.0f, 89.6f, 0);
    CHECK(p.dir == MesaLiftDir::Up && Named(p, "Freewind Post"));
    // Anywhere in the needles -> Freewind flight master: up the lift.
    CHECK(MesaLiftFor(1, -5600.0f, -2700.0f, -50.0f, 0, 1, -5407.1f, -2419.6f, 89.7f, 0).dir == MesaLiftDir::Up);
    CHECK(MesaLiftFor(1, -5900.0f, -3900.0f, -58.0f, 0, 1, -5407.1f, -2419.6f, 89.7f, 0).dir == MesaLiftDir::Up);
    // Freewind top -> needles floor: down.
    p = MesaLiftFor(1, -5441.9f, -2432.0f, 89.6f, 0, 1, -5409.9f, -2532.2f, -48.1f, 0);
    CHECK(p.dir == MesaLiftDir::Down && Named(p, "Freewind Post"));
    // On top to on top, below to below: walk.
    CHECK(MesaLiftFor(1, -5441.9f, -2432.0f, 89.6f, 0, 1, -5407.1f, -2419.6f, 89.7f, 0).dir == MesaLiftDir::None);
    CHECK(MesaLiftFor(1, -5409.9f, -2532.2f, -48.1f, 0, 1, -5900.0f, -3900.0f, -58.0f, 0).dir == MesaLiftDir::None);

    // Mulgore west of Thunder Bluff -> city centre: up the west lift.
    p = MesaLiftFor(1, -1345.9f, 259.2f, 2.8f, 0, 1, -1277.9f, 138.5f, 131.9f, 0);
    CHECK(p.dir == MesaLiftDir::Up && Named(p, "Thunder Bluff west"));
    // From the south-east (Bloodhoof road side) -> Elder Rise-side NPC: east lift.
    p = MesaLiftFor(1, -983.0f, -75.0f, 20.4f, 0, 1, -1090.2f, -15.4f, 140.7f, 0);
    CHECK(p.dir == MesaLiftDir::Up && Named(p, "Thunder Bluff east"));
    // City -> Bloodhoof Village: down.
    CHECK(MesaLiftFor(1, -1277.9f, 138.5f, 131.9f, 0, 1, -2350.0f, -350.0f, -9.0f, 0).dir == MesaLiftDir::Down);
    // The lower lift station itself counts as below.
    CHECK(MesaLiftFor(1, -1330.2f, 193.4f, 60.2f, 0, 1, -1277.9f, 138.5f, 131.9f, 0).dir == MesaLiftDir::Up);

    // Every car: the lower level is outside a mesa top / inside an
    // underground city, the upper one the other way round; the cars of a
    // lift serve the same two levels and stop at both.
    for (ai::Mesa const& mesa : ai::kMesas)
        for (int i = 0; i < mesa.liftCount; ++i)
        {
            ai::MesaLift const& lift = mesa.lifts[i];
            for (int c = 0; c < lift.carCount; ++c)
            {
                ai::LiftCar const& car = lift.cars[c];
                for (bool const on : { false, true })
                    CHECK(ai::InMesa(mesa, mesa.mapId, car.x, car.y, ai::LiftLevelZ(car, false), on) == mesa.underground);
                for (bool const on : { false, true })
                    CHECK(ai::InMesa(mesa, mesa.mapId, car.x, car.y, ai::LiftLevelZ(car, true), on) != mesa.underground);
                CHECK(car.keys[car.keyCount - 1].dz == 0.0f && car.keys[0].dz == 0.0f);
                for (bool top : { false, true })
                {
                    uint32_t moving = 0;
                    while (ai::LiftParkedLeft(car, moving, top))
                        moving += 100;
                    uint32_t const wait = ai::LiftUntilParked(car, moving, top);
                    CHECK(wait > 0 && wait < ai::LiftPeriod(car));
                    CHECK(ai::LiftParkedLeft(car, moving + wait + 10, top) >= 3000);
                }
                CHECK(std::fabs(ai::LiftLevelZ(car, true) - ai::LiftLevelZ(lift.cars[0], true)) < 1.0f);
                CHECK(std::fabs(ai::LiftLevelZ(car, false) - ai::LiftLevelZ(lift.cars[0], false)) < 1.0f);
            }
        }

    // Thunder Bluff west: the up car (4171) parks below at 0-5 s, rides up,
    // parks on top at 15-20 s; the down car mirrors it.
    ai::LiftCar const& upCar = ai::kThunderBluffLifts[0].cars[1];
    ai::LiftCar const& downCar = ai::kThunderBluffLifts[0].cars[0];
    CHECK(ai::LiftParkedLeft(upCar, 60000 + 1000, false) == 4000);
    CHECK(ai::LiftParkedLeft(upCar, 60000 + 1000, true) == 0);
    CHECK(ai::LiftParkedLeft(upCar, 60000 + 16000, true) == 4000);
    CHECK(ai::LiftParkedLeft(upCar, 60000 + 10000, true) == 0 && ai::LiftParkedLeft(upCar, 60000 + 10000, false) == 0);
    CHECK(ai::LiftUntilParked(upCar, 60000 + 6000, true) == 9000);
    CHECK(ai::LiftUntilParked(upCar, 60000 + 21000, false) == 9000);
    CHECK(ai::LiftUntilParked(upCar, 60000 + 2000, false) == 0);
    CHECK(std::fabs(ai::LiftCarOffset(upCar, 17000) - 61.5f) < 0.01f);
    CHECK(std::fabs(ai::LiftCarOffset(upCar, 2000)) < 0.01f);
    float const mid = ai::LiftCarOffset(upCar, 10567 + (13100 - 10567) / 2);
    CHECK(mid > 32.55f && mid < 53.47f);
    CHECK(ai::LiftParkedLeft(downCar, 16000, false) == 4000);
    // The nearest shaft: next to the 4171 shaft, next to the 4170 shaft.
    CHECK(ai::NearestLiftCar(ai::kThunderBluffLifts[0], -1310.0f, 183.0f) == 1);
    CHECK(ai::NearestLiftCar(ai::kThunderBluffLifts[0], -1284.0f, 192.0f) == 0);

    // Undercity west (20655): below from 15.2 s over the cycle end to 3.5 s,
    // on top 7-11.8 s; north (20649) starts mid-shaft.
    ai::LiftCar const& ucWest = ai::kUndercityLifts[2].cars[0];
    CHECK(ai::LiftParkedLeft(ucWest, 16000, false) == 667 + 3500);
    CHECK(ai::LiftParkedLeft(ucWest, 1000, false) == 2500);
    CHECK(ai::LiftParkedLeft(ucWest, 8000, true) == 3833);
    CHECK(ai::LiftUntilParked(ucWest, 4000, true) == 3000);
    CHECK(ai::LiftUntilParked(ucWest, 12000, false) == 3167);
    ai::LiftCar const& ucNorth = ai::kUndercityLifts[0].cars[0];
    CHECK(ai::LiftParkedLeft(ucNorth, 0, false) == 0 && ai::LiftParkedLeft(ucNorth, 0, true) == 0);
    CHECK(ai::LiftUntilParked(ucNorth, 0, false) == 1833);
    CHECK(std::fabs(ai::LiftLevelZ(ucNorth, false) + 40.79f) < 0.05f && std::fabs(ai::LiftLevelZ(ucNorth, true) - 55.72f) < 0.05f);

    // Undercity: throne room -> auctioneer below goes down, the auction
    // house -> Brill or another map goes up, inside to inside walks.
    CHECK(MesaLiftFor(0, 1567.2f, 240.6f, 57.6f, 0, 0, 1542.4f, 255.2f, -56.8f, 0).dir == MesaLiftDir::Down);
    CHECK(MesaLiftFor(0, 1609.7f, 187.2f, -56.8f, 0, 0, 2260.0f, 290.0f, 34.0f, 0).dir == MesaLiftDir::Up);
    CHECK(MesaLiftFor(0, 1609.7f, 187.2f, -56.8f, 0, 1, 1600.0f, -4400.0f, 10.0f, 0).dir == MesaLiftDir::Up);
    CHECK(MesaLiftFor(0, 1609.7f, 187.2f, -56.8f, 0, 0, 1542.4f, 255.2f, -56.8f, 0).dir == MesaLiftDir::None);
    CHECK(MesaLiftFor(0, 1567.2f, 240.6f, 57.6f, 0, 0, 2260.0f, 290.0f, 34.0f, 0).dir == MesaLiftDir::None);
    // Brill to the city: to the lift as well.
    CHECK(MesaLiftFor(0, 2260.0f, 290.0f, 34.0f, 0, 0, 1542.4f, 255.2f, -56.8f, 0).dir == MesaLiftDir::Down);
    // A city corner (live: a bot went up for a goal at 1780 44 -61): walk.
    CHECK(MesaLiftFor(0, 1609.7f, 187.2f, -56.8f, 0, 0, 1780.0f, 44.0f, -61.0f, 0).dir == MesaLiftDir::None);
    // The ruins courtyard outside the throne room: down.
    CHECK(MesaLiftFor(0, 1700.0f, 240.0f, 62.0f, 0, 0, 1542.4f, 255.2f, -56.8f, 0).dir == MesaLiftDir::Down);

    // The Great Lift: Barrens -> needles floor or Freewind goes down it,
    // needles floor -> Barrens goes up it, Freewind top -> Barrens takes the
    // Freewind lift first, Barrens -> Barrens walks.
    p = MesaLiftFor(1, -4400.0f, -1900.0f, 92.0f, ai::kBarrensZone, 1, -5409.9f, -2532.2f, -48.1f, ai::kThousandNeedlesZone);
    CHECK(p.dir == MesaLiftDir::Down && Named(p, "Great Lift"));
    p = MesaLiftFor(1, -4400.0f, -1900.0f, 92.0f, ai::kBarrensZone, 1, -5441.9f, -2432.0f, 89.6f, ai::kThousandNeedlesZone);
    CHECK(p.dir == MesaLiftDir::Down && Named(p, "Great Lift"));
    p = MesaLiftFor(1, -4800.0f, -1950.0f, -40.0f, ai::kThousandNeedlesZone, 1, -2000.0f, -2600.0f, 92.0f, ai::kBarrensZone);
    CHECK(p.dir == MesaLiftDir::Up && Named(p, "Great Lift"));
    p = MesaLiftFor(1, -5441.9f, -2432.0f, 89.6f, ai::kThousandNeedlesZone, 1, -2000.0f, -2600.0f, 92.0f, ai::kBarrensZone);
    CHECK(p.dir == MesaLiftDir::Down && Named(p, "Freewind Post"));
    CHECK(MesaLiftFor(1, -4400.0f, -1900.0f, 92.0f, ai::kBarrensZone, 1, -2000.0f, -2600.0f, 92.0f, ai::kBarrensZone).dir == MesaLiftDir::None);
    // On the top station, which may count as the needles: still down.
    p = MesaLiftFor(1, -4660.0f, -1820.0f, 85.4f, ai::kThousandNeedlesZone, 1, -5409.9f, -2532.2f, -48.1f, ai::kThousandNeedlesZone);
    CHECK(p.dir == MesaLiftDir::Down && Named(p, "Great Lift"));
    // Freewind top -> needles floor: the Freewind lift, not the Great Lift.
    p = MesaLiftFor(1, -5441.9f, -2432.0f, 89.6f, ai::kThousandNeedlesZone, 1, -5409.9f, -2532.2f, -48.1f, ai::kThousandNeedlesZone);
    CHECK(p.dir == MesaLiftDir::Down && Named(p, "Freewind Post"));
    for (ai::LiftCar const& car : ai::kGreatLiftCars)
    {
        CHECK(std::fabs(ai::LiftLevelZ(car, true) - 85.41f) < 0.3f);
        CHECK(std::fabs(ai::LiftLevelZ(car, false) + 44.0f) < 0.3f);
    }

    // Other map with the same coordinates: never.
    CHECK(MesaLiftFor(0, -5356.7f, -2487.1f, -45.9f, 0, 0, -5441.9f, -2432.0f, 89.6f, 0).dir == MesaLiftDir::None);
    // Cross-map goal from the Freewind top: down (leave the mesa first).
    CHECK(MesaLiftFor(1, -5441.9f, -2432.0f, 89.6f, 0, 0, 1600.0f, 200.0f, -50.0f, 0).dir == MesaLiftDir::Down);

    // A ride cut short away from the car is forgotten, never ended by a move back to the car.
    CHECK(ai::LiftRideEndPlacesOnCar(true, -5399.19f, -2504.62f, -5399.19f, -2504.62f));
    CHECK(ai::LiftRideEndPlacesOnCar(true, -5395.0f, -2500.0f, -5399.19f, -2504.62f));
    CHECK(!ai::LiftRideEndPlacesOnCar(true, 4519.7f, 410.5f, -5399.19f, -2504.62f));
    CHECK(!ai::LiftRideEndPlacesOnCar(true, -5420.0f, -2504.62f, -5399.19f, -2504.62f));
    CHECK(!ai::LiftRideEndPlacesOnCar(false, -5399.19f, -2504.62f, -5399.19f, -2504.62f));

    // Borders with AiPlayerbot.MesaLiftTops: { place, down the lift at 0, at 1 }, to the ground below.
    {
        struct { float x, y, z; bool before, after; } const bluff[] = {
            { -1057.5f, -288.5f, 159.1f, false, true },   // Kym Wildmane, Elder Rise
            { -1006.0f, -295.0f, 159.0f, false, true },   // the spawn farthest out on Elder Rise
            { -1475.0f, -81.0f, 161.0f, true, true },     // Holt Thunderhorn, Hunter Rise: farthest from the new centre
            { -1277.9f, 138.5f, 131.9f, true, true },
            { -1574.0f, 97.0f, 100.0f, false, false },    // the nearest Mulgore spawn above z 85
            { -1400.0f, 400.0f, 100.0f, false, false },   // the Mulgore hill
            { -1057.5f, -288.5f, 20.0f, false, false },   // the ground under Elder Rise
        };
        for (auto const& at : bluff)
            for (bool const on : { false, true })
                CHECK((ai::MesaLiftFor(1, at.x, at.y, at.z, 0, 1, -2350.0f, -350.0f, -9.0f, 0, on).dir ==
                    MesaLiftDir::Down) == (on ? at.after : at.before));
        // The city's floor reaches 408 yd from the new centre, the next floor above z 85 starts at 484.
        CHECK(ai::InMesa(ai::kMesas[1], 1, -1110.0f, -450.0f, 160.0f, true));
        CHECK(!ai::InMesa(ai::kMesas[1], 1, -1110.0f, -510.0f, 160.0f, true));
        // From the city to Elder Rise: down the lift before, on foot now.
        CHECK(ai::MesaLiftFor(1, -1277.9f, 138.5f, 131.9f, 0, 1, -1057.5f, -288.5f, 159.1f, 0, false).dir == MesaLiftDir::Down);
        CHECK(ai::MesaLiftFor(1, -1277.9f, 138.5f, 131.9f, 0, 1, -1057.5f, -288.5f, 159.1f, 0, true).dir == MesaLiftDir::None);

        struct { float x, y, z; bool after; } const needles[] = {
            { -4617.0f, -1852.0f, 86.0f, true },    // Brave Moonhorn, top station
            { -4665.4f, -1827.7f, 85.4f, true },    // on the cars
            { -4670.8f, -1849.6f, 85.4f, true },
            { -4659.0f, -1828.8f, 85.5f, true },    // at the doors
            { -4664.7f, -1851.8f, 85.7f, true },
            { -4636.0f, -1922.0f, 84.0f, true },    // the station's ends
            { -4589.0f, -1766.0f, 88.0f, true },
            { -4745.0f, -1877.0f, 87.0f, false },   // its floor nearest the lift
            { -4904.7f, -1970.1f, 86.9f, false },   // Darkcloud Pinnacle
            { -4760.0f, -1877.0f, 90.0f, false },   // its bandit nearest the lift
            { -4840.0f, -1757.0f, 66.0f, false },   // where bots got stuck
            { -4684.0f, -1714.0f, 92.0f, false },   // the wind serpent camp
            { -4700.0f, -1740.0f, 90.0f, false },
        };
        for (auto const& at : needles)
            for (bool const on : { false, true })
                CHECK((ai::MesaLiftFor(1, at.x, at.y, at.z, ai::kThousandNeedlesZone, 1, -5000.0f, -2300.0f, -53.0f,
                    ai::kThousandNeedlesZone, on).dir == MesaLiftDir::Down) == (!on || at.after));
    }

    // Goals on the Great Lift's own top station (Brave Moonhorn), which lies in the bottom zone.
    {
        auto const toMoonhorn = [](float x, float y, float z, uint32_t zone, bool on)
        { return ai::MesaLiftFor(1, x, y, z, zone, 1, -4617.0f, -1852.0f, 86.0f, ai::kThousandNeedlesZone, on).dir; };
        CHECK(toMoonhorn(-4400.0f, -1900.0f, 92.0f, ai::kBarrensZone, false) == MesaLiftDir::Down);
        CHECK(toMoonhorn(-4400.0f, -1900.0f, 92.0f, ai::kBarrensZone, true) == MesaLiftDir::None);
        CHECK(toMoonhorn(-4659.0f, -1828.8f, 85.5f, ai::kThousandNeedlesZone, false) == MesaLiftDir::Down);
        CHECK(toMoonhorn(-4659.0f, -1828.8f, 85.5f, ai::kThousandNeedlesZone, true) == MesaLiftDir::None);
        CHECK(toMoonhorn(-4800.0f, -1950.0f, -40.0f, ai::kThousandNeedlesZone, false) == MesaLiftDir::None);
        CHECK(toMoonhorn(-4800.0f, -1950.0f, -40.0f, ai::kThousandNeedlesZone, true) == MesaLiftDir::Up);
        CHECK(toMoonhorn(-4904.7f, -1970.1f, 86.9f, ai::kThousandNeedlesZone, true) == MesaLiftDir::None);
        // The foot of the lift lies in the same circle, 130 yd lower: that is down.
        CHECK(ai::MesaLiftFor(1, -4400.0f, -1900.0f, 92.0f, ai::kBarrensZone, 1, -4667.1f, -1821.4f, -43.9f,
            ai::kThousandNeedlesZone, true).dir == MesaLiftDir::Down);
        // From the Barrens to Darkcloud Pinnacle: down, then on foot.
        CHECK(ai::MesaLiftFor(1, -4400.0f, -1900.0f, 92.0f, ai::kBarrensZone, 1, -4904.7f, -1970.1f, 86.9f,
            ai::kThousandNeedlesZone, true).dir == MesaLiftDir::Down);
    }

    // Every top has a door, straight in front of its car; every car has at most one per level.
    for (ai::MesaLift const* lift : { &ai::kUndercityLifts[0], &ai::kUndercityLifts[1], &ai::kUndercityLifts[2],
             &ai::kFreewindLifts[0], &ai::kThunderBluffLifts[0], &ai::kThunderBluffLifts[1], &ai::kGreatLift[0] })
        for (int c = 0; c < lift->carCount; ++c)
        {
            ai::LiftCar const& car = lift->cars[c];
            ai::LiftDoor const* const door = ai::LiftDoorFor(car, true);
            CHECK(door && door->boards && door->car == &car && std::strcmp(door->lift, lift->name) == 0);
            bool const undercity = std::strncmp(lift->name, "Undercity", 9) == 0;
            CHECK(door && (door->set == ai::LiftDoorSet::Undercity) == undercity && door->leads == undercity);
            CHECK(door && door->mapId == (undercity ? 0u : 1u));
            ai::LiftDoor const* const bottom = ai::LiftDoorFor(car, false);
            CHECK((bottom == nullptr) == undercity);
            // Thunder Bluff: a pit under the car, so bots board from the door there too.
            CHECK(!bottom || bottom->boards == (lift->cars == ai::kTbWestCars || lift->cars == ai::kTbEastCars));
            for (bool const top : { false, true })
                CHECK(std::count_if(std::begin(ai::kLiftDoors), std::end(ai::kLiftDoors),
                    [&](ai::LiftDoor const& d) { return d.car == &car && d.top == top; }) <= 1);
        }
    // Which side of its car each door is on (degrees, 0 = +x, 90 = +y), as measured on the walking map.
    {
        int const bearings[] = { 269, 91, 1, 134, 124, 350, 340, 287, 275, 163, 154, 255, 10, 105, 215, 45, 215, 280, 35 };
        CHECK(std::size(bearings) == std::size(ai::kLiftDoors));
        for (size_t i = 0; i < std::size(bearings); ++i)
        {
            ai::LiftDoor const& door = ai::kLiftDoors[i];
            float const rad = float(bearings[i]) * 3.14159265f / 180.0f;
            float const gap = std::hypot(door.x - door.car->x, door.y - door.car->y);
            CHECK(std::hypot(door.car->x + gap * std::cos(rad) - door.x, door.car->y + gap * std::sin(rad) - door.y) < 0.2f);
        }
    }
    // Freewind Post and the Great Lift share their entries, not their doors.
    CHECK(ai::kFreewindCars[0].entry == ai::kGreatLiftCars[0].entry);
    CHECK(ai::LiftDoorFor(ai::kFreewindCars[0], true) != ai::LiftDoorFor(ai::kGreatLiftCars[0], true));

    for (ai::LiftDoor const& door : ai::kLiftDoors)
    {
        ai::LiftCar const& car = *door.car;
        float const levelZ = ai::LiftLevelZ(car, door.top);
        float const otherZ = ai::LiftLevelZ(car, !door.top);
        float const gap = std::hypot(door.x - car.x, door.y - car.y);
        bool const undercity = door.set == ai::LiftDoorSet::Undercity;
        CHECK(undercity ? gap > door.shaftYd && gap < 15.0f : std::fabs(gap - 6.5f) < 0.1f);
        // Nobody at the door is over the shaft.
        CHECK(gap - door.atDoorYd > door.shaftYd);
        CHECK(std::fabs(door.z - levelZ) < 1.0f);
        auto const placeAt = [&](float part, float z)
        { return ai::LiftDoorPlaceOf(door, door.x + (car.x - door.x) * part, door.y + (car.y - door.y) * part, z); };
        CHECK(placeAt(0.0f, door.z) == ai::LiftDoorPlace::AtDoor);
        CHECK(placeAt(0.35f, door.z) == ai::LiftDoorPlace::InGap);
        CHECK(placeAt(0.7f, door.z) == ai::LiftDoorPlace::InGap);
        CHECK(placeAt(1.0f, levelZ) == ai::LiftDoorPlace::OnCar);
        CHECK(placeAt(1.3f, levelZ) == ai::LiftDoorPlace::InGap);      // far side of the shaft
        CHECK(placeAt(-0.5f, door.z) == ai::LiftDoorPlace::Elsewhere); // the hall behind the door
        CHECK(placeAt(1.0f, otherZ) == ai::LiftDoorPlace::Elsewhere);  // the station at the other level
        CHECK(ai::OverLiftShaft(door, car.x, car.y, levelZ));
        CHECK(!ai::OverLiftShaft(door, door.x, door.y, door.z));
        CHECK(!ai::OverLiftShaft(door, car.x, car.y, otherZ));
        // Off to the side of the way a bot stands on ordinary floor; on it, it is on its way.
        float const ux = (car.x - door.x) / gap, uy = (car.y - door.y) / gap;
        auto const placeOff = [&](float out, float side)
        { return ai::LiftDoorPlaceOf(door, door.x + ux * out - uy * side, door.y + uy * out + ux * side, door.z); };
        float const half = undercity ? 3.0f : 1.5f, reach = undercity ? 4.0f : 1.5f;
        float const between = (reach + gap - door.shaftYd) / 2.0f + 0.3f;
        for (float const hand : { -1.0f, 1.0f })
        {
            CHECK(placeOff(between, hand * (half - 0.1f)) == ai::LiftDoorPlace::InGap);
            CHECK(placeOff(0.0f, hand * (reach - 0.1f)) == ai::LiftDoorPlace::AtDoor);
            CHECK(placeOff(0.0f, hand * (reach + 0.1f)) != ai::LiftDoorPlace::AtDoor);
            CHECK(placeOff(between, hand * 5.0f) != ai::LiftDoorPlace::InGap);
        }
        // How far from the car nobody can stand: the nearest floor is at 8.16, 4.3 and 3.4 yd.
        float const shaft = undercity ? 8.1f : door.top ? 4.2f : 3.3f;
        CHECK(ai::OverLiftShaft(door, car.x + shaft - 0.05f, car.y, levelZ));
        CHECK(!ai::OverLiftShaft(door, car.x + shaft + 0.05f, car.y, levelZ));
        CHECK(ai::OverLiftShaft(door, car.x, car.y, levelZ - 1.0f));
        // Under the car, where bots go to it over the floor 4 yd down or lower, nobody is sent to the door.
        CHECK(ai::OverLiftShaft(door, car.x, car.y, levelZ - 4.0f) == door.boards);
        // The other cars of the same lift are out of the way.
        for (ai::LiftDoor const& other : ai::kLiftDoors)
            CHECK(&other == &door || other.mapId != door.mapId || !ai::OverLiftShaft(other, door.x, door.y, door.z));
        // The stop is long enough to cross at run speed (7 yd/s) from the far edge of the door and board.
        uint32_t const walkMs = uint32_t((gap + (undercity ? 0.0f : door.atDoorYd)) / 7.0f * 1000.0f) + ai::kLiftWalkPadMs;
        uint32_t longest = 0;
        for (uint32_t now = 0; now < 40000; now += 50)
            longest = std::max(longest, ai::LiftParkedLeft(car, now, door.top));
        CHECK(longest >= walkMs + ai::kLiftBoardSpareMs + 500);
    }

    using Place = ai::LiftDoorPlace;
    using Step = ai::LiftDoorStep;
    CHECK(ai::NextLiftDoorStep(Place::Elsewhere, 4000, 0, 0, false, true) == Step::Route);
    CHECK(ai::NextLiftDoorStep(Place::AtDoor, 4000, 0, 2300, false, true) == Step::Cross);
    CHECK(ai::NextLiftDoorStep(Place::AtDoor, 3300, 0, 2300, false, true) == Step::Cross);
    CHECK(ai::NextLiftDoorStep(Place::AtDoor, 3299, 0, 2300, false, true) == Step::Wait);
    CHECK(ai::NextLiftDoorStep(Place::AtDoor, 0, 667, 2300, false, true) == Step::Wait);
    CHECK(ai::NextLiftDoorStep(Place::AtDoor, 0, 666, 2300, false, true) == Step::Cross);
    CHECK(ai::NextLiftDoorStep(Place::InGap, 2000, 0, 900, false, true) == Step::Cross);
    CHECK(ai::NextLiftDoorStep(Place::InGap, 1000, 0, 900, false, true) == Step::BackToDoor);
    CHECK(ai::NextLiftDoorStep(Place::InGap, 0, 9000, 900, false, true) == Step::BackToDoor);
    CHECK(ai::NextLiftDoorStep(Place::OnCar, 1, 0, 0, false, true) == Step::Board);
    CHECK(ai::NextLiftDoorStep(Place::OnCar, 0, 9000, 0, false, true) == Step::BackToDoor);

    CHECK(ai::NextLiftDoorStep(Place::OnCar, 0, 9000, 0, true, true) == Step::Board);
    // Having caught a stop only counts on the car.
    CHECK(ai::NextLiftDoorStep(Place::InGap, 0, 9000, 900, true, true) == Step::BackToDoor);
    CHECK(ai::NextLiftDoorStep(Place::AtDoor, 0, 9000, 2300, true, true) == Step::Wait);
    CHECK(ai::NextLiftDoorStep(Place::Elsewhere, 4000, 0, 0, true, true) == Step::Route);

    // Without a lead nobody sets out before the car has stopped.
    CHECK(ai::NextLiftDoorStep(Place::AtDoor, 0, 1, 2300, false, false) == Step::Wait);
    CHECK(ai::NextLiftDoorStep(Place::InGap, 0, 1, 900, false, false) == Step::BackToDoor);
    CHECK(ai::NextLiftDoorStep(Place::AtDoor, 3300, 0, 2300, false, false) == Step::Cross);
    CHECK(ai::NextLiftDoorStep(Place::OnCar, 0, 9000, 0, true, false) == Step::Board);

    // A crossing started whenever the rule allows it ends on a parked car with time to board, on foot
    // and mounted (14 yd/s), at every door bots board from.
    CHECK(ai::LiftCrossLeadMs(0) == 0 && ai::LiftCrossLeadMs(300) == 0);
    for (ai::LiftDoor const& door : ai::kLiftDoors)
        for (float const speed : { 7.0f, 14.0f })
        {
            if (!door.boards)
                continue;
            ai::LiftCar const& car = *door.car;
            uint32_t const walkMs = uint32_t(std::hypot(door.x - car.x, door.y - car.y) / speed * 1000.0f) + ai::kLiftWalkPadMs;
            uint32_t const period = ai::LiftPeriod(car);
            uint32_t starts = 0;
            for (uint32_t ms = period; ms < 2 * period; ms += 10)
            {
                uint32_t const parked = ai::LiftParkedLeft(car, ms, door.top);
                if (ai::NextLiftDoorStep(Place::AtDoor, parked, ai::LiftUntilParked(car, ms, door.top), walkMs, false, door.leads) != Step::Cross)
                    continue;
                ++starts;
                CHECK(door.leads || parked > 0);
                CHECK(ai::LiftParkedLeft(car, ms + walkMs - ai::kLiftWalkPadMs, door.top) > 0);
                CHECK(ai::LiftParkedLeft(car, ms + walkMs, door.top) >= 990);
                // The late turn: the bot boards whether the car is still there, under way, or at the other level.
                ai::LiftCrossing const crossing{ &car, ms, ms + walkMs };
                for (uint32_t const late : { 0u, 3000u, 6000u, 12000u, period - 1 })
                    CHECK(ai::LiftCrossingCaughtStop(crossing, car, door.top, ms + walkMs + late));
                CHECK(!ai::LiftCrossingCaughtStop(crossing, car, !door.top, ms + walkMs));
                CHECK(!ai::LiftCrossingCaughtStop(crossing, car, door.top, ms + walkMs + period)); // too old
                CHECK(!ai::LiftCrossingCaughtStop(crossing, car, door.top, ms + walkMs - 1));      // still walking
            }
            CHECK(starts > 100);
        }
    {
        ai::LiftCar const& north = ai::kUndercityLifts[0].cars[0];
        ai::LiftCar const& west = ai::kUndercityLifts[2].cars[0];
        uint32_t park = 0;
        while (!ai::LiftParkedLeft(north, park, true))
            ++park;
        CHECK(ai::LiftCrossingCaughtStop({ &north, park, park + 2214 }, north, true, park + 8000));
        CHECK(!ai::LiftCrossingCaughtStop({ &north, park, park + 2214 }, west, true, park + 8000)); // another car
        CHECK(!ai::LiftCrossingCaughtStop({ &north, park + 4000, park + 6214 }, north, true, park + 8000)); // it had left
        CHECK(!ai::LiftCrossingCaughtStop({}, north, true, park + 8000));
        // The millisecond clock wraps after 49 days: arrival before the wrap, turn after it.
        uint32_t const period = ai::LiftPeriod(north);
        uint32_t wrapArrive = 0xFFFFFFFFu;
        while (!ai::LiftParkedLeft(north, wrapArrive, true))
            --wrapArrive;
        CHECK(ai::LiftCrossingCaughtStop({ &north, wrapArrive - 2214, wrapArrive }, north, true, wrapArrive + period - 1));
    }

    // A refused step is told once per stop of a car, up to the next stop at either level.
    for (ai::LiftDoor const& door : ai::kLiftDoors)
    {
        ai::LiftCar const& car = *door.car;
        uint32_t ms = 0;
        while (ai::LiftParkedLeft(car, ms, door.top))
            ++ms;
        ms += ai::LiftUntilParked(car, ms, door.top);
        ai::LiftRefusal const last{ &car, ms };
        CHECK(!ai::LiftRefusalDue(last, car, ms + ai::LiftParkedLeft(car, ms, door.top)));
        CHECK(ai::LiftRefusalDue(last, car, ms + ai::LiftUntilParked(car, ms, !door.top)));
        CHECK(ai::LiftRefusalDue({}, car, 5));
        CHECK(ai::LiftRefusalDue({ &ai::kUndercityWestCar[0], ms }, ai::kFreewindCars[0], ms));
    }

    // Every way a ride can end has one name, and the prefixes the analysts grep for stay.
    CHECK(std::string(ai::LiftRideEndName(true, true, true, true)) == "arrived-up:");
    CHECK(std::string(ai::LiftRideEndName(true, false, true, true)) == "arrived-down:");
    CHECK(std::string(ai::LiftRideEndName(false, true, true, true)) == "aborted:");
    CHECK(std::string(ai::LiftRideEndName(false, true, false, false)) == "aborted:");
    CHECK(std::string(ai::LiftRideEndName(false, true, false, true)) == "aborted-away-from-car:");
    CHECK(std::string(ai::LiftStepOffName(ai::LiftStepOff::Walked)) == "walked");
    CHECK(std::string(ai::LiftStepOffName(ai::LiftStepOff::OnFloor)) == "onfloor");
    CHECK(std::string(ai::LiftStepOffName(ai::LiftStepOff::NoFloor)) == "nofloor");
    CHECK(std::string(ai::LiftStepOffName(ai::LiftStepOff::Refused)) == "refused");
    CHECK(std::string(ai::LiftStepOffName(ai::LiftStepOff::NotAtCar)) == "notatcar");

    if (failures)
    {
        std::cerr << failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "test_mesa_lift_policy: all checks passed\n";
    return 0;
}
