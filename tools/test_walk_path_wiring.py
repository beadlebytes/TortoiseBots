"""AiPlayerbot.ShowOnePathPerWalk: DispatchMovement hides the point movement's own path and never leaves players without one.

The counts and the line are tested in test_walk_path_policy.cpp; this checks where they are used."""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
BOT = ROOT / "ai" / "playerbot"
KEY = "AiPlayerbot.ShowOnePathPerWalk"


def read(path):
    return path.read_text(encoding="utf-8")


def body(text, start, end="\n}\n"):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


DISPATCH = body(read(BOT / "strategy/actions/MovementActions.cpp"), "bool MovementAction::DispatchMovement(")
TRAVEL = read(BOT / "strategy/actions/TravelJump.cpp")
HOST = read(ROOT / "host" / "BotHostAdapter.cpp")


class WalkPathWiringTest(unittest.TestCase):
    def in_order(self, text, parts):
        for part in parts:
            self.assertIn(part, text)
        self.assertEqual(sorted(parts, key=text.index), parts)

    def test_only_the_point_movement_is_hidden(self):
        self.assertRegex(DISPATCH, r"\{\n\s+JumpRunHide const first\(onePath \? bot : nullptr, JumpRunHide::Walk\);\n\s+startPoint\(\);\n\s+\}")
        self.assertEqual(DISPATCH.count("JumpRunHide const"), 1)
        self.in_order(DISPATCH, ["mm.Clear();", "JumpRunHide const first(", "uint32 const firstId = bot->movespline->GetId();",
                                 "init.Launch();", "GetId() == firstId"])

    def test_a_refused_route_shows_the_first_path_after_all(self):
        after = DISPATCH[DISPATCH.index("init.Launch();"):]
        self.in_order(after, ["if (onePath)", "if (bot->movespline->GetId() == firstId && !bot->movespline->Finalized())",
                              "Counters().shown", "mm.Clear();", "startPoint();"])

    def test_a_walk_hides_paths_and_no_stops(self):
        hook = body(TRAVEL, "bool HidePath(", "\n    }\n#endif")
        self.assertIn("(walk ? part == Movement::PathPart::Path : part != Movement::PathPart::Rest)", hook)

    def test_the_hook_is_there_before_the_switch_and_only_with_a_new_core(self):
        reload = body(TRAVEL, "void ai::WalkPathReloadConfig()")
        self.in_order(reload, ["#ifdef JUMP_RUN_CORE_HOOK", "Movement::HidePathHook().store(&HidePath", "WalkPathPolicy::On().store(on", "#endif"])
        self.assertNotIn("RunUsed()", reload)  # works without a jump style

    def test_setting_live_and_documented(self):
        self.in_order(HOST, ["ai::JumpRunReloadConfig();", "ai::WalkPathReloadConfig();", "ai::WalkPathPolicy::TakeLine("])
        self.assertIn(f'"{KEY}"', TRAVEL)
        self.assertRegex(read(BOT / "aiplayerbot.conf.dist.in"), rf"(?m)^#{re.escape(KEY)} = 0$")
        self.assertIn(KEY, read(ROOT / "docs/server/settings/logging.md"))
        self.assertNotIn("ShowOnePathPerWalk", read(BOT / "PlayerbotAIConfig.h"))


if __name__ == "__main__":
    unittest.main()
