"""A jump or knockback does not end under the floor it began on.

Stormwind's streets are a WMO deck about 37 yd over the terrain. Where the deck is missed, the landing was the terrain under
the city, with no way back up. policy/movement/JumpFloorPolicy.h judges the landing (tools/test_jump_floor_policy.cpp); this
file holds how it is wired: AiPlayerbot.JumpFloorGuard, off by default and read live.
"""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]


def read(path):
    return (ROOT / path).read_text(encoding="utf-8", errors="replace")


AI = read("ai/playerbot/PlayerbotAI.cpp")
PACKETS = read("ai/playerbot/PlayerbotAIPackets.cpp")
MOVEMENT = read("ai/playerbot/strategy/actions/MovementActions.cpp")
MANAGER = read("runtime/BotManager.cpp")
TEMPLATE = read("ai/playerbot/aiplayerbot.conf.dist.in")


def body(text, start, end):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


class JumpFloorWiringTest(unittest.TestCase):
    def test_a_doomed_jump_is_refused_before_anything_changes(self):
        fn = body(MOVEMENT, "bool JumpAction::DoJump(", "\nWorldPosition JumpAction::GetPossibleJumpStartFor(")
        check = fn.index("ai->GuardJumpStart(")
        refuse = fn.index("return false;", check)
        for change in ("ai->SetFallAfterJump()", "ai->StopMoving()", "ai->InterruptSpell(", "ai->SetJumpStart(", "ai->SetJumpDestination("):
            self.assertLess(refuse, fn.index(change), change)

    def test_the_landing_is_judged_before_the_bot_is_moved_there(self):
        fn = body(AI, "bool travelJumpLanded = false;", "CheckSuddenDrop(travelJumpLanded);")
        self.assertLess(fn.index("JudgeJumpLanding(false, false)"), fn.index("bot->Relocate("))
        # The fall: judged once its landing is set, and a refused one ends at once.
        fall = fn[fn.index("// falling after hitting something"):]
        self.assertLess(fall.index("jumpDestination = WorldPosition("), fall.index("JudgeJumpLanding(true, feetFloor)"))
        self.assertLess(fall.index("Act::GoBack"), fall.index("SetJumpTime(curTime);"))

    def test_the_knockback_start_is_noted_before_the_bot_moves(self):
        fn = PACKETS[PACKETS.index('SetJumpStart(MakeJumpStart("knockback"'):]
        self.assertLess(fn.index("jumpTime = curTime"), fn.index("Relocate("))

    def test_a_refused_bot_goes_back_to_its_start_and_a_teleport_is_left_alone(self):
        fn = body(AI, "PlayerbotAI::JudgeJumpLanding(", "\n}\n")
        self.assertIn("jumpDestination = jumpStart.from;", fn)
        self.assertIn('std::strcmp(jumpStart.how, "teleport")', fn)

    def test_with_the_guard_off_the_start_is_not_probed(self):
        fn = body(AI, "PlayerbotAI::GuardJumpStart(", "\n}\n")
        self.assertLess(fn.index("JumpFloor::Guard()"), fn.index("JumpFallLandingZ("))
        self.assertLess(fn.index("return Policy::Act::Keep;"), fn.index("JumpFallLandingZ("))

    def test_the_switch_is_off_by_default_live_and_no_config_member(self):
        self.assertIn('ReadLivingSetting("JumpFloorGuard", "AiPlayerbot.JumpFloorGuard", "0")', MANAGER)
        self.assertIn("\n# AiPlayerbot.JumpFloorGuard = 0", TEMPLATE)
        self.assertNotIn("umpFloor", read("ai/playerbot/PlayerbotAIConfig.h"))
        for path in ("docs/server/settings/party.md", "docs/server/settings/logging.md"):
            self.assertIn("JumpFloorGuard", read(path), path)


if __name__ == "__main__":
    unittest.main()
