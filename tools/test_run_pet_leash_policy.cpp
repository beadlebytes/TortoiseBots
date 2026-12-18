// Standalone test for the dungeon run's pet leash (ai/playerbot/policy/dungeon/RunPetLeashPolicy.h).
#include "../ai/playerbot/policy/dungeon/RunPetLeashPolicy.h"

#include <cstdio>
#include <cstdlib>

using namespace ai;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

static RunPetLeashFacts Pet(float yd, float dz, bool partyFight = false)
{
    RunPetLeashFacts f;
    f.petAlive = f.ownerAlive = f.ownerReady = true;
    f.yd = yd;
    f.dz = dz;
    f.partyFight = partyFight;
    return f;
}

int main()
{
    std::uint32_t away = 0;
    // Close, same floor: nothing.
    CHECK(RunPetLeashTick(Pet(10.0f, 2.0f), 1000, away) == RunPetLeash::None && away == 0);
    // Seliara's pet: 11 yd below, on its own fight. Called back once, then fetched after kRunPetFetchMs.
    RunPetLeashFacts below = Pet(14.0f, -11.0f);
    CHECK(RunPetLeashTick(below, 1000, away) == RunPetLeash::Recall);
    std::uint32_t ticks = 1;
    RunPetLeash last = RunPetLeash::None;
    while (ticks < 20 && (last = RunPetLeashTick(below, 1000, away)) == RunPetLeash::None)
        ++ticks;
    CHECK(last == RunPetLeash::Fetch && ticks + 1 == kRunPetFetchMs / 1000 && away == 0);
    // The party's fight on a ramp: the pet stays on the party's target close by, another floor or not.
    away = 0;
    CHECK(RunPetLeashTick(Pet(12.0f, -10.0f, true), 1000, away) == RunPetLeash::None && away == 0);
    // ... but another floor farther off counts even on the party's fight.
    CHECK(RunPetLeashTick(Pet(30.0f, 11.0f, true), 1000, away) == RunPetLeash::Recall);
    // Seliara's: far off, below, its own fight.
    away = 0;
    CHECK(RunPetLeashTick(Pet(140.0f, -11.0f), 1000, away) == RunPetLeash::Recall);
    // Far on the same floor: only off the party's fight.
    away = 0;
    CHECK(RunPetLeashTick(Pet(60.0f, 1.0f, true), 1000, away) == RunPetLeash::None && away == 0);
    CHECK(RunPetLeashTick(Pet(60.0f, 1.0f, false), 1000, away) == RunPetLeash::Recall);
    // Back in reach: the count starts over.
    CHECK(RunPetLeashTick(Pet(5.0f, 0.0f), 1000, away) == RunPetLeash::None && away == 0);
    // A dead pet, a dead owner, an owner not ready: never.
    RunPetLeashFacts f = Pet(80.0f, 20.0f);
    f.petAlive = false;
    CHECK(!RunPetAway(f));
    f = Pet(80.0f, 20.0f);
    f.ownerAlive = false;
    CHECK(!RunPetAway(f));
    f = Pet(80.0f, 20.0f);
    f.ownerReady = false;
    CHECK(!RunPetAway(f));
    std::printf("test_run_pet_leash_policy: %d checks passed\n", checks);
    return 0;
}
