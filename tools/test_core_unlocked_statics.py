"""P4: no new mutable static container in the core (static-container lint, no build).

The core updates maps on several threads at once (instance threads, cell threads, the bot pool), so a mutable
static container that more than one map can reach is a data race (lens2_qa.md tool 3). Every non-const static
container in src/game and src/scripts (function-local, file-scope or a class's static member) must be listed in
tools/core_static_allowlist.txt with why it is safe or what it still is:
    <path>|<name>|<status>: <why>
status: locked (a lock guards every use), load-only (filled at startup, read after), world-thread (only the world
thread reaches it), dormant (event or one-off content, unlocked: a known race kept from spreading), known-race
(unfixed, ranked in lens2_qa.md). A new one fails until it is listed; a listed one gone from the source fails until
its line is removed (the list stays true). Fails on core a5080ca (Resonance Cascade's function-local
consecutiveProcsMap), passes on 98475c6.

The core is ROOT.parents[1]; TB_CORE_SRC overrides it. Run: python -I tools/test_core_unlocked_statics.py
"""
import os
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
CORE = pathlib.Path(os.environ["TB_CORE_SRC"]) if os.environ.get("TB_CORE_SRC") else ROOT.parents[1]
ALLOWLIST = ROOT / "tools" / "core_static_allowlist.txt"
DIRS = ("src/game", "src/scripts")

STD_CONTAINER = r"(?:std::|robin_hood::)?(?:unordered_map|unordered_set|map|set|multimap|multiset|vector|list|deque)\s*<"
# A typedef'd container: a type name ending in Map, Set, List, Vector or Deque, and the core's own names.
TYPEDEF_CONTAINER = r"(?:\w+::)*\w*(?:Map|Set|List|Vector|Deque)\b|NameToPlayerPtr\b"
STATIC_RE = re.compile(
    r"^[ \t]*static\s+(?!const\b|constexpr\b|thread_local\b|inline\s+const\b)(?:inline\s+)?"
    r"(?P<type>(?:" + STD_CONTAINER + r"[^;=(){]*?>|" + TYPEDEF_CONTAINER + r"))"
    r"(?P<cv>\s+const)?\s*[&*]?\s*(?P<name>\w+)\s*(?:;|=|\{)",
    re.M)


def scan():
    found = {}
    for d in DIRS:
        base = CORE / d
        for path in sorted(base.rglob("*")):
            if path.suffix not in (".cpp", ".h", ".hpp"):
                continue
            text = path.read_text(encoding="utf-8", errors="replace")
            for m in STATIC_RE.finditer(text):
                if m.group("cv"):
                    continue
                rel = path.relative_to(CORE).as_posix()
                line = text.count("\n", 0, m.start()) + 1
                found[(rel, m.group("name"))] = line
    return found


def allowlist():
    entries = {}
    for raw in ALLOWLIST.read_text(encoding="utf-8").splitlines():
        raw = raw.strip()
        if not raw or raw.startswith("#"):
            continue
        parts = raw.split("|", 2)
        if len(parts) != 3 or ":" not in parts[2]:
            raise ValueError("bad allowlist line (path|name|status: why): " + raw)
        status = parts[2].split(":", 1)[0].strip()
        if status not in ("locked", "load-only", "world-thread", "dormant", "known-race"):
            raise ValueError("unknown status in allowlist line: " + raw)
        entries[(parts[0].strip(), parts[1].strip())] = parts[2].strip()
    return entries


class CoreUnlockedStatics(unittest.TestCase):
    def test_core_found(self):
        self.assertTrue((CORE / "src" / "game").is_dir(), "core source not found at %s (set TB_CORE_SRC)" % CORE)

    def test_every_static_container_is_listed(self):
        found = scan()
        allowed = allowlist()
        new = sorted("%s:%d %s" % (p, line, n) for (p, n), line in found.items() if (p, n) not in allowed)
        self.assertEqual([], new, "mutable static containers not in tools/core_static_allowlist.txt (lock them, "
                         "make them const or load-only, or list them with why):\n" + "\n".join(new))

    def test_no_stale_allowlist_lines(self):
        found = scan()
        stale = sorted("%s|%s" % key for key in allowlist() if key not in found)
        self.assertEqual([], stale, "allowlist lines whose static is gone from the source (remove them):\n" +
                         "\n".join(stale))


if __name__ == "__main__":
    unittest.main()
