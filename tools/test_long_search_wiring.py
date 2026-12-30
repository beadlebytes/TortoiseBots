"""AiPlayerbot.LongSearchNodes: a second try with more room for a travel plan whose direct way ends short.

    PYTHONUTF8=1 python -m pytest -q tools/test_long_search_wiring.py
"""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def read(path):
    return (ROOT / path).read_text(encoding="utf-8")


def body(text, head, end="\n}\n"):
    text = text[text.index(head):]
    return text[:text.index(end)]


WORLDPOS = read("ai/playerbot/WorldPosition.cpp")
NODE = read("ai/playerbot/TravelNode.cpp")
SECOND = body(NODE, "static std::vector<WorldPosition> SecondDirectTry(")
PLAN = body(NODE, "TravelPath TravelNodeMap::getFullPathPlan(")


class LongSearchWiring(unittest.TestCase):
    def test_every_finder_of_a_second_try_gets_the_room(self):
        make = body(WORLDPOS, "std::unique_ptr<PathFinder> MakePathFinder(", "\n    }\n")
        self.assertIn("LongSearch::Try::Current()", make)
        self.assertIn("finder->SetLongSearch(", make)
        self.assertEqual(make.count("make_unique<PathFinder>("), 2)
        # the third is ComputePathToRandomPoint, which no travel plan reaches
        self.assertEqual(WORLDPOS.count("make_unique<PathFinder>("), 3)

    def test_one_spot_opens_a_try(self):
        opened = [p for p in (ROOT / "ai").rglob("*.cpp") if "LS::Try longTry(" in p.read_text(encoding="utf-8", errors="replace")]
        self.assertEqual([p.name for p in opened], ["TravelNode.cpp"])
        self.assertEqual(NODE.count("LS::Try longTry("), 1)
        self.assertEqual(NODE.count("SecondDirectTry("), 2)  # itself and the plan

    def test_only_short_ways_on_the_pool(self):
        self.assertIn("startPos.GetMapId() > 1 || startPos.GetMapId() != endPos.GetMapId()", SECOND)
        self.assertIn("bool const onPool = TortoiseBots::GraphCache::InPool();", SECOND)
        self.assertIn("if (arrived || !onPool)\n        return {};", SECOND)
        self.assertIn("if (!nodes)\n        return {};\n    uint64 const untilUs", SECOND)

    def test_counted_also_when_off(self):
        self.assertLess(SECOND.index("LS::NoteWay("), SECOND.index("if (!nodes)"))
        self.assertIn("LS::NoteWay(LS::Counters(), arrived, onPool, ai::turndeadline::InYieldScope(), startPos.distance(endPos));", SECOND)
        self.assertIn("LS::NoteTry(LS::Counters(), won, outOfTime, doneUs - tryUs, doneUs - directUs);", SECOND)

    def test_areas_only_for_a_short_way_on_the_pool_with_a_list(self):
        lookup = SECOND.index("from = AreaPlace(startPos);\n        to = AreaPlace(endPos);")
        self.assertLess(SECOND.index("if (arrived || !onPool)"), lookup)
        self.assertLess(SECOND.index("areas = LS::Areas().Get();\n    if (areas)\n    {"), lookup)
        self.assertLess(lookup, SECOND.index("uint64 const tryUs = LS::NowUs();"))  # inside the time limit, not the try's own
        self.assertIn("nodes = ai::AreaList::ValueForWay(*areas, from, to, nodes);", SECOND)
        self.assertIn("LS::Try longTry(nodes, ", SECOND)
        self.assertEqual(NODE.count("AreaPlace("), 3)  # itself and the two ends
        self.assertIn("area = area->IsZone() ? nullptr : GetAreaEntryByAreaID(area->ZoneId);", body(NODE, "static ai::AreaList::Place AreaPlace("))

    def test_each_way_counts_in_its_own_list(self):
        self.assertIn("        if (!nodes)\n            LS::Counters().leftOutByZone.Add(from.Zone(), to.Zone());\n    }\n    if (!nodes)\n", SECOND)
        self.assertIn("    if (areas)\n        LS::Counters().triesByZone.Add(from.Zone(), to.Zone());\n", SECOND)
        self.assertLess(SECOND.index("LS::NoteTry("), SECOND.index("triesByZone.Add("))

    def test_the_area_setting_is_live_and_written_down(self):
        host = read("host/BotHostAdapter.cpp")
        self.assertIn("ReloadLongSearchAreas();", body(host, "static void ReloadTurnCapKeys()"))
        reload = body(host, "static void ReloadLongSearchAreas()")
        self.assertIn('ReadLiveConfText("LongSearchAreas", "AiPlayerbot.LongSearchAreas")', reload)
        self.assertIn("LS::ClampNodes(entry.value)", reload)
        self.assertLess(reload.index("LS::Areas().Set("), reload.index("TB_LOG_BASIC("))
        self.assertIn("LS::Areas().Size())", host)
        self.assertIn("\n# AiPlayerbot.LongSearchAreas =\n", read("ai/playerbot/aiplayerbot.conf.dist.in"))
        self.assertIn("### `AiPlayerbot.LongSearchAreas`", read("docs/server/settings/world-population.md"))
        self.assertIn("LongSearchAreas <n>, tries by area <list>, left out by area <list>`", read("docs/server/settings/logging.md"))
        self.assertIn("AiPlayerbot.LongSearchAreas", read("CHANGELOG.md"))

    def test_the_time_stop(self):
        self.assertIn("untilUs = directUs + ", SECOND)
        self.assertLess(SECOND.index("if (tryUs >= untilUs)"), SECOND.index("LS::Try longTry("))
        self.assertIn("LS::NoteNoTime(LS::Counters());\n        return {};", SECOND)
        self.assertIn("GetPathFromPath({ startPos }, unit, 40);\n        outOfTime = longTry.outOfTime;", SECOND)
        self.assertIn("LongSearch::NowUs();\n    {", PLAN)  # the clock starts before the first try
        walk = body(WORLDPOS, "std::vector<WorldPosition> WorldPosition::getPathFromPath(")
        self.assertIn("if (LongSearch::Try::MustStop())\n            break;", walk)
        self.assertLess(walk.index("LegDone(arrived) || arrived"), walk.index("LongSearch::Try::MustStop()"))

    def test_only_a_second_try_that_arrives_counts(self):
        self.assertIn("bool const won = endPos.isPathTo(path, sPlayerbotAIConfig.spellDistance);", SECOND)
        self.assertIn("if (won)\n        return path;\n    WorldPosition::LastPathStepType() = firstType;", SECOND)
        self.assertTrue(SECOND.rstrip().endswith("return {};"))

    def test_before_the_graph_and_without_its_lock(self):
        ask = PLAN.index("SecondDirectTry(startPos, endPos, unit, directArrived, directUs)")
        self.assertLess(PLAN.index("beginPath = endPos.GetPathFromPath({ startPos }, unit, directLegs);"), ask)
        self.assertLess(ask, PLAN.index("//[[Node pathfinding system]]"))
        self.assertIn("if (!secondPath.empty())\n        return TravelPath(secondPath);", PLAN)

    def test_a_second_try_keeps_the_nearer_part(self):
        step = body(WORLDPOS, "std::vector<WorldPosition> WorldPosition::getPathStepFrom(const WorldPosition& startPos, std::unique_ptr<PathFinder>& pathfinder")
        self.assertIn("if (longTry && permissiveKept && strictType == PATHFIND_INCOMPLETE", step)
        self.assertIn("length() > (strictPoints.back() - end.getVector3()).length())\n            permissiveKept = false;", step)

    def test_settings_are_live_and_written_down(self):
        host = read("host/BotHostAdapter.cpp")
        keys = body(host, "static void ReloadTurnCapKeys()")
        conf, docs, log = (read(p) for p in ("ai/playerbot/aiplayerbot.conf.dist.in",
            "docs/server/settings/world-population.md", "CHANGELOG.md"))
        for key, value, default in (("Nodes", 0, ""), ("Corners", 16, ", 16"), ("MaxMs", 40, ", 40")):
            self.assertIn('ReadLiveConfUint("LongSearch%s", "AiPlayerbot.LongSearch%s"%s)' % (key, key, default), keys)
            self.assertIn("\n# AiPlayerbot.LongSearch%s = %d\n" % (key, value), conf)
            self.assertIn("AiPlayerbot.LongSearch" + key, docs)
            self.assertIn("LongSearch" + key, log)
        for text in (host, conf, docs, log):
            self.assertNotIn("LongSearchMinLeftYd", text)
        self.assertIn("LS::TakeLine(LS::Counters()", host)
        self.assertIn("direct ways of travel plans (", read("docs/server/settings/logging.md"))


if __name__ == "__main__":
    unittest.main()
