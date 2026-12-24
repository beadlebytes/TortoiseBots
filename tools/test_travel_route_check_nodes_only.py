"""AiPlayerbot.TravelRouteCheckNodesOnly: the travel pick's route-safety check
can ask for the node route alone (TravelNodeMap::getNodeRoute). That route must
never ask the navmesh (no walk, no water-surface probe, no walk memo), must
choose nodes the way getRoute does (nearest five each side, end nodes outer,
start nodes inner, known-reach skip), and the switch is off by default, read
at its use site (not a PlayerbotAIConfig member) and documented. Value 2 adds a
shadow sample: one check in 20 also runs the full route's verdict, which is
only compared and logged (ROUTECHECK), never used."""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
NODE = (ROOT / "ai" / "playerbot" / "TravelNode.cpp").read_text(encoding="utf-8")
NODE_H = (ROOT / "ai" / "playerbot" / "TravelNode.h").read_text(encoding="utf-8")
CHOOSE = (ROOT / "ai" / "playerbot" / "strategy" / "actions" / "ChooseTravelTargetAction.cpp").read_text(encoding="utf-8")
CONFIG_H = (ROOT / "ai" / "playerbot" / "PlayerbotAIConfig.h").read_text(encoding="utf-8")
CONF = (ROOT / "conf" / "tortoise_bots.conf.dist").read_text(encoding="utf-8")
DOCS = (ROOT / "docs" / "server" / "settings" / "performance.md").read_text(encoding="utf-8")

KEY = "AiPlayerbot.TravelRouteCheckNodesOnly"
BUDGET_KEY = "AiPlayerbot.TravelRouteCheckStartWalkBudget"
FAR_KEY = "AiPlayerbot.TravelRouteCheckFarNoRoute"


def strip_comments(text):
    return "\n".join(line.split("//", 1)[0].rstrip() for line in text.splitlines())


def body(text, start, end="\n}\n"):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


NODE_ROUTE = body(strip_comments(NODE), "TravelNodeRoute TravelNodeMap::getNodeRoute(")
FULL_ROUTE = body(strip_comments(NODE),
                  "TravelNodeRoute TravelNodeMap::getRoute(WorldPosition startPos, WorldPosition endPos,")


class NodeRouteTest(unittest.TestCase):
    def test_declared(self):
        self.assertIn("TravelNodeRoute getNodeRoute(WorldPosition startPos, WorldPosition endPos, Unit* unit = nullptr,\n"
                      "            bool checkStartWalk = false, StartWalkStats* startWalkStats = nullptr, uint32 startWalkBudget = 0);", NODE_H)

    def test_never_asks_the_navmesh(self):
        for call in ("GetPathTo", "getPathTo", "PathFinder", "setAtWaterSurface", "isPathTo", "cropPathTo",
                     "EndWalkMemo", "StartWalkMemo", "testPathToLoop", "ClosestCorrectPoint"):
            self.assertNotIn(call, NODE_ROUTE, call)

    def test_same_node_choice_as_get_route(self):
        for line in ("getNodes(startPos, -1, transportEntry), endNodes = getNodes(endPos)",
                     "std::min(5, (int)startNodes.size())", "std::min(5, (int)endNodes.size())",
                     "startNodes.resize(startNr);", "endNodes.resize(endNr);"):
            self.assertIn(line, NODE_ROUTE, line)
            self.assertIn(line, FULL_ROUTE, line)
        # End nodes outer, start nodes inner, as in getRoute.
        self.assertLess(NODE_ROUTE.index("for (auto& endNode : endNodes)"),
                        NODE_ROUTE.index("for (auto& startNode : startNodes)"))

    def test_node_search_and_known_reach_kept(self):
        # A list is asked for except on a transport, or when the start node has one already (RouteReachKeep on).
        self.assertIn("wantReach = !transportEntry && ai::routereach::WantList(knownReach.count(startNode) != 0);", NODE_ROUTE)
        self.assertIn("getRoute(startNode, endNode, unit, wantReach ? &reachedNodes : nullptr)", NODE_ROUTE)
        self.assertIn("knownReach[startNode] = std::move(reachedNodes);", NODE_ROUTE)
        self.assertIn("!known->second.count(endNode)", NODE_ROUTE)
        self.assertIn("endMap->IsDungeon()", NODE_ROUTE)

    def test_first_joined_pair_wins(self):
        self.assertIn("if (transportEntry)\n                return route;", NODE_ROUTE)
        self.assertIn("if (!checkStartWalk)\n                    return route;", NODE_ROUTE)

    def test_profiled(self):
        self.assertIn('"route nodes only"', NODE_ROUTE)


START_WALK = body(strip_comments(NODE), "bool StartWalkReaches(")
START_KEY = "AiPlayerbot.TravelRouteCheckStartWalk"


class StartWalkTest(unittest.TestCase):
    """TravelRouteCheckStartWalk: nodes-only passes over a start node the bot cannot walk to."""

    def test_off_keeps_first_joined_pair(self):
        # Off: the start walk is never asked, the first joined route returns.
        joined = NODE_ROUTE[NODE_ROUTE.index("if (!route.isEmpty())"):]
        self.assertLess(joined.index("if (!checkStartWalk)\n                    return route;"),
                        joined.index("StartWalkReaches("))
        self.assertIn("bool checkStartWalk, StartWalkStats* startWalkStats, uint32 startWalkBudget)", NODE)

    def test_bad_start_node_skipped_for_rest_of_call(self):
        self.assertIn("std::unordered_map<TravelNode*, bool> startWalkOk;", NODE_ROUTE)
        skip = NODE_ROUTE.index("if (walked != startWalkOk.end() && !walked->second)\n                    continue;")
        reach = NODE_ROUTE.index("auto const known = knownReach.find(startNode);")
        self.assertLess(skip, reach)  # as getRoute: badStartNodes before the known-reach skip
        self.assertEqual(NODE_ROUTE.count("StartWalkReaches(startPos, startNode, unit)"), 1)

    def test_all_failed_returns_first_joined(self):
        self.assertIn("firstJoined = route;", NODE_ROUTE)
        tail = NODE_ROUTE[NODE_ROUTE.rindex("if (haveFirstJoined)"):]
        self.assertIn("++startWalkStats->allFailed;", tail)
        self.assertIn("return firstJoined;", tail)
        # Temp nodes of routes not handed back are freed.
        self.assertIn("firstJoined.cleanTempNodes();", NODE_ROUTE)
        self.assertIn("route.cleanTempNodes();", NODE_ROUTE)

    def test_walk_is_asked_as_get_route_asks_it(self):
        for line in ("maxStartDistance = startNode->IsTransport() ? 20.0f : TRAVEL_WALK_LEG_REACH_YD;",
                     "EndWalkMemoKey const startKey = MakeEndWalkMemoKey(startPos, startNodePosition);",
                     "auto found = StartWalkMemo().find(startKey);",
                     "if (StartWalkMemo().size() >= kEndWalkMemoMax)",
                     "StartWalkMemo()[startKey] = ",
                     "std::lock_guard<std::mutex> memoLock(EndWalkMemoMutex());"):
            self.assertIn(line, START_WALK, line)
            self.assertIn(line, FULL_ROUTE, line)
        self.assertIn("path = startPos.GetPathTo(startNodePosition, unit);", START_WALK)
        self.assertIn("startNodePosition.isPathTo(path, maxStartDistance)", START_WALK)
        self.assertIn("setAtWaterSurface()", START_WALK)
        self.assertIn('"route nodes only start walk asked"', START_WALK)
        # The same memo gate as getRoute's start walk.
        gate = ("unit && unit->GetMapId() == startPos.getMapId() && !unit->IsFlying() &&\n"
                "        !unit->IsTaxiFlying() && !unit->GetTransport() && !unit->HasUnitState(UNIT_STAT_IGNORE_PATHFINDING);")
        self.assertIn(gate, START_WALK)

    def test_switch_read_at_use_site_default_off(self):
        reader = body(strip_comments(CHOOSE), "static bool ReadTravelRouteCheckStartWalk()")
        self.assertIn('FindConfigEntries("TravelRouteCheckStartWalk")', reader)
        self.assertIn('sConfig.GetStringDefault("%s", "0")' % START_KEY, reader)
        self.assertNotIn("static bool const", reader)  # read again on .reload config
        self.assertNotIn("TravelRouteCheckStartWalk", CONFIG_H)
        check = body(strip_comments(CHOOSE), "static bool RouteIsSurvivableUncached(")
        self.assertIn("sTravelNodeMap.getNodeRoute(start, *position, bot, TravelRouteCheckStartWalk(), &walkStats,\n"
                      "        TravelRouteCheckStartWalkBudget());", check)

    def test_summary_counts(self):
        check = body(strip_comments(CHOOSE), "static bool RouteIsSurvivableUncached(")
        self.assertIn("else if (fullEmpty)\n            stricterFullEmpty.fetch_add(1, std::memory_order_relaxed);", check)
        for name in ("stricterFullEmpty=%u", "startWalk=%d", "walksAsked=%u", "walksSkipped=%u", "walksAllFailed=%u"):
            self.assertIn(name, check)

    def test_documented_off(self):
        self.assertIn("# %s = 0" % START_KEY, CONF)
        section = DOCS[DOCS.index("### `%s`" % START_KEY):]
        self.assertIn("**Default:** `0` (off)", section)
        self.assertIn("route nodes only start walk asked", section)


class StartWalkBudgetTest(unittest.TestCase):
    """TravelRouteCheckStartWalkBudget: at most n start walks per check, then the first joined route."""

    def test_budget_checked_before_the_node_search(self):
        # wow review of 07b52d699: stop before getRoute, so a stopped call skips its last node search.
        gate = ("if (checkStartWalk && startWalkBudget && startWalkOk.size() >= startWalkBudget &&\n"
                "                !startWalkOk.count(startNode))")
        self.assertEqual(NODE_ROUTE.count("startWalkOk.size() >= startWalkBudget"), 1)
        stop = NODE_ROUTE.index(gate)
        self.assertGreater(stop, NODE_ROUTE.index("auto const known = knownReach.find(startNode);"))
        self.assertLess(stop, NODE_ROUTE.index("route = getRoute(startNode, endNode"))
        branch = NODE_ROUTE[stop:NODE_ROUTE.index("std::unordered_set<TravelNode*> reachedNodes;")]
        for line in ("++startWalkStats->budgetStops;", "budgetStop = true;", "break;"):
            self.assertIn(line, branch, line)
        # No route exists yet at the stop, so nothing to clean there.
        self.assertNotIn("cleanTempNodes", branch)

    def test_zero_is_no_limit(self):
        # 0 never stops: the budget gate needs a non-zero budget.
        self.assertIn("startWalkBudget && ", NODE_ROUTE)
        self.assertIn("uint32 startWalkBudget = 0);", NODE_H)

    def test_stop_leaves_both_loops_and_returns_first_joined(self):
        outer = NODE_ROUTE[NODE_ROUTE.index("knownReach[startNode] = std::move(reachedNodes);"):]
        self.assertIn("if (budgetStop)\n            break;", outer)
        tail = NODE_ROUTE[NODE_ROUTE.rindex("if (haveFirstJoined)"):]
        self.assertIn("if (startWalkStats && !budgetStop)\n            ++startWalkStats->allFailed;", tail)
        self.assertIn("return firstJoined;", tail)

    def test_pass_position_counted(self):
        self.assertIn("uint32 passedAt[5] = {};", NODE_H)
        self.assertIn("++startWalkStats->passedAt[walkNr < 5 ? walkNr : 4];", NODE_ROUTE)

    def test_switch_read_at_use_site_default_off(self):
        reader = body(strip_comments(CHOOSE), "static uint32 ReadTravelRouteCheckStartWalkBudget()")
        self.assertIn('FindConfigEntries("TravelRouteCheckStartWalkBudget")', reader)
        self.assertIn('sConfig.GetStringDefault("%s", "0")' % BUDGET_KEY, reader)
        self.assertIn("read > 5 ? 5u", reader)
        self.assertNotIn("TravelRouteCheckStartWalkBudget", CONFIG_H)

    def test_summary_line(self):
        check = body(strip_comments(CHOOSE), "static bool RouteIsSurvivableUncached(")
        self.assertIn("ROUTECHECK walks passAt=%u/%u/%u/%u/%u budget=%u budgetStops=%u", check)

    def test_documented_off(self):
        self.assertIn("# %s = 0" % BUDGET_KEY, CONF)
        section = DOCS[DOCS.index("### `%s`" % BUDGET_KEY):]
        self.assertIn("**Default:** `0` (no limit)", section)
        self.assertIn("budgetStops", section)


class FarNoRouteTest(unittest.TestCase):
    """TravelRouteCheckFarNoRoute: a same-map target over 3,000 yd with no node route is refused."""

    CHECK = body(strip_comments(CHOOSE), "static bool RouteIsSurvivableUncached(")

    def test_refuses_only_far_same_map_empty(self):
        gate = ("bool const farCandidate = nodesEmpty && start.getMapId() == position->getMapId() &&\n"
                "        start.sqDistance(*position) > kFarNoRouteYd * kFarNoRouteYd;\n"
                "    bool const farNoRoute = TravelRouteCheckFarNoRoute() && farCandidate;")
        self.assertIn(gate, self.CHECK)
        self.assertIn("constexpr float kFarNoRouteYd = 3000.0f;", CHOOSE)
        refuse = self.CHECK[self.CHECK.index("if (farNoRoute)"):self.CHECK.index("else\n        ok = RouteVerdict(")]
        self.assertIn('blocker = "no node route over 3000 yd";', refuse)
        self.assertIn("ok = false;", refuse)
        self.assertIn("farNoRouteRefused.fetch_add(1, std::memory_order_relaxed);", refuse)

    def test_only_in_nodes_only_modes(self):
        # Mode 0 returns the full route's verdict before the gate.
        self.assertLess(self.CHECK.index("if (mode == 0)"), self.CHECK.index("bool const farNoRoute"))

    def test_switch_read_at_use_site_default_off(self):
        reader = body(strip_comments(CHOOSE), "static bool ReadTravelRouteCheckFarNoRoute()")
        self.assertIn('FindConfigEntries("TravelRouteCheckFarNoRoute")', reader)
        self.assertIn('sConfig.GetStringDefault("%s", "0")' % FAR_KEY, reader)
        self.assertNotIn("static bool const", reader)  # read again on .reload config
        self.assertNotIn("TravelRouteCheckFarNoRoute", CONFIG_H)

    def test_counted(self):
        self.assertIn("farNoRoute=%d farNoRouteRefused=%u", self.CHECK)
        plan = body(strip_comments(NODE), "TravelPath TravelNodeMap::getFullPathPlan(")
        for name in ("count far direct try after no link", "count far direct try after end walk",
                     "count far direct try after start walk", "count far direct try after hearth route",
                     "count far direct try after other"):
            self.assertIn(name, plan)
        # Counted before the direct try is made.
        self.assertLess(plan.index("count far direct try after no link"), plan.index("directPath = endPos.GetPathFromPath({ startPos }, unit, 8);"))

    def test_hearth_share_counted_in_shadow(self):
        # wow review of 59d08ee94: refusals the full planner reaches by hearthstone, read before
        # RouteVerdict frees the temporary "Bot Pos" node.
        shadow = self.CHECK[self.CHECK.index("bool const fullEmpty = full.isEmpty();"):]
        hearth = shadow.index('full.getNodes().front()->getName() == "Bot Pos"')
        self.assertLess(hearth, shadow.index("RouteVerdict(bot, start, position, full, fullBlocker, avoidTowns)"))
        self.assertIn("farCandHearth.fetch_add(1, std::memory_order_relaxed);", shadow)
        self.assertIn("farCandSampled=%u farCandHearth=%u", self.CHECK)
        # Counted whether the switch is on or not (wow review of 8502a5840).
        self.assertIn("if (farCandidate)\n    {\n        farCandSampled.fetch_add(1, std::memory_order_relaxed);", shadow)

    def test_documented_off(self):
        self.assertIn("# %s = 0" % FAR_KEY, CONF)
        section = DOCS[DOCS.index("### `%s`" % FAR_KEY):]
        self.assertIn("**Default:** `0` (off)", section)
        self.assertIn("count far direct try after no link", section)


class SwitchTest(unittest.TestCase):
    CHECK = body(strip_comments(CHOOSE), "static bool RouteIsSurvivableUncached(")

    def test_off_is_the_full_route_as_before(self):
        off = self.CHECK[:self.CHECK.index("sTravelNodeMap.getNodeRoute(")]
        self.assertIn("if (mode == 0)", off)
        self.assertIn("TravelNodeRoute route = sTravelNodeMap.getRoute(start, *position, beginPath, endPath, bot);", off)
        self.assertIn("return RouteVerdict(bot, start, position, route, blocker, avoidTowns);", off)

    def test_verdict_is_the_old_body(self):
        verdict = body(strip_comments(CHOOSE), "static bool RouteVerdict(")
        self.assertNotIn("getRoute(", verdict)
        self.assertNotIn("getNodeRoute(", verdict)
        self.assertIn("no route to that continent", verdict)
        self.assertIn("route.cleanTempNodes();", verdict)

    def test_nodes_only_verdict_is_what_counts(self):
        on = self.CHECK[self.CHECK.index("sTravelNodeMap.getNodeRoute("):]
        self.assertIn("ok = RouteVerdict(bot, start, position, route, blocker, avoidTowns);", on)
        self.assertIn("if (mode < 2)\n        return ok;", on)
        # Every return after the nodes-only verdict hands back that verdict, but C1's: a search the turn
        # deadline stopped is no verdict (blocker "deadline", not kept by SharedRouteIsSurvivable).
        stop = ("    if (ai::turndeadline::RouteAbortsSoFar() != routeAbortsBefore)\n    {\n"
                "        route.cleanTempNodes();\n        blocker = \"deadline\";\n        return false;\n    }\n")
        self.assertEqual(on.count(stop), 1)
        self.assertLess(on.index(stop), on.index("bool const nodesEmpty = route.isEmpty();"))
        self.assertEqual(set(re.findall(r"return ([^;]+);", on.replace(stop, ""))), {"ok"})

    def test_shadow_samples_one_in_twenty_and_logs(self):
        on = self.CHECK[self.CHECK.index("if (mode < 2)"):]
        sample = on.index("% kRouteCheckShadowEvery != 0")
        full = on.index("sTravelNodeMap.getRoute(start, *position, beginPath, endPath, bot)")
        self.assertLess(sample, full)
        self.assertIn("RouteVerdict(bot, start, position, full, fullBlocker, avoidTowns)", on)
        self.assertIn('"ROUTECHECK differ ', on)
        self.assertIn('"ROUTECHECK summary ', on)
        self.assertIn("constexpr uint32 kRouteCheckShadowEvery = 20;", CHOOSE)

    def test_shadow_counters_are_atomic(self):
        # The travel pick runs on the map update threads and GuildOrderSources calls it too.
        on = self.CHECK[self.CHECK.index("if (mode < 2)"):]
        self.assertIn("static std::atomic<uint32> checks{ 0 }, sampled{ 0 }, differ{ 0 }, looser{ 0 }, looserFullEmpty{ 0 };", on)
        self.assertIn("(checks.fetch_add(1, std::memory_order_relaxed) + 1) % kRouteCheckShadowEvery != 0", on)
        self.assertIn("uint32 const sample = sampled.fetch_add(1, std::memory_order_relaxed) + 1;", on)
        self.assertIn("if (sample % kRouteCheckSummaryEvery == 0)", on)
        for plain in ("++checks", "++sampled", "++differ", "++looser"):
            self.assertNotIn(plain, on)
        # Relaxed loads can see looser ahead of differ: the summary must not wrap.
        self.assertIn("differNow >= looserNow ? differNow - looserNow : 0u", on)
        self.assertNotIn("looserNow), differNow - looserNow)", on)

    def test_switch_read_at_use_site_default_off(self):
        reader = body(strip_comments(CHOOSE), "static int ReadTravelRouteCheckMode()")
        self.assertIn('FindConfigEntries("TravelRouteCheckNodesOnly")', reader)
        self.assertIn('sConfig.GetStringDefault("%s", "0")' % KEY, reader)
        self.assertNotIn("static int const", reader)  # read again on .reload config
        self.assertIn("read > 2 ? 2", reader)
        self.assertNotIn("TravelRouteCheckNodesOnly", CONFIG_H)

    def test_only_the_safety_check_uses_it(self):
        users = [m.start() for m in re.finditer(r"getNodeRoute\(", strip_comments(CHOOSE))]
        self.assertEqual(len(users), 1)

    def test_documented_off(self):
        self.assertIn("# %s = 0" % KEY, CONF)
        self.assertIn("### `%s`" % KEY, DOCS)
        section = DOCS[DOCS.index("### `%s`" % KEY):]
        self.assertIn("**Default:** `0` (off)", section)
        self.assertIn("ROUTECHECK", section)


if __name__ == "__main__":
    unittest.main()
