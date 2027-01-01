"""Guard (wow, 2026-12-19): R137b failed to LINK (LNK2005) because two commands/*.cpp files each defined
TortoiseBots::BotCommands::HandleRoster, and the `.bot` table listed "roster" twice. /Zs cannot see either.
Fails on a duplicate name in a command table ({"name", Handle...}) or a duplicate external Handle* definition
(column 0 `bool HandleX(`, not static) across commands/*.cpp.
Run: python -I tools/test_command_names.py"""
import collections
import pathlib
import re
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
TABLE_RE = re.compile(r'^\s*\{"([A-Za-z0-9_-]+)",\s*(Handle\w+)\s*,', re.M)
DEF_RE = re.compile(r'^bool (Handle\w+)\(ChatHandler\*', re.M)


def main():
    failures = []
    defs = collections.defaultdict(list)
    for path in sorted((ROOT / "commands").glob("*.cpp")):
        text = path.read_text(encoding="utf-8", errors="replace")
        names = collections.Counter(m.group(1) for m in TABLE_RE.finditer(text))
        for name, n in names.items():
            if n > 1:
                failures.append(f"{path.name}: command name \"{name}\" is in a table {n} times")
        for m in DEF_RE.finditer(text):
            defs[m.group(1)].append(f"{path.name}:{text.count(chr(10), 0, m.start()) + 1}")
    for fn, sites in sorted(defs.items()):
        if len(sites) > 1:
            failures.append(f"{fn} defined more than once (LNK2005): {', '.join(sites)}")
    if not defs:
        failures.append("no Handle* definitions found: the pattern is stale")
    for f in failures:
        print("FAIL", f)
    print("OK" if not failures else f"FAILED {len(failures)}")
    return 1 if failures else 0


class CommandNames(unittest.TestCase):
    def test_no_name_or_handler_twice(self):
        self.assertEqual(main(), 0)


if __name__ == "__main__":
    sys.exit(main())
