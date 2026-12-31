"""P4: no new mutable static container in the core (static-container lint, no build).

The core updates maps on several threads at once (instance threads, cell threads, the bot pool), so a mutable
static container that more than one map can reach is a data race (lens2_qa.md tool 3). Every non-const static
container in src/game and src/scripts must be listed (a function-local static; a file-scope one, in an anonymous or
named namespace too, with or without "static"; a class's static member, in its header or defined as
"Type Class::name;" in the .cpp) in
tools/core_static_allowlist.txt with why it is safe or what it still is:
    <path>|<name>|<status>: <why>
status: locked (a lock guards every use), load-only (filled at startup, read after), world-thread (only the world
thread reaches it, or each map thread only its own entry while the world thread waits), dormant (event or one-off content, unlocked: a known race kept from spreading), known-race
(unfixed, ranked in lens2_qa.md). A new one fails until it is listed; a listed one gone from the source fails until
its line is removed (the list stays true). Fails on core a5080ca (Resonance Cascade's function-local
consecutiveProcsMap), passes on 98475c6.

The core is found by tools/core_source.py (TB_CORE_SRC overrides it); without one the tests are skipped.
Run: python -I tools/test_core_unlocked_statics.py
"""
import pathlib
import re
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from core_source import NOT_FOUND, core_dir

ROOT = pathlib.Path(__file__).resolve().parents[1]
CORE = core_dir()
ALLOWLIST = ROOT / "tools" / "core_static_allowlist.txt"
DIRS = ("src/game", "src/scripts")

STD_CONTAINER = r"(?:std::|robin_hood::)?(?:unordered_map|unordered_set|map|set|multimap|multiset|vector|list|deque)\s*<"
# A typedef'd container: a type name ending in Map, Set, List, Vector or Deque, and the core's own names.
TYPEDEF_CONTAINER = r"(?:\w+::)*\w*(?:Map|Set|List|Vector|Deque)\b|NameTo\w*Ptr\b"
STATIC_RE = re.compile(
    r"^[ \t]*static\s+(?!const\b|constexpr\b|thread_local\b|inline\s+const\b)(?:inline\s+)?"
    r"(?P<type>(?:" + STD_CONTAINER + r"[^;=(){]*?>|" + TYPEDEF_CONTAINER + r"))"
    r"(?P<cv>\s+const)?\s*[&*]?\s*(?P<name>\w+)\s*(?:;|=|\{)",
    re.M)


# A container defined at file scope without "static": a plain global, one in an anonymous or named namespace, or a
# class's static member defined in the .cpp ("Type Class::name;"). Matched only on file-scope lines.
GLOBAL_RE = re.compile(
    r"^[ \t]*(?!const\b|constexpr\b|extern\b|typedef\b|using\b|return\b|static\b)(?:inline\s+)?"
    r"(?P<type>(?:" + STD_CONTAINER + r"[^;=(){]*?>|" + TYPEDEF_CONTAINER + r"))"
    r"(?P<cv>\s+const)?\s+(?P<qual>(?:\w+::)*)(?P<name>\w+)\s*(?:;|=|\{)",
    re.M)
NAMESPACE_HEAD_RE = re.compile(r'(?:\bnamespace(?:\s+[\w:]+)?|extern\s*"C")\s*$')


def file_scope_lines(text):
    """The 1-based lines that start at file scope: every brace around them opens a namespace or extern "C"."""
    stack, scope = [], set()
    line, line_start, last_stmt = 1, True, 0
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if line_start:
            if all(stack):
                scope.add(line)
            line_start = False
        if c == "\n":
            line += 1
            line_start = True
            i += 1
        elif text.startswith("//", i):
            j = text.find("\n", i)
            i = n if j < 0 else j
        elif text.startswith("/*", i):
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            line += text.count("\n", i, j)
            i = j
        elif c in "\"'":
            j = i + 1
            while j < n and text[j] != c and text[j] != "\n":
                j += 2 if text[j] == "\\" else 1
            i = j + 1
        else:
            if c == "{":
                stack.append(bool(NAMESPACE_HEAD_RE.search(text[last_stmt:i])))
                last_stmt = i + 1
            elif c == "}":
                if stack:
                    stack.pop()
                last_stmt = i + 1
            elif c == ";":
                last_stmt = i + 1
            i += 1
    return scope


def scan():
    found = {}
    members = {}
    for d in DIRS:
        base = CORE / d
        for path in sorted(base.rglob("*")):
            if path.suffix not in (".cpp", ".h", ".hpp"):
                continue
            text = path.read_text(encoding="utf-8", errors="replace")
            rel = path.relative_to(CORE).as_posix()
            for m in STATIC_RE.finditer(text):
                if m.group("cv"):
                    continue
                found[(rel, m.group("name"))] = text.count("\n", 0, m.start()) + 1
            scope = None
            for m in GLOBAL_RE.finditer(text):
                if m.group("cv"):
                    continue
                if scope is None:
                    scope = file_scope_lines(text)
                line = text.count("\n", 0, m.start()) + 1
                if line not in scope:
                    continue
                if m.group("qual"):
                    members.setdefault((rel, m.group("name")), line)
                else:
                    found.setdefault((rel, m.group("name")), line)
    # A static member's "Type Class::name;" definition is listed under its header declaration when that was found.
    declared = {name for _, name in found}
    for key, line in members.items():
        if key[1] not in declared:
            found[key] = line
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


@unittest.skipIf(CORE is None, NOT_FOUND)
class CoreUnlockedStatics(unittest.TestCase):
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
