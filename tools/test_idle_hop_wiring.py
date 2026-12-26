"""AiPlayerbot.LivingWaitJumpShare: where the hop of a waiting bot starts, turns, lands and is counted.

The rules and the line are tested in test_idle_hop_policy.cpp."""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
BOT = ROOT / "ai" / "playerbot"
KEYS = ("AiPlayerbot.LivingWaitJumpShare", "AiPlayerbot.LivingWaitJumpEverySec")


def read(path):
    return path.read_text(encoding="utf-8")


def body(text, start, end="\n}\n"):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


AI = read(BOT / "PlayerbotAI.cpp")
MOVE = read(BOT / "strategy/actions/MovementActions.cpp")
TRAVEL = read(BOT / "strategy/actions/TravelJump.cpp")
HOST = read(ROOT / "host/BotHostAdapter.cpp")


class IdleHopWiringTest(unittest.TestCase):
    def test_every_reason_is_filled_in(self):
        facts = body(TRAVEL, "IH::Facts HopFacts(", "\n    }\n")
        for name in ("shown", "combat", "mounted", "water", "casting", "seated", "trading", "duel", "moving", "held", "playerNear"):
            self.assertEqual(facts.count("f.%s = " % name), 1, name)

    def test_a_left_over_burst_blocks_no_hop(self):
        self.assertIn("(TJ::Cfg().on.load(std::memory_order_relaxed) && State(ai).inBurst)", body(TRAVEL, "IH::Facts HopFacts(", "\n    }\n"))

    def test_never_without_a_turn(self):
        hop = body(TRAVEL, "bool Hop(", "\n    }\n")
        self.assertLess(hop.index("kSpinMinAirMs"), hop.index("jump->Execute(e)"))
        self.assertLess(hop.index("jump->Execute(e)"), hop.index("StartTurn("))
        self.assertIn("if ((travelJump || idleHop) && !goodLanding)", MOVE)

    def test_hop_is_on_the_spot_and_no_idle_jump(self):
        self.assertIn('Event e("idle hop", "hop");', TRAVEL)
        self.assertIn('bool const idleHop = options == "hop";', MOVE)
        self.assertIn('options == "inplace" || idleHop)', MOVE)
        self.assertRegex(MOVE, r"if \(!travelJump && !idleHop && [^\n]*\n\s+TravelJumpNoteStillJump\(")

    def test_turned_home_before_the_landing_goes_out(self):
        self.assertIn("HopState(ai).spin", body(TRAVEL, "void ai::TravelJumpBeforeLanding("))
        self.assertLess(AI.index("ai::TravelJumpBeforeLanding(this)"), AI.index("ShowJumpMove(bot, MSG_MOVE_FALL_LAND"))
        self.assertLess(AI.index("ShowJumpMove(bot, MSG_MOVE_FALL_LAND"), AI.index("ai::IdleHopDrive(this"))

    def test_counted_where_a_player_gets_it(self):
        self.assertRegex(body(AI, "bool ShowJumpMove("), r"if \(players\)\n\s+IdleHopSeen\(bot, kind\);")

    def test_the_engine_never_waits_less(self):
        self.assertRegex(AI, r"if \(hopDelay > aiInternalUpdateDelay\)\n\s+SetAIInternalUpdateDelay\(hopDelay\);")

    def test_turns_come_in_time(self):
        self.assertIn("ai::IdleHopTurnWaitMs(stepAi, ai::TravelJumpTurnWaitMs(stepAi, aiDelayMs))",
                      read(ROOT / "runtime/BotManager.cpp"))

    def test_live_keys_outside_the_big_config(self):
        self.assertNotIn("LivingWaitJump", read(BOT / "PlayerbotAIConfig.h"))
        self.assertIn("ai::IdleHopReloadConfig();", HOST)
        self.assertIn("ai::IdleHopPolicy::TakeLine(", HOST)
        conf = read(ROOT / "conf/tortoise_bots.conf.dist")
        for key in KEYS:
            self.assertIn('"%s"' % key, TRAVEL)
            self.assertIn("# %s = 0" % key, conf)
        self.assertIn("### Hops while waiting line (`%s`)" % KEYS[0], read(ROOT / "docs/server/settings/logging.md"))


if __name__ == "__main__":
    unittest.main()
