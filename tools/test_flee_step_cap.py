"""AiPlayerbot.FleeStepCap: a flee search is timed, and with the switch on spread over turns.

Off (default) keeps canPathTo for every heading in one turn. On: the walk check is cut to
kPoolFleePathSteps, no further one starts once the turn's time is spent, and the stopped search goes on
at the heading not asked yet. The slow turn split and the "flee searches" line run with either value.
The policy itself is tested in test_pool_flee_policy.cpp."""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
BOT = ROOT / "ai" / "playerbot"


def read(path):
    return path.read_text(encoding="utf-8")


def strip_comments(text):
    return "\n".join(line.split("//", 1)[0].rstrip() for line in text.splitlines())


def body(text, start, end="\n}\n"):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


CODE = strip_comments(read(BOT / "strategy/actions/MovementActions.cpp"))
STEP = body(CODE, "bool MovementAction::FleeStepAway(")
FLEE = body(CODE, "bool MovementAction::Flee(Unit *target)")
NEAR = body(CODE, "bool MovementAction::MoveNear(WorldObject* target, float distance, uint64 limitUs)")
KEY = "AiPlayerbot.FleeStepCap"


class FleeStepCapTest(unittest.TestCase):
    def test_off_asks_every_heading_the_old_way(self):
        self.assertIn(": botPos.canPathTo(cand, bot);", STEP)
        self.assertIn("int const first = capped ? lm.fleeResume.Begin(from, nowMs) : 0;", STEP)
        self.assertIn("if (capped && lm.fleeBlocked.IsBlocked(", STEP)
        self.assertIn("if (capped && !PoolFleeMayCheckPath(", STEP)
        self.assertIn("if (capped)\n                lm.fleeBlocked.Remember(", STEP)
        self.assertIn("capped ? kPoolFleeTurnUs : 0", FLEE)
        self.assertIn("if (limitUs && ", NEAR)

    def test_cap_stops_before_the_walk_check(self):
        sight = STEP.index("if (!inSight)")
        cap = STEP.index("PoolFleeMayCheckPath(")
        path = STEP.index("cand.getPathFromPath({ botPos }, bot, kPoolFleePathSteps)")
        move = STEP.index("moving = MoveTo(")
        self.assertTrue(sight < cap < path < move)

    def test_a_stopped_search_is_not_a_failed_one(self):
        stop = STEP[STEP.index("PoolFleeMayCheckPath("):STEP.index("++checks;")]
        self.assertIn("lm.fleeResume.Stop(i, from, nowMs);", stop)
        self.assertIn("return false;", stop)
        self.assertNotIn("fleeNoSpotMs", stop)
        # Both real ends start the next search at the first heading.
        self.assertEqual(STEP.count("lm.fleeResume.Done();"), 2)

    def test_resume_knows_where_the_search_was_asked(self):
        self.assertIn("FleeSearchFrom const from{ target->GetObjectGuid().GetRawValue(), bot->GetMapId(), "
                      "botPos.getX(), botPos.getY(), botPos.getZ(), away };", STEP)

    def test_only_bots_without_a_real_player(self):
        self.assertIn("bool const stepAway = !ai->HasRealPlayerMaster() && !ai->IsRealPlayer(target);", FLEE)
        self.assertIn("bool const capped = stepAway && FleeStepCapOn();", FLEE)

    def test_state_outlives_clear(self):
        # clear() runs on every short arrival; a search between two turns must not lose its place.
        value = strip_comments(read(BOT / "strategy/values/LastMovementValue.h"))
        clear = value[value.index("void clear()"):]
        clear = clear[:clear.index("\n        }")]
        for name in ("fleeResume", "fleeBlocked", "fleeMemberFailMs"):
            self.assertNotIn(name, clear)
            self.assertIn("%s = other.%s;" % (name, name), value)

    def test_every_part_is_timed_and_written(self):
        engine = strip_comments(read(BOT / "strategy/Engine.cpp"))
        note = strip_comments(read(BOT / "SlowTurnNote.h"))
        for name in sorted(set(re.findall(r"\b(?:std::uint\d+_t|char const\*) (flee\w+)", note))):
            self.assertIn("note." + name, FLEE + STEP, name)
            if name not in ("fleeSetups", "fleeTrails"):
                self.assertIn("note." + name, engine, name)

    def test_switch_read_at_use_site_default_off(self):
        self.assertIn('TortoiseBots::RunTuningConfFlag("FleeStepCap")', body(CODE, "bool FleeStepCapOn()"))
        self.assertNotIn("FleeStepCap", read(BOT / "PlayerbotAIConfig.h"))

    def test_documented_off(self):
        self.assertIn("# %s = 0" % KEY, read(ROOT / "conf/tortoise_bots.conf.dist"))
        docs = read(ROOT / "docs/server/settings/performance.md")
        self.assertIn("**Default:** `0` (off)", docs[docs.index("### `%s`" % KEY):])
        self.assertIn("TortoiseBots: flee searches (", read(ROOT / "docs/server/settings/logging.md"))


if __name__ == "__main__":
    unittest.main()
