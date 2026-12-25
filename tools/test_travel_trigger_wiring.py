"""AiPlayerbot.TravelTriggerCheck, the "travel routes" and "travel replan" lines, and the names of refused special steps.

The rules and the line are tested in test_travel_trigger.cpp; this checks where the module uses them."""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
BOT = ROOT / "ai" / "playerbot"
KEY = "AiPlayerbot.TravelTriggerCheck"


def read(path):
    return path.read_text(encoding="utf-8")


def body(code, start):
    at = code.index(start)
    return code[at:code.index("\n}\n", at)]


NODE = read(BOT / "TravelNode.cpp")
MOVE = read(BOT / "strategy/actions/MovementActions.cpp")
TRAVEL = read(BOT / "strategy/actions/MoveToTravelTargetAction.cpp")
TRIGGER = read(BOT / "strategy/actions/AreaTriggerAction.cpp")
LAST = read(BOT / "strategy/values/LastMovementValue.h")


class CheckTest(unittest.TestCase):
    def test_one_place_asks_the_condition(self):
        self.assertEqual(NODE.count("CONDITION_FROM_AREATRIGGER_TELEPORT"), 1)
        ask = body(NODE, "TravelTrigger::Answer ai::AskAreaTrigger(")
        self.assertIn("return bot->FindMap();", ask)
        self.assertNotIn("bot->GetMap()", ask)
        self.assertEqual(NODE.count("= AskAreaTrigger(bot, triggerId);"), 2)

    def test_the_refused_bot_stays_only_without_the_condition(self):
        code = body(TRIGGER, "bool AreaTriggerAction::Execute(")
        self.assertIn("bool const stays = answer.forbidden && TravelTrigger::Check().load(", code)
        self.assertIn("if (!stays && tele && ", code)
        ask = code.index("AskAreaTrigger(bot, triggerId)")
        self.assertTrue(code.index("HandleAreaTriggerOpcode") < ask < code.index("bot->TeleportTo("))
        self.assertLess(code.index("bot->TeleportTo("), code.index("30 * MINUTE"))


class NoteTest(unittest.TestCase):
    def test_every_route_is_noted_before_it_is_built(self):
        plan = body(NODE, "TravelPath TravelNodeMap::getFullPathPlan(")
        self.assertEqual(len(re.findall(r"sTravelNodeMap\.notePlanRoute\(route\);\n\s+movePath = route\.buildPath\(", plan)), 3)
        self.assertEqual(plan.count("route.buildPath("), 3)
        self.assertLess(plan.index("LastPlanNote() = TravelTrigger::PlanNote();"), plan.index("return TravelPath();"))

    def test_the_pool_brings_the_note_back(self):
        self.assertIn("r.note = TravelNodeMap::LastPlanNote();", MOVE)
        self.assertIn("TravelNodeMap::LastPlanNote() = std::move(result.note);", MOVE)

    def test_the_shadow_plans_leave_the_note(self):
        full = body(NODE, "TravelPath TravelNodeMap::getFullPath(")
        self.assertTrue(full.index("PlanNote const note = LastPlanNote();") < full.index("mode == 2") < full.index("LastPlanNote() = note;"))

    def test_only_a_finished_plan_counts(self):
        code = body(MOVE, "TravelPath MovementAction::ResolveMovePath(")
        self.assertEqual(code.count("note.made = true;"), 1)
        made = code.index("note.made = true;")
        self.assertLess(code.index('== "deadline"'), made)
        self.assertLess(code.index('= "pending";'), made)
        self.assertLess(made, code.index("} // !replayedStub"))

    def test_the_travel_move_counts_it(self):
        code = body(TRAVEL, "bool MoveToTravelTargetAction::Execute(")
        clear, move = code.index("LastPlanNote() = TravelTrigger::PlanNote();"), code.index('"move_travel"')
        self.assertTrue(clear < move < code.index("NoteTravelPlan(") < code.index("TakeMoveAbortKind()"))


class SpecialNameTest(unittest.TestCase):
    CODE = body(MOVE, "bool MovementAction::HandleSpecialMovement(")

    def test_every_refusal_has_a_name(self):
        self.assertEqual(self.CODE.count("return false;"), 1)  # the helper that sets the name
        self.assertNotIn(": false;", self.CODE)
        for reason in re.findall(r"MOVE_FAIL_\w+", self.CODE):
            self.assertIn("case %s: return \"special-" % reason, LAST, reason)

    def test_the_plain_name_is_not_written(self):
        for path in list(BOT.rglob("*.cpp")) + list((ROOT / "runtime").rglob("*.cpp")):
            self.assertNotIn("= MOVE_FAIL_SPECIAL;", path.read_text(encoding="utf-8", errors="replace"), path.name)

    def test_codes_keep_their_numbers(self):
        numbers = [int(n) for n in re.findall(r"MOVE_FAIL_\w+ = (\d+),", LAST)]
        self.assertEqual(numbers, list(range(32)))


class DocsTest(unittest.TestCase):
    def test_live_key_outside_the_big_config(self):
        self.assertNotIn("TravelTriggerCheck", read(BOT / "PlayerbotAIConfig.h"))
        host = read(ROOT / "host/BotHostAdapter.cpp")
        self.assertIn('"%s"' % KEY, host[host.index("static void ReloadTurnCapKeys()"):])
        self.assertIn("TT::TakeLine(TT::Counters()", host)

    def test_documented_off(self):
        self.assertIn("# %s = 0" % KEY, read(BOT / "aiplayerbot.conf.dist.in"))
        docs = read(ROOT / "docs/server/settings/world-population.md")
        self.assertIn("**Default:** `0`", docs[docs.index("### `%s`" % KEY):])
        logging = read(ROOT / "docs/server/settings/logging.md")
        for line in ("TortoiseBots: travel routes (", "TortoiseBots: travel replan ", "TortoiseBots: travel trigger "):
            self.assertIn(line, logging)
        for name in re.findall(r'return "special-([a-z]+)', LAST):
            self.assertIn("special-" + name, logging)


if __name__ == "__main__":
    unittest.main()
