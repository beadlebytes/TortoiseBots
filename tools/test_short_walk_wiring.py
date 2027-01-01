"""AiPlayerbot.ShortWalkGuardsFirst: the real loop asks through ShortWalk::Allowed, and the key is read live and documented."""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
KEY = "AiPlayerbot.ShortWalkGuardsFirst"


def read(path):
    return (ROOT / path).read_text(encoding="utf-8")


def body(code, start):
    begin = code.index(start)
    return code[begin:code.index("\n}\n", begin)]


class ShortWalkWiringTest(unittest.TestCase):
    def test_the_loop_asks_both_through_the_policy(self):
        pick = body(read("ai/playerbot/strategy/actions/ChooseTravelTargetAction.cpp"),
                    "static TortoiseBots::NearStay::Quiet WanderOnEmptyPick(")
        self.assertIn("bool const guardsFirst = SW::GuardsFirst().load(std::memory_order_relaxed) != 0;", pick)
        self.assertRegex(pick, r"if \(!SW::Allowed\(guardsFirst, guardsClose, hasPath\)\)\s+continue;")
        guards = pick[pick.index("auto const guardsClose = [&]"):pick.index("auto const hasPath = [&]")]
        path = pick[pick.index("auto const hasPath = [&]"):pick.index("SW::Allowed(")]
        self.assertRegex(guards, r"bool const closed = GuardsCloseStand\(spot, bot\);[^}]*return closed;")
        self.assertIn("botPos.GetPathTo(spot, bot)", path)
        self.assertIn("return path.size() >= 2 && spot.isPathTo(path, 3.0f);", path)
        self.assertEqual(pick.count("GetPathTo("), 1)
        # The place is drawn before either test, and a walk counts only once it began.
        self.assertLess(pick.rindex("rand_norm_f()"), pick.index("guardsClose = "))
        self.assertRegex(pick, r"if \(!MovementAction::LaunchLandWalk\(bot, spot\)\)\s+continue;\s+counts\.walks\.fetch_add\(1")

    def test_live_key_and_documented(self):
        host = body(read("host/BotHostAdapter.cpp"), "static void ReloadTurnCapKeys()")
        self.assertRegex(host, r'ReadLiveConfUint\("ShortWalkGuardsFirst", "' + re.escape(KEY) + r'"\)')
        self.assertIn("ShortWalk::GuardsFirst().exchange(guardsFirst)", host)
        self.assertIn("ShortWalk::TakeWindow()", read("host/BotHostAdapter.cpp"))
        for conf in ("conf/tortoise_bots.conf.dist", "ai/playerbot/aiplayerbot.conf.dist.in"):
            self.assertIn("# " + KEY + " = 0", read(conf))
        for doc in ("docs/server/settings/performance.md", "CHANGELOG.md"):
            self.assertIn(KEY, read(doc))


if __name__ == "__main__":
    unittest.main()
