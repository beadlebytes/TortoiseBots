"""Loot and gather blockers must see the object (AiPlayerbot.LootBlockerNeedsSight, default 0; Jeff 2026-12-20).

A non-leader hire refused to mine a Copper Vein near the Deadmines: a Defias inside the mine, behind rock, counted as a
blocker within 30 yd. The rule and log sampling are pure (ai/playerbot/policy/loot/BlockerSightPolicy.h, tested in
tools/test_blocker_sight_policy.cpp). This pins the glue in AddLootAction.cpp:
- both hostile-near checks (the 10 yd corpse check in AddAllLootAction::AddLoot and the 30 yd node check in
  AddGatheringLootAction::AddLoot) drop hidden hostiles right after the search, before the tell and the level split;
- the filter is behind the switch, read once (RunTuningConfFlag), and logs a counted skip line;
- the ray runs from the mob to the object (hostile->IsWithinLOS on the object's point, kBlockerSightHeight);
- the blocked tell still goes through TellBlocked (once per object per 10 minutes);
- the switch is documented, commented out, in the conf dist;
- GatherSweepBlockedByInstance is untouched by this change (still in isUseful).
"""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
ADD_LOOT = (ROOT / "ai/playerbot/strategy/actions/AddLootAction.cpp").read_text()
CONF = (ROOT / "ai/playerbot/aiplayerbot.conf.dist.in").read_text()


def body(text, start, end="\n}\n"):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


class BlockerSightWiring(unittest.TestCase):
    def test_switch_read_once_and_logged(self):
        on = body(ADD_LOOT, "bool LootBlockerNeedsSightOn()", "\n    }\n")
        self.assertIn('RunTuningConfFlag("LootBlockerNeedsSight")', on)
        self.assertIn("static bool const on", on)
        self.assertIn("T4: read-only", on)

    def test_filter_casts_from_mob_and_logs_count(self):
        drop = body(ADD_LOOT, "void DropHiddenBlockers(", "\n    }\n}\n")
        self.assertIn("!LootBlockerNeedsSightOn()", drop)
        self.assertIn("hostile->IsWithinLOS(x, y, z, true, kBlockerSightHeight)", drop)
        self.assertIn("++s_hiddenBlockersSkipped", drop)
        self.assertIn("BlockerSkipLogged(n)", drop)
        self.assertIn("out of its sight, \"\n                    \"skipped (n=%llu)", drop)
        self.assertIn("hostiles.erase(it)", drop)

    def test_loot_check_filters_before_tell(self):
        loot = body(ADD_LOOT, "bool AddAllLootAction::AddLoot(")
        search = loot.index("GetAllHostileNPCNonPetUnitsAroundWO(wo, MOB_AGGRO_DISTANCE)")
        drop = loot.index('DropHiddenBlockers(bot, wo, hostiles, "loot")')
        tell = loot.index("TellBlocked(requester, guid, out.str())")
        self.assertLess(search, drop)
        self.assertLess(drop, tell)

    def test_gather_check_filters_before_level_split(self):
        gather = body(ADD_LOOT, "bool AddGatheringLootAction::AddLoot(")
        search = gather.index("GetAllHostileNPCNonPetUnitsAroundWO(wo, MOB_AGGRO_DISTANCE)")
        drop = gather.index('DropHiddenBlockers(bot, wo, hostiles, "gather")')
        split = gather.index("std::list<Unit*> strongHostiles;")
        self.assertLess(search, drop)
        self.assertLess(drop, split)
        self.assertIn("bot->GetLevel() > hostile->GetLevel() + 7", gather)
        self.assertEqual(gather.count("TellBlocked(requester, guid, out.str())"), 2)

    def test_conf_documents_switch_off(self):
        self.assertIn("# AiPlayerbot.LootBlockerNeedsSight = 0", CONF)
        self.assertIn("out of its sight, skipped (n=)", CONF)

    def test_instance_sweep_guard_kept(self):
        useful = body(ADD_LOOT, "bool AddGatheringLootAction::isUseful(")
        self.assertIn("GatherSweepBlockedByInstance", useful)


if __name__ == "__main__":
    unittest.main()
