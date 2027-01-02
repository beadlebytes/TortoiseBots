"""The walk test's quiet world (WalkTestQuietPolicy.h): every end of a run wakes the anchors and gives every walker back.

    PYTHONUTF8=1 python -m pytest -q tools/test_walktest_quiet_wiring.py
"""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def read(path):
    return (ROOT / path).read_text(encoding="utf-8")


def body(text, start, end="\n    }\n"):
    part = text[text.index(start):]
    return part[:part.index(end)]


WALK = read("commands/WalkTest.cpp")
MANAGER = read("runtime/BotManager.cpp")


class WalkTestQuietWiring(unittest.TestCase):
    def test_every_end_of_a_run_wakes_the_anchors(self):
        self.assertIn("TestAnchor::Sleep(false);", body(WALK, "    void StopRun("))
        self.assertEqual(WALK.count("TestAnchor::Sleep(true)"), 1)
        self.assertEqual(WALK.count("run = Run();"), 1)  # a run ends nowhere else

    def test_the_end_line_counts_what_the_stop_left(self):
        stop = body(WALK, "    void StopRun(")
        self.assertLess(stop.index("GiveBack(test);"), stop.index('QuietLine("end"'))
        self.assertLess(stop.index("run.tests.clear();"), stop.index('QuietLine("end"'))

    def test_owed_bots_are_looked_after_without_a_run(self):
        update = body(WALK, "void UpdateWalkTest(", "\n}\n")
        self.assertLess(update.index("ReturnOwed("), update.index("if (!run.active)\n        return;"))

    def test_a_new_run_ends_the_lines_of_the_last_one(self):
        start = WALK[WALK.index('if (sub == "start")'):]
        self.assertLess(start.index("AfterRun().on = false;"), start.index("if (run.quiet.on)"))

    def test_an_owed_bot_is_put_off_only_once(self):
        self.assertIn("test.quiet && !waited && online && !Landed(online)", body(WALK, "    void GiveBack("))
        self.assertIn("GiveBack(test, true);", body(WALK, "    void ReturnOwed("))

    def test_a_lent_bot_is_free_before_it_parks_and_goes_to_paper_if_it_cannot(self):
        back = body(WALK, "    void GiveBack(")
        self.assertLess(back.index("SetForced(false)"), back.index("ParkLentBot("))
        self.assertLess(back.index("ResetStrategies()"), back.index("ParkLentBot("))
        self.assertLess(back.index("EndHold(test);"), back.index("ParkLentBot("))
        self.assertLess(back.index("ParkLentBot("), back.index("bot->TeleportTo(test.originMap"))

    def test_nothing_is_lent_or_cleared_with_the_switch_off(self):
        start = body(WALK, "    bool StartTest(")
        self.assertIn("FindBot(run, pair, fromPaper)", start)
        find = body(WALK, "    ::Player* FindBot(")
        self.assertIn("if (!run.quiet.on)\n            return BorrowBot(run, pair, avoid, true, true);", find)
        self.assertLess(find.index("if (!run.quiet.on)"), find.index("LendBot("))
        self.assertRegex(start, r"if \(run\.quiet\.on\)[^\n]*\n\s*ai->ClearStrategies\(BotState::BOT_STATE_REACTION\);")

    def test_one_place_says_which_parked_bot_is_claimed(self):
        self.assertIn("FarParkClaimed(", body(MANAGER, "::Player* BotManager::LendFarParked(", "\n}\n"))
        self.assertIn("FarParkClaimed(", body(MANAGER, "void BotManager::FarParkTick(", "\n}\n"))

    def test_sleeping_anchors_count_as_none_and_let_planned_wakes_go(self):
        self.assertRegex(MANAGER, r"uint32_t TestAnchor::Count\(\)\n\{\n    return s_anchorsAsleep\.load\([^)]*\) \? 0 :")
        self.assertIn("if (index >= TestAnchor::Count())\n        return false;", MANAGER)


if __name__ == "__main__":
    unittest.main()
