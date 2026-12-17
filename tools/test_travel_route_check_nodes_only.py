"""AiPlayerbot.TravelRouteCheckNodesOnly: the travel pick's route-safety check
can ask for the node route alone (TravelNodeMap::getNodeRoute). That route must
never ask the navmesh (no walk, no water-surface probe, no walk memo), must
choose nodes the way getRoute does (nearest five each side, end nodes outer,
start nodes inner, known-reach skip), and the switch is off by default, read
at its use site (not a PlayerbotAIConfig member) and documented."""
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
    def test_check_branches_on_the_switch(self):
        check = body(strip_comments(CHOOSE), "static bool RouteIsSurvivableUncached(")
        self.assertRegex(check, r"TravelRouteCheckNodesOnly\(\)\s*\?\s*sTravelNodeMap\.getNodeRoute\(start, \*position, bot\)"
                                r"\s*:\s*sTravelNodeMap\.getRoute\(start, \*position, beginPath, endPath, bot\)")

    def test_switch_read_at_use_site_default_off(self):
        reader = body(strip_comments(CHOOSE), "static bool TravelRouteCheckNodesOnly()")
        self.assertIn('FindConfigEntries("TravelRouteCheckNodesOnly")', reader)
        self.assertIn('sConfig.GetStringDefault("%s", "0")' % KEY, reader)
        self.assertIn("static bool const nodesOnly", reader)
        self.assertNotIn("TravelRouteCheckNodesOnly", CONFIG_H)

    def test_only_the_safety_check_uses_it(self):
        users = [m.start() for m in re.finditer(r"getNodeRoute\(", strip_comments(CHOOSE))]
        self.assertEqual(len(users), 1)

    def test_documented_off(self):
        self.assertIn("# %s = 0" % KEY, CONF)
        self.assertIn("### `%s`" % KEY, DOCS)
        self.assertIn("**Default:** `0` (off)", DOCS[DOCS.index("### `%s`" % KEY):])


if __name__ == "__main__":
    unittest.main()
