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
        self.assertIn("TravelNodeRoute getNodeRoute(WorldPosition startPos, WorldPosition endPos, Unit* unit = nullptr);",
                      NODE_H)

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
        self.assertIn("getRoute(startNode, endNode, unit, transportEntry ? nullptr : &reachedNodes)", NODE_ROUTE)
        self.assertIn("knownReach[startNode] = std::move(reachedNodes);", NODE_ROUTE)
        self.assertIn("!known->second.count(endNode)", NODE_ROUTE)
        self.assertIn("endMap->IsDungeon()", NODE_ROUTE)

    def test_first_joined_pair_wins(self):
        self.assertIn("if (transportEntry || !route.isEmpty())\n                return route;", NODE_ROUTE)

    def test_profiled(self):
        self.assertIn('"route nodes only"', NODE_ROUTE)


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
        self.assertIn("bool const ok = RouteVerdict(bot, start, position, route, blocker, avoidTowns);", on)
        self.assertIn("if (mode < 2)\n        return ok;", on)
        # Every return after the nodes-only verdict hands back that verdict.
        self.assertEqual(set(re.findall(r"return ([^;]+);", on)), {"ok"})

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
        reader = body(strip_comments(CHOOSE), "static int TravelRouteCheckMode()")
        self.assertIn('FindConfigEntries("TravelRouteCheckNodesOnly")', reader)
        self.assertIn('sConfig.GetStringDefault("%s", "0")' % KEY, reader)
        self.assertIn("static int const mode", reader)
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
