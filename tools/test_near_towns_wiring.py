"""AiPlayerbot.LivingNearTowns: where BotManager uses the rules of runtime/TownCrowd.h (tested in test_town_crowd.cpp)."""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
KEYS = ("LivingNearTowns", "LivingNearTownHoldYd", "LivingNearTownAnchors", "LivingNearNeutralSplit")


def read(path):
    return (ROOT / path).read_text(encoding="utf-8")


CODE = read("runtime/BotManager.cpp")
CONF = read("conf/tortoise_bots.conf.dist")


class NearTownsWiringTest(unittest.TestCase):
    def test_an_empty_list_leaves_the_old_way(self):
        self.assertRegex(CODE, r"nearConf\.towns\.on \? townBand\(i\) : D::BandFor\(")
        self.assertIn("ofMin = nearConf.towns.on ? band.min : 0;", CODE)
        self.assertIn('"AiPlayerbot.LivingNearTowns", "")', CODE)
        self.assertIn('"AiPlayerbot.LivingNearTownAnchors", "")', CODE)
        # A filled one: the old three are not read.
        begin = CODE.index("if (s_nearStay.towns.on)")
        self.assertLess(begin, CODE.index("ReadCityCrowd(", begin))
        self.assertIn("else", CODE[begin:CODE.index("ReadCityCrowd(", begin)])

    def test_every_player_has_a_place(self):
        self.assertEqual(CODE.count("nearPlayers.push_back("), CODE.count("nearWhere.push_back("))

    def test_both_planners_use_one_order(self):
        for path in ("runtime/PopulationDirector.h", "runtime/FarParkPolicy.h"):
            self.assertEqual(len(re.findall(r"ServedFirst\(players\[a\], players\[b\]\)", read(path))), 1, path)

    def test_a_toss_is_used_up_only_by_a_bot_that_came(self):
        # Walking: after the steer was accepted. Parked: after the landing, and a failed one throws it away.
        steer = CODE.index("D::NearMove const& move : nearMoves")
        came = CODE.index("d.tosses.Came(p.guid, move.toss, move.horde);")
        self.assertLess(CODE.index("D::DonorSteerNull);", steer), came)
        self.assertRegex(CODE, r"(?s)if \(WakeFarParkedNear\(wake\.bot, wake\.player, nowMs\)\)\s*\{[^}]*d\.tosses\.Came\(wake"
                               r"[^}]*\}\s*else if[^{]*\{[^}]*d\.tosses\.Failed\(wake")
        self.assertEqual(CODE.count("d.tosses.Came("), 2)
        self.assertEqual(CODE.count("d.tosses.Failed("), 1)
        # Tossed after the anchors stood aside, and what the walking ones left open goes to the parked ones.
        self.assertLess(CODE.index("FarPark::AnchorYields(nearPlayers);"), CODE.index("d.tosses.Fill("))
        self.assertLess(came, CODE.index("rest[i].wish.tosses = d.tosses.Open("))

    def test_settings_are_documented_and_off(self):
        logging = read("docs/server/settings/logging.md")
        for key in KEYS:
            self.assertIn("AiPlayerbot." + key, CONF)
            self.assertIn("AiPlayerbot." + key, logging)
            self.assertNotRegex(CONF, r"(?m)^AiPlayerbot\." + key + r"\s*=")

    def test_no_town_in_the_code(self):
        rules = read("runtime/TownCrowd.h")
        for name in ("Stormwind", "Goldshire", "Booty", "1519"):
            self.assertNotIn(name, rules)


if __name__ == "__main__":
    unittest.main()
