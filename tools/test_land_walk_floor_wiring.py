"""AiPlayerbot.LandWalkFloor: one floor step for both walks, off = the short walk's path as it came, every stop counted.

    PYTHONUTF8=1 python -m pytest -q tools/test_land_walk_floor_wiring.py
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
LAND = body(MOVES, "bool MovementAction::LaunchLandWalk(")
MAIN = body(MOVES, "bool MovementAction::DispatchMovement(")
FLOOR = body(MOVES, "static bool PutPathOnFloor(")


class LandWalkFloorWiring(unittest.TestCase):
    def test_one_copy_of_the_floor_rules(self):
        self.assertEqual(MOVES.count("ai::KeepStairNavmeshZ("), 1)
        self.assertEqual(MOVES.count("ai::KeepNavmeshZOverMagma("), 1)
        self.assertIn("ai::KeepStairNavmeshZ(", FLOOR)
        self.assertEqual(MAIN.count("PutPathOnFloor(bot, dispatchMove, pointPath, true, floorPoints)"), 1)
        self.assertEqual(LAND.count("PutPathOnFloor("), 1)

    def test_off_leaves_the_path_and_the_end_alone(self):
        # Everything that changes a height sits inside the setting's own branch.
        i = LAND.index("if (LandWalkFloor::On().load(")
        j = LAND.index("\n    }\n", i)
        inside, outside = LAND[i:j], LAND[:i] + LAND[j:]
        self.assertIn("pointPath = std::move(onFloor);", inside)
        self.assertIn("reachedZ = pointPath.back().z;", inside)
        self.assertNotIn("PutPathOnFloor", outside)
        self.assertEqual(outside.count("reachedZ ="), 1)  # its first value
        self.assertEqual(outside.count("pointPath ="), 1)

    def test_a_magma_point_never_refuses_a_short_walk(self):
        self.assertIn("PutPathOnFloor(bot, lastMove, onFloor, false, floorPoints)", LAND)
        quiet = FLOOR.index("if (!walkingOut && !refuse)")
        self.assertLess(quiet, FLOOR.index('walkingOut ? "walking out" : "clamped waypoint"'))
        self.assertLess(quiet, FLOOR.index("RefuseMagmaMove("))

    def test_shallow_water_is_for_the_short_walk_and_never_over_magma(self):
        i = FLOOR.index("LandWalkFloor::OutOfTheGround(")
        gate = FLOOR.rindex("        if (!refuse", 0, i)
        self.assertIn("if (!refuse && !bot->GetTransport() && p.z < navmeshZ && !magmaFloorClampedWet)", FLOOR[gate:i])
        self.assertLess(FLOOR.index("RefuseMagmaMove("), gate)
        self.assertLess(i, FLOOR.index("++done.lowered;"))
        self.assertEqual(FLOOR.count("LandWalkFloor::OutOfTheGround("), 1)

    def test_the_main_walk_only_counts_points_under_the_ground(self):
        i = FLOOR.index("if (refuse && !bot->GetTransport() && navmeshZ - p.z > LandWalkFloor::kLookYd && !magmaFloorClampedWet)")
        block = FLOOR[i:FLOOR.index("\n        }\n", i)]
        self.assertNotRegex(block, r"p\.z\s*=[^=]")
        self.assertIn("LandWalkFloor::CountUnder(LandWalkFloor::Counters(), floorPoints);", MAIN)
        self.assertNotIn("CountUnder(", LAND)

    def test_a_stop_on_or_under_a_floor_over_water_finds_that_floor(self):
        rest = body(MOVES, "void MovementAction::NoteFloorAtRest(")
        water = rest[:rest.index("float floorZ = z;")]
        self.assertLess(water.index("LandWalkFloor::LookAgain(z, coreZ, groundZ)"), water.index("z + LandWalkFloor::kLookAgainYd"))
        self.assertLess(water.index("z + LandWalkFloor::kLookAgainYd"), water.index("CountWaterStop("))
        land = rest[rest.index("float floorZ = z;"):]
        self.assertLess(land.index("floorZ = LandWalkFloor::OutOfTheGround(floorZ, z, groundZ);"), land.index("CountStop("))

    def test_the_point_movement_gets_the_same_end(self):
        self.assertLess(LAND.index("reachedZ = pointPath.back().z;"), LAND.index("->MovePoint(endPos.GetMapId(), reachedX, reachedY, reachedZ,"))
        self.assertIn("init.MovebyPath(pointPath);", LAND)

    def test_both_walks_are_marked_after_their_launch(self):
        for text, kind in ((LAND, "kLand"), (MAIN, "kMain")):
            first = text.index("uint32 const firstId = bot->movespline->GetId();")
            launch = text.index("init.Launch();", first)
            self.assertLess(launch, text.index("floorMark.Walk(LandWalkFloor::" + kind, launch))

    def test_a_stop_is_looked_at_before_the_turn_can_walk(self):
        turn = read("ai/playerbot/PlayerbotAI.cpp")
        turn = turn[turn.index("void PlayerbotAI::DoNextAction("):]
        self.assertLess(turn.index("NoteFloorAtRest(bot, movement)"), turn.index("currentEngine->DoNextAction("))
        self.assertEqual(MOVES.count("floorMark.NewStop("), 1)

    def test_setting_is_live_off_and_written_down(self):
        host = read("host/BotHostAdapter.cpp")
        self.assertIn('ReadLiveConfUint("LandWalkFloor", "AiPlayerbot.LandWalkFloor") ? 1 : 0', body(host, "static void ReloadTurnCapKeys()"))
        self.assertIn("LF::TakeLine(LF::Counters()", host)
        self.assertIn("\n# AiPlayerbot.LandWalkFloor = 0\n", read("ai/playerbot/aiplayerbot.conf.dist.in"))
        self.assertIn("### `AiPlayerbot.LandWalkFloor`", read("docs/server/settings/world-population.md"))
        log = read("docs/server/settings/logging.md")
        self.assertIn("walks on the floor (", log)
        self.assertIn("stopped above the floor bot=", log)
        self.assertIn("stopped under the ground bot=", log)
        self.assertIn("under the ground: main points <n> in shallow water, <n> under a floor over water, stops <n> and <n> of <n>", log)
        self.assertTrue(re.search(r"AiPlayerbot\.LandWalkFloor", read("CHANGELOG.md")))


if __name__ == "__main__":
    unittest.main()
