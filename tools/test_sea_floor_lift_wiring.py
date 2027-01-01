"""AiPlayerbot.LiftWalkIntoWater: where the lift off the sea floor is used, and that 0 changes no way.

The rule is tested in test_sea_floor_lift_policy.cpp."""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]


def read(path):
    return (ROOT / path).read_text(encoding="utf-8")


POSITION = read("ai/playerbot/WorldPosition.cpp")
MOVES = read("ai/playerbot/strategy/actions/MovementActions.cpp")
HOST = read("host/BotHostAdapter.cpp")


class SeaFloorLiftWiringTest(unittest.TestCase):
    def test_one_lift_for_both(self):
        self.assertEqual(POSITION.count("SeaFloorLift::Lift("), 1)

    def test_only_an_accepted_way_from_dry_ground_is_lifted(self):
        self.assertEqual(MOVES.count("LiftWalkIntoWater(bot, path, tripEnd);"), 1)
        begin = MOVES.index("if (!hazardRewrote && ai::RouteReplayApplies(hazardRewrote,")
        accepted = MOVES.index("else if (ReplayStoredLeg(bot, botPos, path, goals, firstKept, replayedGoal, replayPath))", begin)
        call = MOVES.index("LiftWalkIntoWater(bot, path, tripEnd);", accepted)
        self.assertLess(MOVES.index("path = std::move(replayPath);", accepted), call)
        self.assertLess(call, MOVES.index("route replay kept the stored leg", accepted))

    def test_it_gets_the_end_of_the_move_not_of_the_way(self):
        self.assertIn("DispatchMovement(movePath, generatePath, masterWalking, endPos)", MOVES)

    def test_at_0_a_copy_is_lifted(self):
        begin = POSITION.index("ai::SeaFloorLift::LiftWalk(")
        body = POSITION[begin:POSITION.index("\n}\n", begin)]
        self.assertIn("if (change)\n        return LiftSeaFloorRoute(route, end, bot, true);\n"
                      "    std::vector<WorldPosition> copy = route;\n    return LiftSeaFloorRoute(copy, end, bot, true);", body)
        self.assertEqual(body.count("route,"), 3)  # the parameter, the first look, and the lift at 1

    def test_at_0_a_swimmers_way_ends_as_before(self):
        # The two swimmers' calls follow the setting; only LiftWalk, which changes nothing at 0, always asks for the whole way.
        on = "ai::SeaFloorLift::On().load(std::memory_order_relaxed) != 0);"
        self.assertEqual(POSITION.count("LiftSeaFloorRoute(retvec, end, bot, " + on), 1)
        self.assertEqual(POSITION.count("LiftSeaFloorRoute(route, end, bot, " + on), 1)
        self.assertEqual(POSITION.count("LiftSeaFloorRoute("), 5)  # the rule itself and four calls

    def test_the_setting_is_read_live_and_off_by_default(self):
        self.assertIn('ReadLiveConfUint("LiftWalkIntoWater", "AiPlayerbot.LiftWalkIntoWater") ? 1 : 0', HOST)
        self.assertIn("# AiPlayerbot.LiftWalkIntoWater = 0", read("ai/playerbot/aiplayerbot.conf.dist.in"))
        self.assertEqual(HOST.count("SeaFloorLift::TakeLine("), 1)


if __name__ == "__main__":
    unittest.main()
