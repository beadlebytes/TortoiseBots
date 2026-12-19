"""W-d: world-path statics are filled once at load and only read after (no build).

T5 runs world bots' turns on pool threads. A static map a turn fills lazily, or a reader that inserts on a miss
(std::map::operator[]), writes shared data from a turn. Pinned here:
- ChatHelper's name maps: filled once (ChatHelper::PrewarmStatics, std::call_once), not by every constructor; its
  readers use find (FindOr), never operator[] on those maps.
- MailAction's processor map: filled once (PrewarmProcessors), read with find.
- The capital inns (EnchantCapital): one function owns the magic statics (CapitalInnFor).
- PlayerbotAIConfig's load calls the three prewarms.
Already safe and not repeated here: EmoteAction and PossibleRpgTargetsValue (std::call_once in the constructor),
ItemUsageValue's reagent and vendor sets (filled at load). Function-local statics stay under test_t4_static_rule.py.
Run: python -I tools/test_w_d_prewarm.py
"""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
PB = ROOT / "ai" / "playerbot"
CHAT_MAPS = ("consumableSubClasses", "tradeSubClasses", "itemQualities", "projectileSubClasses", "itemClasses",
             "slots", "skills", "chats", "classes", "races", "specs")


def read(path):
    text = path.read_text(encoding="utf-8", errors="replace")
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def body(text, signature):
    start = text.index(signature)
    brace = text.index("{", start)
    depth = 0
    for i in range(brace, len(text)):
        depth += {"{": 1, "}": -1}.get(text[i], 0)
        if depth == 0:
            return text[brace:i + 1]
    raise AssertionError("unbalanced " + signature)


class WdPrewarmTest(unittest.TestCase):
    def test_chat_helper_constructor_only_prewarms(self):
        text = read(PB / "ChatHelper.cpp")
        ctor = body(text, "ChatHelper::ChatHelper(PlayerbotAI* ai)")
        self.assertIn("PrewarmStatics()", ctor)
        for name in CHAT_MAPS:
            self.assertNotRegex(ctor, r"\b%s\b" % name, "the constructor writes " + name)
        self.assertIn("std::call_once(s_once, &ChatHelper::FillStatics)", body(text, "void ChatHelper::PrewarmStatics()"))

    def test_chat_helper_readers_do_not_insert(self):
        text = read(PB / "ChatHelper.cpp")
        fill = body(text, "void ChatHelper::FillStatics()")
        rest = text.replace(fill, "")
        hits = [m.group(0) for name in CHAT_MAPS for m in re.finditer(r"\b%s\s*\[" % name, rest)]
        self.assertEqual([], hits, "operator[] on a shared ChatHelper map outside FillStatics (use FindOr)")

    def test_mail_processors_fill_once_and_find(self):
        text = read(PB / "strategy" / "actions" / "MailAction.cpp")
        self.assertIn("std::call_once(s_once", body(text, "void MailAction::PrewarmProcessors()"))
        execute = body(text, "bool MailAction::Execute(Event& event)")
        self.assertNotRegex(execute, r"\bprocessors\s*\[", "MailAction::Execute writes the processor map")
        self.assertIn("processors.find(", execute)

    def test_capital_inns_have_one_owner(self):
        text = read(ROOT / "runtime" / "EnchantCapital.cpp")
        self.assertEqual(2, len(re.findall(r"static CapitalInn const \w+ = FindCapitalInn\(", text)))
        self.assertIn("static CapitalInn const", body(text, "CapitalInn const& CapitalInnFor(bool alliance)"))

    def test_load_prewarms(self):
        text = read(PB / "PlayerbotAIConfig.cpp")
        for call in ("ChatHelper::PrewarmStatics();", "MailAction::PrewarmProcessors();",
                     "TortoiseBots::EnchantCapital::PrewarmInns();"):
            self.assertIn(call, text)


if __name__ == "__main__":
    unittest.main()
