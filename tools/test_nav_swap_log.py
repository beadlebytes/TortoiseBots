"""The NAVSWAP log lines (after the core's "mmaps reload"): what is forgotten is counted before it is emptied, and the
bots aboard a boat are looked at before any turn of the pass. Log only."""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]


def body(path, start):
    text = (ROOT / path).read_text(encoding="utf-8")
    text = text[text.index(start):]
    return "\n".join(line.split("//", 1)[0].rstrip() for line in text[:text.index("\n}\n")].splitlines())


class NavSwapLogTest(unittest.TestCase):
    def assertOrder(self, text, *parts):
        at = [text.index(part) for part in parts]
        self.assertEqual(at, sorted(at))

    def test_points_are_counted_before_they_go(self):
        self.assertOrder(body("ai/playerbot/TravelMgr.cpp", "void TravelMgr::ForgetUnreachablePoints()"),
                         "DeathSpotActive(now, unreachableRefused[i].expiryMs)",
                         "unreachableRefused[i] = ai::DeathAvoidSpot();", "NAVSWAP forgot refused=%u noted=%u")

    def test_riders(self):
        text = body("runtime/BotManager.cpp", "void BotManager::UpdateBots(uint32_t diff)")
        self.assertOrder(text, "bool const swapped = navSwapSeen != navSwaps;", "navSwapSeen = navSwaps;",
                         "bot->IsBeingTeleported()", "NAVSWAP left boat bot=%s", "if (swapped)\n    {\n        uint32_t aboard",
                         "NAVSWAP number=%u aboard=%u", "StartThinkPoolOnce();")
        block = text[text.index("swapRiders;"):text.index("NAVSWAP number=")]
        for change in ("RemovePassenger", "TeleportTo", "SetTransport", "clear()"):
            self.assertNotIn(change, block)


if __name__ == "__main__":
    unittest.main()
