"""AiPlayerbot.WorldPvpOdds*: unset keeps the old roll, set asks once per meeting and never rolls to fight back.

The curve, the meeting and the line are tested in test_world_pvp_policy.cpp; this checks where they are used."""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
BOT = ROOT / "ai" / "playerbot"
KEYS = {"SameLevel": "-1", "PerLevel": "10", "Floor": "5", "KeepMinutes": "10"}


def read(path):
    return path.read_text(encoding="utf-8")


CHECKS = read(BOT / "strategy/values/WorldPvpSeekChecks.cpp")
SEEK_AT = CHECKS.index("bool WorldPvpSeekChecks::IsSeekTarget(")
ASSIST_AT = CHECKS.index("Unit* WorldPvpSeekChecks::FindAssistTarget(")
SEEK = CHECKS[SEEK_AT:ASSIST_AT]


class WorldPvpOddsWiringTest(unittest.TestCase):
    def test_the_old_roll_is_whole_behind_the_switch(self):
        old = SEEK[SEEK.index("if (oncePerMeeting)\n        return AskMeeting("):]
        for part in ("WorldPvpLevelGapOdds(gap)", "if (odds >= 100)\n        return true;", "WorldPvpGapAccepted(",
                     "WorldPvpNoteGapDecision(targetLow, nowSec, accept)"):
            self.assertIn(part, old)

    def test_the_roll_comes_after_every_other_check(self):
        ask = SEEK.index("return AskMeeting(")
        for check in ("IsPvP()", "IsInPvpProhibitedZone", "WorldPvpIgnoreFresh", "aggroDistance)", "NearGraveyard(target)",
                      "IsWithinLOSInMap"):
            self.assertLess(SEEK.index(check), ask, check)
        self.assertLess(SEEK.index("WorldPvpMeetingSeen("), SEEK.index("IsPvP()"))

    def test_fighting_back_comes_before_the_roll(self):
        ask = CHECKS[CHECKS.index("static bool AskMeeting("):SEEK_AT]
        self.assertLess(ask.index("FightsBot("), ask.index("WorldPvpAskMeeting("))

    def test_a_bot_of_an_open_group_only_fights_back(self):
        rule = "if (TortoiseBots::InOpenGroup(bot->GetGUIDLow()) && !FightsBot(ai, bot, target, nowMs))\n        return false;"
        self.assertLess(SEEK.index(rule), SEEK.index("WorldPvpIgnoreFresh"))
        # Not in IsSeeking: the attacker check asks that one too, so the bot would no longer fight back.
        self.assertNotIn("InOpenGroup", CHECKS[CHECKS.index("::IsSeeking("):CHECKS.index("static bool FightsBot(")])
        chase = read(BOT / "strategy/actions/ChooseTargetActions.cpp")
        self.assertIn("if (!TortoiseBots::InOpenGroup(bot->GetGUIDLow()) && ai->worldPvpPursuitGuidLow_ ==", chase)

    def test_a_duel_is_no_meeting(self):
        ask = CHECKS[CHECKS.index("static bool AskMeeting("):SEEK_AT]
        self.assertLess(ask.index("bot->m_duel->opponent == target->GetObjectGuid()"), ask.index("FightsBot("))

    def test_looking_at_the_target_changes_nothing_on_it(self):
        self.assertNotIn("= target->GetPet()", CHECKS)

    def test_a_kill_ends_the_meeting_on_both_sides(self):
        ai = read(BOT / "PlayerbotAI.cpp")
        kill = ai[ai.index("void PlayerbotAI::NotePvpKill("):ai.index("void PlayerbotAI::NotePvpDeath(")]
        death = ai[ai.index("void PlayerbotAI::NotePvpDeath("):ai.index("bool PlayerbotAI::WorldPvpGapAccepted(")]
        for part, other in ((kill, "victim"), (death, "killer")):
            ends = part.index("WorldPvpMeetingEnds(worldPvpGapDecisions_, kWorldPvpGapDecisions, %s->GetGUIDLow())" % other)
            self.assertLess(part.index("WorldPvpOdds().sameLevel.load() >= 0"), ends)
        self.assertLess(kill.index("WorldPvpMeetingEnds("), kill.index('HasStrategy("world pvp"'))

    def test_only_the_assist_says_assist(self):
        assist = CHECKS[ASSIST_AT:]
        self.assertEqual(assist.count("IsSeekTarget(ai, bot, enemy, true)"), 2)
        self.assertEqual(assist.count("IsSeekTarget("), 2)

    def test_settings_are_read_live_and_documented(self):
        host = read(ROOT / "host/BotHostAdapter.cpp")
        conf = read(BOT / "aiplayerbot.conf.dist.in")
        docs = read(ROOT / "docs/server/settings/combat.md")
        for name, default in KEYS.items():
            key = "AiPlayerbot.WorldPvpOdds" + name
            self.assertIn('ReadLiveConfInt("WorldPvpOdds%s", "%s", %s)' % (name, key, default), host)
            self.assertIn("#%s = %s\n" % (key, default), conf)
            self.assertIn("### `%s`" % key, docs)
        self.assertIn("    ReloadWorldPvpOddsKeys();\n}", host)

    def test_an_old_chase_is_no_answer(self):
        checks = (ROOT / "ai/playerbot/strategy/values/WorldPvpSeekChecks.cpp").read_text(encoding="utf-8")
        ask = checks[checks.index("static bool AskMeeting("):checks.index("bool WorldPvpSeekChecks::IsSeekTarget(")]
        self.assertIn("WorldPvpPursuitHolds(ai->worldPvpPursuitStartMs_, nowMs, true)", ask)


if __name__ == "__main__":
    unittest.main()
