"""AiPlayerbot.RpgSkipHoldSec: the places that ask, the orders that still work, and what the frozen-bot lines add.

The rules are tested in test_hold_object.cpp; this checks where the module uses them."""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]


def read(path):
    return (ROOT / path).read_text(encoding="utf-8")


def body(text, start):
    at = text.index(start)
    return text[at:text.index("\n}\n", at)]


ACTIONS = "ai/playerbot/strategy/actions/"
HOLD = read("ai/playerbot/HoldObject.h")


class HoldObjectWiringTest(unittest.TestCase):
    def test_off_costs_one_read(self):
        skips = HOLD[HOLD.index("inline bool Skips("):]
        self.assertLess(skips.index("if (!limitSec)\n            return false;"), skips.index("OfObject(info)"))
        self.assertIn("sec{0};", read("ai/playerbot/policy/rpg/HoldObjectPolicy.h"))

    def test_choosing_a_target(self):
        choose = read(ACTIONS + "ChooseRpgTargetAction.cpp")
        self.assertIn("if (HoldObject::Skips(bot, go->GetGOInfo(), HoldObject::From::Choose))\n                SkipRpgTarget(", choose)

    def test_the_use_trigger(self):
        trigger = body(read("ai/playerbot/strategy/triggers/RpgTriggers.cpp"), "bool RpgUseTrigger::IsActive()")
        self.assertIn("return !HoldObject::Skips(bot, goInfo, HoldObject::From::Trigger);", trigger)
        self.assertNotIn("return true;", trigger)

    def test_using_it_unless_a_player_orders_it(self):
        use = body(read(ACTIONS + "UseItemAction.cpp"), "bool UseAction::UseGameObject(")
        ask = "if (!IsPlayerOrder(requester) && HoldObject::Skips(bot, gameObject->GetGOInfo(), HoldObject::From::Use))"
        for way in ('DoSpecificAction("open loot"', "ai->CastSpell(", "gameObject->Use(bot)", "CMSG_GAMEOBJ_USE"):
            self.assertLess(use.index(ask), use.index(way))
        header = read(ACTIONS + "UseItemAction.h")
        self.assertIn("{ return requester && ai->IsRealPlayer(requester); }", header)
        commander = header[header.index("class CommanderUseAction"):]
        self.assertIn("IsPlayerOrder(Player*) override { return true; }", commander[:commander.index("};")])

    def test_loot(self):
        refresh = body(read("ai/playerbot/LootObjectStack.cpp"), "void LootObject::Refresh(")
        ask = "if (this->guid.IsGameObject() && !playerOrder && HoldObject::Skips(bot, go->GetGOInfo(), HoldObject::From::Loot))\n        this->guid = ObjectGuid();"
        # After every lock slot, whatever the lock is, and nothing sets the guid again.
        self.assertGreater(refresh.index(ask), refresh.index("case LOCK_KEY_NONE:"))
        self.assertNotIn("this->guid = guid;", refresh[refresh.index(ask):])
        # The opening cast comes after a fresh look (IsInLootRange refreshes).
        loot = body(read(ACTIONS + "LootAction.cpp"), "bool OpenLootAction::DoLoot(")
        self.assertLess(loot.index("if (!lootObject.IsInLootRange(bot))"), loot.index("ai->CastSpell(spellId, bot)"))

    def test_a_plain_loot_order_does_not_mean_it(self):
        add = body(read(ACTIONS + "AddLootAction.cpp"), "bool AddAllLootAction::Execute(")
        named, sweep = add.split("    else\n    {\n")
        self.assertNotIn("HoldObject", named)
        self.assertLess(sweep.index("HoldObject::Skips(bot, go->GetGOInfo(), HoldObject::From::Loot)"), sweep.index("AddLoot(requester, *i)"))

    def test_the_way_in_is_noted(self):
        spells = read("ai/playerbot/PlayerbotAISpells.cpp")
        items = read(ACTIONS + "UseItemAction.cpp")
        for text, way, times in ((spells, "Loot", 1), (spells, "Cast", 1), (items, "Use", 2), (items, "Item", 1)):
            self.assertEqual(len(re.findall(r"NoteUse\(bot, \w+->GetGOInfo\(\), (?:ai::)?HoldObject::From::" + way + r"\)", text)), times)
        use = body(items, "bool UseAction::UseGameObject(")
        for press in ("                    gameObject->Use(bot);", "    std::unique_ptr<WorldPacket> packet(new WorldPacket(CMSG_GAMEOBJ_USE));"):
            self.assertTrue(use[:use.index(press)].rstrip().endswith("HoldObject::NoteUse(bot, gameObject->GetGOInfo(), HoldObject::From::Use);"))
        self.assertIn("ReportSec(LimitSec()", HOLD[HOLD.index("inline void NoteUse("):])  # with the setting off too

    def test_own_spell_and_linked_trap(self):
        for part in ("info->trap.spellId", "info->goober.spellId", "info->spellcaster.spellId", "GetLinkedGameObjectEntry()",
                     "trap->type == GAMEOBJECT_TYPE_TRAP"):
            self.assertIn(part, HOLD)

    def test_setting(self):
        self.assertIn('ReadLiveConfUint("RpgSkipHoldSec", "AiPlayerbot.RpgSkipHoldSec")', read("host/BotHostAdapter.cpp"))
        self.assertIn("# AiPlayerbot.RpgSkipHoldSec = 0\n", read("ai/playerbot/aiplayerbot.conf.dist.in"))

    def test_the_frozen_bot_line_names_the_spell(self):
        ai = read("ai/playerbot/PlayerbotAI.cpp")
        self.assertIn('out += " spell=" + HoldingSpell(bot);', body(ai, "std::string PlayerbotAI::MoveFreezeFacts()"))
        self.assertIn("for (AuraType const type : kHoldingAuras)", body(ai, "ai::MoveFreeze::Kind PlayerbotAI::MoveFreezeKind("))


if __name__ == "__main__":
    unittest.main()
