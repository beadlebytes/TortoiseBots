"""AiPlayerbot.EliteAvoidRetrySec: with 0 the step away from an elite makes the old calls, above 0 it stops and waits.

The rules and the line are tested in test_elite_step_away.cpp; this checks where AvoidEliteAction uses them."""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
BOT = ROOT / "ai" / "playerbot"
KEY = "AiPlayerbot.EliteAvoidRetrySec"


def read(path):
    return path.read_text(encoding="utf-8")


CODE = read(BOT / "strategy/actions/MovementActions.cpp")
START = CODE.index("bool AvoidEliteAction::Execute(")
EXECUTE = CODE[START:CODE.index("\n}\n", START)]


class EliteStepAwayWiringTest(unittest.TestCase):
    def test_wait_comes_before_any_direction(self):
        wait = EXECUTE.index("if (first == SA::Round::kWait)")
        loop = EXECUTE.index("for (int i = first; i < SA::kDirections; ++i)")
        self.assertTrue(EXECUTE.index("round.Begin(place, nowMs, retrySec)") < wait < loop < EXECUTE.index("MoveTo("))
        self.assertEqual(EXECUTE.count("MoveTo("), 1)

    def test_stop_is_asked_only_after_a_failed_direction(self):
        self.assertLess(EXECUTE.index("MoveTo("), EXECUTE.index("SA::StopAfter(i, stopAtUs, nowUs)"))
        self.assertIn("SA::StopAtUs(retrySec, ", EXECUTE)

    def test_every_end_is_counted_once(self):
        for end in ("Moved", "Stopped", "AllBlocked"):
            self.assertEqual(EXECUTE.count("SA::End::" + end), 1, end)

    def test_a_stopped_turn_writes_no_failed_row(self):
        self.assertEqual(EXECUTE.count("EliteMeetingRow::Failed"), 1)
        self.assertLess(EXECUTE.index("round.AllBlocked("), EXECUTE.index("EliteMeetingRow::Failed"))

    def test_live_key_outside_the_big_config(self):
        self.assertNotIn("EliteAvoidRetrySec", read(BOT / "PlayerbotAIConfig.h"))
        host = read(ROOT / "host/BotHostAdapter.cpp")
        self.assertIn('"%s"' % KEY, host[host.index("static void ReloadTurnCapKeys()"):])
        self.assertIn("SA::TakeLine(SA::Counters()", host)

    def test_documented_off(self):
        self.assertIn("# %s = 0" % KEY, read(BOT / "aiplayerbot.conf.dist.in"))
        docs = read(ROOT / "docs/server/settings/performance.md")
        self.assertIn("**Default:** `0`", docs[docs.index("### `%s`" % KEY):])
        self.assertIn("TortoiseBots: elite step away (", read(ROOT / "docs/server/settings/logging.md"))


if __name__ == "__main__":
    unittest.main()
