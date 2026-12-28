"""Think pool (runtime/ThinkPool.h): what keeps the travel search safe on a
worker. Shared caches the search reads are read-only before the pool starts
(the area level cache is filled whole, then GetAreaLevel never inserts), pool
jobs skip the destination-worker semaphore so a world-thread fallback never
queues behind them, the 16 searches go through LaunchTravelSearch, and a
broken promise reads as an empty list instead of an exception."""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
MANAGER = (ROOT / "runtime" / "BotManager.cpp").read_text(encoding="utf-8")
TRAVEL = (ROOT / "ai" / "playerbot" / "TravelMgr.cpp").read_text(encoding="utf-8")
CHOOSE = (ROOT / "ai" / "playerbot" / "strategy" / "actions" / "ChooseTravelTargetAction.cpp").read_text(encoding="utf-8")


def strip_comments(text):
    return "\n".join(line.split("//", 1)[0].rstrip() for line in text.splitlines())


def body(text, start, end):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


class ThinkPoolWiringTest(unittest.TestCase):
    def test_area_levels_frozen_before_the_pool_starts(self):
        start = body(strip_comments(MANAGER), "void StartThinkPoolOnce()", "\n}\n")
        self.assertIn("ai::FreezeTravelAreaLevels();", start)
        self.assertLess(start.index("ai::FreezeTravelAreaLevels();"), start.index("ThinkPool::Instance().Start("))

    def test_frozen_area_level_lookup_returns_before_any_insert(self):
        code = strip_comments(TRAVEL)
        get = body(code, "int32 TravelMgr::GetAreaLevel(uint32 area_id)", "\n}\n")
        gate = get.index("gAreaLevelsFrozen.load(")
        first_insert = get.index("areaLevels[")
        self.assertLess(gate, first_insert)
        self.assertNotIn("areaLevels.erase", code)
        self.assertNotIn("areaLevels.clear", code)
        freeze = body(code, "void ai::FreezeTravelAreaLevels()", "\n}\n")
        self.assertIn("sAreaStore.GetMaxEntry()", freeze)
        self.assertLess(freeze.index("GetAreaLevel("), freeze.index("gAreaLevelsFrozen.store(true"))

    def test_pool_jobs_skip_the_destination_semaphore(self):
        lock = body(strip_comments(TRAVEL), "void TravelMgr::GetPartitionsLock(bool getLock)", "\n}\n")
        skip = lock.index("ThinkPool::OnWorkerThread()")
        self.assertLess(skip, lock.index("getDestinationMutex"))

    def test_every_travel_search_goes_through_the_launcher(self):
        code = strip_comments(CHOOSE)
        # The launcher's own two fallbacks: a fresh thread holds the navmesh gate, a deferred search runs in the tick without it.
        launcher = code[code.index("FutureDestinations LaunchTravelSearch("):code.index("bool IsGuildBankerDestination(")]
        self.assertEqual(len(re.findall(r"std::async\(", code)), 2)
        self.assertIn("std::async(std::launch::async, offTick)", launcher)
        self.assertIn("std::async(std::launch::deferred, std::move(job))", launcher)
        self.assertEqual(len(re.findall(r"= LaunchTravelSearch\(", code)), 16)

    def test_broken_promise_is_an_empty_list(self):
        code = strip_comments(CHOOSE)
        get = code.index("scanList = futureDestinations->get();")
        self.assertIn("try", code[get - 80:get])
        self.assertIn("catch (std::future_error const&)", code[get:get + 200])


if __name__ == "__main__":
    unittest.main()
