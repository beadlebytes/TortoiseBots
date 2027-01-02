"""A bot plans and casts a teleport only with the reagent in its bags.

"has reagents for" answers yes for every spell under the item cheat, the core's CheckItems does not:
mages without a Rune of Teleportation planned the same teleport for up to two hours. This pins:
- the one check counts real items and knows no cheat;
- each place that plans or casts a teleport asks it, and none asks "has reagents for";
- the craft check uses it too, so the loop exists once.
"""
import pathlib
import unittest

PB = pathlib.Path(__file__).resolve().parents[1] / "ai/playerbot"


def read(path):
    return (PB / path).read_text(encoding="utf-8").replace("\r\n", "\n")


def body(text, start):
    i = text.index(start)
    return text[i:text.index("\n}\n", i)]


CHECK = read("SpellReagents.h")
NODES = read("TravelNode.cpp")
MOVES = read("strategy/actions/MovementActions.cpp")
CRAFT = read("strategy/values/CraftValues.cpp")


class TeleportNeedsRuneTest(unittest.TestCase):
    def test_check_counts_real_items(self):
        self.assertIn("!bot->HasItemCount(spell->Reagent[i], spell->ReagentCount[i])", CHECK)
        self.assertNotIn("HasCheat", CHECK)
        self.assertNotIn("AI_VALUE", CHECK)

    def test_both_route_searches_ask_it(self):
        self.assertNotIn('"has reagents for"', NODES)
        self.assertEqual(NODES.count("if (!CarriesSpellReagents(bot, spellId))\n"), 2)
        take = body(NODES, "TravelPlanSnapshot TravelPlanSnapshot::Take(Player* bot)")
        self.assertLess(take.index("CarriesSpellReagents("), take.index("s.teleSpells.push_back(spellId);"))

    def test_kept_plan_and_cast_ask_it(self):
        self.assertNotIn('"has reagents for"', MOVES)
        self.assertEqual(MOVES.count("CarriesSpellReagents("), 2)
        self.assertIn("!CarriesSpellReagents(bot, step.entry))\n                return false;", MOVES)
        step = body(MOVES, "bool MovementAction::HandleSpecialMovement(")
        self.assertLess(step.index("CarriesSpellReagents(bot, nextPoint.entry)"), step.index("ai->CastSpell(nextPoint.entry, bot)"))
        self.assertIn("MOVE_FAIL_SPELL_NO_REAGENT", step)

    def test_craft_check_shares_it(self):
        craft = body(CRAFT, "bool CanCraftSpellValue::Calculate()")
        self.assertIn("return CarriesSpellReagents(bot, spellId);", craft)
        self.assertNotIn("HasItemCount", craft)


if __name__ == "__main__":
    unittest.main()
