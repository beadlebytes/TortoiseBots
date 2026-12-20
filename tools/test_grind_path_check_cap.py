"""AiPlayerbot.GrindPathCheckCap: the grind pick's walk checks are bounded.

Off (default) keeps canPathTo (up to 40 pathfinder steps) for the winner and for every idle-fallback
candidate nearer than the best so far. On: at most kGrindPathSteps steps per check, and the fallback
asks its candidates nearest first, danger gates before the walk, first pass wins, at most
kGrindFallbackPathChecks walk checks. Read at its use site, documented off, profiled either way."""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
GRIND = (ROOT / "ai" / "playerbot" / "strategy" / "values" / "GrindTargetValue.cpp").read_text(encoding="utf-8")
CONFIG_H = (ROOT / "ai" / "playerbot" / "PlayerbotAIConfig.h").read_text(encoding="utf-8")
CONF = (ROOT / "conf" / "tortoise_bots.conf.dist").read_text(encoding="utf-8")
DOCS = (ROOT / "docs" / "server" / "settings" / "performance.md").read_text(encoding="utf-8")
KEY = "AiPlayerbot.GrindPathCheckCap"


def strip_comments(text):
    return "\n".join(line.split("//", 1)[0].rstrip() for line in text.splitlines())


def body(text, start, end="\n}\n"):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


CODE = strip_comments(GRIND)
CHECK = body(CODE, "bool GrindCanPathTo(")
PICK = body(CODE, "Unit* GrindTargetValue::FindTargetForGrinding(")
FALLBACK = body(CODE, "Unit* GrindTargetValue::FindIdleFallbackTarget()")


class GrindPathCheckCapTest(unittest.TestCase):
    def test_off_is_can_path_to(self):
        self.assertIn("if (!capped)\n        return from.canPathTo(to, bot);", CHECK)

    def test_on_is_same_path_fewer_steps(self):
        self.assertIn("return to.isPathTo(to.getPathFromPath({ from }, bot, kGrindPathSteps));", CHECK)
        self.assertIn("constexpr uint8 kGrindPathSteps = 4;", CODE)
        self.assertIn("constexpr uint32 kGrindFallbackPathChecks = 3;", CODE)

    def test_no_unbounded_can_path_to_left(self):
        self.assertEqual(CODE.count("canPathTo("), 1)  # only inside GrindCanPathTo
        self.assertIn("GrindCanPathTo(bot, result, GrindPathCheckCapped())", PICK)
        self.assertIn('"grind pick path check"', PICK)

    def test_fallback_off_keeps_old_order(self):
        loop = FALLBACK[FALLBACK.index("for (Unit* unit : units)"):FALLBACK.index("if (capped)\n    {")]
        best = loop.index("if (best && !(dist < bestDist))")
        danger = loop.index("if (dangerous(unit))")
        path = loop.index("GrindCanPathTo(bot, unit, false)")
        self.assertLess(loop.index("nearestFirst.emplace_back(dist, unit);"), best)
        self.assertLess(best, danger)
        self.assertLess(danger, path)

    def test_fallback_on_nearest_first_capped(self):
        tail = FALLBACK[FALLBACK.index("if (capped)\n    {"):]
        self.assertIn("std::stable_sort(nearestFirst.begin(), nearestFirst.end(),", tail)
        self.assertIn("return a.first < b.first;", tail)
        danger = tail.index("if (dangerous(candidate.second))")
        cap = tail.index("if (pathChecks >= kGrindFallbackPathChecks)")
        path = tail.index("GrindCanPathTo(bot, candidate.second, true)")
        self.assertLess(danger, cap)
        self.assertLess(cap, path)
        self.assertIn("best = candidate.second;\n                break;", tail)
        self.assertIn('"count grind fallback path checks capped"', tail)
        self.assertIn('"grind fallback path check"', FALLBACK)

    def test_danger_gates_unchanged(self):
        gates = body(CODE, "auto const dangerous = [&](Unit* unit)", "\n    };\n")
        for line in ("ai->IsDeathSpotAvoided(mobPos.GetMapId(), mobPos.getX(), mobPos.getY(), nowMs)",
                     "ai::PointDangerous((int)highestNear, bot->GetLevel())",
                     "ai::EliteCampDangerous(true, (int)highestEliteNear, bot->GetLevel(), ai::EliteAvoidEarlyOn())",
                     "unit->IsWithinDist(elite, ai::ROAMING_ELITE_AVOID_YD)",
                     "if (ai::EliteAvoidEarlyOn() && EliteBarsPick(ai, bot, unit))"):
            self.assertIn(line, gates, line)

    def test_switch_read_at_use_site_default_off(self):
        reader = body(CODE, "bool GrindPathCheckCapped()")
        self.assertIn('FindConfigEntries("GrindPathCheckCap")', reader)
        self.assertIn('sConfig.GetStringDefault("%s", "0")' % KEY, reader)
        self.assertIn("static bool const on", reader)
        self.assertNotIn("GrindPathCheckCap", CONFIG_H)

    def test_documented_off(self):
        self.assertIn("# %s = 0" % KEY, CONF)
        section = DOCS[DOCS.index("### `%s`" % KEY):]
        self.assertIn("**Default:** `0` (off)", section)
        self.assertIn("grind fallback path check", section)


if __name__ == "__main__":
    unittest.main()
