"""AiPlayerbot.CutCastEndsWait: the message only leaves a note, the next update decides before the wait is counted down."""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]


def read(path):
    return (ROOT / path).read_text(encoding="utf-8")


AI = read("ai/playerbot/PlayerbotAI.cpp")
SPELLS = read("ai/playerbot/PlayerbotAISpells.cpp")
PACKETS = read("ai/playerbot/PlayerbotAIPackets.cpp")


class CutCastWaitWiringTest(unittest.TestCase):
    def test_every_accepted_cast_begins_a_note(self):
        self.assertEqual(SPELLS.count("NoteCast(bot, spell);\n    NoteCastWait(bot, aiObjectContext, pSpellInfo, spellGcdStartMs_);\n"), 3)

    def test_the_message_only_leaves_a_note(self):
        case = PACKETS[PACKETS.index("case SMSG_CAST_RESULT:"):]
        case = case[:case.index("default:")]
        self.assertIn("status != 0 && reason == SPELL_FAILED_INTERRUPTED", case)
        self.assertEqual(PACKETS.count(".wait.Cut(spellId, GetAIInternalUpdateDelay());"), 1)
        for change in ("SetAIInternalUpdateDelay", "spellGcd", "IsNonMeleeSpellCasted"):
            self.assertNotIn(change, case)

    def test_the_update_decides_before_the_countdown(self):
        update = AI[AI.index("void PlayerbotAI::UpdateAI(uint32 elapsed, bool minimal)"):]
        take = update.index("castWait.Take(aiInternalUpdateDelay,")
        self.assertLess(take, update.index("aiInternalUpdateDelay -= elapsed;"))
        guard = update[update.index("if (cutCastEndsWait && "):take]
        self.assertIn("!isWaiting && aiInternalUpdateDelay > sPlayerbotAIConfig.reactDelay", guard)

    def test_older_notes_are_dropped(self):
        turn = AI[AI.index("void PlayerbotAI::DoNextAction("):]
        self.assertLess(turn.index(".wait.Forget();"), turn.index("currentEngine->DoNextAction("))
        order = AI[AI.index("bool PlayerbotAI::DoSpecificAction("):]
        self.assertLess(order.index(".wait.Forget();"), order.index("engine->ExecuteAction(name, event)"))
        own = AI[AI.index("void PlayerbotAI::SpellInterrupted("):AI.index("void PlayerbotAI::NoteSpellGlobalCooldown(")]
        self.assertIn("lastSpell.wait.Forget();", own)

    def test_other_waits_and_repeating_shots_are_not_the_casts(self):
        hold = AI[AI.index("void PlayerbotAI::SetActionDuration(uint32 duration)"):]
        self.assertLess(hold.index(".wait.Forget();"), hold.index("SetAIInternalUpdateDelay(duration);"))
        self.assertIn("if (info->IsAutoRepeatRangedSpell())\n        return wait.Forget();", SPELLS)
        self.assertRegex(SPELLS, r"wait\.Forget\(\);[^\n]*\n\s*spell->cancel\(\);")

    def test_setting_and_docs(self):
        self.assertIn('ReadLiveConfUint("CutCastEndsWait", "AiPlayerbot.CutCastEndsWait")', read("host/BotHostAdapter.cpp"))
        self.assertIn("\n# AiPlayerbot.CutCastEndsWait = 0\n", read("ai/playerbot/aiplayerbot.conf.dist.in"))
        self.assertIn("### `AiPlayerbot.CutCastEndsWait`", read("docs/server/settings/combat.md"))
        self.assertIn("`AiPlayerbot.CutCastEndsWait`", read("CHANGELOG.md"))
        self.assertNotIn("utCastEndsWait", read("ai/playerbot/PlayerbotAIConfig.h"))


if __name__ == "__main__":
    unittest.main()
