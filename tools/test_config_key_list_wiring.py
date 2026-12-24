"""FindConfigEntries reads a kept list of key names. A read of the config file that does not list them again hides a new key."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCE = (ROOT / "ai/playerbot/PlayerbotAIConfig.cpp").read_text(encoding="utf-8")


def body(head):
    start = SOURCE.index(head)
    return SOURCE[start:SOURCE.index("\n}\n", start)]


class ConfigKeyListWiring(unittest.TestCase):
    def test_every_read_of_the_file_lists_the_keys_again(self):
        reads = re.findall(r"\bconfig\.(?:SetSource|Reload)\(", SOURCE)
        listed = re.findall(r"ListConfigKeys\(config, config\.(?:SetSource|Reload)\(", SOURCE)
        self.assertEqual(len(reads), 4)
        self.assertEqual(len(listed), 4)

    def test_a_failed_read_is_not_asked_for_its_keys(self):
        self.assertRegex(body("bool ListConfigKeys("), r"if \(read\)\s*config\.GetKeys\(")

    def test_a_new_list_drops_the_kept_matches(self):
        self.assertIn("s_configMatches.clear()", body("bool ListConfigKeys("))

    def test_a_setting_read_does_not_walk_the_file(self):
        text = body("PlayerbotAIConfig::FindConfigEntries(")
        self.assertNotIn("GetKeys", text)
        self.assertIn("GetStringDefault", text)


if __name__ == "__main__":
    unittest.main()
