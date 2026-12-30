"""AiPlayerbot.PathFloorLookUpYd: at 2 the core's own call, below 2 one search whose floor the later rules use too.

    PYTHONUTF8=1 python -m pytest -q tools/test_path_floor_look_wiring.py
"""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def read(path):
    return (ROOT / path).read_text(encoding="utf-8")


MOVES = read("ai/playerbot/strategy/actions/MovementActions.cpp")
FLOOR = MOVES[MOVES.index("static bool PutPathOnFloor("):]
FLOOR = FLOOR[:FLOOR.index("\n}\n")]


class PathFloorLookWiring(unittest.TestCase):
    def test_at_two_the_core_call_stands(self):
        self.assertIn("lookUp < PathFloorLook::kCoreUpYd && !bot->GetTransport()", FLOOR)
        self.assertIn("        else\n            bot->UpdateAllowedPositionZ(p.x, p.y, p.z);", FLOOR)
        self.assertEqual(FLOOR.count("UpdateAllowedPositionZ(p.x"), 1)

    def test_later_rules_never_ask_the_core_again_below_two(self):
        after = FLOOR[FLOOR.index("p.z = look.z;"):]
        self.assertEqual(after.count("GetWaterOrGroundLevel("), 2)
        self.assertIn("if (!ownLook)\n                dispatchTerrain->GetWaterOrGroundLevel(", after)
        self.assertIn("ownLook ? (swims ? look.maxZ : look.maxZ - LandWalkFloor::kSwimYd) :\n                dispatchTerrain->GetWaterOrGroundLevel(", after)
        self.assertEqual(after.count("float groundZ = ownLook ? look.ground : p.z;"), 2)

    def test_the_open_ground_is_read_only_for_a_second_search(self):
        self.assertIn("[&] { return dispatchTerrain->GetHeightStatic(p.x, p.y, navmeshZ, false); }", FLOOR)

    def test_same_limit_as_the_stairs_rule(self):
        self.assertIn("kMaxWaypointDrop = 4.0f;", MOVES)
        self.assertIn("kDownYd = 4.0f;", read("ai/playerbot/policy/travel/PathFloorLookPolicy.h"))

    def test_a_floor_too_far_up_is_not_taken(self):
        rule = FLOOR.index("if (PathFloorLook::FarUp(navmeshZ, p.z, maxUp))")
        self.assertGreater(rule, FLOOR.index("bot->UpdateAllowedPositionZ(p.x, p.y, p.z);"))  # after both ways
        self.assertLess(rule, FLOOR.index("float const clampedZ = p.z;"))  # before the rules for lowered points
        self.assertIn("\n    float const maxUp = PathFloorLook::MaxUpYd().load(std::memory_order_relaxed);\n", FLOOR)
        self.assertIn("bool const dispatchMagmaGuard = ai::MagmaGuardApplies(bot->GetMap()->IsDungeon());", FLOOR)
        # The whole block, at the loop's own depth: kept, counted, named.
        self.assertIn("""
        if (PathFloorLook::FarUp(navmeshZ, p.z, maxUp))
        {
            float const farZ = p.z;
            bool const onMap = PointOnWalkingMap(bot->GetMapId(), p.x, p.y, navmeshZ); // asked for these few points only
            bool const keep = PathFloorLook::KeepDown(onMap, maxUp, dispatchMagmaGuard);
            if (keep)
                p.z = navmeshZ;
            lookCount.NoteFarUp(farZ - navmeshZ, onMap, keep);
            if (PathFloorLook::TakeFarUpLine())
                TB_LOG_BASIC("TortoiseBots: path point far under its floor: """, FLOOR)
        self.assertIn("navmeshZ, farZ, uint32(keep), uint32(onMap), refuse ? \"main\" : \"short\");", FLOOR)
        # The walking map at the point: Detour's Y, Z, X, and the distance of the place it found is checked.
        asked = MOVES[MOVES.index("static bool PointOnWalkingMap("):MOVES.index("static bool PutPathOnFloor(")]
        self.assertIn("point[VERTEX_SIZE] = {y, z, x};", asked)
        self.assertIn("poly == INVALID_POLYREF)\n        return false;", asked)
        self.assertIn("return PathFloorLook::OnMap(found[2] - x, found[0] - y, found[1] - z);", asked)
        host = read("host/BotHostAdapter.cpp")
        self.assertIn('float const floorMaxUp = ai::PathFloorLook::ClampMaxUpYd(ReadLiveConfFloat("PathFloorMaxUpYd", "AiPlayerbot.PathFloorMaxUpYd", 0.0f));'
            "\n    if (floorMaxUp != ai::PathFloorLook::MaxUpYd().exchange(floorMaxUp))\n", host)
        self.assertIn("PF::MaxUpYd().load(", host)
        self.assertIn("\n# AiPlayerbot.PathFloorMaxUpYd = 0\n", read("ai/playerbot/aiplayerbot.conf.dist.in"))
        self.assertIn("### `AiPlayerbot.PathFloorMaxUpYd`", read("docs/server/settings/world-population.md"))
        self.assertIn("far up (PathFloorMaxUpYd", read("docs/server/settings/logging.md"))
        self.assertIn("AiPlayerbot.PathFloorMaxUpYd", read("CHANGELOG.md"))

    def test_setting_is_live_and_written_down(self):
        host = read("host/BotHostAdapter.cpp")
        keys = host[host.index("static void ReloadTurnCapKeys()"):]
        keys = keys[:keys.index("\n}\n")]
        self.assertIn('ReadLiveConfFloat("PathFloorLookUpYd", "AiPlayerbot.PathFloorLookUpYd"', keys)
        self.assertIn("PF::TakeLine(PF::Counters()", host)
        self.assertIn("\n# AiPlayerbot.PathFloorLookUpYd = 2\n", read("ai/playerbot/aiplayerbot.conf.dist.in"))
        self.assertIn("### `AiPlayerbot.PathFloorLookUpYd`", read("docs/server/settings/world-population.md"))
        self.assertIn("path floor lookups (", read("docs/server/settings/logging.md"))
        self.assertIn("AiPlayerbot.PathFloorLookUpYd", read("CHANGELOG.md"))


if __name__ == "__main__":
    unittest.main()
