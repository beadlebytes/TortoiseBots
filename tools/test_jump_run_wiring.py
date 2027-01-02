"""AiPlayerbot.ShowJumpRunStyle: where the run between two jumps is hidden, held and shown again.

What to do when is tested in test_jump_run_policy.cpp; this checks that the module asks it at the right places."""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
BOT = ROOT / "ai" / "playerbot"
KEYS = ("AiPlayerbot.ShowJumpRunStyle", "AiPlayerbot.ShowJumpPathHoldMs", "AiPlayerbot.ShowJumpHeartbeatMs",
        "AiPlayerbot.ShowJumpLeadMs", "AiPlayerbot.ShowJumpPlaceAgain")


def read(path):
    return path.read_text(encoding="utf-8")


def body(text, start, end="\n}\n"):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


AI = read(BOT / "PlayerbotAI.cpp")
JUMP = body(read(BOT / "strategy/actions/MovementActions.cpp"), "bool JumpAction::DoJump(")
TRAVEL = read(BOT / "strategy/actions/TravelJump.cpp")
HOST = read(ROOT / "host" / "BotHostAdapter.cpp")


class JumpRunWiringTest(unittest.TestCase):
    def in_order(self, text, parts):
        for part in parts:
            self.assertIn(part, text)
        self.assertEqual(sorted(parts, key=text.index), parts)

    def test_landing_keeps_forward_for_the_packet_only(self):
        self.in_order(AI, ["SetMovementFlags(ai::JumpRunLanding(this) ? MOVEFLAG_FORWARD : MOVEFLAG_NONE);",
                           "ShowJumpMove(bot, MSG_MOVE_FALL_LAND, bot->m_movementInfo",
                           "QueuePacket(land);\n            bot->m_movementInfo.SetMovementFlags(MOVEFLAG_NONE);",
                           "travelJumpLanded = true;"])

    def test_drive_runs_after_the_burst_also_with_the_setting_off(self):
        self.in_order(AI, ["ai::TravelJumpDrive(this", "if (ai::JumpRunPolicy::Cfg().used.load(std::memory_order_relaxed))\n"
                           "        ai::JumpRunDrive(this);", "ai::IdleHopDrive(this"])

    def test_take_off_hides_only_its_own_stop(self):
        self.assertRegex(JUMP, r"\{\n\s+JumpRunHide const quiet\(runJump \? bot : nullptr\);\n\s+ai->StopMoving\(\);\n\s+\}")
        self.assertEqual(JUMP.count("JumpRunHide"), 1)
        self.assertRegex(JUMP, r"if \(!runJump\)[^\n]*\n\s+\{\n\s+if \(!ShowJumpMove\(bot, move.GetOpcode\(\)")

    def test_a_jump_with_a_lead_goes_out_after_its_place_and_takes_off_later(self):
        self.in_order(JUMP, ["return false;\n        }\n        else\n", "ai->StopMoving();", "runJump ? JumpRunAnnounce(ai) : 0;",
                             "uint32 curTime = takeoffAt ? takeoffAt : WorldTimer::getMSTime();", "arc.takeoffMs = curTime;",
                             "ShowJumpMove(bot, MSG_MOVE_KNOCK_BACK, bot->m_movementInfo, JumpShowPolicy::MoveJump, takeoffAt)",
                             "ShowJumpMove(bot, MSG_MOVE_JUMP, bot->m_movementInfo, JumpShowPolicy::MoveJump, takeoffAt)"])
        self.assertNotIn("return false;", JUMP[JUMP.index("JumpRunAnnounce(ai)"):])  # an announced jump is made
        told = body(TRAVEL, "uint32 ai::JumpRunAnnounce(")
        self.in_order(told, ["if (!r.leadMs)", "if (!r.leadTold)", "ShowJumpMove(bot, MSG_MOVE_HEARTBEAT", "takeOffMs = r.leadFromMs + r.leadMs;",
                             "if (JR::Cfg().placeAgain", "JumpShowPolicy::MovePlace, takeOffMs - 1)", "return takeOffMs;"])
        again = told[told.index("placeAgain"):]
        self.in_order(again, ["info = bot->m_movementInfo;", "SetMovementFlags(MOVEFLAG_FORWARD)", "info.jump = ", "placedAgain"])
        self.assertNotIn("ChangePosition", again)  # the very spot of the jump packet
        self.assertIn("RunStyle() == 2 ? JR::Cfg().leadMs", body(TRAVEL, "bool TryJump(", "\n    }\n"))

    def test_a_stop_drops_the_held_path(self):
        self.in_order(body(AI, "void PlayerbotAI::StopMoving()"), ["bot->StopMoving();", "ai::JumpRunStopped(this);"])

    def test_what_players_were_told_is_kept(self):
        show = body(AI, "bool ShowJumpMove(")
        self.in_order(show, ["!JumpRunHidden(bot)", "JS::Sent(stats, kind, players);", "JumpRunTold(bot, info);"])

    def test_style_0_goes_the_old_way(self):
        go = body(TRAVEL, "bool GoOn(", "\n    }\n")
        self.assertRegex(go, r"if \(!r \|\| !r->style\)\n\s+\{\n\s+if \(!Resume\(bot, s\)\)")
        for name in ("bool ai::JumpRunLanding(", "bool ai::JumpRunTakesOff(", "void ai::JumpRunStopped(", "bool ai::JumpRunHidden(",
                     "void ai::JumpRunTold(", "uint32 ai::JumpRunTurnWaitMs("):
            self.assertRegex(body(TRAVEL, name), r"^[^\n]*\n\{\n    if \(!RunUsed\(\)\)\n", name)

    def test_the_hook_is_set_only_once_a_style_is(self):
        self.assertEqual(TRAVEL.count("HidePathHook()"), 2)  # the other one: test_walk_path_wiring.py
        self.assertRegex(TRAVEL, r"if \(RunUsed\(\)\)\n\s+Movement::HidePathHook\(\)\.store\(&HidePath")

    def test_a_path_from_elsewhere_ends_the_run(self):
        hook = body(TRAVEL, "bool HidePath(", "\n    }\n#endif")
        self.in_order(hook, ["if (hide)", "return true;", "part == Movement::PathPart::Stop && r.clientRuns && !r.hold && !ai->IsJumping()",
                             "r.clientRuns = false;", "r.hold = false;", "JR::Soon(stats, origin);"])
        self.assertTrue(hook.rstrip().endswith("return false;"))

    def test_a_used_up_route_stops_where_players_have_the_bot(self):
        drive = body(TRAVEL, "void ai::JumpRunDrive(")
        self.in_order(drive, ["if (route.empty())", "if (held)\n                    PutAt(bot, at);", "SendStop(ai, bot, r);\n                break;"])
        self.assertEqual(TRAVEL.count("bot->Relocate("), 1)  # PutAt, which counts it

    def test_a_stop_puts_the_bot_back_only_once_players_got_it(self):
        self.in_order(body(TRAVEL, "bool TellStop(", "\n    }\n"), ["JR::StopAhead(r.toldAt", "ShowJumpMove(bot, MSG_MOVE_STOP",
                      "if (r.clientRuns)\n            return false;", "PutAt(bot, at);"])

    def test_turns_come_in_time(self):
        self.assertIn("aiDelayMs = ai::JumpRunTurnWaitMs(stepAi, aiDelayMs);", read(ROOT / "runtime" / "BotManager.cpp"))

    def test_each_setting_goes_to_its_own_place(self):
        load = body(TRAVEL, "void ai::JumpRunReloadConfig()")
        self.assertEqual(re.findall(r'"(AiPlayerbot\.ShowJump\w+)"', load), list(KEYS))
        n = len(KEYS)
        self.in_order(load, [f"std::string value[{n}];", f"for (int i = 0; i < {n}; ++i)",
                             "JR::Apply(JR::Cfg(), " + ", ".join(f"value[{i}]" for i in range(n)) + ");"])
        policy = read(ROOT / "runtime/policy/movement/JumpRunPolicy.h")
        self.assertRegex(policy, r"Apply\(Config& c, std::string const& style, std::string const& hold, std::string const& heartbeat,\s+"
                                 r"std::string const& lead, std::string const& placeAgain\)")

    def test_settings_live_and_documented(self):
        self.in_order(HOST, ["ai::JumpShowReloadConfig();", "ai::JumpRunReloadConfig();"])
        self.assertIn("ai::JumpRunPolicy::TakeLine(", HOST)
        dist, header = read(BOT / "aiplayerbot.conf.dist.in"), read(BOT / "PlayerbotAIConfig.h")
        docs = read(ROOT / "docs/server/settings/logging.md")
        for key, value in zip(KEYS, ("0", "150", "500", "0", "0"), strict=True):
            self.assertIn(f'"{key}"', TRAVEL)
            self.assertRegex(dist, rf"(?m)^#{re.escape(key)} = {value}$")
            self.assertIn(key.split(".")[1], docs)
            self.assertNotIn(key.split(".")[1], header)


if __name__ == "__main__":
    unittest.main()
