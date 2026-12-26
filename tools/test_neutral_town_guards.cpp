// Whom the guards of a neutral town close a place to (runtime/TravelHostileTown.h).
// Standalone: cl /std:c++17 /EHsc /I. tools\test_neutral_town_guards.cpp
#include "runtime/TravelHostileTown.h"

#include <cstdio>

static int g_fail = 0;
#define CHECKG(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

int main()
{
    namespace H = TortoiseBots::TravelHostileTown;
    int asked = 0;
    auto const welcome = [&] { ++asked; return false; };
    auto const unwelcome = [&] { ++asked; return true; };

    // As before: closed to everybody, or not asked about at all. Nobody's standing is looked up.
    CHECKG(H::NeutralGuardCloses(true, false, welcome));
    CHECKG(H::NeutralGuardCloses(true, false, unwelcome));
    CHECKG(!H::NeutralGuardCloses(false, false, unwelcome));
    CHECKG(!H::NeutralGuardCloses(false, true, unwelcome));
    CHECKG(asked == 0);
    // By standing: open to a welcome bot, closed to one at war or Hostile.
    CHECKG(!H::NeutralGuardCloses(true, true, welcome));
    CHECKG(H::NeutralGuardCloses(true, true, unwelcome));
    CHECKG(asked == 2);
    // The bot's standing with the guard's faction. Ranks as in the core: Hated 0, Hostile 1, Unfriendly 2, Neutral 3, Friendly 4.
    auto const closed = [](bool known, bool atWar, int rank)
    {
        return H::NeutralGuardCloses(true, true, [&]
            { return H::GuardFactionRefuses(known, [&] { return atWar; }, [&] { return rank; }, 1); });
    };
    CHECKG(!closed(true, false, 3));
    CHECKG(!closed(true, false, 2)); // Unfriendly, not at war: open
    CHECKG(closed(true, false, 1));
    CHECKG(closed(true, false, 0));
    CHECKG(closed(true, true, 3)); // at war, whatever the standing
    CHECKG(closed(true, true, 7));
    // A faction without a reputation list: the core says "not at war" and Neutral (ReputationMgr IsAtWar, GetRank).
    CHECKG(!closed(true, false, 3));
    // No faction row: closed, and nobody is asked about a row that is not there.
    int looked = 0;
    CHECKG(H::GuardFactionRefuses(false, [&] { ++looked; return false; }, [&] { ++looked; return 7; }, 1));
    CHECKG(looked == 0);
    // Off until the settings are read.
    CHECKG(!H::StayNeutralTown().load());

    std::printf(g_fail ? "test_neutral_town_guards: FAILED %d\n" : "test_neutral_town_guards: passed\n", g_fail);
    return g_fail ? 1 : 0;
}
