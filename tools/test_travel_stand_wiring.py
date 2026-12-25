"""AiPlayerbot.TravelStandCountSec: with 0 a trip counts its failed moves the old way, above 0 standing keeps the count.

The rules and the line are tested in test_travel_stand.cpp; this checks where MoveToTravelTargetAction uses them."""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
BOT = ROOT / "ai" / "playerbot"
KEY = "AiPlayerbot.TravelStandCountSec"
CPP = "bool MoveToTravelTargetAction::"


def read(path):
    return path.read_text(encoding="utf-8")


CODE = read(BOT / "strategy/actions/MoveToTravelTargetAction.cpp")


def body(name):
    start = CODE.index(CPP + name + "(")
    return CODE[start:CODE.index("\n}\n", start)]


class TravelStandWiringTest(unittest.TestCase):
    def test_only_the_policy_takes_a_failure_off(self):
        self.assertEqual(CODE.count("DecRetry(true)"), 1)
        self.assertRegex(CODE, r"else if \(TS::TakesFailureOff\(standMove, standSec\)\)\n\s+target->DecRetry\(true\);")

    def test_every_teleport_looks_out_of_sight_range(self):
        for name, places in (("TryRescueServiceTrip", ("botPos", "location", "landing")),
                             ("TryRescueStuckTravel", ("botPos", "location", "landing"))):
            code = body(name)
            before = code[:code.index("bot->TeleportTo(")]
            for place in places:
                self.assertIn("RescueSeen(%s)" % place, before, name)
            self.assertNotIn("reactDistance", code, name)
        step = body("TryStepTowardTarget")
        self.assertIn("!RescueSeen(botPos)", step)
        self.assertIn("!RescueSeen(hop)", step)

    def test_sight_is_flat_and_the_old_check_is_not(self):
        self.assertIn("ai::PlayerInFlatSight(bot, pos, ", CODE)
        code = read(BOT / "PlayerbotAI.cpp")
        self.assertEqual(code.count("return AnyPlayerWithin(bot, pos, range, false);"), 1)
        self.assertEqual(code.count("return AnyPlayerWithin(bot, pos, range, true);"), 1)

    def test_both_landings_are_checked(self):
        code = body("TryRescueStuckTravel")
        self.assertEqual(len(re.findall(r"RescueSeen\(landing\)", code)), 2)

    def test_watched_step_is_asked_and_remembered(self):
        code = body("TryRescueStuckTravel")
        self.assertTrue(code.index("stands.MayStep(") < code.index("TryStepTowardTarget(") < code.index("stands.Stepped(") <
            code.index("SetRetry(true, 1)"))

    def test_the_three_ways_to_give_up_are_counted(self):
        self.assertEqual(CODE.count("stands.GaveUp("), 3)
        dropped = CODE.index('"TravelTargetDropped"')
        self.assertIn("if (!setAside)\n                stands.GaveUp(", CODE[dropped:dropped + 300])

    def test_live_key_outside_the_big_config(self):
        self.assertNotIn("TravelStandCountSec", read(BOT / "PlayerbotAIConfig.h"))
        host = read(ROOT / "host/BotHostAdapter.cpp")
        self.assertIn('"%s"' % KEY, host[host.index("static void ReloadTurnCapKeys()"):])
        self.assertIn("TS::TakeLine(TS::Counters()", host)

    def test_documented_off(self):
        self.assertIn("# %s = 0" % KEY, read(BOT / "aiplayerbot.conf.dist.in"))
        docs = read(ROOT / "docs/server/settings/world-population.md")
        self.assertIn("**Default:** `0`", docs[docs.index("### `%s`" % KEY):])
        self.assertIn("TortoiseBots: travel stands (", read(ROOT / "docs/server/settings/logging.md"))


if __name__ == "__main__":
    unittest.main()
