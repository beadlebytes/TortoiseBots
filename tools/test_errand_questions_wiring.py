"""The cheaper errand and quest questions: kept trainer lists, one quest lookup, the roll first, a section per purpose."""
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
            which = {"TrainableSpellsValue": "kSpells", "AvailableTrainersValue": "kTrainers"}[name]
            self.assertIn("return KeptOrNew(TrainerLists::%s, bot, calculated, signature, value, [this] { return MakeList(); });" % which,
                          body(self.source, "%s::Calculate()" % name))

    def test_kept_until_the_signature_changes(self):
        kept = body(self.source, "static List KeptOrNew(")
        steps = ["TrainerStateSignature const now = TrainerStateSignature::Of(bot);",
                 "if (calculated && now == signature)", "KeptAndCompare(", "return kept;",
                 "List fresh = make();", "which, fresh == kept);", "return fresh;",
                 "calculated = true;", "signature = now;", "Made(", "return make();"]
        places = [kept.index(step) for step in steps]
        self.assertEqual(places, sorted(places))

    def test_signature_sums_the_spells_it_has(self):
        signature = body(self.source, "TrainerStateSignature TrainerStateSignature::Of(")
        self.assertIn("if (spell.state != PLAYERSPELL_REMOVED && !spell.disabled)", signature)
        self.assertIn("s.knownSpells += TrainerLists::Share(spellId);", signature)
        self.assertIn("s.skills += TrainerLists::Share((skill << 16) | (base & 0xFFFF));", signature)
        self.assertNotIn(".size()", signature)

    def test_trainers_come_from_a_fresh_look_at_the_spells(self):
        trainers = body(self.source, "AvailableTrainersValue::MakeList()")
        self.assertLess(trainers.index("RESET_AI_VALUE2("), trainers.index(" = AI_VALUE2("))

    def test_line_is_written(self):
        self.assertIn("ai::TrainerLists::TakeLine(", read(ROOT / "host/BotHostAdapter.cpp"))
        docs, policy = read(ROOT / "docs/server/settings/logging.md"), read(ROOT / "ai/playerbot/policy/gear/TrainerListPolicy.h")
        for part in ("trainer lists (", "spells kept ", "; trainers kept ", ", made anew ", ", compared ", ", different "):
            self.assertIn(part, docs)
            self.assertIn(part, policy)


class QuestQuestionsTest(unittest.TestCase):
    source = read(VALUES / "QuestValues.cpp")

    def test_places_are_fetched_once_and_only_for_an_open_objective(self):
        need = body(self.source, "bool NeedForQuestValue::Calculate()")
        self.assertEqual(need.count("sTravelMgr.GetDestinations("), 1)
        self.assertLess(need.index('"need quest objective"'), need.index("sTravelMgr.GetDestinations("))
        after = need[need.index("return true;"):]
        self.assertIn("\t\t\tbreak;\n\t\t}", after)

    def test_roll_comes_before_the_cast_check(self):
        use = body(self.source, "bool CanUseItemOn::Ask(")
        flute, roll = use.index("case 17117:"), use.index("bool const tryRandomCast = won || !urand(0, 20);")
        lost = use.index("if (!tryRandomCast && spellId != 19938)\n\t\treturn false;")
        self.assertLess(flute, roll)
        self.assertLess(roll, lost)
        self.assertLess(lost, use.index("CanCastSpell("))
        self.assertLess(lost, use.index("GetUnit("))
        self.assertEqual(use.count("urand("), 1)
        # Only the compare of RpgRelevanceCache 2 wins the roll for its own bot.
        self.assertIn("bool const won = cheaplookups::WonItemRoll::For(ai) != nullptr;", use)


class PurposeSectionsTest(unittest.TestCase):
    def test_whole_question_is_timed_under_its_purpose(self):
        need = body(read(VALUES / "TravelValues.cpp"), "bool NeedTravelPurposeValue::Calculate()")
        scope = need.index("turnprof::SectionScope profPurpose(profSlots[profIndex], profName.c_str());")
        self.assertLess(need.index("if (turnprof::Active())"), scope)
        self.assertLess(scope, need.index("return false;"))


if __name__ == "__main__":
    unittest.main()
