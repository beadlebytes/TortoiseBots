"""The cheaper errand and quest questions: kept trainer lists, one quest lookup, the roll first."""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
VALUES = ROOT / "ai/playerbot/strategy/values"


def read(path):
    return path.read_text(encoding="utf-8")


def body(source, start):
    begin = source.index(start)
    return source[begin:source.index("\n}", begin)]


class TrainerListsTest(unittest.TestCase):
    source = read(VALUES / "TrainerValues.cpp")
    header = read(VALUES / "TrainerValues.h")

    def test_both_lists_survive_the_clean_up(self):
        self.assertEqual(self.header.count("virtual bool Protected() override { return true; }"), 2)
        for name in ("TrainableSpellsValue", "AvailableTrainersValue"):
            self.assertIn("return KeptOrNew(bot, calculated, signature, value, [this] { return MakeList(); });",
                          body(self.source, "%s::Calculate()" % name))

    def test_signature_sums_the_spells_it_has(self):
        signature = body(self.source, "TrainerStateSignature TrainerStateSignature::Of(")
        self.assertIn("if (spell.state != PLAYERSPELL_REMOVED && !spell.disabled)", signature)
        self.assertIn("s.knownSpells += TrainerLists::SpellShare(spellId);", signature)
        self.assertNotIn(".size()", signature)

    def test_trainers_come_from_a_fresh_look_at_the_spells(self):
        trainers = body(self.source, "AvailableTrainersValue::MakeList()")
        self.assertLess(trainers.index("RESET_AI_VALUE2("), trainers.index(" = AI_VALUE2("))

    def test_line_is_written(self):
        self.assertIn("ai::TrainerLists::TakeLine(", read(ROOT / "host/BotHostAdapter.cpp"))


class QuestQuestionsTest(unittest.TestCase):
    source = read(VALUES / "QuestValues.cpp")

    def test_places_are_fetched_once_and_only_for_an_open_objective(self):
        need = body(self.source, "bool NeedForQuestValue::Calculate()")
        self.assertEqual(need.count("sTravelMgr.GetDestinations("), 1)
        self.assertLess(need.index('"need quest objective"'), need.index("sTravelMgr.GetDestinations("))
        after = need[need.index("return true;"):]
        self.assertIn("\t\t\tbreak;\n\t\t}", after)

    def test_roll_comes_before_the_cast_check(self):
        use = body(self.source, "bool CanUseItemOn::Calculate()")
        flute, roll = use.index("case 17117:"), use.index("bool const tryRandomCast = !urand(0, 20);")
        lost = use.index("if (!tryRandomCast && spellId != 19938)\n\t\treturn false;")
        self.assertLess(flute, roll)
        self.assertLess(roll, lost)
        self.assertLess(lost, use.index("CanCastSpell("))
        self.assertLess(lost, use.index("GetUnit("))
        self.assertEqual(use.count("urand("), 1)


class VendorTripTest(unittest.TestCase):
    def test_purse_before_bags(self):
        needed = body(read(VALUES / "MaintenanceValues.cpp"), "bool ai::VendorTripNeeded(")
        self.assertRegex(needed, r'"free money for".*> 0 && OutOfRations\(ai\);')


if __name__ == "__main__":
    unittest.main()
