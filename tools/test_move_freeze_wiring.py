"""AiPlayerbot.FrozenBotLogSec: log only, CanMove() answers as before, and a bot that can move does no extra work.

The rules and the line are tested in test_move_freeze.cpp; this checks where the module uses them."""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]


def read(path):
    return (ROOT / path).read_text(encoding="utf-8")


AI = read("ai/playerbot/PlayerbotAI.cpp")
HEADER = read("ai/playerbot/PlayerbotAI.h")
POLICY = read("runtime/policy/movement/MoveFreezePolicy.h")


def body(start):
    at = AI.index(start)
    return AI[at:AI.index("\n}\n", at)]


class MoveFreezeWiringTest(unittest.TestCase):
    def test_can_move_is_the_same_list_of_tests(self):
        self.assertIn("{ return WhyNotMove(ignoreReturnHold) == ai::MoveFreeze::Block::None; }", HEADER)
        why = body("ai::MoveFreeze::Block PlayerbotAI::WhyNotMove(bool ignoreReturnHold)")
        tests = ["ReturnHeld()", "IsFrozen(bot)", "IsInRoots(bot)", "IsFeared(bot)", "IsCharmed(bot)",
                 "HasUnitState(UNIT_STAT_STUNNED)", "SPELL_AURA_SPIRIT_OF_REDEMPTION", "IsPolymorphed()", "IsTaxiFlying()",
                 "UnitIsDead(bot)", "IsBeingTeleported()", "UNIT_STAT_CAN_NOT_REACT_OR_LOST_CONTROL", "IsJumping()",
                 "bot->IsFalling()", "TAXI_MOTION_TYPE", "FLIGHT_MOTION_TYPE"]
        blocks = ["ReturnHold", "FrozenMark", "Roots", "Fear", "Charm", "StunState", "Redemption", "Polymorph", "Taxi", "Dead",
                  "Teleport", "LostControl", "Jumping", "Falling", "Taxi", "FlightMotion"]
        self.assertEqual(re.findall(r"return Block::(\w+);", why), blocks + ["None"])
        self.assertEqual([why.index(t) for t in tests], sorted(why.index(t) for t in tests))

    def test_every_test_has_a_name_in_order(self):
        enum = re.search(r"enum class Block[^{]*\{([^}]*)\}", POLICY).group(1)
        blocks = [b.strip() for b in enum.replace("\n", " ").split(",")]
        names = re.findall(r'"([^"]+)"', re.search(r"names\[\] = \{([^}]*)\}", POLICY).group(1))
        self.assertEqual([re.sub(r"(?<!^)(?=[A-Z])", "-", b).lower() for b in blocks[:-1]], names)

    def test_a_bot_that_moves_leaves_at_once(self):
        ask = body("bool PlayerbotAI::CanMoveFor(Action* action)")
        self.assertIn("if (block == ai::MoveFreeze::Block::None)\n    {\n        if (m_moveFreeze.open)\n"
                      '            EndMoveFreeze("can move");\n        return true;\n    }', ask)
        self.assertEqual(ask.count("return true;"), 1)
        self.assertTrue(ask.rstrip().endswith("return false;"))

    def test_the_turn_looks_only_at_a_refused_bot(self):
        turn = body("void PlayerbotAI::UpdateAI(uint32 elapsed, bool minimal)")
        self.assertEqual(turn.count("WhyNotMove()"), 1)
        self.assertIn("if (m_moveFreeze.open)\n    {\n        ai::MoveFreeze::Block const block = WhyNotMove();", turn)
        self.assertIn('EndMoveFreeze("can move");\n        else if (m_moveFreeze.told)\n            NoteMoveFreeze(block, nullptr);', turn)

    def test_each_jump_knockback_and_teleport_fall_counts_once(self):
        # jumpTime is set again by the fall after a jump, so the watch gets the count kept where each one starts.
        start = HEADER[HEADER.index("void SetJumpStart(JumpStart const& start)"):]
        self.assertIn("++m_airMoves;", start[:start.index("    }\n")])
        self.assertIn("nowMs, m_airMoves, limitSec * IN_MILLISECONDS", AI)

    def test_the_end_line(self):
        end = body("void PlayerbotAI::EndMoveFreeze(char const* how)")
        self.assertLess(end.index("if (m_moveFreeze.told)"), end.index("frozen bot end"))
        self.assertTrue(end.rstrip().endswith("m_moveFreeze = MF::Watch();"))
        logout = read("runtime/BotManager.cpp")
        self.assertIn('    }\n    if (::PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(player))\n'
                      '        ai->EndMoveFreeze("logout");', logout)
        before = logout[logout.index("void BotManager::OnPlayerBeforeLogout"):]
        self.assertLess(before.index('EndMoveFreeze("logout")'), before.index("aiAdapter->Shutdown()"))

    def test_the_movement_actions_ask_through_it(self):
        moves = read("ai/playerbot/strategy/actions/MovementActions.cpp")
        self.assertIn("bool MovementAction::isPossible()\n{\n    return ai->CanMoveFor(this);\n}", moves)

    def test_the_walk_test_shows_the_same_fields(self):
        walk = read("commands/WalkTest.cpp")
        line = walk[walk.index('"TRAVELWALKTEST no first step'):]
        self.assertIn("ai->MoveFreezeFacts().c_str()", line[:line.index(";")])

    def test_setting_and_line(self):
        host = read("host/BotHostAdapter.cpp")
        self.assertIn('ReadLiveConfUint("FrozenBotLogSec", "AiPlayerbot.FrozenBotLogSec"', host)
        self.assertIn("MF::TakeLine(MF::Counters(), sinceMs / 1000,", host)
        self.assertIn("# AiPlayerbot.FrozenBotLogSec = 10\n", read("ai/playerbot/aiplayerbot.conf.dist.in"))
        self.assertIn("kDefaultSec = 10;", POLICY)


if __name__ == "__main__":
    unittest.main()
