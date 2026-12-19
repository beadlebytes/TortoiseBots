"""T4 rule E (DB): no synchronous character-DB read a bot turn reaches without a phase guard (wow, 2026-12-18).

A synchronous CharacterDatabase query inside the parallel phase stalls every runner at the join, and on turtle_char's
MyISAM tables it is the class of the 542 s world freeze CharDbOffTick removed. So every function in the module that
runs CharacterDatabase.Query / PQuery / DirectExecute / DirectPExecute (a "sink") must be either:
- guarded: its body, before the query, names T4_GUARD, T4_SERIAL, InParallelBotPhase or RequestSerialTurn (the
  query waits for or skips the phase: GuildOrderAccess GuildHasBank, GenericActions stored pet lookup); or
- not reached from ai/: no chain of calls from a function defined under ai/ reaches it without passing a guarded
  function first.
The walk is by name over top-level function definitions in ai/, runtime/, commands/, host/ and behavior/ *.cpp (a
header's inline body is not read), backwards from each sink, up to MAX_DEPTH calls. A call matches a definition by
its last name part; GENERIC names (Load, Update, Execute...) are too common to follow by name and stop the walk, and
are listed in the test output so a reviewer sees what was not traced. A reached sink stays allowed only while it is
in KNOWN_REACHED with its ruling; the test fails on a new one and on a stale entry.
"""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
SCAN_DIRS = ("ai", "runtime", "commands", "host", "behavior")
MAX_DEPTH = 5
QUERY_RE = re.compile(r"CharacterDatabase\s*\.\s*(?:P?Query|DirectP?Execute)\s*\(")
GUARD_RE = re.compile(r"\b(?:T4_GUARD\w*|T4_SERIAL|InParallelBotPhase|RequestSerialTurn)\b")
HEADER_NAME_RE = re.compile(r"([A-Za-z_~][\w]*(?:::[A-Za-z_~][\w]*)*)\s*\(")
CALL_RE = re.compile(r"\b([A-Za-z_]\w*)\s*\(")
KEYWORDS = {"if", "for", "while", "switch", "return", "sizeof", "catch", "static_cast", "reinterpret_cast",
            "const_cast", "dynamic_cast", "defined", "decltype", "alignof", "new", "delete", "throw"}
# Names too common to follow by name: the walk stops there (reported, not failed).
GENERIC = {"Load", "Update", "Execute", "Initialize", "Init", "Get", "Set", "Find", "Add", "Remove", "Clear", "Start",
           "Stop", "Reset", "Claim", "Release", "Save", "Run", "Handle", "Check", "Calculate", "isUseful", "GetStatus", "Empty",
           "isPossible", "Instance", "size", "empty", "find", "insert", "erase", "push_back", "c_str", "str"}

# A sink a turn reaches, with its ruling. Key: "path:QualifiedName" of the sink.
KNOWN_REACHED = {}  # BotManager::GetOwnedCharacter: answered from the owner cache in the phase (OwnerCache.h)

# Functions under ai/ that never run in a bot turn (load time, a config reload): the walk goes on through them to
# their own callers instead of counting them as a turn. Key: "path:QualifiedName", value: why.
OFF_TURN = {
    "ai/playerbot/PlayerbotAIConfig.cpp:PlayerbotAIConfig::Initialize": "config load (startup, .reload)",
    "ai/playerbot/strategy/CustomStrategy.cpp:CustomStrategy::WarmAll": "load-time warm (ai::WarmCustomStrategies)",
    "ai/playerbot/strategy/CustomStrategy.cpp:ai::WarmCustomStrategies": "load time (BotHostAdapter, host start)",
}


def functions(path):
    """Top-level definitions: (qualified name, header line index, body lines) for a header at column 0 whose body
    opens with '{' at column 0 on the header line's next lines and closes with '}' at column 0."""
    lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
    out = []
    i = 0
    while i < len(lines):
        line = lines[i]
        if line and not line[0].isspace() and "(" in line and not line.startswith(("#", "//", "/*", "}", "{")) \
                and not line.rstrip().endswith(";"):
            j = i
            while j < len(lines) and j < i + 8 and lines[j] != "{" and not lines[j].rstrip().endswith(";"):
                j += 1
            if j < len(lines) and lines[j] == "{":
                k = j + 1
                while k < len(lines) and lines[k] != "}":
                    k += 1
                names = [n for n in HEADER_NAME_RE.findall(line) if n.split("::")[-1] not in KEYWORDS]
                if names:
                    out.append((names[0], i, lines[j + 1:k]))
                i = k + 1
                continue
        i += 1
    return out


STRIP_RE = re.compile(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"', re.S)


def code_only(text):
    """The body without comments and string literals: a name in a comment or a log line is not a call."""
    return STRIP_RE.sub(" ", text)


def scan():
    defs = []  # (rel path, qualified name, body text)
    for d in SCAN_DIRS:
        for p in sorted((ROOT / d).rglob("*.cpp")):
            rel = p.relative_to(ROOT).as_posix()
            for name, _, body in functions(p):
                defs.append((rel, name, code_only("\n".join(body))))
    return defs


def guarded_before(body, match_start):
    return GUARD_RE.search(body[:match_start]) is not None


def reached_sinks():
    defs = scan()
    by_short = {}
    for rel, name, body in defs:
        by_short.setdefault(name.split("::")[-1], []).append((rel, name, body))
    calls = {(rel, name): set(CALL_RE.findall(body)) for rel, name, body in defs}
    guarded = {(rel, name) for rel, name, body in defs if GUARD_RE.search(body)}

    sinks = []
    for rel, name, body in defs:
        m = QUERY_RE.search(body)
        if m and not guarded_before(body, m.start()):
            sinks.append((rel, name))

    reached = {}
    stopped = set()
    for sink in sinks:
        frontier = [(sink, [sink])]
        seen = {sink}
        hit = None
        for _ in range(MAX_DEPTH):
            nxt = []
            for (rel, name), chain in frontier:
                short = name.split("::")[-1]
                if short in GENERIC:
                    stopped.add(short)
                    continue
                for caller, called in calls.items():
                    if caller in seen or short not in called or caller in guarded:
                        continue
                    seen.add(caller)
                    if caller[0].startswith("ai/") and "%s:%s" % caller not in OFF_TURN:
                        hit = chain + [caller]
                        break
                    nxt.append((caller, chain + [caller]))
                if hit:
                    break
            if hit or not nxt:
                break
            frontier = nxt
        if hit:
            reached["%s:%s" % sink] = " <- ".join("%s:%s" % c for c in hit)
    return sinks, reached, stopped


class CharDbReach(unittest.TestCase):
    def test_no_new_unguarded_sink_a_turn_reaches(self):
        sinks, reached, stopped = reached_sinks()
        self.assertGreater(len(sinks), 20, "the scan found too few query sites: the parser broke")
        new = {k: v for k, v in reached.items() if k not in KNOWN_REACHED}
        self.assertEqual(new, {}, "a bot turn reaches a synchronous character-DB read with no phase guard: guard it "
                                  "(T4_GUARD / RequestSerialTurn / a cache warmed off the phase) or rule it in "
                                  "KNOWN_REACHED")
        print("\nnot traced by name (generic): " + ", ".join(sorted(stopped)))

    def test_known_entries_are_live(self):
        _, reached, _ = reached_sinks()
        stale = sorted(k for k in KNOWN_REACHED if k not in reached)
        self.assertEqual(stale, [], "KNOWN_REACHED lists a sink no turn reaches now: drop it")

    def test_off_turn_entries_exist(self):
        names = {"%s:%s" % (rel, name) for rel, name, _ in scan()}
        self.assertEqual(sorted(k for k in OFF_TURN if k not in names), [], "OFF_TURN names a function that is gone")

    def test_owner_row_writes_keep_the_cache(self):
        # The owner cache answers IsBotOwnerOrGm in the phase (OwnerCache.h): a stale "owner" is a security bug, so every
        # write to tortoise_bots_owned_character updates or erases the cached row within the next 25 lines (wow,
        # 2026-12-18). Writers today: RegisterOwnedCharacter (REPLACE) and CharacterCleanup (DELETE).
        write = re.compile(r"(?:REPLACE|INSERT|UPDATE|DELETE)[^\"]*`tortoise_bots_owned_character`", re.I)
        found = 0
        for d in SCAN_DIRS:
            for p in sorted((ROOT / d).rglob("*.cpp")):
                lines = p.read_text(encoding="utf-8", errors="replace").splitlines()
                for i, line in enumerate(lines):
                    if write.search(line) or (line.strip().startswith('"') and i and write.search(lines[i - 1] + line)):
                        found += 1
                        after = "\n".join(lines[i:i + 25])
                        self.assertTrue("OwnerCache::Forget(" in after or "cache.rows[" in after,
                                        "%s:%d writes tortoise_bots_owned_character without the owner cache"
                                        % (p.relative_to(ROOT).as_posix(), i + 1))
        self.assertGreaterEqual(found, 2, "the owner-row writers were not found: the scan broke")

    def test_guild_bank_reads_are_guarded(self):
        # The fix that started this test: the guild bank reads a supply planner turn makes never query in the phase.
        body = (ROOT / "runtime/GuildOrderAccess.cpp").read_text(encoding="utf-8")
        for fn in ("uint32_t GuildBankTabCount(uint32_t guildId)", "bool GuildHasBank(uint32_t guildId)",
                   "uint32_t GuildBankItemCount(uint32_t guildId, uint32_t itemId)"):
            start = body.index(fn)
            end = body.index("\n}", start)
            self.assertIn("InParallelBotPhase()", body[start:end], fn)
        # A miss in the phase defers the decision; it never reads as "no bank" (wow, 2026-12-18): the supply ladder
        # and the delivery leg ask GuildBankKnown before they route on the bank.
        values = (ROOT / "ai/playerbot/strategy/values/GuildValues.cpp").read_text(encoding="utf-8")
        start = values.index("void RefreshGuildOrderSupply(PlayerbotAI* ai, Player* bot, OrderRecord const& order)")
        self.assertIn("GuildBankKnown(", values[start:start + 900], "RefreshGuildOrderSupply")
        travel = (ROOT / "ai/playerbot/strategy/actions/ChooseTravelTargetAction.cpp").read_text(encoding="utf-8")
        start = travel.index("GuildBankTabCount(bot->GetGuildId())")
        self.assertIn("GuildBankKnown(", travel[start - 2500:start], "the guild order delivery leg")


if __name__ == "__main__":
    unittest.main()
