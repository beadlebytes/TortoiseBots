"""A bot that is handed a point to walk to forgets its last errand first, and the walk test's lines show what was left.

    PYTHONUTF8=1 python -m pytest -q tools/test_leftover_errand_wiring.py
"""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def read(path):
    return (ROOT / path).read_text(encoding="utf-8")


def body(text, start, end="\n}\n"):
    part = text[text.index(start):]
    return part[:part.index(end)]


WALK = read("commands/WalkTest.cpp")
MANAGER = read("runtime/BotManager.cpp")
TRAVEL = read("ai/playerbot/strategy/actions/MoveToTravelTargetAction.cpp")
UNSTUCK = read("ai/playerbot/strategy/actions/UnstuckAction.cpp")
MOVES = read("ai/playerbot/strategy/actions/MovementActions.cpp")


class LeftoverErrandWiring(unittest.TestCase):
    def test_the_director_drops_the_old_trip(self):
        steer = body(MANAGER, "::Player* DirectorSteer(")
        self.assertLess(steer.index("target->SetTarget("), steer.index("ServiceTrip::DropOld(ai, target);"))
        self.assertIn("new ai::TemporaryTravelDestination(point)", steer)  # never an errand of its own

    def test_the_walk_test_drops_it_with_every_goal(self):
        give = body(WALK, "    void GiveTarget(", "\n    }\n")
        self.assertLess(give.index("CleanStart("), give.index("ServiceTrip::DropErrand(ai, target);"))  # logged first
        self.assertLess(give.index("target->SetTarget("), give.index("ServiceTrip::DropErrand(ai, target);"))

    def test_the_arrival_rule_is_the_tested_one(self):
        self.assertIn("ServiceTripAtPoint(purpose, entry,", body(TRAVEL, "::CheckServiceArrival("))

    def test_a_reset_in_a_fight_keeps_the_errand(self):
        self.assertNotIn("DropErrand", UNSTUCK)
        self.assertNotIn("DropOld", UNSTUCK)
        self.assertIn('"future travel purpose", keptPurpose);', UNSTUCK)
        self.assertIn('"future travel purpose", combatKeptPurpose);', UNSTUCK)

    def test_every_drop_asks_whether_it_parks(self):
        self.assertEqual(TRAVEL.count("DropParksPurpose("), 1)
        self.assertEqual(UNSTUCK.count("DropParksPurpose("), 2)
        # and the answer decides: right after it the keys are shut, nowhere else in these files
        for text, flags in ((TRAVEL, ["parks"]), (UNSTUCK, ["parks", "combatParks"])):
            shut = re.findall(r'if \((\w+)\)\n\s+\{\n(?:\s+std::string const parkKey = [^\n]*\n)?'
                              r'\s+SET_AI_VALUE2\(bool, "no active travel destinations"', text)
            self.assertEqual(shut, flags)
            self.assertEqual(text.count('SET_AI_VALUE2(bool, "no active travel destinations"'), len(flags))
        for text in (TRAVEL, UNSTUCK):  # asked before the target, and with it the point, is gone
            for m in re.finditer(r"DropParksPurpose\(", text):
                self.assertIn("sTravelMgr.SetNullTravelTarget(", text[m.start():m.start() + 400])

    def test_every_wait_says_who_set_it(self):
        self.assertEqual(re.findall(r"SetNextTeleport\(.*NextTeleportBy::(\w+)\)", MOVES), ["Passive", "Hop", "Far"])
        self.assertEqual(re.findall(r"lastMove\.nextTeleport = (?!0;)", MOVES), [])

    def test_the_lines_show_it(self):
        left = body(WALK, "    std::string Leftovers(", "\n    }\n")
        self.assertIn(" target=%d entry=%d ", WALK)
        for field in ("purpose=[", "conditions=", "nextteleport="):
            self.assertIn(field, left)
            self.assertIn(field.rstrip("=["), read("CHANGELOG.md"))


if __name__ == "__main__":
    unittest.main()
