"""AiPlayerbot.LivingNearEliteReach: no bot lands where a strong elite can reach it.

The rule is tested in test_far_park_policy.cpp, test_arrival_spots.cpp and test_empty_town.cpp; this checks that everybody who
judges a landing spot asks the one function, and what is listed at the spots."""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
KEY = "AiPlayerbot.LivingNearEliteReach"


def read(path):
    return (ROOT / path).read_text(encoding="utf-8")


CODE = read("runtime/BotManager.cpp")


def body(start, code=CODE):
    begin = code.index(start)
    return code[begin:code.index("\n}\n", begin)]


class NearEliteReachWiringTest(unittest.TestCase):
    def test_nobody_asks_the_old_rule_alone(self):
        policy = read("runtime/FarParkPolicy.h")
        self.assertEqual(len(re.findall(r"\bDangerous\(", policy)), 3)  # itself, EliteReaches and TooDangerous
        for path in ("runtime/BotManager.cpp", "runtime/ArrivalSpots.h", "runtime/EmptyTown.h"):
            self.assertNotRegex(read(path), r"\bDangerous\(", path)
        self.assertIn("FarPark::TooDangerous(n, ask.who)", read("runtime/ArrivalSpots.h"))
        self.assertIn("!FarPark::TooDangerous(n, who)", read("runtime/EmptyTown.h"))
        self.assertIn("TooDangerous(nodes[s.node], who)", body("inline Spot const* PickSpot(", policy))

    def test_planner_and_landing_take_the_same_rules(self):
        self.assertIn("{level, horde, conf.dangerLevels, conf.eliteReach, conf.eliteLevels, s_director.aggroRate}",
                      body("LanderOf(uint32_t level"))
        self.assertEqual(len(re.findall(r"nearConf\.dangerLevels", CODE)), 1)  # only: is the danger rule on, for the log
        self.assertIn("LanderOf(level, horde, nearConf)", body("bool BotManager::WakeFarParkedNear("))
        self.assertIn("LanderOf(bot->GetLevel(), horde, nearConf)", body("bool BotManager::LandFarParkedAround("))
        self.assertGreaterEqual(CODE.count("LanderOf(donor.level, donor.horde, nearConf)"), 2)

    def test_a_closed_spot_comes_last_with_2(self):
        wake = body("bool BotManager::WakeFarParkedNear(")
        self.assertIn("ArrivalSpots::Pick(list, d.flashNodes, nearConf.spots,", wake)
        self.assertIn("nearConf.closedLast, d.spots);", wake)
        self.assertNotIn("PickEven(", CODE)
        self.assertIn('"AiPlayerbot.LivingNearSpotRecord", "0", 0, 2)', CODE)
        self.assertIn("s_nearStay.closedLast = spotRecord == 2;", CODE)

    def test_a_bot_left_with_no_other_spot_is_planned_and_a_miss_pauses(self):
        plan = CODE[CODE.index("known->second.first = spotUnder(lander)"):]
        plan = plan[:plan.index("answer = known->second.first;")]
        self.assertIn("(nearConf.spots.on || nearConf.air.on)", plan)
        self.assertIn("OnlyEliteShuts(view.spots,", plan)
        self.assertLess(plan.index("ArrivalPlaceFor("), plan.index("d.elitePauses.Paused("))
        wake = body("bool BotManager::WakeFarParkedNear(")
        self.assertEqual(CODE.count("++d.flash.nearMiss;"), 1)
        miss = wake[wake.index("if (!spot)"):wake.index("return false;", wake.index("if (!spot)"))]
        self.assertRegex(miss, r"if \(eliteShut\)[^\n]*\n\s+d\.elitePauses\.Fail\(")
        self.assertIn("++d.flash.nearMiss;", miss)
        # One planned before the pause is dropped, so the pause does not renew itself; the gryphon was asked before.
        drop = wake.index("if (eliteShut && d.elitePauses.Paused(")
        self.assertLess(wake.index("WakeFarParkedByAir("), drop)
        self.assertLess(drop, wake.index("ArrivalSpots::Pick("))
        self.assertIn("return ++d.flash.eliteDropped, false;", wake[drop:drop + 200])

    def test_the_wake_line_says_whether_an_elite_reaches_the_spot(self):
        self.assertRegex(body("bool BotManager::WakeFarParkedNear("),
                         r'" elite=" \+\s+\(FarPark::EliteReaches\(d\.flashNodes\[spot->node\], who\) \? "1" : "0"\)')

    def test_what_is_listed(self):
        reads = body("HostileSpawn ReadHostile(")
        self.assertIn("mob.elite && !(info.flags_extra & kNoAttack) && !(info.unit_flags & kNeverFirst)", reads)
        self.assertIn("SPAWN_FLAG_DISABLED", reads)
        self.assertNotIn("UNIT_FLAG_IMMUNE_TO_PLAYER", reads)  # such a mob does attack players
        self.assertIn("data.movement_type == RANDOM_MOTION_TYPE ? data.wander_distance : 0.0f", reads)
        self.assertIn("GetGameEventId()", body("bool ListElite("))
        fill = body("void FillMobLevels(")
        self.assertLess(fill.index("hostiles.push_back(ReadHostile("), fill.index("FillElites(nodes, s_director.aggroRate)"))
        self.assertIn(".elites.clear();", body("uint32_t FillElites("))
        self.assertIn("ListElite(n, mob, d.aggroRate);", CODE)  # an extra landing point found later

    def test_an_elite_that_offers_something_reaches_but_is_no_camp(self):
        reads = body("HostileSpawn ReadHostile(")
        self.assertIn("hostile.service = info.npc_flags != 0;", reads)
        self.assertEqual(reads.count("service"), 1)  # nothing else depends on it there
        fill = body("void FillMobLevels(")
        self.assertRegex(fill, r"if \(info->npc_flags && !mob\.elite\)\s+continue;")
        self.assertEqual(fill.count("npc_flags"), 1)
        push, skip = fill.index("hostiles.push_back("), fill.index("if (s_director.hostiles.back().service)")
        self.assertLess(push, skip)
        self.assertLess(skip, fill.index("std::vector<uint32_t> spots;"))
        self.assertRegex(fill[skip:skip + 260], r"serviceElites \+= s_director\.hostiles\.back\(\)\.detectYd > 0\.0f && "
                                                   r"!ai::GuidPosition\(spawn\)\.GetGameEventId\(\);\s+continue;")
        self.assertRegex(fill, r'aggroRate=%\.2f service=%u",[^;]*s_director\.aggroRate, serviceElites\);')
        self.assertIn("aggroRate=<n.nn> service=<n>`", read("docs/server/settings/logging.md"))
        self.assertIn("if (mob.service || mob.spawn.getMapId() != n.map ||", CODE)  # the camp of an extra point
        self.assertRegex(CODE, r"for \(HostileSpawn const& mob : d\.hostiles\)\s+ListElite\(n, mob, d\.aggroRate\);")  # ... its reach
        self.assertNotIn("service", body("bool ListElite("))
        self.assertNotIn("service", body("uint32_t FillElites("))

    def test_the_rate_is_the_servers_and_a_change_counts(self):
        build = body("void DirectorBuildStep()")
        self.assertLess(build.index("d.aggroRate = sWorld.getConfig(CONFIG_FLOAT_RATE_CREATURE_AGGRO)"), build.index("FillMobLevels("))
        self.assertIn("eliteLevels != d.eliteLevels || aggroRate != d.aggroRate", CODE)

    def test_live_key_outside_the_big_config_and_documented(self):
        self.assertNotIn("LivingNearEliteReach", read("ai/playerbot/PlayerbotAIConfig.h"))
        self.assertIn('number("LivingNearEliteReach", "%s", "0", 0, 1)' % KEY, CODE)
        self.assertIn("# " + KEY + " = 0", read("conf/tortoise_bots.conf.dist"))
        self.assertIn("LivingNearEliteReach", read("docs/server/settings/logging.md"))
        self.assertIn(KEY, read("CHANGELOG.md"))


if __name__ == "__main__":
    unittest.main()
