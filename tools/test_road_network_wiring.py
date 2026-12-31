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
        self.assertIn("if (!snap)\n        return Answer::AsBefore;", ROADS.replace("\r\n", "\n"))
        self.assertIn("else if (snap->ownTrip)", ROADS)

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

    def test_the_road_is_walked_as_planned(self):
        # The leg replay asks for the mesh's shortest way, which would cut the bends of a marked road.
        self.assertIn("i >= roadFrom && i < roadTo ? kKeptPointEntry : 0", ROADS)
        move = read(BOT / "strategy/actions/MovementActions.cpp")
        dispatch = move[move.index("bool MovementAction::DispatchMovement("):]
        dispatch = dispatch[:dispatch.index("ReplayStoredLeg(")]
        # The core writes the bot's place over the first point.
        self.assertIn("path.insert(path.begin(), botPos);", dispatch[dispatch.index("if (goals.empty())"):])
        self.assertIn("entry == ai::kKeptPointEntry", dispatch)
        self.assertIn("ai::RouteReplayGoals(path.size(), firstKept,", dispatch)

    def test_only_sound_walks_are_kept(self):
        keep = ROADS[ROADS.index("bool MayKeep("):]
        self.assertIn("!snap.inWater && !TortoiseBots::T5::TurnSkippedTile()", keep[:200])
        self.assertLess(ROADS.index("if (MayKeep(snap))"), ROADS.index("table.Learn(way, road[i], untilUs);"))
        self.assertIn("if (!TortoiseBots::T5::TurnSkippedTile() && Roads::TripFailed(", ROADS)

    def test_a_reload_tries_failures_again(self):
        load = ROADS[ROADS.index("void Load("):]
        self.assertLess(load.index("old->ForgetFailures();"), load.index("Roads::Parse("))

    def test_a_grace_turn_is_left_to_the_other_plan(self):
        self.assertLess(ROADS.index("turndeadline::GraceNow() && turndeadline::InYieldScope()"), ROADS.index("end = failedBefore"))

    def test_a_swapped_map_forgets_the_walks(self):
        # And another path search (KeepPartOverNoPath): one rule for both, asked in one place.
        self.assertIn("return KeepPart::WalkRule(MMAP::NavMeshSwap::Instance().Count());", ROADS)
        self.assertEqual(ROADS.count("NavMeshSwap::Instance()"), 1)
        self.assertIn("if (table.ruleSeen == rule)\n", ROADS.replace("\r\n", "\n"))
        for keep, store in (("if (table.ruleSeen == rule && WalkRuleNow() == rule)", "table.Learn(way, road[i], untilUs);"),
                            ("if (table->ruleSeen == rule && WalkRuleNow() == rule)", "table->failed[trip] = ")):
            self.assertLess(ROADS.index(keep), ROADS.index(store))

    def test_the_settings(self):
        conf = read(BOT / "aiplayerbot.conf.dist.in")
        docs = read(ROOT / "docs/server/settings/world-population.md")
        for key, default in (("TravelRoads", " 0"), ("TravelRoadsFile", ""), ("TravelRoadsOffRoadCost", " 1.5"),
                             ("TravelRoadsMinTripYd", " 100"), ("TravelRoadsMaxTripYd", " 3000"),
                             ("TravelRoadsRetrySec", " 300"), ("TravelRoadsPlanMs", " 50"),
                             ("TravelRoadsPoolPlanMs", " 250")):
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
