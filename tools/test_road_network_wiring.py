"""AiPlayerbot.TravelRoads: bots take the road.

The rules and the line are tested in test_road_network.cpp; this checks where the module uses them."""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
BOT = ROOT / "ai" / "playerbot"


def read(path):
    return path.read_text(encoding="utf-8")


NODE = read(BOT / "TravelNode.cpp")
ROADS = read(BOT / "TravelRoads.cpp")
HOST = read(ROOT / "host/BotHostAdapter.cpp")


class RoadNetworkWiringTest(unittest.TestCase):
    def test_the_road_is_asked_before_the_direct_walk_and_after_the_deadline(self):
        plan = NODE[NODE.index("TravelPath TravelNodeMap::getFullPathPlan("):]
        road = plan.index("TravelRoads::Plan(")
        self.assertLess(plan.index("ai::turndeadline::Over()"), road)
        self.assertLess(road, plan.index("GetPathFromPath("))
        self.assertLess(road, plan.index("GetRoute("))
        self.assertIn("TravelPlanSnapshot::For(unit), roadPath)", plan)

    def test_the_plan_never_reads_the_bot(self):
        # It runs on a pool thread: level and side come from the snapshot, the unit is only handed on.
        self.assertNotIn("unit->", ROADS)
        self.assertNotIn("snap->unit", ROADS)
        self.assertIn("snap.level, snap.isAlliance", ROADS)
        self.assertIn("if (snap && snap->ownTrip)", ROADS)

    def test_own_trips_only(self):
        take = NODE[NODE.index("TravelPlanSnapshot TravelPlanSnapshot::Take("):]
        rule = take[take.index("s.ownTrip ="):]
        rule = rule[:rule.index(";")]
        for part in ("s.isAlive", "!bot->IsInCombat()", "!s.realPlayerMaster", "GetLeaderGuid() == bot->GetObjectGuid()", "lastFlee"):
            self.assertIn(part, rule)

    def test_no_lock_while_the_walking_map_is_asked(self):
        # Every lock on the table closes its block before a walk is asked for.
        depth, locked = 0, []
        for line in ROADS.splitlines():
            code = line.split("//")[0]
            if "lock_guard" in code:
                locked.append(depth)
            if "GetPathFromPath(" in code:
                self.assertEqual(locked, [], line)
            depth += code.count("{") - code.count("}")
            locked = [d for d in locked if depth >= d]

    def test_a_swapped_map_forgets_the_walks(self):
        self.assertIn("NavMeshSwap::Instance().Count()", ROADS)
        self.assertIn("if (table.swapsSeen == swaps)\n", ROADS.replace("\r\n", "\n"))

    def test_the_settings(self):
        conf = read(BOT / "aiplayerbot.conf.dist.in")
        docs = read(ROOT / "docs/server/settings/world-population.md")
        for key, default in (("TravelRoads", " 0"), ("TravelRoadsFile", ""), ("TravelRoadsOffRoadCost", " 1.5"),
                             ("TravelRoadsMinTripYd", " 100"), ("TravelRoadsMaxTripYd", " 3000"),
                             ("TravelRoadsRetrySec", " 300"), ("TravelRoadsPlanMs", " 50")):
            self.assertIn("# AiPlayerbot.%s =%s\n" % (key, default), conf)
            self.assertIn('"AiPlayerbot.%s"' % key, HOST)
            self.assertIn("### `AiPlayerbot.%s`\n" % key, docs)
        self.assertNotIn("TravelRoads", read(BOT / "PlayerbotAIConfig.h"))
        self.assertIn("ReloadTravelRoadKeys();", HOST)
        self.assertIn("ai::Roads::TakeLine(", HOST)

    def test_it_is_built(self):
        self.assertIn("ai/playerbot/TravelRoads.cpp", read(ROOT / "TortoiseBots.cmake"))


if __name__ == "__main__":
    unittest.main()
