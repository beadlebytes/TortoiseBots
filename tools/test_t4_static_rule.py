"""T4 rule E: no new mutable function-local static container in the module code a bot turn can reach (T4s S-c).

Bot turns run on several threads at once (ParallelInstanceTurns 2). A function-local static is built thread-safely
(C++11), but a static container that is filled or changed after that is a data race between runners. Every
non-const function-local static container in ai/, commands/, runtime/, host/ and behavior/ *.cpp (SCAN_DIRS; bot
commands run inside turns) carries a T4 marker on its line or one of the three lines above it:
- T4_STATIC_INIT("..."): the audit's marker (runtime/T4ParallelAudit.h), which logs a first build in the phase; or
- a comment with "T4: read-only" (built in its initializer and only read), "T4: locked" (say by what) or
  "T4: world-thread" (no bot-turn caller: only the world thread, off the parallel phase, reaches it).
The statics found when the scan was widened that a turn may reach are listed in PENDING_T4_AUDIT until ruled on.
A new one without either fails this test: build it at load, make it const, or lock it and mark it.

Rule E2 (wow, 2026-12-18; the ahMaps deadlock, 7fc86bed5): a once or a magic-static initializer must not take the
phase lock. std::call_once and a function-local static's initialization hold an internal lock while their body runs;
a body that waits on the phase lock (T4_GUARD, T4_GUARD_SERIAL, T4_SERIAL, a shared value's first read through
GAI_VALUE, a DB query behind its guard) deadlocks with a runner that holds the phase lock and reaches the same once.
Read shared values and do guarded work before the once, and keep its body pure (MaintenanceValues.cpp ahMaps), or
build it at load (WarmSpellListCaches). The check: no such token inside a call_once lambda or a static's
initializer lambda in ai/, runtime/, commands/, behavior/ (a named initializer function is not followed: name it in
the audit instead).
"""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
CONTAINERS = r"(?:std::)?(?:unordered_map|unordered_set|map|set|multimap|multiset|vector|list|deque)\s*<"
# An indented static (in a .cpp: a function body or a lambda), not const or constexpr.
STATIC_RE = re.compile(r"^\s+static\s+(?!const\b|constexpr\b|thread_local\b)(?:inline\s+)?" + CONTAINERS)
# Not a mutable variable: "std::set<..> const name" (const after the type) or a function returning a container.
NOT_VAR_RE = re.compile(r">\s*const\s+\w+\s*(?:=|\{|;)|>\s*\w+\s*\(\s*(?:$|[A-Za-z_:<>&*\s,]+\w+\s*[,)])")
MARKERS = ("T4_STATIC_INIT(", "T4: read-only", "T4: locked", "T4: world-thread")
# Every module folder a bot turn can reach (bot commands run inside turns: HandleCommands).
SCAN_DIRS = ("ai", "commands", "runtime", "host", "behavior")

# Rule E2: tokens that reach the phase lock, and the bodies they must stay out of.
PHASE_LOCK_TOKENS = ("T4_GUARD", "T4_SERIAL", "GAI_VALUE", "AI_VALUE", "Query(", "Execute(")
ONCE_RE = re.compile(r"std::call_once\s*\(|^\s+static\b[^;=]*=\s*\[", re.M)


def body_after(text, start):
    """The text of the first {...} block at or after start (braces balanced), or ''."""
    brace = text.find("{", start)
    if brace < 0:
        return ""
    depth = 0
    for i in range(brace, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return text[brace:i + 1]
    return ""


def phase_lock_in_once(root):
    found = []
    for top in SCAN_DIRS:
        for path in sorted((root / top).rglob("*.cpp")):
            text = path.read_text(encoding="utf-8", errors="replace")
            # Comments out (newlines kept, so line numbers hold): a comment may name call_once or a token.
            text = re.sub(r"/\*.*?\*/", lambda c: re.sub(r"[^\n]", " ", c.group(0)), text, flags=re.S)
            text = re.sub(r"//[^\n]*", "", text)
            for m in ONCE_RE.finditer(text):
                body = body_after(text, m.end())
                for token in PHASE_LOCK_TOKENS:
                    if token in body:
                        line = text.count("\n", 0, m.start()) + 1
                        found.append("%s:%d: %s in a once body" % (path.relative_to(root).as_posix(), line, token))
                        break
    return found


# Rule E widened to commands/, runtime/, host/, behavior/ (coder 1 and wow, 2026-12-18): bot commands run inside turns.
# The statics found then that a bot turn may reach, not marked yet: each needs a ruling (locked, written only off the
# phase so runners only read, per-instance so one runner, or a fix), then a marker. "turn:" = a call chain from ai/
# with no lock on it; "name:" = reached only through a common function name (Update, Execute...), check by hand.
# A listed static that gets its marker must leave this list (stale entries fail); a new unmarked one fails at once.
PENDING_T4_AUDIT = {
    ("commands/Commander.cpp", "static std::unordered_map<uint64, ai::GuidPosition> saved;"): "name: SavedFollowTargets",
    ("commands/Commander.cpp", "static std::unordered_map<uint64, CommanderView> views;"): "name: CommanderViews",
    ("commands/Commander.cpp", "static std::unordered_map<uint64, DungeonRunSlot> runs;"):
        "turn: RunSlotOf from AreaTriggerAction, WaitForAttackStrategy, StartFightStartHold, UpdateAI (insert/erase are "
        "T4_GUARDed; readers are not)",
    ("commands/Commander.cpp", "static std::unordered_map<uint64, uint64> bots;"):
        "turn: RunBackPassive, RunWalkers via HandleCommand -> NoteHumanChatOrder -> PauseDungeonRunForPlayer",
    ("commands/Commander.cpp", "static std::unordered_map<uint32, RaidLayoutApplied> layouts;"):
        "turn: RaidTankHealerSeat from FindBossTankPost, PartyMemberToHeal; IsRaidFocusHealer from PlayerbotDbStore::Save",
    ("commands/Commander.cpp", "static std::unordered_map<uint64, HeldAttack> held;"): "name: HeldAttacks",
    ("commands/Commander.cpp", "static std::unordered_map<uint64, CommanderTask> tasks;"): "name: CommanderTasks",
    ("commands/Commander.cpp", "static std::unordered_map<uint32, RitualGroup> groups;"): "name: RitualGroups",
    ("commands/Commander.cpp", "static std::unordered_map<uint32, EnterOrderState> orders;"): "name: EnterOrders",
    ("commands/Commander.cpp", "static std::vector<CommanderTask> pending;"): "name: PendingStanceRestores",
    ("commands/Commander.cpp", "static std::vector<PendingRunIcon> pending;"): "name: PendingRunCcIcons",
    ("commands/Commander.cpp", "static std::unordered_map<uint32, uint32> groups;"):
        "turn: KeptRunGroups via LongStuckRescue -> KeepsRunGroup",
    ("runtime/GuildOrderAccess.cpp",
     "static std::unordered_map<uint32_t, std::pair<bool, std::chrono::steady_clock::time_point>> cache;"):
        "turn: GuildHasBank from FindSupplyCandidate, ChooseSourceStep",
    ("runtime/GuildOrderAccess.cpp",
     "static std::unordered_map<uint32_t, std::pair<Stock, std::chrono::steady_clock::time_point>> cache;"):
        "turn: GuildBankItemCount from FindSupplyCandidate",
    ("runtime/GuildOrderStore.cpp", "static std::unordered_map<uint32_t, uint32_t> lastBeat;"): "name: Update",
    ("runtime/LftBotFillService.cpp", "static std::set<std::string> loggedUnknown;"): "name: FindDungeonLevelRange",
    ("runtime/RunTrace.cpp", "static std::vector<Player*> found;"): "turn: ResolveBots via DoNextAction -> Sample",
    ("runtime/RunTrace.cpp", "static std::vector<Player*> bots;"): "turn: RunTraceService::Sample from DoNextAction",
    ("runtime/RunTrace.cpp", "static std::vector<RunTrace::BotSample> botSamples;"): "turn: RunTraceService::Sample",
    ("runtime/RunTrace.cpp", "static std::vector<RunTrace::MobSample> mobSamples;"): "turn: RunTraceService::Sample",
    ("runtime/RunTrace.cpp", "static std::unordered_set<uint64_t> frameMobs;"): "turn: RunTraceService::Sample",
    ("runtime/RunTrace.cpp", "static std::list<ObjectGuid> cached;"): "turn: RunTraceService::Sample",
    ("runtime/RunTrace.cpp", "static std::vector<RunTrace::MemberState> members;"): "turn: RunTraceService::Sample",
    ("runtime/RunTrace.cpp", "static std::vector<uint64_t> scopeList;"): "turn: RunTraceService::Sample",
}
# How many unmarked statics with that text each pending entry may cover (two "bots" maps share one text).
PENDING_COUNT = {("commands/Commander.cpp", "static std::unordered_map<uint64, uint64> bots;"): 2}


def unmarked_statics(root):
    found = []
    paths = [p for top in SCAN_DIRS if (root / top).is_dir() for p in sorted((root / top).rglob("*.cpp"))]
    for path in paths:
        lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
        for i, line in enumerate(lines):
            if not STATIC_RE.match(line) or NOT_VAR_RE.search(line):
                continue
            window = lines[max(0, i - 3):i + 1]
            if any(marker in text for text in window for marker in MARKERS):
                continue
            found.append("%s:%d: %s" % (path.relative_to(root).as_posix(), i + 1, line.strip()))
    return found


class T4StaticRuleTest(unittest.TestCase):
    def test_every_mutable_static_container_in_ai_is_marked(self):
        found = unmarked_statics(ROOT)
        seen = {}
        new = []
        for f in found:
            path, _, text = f.split(":", 2)
            key = (path, text.strip())
            seen[key] = seen.get(key, 0) + 1
            if key not in PENDING_T4_AUDIT or seen[key] > PENDING_COUNT.get(key, 1):
                new.append(f)
        self.assertEqual([], new, "unmarked function-local static containers (T4 rule E; mark them, or rule on them "
                         "with the T4 owner):\n" + "\n".join(new))
        stale = sorted("%s: %s" % key for key in PENDING_T4_AUDIT if key not in seen)
        self.assertEqual([], stale, "PENDING_T4_AUDIT entries now marked or gone (remove them):\n" + "\n".join(stale))

    def test_queued_chat_commands_force_a_serial_turn(self):
        # The "T4: world-thread" markers in commands/ hold only while a bot with queued chat commands takes a serial
        # turn (b16c0113f): HandleCommands reaches the command handlers through a dispatch table no call chain shows.
        text = (ROOT / "runtime" / "BotManager.cpp").read_text(encoding="utf-8", errors="replace")
        m = re.search(r"^uint64_t\s+T4BatchKey\s*\(", text, re.M)
        self.assertIsNotNone(m, "T4BatchKey not found: re-pin")
        body = body_after(text, m.end())
        serial = re.search(r"if\s*\(\s*ai\s*&&\s*ai->QueuedChatCommandCount\(\)\s*\)\s*return\s+0\s*;", body)
        self.assertIsNotNone(serial, "T4BatchKey no longer keeps a bot with queued chat commands serial (b16c0113f): "
                             "the commands/ 'T4: world-thread' markers are not true any more")
        key = body.find("<< 32")
        self.assertTrue(0 <= serial.start() < key, "the queued-command check must come before the batch key is made")
        markers = sum(path.read_text(encoding="utf-8", errors="replace").count("chat commands force a serial turn")
                      for top in SCAN_DIRS if (ROOT / top).is_dir() for path in (ROOT / top).rglob("*.cpp"))
        self.assertGreater(markers, 0)

    def test_no_once_body_takes_the_phase_lock(self):
        found = phase_lock_in_once(ROOT)
        self.assertEqual([], found, "a once or static initializer reaches the phase lock (T4 rule E2):\n" +
                         "\n".join(found))

    def test_the_once_check_catches_a_guarded_body(self):
        bad = "void f()\n{\n    std::call_once(flag, []()\n    {\n        T4_SERIAL();\n    });\n}\n"
        m = ONCE_RE.search(bad)
        self.assertIn("T4_SERIAL", body_after(bad, m.end()))
        lam = "    static bool const on = []()\n    {\n        return GAI_VALUE(bool, \"x\");\n    }();\n"
        self.assertTrue(ONCE_RE.search(lam))

    def test_the_pattern_catches_a_cache_and_skips_const(self):
        self.assertTrue(STATIC_RE.match("    static std::map<uint32, std::string> cache;"))
        self.assertTrue(STATIC_RE.match("        static std::unordered_set<uint32> seen;"))
        self.assertFalse(STATIC_RE.match("    static const std::vector<uint32> ids = {1, 2};"))
        self.assertFalse(STATIC_RE.match("    static constexpr int kMax = 4;"))
        self.assertFalse(STATIC_RE.match("static std::map<uint32, uint32> fileScope;"))
        # const after the type, and a function returning a container, are not mutable statics.
        self.assertTrue(NOT_VAR_RE.search("    static std::set<std::string> const whitelist = {"))
        self.assertTrue(NOT_VAR_RE.search("static std::unordered_map<uint32_t, Row> ReadRows("))
        self.assertFalse(NOT_VAR_RE.search("    static std::vector<Player*> bots;"))
        self.assertFalse(NOT_VAR_RE.search("    static std::map<std::pair<uint64, uint64>, Read> reads;"))


if __name__ == "__main__":
    unittest.main()
