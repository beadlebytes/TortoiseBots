"""AiPlayerbot.LongSearchNodes: a second try with more room for a way the path search gives up on.

    PYTHONUTF8=1 python -m pytest -q tools/test_long_search_wiring.py
"""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def read(path):
    return (ROOT / path).read_text(encoding="utf-8")


WORLDPOS = read("ai/playerbot/WorldPosition.cpp")


def body(head):
    text = WORLDPOS[WORLDPOS.index(head):]
    return text[:text.index("\n}\n")]


WALK = body("std::vector<WorldPosition> WorldPosition::getPathFromPath(")


class LongSearchWiring(unittest.TestCase):
    def test_every_finder_of_a_second_try_gets_the_room(self):
        make = WORLDPOS[WORLDPOS.index("std::unique_ptr<PathFinder> MakePathFinder("):]
        make = make[:make.index("\n    }\n")]
        self.assertIn("LongSearch::Try::Current()", make)
        self.assertIn("finder->SetLongSearch(", make)
        self.assertEqual(WORLDPOS.count("make_unique<PathFinder>("), 2)
        self.assertEqual(make.count("make_unique<PathFinder>("), 2)

    def test_first_walk_has_no_time_limit_and_no_open_try(self):
        self.assertLess(WALK.index("walk(fullPath, 0)"), WALK.index("LongSearch::Try const longTry("))
        self.assertIn("if (!wholeWay || cut)\n        return fullPath;", WALK)

    def test_counted_also_when_off(self):
        self.assertIn("minLeftYd) || !nodes)\n        return fullPath;", WALK)

    def test_only_a_second_answer_that_arrives_counts(self):
        self.assertIn("    if (won)\n        return longPath;\n    LastPathStepType() = firstType;", WALK)
        self.assertTrue(WALK.rstrip().endswith("return fullPath;"))

    def test_settings_are_live_and_written_down(self):
        host = read("host/BotHostAdapter.cpp")
        keys = host[host.index("static void ReloadTurnCapKeys()"):]
        keys = keys[:keys.index("\n}\n")]
        conf, docs, log = (read(p) for p in ("ai/playerbot/aiplayerbot.conf.dist.in",
            "docs/server/settings/world-population.md", "CHANGELOG.md"))
        for key, value in (("Nodes", 0), ("Corners", 16), ("MinLeftYd", 5), ("MaxMs", 40)):
            self.assertIn('ReadLiveConfUint("LongSearch%s", "AiPlayerbot.LongSearch%s"%s)' % (key, key, ", %d" % value if value else ""), keys)
            self.assertIn("\n# AiPlayerbot.LongSearch%s = %d\n" % (key, value), conf)
            self.assertIn("AiPlayerbot.LongSearch" + key, docs)
            self.assertIn("LongSearch" + key, log)
        self.assertIn("LS::TakeLine(LS::Counters()", host)
        self.assertIn("whole-way searches (", read("docs/server/settings/logging.md"))


if __name__ == "__main__":
    unittest.main()
