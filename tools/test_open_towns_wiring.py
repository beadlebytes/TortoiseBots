"""Neutral towns in one side's home land (runtime/OpenTowns.h, rules in test_town_crowd.cpp): where the code asks about them."""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]


def read(path):
    return (ROOT / path).read_text(encoding="utf-8")


CODE = read("runtime/BotManager.cpp")


class OpenTownsWiringTest(unittest.TestCase):
    def test_every_player_and_anchor_says_where_he_stands(self):
        # The planner's list, and the player looked up again at the landing: both kinds.
        self.assertEqual(CODE.count("openTown = OpenTowns::Store::Instance().Of("), 2)
        fill = CODE.index("nearPlayers[i].openTown = ")
        self.assertLess(CODE.index("nearWhere.push_back({TestAnchorArea"), fill)
        self.assertLess(CODE.index("NearStaySettings(turnNowMs)", CODE.index("std::vector<TownCrowd::Where> nearWhere")), fill)
        self.assertLess(fill, CODE.index("DirectorOwnLand(nearPlayers[i])"))

    def test_the_director_asks_the_home_land_rule_in_one_place(self):
        # The raw flags: their owner, the paper spots (a bot's own home) and the landing for an event.
        lines = [line for line in CODE.splitlines() if "enemyHomeH" in line and "bool levelKnown" not in line]
        self.assertEqual(len(lines), 4, lines)

    def test_the_list_goes_with_the_split(self):
        self.assertIn("OpenTowns::Store::Instance().Set(T::OpenIds(conf.towns, conf.neutralSplit));", CODE)

    def test_a_goal_in_the_town_is_for_a_bot_that_stands_there(self):
        for path, count in (("ai/playerbot/strategy/actions/ChooseTravelTargetAction.cpp", 1), ("runtime/DowntimeService.cpp", 1),
                            ("ai/playerbot/TravelMgr.cpp", 1)):
            self.assertEqual(len(re.findall(r"!(?:travelInfo|info)\.IsInOpenTownOf\(", read(path))), count, path)
        self.assertNotIn("OpenTowns", read("ai/playerbot/WorldPosition.cpp"))  # the rule itself is as it was

    def test_the_line_is_documented(self):
        self.assertIn("open town left bot=", CODE)
        self.assertIn("open town left bot=", read("docs/server/settings/logging.md"))


if __name__ == "__main__":
    unittest.main()
