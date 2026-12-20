#include "../ai/playerbot/policy/travel/PointDangerPolicy.h"
#include "../ai/playerbot/policy/travel/EliteMeetingPolicy.h"

#include <cstdlib>
#include <iostream>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using ai::PointDangerApplies;
using ai::PointDangerous;
using ai::EliteCampDangerApplies;
using ai::EliteCampDangerous;

int main()
{
    std::cout << "Starting TortoiseBots point-danger gate tests...\n";

    // -------------------------------------------------------------
    // (1) Scope: every masterless pool bot. Owned/hired bots follow
    // their player.
    // -------------------------------------------------------------
    {
        CHECK(PointDangerApplies(1, true));
        CHECK(PointDangerApplies(4, true));
        CHECK(PointDangerApplies(9, true));
        CHECK(PointDangerApplies(10, true));
        CHECK(PointDangerApplies(60, true));
        CHECK(!PointDangerApplies(2, false));
        CHECK(!PointDangerApplies(60, false));
        std::cout << "  [PASS] gate binds masterless pool bots at every level\n";
    }

    // -------------------------------------------------------------
    // Live case: level-4 bot on the item-750 trip (Timber Wolf
    // entry 69, level_max 2, in cap) at POINT(-73.97 -9254.43):
    // Forest Spider 6 / Mangy Wolf 6 share the 40 yd field and bar
    // the point, while a Defias Cutpurse 5 (one above, inside the
    // +1 order cap the bot may fight alone) and a Young Wolf 1 do
    // not. The bot's own level always fits.
    {
        CHECK(PointDangerous(6, 4));
        CHECK(!PointDangerous(5, 4));
        CHECK(!PointDangerous(4, 4));
        CHECK(!PointDangerous(2, 4));
        CHECK(!PointDangerous(1, 4));
        std::cout << "  [PASS] level-4 point bars 6+, keeps 5 and below\n";
    }

    // -------------------------------------------------------------
    // (3) The ceiling travels with the bot, like the order cap:
    // sub-10 pool cap is +1, so +1 fits and +2 bars.
    // -------------------------------------------------------------
    {
        CHECK(!PointDangerous(3, 1));   // valley level-3 hostiles do not bar a level-1 bot
        CHECK(PointDangerous(4, 1));
        CHECK(!PointDangerous(2, 1));
        CHECK(PointDangerous(5, 3));
        CHECK(!PointDangerous(4, 3));
        CHECK(PointDangerous(11, 9));
        CHECK(!PointDangerous(10, 9));
        std::cout << "  [PASS] ceiling travels with the bot (+1 below 10)\n";
    }

    // -------------------------------------------------------------
    // Elite camps: a rank-1 at the band (Burnt Monk 30-33 vs a level-31
    // bot) bars the point for a solo masterless bot, while an elite two
    // below does not. Groups and real-player-mastered bots keep today's
    // behaviour, whatever the camp.
    {
        CHECK(EliteCampDangerApplies(true, false, false, 31));
        CHECK(!EliteCampDangerApplies(false, false, false, 31));
        CHECK(!EliteCampDangerApplies(true, true, false, 31));
        CHECK(!EliteCampDangerApplies(true, false, true, 31));
        // Floor at level 4 like the normal gate: start-zone bots keep
        // destinations near an elite spawn the way pre-floor #418 did.
        CHECK(!EliteCampDangerApplies(true, false, false, 1));
        CHECK(!EliteCampDangerApplies(true, false, false, 3));
        CHECK(EliteCampDangerApplies(true, false, false, 4));
        CHECK(EliteCampDangerous(true, 30, 31));
        CHECK(EliteCampDangerous(true, 33, 31));
        CHECK(EliteCampDangerous(true, 29, 31));
        CHECK(EliteCampDangerous(true, 22, 31));
        CHECK(!EliteCampDangerous(true, 21, 31));
        CHECK(EliteCampDangerous(true, 55, 60));
        CHECK(!EliteCampDangerous(true, 50, 60));
        CHECK(!EliteCampDangerous(false, 33, 31));
        std::cout << "  [PASS] elites under 10 levels below bar solo pool bots only\n";
    }

    // EliteAvoidEarly: every level counts, and the step-away range follows the elite's aggro radius.
    {
        CHECK(EliteCampDangerous(true, 21, 31, true));
        CHECK(EliteCampDangerous(true, 1, 60, true));
        CHECK(!EliteCampDangerous(false, 60, 60, true));
        CHECK(!EliteCampDangerous(true, 21, 31, false));
        CHECK(ai::EliteAvoidStartYd(0.0f) == 30.0f);
        CHECK(ai::EliteAvoidStartYd(5.0f) == 30.0f);
        CHECK(ai::EliteAvoidStartYd(20.0f) == 30.0f);
        CHECK(ai::EliteAvoidStartYd(45.0f) == 55.0f);
        CHECK(ai::EliteAvoidStepYd(55.0f) == 70.0f);
        std::cout << "  [PASS] early step-away: every level, 10 yd outside the aggro radius\n";
    }

    // EliteAvoid rows: one of a kind per meeting; a new meeting after 10 s out of range; clock wrap is no new meeting.
    {
        using Row = ai::EliteMeetingRow;
        ai::EliteMeetings m;
        CHECK(m.Note(7, Row::Seen, 1000));
        CHECK(!m.Note(7, Row::Seen, 2000));
        CHECK(m.Note(7, Row::Moved, 2000));
        CHECK(!m.Note(7, Row::Moved, 11000));
        CHECK(m.Note(8, Row::Seen, 11000));
        CHECK(!m.Note(7, Row::Seen, 21000));
        CHECK(m.Note(7, Row::Seen, 31001));
        CHECK(m.Note(7, Row::Moved, 31002));
        ai::EliteMeetings wrap;
        CHECK(wrap.Note(7, Row::Seen, 0xFFFFFF00u));
        CHECK(!wrap.Note(7, Row::Seen, 0x100u));
        // A fifth elite drops the one seen longest ago.
        ai::EliteMeetings full;
        for (std::uint64_t e = 1; e <= 4; ++e)
            CHECK(full.Note(e, Row::Seen, 100 * static_cast<std::uint32_t>(e)));
        CHECK(!full.Note(1, Row::Seen, 500));
        CHECK(full.Note(5, Row::Seen, 600));
        CHECK(!full.Note(1, Row::Seen, 700));
        CHECK(full.Note(2, Row::Seen, 800));
        std::cout << "  [PASS] EliteAvoid rows: one of a kind per meeting\n";
    }

    std::cout << "All point-danger gate checks PASSED!\n";
    return 0;
}
