// AiPlayerbot.CasterStopsInRange (ai/playerbot/policy/combat/CasterStopPolicy.h).
#include "../ai/playerbot/policy/combat/CasterStopPolicy.h"

#include <cstdio>

static int checks = 0, fails = 0;
#define CHECK(c) do { ++checks; if (!(c)) { ++fails; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main()
{
    namespace CS = ai::CasterStop;
    CHECK(CS::Mode().load() == 0);
    CHECK(CS::ClampMode(0) == 0 && CS::ClampMode(1) == 1 && CS::ClampMode(3) == 3 && CS::ClampMode(9) == 3);
    for (std::uint32_t id = 1; id < 9; ++id)
        CHECK(!CS::AppliesTo(0, id) && CS::AppliesTo(1, id) && CS::AppliesTo(2, id) == (id % 2 == 0) && CS::AppliesTo(3, id) != CS::AppliesTo(2, id));

    int genA = 0, genB = 0;
    CHECK(!CS::Chase().Runs(nullptr, 0) && !CS::Chase().Runs(&genA, 7));
    CS::Chase const chase{&genA, 7, 26.0f};
    CHECK(chase.Runs(&genA, 7));
    CHECK(!chase.Runs(&genB, 7)); // another move runs: a flee, a knockback
    CHECK(!chase.Runs(&genA, 8)); // the bot has a new target
    CHECK(!(CS::Chase{&genA, 7, 0.0f}.Runs(&genA, 7)));   // not a walk into casting range
    CHECK(!(CS::Chase{&genA, 0, 26.0f}.Runs(&genA, 0)));  // no target

    std::printf("test_caster_stop: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
