"""AiPlayerbot.GapCutMinLegYd and the reason in the "travel replan" line: where the module uses them.

The rule and the words are tested in test_gap_cut.cpp, test_travel_route_cache_policy.cpp and test_travel_trigger.cpp."""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
BOT = ROOT / "ai" / "playerbot"
KEY = "AiPlayerbot.GapCutMinLegYd"


def read(path):
    return path.read_text(encoding="utf-8")


def body(code, start):
    at = code.index(start)
    return code[at:code.index("\n}\n", at)]


MOVE = read(BOT / "strategy/actions/MovementActions.cpp")
TRAVEL = read(BOT / "strategy/actions/MoveToTravelTargetAction.cpp")
HOST = read(ROOT / "host/BotHostAdapter.cpp")


class GapCutTest(unittest.TestCase):
    def test_only_the_ordinary_move_asks(self):
        calls = re.findall(r"\.ClipPath\(([^;]*)\);", MOVE)
        self.assertEqual(len(calls), 3)
        self.assertEqual([c for c in calls if c.endswith(", true")], ["ai, mover, ignoreEnemyTargets, packHold, true"])
        self.assertIn("bool gapCutRule = false);", read(BOT / "TravelNode.h"))

    def test_the_other_ends_stay_first(self):
        clip = body(read(BOT / "TravelNode.cpp"), "void TravelPath::ClipPath(")
        order = ["reactDistance * sPlayerbotAIConfig.reactDistance)", "!p->IsWalkable()",
                 "prevP != fullPath.begin() && p->point.sqDistance(prevP->point) > GapCut::kLongStepSq)", "if (gapCutRule)",
                 "GapCut::Stretch(fullPath.begin(), prevP,", "GapCut::GoesOver(stretch, ",
                 "GapCut::Count(", "if (!over)", "prevP = p;"]
        places = [clip.index(text) for text in order]
        self.assertEqual(places, sorted(places))

    def test_the_start_of_a_move(self):
        node = read(BOT / "TravelNode.cpp")
        start = body(node, "TravelPath::getNextPoint(")
        self.assertLess(start.index("if (gapCutRule && !onTransport)"), start.index("float moveDist ="))
        self.assertEqual(re.findall(r"getNextPoint\(([^;{]*)\);", node), ["startPos, maxDist, onTransport", "mover, 0.0f, false, gapCutRule"])
        self.assertIn("bool onTransport, bool gapCutRule = false);", read(BOT / "TravelNode.h"))

    def test_live_key_line_and_docs(self):
        self.assertNotIn("GapCutMinLegYd", read(BOT / "PlayerbotAIConfig.h"))
        self.assertIn('ClampYd(ReadLiveConfFloat("GapCutMinLegYd", "%s", 0.0f))' % KEY,
                      HOST[HOST.index("static void ReloadTurnCapKeys()"):])
        self.assertIn("GC::TakeLine(GC::Counters()", HOST)
        self.assertIn("# %s = 0" % KEY, read(BOT / "aiplayerbot.conf.dist.in"))
        docs = read(ROOT / "docs/server/settings/world-population.md")
        self.assertIn("**Default:** `0`", docs[docs.index("### `%s`" % KEY):][:300])
        self.assertIn("TortoiseBots: moves at a long step of their route (", read(ROOT / "docs/server/settings/logging.md"))


class ReasonTest(unittest.TestCase):
    def test_a_pool_plan_keeps_the_reason_it_was_launched_for(self):
        resolve = body(MOVE, "TravelPath MovementAction::ResolveMovePath(")
        why, step, made = (resolve.index(t) for t in ("char const* why = TravelReplanWhy(", "= AsyncMovePlanStep(", "note.why = why;"))
        self.assertTrue(why < step < made)
        self.assertLess(MOVE.index("why = slot.why;"), MOVE.index("slot->why = why;"))

    def test_the_line_has_it_and_the_walk_test_is_early(self):
        note = body(TRAVEL, "void MoveToTravelTargetAction::NoteTravelPlan(")
        self.assertIn("route left %.0f, why %s", note)
        self.assertIn("Overrides::Owner::WalkTest", note)
        logging = read(ROOT / "docs/server/settings/logging.md")
        line = next(t for t in logging.splitlines() if t.startswith("`TortoiseBots: travel replan "))
        for word in re.findall(r'return "([a-z ]+)";', read(BOT / "TravelRouteCachePolicy.h")):
            self.assertTrue(word == "reuse" or "`%s`" % word in line, word)


if __name__ == "__main__":
    unittest.main()
