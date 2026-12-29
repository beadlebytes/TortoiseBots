"""AiPlayerbot.KeepPartOverNoPath: a failed second search does not replace the part of the way found.

    PYTHONUTF8=1 python -m pytest -q tools/test_keep_part_wiring.py
"""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def read(path):
    return (ROOT / path).read_text(encoding="utf-8")


WORLDPOS = read("ai/playerbot/WorldPosition.cpp")
STEP = WORLDPOS[WORLDPOS.index("std::vector<WorldPosition> WorldPosition::getPathStepFrom(const WorldPosition& startPos, std::unique_ptr<PathFinder>& pathfinder"):]
STEP = STEP[:STEP.index("\n}\n")]


class KeepPartWiring(unittest.TestCase):
    def test_the_rule_decides_in_the_path_step(self):
        self.assertEqual(STEP.count("permissiveKept = "), 3)  # the third: a travel plan's second try keeps the nearer part
        self.assertIn("bool permissiveKept = false;", STEP)
        self.assertIn("permissiveKept = KeepPart::TakeSecond(longTry ? notCounted : KeepPart::Counters(), longTry || KeepPart::OnHere(),\n"
                      "            static_cast<uint32>(strictType), static_cast<uint32>(pathfinder->getPathType()),\n"
                      "            PermissivePathWalkable(pathfinder->getPath()));", STEP)

    def test_path_and_type_come_from_the_same_answer(self):
        self.assertIn("points = permissiveKept ? pathfinder->getPath() : strictPoints;", STEP)
        self.assertIn("type = permissiveKept ? pathfinder->getPathType() : strictType;", STEP)

    def test_links_of_the_travel_graph_keep_the_old_rule(self):
        nodes = read("ai/playerbot/TravelNode.cpp")
        build = nodes[nodes.index("bool BuildForwardPath("):]
        build = build[:build.index("\n}\n")]
        self.assertRegex(build, r"\{\n        KeepPart::GraphLinkScope oldRule;[^\n]*\n        path = endPos\.GetPathFromPath\(path, bot\);\n    \}")
        self.assertEqual(build.count("GetPathFromPath("), 1)

    def test_setting_is_live_and_written_down(self):
        host = read("host/BotHostAdapter.cpp")
        keys = host[host.index("static void ReloadTurnCapKeys()"):]
        keys = keys[:keys.index("\n}\n")]
        self.assertIn('ReadLiveConfUint("KeepPartOverNoPath", "AiPlayerbot.KeepPartOverNoPath") ? 1 : 0', keys)
        self.assertIn("KP::TakeLine(KP::Counters()", host)
        self.assertIn("\n# AiPlayerbot.KeepPartOverNoPath = 0\n", read("ai/playerbot/aiplayerbot.conf.dist.in"))
        self.assertIn("### `AiPlayerbot.KeepPartOverNoPath`", read("docs/server/settings/world-population.md"))
        self.assertIn("second path searches (", read("docs/server/settings/logging.md"))
        self.assertIn("AiPlayerbot.KeepPartOverNoPath", read("CHANGELOG.md"))


class KeepPartMemos(unittest.TestCase):
    def test_remembered_walks_follow_a_live_change(self):
        node = (ROOT / "ai/playerbot/TravelNode.cpp").read_text(encoding="utf-8")
        drop = node[node.index("void DropWalksOfOldNavMesh("):]
        self.assertIn("swaps = WalkRuleNow();", drop[:drop.index("\n}\n")])
        self.assertIn("KeepPart::WalkRule(MMAP::NavMeshSwap::Instance().Count())", node)
        self.assertEqual(node.count("DropWalksOfOldNavMesh(memo, swapsSeen);"), 2)
        self.assertIn("On()", read("ai/playerbot/policy/travel/KeepPartPolicy.h").split("WalkRule(std::uint32_t meshSwaps)")[1][:120])

    def test_a_memo_is_asked_for_once_under_its_lock(self):
        # each call may empty the map, so an iterator from an earlier call is no longer good
        node = read("ai/playerbot/TravelNode.cpp")
        self.assertNotIn("WalkMemo().", node)
        self.assertNotIn("WalkMemo()[", node)
        self.assertEqual(node.count("auto& memo = StartWalkMemo();") + node.count("auto& memo = EndWalkMemo();"), 3)
        self.assertEqual(node.count("StoreWalk(StartWalkMemo(), walkRule, ") + node.count("StoreWalk(EndWalkMemo(), walkRule, "), 3)

    def test_route_verdicts_follow_too(self):
        choose = read("ai/playerbot/strategy/actions/ChooseTravelTargetAction.cpp")
        self.assertEqual(choose.count("ai::KeepPart::WalkRule(MMAP::NavMeshSwap::Instance().Count())"), 2)


if __name__ == "__main__":
    unittest.main()
