#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

// Pure policy for the lifts (Undercity, Thunder Bluff, Freewind Post, the
// Great Lift).
// The core keeps lifts as static objects and never carries a passenger: a
// player rides because the client animates the car from the server clock and
// reports its own position. A bot has no client, so it walked to the foot of
// a mesa and gave up (#1478), or stood in the Undercity throne room. The
// module rides for it: the car's height follows the client animation
// (the client transport animation table, below) at phase server-ms-time % period, the bot
// boards a car parked at its level and steps off when the car parks at the
// other one. The world-facing part lives in MoveToTravelTargetAction.

namespace ai
{
    struct LiftKey
    {
        uint32_t ms;
        float dz;
    };

    // Client transport animation table: height above the spawn over one cycle; equal
    // neighbouring keys are a stop at a level.
    inline constexpr LiftKey kTbWestDown[] = { {0, 0.0f}, {5000, 0.0f}, {6100, -1.75f}, {6933, -5.18f}, {12867, -56.81f},
        {13833, -59.85f}, {15000, -61.24f}, {20000, -61.24f}, {21333, -59.83f}, {22233, -56.74f}, {28133, -5.25f},
        {28800, -1.59f}, {30033, 0.0f} };
    inline constexpr LiftKey kTbWestUp[] = { {0, 0.0f}, {5000, 0.0f}, {5900, 1.2f}, {6667, 4.69f}, {10567, 32.55f},
        {13100, 53.47f}, {14067, 59.58f}, {15000, 61.5f}, {20000, 61.5f}, {21000, 59.55f}, {21800, 54.27f},
        {25267, 29.11f}, {27933, 8.59f}, {28967, 1.97f}, {30000, 0.0f} };
    inline constexpr LiftKey kTbEastUp[] = { {0, 0.0f}, {5000, 0.0f}, {5900, 1.2f}, {6667, 4.69f}, {10567, 37.67f},
        {13100, 63.45f}, {14067, 69.56f}, {15000, 71.48f}, {20000, 71.48f}, {21000, 69.53f}, {21800, 64.25f},
        {25267, 34.23f}, {27933, 8.59f}, {28967, 1.97f}, {30000, 0.0f} };
    inline constexpr LiftKey kTbEastDown[] = { {0, 0.0f}, {5000, 0.0f}, {6100, -1.75f}, {6933, -5.18f}, {12867, -66.79f},
        {13833, -69.82f}, {15000, -71.22f}, {20000, -71.22f}, {21333, -69.81f}, {22233, -66.71f}, {28133, -5.25f},
        {28800, -1.59f}, {30033, 0.0f} };
    inline constexpr LiftKey kFreewindDown[] = { {0, 0.0f}, {5000, 0.0f}, {6100, -1.75f}, {6867, -5.18f}, {12867, -124.87f},
        {13833, -127.9f}, {15000, -129.3f}, {20000, -129.3f}, {21333, -127.89f}, {22233, -124.79f}, {28133, -5.25f},
        {28800, -1.59f}, {29900, -0.11f}, {30000, 0.0f} };
    inline constexpr LiftKey kFreewindUp[] = { {0, 0.0f}, {5000, 0.0f}, {5900, 1.2f}, {6667, 4.69f}, {13100, 121.52f},
        {14067, 127.64f}, {15000, 129.55f}, {20000, 129.55f}, {21000, 127.6f}, {21800, 122.33f}, {27933, 8.59f},
        {28967, 1.97f}, {30000, 0.0f} };
    inline constexpr LiftKey kUndercityNorth[] = { {0, 0.0f}, {1833, -55.47f}, {6833, -55.47f}, {10333, 41.04f},
        {15167, 41.04f}, {16667, 0.0f} };
    inline constexpr LiftKey kUndercityEast[] = { {0, 0.0f}, {167, 0.0f}, {3667, 96.5f}, {8500, 96.5f}, {11833, 0.0f},
        {16667, 0.0f} };
    inline constexpr LiftKey kUndercityWest[] = { {0, 0.0f}, {167, 0.0f}, {3500, 0.0f}, {7000, 96.5f}, {11833, 96.5f},
        {15167, 0.0f}, {16667, 0.0f} };

    struct LiftCar
    {
        uint32_t entry;           // gameobject entry
        float x, y, z;            // spawn = position at phase 0
        LiftKey const* keys;
        int keyCount;
    };

    inline uint32_t LiftPeriod(LiftCar const& car) { return car.keys[car.keyCount - 1].ms; }

    // Car height above its spawn at a server time, linear between key frames.
    inline float LiftCarOffset(LiftCar const& car, uint32_t serverMs)
    {
        uint32_t const t = serverMs % LiftPeriod(car);
        for (int i = 1; i < car.keyCount; ++i)
        {
            LiftKey const& a = car.keys[i - 1];
            LiftKey const& b = car.keys[i];
            if (t < b.ms)
                return a.dz + (b.dz - a.dz) * float(t - a.ms) / float(b.ms - a.ms);
        }
        return 0.0f;
    }

    inline float LiftLevelDz(LiftCar const& car, bool top)
    {
        float dz = car.keys[0].dz;
        for (int i = 1; i < car.keyCount; ++i)
            dz = top ? std::max(dz, car.keys[i].dz) : std::min(dz, car.keys[i].dz);
        return dz;
    }

    inline float LiftLevelZ(LiftCar const& car, bool top) { return car.z + LiftLevelDz(car, top); }

    // Key segment i runs from keys[i] to keys[i + 1]; it is a stop at the
    // level when both ends stand there.
    inline bool LiftSegmentStops(LiftCar const& car, int i, float levelDz)
    {
        return std::fabs(car.keys[i].dz - levelDz) < 0.05f && std::fabs(car.keys[i + 1].dz - levelDz) < 0.05f;
    }

    inline int LiftSegmentAt(LiftCar const& car, uint32_t t)
    {
        for (int i = 0; i + 1 < car.keyCount; ++i)
            if (t < car.keys[i + 1].ms)
                return i;
        return car.keyCount - 2;
    }

    // Milliseconds the car still stands at the level (0: not parked there).
    // A stop may run over the end of the cycle into its start.
    inline uint32_t LiftParkedLeft(LiftCar const& car, uint32_t serverMs, bool top)
    {
        float const level = LiftLevelDz(car, top);
        int const segments = car.keyCount - 1;
        int i = LiftSegmentAt(car, serverMs % LiftPeriod(car));
        uint32_t t = serverMs % LiftPeriod(car);
        uint32_t left = 0;
        for (int n = 0; n < segments && LiftSegmentStops(car, i, level); ++n)
        {
            left += car.keys[i + 1].ms - t;
            i = (i + 1) % segments;
            t = car.keys[i].ms;
        }
        return left;
    }

    // Milliseconds until the car next parks at the level (0: parked now).
    inline uint32_t LiftUntilParked(LiftCar const& car, uint32_t serverMs, bool top)
    {
        if (LiftParkedLeft(car, serverMs, top))
            return 0;
        float const level = LiftLevelDz(car, top);
        uint32_t const period = LiftPeriod(car);
        uint32_t const t = serverMs % period;
        int const segments = car.keyCount - 1;
        int i = LiftSegmentAt(car, t);
        for (int n = 1; n <= segments; ++n)
        {
            int const next = (i + n) % segments;
            if (LiftSegmentStops(car, next, level))
            {
                uint32_t const start = car.keys[next].ms;
                return start > t ? start - t : period - t + start;
            }
        }
        return period;
    }

    struct MesaLift
    {
        char const* name;
        LiftCar const* cars;
        int carCount;
    };

    // A place a lift leads into: within radius of the centre, above splitZ
    // for a mesa top, below it for an underground city.
    struct Mesa
    {
        uint32_t mapId;
        float centreX, centreY, radius, splitZ;
        bool underground;
        MesaLift const* lifts;
        int liftCount;
        // The circle with AiPlayerbot.MesaLiftTops on.
        float newX, newY, newRadius;
    };

    inline constexpr LiftCar kFreewindCars[] = {
        { 11898, -5399.19f, -2504.62f, 89.02f, kFreewindDown, 14 },
        { 11899, -5382.5f, -2489.42f, -40.53f, kFreewindUp, 13 },
    };
    inline constexpr LiftCar kTbWestCars[] = {
        { 4170, -1286.24f, 189.72f, 130.08f, kTbWestDown, 13 },
        { 4171, -1308.38f, 185.29f, 68.59f, kTbWestUp, 15 },
    };
    inline constexpr LiftCar kTbEastCars[] = {
        { 47297, -1037.27f, -49.24f, 140.5f, kTbEastDown, 13 },
        { 47296, -1028.04f, -28.36f, 69.02f, kTbEastUp, 15 },
    };
    inline constexpr LiftCar kUndercityNorthCar[] = { { 20649, 1596.15f, 291.8f, 14.68f, kUndercityNorth, 6 } };
    inline constexpr LiftCar kUndercityEastCar[] = { { 20652, 1595.26f, 188.64f, -40.78f, kUndercityEast, 6 } };
    inline constexpr LiftCar kUndercityWestCar[] = { { 20655, 1544.24f, 240.77f, -40.78f, kUndercityWest, 7 } };

    inline constexpr MesaLift kFreewindLifts[] = { { "Freewind Post", kFreewindCars, 2 } };
    inline constexpr MesaLift kThunderBluffLifts[] = {
        { "Thunder Bluff west", kTbWestCars, 2 },
        { "Thunder Bluff east", kTbEastCars, 2 },
    };
    inline constexpr MesaLift kUndercityLifts[] = {
        { "Undercity north", kUndercityNorthCar, 1 },
        { "Undercity east", kUndercityEastCar, 1 },
        { "Undercity west", kUndercityWestCar, 1 },
    };

    // Freewind NPCs stand at z 89-90, the needles floor below at z -60..-45.
    // Thunder Bluff NPCs stand at z 120-170, the Mulgore ground around it and
    // the lower lift stations at z 69 and below. Undercity creatures stand at x 1246-1814, y 20-479,
    // z -85..-23 under the Ruins of Lordaeron (z 55-69).
    inline constexpr Mesa kMesas[] = {
        { 1, -5430.0f, -2450.0f, 150.0f, 60.0f, false, kFreewindLifts, 1, -5430.0f, -2450.0f, 150.0f },
        // The old circle leaves out Elder Rise (21 spawns up to 396 yd from its centre): bots there were sent
        // down the lift to reach the city beside them. In the new one: the zone's spawns up to 367 yd, its
        // floors up to 408, and nothing else above z 85 nearer than 484.
        { 1, -1200.0f, 50.0f, 350.0f, 85.0f, false, kThunderBluffLifts, 2, -1110.0f, -40.0f, 445.0f },
        { 0, 1530.0f, 250.0f, 400.0f, -15.0f, true, kUndercityLifts, 3, 1530.0f, 250.0f, 400.0f },
    };

    // A ride that ends with the bot no longer at its car (a hearth, a rescue, the walk test's
    // teleport or any same-map move cut it short) is only forgotten: putting the bot back on the
    // car's level from wherever it now stands pulled walkers from Darkshore to Freewind and from
    // Deadwind Pass to Undercity (1000-bot load test, 2026-12-17). A bot on the car stands at its
    // x/y, since every ride tick places it there.
    inline constexpr float kLiftAtCarYd = 10.0f;
    inline bool LiftRideEndPlacesOnCar(bool placeable, float botX, float botY, float carX, float carY)
    {
        return placeable && std::hypot(botX - carX, botY - carY) <= kLiftAtCarYd;
    }

    inline bool InMesa(Mesa const& mesa, uint32_t mapId, float x, float y, float z, bool newBorders)
    {
        return mapId == mesa.mapId && (mesa.underground ? z < mesa.splitZ : z > mesa.splitZ) &&
            (newBorders ? std::hypot(x - mesa.newX, y - mesa.newY) < mesa.newRadius :
                std::hypot(x - mesa.centreX, y - mesa.centreY) < mesa.radius);
    }

    enum class MesaLiftDir
    {
        None,
        Up,
        Down,
    };

    struct MesaLiftPick
    {
        MesaLiftDir dir = MesaLiftDir::None;
        MesaLift const* lift = nullptr;
    };

    // A lift between two zones: the Great Lift joins the Barrens plateau to
    // the Thousand Needles floor; the other ways down run through Feralas or
    // Tanaris.
    struct ZoneLift
    {
        MesaLift const* lift;
        uint32_t mapId, topZone, bottomZone;
        float bottomMaxZ;   // the bottom zone's floor; its mesas stand higher
        // The top station's ground in the bottom zone, with AiPlayerbot.MesaLiftTops on.
        float topX, topY, topYd;
    };

    inline constexpr uint32_t kBarrensZone = 17;
    inline constexpr float kZoneLiftTopYd = 300.0f;
    inline constexpr uint32_t kThousandNeedlesZone = 400;

    inline constexpr LiftCar kGreatLiftCars[] = {
        { 11898, -4665.43f, -1827.67f, 85.41f, kFreewindDown, 14 },
        { 11899, -4670.77f, -1849.61f, -44.14f, kFreewindUp, 13 },
    };
    inline constexpr MesaLift kGreatLift[] = { { "Great Lift", kGreatLiftCars, 2 } };
    inline constexpr ZoneLift kZoneLifts[] = {
        // kZoneLiftTopYd around the car takes in Darkcloud Pinnacle and the wind serpent camp, mesas with no
        // way to the car, or one of 1,360 yd and more: bots there walked at the cliff. The station itself, its way in from the Barrens
        // included, lies within 100 yd of the point here, the spawns of those mesas from 136 yd on.
        { kGreatLift, 1, kBarrensZone, kThousandNeedlesZone, 40.0f, -4620.0f, -1850.0f, 100.0f },
    };

    // The lift a trip needs between two zones, or to get into or out of a
    // place (for a place with several lifts the one with the shortest
    // straight line bot -> lift -> destination). A destination on another map counts
    // as outside the place. Zone ids are zones, not subzones.
    inline MesaLiftPick MesaLiftFor(uint32_t botMap, float bx, float by, float bz, uint32_t botZone,
        uint32_t goalMap, float gx, float gy, float gz, uint32_t goalZone, bool newBorders)
    {
        MesaLiftPick pick;
        // Zone links first: a Barrens bot heading for Freewind goes down the
        // Great Lift, then up the Freewind lift.
        for (ZoneLift const& link : kZoneLifts)
        {
            if (botMap != link.mapId || goalMap != botMap)
                continue;
            // The top station may lie in the bottom zone: high ground next
            // to the lift counts as the top.
            LiftCar const& car = link.lift->cars[0];
            bool const botOnTop = botZone == link.topZone || (botZone == link.bottomZone && bz >= link.bottomMaxZ &&
                (newBorders ? std::hypot(bx - link.topX, by - link.topY) < link.topYd :
                    std::hypot(bx - car.x, by - car.y) < kZoneLiftTopYd));
            // New borders: a goal on the station itself is up there too, though in the bottom zone.
            bool const goalAtStation = newBorders && goalZone == link.bottomZone && gz >= link.bottomMaxZ &&
                std::hypot(gx - link.topX, gy - link.topY) < link.topYd;
            if (botOnTop && goalZone == link.bottomZone && !goalAtStation)
                pick.dir = MesaLiftDir::Down;
            else if (botZone == link.bottomZone && bz < link.bottomMaxZ && (goalZone == link.topZone || goalAtStation))
                pick.dir = MesaLiftDir::Up;
            else
                continue;
            pick.lift = link.lift;
            return pick;
        }
        for (Mesa const& mesa : kMesas)
        {
            if (botMap != mesa.mapId)
                continue;
            bool const botIn = InMesa(mesa, botMap, bx, by, bz, newBorders);
            bool const goalIn = InMesa(mesa, goalMap, gx, gy, gz, newBorders);
            if (botIn == goalIn)
                continue;
            pick.dir = goalIn != mesa.underground ? MesaLiftDir::Up : MesaLiftDir::Down;
            float best = 0.0f;
            for (int i = 0; i < mesa.liftCount; ++i)
            {
                LiftCar const& car = mesa.lifts[i].cars[0];
                float const cost = std::hypot(bx - car.x, by - car.y) +
                    (goalMap == botMap ? std::hypot(gx - car.x, gy - car.y) : 0.0f);
                if (!pick.lift || cost < best)
                {
                    pick.lift = &mesa.lifts[i];
                    best = cost;
                }
            }
            return pick;
        }
        return pick;
    }

    // The car to wait for: the one whose shaft is nearest the bot.
    inline int NearestLiftCar(MesaLift const& lift, float x, float y)
    {
        int best = 0;
        for (int i = 1; i < lift.carCount; ++i)
            if (std::hypot(x - lift.cars[i].x, y - lift.cars[i].y) < std::hypot(x - lift.cars[best].x, y - lift.cars[best].y))
                best = i;
        return best;
    }

    // How the bot left the car at the end of a ride. Every ride ends in one log line that says it.
    enum class LiftStepOff
    {
        Walked,     // on its way to the station floor
        OnFloor,    // the station floor is under the car (Undercity bottom)
        NoFloor,    // no floor found near the car
        Refused,    // floor found, the walk to it refused
        NotAtCar,   // the bot was no longer at its car: nothing to step off from
    };

    inline char const* LiftStepOffName(LiftStepOff stepOff)
    {
        switch (stepOff)
        {
            case LiftStepOff::Walked: return "walked";
            case LiftStepOff::OnFloor: return "onfloor";
            case LiftStepOff::NoFloor: return "nofloor";
            case LiftStepOff::Refused: return "refused";
            case LiftStepOff::NotAtCar: return "notatcar";
        }
        return "unknown";
    }

    // The one outcome of a ride, as its log line starts.
    inline char const* LiftRideEndName(bool arrived, bool top, bool atCar, bool placeable)
    {
        if (arrived)
            return top ? "arrived-up:" : "arrived-down:";
        return atCar || !placeable ? "aborted:" : "aborted-away-from-car:";
    }

    // The switch a door point belongs to (UndercityLiftTops.h).
    enum class LiftDoorSet
    {
        Undercity,  // AiPlayerbot.UndercityLiftTops
        Mesa,       // AiPlayerbot.MesaLiftTops
    };

    // A fixed point on the station floor, straight in front of a car parked at one of its levels. The
    // navmesh has no floor in a shaft, so no floor search under the car and no navmesh walk joins the car
    // and the station: a bot waits at this point, crosses in a straight line and steps off to it.
    struct LiftDoor
    {
        LiftCar const* car;
        uint32_t mapId;
        char const* lift;   // MesaLift::name
        bool top;           // the level it stands at
        LiftDoorSet set;
        bool boards;        // false: only for stepping off, boarding goes over the floor under the car
        bool leads;         // a bot may set out shortly before the car parks (LiftCrossLeadMs)
        float x, y, z;
        float shaftYd;      // just under the nearest floor: closer to the car nobody stands on the navmesh
        float atDoorYd;     // this close to the point counts as at the door
        float sideYd;       // half the width of the way between the door and the car
        char const* name;
    };

    // Undercity: the nearest navmesh is 8.16 (east), 8.29 (west) and 8.33 yd (north) from the car's
    // centre (mtconn, 2026-12-21). The other lifts: 4.3 to 4.7 yd at the top, 3.4 to 4.5 yd below; the door is 6.5 yd out, the floor runs
    // flat along that line from 5 to 10 yd, and no rail stands on it (navmesh and building models of the
    // live and the repaired map, 2026-12-30). Entries 11898 and 11899 serve Freewind Post and the Great
    // Lift alike, so a door belongs to a car, not to an entry.
    // At the bottom of those two lifts there is ground under the car, 4 to 6 yd down, where bots board:
    // the doors there are only for stepping off.
    // At the bottom of Thunder Bluff's lifts the ground under the car is a pit, 8.5 to 9.3 yd down, and the
    // navmesh floor nearest the car is a loose strip between the two cars: bots board from the doors there.
    inline constexpr LiftDoor kLiftDoors[] = {
        { &kUndercityNorthCar[0], 0, "Undercity north", true, LiftDoorSet::Undercity, true, true, 1596.0f, 278.0f, 55.4f, 8.1f, 4.0f, 3.0f, "Undercity north lift top" },
        { &kUndercityEastCar[0], 0, "Undercity east", true, LiftDoorSet::Undercity, true, true, 1595.0f, 202.0f, 55.4f, 8.1f, 4.0f, 3.0f, "Undercity east lift top" },
        { &kUndercityWestCar[0], 0, "Undercity west", true, LiftDoorSet::Undercity, true, true, 1558.0f, 241.0f, 55.4f, 8.1f, 4.0f, 3.0f, "Undercity west lift top" },
        { &kFreewindCars[0], 1, "Freewind Post", true, LiftDoorSet::Mesa, true, false, -5403.7f, -2499.9f, 89.3f, 4.2f, 1.5f, 1.5f, "Freewind Post lift top, south car" },
        { &kFreewindCars[1], 1, "Freewind Post", true, LiftDoorSet::Mesa, true, false, -5386.1f, -2484.0f, 89.3f, 4.2f, 1.5f, 1.5f, "Freewind Post lift top, north car" },
        { &kGreatLiftCars[0], 1, "Great Lift", true, LiftDoorSet::Mesa, true, false, -4659.0f, -1828.8f, 85.5f, 4.2f, 1.5f, 1.5f, "Great Lift top, west car" },
        { &kGreatLiftCars[1], 1, "Great Lift", true, LiftDoorSet::Mesa, true, false, -4664.7f, -1851.8f, 85.7f, 4.2f, 1.5f, 1.5f, "Great Lift top, east car" },
        { &kTbWestCars[0], 1, "Thunder Bluff west", true, LiftDoorSet::Mesa, true, false, -1284.3f, 183.5f, 130.2f, 4.2f, 1.5f, 1.5f, "Thunder Bluff west lift top, north car" },
        { &kTbWestCars[1], 1, "Thunder Bluff west", true, LiftDoorSet::Mesa, true, false, -1307.8f, 178.8f, 130.4f, 4.2f, 1.5f, 1.5f, "Thunder Bluff west lift top, south car" },
        { &kTbEastCars[0], 1, "Thunder Bluff east", true, LiftDoorSet::Mesa, true, false, -1043.5f, -47.3f, 141.0f, 4.2f, 1.5f, 1.5f, "Thunder Bluff east lift top, south car" },
        { &kTbEastCars[1], 1, "Thunder Bluff east", true, LiftDoorSet::Mesa, true, false, -1033.9f, -25.5f, 141.1f, 4.2f, 1.5f, 1.5f, "Thunder Bluff east lift top, north car" },
        { &kFreewindCars[0], 1, "Freewind Post", false, LiftDoorSet::Mesa, false, false, -5400.9f, -2510.9f, -40.3f, 3.3f, 1.5f, 1.5f, "Freewind Post lift bottom, south car" },
        { &kFreewindCars[1], 1, "Freewind Post", false, LiftDoorSet::Mesa, false, false, -5376.1f, -2488.3f, -40.2f, 3.3f, 1.5f, 1.5f, "Freewind Post lift bottom, north car" },
        { &kGreatLiftCars[0], 1, "Great Lift", false, LiftDoorSet::Mesa, false, false, -4667.1f, -1821.4f, -43.9f, 3.3f, 1.5f, 1.5f, "Great Lift bottom, west car" },
        { &kGreatLiftCars[1], 1, "Great Lift", false, LiftDoorSet::Mesa, false, false, -4676.1f, -1853.3f, -43.9f, 3.3f, 1.5f, 1.5f, "Great Lift bottom, east car" },
        { &kTbWestCars[0], 1, "Thunder Bluff west", false, LiftDoorSet::Mesa, true, false, -1281.6f, 194.3f, 68.8f, 3.3f, 1.5f, 1.5f, "Thunder Bluff west lift bottom, north car" },
        { &kTbWestCars[1], 1, "Thunder Bluff west", false, LiftDoorSet::Mesa, true, false, -1313.7f, 181.6f, 68.9f, 3.3f, 1.5f, 1.5f, "Thunder Bluff west lift bottom, south car" },
        { &kTbEastCars[0], 1, "Thunder Bluff east", false, LiftDoorSet::Mesa, true, false, -1036.1f, -55.6f, 69.8f, 3.3f, 1.5f, 1.5f, "Thunder Bluff east lift bottom, south car" },
        { &kTbEastCars[1], 1, "Thunder Bluff east", false, LiftDoorSet::Mesa, true, false, -1022.7f, -24.6f, 69.4f, 3.3f, 1.5f, 1.5f, "Thunder Bluff east lift bottom, north car" },
    };

    // The door point of a car's shaft at a level; null at the bottom in Undercity.
    inline LiftDoor const* LiftDoorFor(LiftCar const& car, bool top)
    {
        for (LiftDoor const& door : kLiftDoors)
            if (door.car == &car && door.top == top)
                return &door;
        return nullptr;
    }

    enum class LiftDoorPlace
    {
        Elsewhere,  // on the ordinary floor: walk to the door on the navmesh
        AtDoor,
        InGap,      // over the shaft, or on the line between the door and the car
        OnCar,
    };

    inline constexpr float kLiftOnCarYd = 1.5f;
    inline constexpr float kLiftLevelYd = 6.0f;

    // Bots go to the car over the floor 4 to 6 yd under it where a door is only for stepping off: one that
    // stands there is not over the shaft.
    inline constexpr float kLiftStepOffLevelYd = 2.0f;

    // Over the shaft at the door's level.
    inline bool OverLiftShaft(LiftDoor const& door, float x, float y, float z)
    {
        LiftCar const& car = *door.car;
        return std::hypot(x - car.x, y - car.y) <= door.shaftYd &&
            std::fabs(z - LiftLevelZ(car, door.top)) <= (door.boards ? kLiftLevelYd : kLiftStepOffLevelYd);
    }

    inline LiftDoorPlace LiftDoorPlaceOf(LiftDoor const& door, float x, float y, float z)
    {
        LiftCar const& car = *door.car;
        if (std::fabs(z - LiftLevelZ(car, door.top)) > kLiftLevelYd)
            return LiftDoorPlace::Elsewhere;
        if (std::hypot(x - car.x, y - car.y) <= kLiftOnCarYd)
            return LiftDoorPlace::OnCar;
        if (std::hypot(x - door.x, y - door.y) <= door.atDoorYd)
            return LiftDoorPlace::AtDoor;
        if (OverLiftShaft(door, x, y, z))
            return LiftDoorPlace::InGap;
        float const dx = car.x - door.x, dy = car.y - door.y;
        float const len = std::hypot(dx, dy);
        float const along = ((x - door.x) * dx + (y - door.y) * dy) / len;
        float const side = std::fabs((x - door.x) * dy - (y - door.y) * dx) / len;
        return along >= 0.0f && along <= len && side <= door.sideYd ? LiftDoorPlace::InGap : LiftDoorPlace::Elsewhere;
    }

    enum class LiftDoorStep
    {
        Route,      // walk to the door on the navmesh
        Wait,       // stand at the door for the next stop
        Cross,      // straight from the door side onto the car
        Board,
        BackToDoor, // the car is gone, or leaves too soon: off the shaft
    };

    inline constexpr uint32_t kLiftBoardSpareMs = 1000;
    // What every walk time to or from a car carries on top of distance over speed.
    inline constexpr uint32_t kLiftWalkPadMs = 300;

    // How long before the car parks a bot may set out: a third of its walk, at any run speed. The first
    // 5 of the 13 yd past an Undercity door are floor, so it is over the shaft, and at the car, only once
    // that parked. At the other lifts only 2 of 6.5 yd are floor: LiftDoor::leads is false there.
    inline uint32_t LiftCrossLeadMs(uint32_t walkMs)
    {
        return walkMs > kLiftWalkPadMs ? (walkMs - kLiftWalkPadMs) / 3 : 0;
    }

    // A walk from the door side onto a car, remembered from its launch.
    struct LiftCrossing
    {
        LiftCar const* car = nullptr;
        uint32_t sentMs = 0;
        uint32_t arriveMs = 0; // sentMs plus the walk time
    };

    // True when the walk ended on the car while it was parked at that level, less than a cycle ago. A bot with
    // no player near gets its next turn seconds late (4 to 14 s after setting out, 2026-12-21; the stop lasts
    // 4.8 s): the car left with the bot on it, so the bot rides.
    inline bool LiftCrossingCaughtStop(LiftCrossing const& crossing, LiftCar const& car, bool top, uint32_t nowMs)
    {
        return crossing.car == &car && nowMs - crossing.arriveMs < LiftPeriod(car) &&
            LiftParkedLeft(car, crossing.arriveMs, top) > 0;
    }

    // The next step of a bot that wants on at a door. parkedLeft and untilParked are LiftParkedLeft and
    // LiftUntilParked at the door's level, walkMs the straight walk from here to the car, caughtStop
    // LiftCrossingCaughtStop, leads LiftDoor::leads.
    inline LiftDoorStep NextLiftDoorStep(LiftDoorPlace place, uint32_t parkedLeft, uint32_t untilParked, uint32_t walkMs, bool caughtStop, bool leads)
    {
        if (place == LiftDoorPlace::Elsewhere)
            return LiftDoorStep::Route;
        if (place == LiftDoorPlace::OnCar)
            return parkedLeft || caughtStop ? LiftDoorStep::Board : LiftDoorStep::BackToDoor;
        if (parkedLeft ? parkedLeft >= walkMs + kLiftBoardSpareMs : leads && untilParked <= LiftCrossLeadMs(walkMs))
            return LiftDoorStep::Cross;
        return place == LiftDoorPlace::AtDoor ? LiftDoorStep::Wait : LiftDoorStep::BackToDoor;
    }

    // A step onto a car that was refused: one log line per bot and stop. The same car stops at a level once
    // a period and at the other level half a period later.
    struct LiftRefusal
    {
        LiftCar const* car = nullptr;
        uint32_t ms = 0;
    };

    inline bool LiftRefusalDue(LiftRefusal const& last, LiftCar const& car, uint32_t nowMs)
    {
        return last.car != &car || nowMs - last.ms >= LiftPeriod(car) / 3;
    }
}
