"""AiPlayerbot.LeaseScanWhenDue: every lease with an end reaches the earliest end, and the key is read live and documented."""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
KEY = "AiPlayerbot.LeaseScanWhenDue"


def read(path):
    return (ROOT / path).read_text(encoding="utf-8")


def body(code, start):
    begin = code.index(start)
    return code[begin:code.index("\n}\n", begin)]


LEASE = read("runtime/BotActivityLease.cpp")
STORE = re.compile(r"ActivityLease\{[^}]*\}\)?;|maxDurationMs = maxDurationMs;")


class LeaseExpiryWiringTest(unittest.TestCase):
    def test_every_grant_lowers_the_earliest_end(self):
        acquire = body(LEASE, "bool BotActivityLeaseManager::TryAcquire(")
        stores = list(STORE.finditer(acquire))
        self.assertEqual(len(stores), 4)
        for store in stores:
            self.assertRegex(acquire[store.end():], r"^\s+m_earliest\.Taken\(maxDurationMs\);")
        # Everywhere else a lease is stored without an end.
        others = [m.group(0) for m in STORE.finditer(LEASE.replace(acquire, ""))]
        self.assertTrue(others)
        for store in others:
            self.assertRegex(store, r", m_elapsedMs, 0\};")

    def test_update_keeps_it_at_both_values(self):
        update = body(LEASE, "void BotActivityLeaseManager::Update(")
        order = ["m_elapsedMs += diff;", "m_earliest.Pass(diff);", "ScanWhenDue().load(", "!m_earliest.Due()", "return;",
                 "m_earliest.Begin();", "for (auto it = m_leases.begin()", "m_earliest.Left("]
        places = [update.index(part) for part in order]
        self.assertEqual(places, sorted(places))
        self.assertIn("m_earliest.Clear();", body(LEASE, "void BotActivityLeaseManager::Clear("))

    def test_live_key_and_documented(self):
        host = body(read("host/BotHostAdapter.cpp"), "static void ReloadTurnCapKeys()")
        self.assertRegex(host, r'ReadLiveConfUint\("LeaseScanWhenDue", "' + re.escape(KEY) + r'"\)')
        self.assertIn("LeaseExpiry::ScanWhenDue().exchange(leaseScan)", host)
        self.assertIn("TakePerfLine()", read("host/BotHostAdapter.cpp"))
        for conf in ("conf/tortoise_bots.conf.dist", "ai/playerbot/aiplayerbot.conf.dist.in"):
            self.assertIn("# " + KEY + " = 0", read(conf))
        for doc in ("docs/server/settings/performance.md", "CHANGELOG.md"):
            self.assertIn(KEY, read(doc))


if __name__ == "__main__":
    unittest.main()
