"""AiPlayerbot.LivingNearGuardYd: every way a bot is sent to a player asks for goals and spots of its own side.

The rules are tested in test_far_park_policy.cpp, test_empty_town.cpp and test_population_director.cpp; this checks where
BotManager uses them."""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
KEY = "AiPlayerbot.LivingNearGuardYd"


def read(path):
    return (ROOT / path).read_text(encoding="utf-8")


CODE = read("runtime/BotManager.cpp")


def body(start):
    begin = CODE.index(start)
    return CODE[begin:CODE.index("\n}\n", begin)]


class NearGuardWiringTest(unittest.TestCase):
    def test_marks_are_made_with_the_nodes_and_again_on_a_change(self):
        build = body("void DirectorBuildStep()")
        self.assertLess(build.index("FillMobLevels("), build.index("MarkGuardedNodes(NearGuardYd())"))
        self.assertLess(build.index("ListLinkWay("), build.index("MarkGuardedNodes(NearGuardYd())"))
        self.assertLess(build.index("MarkGuardedNodes(NearGuardYd())"), build.index("d.built = true"))
        settings = body("NearStayConf const& NearStaySettings(uint32_t nowMs)\n{")
        self.assertIn("s_director.built && guardYd != s_director.guardYd", settings)
        self.assertIn("MarkGuarded(n, d.guardYd);", CODE)  # an extra landing point found later
        self.assertIn("MarkGuardedLink(d.linkWays.back(), d.guardYd);", CODE)  # ... and its way in

    def test_the_wake_uses_the_bots_side_everywhere(self):
        wake = body("bool BotManager::WakeFarParkedNear(")
        self.assertIn("FarPark::SideOf(horde)", wake)
        self.assertIn("nearConf.maxHeightYd, side);", wake)
        paper = body("bool BotManager::WakeFarParkedAtPaper(")
        self.assertEqual(paper.count("FarPark::SideOf(horde)"), 2)
        self.assertIn("F::Closed(n, F::SideOf(horde))", body("bool FlashPaperNode("))
        self.assertIn("nearConf.spots.on, {}, side);", wake)
        self.assertIn("nearConf.spots.on, record, side);", wake)

    def test_a_side_without_a_goal_skips_only_that_bot(self):
        self.assertIn("answer = view.guarded ? -2 : -1;", CODE)
        self.assertIn("return d.guardYd > 0.0f ? FarPark::SideOf(donor.horde) : FarPark::Side::Any;",
                      re.sub(r"\s+", " ", CODE).replace("{ return", "return"))

    def test_walking_bots_ask_too(self):
        self.assertIn("farLod ? DirectorNearFitCheck : DirectorFitCheck, sideOk, wayOk, otherOk, &walkersLeft);", CODE)
        self.assertRegex(CODE, r"d\.guardYd > 0\.0f \? clearGoals\[\{move\.playerIndex, move\.guid\}\] :\s+"
                         r"goals\.pick\[move\.horde \? 1 : 0\]")

    def test_a_place_nobody_can_land_at_does_not_stay_short(self):
        self.assertIn("d.noLanding.Holds(nearPlayers[playerIndex])", CODE)
        self.assertIn("d.noLanding.Judge(rest, plan);", CODE)
        self.assertRegex(CODE, r"if \(WakeFarParkedNear\(wake\.bot, wake\.player, nowMs\)\)\s+\{\s+d\.noLanding\.Clear")

    def test_the_zone_plan_asks_too(self):
        self.assertIn("FarPark::Closed(d.flashNodes[zoneIt->second.index[n]], side)", CODE)

    def test_the_index_question_skips_neutral_bruisers(self):
        world = read("ai/playerbot/WorldPosition.cpp")
        begin = world.index("bool WorldPosition::IsNearGuardPostAgainst(")
        self.assertIn("!guard.neutralBruiser", world[begin:world.index("\n}\n", begin)])

    def test_live_key_outside_the_big_config_and_documented(self):
        self.assertNotIn("LivingNearGuardYd", read("ai/playerbot/PlayerbotAIConfig.h"))
        self.assertIn("# " + KEY + " = 0", read("conf/tortoise_bots.conf.dist"))
        self.assertIn(KEY, read("docs/server/settings/logging.md"))
        self.assertIn(KEY, read("CHANGELOG.md"))


if __name__ == "__main__":
    unittest.main()
