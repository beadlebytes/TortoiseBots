"""AiPlayerbot.JumpSearchSpots: with 0 the jump search makes the old calls, above 0 the walk is asked first.

The rules and the line are tested in test_jump_search_policy.cpp; this checks where JumpAction uses them."""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
BOT = ROOT / "ai" / "playerbot"
KEY = "AiPlayerbot.JumpSearchSpots"


def read(path):
    return path.read_text(encoding="utf-8")


def body(text, start, end="\n}\n"):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


CODE = read(BOT / "strategy/actions/MovementActions.cpp")
EXECUTE = body(CODE, "bool JumpAction::Execute(")
RANDOM = body(CODE, "WorldPosition JumpAction::GetPossibleJumpStartForInRange(")
PATH = body(CODE, "WorldPosition JumpAction::GetPossibleJumpStartFor(")
FASTER = body(CODE, "bool JumpAction::IsJumpFasterThanWalking(")


class JumpSearchWiringTest(unittest.TestCase):
    def test_walk_is_asked_first_and_only_when_limited(self):
        gate = EXECUTE.index("if (inReach && JS::Limited(searchSpots, byCommand))")
        walk = EXECUTE.index("JumpPath(src, dest, bot, true)")
        search = EXECUTE.index("GetPossibleJumpStartForInRange(")
        self.assertTrue(gate < walk < search)
        self.assertEqual(EXECUTE.count("JumpPath("), 1)

    def test_same_walk_and_same_length_as_the_check_after_the_search(self):
        self.assertIn("JumpPath(src, dest, jumper, true)", FASTER)
        self.assertIn("pathLengthWalk > JumpSearchPolicy::kShortWalkYd && ", FASTER)

    def test_tome_keeps_the_old_search(self):
        self.assertIn('bool const byCommand = options == "tome";', EXECUTE)
        self.assertIn("JS::LimitsFor(searchSpots, byCommand)", EXECUTE)

    def test_limits_are_used(self):
        self.assertIn("search.PointAllowed(tries)", RANDOM)
        self.assertIn("search.SpotAllowed(attempts)", RANDOM)
        self.assertEqual(PATH.count("search.PathTestAllowed(testsBefore)"), 2)
        # the tests from where the bot stands have no limit
        self.assertLess(PATH.rindex("CanJumpTo(src, dest"), PATH.index("PathTestAllowed("))

    def test_every_end_is_counted(self):
        for end, times in (("ShortWalk", 1), ("NoSpot", 1), ("WalkingFaster", 1), ("Went", 2), ("MoveRefused", 2)):
            self.assertEqual(EXECUTE.count("JS::End::" + end), times, end)

    def test_live_key_outside_the_big_config(self):
        self.assertNotIn("JumpSearchSpots", read(BOT / "PlayerbotAIConfig.h"))
        self.assertIn('"%s"' % KEY, read(BOT / "strategy/actions/TravelJump.cpp"))
        self.assertIn("ai::JumpSearchReloadConfig();", read(ROOT / "host/BotHostAdapter.cpp"))

    def test_documented_off(self):
        self.assertIn("#%s = 0" % KEY, read(BOT / "aiplayerbot.conf.dist.in"))
        docs = read(ROOT / "docs/server/settings/performance.md")
        self.assertIn("**Default:** `0`", docs[docs.index("### `%s`" % KEY):])
        self.assertIn("TortoiseBots: jump searches (", read(ROOT / "docs/server/settings/logging.md"))


if __name__ == "__main__":
    unittest.main()
