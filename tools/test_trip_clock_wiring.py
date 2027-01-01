"""The "trips out of time" line: counted where a trip's clock ends, and counting changes no trip.

The rules and the line are tested in test_trip_clock_policy.cpp; this checks where the module uses them."""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]


def read(path):
    return (ROOT / path).read_text(encoding="utf-8")


TRAVEL = read("ai/playerbot/TravelMgr.cpp")
TRAVEL_H = read("ai/playerbot/TravelMgr.h")
MOVES = read("ai/playerbot/strategy/actions/MovementActions.cpp")
HOST = read("host/BotHostAdapter.cpp")


def body(text, start):
    begin = text.index(start)
    return text[begin:text.index("\n}\n", begin)]


class TripClockWiringTest(unittest.TestCase):
    def test_the_end_is_counted_before_the_status_changes(self):
        check = body(TRAVEL, "void TravelTarget::CheckStatus()")
        out = check.index("if (statusTime != 0 && GetTimeLeft() <= 0 && !IsForced())")
        count = check.index("TripClock::Count(", out)
        self.assertLess(count, check.index("SetStatus(TravelStatus::TRAVEL_STATUS_EXPIRED);", out))
        self.assertEqual(TRAVEL.count("TripClock::Count("), 1)

    def test_every_arrival_is_counted_where_it_is_seen(self):
        # Before the "travel once" branch, which ends the trip without work.
        self.assertIn("if (HasArrived)\n        {\n            CountArrival();\n", TRAVEL)
        self.assertIn("if (m_status == TravelStatus::TRAVEL_STATUS_TRAVEL && !forced)\n"
                      "\t\t\t\tTripClock::Count(TripClock::Counters(), roadTrip, TripClock::kArrived);", TRAVEL_H)
        service = read("ai/playerbot/strategy/actions/MoveToTravelTargetAction.cpp")
        work = "target->SetStatus(TravelStatus::TRAVEL_STATUS_WORK);"
        self.assertEqual(service.count(work), 3)
        self.assertEqual(len(re.findall(r"target->CountArrival\(\);\n +" + re.escape(work), service)), 3)

    def test_only_a_trip_under_way_counts(self):
        check = body(TRAVEL, "void TravelTarget::CheckStatus()")
        self.assertIn("if (GetStatus() == TravelStatus::TRAVEL_STATUS_TRAVEL && !clockCut)\n"
                      "            TripClock::Count(TripClock::Counters(), roadTrip, TripClock::kOutOfTime);", check)

    def test_a_new_status_forgets_the_marks(self):
        self.assertIn("roadTrip = clockCut = false;", body(TRAVEL, "void TravelTarget::SetStatus(TravelStatus status)"))

    def test_a_shortened_clock_is_marked_and_set_as_before(self):
        self.assertIn("clockCut = clockCut || TripClock::Shortens(expireMs, GetTimeLeft());", TRAVEL_H)
        self.assertEqual(TRAVEL_H.count("statusTime = GetExpiredTime() + expireMs;"), 1)

    def test_a_walk_over_a_road_marks_the_trip(self):
        self.assertIn("roadWalk = firstKept < path.size();", MOVES)
        self.assertEqual(MOVES.count("->MarkRoadTrip();"), 1)
        self.assertLess(MOVES.index("bool const refused = bot->movespline->GetId() == firstId;"), MOVES.index("->MarkRoadTrip();"))

    def test_the_line_and_its_docs(self):
        self.assertEqual(HOST.count("ai::TripClock::TakeLine(ai::TripClock::Counters(), sinceMs / 1000)"), 1)
        self.assertIn("TortoiseBots: trips out of time (<s> s): over a road <n>, arrived <n>; others <n>, arrived <n>", read("docs/server/settings/logging.md"))
        self.assertIn("`trips out of time` line", read("CHANGELOG.md"))


if __name__ == "__main__":
    unittest.main()
