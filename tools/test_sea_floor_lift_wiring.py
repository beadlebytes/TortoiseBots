"""AiPlayerbot.LiftWalkIntoWater: where the lift off the sea floor is used, and that 0 changes no way.

The rule is tested in test_sea_floor_lift_policy.cpp, which is built and run here."""
import pathlib
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]


def read(path):
    return (ROOT / path).read_text(encoding="utf-8")


POSITION = read("ai/playerbot/WorldPosition.cpp")
MOVES = read("ai/playerbot/strategy/actions/MovementActions.cpp")
HOST = read("host/BotHostAdapter.cpp")


class SeaFloorLiftWiringTest(unittest.TestCase):
    def test_every_policy_test_is_called(self):
        text = read("tools/test_sea_floor_lift_policy.cpp")
        calls = text[text.index("int main()"):]
        for name in re.findall(r"^    void (Test\w+)\(\)", text, re.M):
            self.assertIn(name + "();", calls)

    @unittest.skipUnless(shutil.which("g++"), "g++ unavailable")
    def test_the_rule(self):
        with tempfile.TemporaryDirectory(prefix="sea-floor-lift-") as folder:
            exe = pathlib.Path(folder) / "test.exe"
            subprocess.run(["g++", "-std=c++17", "-Wall", "-Wextra", str(ROOT / "tools/test_sea_floor_lift_policy.cpp"), "-o", str(exe)], check=True)
            self.assertEqual(subprocess.run([str(exe)], capture_output=True, text=True).stdout, "ok\n")

    def test_the_goal_of_another_map_is_not_looked_up(self):
        begin = POSITION.index("ai::SeaFloorLift::Lift(route, end, toDryGoal,")
        self.assertLess(POSITION.index("if (p.GetMapId() != map->GetId())", begin), POSITION.index("terrain->GetWaterLevel(", begin))

    def test_a_kept_start_walk_goes_when_the_setting_changes(self):
        node = read("ai/playerbot/TravelNode.cpp")
        begin = node.index("uint32 WalkRuleNow()\n{")
        self.assertIn("* 2 + SeaFloorLift::On().load(", node[begin:node.index("\n}\n", begin)])

    def test_the_first_look_asks_as_the_swim_line_does(self):
        begin = POSITION.index("ai::SeaFloorLift::LiftWalk(")
        body = POSITION[begin:POSITION.index("\n}\n", begin)]
        # The flags are filled in by the question: in one call with it, the compiler may read them before.
        self.assertLess(body.index("= static_cast<uint32>(terrain->getLiquidStatus(p.getX(), p.getY(), p.getZ(), ai::kSwimLiquidRequest, &water));"),
                        body.index("ai::SwimSampleInWater(status, water.type_flags)"))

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
