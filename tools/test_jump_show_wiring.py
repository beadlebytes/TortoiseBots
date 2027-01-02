"""AiPlayerbot.ShowJumpsToPlayers: every packet of a bot's jump asks ShowJumpMove first and is queued only without it.

The counts and the line are tested in test_jump_show_policy.cpp; this checks where they are used."""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
BOT = ROOT / "ai" / "playerbot"
KEY = "AiPlayerbot.ShowJumpsToPlayers"


def read(path):
    return path.read_text(encoding="utf-8")


def body(text, start, end="\n}\n"):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


AI = read(BOT / "PlayerbotAI.cpp")
JUMP = body(read(BOT / "strategy/actions/MovementActions.cpp"), "bool JumpAction::DoJump(")
TRAVEL = read(BOT / "strategy/actions/TravelJump.cpp")
SHOW = body(AI, "bool ShowJumpMove(")


class JumpShowWiringTest(unittest.TestCase):
    def test_every_jump_packet_asks_first(self):
        self.assertEqual(JUMP.count("ShowJumpMove("), 4)
        sends = re.findall(r"if \(!ShowJumpMove\([^\n]*\)\)\n\s+(?:ai->QueuePacket|bot->GetMover\(\)->SendMessageToSetExcept)\(", JUMP)
        self.assertEqual(len(sends), 4)
        self.assertEqual(JUMP.count("QueuePacket(") + JUMP.count("SendMessageToSetExcept("), 4)

    def test_the_take_off_is_noted_before_the_bot_goes_to_the_top(self):
        # The core reads it for a bot that comes into view in the air (Visibility.HeadlessAppearAheadMs).
        order = ["uint32 curTime = takeoffAt ? takeoffAt", "jump.start = bot->m_movementInfo.pos;", "jump.startClientTime = curTime;",
                 "AddMovementFlag(MOVEFLAG_JUMPING);", "bot->Relocate(highestPoint"]
        self.assertEqual([JUMP.count(x) for x in order], [1] * 5)
        self.assertEqual(sorted(order, key=JUMP.index), order)
        knock = read(BOT / "PlayerbotAIPackets.cpp")
        knock = knock[knock.index("HandleMoveKnockBackAck(ack);"):]
        order = ["jump.start = bot->m_movementInfo.pos;", "jump.startClientTime = curTime;", "bot->Relocate(highestPoint"]
        self.assertEqual(sorted(order, key=knock.index), order)
        fall = AI[AI.index("bot->m_movementInfo.AddMovementFlag(MOVEFLAG_JUMPING);"):]
        self.assertLess(fall.index("jump.startClientTime = 0;"), fall.index("// simulate falling"))

    def test_turn_and_landing(self):
        self.assertRegex(TRAVEL, r"if \(!ShowJumpMove\(bot, MSG_MOVE_SET_FACING, [^\n]*\)\)\n\s+ai->QueuePacket\(turn\);")
        self.assertRegex(AI, r"if \(!ai::ShowJumpMove\(bot, MSG_MOVE_FALL_LAND, [^\n]*\)\)\n\s+QueuePacket\(land\);")

    def test_landing_is_shown_before_the_bot_moves_on(self):
        self.assertLess(AI.index("ShowJumpMove(bot, MSG_MOVE_FALL_LAND"), AI.index("travelJumpLanded = true;"))

    def test_a_reset_in_the_air_shows_the_landing(self):
        reset = AI[AI.index('InterruptSpell(true, "ai_reset");'):]
        reset = reset[:reset.index("ResetJumpDestination();")]
        order = ["StopMoving();", "if (jumpTime && ai::JumpShowPolicy::On()", "ShowJumpMove(bot, MSG_MOVE_FALL_LAND, landing,",
                 "SetFallInformation(0.0f);", "jumpTime = 0;"]
        self.assertEqual([reset.count(part) for part in order], [1] * len(order))
        self.assertEqual(sorted(order, key=reset.index), order)

    def test_running_jump_lands_on_the_clients_arc(self):
        self.assertIn("if (JumpShowPolicy::On().load(std::memory_order_relaxed) && goodLanding && !jumpInPlace", JUMP)
        order = ["arc.on = false;", "JumpArcPolicy::LandMs(arc,", "arc.on = true;", "return false;\n        }\n        else\n",
                 "ai->StopMoving();", "ai->SetJumpDestination(landing);", "jumpTime = curTime + arc.airMs;", "ai->SetJumpTime(jumpTime);"]
        self.assertEqual([JUMP.count(part) for part in order], [1] * len(order))
        self.assertEqual(sorted(order, key=JUMP.index), order)

    def test_a_landing_far_above_the_plan_is_only_counted(self):
        # After the landing is chosen, against the start and the plan as it came in, at the block's own depth.
        block = """            JumpArcPolicy::Count(JumpArcPolicy::Counters().planKept);

        // Only counted; dest is the spot as it was planned, before the core's floor was asked there.
        float const overYd = JumpArcPolicy::OverYd(landing.getZ(), dest.getZ(), arc.from.z);
        if (overYd > JumpArcPolicy::kFarUpYd &&
            JumpArcPolicy::NoteFarUp(JumpArcPolicy::Counters(), overYd, """
        self.assertEqual(JUMP.count(block), 1)
        rest = JUMP[JUMP.index(block) + len(block):]
        rest = rest[:rest.index("\n    }\n")]
        self.assertIn('TB_LOG_BASIC("TortoiseBots: jump lands far above its plan: ', rest)
        self.assertNotIn("landing =", rest)
        self.assertNotIn("return", rest)

    def test_late_landing_moves_before_the_bot_does(self):
        order = ["JudgeJumpLanding(false, false, jumpStart.level);", "ai::JumpArcLand(this, travelJumpLandAt);",
                 "bot->Relocate(jumpDestination.getX()", "ShowJumpMove(bot, MSG_MOVE_FALL_LAND, bot->m_movementInfo"]
        self.assertEqual([AI.count(part) for part in order], [1] * len(order))
        self.assertEqual(sorted(order, key=AI.index), order)
        self.assertIn('creators["jump arc state"]', read(BOT / "strategy/values/ValueContext.h"))
        self.assertIn("JumpArcPolicy::TakeLine(", read(ROOT / "host/BotHostAdapter.cpp"))

    def test_off_does_nothing(self):
        self.assertLess(SHOW.index("return false;"), SHOW.index("Counters()"))
        self.assertEqual(SHOW.count("return false;"), 1)

    def test_counted_where_a_real_player_gets_it(self):
        self.assertIn("HasNetworkTransport()", SHOW)
        self.assertIn("IsInVisibleList(bot)", SHOW)
        self.assertRegex(SHOW, r"SendPacket\(&data\);\n\s+\+\+players;")
        for why in ("Teleporting", "OnTransport", "OnPath", "BadPlace"):
            self.assertEqual(SHOW.count("JS::Refuse(stats, kind, JS::%s)" % why), 1, why)

    def test_live_key_outside_the_big_config(self):
        self.assertNotIn("ShowJumpsToPlayers", read(BOT / "PlayerbotAIConfig.h"))
        self.assertIn('"%s"' % KEY, TRAVEL)
        self.assertIn("ai::JumpShowReloadConfig();", read(ROOT / "host/BotHostAdapter.cpp"))

    def test_documented_off(self):
        self.assertIn("#%s = 0" % KEY, read(BOT / "aiplayerbot.conf.dist.in"))
        self.assertIn("### Jumps shown to players line (`%s`)" % KEY, read(ROOT / "docs/server/settings/logging.md"))


if __name__ == "__main__":
    unittest.main()
