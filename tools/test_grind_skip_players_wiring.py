"""AiPlayerbot.GrindSkipPlayers: only new targets of the mob-killing pick are asked, never what already fights the bot.

The rule and the line are tested in test_world_pvp_policy.cpp; this checks where they are used."""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
KEY = "AiPlayerbot.GrindSkipPlayers"
GUARDS = "AiPlayerbot.PvpKeepFromGuardsYd"


def read(path):
    return (ROOT / path).read_text(encoding="utf-8")


GRIND = read("ai/playerbot/strategy/values/GrindTargetValue.cpp")
PICK = GRIND[GRIND.index("Unit* GrindTargetValue::FindTargetForGrinding("):]
NEW_AT = PICK.index("tIter = targets.begin()")
CHECKS = read("ai/playerbot/strategy/values/WorldPvpSeekChecks.cpp")


class GrindSkipPlayersWiringTest(unittest.TestCase):
    def test_fighting_back_is_not_asked(self):
        self.assertNotIn("GrindPassesOver(", PICK[:NEW_AT])
        self.assertLess(PICK.index('logGrind(unit, "(hostile) selected.");'), NEW_AT)
        self.assertEqual(GRIND.count("GrindPassesOver("), 1)

    def test_a_player_or_its_pet_is_passed_over_and_the_search_goes_on(self):
        part = PICK[PICK.index("GrindPassesOver("):]
        block = part[:part.index("continue;") + len("continue;")]
        self.assertIn("ownerPlayer = unit->GetCharmerOrOwnerPlayerOrPlayerItself();", PICK[NEW_AT:PICK.index("GrindPassesOver(")])
        self.assertIn("bot->InBattleGround(), ownerPlayer != nullptr,", block)
        self.assertIn("return WorldPvpSeekChecks::Fights(ai, bot, ownerPlayer);", block)
        self.assertIn("++TortoiseBots::PvpStartsCounts().grindPlayers;", block)
        self.assertNotIn("return result", block)
        self.assertLess(PICK.index("GrindPassesOver("), PICK.index("result = unit;"))

    def test_only_new_fights_of_seekers_are_counted(self):
        attack = read("ai/playerbot/strategy/actions/ChooseTargetActions.cpp")
        new = attack[attack.index("if (ai->worldPvpPursuitGuidLow_ != targetLow)"):]
        self.assertIn("WorldPvpSeekChecks::CountStart(ai, bot, target->ToPlayer());", new[:new.index("}")])
        self.assertEqual(attack.count("CountStart("), 1)
        count = CHECKS[CHECKS.index("void WorldPvpSeekChecks::CountStart("):]
        self.assertIn("!attacked && (NearGraveyard(bot) || NearGraveyard(target))", count[:count.index("\n}\n")])

    def test_live_key_outside_the_big_config_and_documented(self):
        host = read("host/BotHostAdapter.cpp")
        self.assertIn('ReadLiveConfUint("GrindSkipPlayers", "%s")' % KEY, host)
        self.assertIn('ReadLiveConfUint("PvpKeepFromGuardsYd", "%s")' % GUARDS, host)
        self.assertIn("    ReloadPvpStartsKeys();\n", host)
        self.assertNotIn("GrindSkipPlayers", read("ai/playerbot/PlayerbotAIConfig.h"))
        self.assertIn("#%s = 0\n" % KEY, read("ai/playerbot/aiplayerbot.conf.dist.in"))
        self.assertIn("### `%s`" % KEY, read("docs/server/settings/combat.md"))
        self.assertIn("pvp starts grindPlayers=", read("docs/server/settings/logging.md"))
        self.assertIn(KEY, read("CHANGELOG.md"))
        self.assertNotIn("PvpKeepFromGuardsYd", read("ai/playerbot/PlayerbotAIConfig.h"))
        self.assertIn("#%s = 0\n" % GUARDS, read("ai/playerbot/aiplayerbot.conf.dist.in"))
        self.assertIn("### `%s`" % GUARDS, read("docs/server/settings/combat.md"))
        self.assertIn(GUARDS, read("CHANGELOG.md"))

    def test_seekers_keep_from_neutral_guards_only(self):
        seek = CHECKS[CHECKS.index("bool WorldPvpSeekChecks::IsSeekTarget("):]
        seek = seek[:seek.index("\n}\n")]
        # Before any odds are rolled, and the counter goes with the refusal.
        self.assertLess(seek.index("PvpTooNearGuards("), seek.index("AskMeeting("))
        self.assertLess(seek.index("PvpTooNearGuards("), seek.index("WorldPvpLevelGapOdds("))
        self.assertRegex(seek, r"PvpStartsCounts\(\)\.guardsNear;\s+return false;")
        self.assertIn("return FightsBot(ai, bot, target, nowMs); }))", seek)
        world = read("ai/playerbot/WorldPosition.cpp")
        near = world[world.index("bool WorldPosition::IsNearNeutralGuardPost("):]
        self.assertIn("if (guard.neutralBruiser &&", near[:near.index("\n}\n")])


if __name__ == "__main__":
    unittest.main()
