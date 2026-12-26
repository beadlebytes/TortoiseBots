"""AiPlayerbot.LivingNearStayNeutralTown: only the three checks of a place to stand ask by standing.

The rule itself is tested in test_neutral_town_guards.cpp; this checks where it is used, and that nobody else's check changed."""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
KEY = "AiPlayerbot.LivingNearStayNeutralTown"
CALL = re.compile(r"[iI]sGuardedHostileTownFor\(")


def read(path):
    return (ROOT / path).read_text(encoding="utf-8")


CHOOSE = read("ai/playerbot/strategy/actions/ChooseTravelTargetAction.cpp")
WORLD = read("ai/playerbot/WorldPosition.cpp")


def body(code, start):
    begin = code.index(start)
    return code[begin:code.index("\n}\n", begin)]


class NeutralTownWiringTest(unittest.TestCase):
    def test_the_three_checks_ask_by_standing(self):
        for start in ("static bool FindSpotStand(", "static TortoiseBots::NearStay::Quiet WanderOnEmptyPick("):
            self.assertEqual(body(CHOOSE, start).count("GuardsCloseStand("), 1, start)
            self.assertIsNone(CALL.search(body(CHOOSE, start)), start)
        self.assertRegex(CHOOSE, r"if \(GuardsCloseStand\(stand, bot\)\)\s+\{\s+\+\+refused\.guards;\s+continue;")
        self.assertEqual(len(re.findall(r"GuardsCloseStand\((?!WorldPosition)", CHOOSE)), 3)
        self.assertIn("StayNeutralTown().load(", body(CHOOSE, "static bool GuardsCloseStand("))

    def test_nobody_else_reads_the_switch(self):
        users = {path.relative_to(ROOT).as_posix() for folder in ("ai", "runtime")
                 for path in (ROOT / folder).rglob("*") if path.suffix in (".cpp", ".h")
                 and "StayNeutralTown()" in path.read_text(encoding="utf-8", errors="replace")}
        self.assertEqual(users, {"runtime/TravelHostileTown.h", "runtime/BotManager.cpp",
                                 "ai/playerbot/strategy/actions/ChooseTravelTargetAction.cpp"})

    def test_the_default_is_the_old_rule_and_enemy_guards_are_not_touched(self):
        header = read("ai/playerbot/WorldPosition.h")
        self.assertEqual(header.count("bool neutralTowns = true, bool neutralByStanding = false) const"), 2)
        check = body(WORLD, "bool WorldPosition::isGuardedHostileTownFor(")
        enemy = check[check.index("FactionTemplateEntry const* guardFaction"):]
        self.assertNotIn("neutralByStanding", enemy)
        self.assertIn("neutralByStanding || TortoiseBots::TravelHostileTown::BruiserByReputation()", check)
        # The standing is the bot's own with the guard's faction; at war is asked too, and a missing row closes.
        self.assertIn("GuardFactionRefuses(townFaction != nullptr,", check)
        self.assertIn("IsAtWar(townFaction)", check)
        self.assertIn("GetRank(townFaction); }, REP_HOSTILE)", check)

    def test_live_key_outside_the_big_config_and_documented(self):
        self.assertNotIn("LivingNearStayNeutralTown", read("ai/playerbot/PlayerbotAIConfig.h"))
        self.assertIn("# " + KEY + " = 0", read("conf/tortoise_bots.conf.dist"))
        self.assertIn(KEY, read("docs/server/settings/logging.md"))
        self.assertIn(KEY, read("CHANGELOG.md"))


if __name__ == "__main__":
    unittest.main()
