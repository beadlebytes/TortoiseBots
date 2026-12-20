#include "../ai/playerbot/policy/travel/PointDangerPolicy.h"
#include "../ai/playerbot/policy/travel/EliteMeetingPolicy.h"

#include <cstdlib>
#include <iostream>
#include <string>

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
        // A ninth elite drops the one seen longest ago.
        ai::EliteMeetings full;
        for (std::uint64_t e = 1; e <= 8; ++e)
            CHECK(full.Note(e, Row::Seen, 100 * static_cast<std::uint32_t>(e)));
        CHECK(!full.Note(1, Row::Seen, 900));
        CHECK(full.Note(9, Row::Seen, 1000));
        CHECK(!full.Note(1, Row::Seen, 1100));
        CHECK(full.Note(2, Row::Seen, 1200));
        // The line of sight rows are kinds of their own.
        ai::EliteMeetings los;
        for (Row row : { Row::Seen, Row::Moved, Row::Failed, Row::OnBot, Row::Hidden, Row::PickFree })
        {
            CHECK(los.Note(7, row, 1000));
            CHECK(!los.Note(7, row, 1000));
        }
        CHECK(std::string(ai::EliteMeetingRowName(Row::Hidden)) == "hidden");
        CHECK(std::string(ai::EliteMeetingRowName(Row::PickFree)) == "pickfree");
        std::cout << "  [PASS] EliteAvoid rows: one of a kind per meeting\n";
    }

    // An elite past the grind cap (level 40 near a level 20 bot): the level rule counts it, unless the camp rule judges
    // it with EliteAvoidEarly; then a clear ray bars and a wall does not.
    {
        auto const levelRuleBars = [](bool early, bool solo, std::uint32_t bot)
        {
            bool const camp = ai::EliteCampDangerApplies(true, false, !solo, bot);
            return PointDangerous(ai::LevelRuleCountsElites(early, camp) ? 40 : 0, bot);
        };
        auto const campRuleBars = [](bool clear)
        {
            ai::EliteCampRays rays;
            return EliteCampDangerous(true, 40, 20, true) && rays.Bars(40, [&] { return clear; });
        };
        CHECK(!levelRuleBars(true, true, 20));
        CHECK(campRuleBars(true));
        CHECK(!campRuleBars(false));
        CHECK(levelRuleBars(false, true, 20));
        CHECK(levelRuleBars(true, false, 20));
        CHECK(levelRuleBars(true, true, 3));
        CHECK(!levelRuleBars(true, true, 4));
        CHECK(!ai::LevelRuleCountsElites(true, ai::EliteCampDangerApplies(true, false, false, 4)));
        CHECK(ai::LevelRuleCountsElites(true, ai::EliteCampDangerApplies(true, true, false, 20)));
        std::cout << "  [PASS] level rule leaves elites to the camp rule, at 1 and for solo bots only\n";
    }

    // "campfree": one a minute, the first at any clock value, across the clock wrap.
    {
        ai::EliteMeetings m;
        CHECK(m.NoteCampFree(5));
        CHECK(!m.NoteCampFree(60004));
        CHECK(m.NoteCampFree(60005));
        ai::EliteMeetings wrap;
        CHECK(wrap.NoteCampFree(0xFFFFFF00u));
        CHECK(!wrap.NoteCampFree(0x100u));
        CHECK(wrap.NoteCampFree(60000u));
        std::cout << "  [PASS] campfree rows: one a minute\n";
    }

    // Sight hold: an elite that saw the bot still does for 3 s after the line breaks; one that never did does not.
    {
        ai::EliteSightHold h;
        CHECK(!h.Sees(7, false, 1000));
        CHECK(h.Sees(7, true, 2000));
        CHECK(h.Sees(7, false, 5000));
        CHECK(!h.Sees(7, false, 5001)); // the held answers did not extend it
        CHECK(!h.Sees(8, false, 2000));
        CHECK(h.Sees(7, true, 6000));
        CHECK(h.Sees(7, false, 6500));
        ai::EliteSightHold wrap;
        CHECK(wrap.Sees(7, true, 0xFFFFFF00u));
        CHECK(wrap.Sees(7, false, 0x100u));
        // A ninth elite drops the one that saw the bot longest ago.
        ai::EliteSightHold full;
        for (std::uint64_t e = 1; e <= 9; ++e)
            CHECK(full.Sees(e, true, 100 * static_cast<std::uint32_t>(e)));
        CHECK(!full.Sees(1, false, 1000));
        CHECK(full.Sees(2, false, 1000));
        CHECK(full.Sees(9, false, 1000));
        std::cout << "  [PASS] sight hold: 3 s after the line breaks\n";
    }

    // Camp rays: the first clear one bars; at most 8 are cast, and past that the point is barred.
    {
        int cast = 0;
        auto const blocked = [&] { ++cast; return false; };
        ai::EliteCampRays clear;
        CHECK(!clear.Bars(20, blocked));
        CHECK(clear.Bars(30, [&] { ++cast; return true; }));
        CHECK(cast == 2);
        cast = 0;
        ai::EliteCampRays walls;
        CHECK(walls.HiddenLevel() == 0);
        for (std::uint32_t level : { 20u, 35u, 25u, 20u, 20u, 20u, 20u, 20u })
            CHECK(!walls.Bars(level, blocked));
        CHECK(cast == 8 && cast == ai::ELITE_CAMP_MAX_RAYS);
        CHECK(walls.HiddenLevel() == 35);
        CHECK(walls.Bars(20, blocked));
        CHECK(cast == 8);
        std::cout << "  [PASS] camp rays: a clear one bars, 8 at most\n";
    }

    std::cout << "All point-danger gate checks PASSED!\n";
    return 0;
}
