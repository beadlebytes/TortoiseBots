"""A TravelMoveFailed row names what the move did, and the name changes nothing.

Rows said "none" when a refusal had no reason, and when a move went out but the
bot stood (MoveToTravelTargetAction counts that as a failed move too). This pins:
- every `return false` of the travel move's own functions has a reason or a note
  before it, and every way a move goes out has a note;
- only the row reads the note: no rule may choose by it;
- the swim rescue's decline line has a stamp of its own, 60 s per bot.
"""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
ACTIONS = ROOT / "ai/playerbot/strategy/actions"
MOVES = (ACTIONS / "MovementActions.cpp").read_text(encoding="utf-8")
TRAVEL = (ACTIONS / "MoveToTravelTargetAction.cpp").read_text(encoding="utf-8")
POLICY = (ROOT / "ai/playerbot/policy/travel/MoveNotePolicy.h").read_text(encoding="utf-8")
LASTMOVE = (ROOT / "ai/playerbot/strategy/values/LastMovementValue.h").read_text(encoding="utf-8")


def body(text, start):
    i = text.index(start)
    return text[i:text.index("\n}\n", i)]


# What names a way out: the reason, the note, or a call that stamps one itself.
NAMES = ("moveFailReason = MOVE_FAIL_", "moveNote = ", "RefuseMagmaMove(", "DispatchPointMagmaChecked(", "WalkChecked(",
         "PutPathOnFloor(", "DispatchMovement(", "SwimHandoffResult::Refused")


class MoveNoteWiringTest(unittest.TestCase):
    def check_named(self, name, pattern, lines_back=9):
        lines = body(MOVES, name).split("\n")
        found = 0
        for i, line in enumerate(lines):
            if re.search(pattern, line):
                found += 1
                near = "\n".join(lines[max(0, i - lines_back):i + 1])
                self.assertTrue(any(n in near.replace(line, line if "SwimHandoffResult::Refused: return" in line else "") for n in NAMES),
                                f"{name} line {i}: {line.strip()}\n{near}")
        self.assertGreater(found, 0, name)

    def test_every_refusal_is_named(self):
        self.check_named("bool MovementAction::MoveTo2(", r"return false;")
        self.check_named("bool MovementAction::DispatchMovement(", r"return false;")
        self.check_named("bool MovementAction::WalkChecked(", r"return false;")
        self.check_named("MovementAction::SwimHandoffResult MovementAction::SwimHandoff(", r"return SwimHandoffResult::Refused;", 14)

    def test_every_move_that_goes_out_has_a_note(self):
        move = body(MOVES, "bool MovementAction::MoveTo2(")
        for note in ("StoodTeleport", "StoodTransport", "StoodFly", "StoodSpecial"):
            self.assertRegex(move, r"MoveNote::%s;[^\n]*\n\s+return " % note)
        dispatch = body(MOVES, "bool MovementAction::DispatchMovement(")
        self.assertEqual(dispatch.count("MoveNote::StoodPoint;"), 2)
        self.assertEqual(dispatch.count("return true;"), 3)
        self.assertIn("dispatchMove.moveNote = refused ? ai::MoveNote::StoodRefused : sentNote;", dispatch)
        self.assertIn("moveNote = ai::MoveNote::StoodSwim;",
                      body(MOVES, "MovementAction::SwimHandoffResult MovementAction::SwimHandoff("))

    def test_a_try_starts_without_a_note(self):
        self.assertIn("moveNote = ai::MoveNote::None;\n    ++lastMove.moveTries;", MOVES)
        self.assertIn("moveNote = ai::MoveNote::None;\n    ++unitMove.moveTries;", MOVES)
        self.assertIn("moveNote = other.moveNote;", LASTMOVE)

    def test_only_the_row_reads_the_note(self):
        reads = []
        for folder in ("ai", "runtime", "commands", "host", "behavior"):
            for path in (ROOT / folder).rglob("*"):
                if path.suffix not in (".h", ".cpp") or path.name == "MoveNotePolicy.h":
                    continue
                for line in path.read_text(encoding="utf-8", errors="replace").split("\n"):
                    code = line.split("//")[0]
                    if re.search(r"\bmoveNote\b(?!\s*=[^=])", code) and code.strip() != "moveNote = other.moveNote;":
                        reads.append((path.name, code.strip()))
        self.assertEqual(reads, [("MoveToTravelTargetAction.cpp",
            "failDetail += ai::MoveRowReason(tried.moveFailReason != MOVE_FAIL_NONE, MoveFailReasonName(tried.moveFailReason), tried.moveNote);")])

    def test_every_note_has_its_own_name(self):
        notes = re.findall(r"^        (\w+),", POLICY, re.M)
        names = dict(re.findall(r'case MoveNote::(\w+): return "([a-z-]+)";', POLICY))
        self.assertEqual(set(notes) - {"None"}, set(names))
        self.assertEqual(len(set(names.values())), len(names))
        for note, name in names.items():
            self.assertEqual(note.startswith("Stood"), name.startswith("stood-"), note)
            self.assertNotIn(":", name)

    def test_decline_line_has_its_own_stamp(self):
        fn = body(MOVES, "static void LogSwimRescueDeclined(")
        self.assertNotIn("swimHandoffLogAt", fn)
        self.assertIn("lastMove.swimDeclineLogMs = nowMs ? nowMs : 1;", fn)
        self.assertIn("kSwimDeclineLogMs = 60000;", MOVES)
        self.assertIn("swimDeclineLogMs = other.swimDeclineLogMs;", LASTMOVE)
        stall = body(MOVES, "bool MovementAction::SwimStallTarget(")
        self.assertEqual(stall.count("LogSwimRescueDeclined("), 2)


if __name__ == "__main__":
    unittest.main()
