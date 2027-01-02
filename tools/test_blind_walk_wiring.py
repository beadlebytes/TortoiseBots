"""AiPlayerbot.BlindWalkLineSec: every walk DispatchMovement sends is counted once, and counting changes no walk.

    PYTHONUTF8=1 python -m pytest -q tools/test_blind_walk_wiring.py
"""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def read(path):
    return (ROOT / path).read_text(encoding="utf-8")


def body(text, start):
    i = text.index(start)
    return text[i:text.index("\n}\n", i)]


MOVES = read("ai/playerbot/strategy/actions/MovementActions.cpp")
MAIN = body(MOVES, "bool MovementAction::DispatchMovement(")
COUNT = body(MOVES, "static void CountWalkSent(")
HOST = read("host/BotHostAdapter.cpp")


class BlindWalkWiring(unittest.TestCase):
    def test_every_walk_sent_is_counted_once(self):
        # Three ways end in a sent walk: the plain single point, the checked one, and the launch.
        self.assertEqual(MAIN.count("return true;"), 3)
        self.assertEqual(MOVES.count("CountWalkSent("), 4)  # and the function itself
        for part in MAIN.split("return true;")[:3]:
            self.assertEqual(part.count("CountWalkSent("), 1)

    def test_only_after_the_launch_and_with_the_final_points(self):
        launch = MAIN.index("init.Launch();")
        call = MAIN.index("CountWalkSent(ai, bot, botPos, course,")
        self.assertLess(launch, call)
        self.assertLess(MAIN.index("PutPathOnFloor("), call)
        self.assertLess(call, MAIN.index("if (onePath)", launch))  # before a second start changes the spline id

    def test_counting_changes_nothing(self):
        for word in ("bot->Set", "MovePoint", "StopMoving", "AI_VALUE", "setPath", "WaitFor", "TB_LOG"):
            self.assertNotIn(word, COUNT)
        self.assertLess(COUNT.index("BlindWalk::LineSec()"), COUNT.index("HasPlayerNearby"))  # off = nothing is done

    def test_the_goal_is_read_only_for_the_worst_walk(self):
        self.assertEqual(COUNT.count('"travel target"'), 1)
        self.assertLess(COUNT.index("WorstWalk().Wants("), COUNT.index('"travel target"'))
        self.assertLess(COUNT.index('"travel target"'), COUNT.index("WorstWalk().Offer("))

    def test_the_course_is_noted_where_the_path_is_put_together(self):
        self.assertEqual(MAIN.count("course.shift ="), 3)  # the third: a leg that starts where a kept route is taken up
        on_road = MAIN[MAIN.index("if (goals.empty())"):MAIN.index("ReplayStoredLeg(")]
        self.assertIn("course.onRoad = firstKept < path.size();", on_road)
        self.assertLess(MAIN.index("course.roadAt = firstKept;"), MAIN.index("if (goals.empty())"))
        self.assertRegex(on_road, r"path\.insert\(path\.begin\(\), botPos\);\s+course\.shift = 1;")
        joined = MAIN.index("replayPath.insert(")
        self.assertLess(MAIN.index("course.mapPoints = replayPath.size();"), joined)
        self.assertLess(MAIN.index(
            "course.shift = static_cast<std::ptrdiff_t>(replayPath.size()) - static_cast<std::ptrdiff_t>(replayedGoal + 1);"), joined)

    def test_setting_is_live_and_written_down(self):
        self.assertIn('ReadLiveConfUint("BlindWalkLineSec", "AiPlayerbot.BlindWalkLineSec", 300)', body(HOST, "static void ReloadTurnCapKeys()"))
        self.assertIn("\n# AiPlayerbot.BlindWalkLineSec = 300\n", read("ai/playerbot/aiplayerbot.conf.dist.in"))
        docs = read("docs/server/settings/logging.md")
        self.assertIn("### `AiPlayerbot.BlindWalkLineSec`", docs)
        self.assertIn("walks on saved points (", docs)
        self.assertIn("worst walk on saved points: ", docs)
        self.assertTrue(re.search(r"AiPlayerbot\.BlindWalkLineSec", read("CHANGELOG.md")))

    def test_links_are_read_under_the_graph_lock_and_not_on_the_walk(self):
        links = body(read("ai/playerbot/TravelNode.cpp"), "std::string TravelNodeMap::savedLinksUnder(")
        self.assertLess(links.index("m_nMapMtx, std::try_to_lock"), links.index("m_nodes"))
        self.assertNotIn("savedLinksUnder", MOVES)
        self.assertEqual(HOST.count("savedLinksUnder("), 1)


if __name__ == "__main__":
    unittest.main()
