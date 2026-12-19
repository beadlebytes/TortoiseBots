"""T4 rule E: no new mutable function-local static container in ai/ (T4s S-c).

Bot turns run on several threads at once (ParallelInstanceTurns 2). A function-local static is built thread-safely
(C++11), but a static container that is filled or changed after that is a data race between runners. Every
non-const function-local static container in ai/ *.cpp carries a T4 marker on its line or one of the three lines
above it:
- T4_STATIC_INIT("..."): the audit's marker (runtime/T4ParallelAudit.h), which logs a first build in the phase; or
- a comment with "T4: read-only" saying why it is safe (built in its initializer and only read, or locked).
A new one without either fails this test: build it at load, make it const, or lock it and mark it.
"""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
CONTAINERS = r"(?:std::)?(?:unordered_map|unordered_set|map|set|multimap|multiset|vector|list|deque)\s*<"
# An indented static (in a .cpp: a function body or a lambda), not const or constexpr.
STATIC_RE = re.compile(r"^\s+static\s+(?!const\b|constexpr\b|thread_local\b)(?:inline\s+)?" + CONTAINERS)
MARKERS = ("T4_STATIC_INIT(", "T4: read-only")


def unmarked_statics(root):
    found = []
    for path in sorted((root / "ai").rglob("*.cpp")):
        lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
        for i, line in enumerate(lines):
            if not STATIC_RE.match(line):
                continue
            window = lines[max(0, i - 3):i + 1]
            if any(marker in text for text in window for marker in MARKERS):
                continue
            found.append("%s:%d: %s" % (path.relative_to(root).as_posix(), i + 1, line.strip()))
    return found


class T4StaticRuleTest(unittest.TestCase):
    def test_every_mutable_static_container_in_ai_is_marked(self):
        found = unmarked_statics(ROOT)
        self.assertEqual([], found, "unmarked function-local static containers (T4 rule E):\n" + "\n".join(found))

    def test_the_pattern_catches_a_cache_and_skips_const(self):
        self.assertTrue(STATIC_RE.match("    static std::map<uint32, std::string> cache;"))
        self.assertTrue(STATIC_RE.match("        static std::unordered_set<uint32> seen;"))
        self.assertFalse(STATIC_RE.match("    static const std::vector<uint32> ids = {1, 2};"))
        self.assertFalse(STATIC_RE.match("    static constexpr int kMax = 4;"))
        self.assertFalse(STATIC_RE.match("static std::map<uint32, uint32> fileScope;"))


if __name__ == "__main__":
    unittest.main()
