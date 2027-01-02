"""AiPlayerbot.RouteKeepOnBadJoin: where TravelPath::makeShortCut and the move use the rule of RouteJoinPolicy.h.

The choice of the nearest point, the counts and the lines are tested in test_route_join.cpp."""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
BOT = ROOT / "ai" / "playerbot"
KEY = "AiPlayerbot.RouteKeepOnBadJoin"


def read(path):
    return path.read_text(encoding="utf-8")


NODE = read(BOT / "TravelNode.cpp")
CUT = NODE[NODE.index("void TravelPath::makeShortCut("):]
CUT = CUT[:CUT.index("\n}\n")]
MOVE = read(BOT / "strategy/actions/MovementActions.cpp")
HOST = read(ROOT / "host/BotHostAdapter.cpp")


class RouteJoinTest(unittest.TestCase):
    def test_only_a_join_without_a_path_gets_there(self):
        order = ["badJoin.bad = RouteJoin::kOutOfReach;", "//The old path seems to be the best.", "//We are (nearly) on the new path.",
                 "if (!beginPos.isPathTo(toPath, 3.0f, 5.0f))", "badJoin.bad = up.nearestSq < beginPos.sqDistance(startPos) ? RouteJoin::kFar : RouteJoin::kNearest;",
                 "if (mayKeep && RouteJoin::On()", "badJoin.kept = true;", "        clear();\n        return;\n    }\n",
                 "//Move to the new path and continue."]
        places, at = [], 0
        for text in order:
            at = CUT.index(text, at)
            places.append(at)
        self.assertEqual(places, sorted(places))

    def test_the_route_is_taken_up_where_the_bot_is(self):
        keep = CUT[CUT.index("bool const mayKeep"):]
        self.assertIn("RouteJoin::MoveHasAnotherPoint(fullPath.size(), up, GapCut::kLongStepSq,", CUT)  # the step ClipPath ends a move at
        self.assertIn("float const closeYd = sPlayerbotAIConfig.tooCloseDistance;", CUT)
        self.assertIn("mayKeep = (up.beside ? another : badJoin.bad == RouteJoin::kFar && up.at != joinAt) &&", keep)  # the same search is not made twice
        self.assertIn("RouteJoin::IsNearEnough(badJoin.nearestYd, RouteJoin::MaxYd()", keep)
        self.assertIn("there = badJoin.byPath = upPos.isPathTo(toPath, 3.0f, 5.0f);", keep)
        self.assertIn("else if (up.onStep)\n                    toPath.push_back(startPos);", keep)  # on a step: the bot's own place in front
        self.assertIn("isRoad(a) && isRoad(b)", keep)  # the step that leaves a road is not walked as stored
        rest = [keep.index(t) for t in ("if (there)", "newPath.assign(fullPath.begin() + from, fullPath.end());", "fullPath.clear();", "addPath(toPath);", "addPoint(*ahead);", "addPath(newPath);")]
        self.assertEqual(rest, sorted(rest))

    def test_no_route_is_taken_up_through_a_wall(self):
        beside = CUT[CUT.index("            if (up.beside)\n"):CUT.index("            if (there)")]
        # sight first, the search only without it; a search that found nothing holds one point, the bot's own
        order = [beside.index(t) for t in ("RouteJoin::PlaceOnStep(up,", "there = InstanceReads::Los(startPos, place,", "if (!there)", "toPath = startPos.GetPathTo(place, bot);",
                                           "there = toPath.size() > 1 && place.isPathTo(toPath, RouteJoin::kPlaceReachedYd, RouteJoin::kPlaceReachedUpYd);", "from = up.next;")]
        self.assertEqual(order, sorted(order))
        self.assertIn("bool there = false;", CUT)
        self.assertNotIn("there = true", CUT)

    def test_the_distance_limit_is_a_live_setting(self):
        self.assertIn('ReadLiveConfFloat("RouteKeepMaxYd", "AiPlayerbot.RouteKeepMaxYd", ai::RouteJoin::kDefaultMaxYd)', HOST)
        self.assertIn("# AiPlayerbot.RouteKeepMaxYd = 15", read(BOT / "aiplayerbot.conf.dist.in"))
        docs = read(ROOT / "docs/server/settings/world-population.md")
        self.assertIn("**Default:** `15`", docs[docs.index("### `AiPlayerbot.RouteKeepMaxYd`"):][:200])
        self.assertIn("AiPlayerbot.RouteKeepMaxYd", read(ROOT / "CHANGELOG.md"))

    def test_counted_at_both_settings(self):
        at = MOVE.index("movePath.makeShortCut(startPos, sPlayerbotAIConfig.reactDistance, bot, badJoin);")
        block = MOVE[at:at + 900]
        for text in ("RouteJoin::Count(RouteJoin::Counters(), badJoin);", "RouteJoin::BadPlaces().Add(", "RouteJoin::LineDue(badJoin.bad == RouteJoin::kFar ? lastMove.farJoinLogMs : lastMove.routeJoinLogMs"):
            self.assertIn(text, block)
        self.assertNotIn("RouteJoin::On()", block)
        self.assertEqual(MOVE.count(".makeShortCut("), 1)

    def test_live_key_lines_and_docs(self):
        self.assertNotIn("RouteKeepOnBadJoin", read(BOT / "PlayerbotAIConfig.h"))
        self.assertIn('ReadLiveConfUint("RouteKeepOnBadJoin", "%s") ? 1 : 0' % KEY, HOST[HOST.index("static void ReloadTurnCapKeys()"):])
        self.assertIn("RJ::TakeLine(RJ::Counters()", HOST)
        self.assertIn("RJ::BadPlaces().TakeLine(sinceMs / 1000, s_joinPlacesOn)", HOST)
        self.assertIn("# %s = 0" % KEY, read(BOT / "aiplayerbot.conf.dist.in"))
        docs = read(ROOT / "docs/server/settings/world-population.md")
        self.assertIn("**Default:** `0`", docs[docs.index("### `%s`" % KEY):][:300])
        logging = read(ROOT / "docs/server/settings/logging.md")
        for line in ("routes with a bad join (", "places of routes with a bad join (", "bad join <bot>: at map"):
            self.assertIn("`TortoiseBots: " + line, logging)
        self.assertIn(KEY, read(ROOT / "CHANGELOG.md"))


if __name__ == "__main__":
    unittest.main()
