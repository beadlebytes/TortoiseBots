"""P4: the core's fixed races stay fixed (source pins, no build).

Each pin reads the core source and asserts the lock a fix added still sits where the race was: the function body
(or the declaration) must hold the named guard. A refactor that drops one fails here, before a round finds it.
The pins (lens2_qa.md tool 3; WOW Desktop 2026-12-18): fail on core a5080ca, pass on 98475c6.
- ChannelBroadcaster::EnqueueMessage: producers into the SPSC queue take EnqueueLock (6b4ec5c).
- spell_mage Resonance Cascade: the proc map is a locked file-scope map, no function-local static (6dc4aef).
- ObjectMgr::GeneratePetNumber: one caller at a time (7755816).
- CharacterDatabaseCache: every method that touches the pet maps locks m_lock (7755816).
- CreatureGroups: an instanced map uses its own copy, made under the map's lock (2fb1c4d).
- MapPersistentState: Set*/Get*RespawnTime, ClearRespawnTimes and the grid add/remove under m_stateLock (b3e08bb,
  P8); Creature and GameObject pool changes go through Map::DeferPoolOp first (P8).
- spell_mage Ignite: every s_igniteContributions lookup is keyed by MakeIgniteKey (map, instance, guid; d4d6fc6).
- P0/P0b: SpellAuraHolder::GetCaster/GetRealCaster resolve through OnTargetsMapOrNull; Spell.cpp keeps its
  OnCastersMapOrNull sites (a floor on the count: an upstream merge that drops one fails here).
These are the fixes an upstream merge is most likely to undo (wow, 2026-12-18).

The core is ROOT.parents[1] (the module sits in <core>/src/modules/TortoiseBots); TB_CORE_SRC overrides it (a
clone checked out at another commit). Run: python -I tools/test_core_lock_pins.py
"""
import os
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
CORE = pathlib.Path(os.environ["TB_CORE_SRC"]) if os.environ.get("TB_CORE_SRC") else ROOT.parents[1]


def read(rel):
    path = CORE / rel
    return path.read_text(encoding="utf-8", errors="replace")


def body(text, signature_re):
    """The brace-matched body of the first function whose header matches signature_re, or None."""
    m = re.search(signature_re, text)
    if not m:
        return None
    start = text.find("{", m.end())
    if start < 0:
        return None
    depth = 0
    for i in range(start, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return text[start:i + 1]
    return None


class CoreLockPins(unittest.TestCase):
    def test_core_found(self):
        self.assertTrue((CORE / "src" / "game").is_dir(), "core source not found at %s (set TB_CORE_SRC)" % CORE)

    def test_channel_broadcaster_enqueue_locked(self):
        text = read("src/game/Handlers/ChannelBroadcaster.cpp")
        b = body(text, r"void\s+ChannelBroadcaster::EnqueueMessage\s*\(")
        self.assertIsNotNone(b, "ChannelBroadcaster::EnqueueMessage not found")
        enq = b.find("MessageQueue.enqueue")
        guard = b.find("EnqueueLock()")
        self.assertTrue(enq >= 0, "EnqueueMessage no longer enqueues: re-pin")
        self.assertTrue(0 <= guard < enq, "MessageQueue.enqueue without the EnqueueLock guard before it (SPSC queue)")

    def test_mage_resonance_map_locked(self):
        text = read("src/scripts/spells/spell_mage.cpp")
        self.assertNotRegex(text, r"\n[ \t]+static\s+std::map<\s*ObjectGuid\s*,\s*ResonanceCascadeProcData",
                            "a function-local static proc map is back (6dc4aef)")
        self.assertIn("s_resonanceCascadeProcsMutex", text)
        uses = [m.start() for m in re.finditer(r"s_resonanceCascadeProcs\b(?!Mutex)", text)]
        self.assertTrue(uses, "Resonance Cascade proc map not found: re-pin")
        # Every use after its declaration sits in a block that took the mutex (a lock_guard on it earlier in the
        # same function: the nearest preceding function header).
        decl = uses[0]
        for pos in uses[1:]:
            head = text.rfind("\n{", 0, pos)  # the enclosing function's opening brace (column 0)
            self.assertIn("lock_guard<std::mutex> guard(s_resonanceCascadeProcsMutex)", text[head:pos],
                          "s_resonanceCascadeProcs used without its mutex at offset %d" % pos)
        self.assertGreater(len(uses), 1)
        self.assertGreater(uses[1], decl)

    def test_generate_pet_number_locked(self):
        text = read("src/game/ObjectMgr.cpp")
        b = body(text, r"uint32\s+ObjectMgr::GeneratePetNumber\s*\(\s*\)")
        self.assertIsNotNone(b, "ObjectMgr::GeneratePetNumber not found")
        self.assertRegex(b, r"lock_guard<std::mutex>\s+\w+\(\s*s_petNumberLock\s*\)|fetch_add",
                         "GeneratePetNumber reads and bumps the counter unlocked (7755816)")

    def test_character_database_cache_locked(self):
        header = read("src/game/Database/CharacterDatabaseCache.h")
        self.assertRegex(header, r"std::recursive_mutex\s+m_lock\s*;", "CharacterDatabaseCache lost m_lock")
        text = read("src/game/Database/CharacterDatabaseCache.cpp")
        names = re.findall(r"^[A-Za-z][\w:<>\*\s]*?CharacterDatabaseCache::(\w+)\s*\(", text, re.M)
        self.assertTrue(names, "no CharacterDatabaseCache methods found: re-pin")
        unlocked = []
        for name in names:
            b = body(text, r"CharacterDatabaseCache::" + name + r"\s*\(")
            if b is None:
                continue
            touches = re.search(r"m_petsBy\w+|m_characterPet\w*|m_petSpell\w*|m_petAura\w*", b)
            if touches and "guard(m_lock)" not in b:
                unlocked.append(name)
        self.assertEqual([], unlocked, "CharacterDatabaseCache methods touch the pet maps without m_lock (7755816)")

    def test_creature_group_copy_per_map(self):
        groups = read("src/game/CreatureGroups.cpp")
        self.assertRegex(groups, r"GetMap\(\)->GetCreatureGroupCopy\(", "instanced maps share one DB group again (2fb1c4d)")
        b = body(groups, r"CreatureGroup\s*\*\s*Map::GetCreatureGroupCopy\s*\(")
        self.assertIsNotNone(b, "Map::GetCreatureGroupCopy not found")
        self.assertIn("guard(m_creatureGroupCopiesLock)", b)
        self.assertIn("m_creatureGroupCopiesLock", read("src/game/Maps/Map.h"))

    def test_respawn_tables_locked(self):
        text = read("src/game/Maps/MapPersistentStateMgr.cpp")
        for fn in ("SetCreatureRespawnTime", "SetGORespawnTime"):
            b = body(text, r"void\s+MapPersistentState::" + fn + r"\s*\(")
            self.assertIsNotNone(b, fn + " not found")
            self.assertIn("lock(m_stateLock)", b, fn + " writes the respawn table unlocked (P8, b3e08bb)")
        for fn in ("ClearRespawnTimes", "AddCreatureToGrid", "RemoveCreatureFromGrid", "AddGameobjectToGrid",
                   "RemoveGameobjectFromGrid"):
            b = body(text, r"void\s+MapPersistentState::" + fn + r"\s*\(")
            self.assertIsNotNone(b, fn + " not found")
            self.assertIn("lock(m_stateLock)", b, fn + " runs unlocked (P8, b3e08bb)")
        header = read("src/game/Maps/MapPersistentStateMgr.h")
        for fn in ("GetCreatureRespawnTime", "GetGORespawnTime"):
            b = body(header, r"time_t\s+" + fn + r"\s*\([^)]*\)\s*const")
            self.assertIsNotNone(b, fn + " not found")
            self.assertIn("lock(m_stateLock)", b, fn + " reads the respawn table unlocked (P8, b3e08bb)")

    def test_pool_ops_deferred(self):
        # Every pool spawn/despawn/update from a creature or gameobject sits after a DeferPoolOp check in the same
        # function (a cell thread's pool change runs after the phase).
        calls = re.compile(r"sPoolMgr\.(?:UpdatePool<|GetPool\w+\([^)]*\)\.(?:DespawnObject|SpawnObject)\()")
        total = 0
        for rel in ("src/game/Objects/Creature.cpp", "src/game/Objects/GameObject.cpp"):
            text = read(rel)
            for m in calls.finditer(text):
                total += 1
                head = text.rfind("\n{", 0, m.start())
                self.assertIn("DeferPoolOp(", text[head:m.start()],
                              "%s:%d changes a pool without DeferPoolOp first (P8)" % (rel, text.count("\n", 0, m.start()) + 1))
        self.assertGreaterEqual(total, 5, "fewer pool call sites than when pinned (5): re-pin")

    def test_ignite_keyed_by_map(self):
        text = read("src/scripts/spells/spell_mage.cpp")
        self.assertRegex(text, r"static\s+IgniteKey\s+MakeIgniteKey\s*\(", "MakeIgniteKey gone (d4d6fc6)")
        keyed = re.findall(r"s_igniteContributions(?:\[|\.find\(|\.erase\()\s*([^\]\)]*\)?)", text)
        self.assertGreaterEqual(len(keyed), 4, "fewer Ignite map lookups than when pinned (4): re-pin")
        bad = [k for k in keyed if not k.startswith("MakeIgniteKey(")]
        self.assertEqual([], bad, "s_igniteContributions looked up without MakeIgniteKey (d4d6fc6)")

    def _uses_locked(self, text, name_re, lock_re, why):
        """Every use of name_re (not its definition at column 0) has a lock matching lock_re earlier in the same
        function (from the nearest column-0 '{' before it). Returns the number of uses."""
        uses = 0
        for m in re.finditer(name_re, text):
            line_start = text.rfind("\n", 0, m.start()) + 1
            line_end = text.find("\n", m.end())
            if text[line_start] not in " \t" and re.match(r"\s*;", text[m.end():line_end]):
                continue  # the definition at column 0 ("Type Class::name;" or "Type name;")
            uses += 1
            head = text.rfind("\n{", 0, m.start())
            self.assertRegex(text[head:m.start()], lock_re,
                             "%s used without its lock at line %d (%s)" % (name_re, text.count("\n", 0, m.start()) + 1, why))
        return uses

    def test_player_name_maps_locked(self):
        text = read("src/game/ObjectAccessor.cpp")
        self.assertIn("std::shared_mutex playerNameLock", read("src/game/ObjectAccessor.h"), "playerNameLock gone (P10)")
        n = self._uses_locked(text, r"\bplayerNameTo(?:Master)?PlayerPointer\b",
                              r"(?:shared|unique)_lock<std::shared_mutex>\s+\w+\(\s*playerNameLock\s*\)", "P10")
        self.assertGreaterEqual(n, 8, "fewer player name map uses than when pinned (8): re-pin")

    def test_area_attacked_cooldowns_locked(self):
        text = read("src/game/Objects/Creature.cpp")
        n = self._uses_locked(text, r"\bs_areaAttackedCooldowns\b(?!Lock)",
                              r"lock_guard<std::mutex>\s+\w+\(\s*s_areaAttackedCooldownsLock\s*\)", "P11")
        self.assertGreaterEqual(n, 1, "s_areaAttackedCooldowns not used: re-pin (P11)")

    def test_off_map_unit_helpers(self):
        auras = read("src/game/Spells/SpellAuras.cpp")
        for fn in ("GetCaster", "GetRealCaster"):
            b = body(auras, r"SpellAuraHolder::" + fn + r"\s*\(\s*\)\s*const")
            self.assertIsNotNone(b, "SpellAuraHolder::" + fn + " not found")
            self.assertIn("OnTargetsMapOrNull(", b, "SpellAuraHolder::" + fn + " finds a caster on any map again (P0)")
        spell = read("src/game/Spells/Spell.cpp")
        n = spell.count("OnCastersMapOrNull(") - 1  # minus the definition
        # Exact: the other GetUnit calls are same-tick, same-map or packet-only (coder 1, 98475c6). A new wrapped site
        # or a dropped one both trip this for review.
        self.assertEqual(n, 8, "Spell.cpp OnCastersMapOrNull sites changed from 8 (P0b): review and re-pin")


if __name__ == "__main__":
    unittest.main()
