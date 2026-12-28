"""AiPlayerbot.FlightPlanGoalYd: a flight plan counts only for the goal it was made for.

The rule and the line are tested in test_flight_plan_goal.cpp; this checks where MoveToTravelTargetAction uses them."""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
BOT = ROOT / "ai" / "playerbot"
KEY = "AiPlayerbot.FlightPlanGoalYd"


def read(path):
    return path.read_text(encoding="utf-8")


CODE = read(BOT / "strategy/actions/MoveToTravelTargetAction.cpp")


class FlightPlanGoalWiringTest(unittest.TestCase):
    def test_the_goal_is_stored_wherever_a_plan_is_made(self):
        made = 'SET_AI_VALUE2(int32, "manual int", "flight to node", (int32)toNode);\n'
        self.assertEqual(CODE.count(made), 1)
        self.assertTrue(CODE[CODE.index(made) + len(made):].lstrip().startswith("StoreFlightGoal(ai, target, location);"))

    def test_the_check_comes_before_the_walk_reads_the_plan(self):
        move = CODE[CODE.index("bool MoveToTravelTargetAction::Execute("):]
        self.assertLess(move.index("DropForeignFlightPlan("), move.index("ReadFlightPlan("))
        self.assertLess(move.index("DropForeignFlightPlan("), move.index("TryBoardFlightToTarget("))

    def test_the_setting(self):
        self.assertIn("# %s = 0" % KEY, read(BOT / "aiplayerbot.conf.dist.in"))
        self.assertIn('ReadLiveConfUint("FlightPlanGoalYd", "%s")' % KEY, read(ROOT / "host/BotHostAdapter.cpp"))
        self.assertNotIn("FlightPlanGoalYd", read(BOT / "PlayerbotAIConfig.h"))


if __name__ == "__main__":
    unittest.main()
