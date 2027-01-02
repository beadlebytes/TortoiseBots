"""AiPlayerbot.CasterStopsInRange: one rule, asked before the turn, only for the chase "reach spell" began or joined."""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]


def read(path):
    return (ROOT / path).read_text(encoding="utf-8")


AI = read("ai/playerbot/PlayerbotAI.cpp")
MOVES = read("ai/playerbot/strategy/actions/MovementActions.cpp")
REACH = read("ai/playerbot/strategy/actions/ReachTargetActions.h")
STOP = MOVES[MOVES.index("void MovementAction::StopCasterInRange("):MOVES.index("void MovementAction::NoteFloorAtRest(")]


class CasterStopWiringTest(unittest.TestCase):
    def test_asked_once_before_the_engine(self):
        self.assertEqual(AI.count("MovementAction::StopCasterInRange(this, movement);"), 1)
        self.assertLess(AI.index("MovementAction::StopCasterInRange(this, movement);"),
                        AI.index("currentEngine->DoNextAction(NULL, 0, (minimal || min)"))

    def test_one_place_decides(self):
        self.assertIn("if (StopReachInRange(ai, target, range, !bot->IsStopped()))\n                        return true;", REACH)
        self.assertIn("if (StopReachInRange(ai, target, lastMove.chase.range, true))", STOP)
        self.assertEqual(MOVES.count("RangedApproachInPosition("), 1)

    def test_every_chase_is_noted_and_only_reach_spell_has_a_range(self):
        chases = re.findall(r"mm\.MoveChase\([^\n]*\);\n[^\n]*\n(    AI_VALUE\(LastMovement&, \"last movement\"\)\.chase = [^;]*;)", MOVES)
        self.assertEqual(len(chases), 2)
        self.assertEqual(len(re.findall(r"mm\.MoveChase\(", MOVES)), 2)
        self.assertIn("CasterStop::Chase()", chases[0])  # around magma
        self.assertIn("ChaseCastRange()", chases[1])
        overrides = [p for p in (ROOT / "ai/playerbot/strategy").rglob("*.h") if "ChaseCastRange() const override" in p.read_text(encoding="utf-8")]
        self.assertEqual([p.name for p in overrides], ["ReachTargetActions.h"])
        spell = REACH[REACH.index("class ReachSpellAction"):REACH.index("class ReachCcAction")]
        self.assertIn("float ChaseCastRange() const override { return range; }", spell)
        self.assertEqual(REACH.count("ChaseCastRange"), 1)

    def test_what_is_left_alone(self):
        for guard in ("!mode", "AppliesTo(mode", "IsInCombat(bot)", "!= CHASE_MOTION_TYPE", "ai->IsJumping()",
                      "MOVEFLAG_JUMPING | MOVEFLAG_FALLINGFAR", "bot->GetTransport()", "IsTaxiFlying()", "IsFriendlyTo(bot, target)"):
            self.assertLess(STOP.index(guard), STOP.index("StopReachInRange(ai"), guard)

    def test_a_neutral_beast_counts_like_an_enemy(self):
        self.assertNotIn("IsHostileTo", STOP)
        self.assertNotIn("IsHostileTo", read("runtime/CasterMoveStuckLog.cpp"))

    def test_joining_a_chase_only_raises_its_range(self):
        joined = MOVES[MOVES.index("sServerFacade.GetChaseTarget(bot) == obj"):]
        self.assertLess(joined.index("&& chase.range < ChaseCastRange())\n                chase.range = ChaseCastRange();"), joined.index("return true;"))

    def test_setting_and_docs(self):
        self.assertIn('ReadLiveConfUint("CasterStopsInRange", "AiPlayerbot.CasterStopsInRange")', read("host/BotHostAdapter.cpp"))
        self.assertIn("\n# AiPlayerbot.CasterStopsInRange = 0\n", read("ai/playerbot/aiplayerbot.conf.dist.in"))
        self.assertIn("### `AiPlayerbot.CasterStopsInRange`", read("docs/server/settings/combat.md"))
        self.assertIn("`AiPlayerbot.CasterStopsInRange`", read("CHANGELOG.md"))
        self.assertNotIn("asterStopsInRange", read("ai/playerbot/PlayerbotAIConfig.h"))


if __name__ == "__main__":
    unittest.main()
