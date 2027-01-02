"""AiPlayerbot.CasterMoveStuckLog: log only, off by default, and every chase, cast and refusal is seen.

The rules and the lines are tested in test_caster_move_stuck.cpp; this checks where the module uses them."""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
LOG = "TortoiseBots::CasterMoveStuckLog::"


def read(path):
    return (ROOT / path).read_text(encoding="utf-8")


AI = read("ai/playerbot/PlayerbotAI.cpp")
SPELLS = read("ai/playerbot/PlayerbotAISpells.cpp")
MOVES = read("ai/playerbot/strategy/actions/MovementActions.cpp")
GLUE = read("runtime/CasterMoveStuckLog.cpp")
HEADER = read("runtime/CasterMoveStuckLog.h")
HOST = read("host/BotHostAdapter.cpp")


class CasterMoveStuckWiringTest(unittest.TestCase):
    def test_every_call_leaves_at_once_when_off(self):
        calls = re.findall(r"^void (\w+)\(", HEADER, re.M)
        self.assertEqual(len(calls), 12)
        for name in calls:
            self.assertRegex(GLUE, r"\nvoid %s\([^)]*\)\n\{\n    if \(!On\(\)" % name)

    def test_the_turn_is_looked_at_once_after_the_engine(self):
        self.assertEqual(AI.count(LOG + "Turn(this);"), 1)
        self.assertLess(AI.index("currentEngine->DoNextAction(NULL, 0, (minimal || min)"), AI.index(LOG + "Turn(this);"))

    def test_every_chase_is_noted(self):
        self.assertEqual(len(re.findall(r"mm\.MoveChase\(", MOVES)), 2)
        self.assertEqual(len(re.findall(r"mm\.MoveChase\([^\n]*\);\n    %sNoteChase\(bot, getName\(\)\);" % LOG, MOVES)), 2)

    def test_every_accepted_cast_is_noted(self):
        # The three CastSpell forms: on a unit, an object, a place.
        gcd = re.findall(r"\n    NoteSpellGlobalCooldown\(pSpellInfo\);\n(?:    C3NoteCast[^\n]*\n)?(    [^\n]*)", SPELLS)
        self.assertEqual(gcd, ["    " + LOG + "NoteCast(bot, spell);"] * 3)
        # Its own bar and channel: GetSpellCastDuration holds the cooldown and is never 0.
        self.assertNotIn("GetSpellCastDuration", GLUE)
        self.assertIn("spell->GetCastTime()", GLUE)

    def test_every_noted_refusal_for_moving_counts(self):
        self.assertEqual(SPELLS.count("NoteCastCheckFail(SPELL_FAILED_MOVING);\n            " + LOG + "NoteRefused(bot);"), 2)
        self.assertEqual(SPELLS.count("NoteCastCheckFail(SPELL_FAILED_MOVING);"), 2)
        self.assertEqual(SPELLS.count("spell->cancel();\n            " + LOG + "NoteRefused(bot);"), 4)  # object, place: jumping, moving
        self.assertIn("spellNeedsStandStill))\n            {\n                " + LOG + "NoteRefused(bot);", SPELLS)

    def test_cut_casts_jumps_and_knockbacks(self):
        self.assertEqual(AI.count(LOG + "NoteCut(bot, spellid);"), 1)
        # This core sends no SMSG_SPELL_FAILURE: what it cancels is seen in the cast result.
        packets = read("ai/playerbot/PlayerbotAIPackets.cpp")
        result = packets[packets.index("case SMSG_CAST_RESULT:"):packets.index("default:", packets.index("case SMSG_CAST_RESULT:"))]
        self.assertIn("\n        " + LOG + "NoteCastResult(bot, packet, GetAIInternalUpdateDelay());\n", result)
        # Whose turn cut it is known only on the sending thread, before the message waits in a queue.
        host = read("host/BotPacketAdapter.cpp")
        sent = host.index("CasterMoveStuckLog::NoteCastResultSent(botGuid.GetCounter(), packet);")
        self.assertLess(sent, host.index("DeliverNowOrHold(botGuid.GetRawValue(), PacketRoute::BotOutgoing, packet);"))
        update = AI[AI.index("void PlayerbotAI::UpdateAI(uint32 elapsed, bool minimal)"):]
        self.assertLess(update.index(LOG + "UpdateScope const casterUpdate(bot);"), update.index("aiInternalUpdateDelay -= elapsed;"))
        self.assertIn("\"member\" : \"no spot\";\n    if (succeeded)\n        " + LOG + "NoteFlee(bot);\n", MOVES)
        self.assertIn("ai->SetJumpStart(jumpStart());\n    " + LOG + "NoteJump(bot);", MOVES)
        self.assertEqual(read("ai/playerbot/PlayerbotAIPackets.cpp").count(LOG + "NoteKnockback(bot);"), 1)

    def test_the_log_changes_nothing(self):
        for change in ("StopMoving", "MoveIdle", "->Clear(", "InterruptSpell", "RemoveMovementFlag", "SetValue", "->Set(",
                       "DoSpecificAction", "SetAIInternalUpdateDelay"):
            self.assertNotIn(change, GLUE)

    def test_nothing_is_called_out_of_the_lock(self):
        for block in re.findall(r"lock_guard<std::mutex> const guard\(shard\.lock\);(.*?)\n    \}", GLUE, re.S):
            self.assertNotIn("Write(", block)
            self.assertNotIn("TB_LOG", block)

    def test_settings_lines_and_docs(self):
        for key, default in (("CasterMoveStuckLog", 0), ("CasterMoveStuckSeconds", 5), ("CasterMoveStuckLogEverySeconds", 10)):
            self.assertIn('"AiPlayerbot.%s"' % key, HOST)
            self.assertIn("\n# AiPlayerbot.%s = %d\n" % (key, default), read("ai/playerbot/aiplayerbot.conf.dist.in"))
            self.assertIn("`AiPlayerbot.%s`" % key, read("docs/server/settings/logging.md"))
            self.assertIn("`AiPlayerbot.%s`" % key, read("CHANGELOG.md"))
        self.assertNotIn("casterMoveStuck", read("ai/playerbot/PlayerbotAIConfig.h"))
        self.assertIn("CasterMoveStuckLog::TakeLine(sinceMs / 1000, group)", HOST)
        self.assertIn("/runtime/CasterMoveStuckLog.cpp", read("TortoiseBots.cmake"))


if __name__ == "__main__":
    unittest.main()
