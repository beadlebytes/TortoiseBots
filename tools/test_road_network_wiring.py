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
        self.assertIn("snap.level, snap.isAllianceTeam", ROADS)
        # The route's cost and the road planner never take the side by the faction a bot wears: a game master is friendly to all, so Horde walk-test bots passed for Alliance (2026-12-30).
        self.assertNotIn("bot->GetFactionTemplateEntry()", NODE)
        self.assertNotIn("friendToAlliance(bot", NODE)
        self.assertEqual(NODE.count("isAlliance = bot->GetTeam() == ALLIANCE;"), 2)
        self.assertIn("return sFactionTemplateStore.LookupEntry(Player::GetFactionForRace(bot->GetRace()));", NODE)
        self.assertIn("s.factionTemplate = RaceFaction(bot);", NODE)
        self.assertIn("snap->factionTemplate : RaceFaction(bot)", NODE)
        # The price of the creatures beside the way takes that side, and the walk test's log line names it.
        self.assertRegex(NODE, r"GetCreatureLevelRouteModifier\(\s*[^;]*context\.isAlliance")
        walk_test = read(ROOT / "commands/WalkTest.cpp")
        self.assertRegex(walk_test, r'TRAVELWALKTEST start state [^"]* side=%s", [^;]*bot->GetTeam\(\) == ALLIANCE \? "alliance" : "horde"\);')
        self.assertNotRegex(ROADS, r"isAlliance\b")
        self.assertIn("s.isAllianceTeam = bot->GetTeam() == ALLIANCE;", NODE)
        self.assertIn("if (!snap)\n        return Answer::AsBefore;", ROADS.replace("\r\n", "\n"))
        self.assertIn("else if (!snap->notOwnTrip)", ROADS)

    def test_own_trips_only(self):
        take = NODE[NODE.index("TravelPlanSnapshot TravelPlanSnapshot::Take("):]
        rule = take[take.index("s.notOwnTrip ="):]
        rule = rule[:rule.index(";")]
        for part in ("!s.isAlive ?", "bot->IsInCombat() ?", "s.realPlayerMaster ?", "GetLeaderGuid() != bot->GetObjectGuid() ?", "lastFlee", ": nullptr"):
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
        self.assertLess(ROADS.index("if (MayKeep(snap))"), ROADS.index("table.learned.Learn("))
        self.assertIn("if (!TortoiseBots::T5::TurnSkippedTile() && Roads::TripFailed(", ROADS)

    def test_a_reload_tries_failures_again(self):
        load = ROADS[ROADS.index("void Load("):]
        self.assertLess(load.index("old->learned.ForgetFailures();"), load.index("Roads::Parse("))
        self.assertLess(load.index("table->learned.Begin(table->net.stretches.size() * 2, WalkRuleNow());"), load.index("SetTable(std::move(table));"))

    def test_a_grace_turn_is_left_to_the_other_plan(self):
        self.assertLess(ROADS.index("turndeadline::GraceNow() && turndeadline::InYieldScope()"), ROADS.index("end = failedBefore"))

    def test_a_swapped_map_forgets_the_walks(self):
        # And another path search (KeepPartOverNoPath): one rule for both, asked in one place. What it drops and what is kept
        # after it: tools/test_road_walks.cpp.
        self.assertIn("return KeepPart::WalkRule(MMAP::NavMeshSwap::Instance().Count());", ROADS)
        self.assertEqual(ROADS.count("NavMeshSwap::Instance()"), 1)
        plan = ROADS[ROADS.index("Answer Plan("):]
        self.assertLess(plan.index("rule = WalkRuleNow();"), plan.index("table->learned.UseRule(rule);"))
        self.assertLess(plan.index("table->learned.UseRule(rule);"), plan.index("MakePlan("))
        self.assertIn("failedBefore = table->learned.TripFailedBefore(trip, startUs);", plan)
        self.assertIn("end = failedBefore ? End::FailedBefore : MakePlan(", plan)
        self.assertIn("table->learned.NoteFailedTrip(trip, untilUs, rule, WalkRuleNow());", plan)
        self.assertIn("table.learned.Learn(way, road[i], untilUs, rule, WalkRuleNow());", ROADS)

    def test_a_plan_uses_what_others_learned(self):
        plan = ROADS[ROADS.index("Roads::End MakePlan("):]
        self.assertLess(plan.index("table.learned.MarkClosed(startUs, rule, closed);"), plan.index("Roads::Choose("))
        self.assertIn("road[i] = table.learned.Find(ways[i], rule);", plan)
        again = plan.index("road[i] = table.learned.Find(way, rule);") # just before a walk is asked for, and before the time
        self.assertLess(again, plan.index("if (timeUp(why))"))
        self.assertLess(again, plan.index("GetPathFromPath("))

    def test_no_road_through_an_enemy_town(self):
        # The rules: tools/test_road_towns.cpp. Here: that each is asked, for the right side.
        load = ROADS[ROADS.index("void Load("):]
        self.assertIn("ReadGuards(table->net, ALLIANCE, table->guardsAgainstAlliance);", load)
        self.assertIn("ReadGuards(table->net, HORDE, table->guardsAgainstHorde);", load)
        read_guards = ROADS[ROADS.index("uint32 ReadGuards("):ROADS.index("float LengthOf(")]
        self.assertIn(".IsNearGuardPostAgainst(side, 0.1f))\n                guards.Add(at.mapId, { at.x, at.y, at.z });", read_guards.replace("\r\n", "\n"))
        self.assertLess(read_guards.index("sObjectMgr.DoCreatureData(look);"), read_guards.index("return guards.Close(net);"))
        plan = ROADS[ROADS.index("Roads::End MakePlan("):]
        self.assertIn("snap.isAllianceTeam ? table.guardsAgainstAlliance : table.guardsAgainstHorde;", plan)
        self.assertIn("sPlayerbotAIConfig.avoidHostileTowns && posts != guards.posts.end() ?\n"
                      "            Roads::EnemyTowns(posts->second, ask.start, ask.goal) : Roads::EnemyTowns();", plan.replace("\r\n", "\n"))
        self.assertIn("return closed[way] || (guards.pieces[way / 2] && towns.ClosedPiece(", plan)
        self.assertIn("return towns.ClosedLeg(road, toRoad);", plan)
        self.assertIn("if (towns.ClosedStep(", plan)
        self.assertIn("Roads::Choose(table.net, ask, danger, closedWay, closedLeg, out.way)", plan)
        self.assertIn(".yards > Roads::kStraightPieceYd && pastGuards(road[i]->points))", plan)
        for leg in ("legOn", "legOff"):
            self.assertIn("pastGuards(%s))" % leg, plan)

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

    def test_the_file_is_read_at_the_start_also_at_0(self):
        keys = HOST[HOST.index("static void ReloadTravelRoadKeys()"):].replace("\r\n", "\n")
        keys = keys[:keys.index("\n}\n")]
        self.assertIn("static bool firstLook = true;", keys)
        self.assertIn("if (on || (firstLook && !file.empty()))\n        ai::TravelRoads::Load(file);\n    firstLook = false;", keys)
        self.assertEqual(keys.count("TravelRoads::Load("), 1)
        self.assertIn("s_turnCapKeysDue{ true }", HOST.replace("s_turnCapKeysDue{true}", "s_turnCapKeysDue{ true }"))

    def test_the_same_file_is_not_worked_through_again(self):
        load = read(BOT / "TravelRoads.cpp").replace("\r\n", "\n")
        same = load.index("    if (error.empty() && old && old->text == table->text)\n    {\n")
        end = load.index("\n    }\n", same)
        self.assertTrue(load[same:end].endswith("old->learned.ForgetFailures();\n        return;"))
        self.assertLess(end, load.index("Roads::Parse(rows, table->net, error)"))

    def test_it_is_built(self):
        self.assertIn("ai/playerbot/TravelRoads.cpp", read(ROOT / "TortoiseBots.cmake"))


if __name__ == "__main__":
    unittest.main()
