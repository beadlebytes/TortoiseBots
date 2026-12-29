"""AiPlayerbot.AsyncMovePlanWaitMs: a travel move's turn that ends without a route has its own wait. Both ways out of
MoveTo2 ask for it before they return, the engine takes it for that turn only (the action's duration and moveWaitMs stay),
and every caller that reports such a turn as done runs its move in a YieldScope, which the wait asks for."""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
ACTIONS = ROOT / "ai" / "playerbot" / "strategy" / "actions"


def code(path):
    return "\n".join(line.split("//", 1)[0].rstrip() for line in path.read_text(encoding="utf-8").splitlines())


MOVES = code(ACTIONS / "MovementActions.cpp")
MOVE_TO = MOVES[MOVES.index("bool MovementAction::MoveTo2("):MOVES.index("bool MovementAction::MoveTo(uint32")]


class PlanWaitWiringTest(unittest.TestCase):
    def test_both_ways_out_ask_for_the_wait(self):
        flags = [m.start() for m in re.finditer(r"SetMove(Search)?Abort\(\)", MOVES)]
        self.assertEqual(len(flags), 2)
        for at in flags:
            block = MOVES[at:MOVES.index("return false;", at)]
            self.assertIn("waitForRoute();", block)
        self.assertEqual(MOVE_TO.count("waitForRoute();"), 2)

    def test_a_move_starts_without_an_old_flag(self):
        clear = MOVE_TO.index("if (ai::turndeadline::TakeMoveAbort())")
        self.assertLess(clear, MOVE_TO.index("return "))
        self.assertLess(clear, MOVE_TO.index("SetMoveSearchAbort()"))
        self.assertEqual(MOVE_TO.count("TakeMoveAbort"), 1)
        self.assertIn("flagLeft.fetch_add(1", MOVE_TO[clear:MOVE_TO.index("return ")])

    def test_the_move_leaves_its_duration_alone(self):
        start = MOVE_TO.index("auto const waitForRoute")
        body = MOVE_TO[start:MOVE_TO.index("};", start)]
        self.assertIn("SetsWait(waitMs, ai::turndeadline::InYieldScope())", body)
        self.assertIn("TurnWaitMs() = ai::asyncplan::BoundWait(", body)
        self.assertNotIn("SetDuration", body)
        self.assertNotIn("moveWaitMs", body)

    def test_the_engine_takes_it_once(self):
        text = code(ROOT / "ai" / "playerbot" / "strategy" / "Engine.cpp")
        run = text[text.index("bool Engine::ListenAndExecute("):]
        steps = ["asyncplan::TurnWaitMs() = 0;", "action->Execute(event);", "turnWaitMs = asyncplan::TakeTurnWaitMs();",
                 "if (actionExecuted)", "ai->SetActionDuration(action);", "if (turnWaitMs)",
                 "ai->SetActionDuration(turnWaitMs);", "waitSet.fetch_add(1"]
        at = [run.index(step) for step in steps]
        self.assertEqual(at, sorted(at))

    def test_every_taker_of_the_flag_moves_in_a_yield_scope(self):
        takers = [p for p in (ROOT / "ai").rglob("*.cpp") if "turndeadline::TakeMoveAbortKind" in code(p)]
        self.assertEqual(sorted(p.name for p in takers),
                         ["MoveToRpgTargetAction.cpp", "MoveToTravelTargetAction.cpp", "ReviveFromCorpseAction.cpp"])
        for path in takers:
            text = code(path)
            take = text.index("turndeadline::TakeMoveAbort")
            scope = text.rindex("YieldScope deadlineScope;", 0, take)
            self.assertRegex(text[scope:take], r"= MoveTo\(")

    def test_setting_counter_and_docs(self):
        host = code(ROOT / "host" / "BotHostAdapter.cpp")
        self.assertIn('ReadLiveConfUint("AsyncMovePlanWaitMs", "AiPlayerbot.AsyncMovePlanWaitMs")', host)
        self.assertIn("asyncplan::WaitMs().exchange(planWaitMs)", host)
        self.assertIn('gaveUp=%llu waitSet=%llu flagLeft=%llu"', code(ROOT / "runtime" / "BotManager.cpp"))
        for path in ("conf/tortoise_bots.conf.dist", "ai/playerbot/aiplayerbot.conf.dist.in"):
            self.assertIn("# AiPlayerbot.AsyncMovePlanWaitMs = 0", (ROOT / path).read_text(encoding="utf-8"))
        self.assertIn("### `AiPlayerbot.AsyncMovePlanWaitMs`",
                      (ROOT / "docs/server/settings/performance.md").read_text(encoding="utf-8"))
        self.assertNotIn("AsyncMovePlanWaitMs", (ROOT / "ai/playerbot/PlayerbotAIConfig.h").read_text(encoding="utf-8"))


if __name__ == "__main__":
    unittest.main()
