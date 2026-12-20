#!/usr/bin/env python3
"""Regression tests for botperf_summary.py and ab_verdict.py.

    python tools/test_botperf_summary.py

The synthetic tests always run. The known-log test needs the R153 log
(server_2026-12-19_22-54-07.log, 3000 bots) and is skipped when it is not under
../logs relative to the server folder or BOTPERF_TEST_LOG.
"""

import os
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import ab_verdict  # noqa: E402
import botperf_summary as bps  # noqa: E402

KNOWN = os.environ.get("BOTPERF_TEST_LOG", "C:/Games/WoW/server/turtle/logs/server_2026-12-19_22-54-07.log")


def make_log(path, minutes, ticks=500, wall=30, pass_us=20000, turns=400, core=None):
    """passUs lines `wall` s apart plus a world and a host line between each."""
    if core is None:
        core = round(wall * 1000 / ticks - pass_us / 1000)
    lines = []
    for i in range(minutes * 60 // wall + 1):
        t = i * wall
        stamp = "2026-12-19 10:%02d:%02d" % (t // 60, t % 60)
        lines.append("%s TortoiseBots: BOTPERF passUs=%d ticks=%d turns=%d coreMs=%d dueAvg=1000 unservedAvg=980 turnLateAvgMs=5000"
                     % (stamp, pass_us, ticks, turns, core))
        lines.append("%s TortoiseBots: BOTPERF world bots=3000 turns=9000 ticks=1" % stamp)
        lines.append("%s TortoiseBots: BOTPERF host ticks=%d turns=1" % (stamp, ticks))
    open(path, "w").write("\n".join(lines) + "\n")


class Synthetic(unittest.TestCase):
    def test_other_kinds_are_ignored(self):
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "a.log")
            make_log(p, 16)
            row = bps.summarise(p, 10, 15)
            self.assertEqual(row["windows"], 11)
            self.assertAlmostEqual(row["tick_ms"], 60.0, delta=0.5)
            self.assertEqual(bps.sanity(row), [])

    def test_sanity_catches_mismatch(self):
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "a.log")
            make_log(p, 16, core=100)  # core + pass no longer adds up to the tick
            self.assertTrue(bps.sanity(bps.summarise(p, 10, 15)))

    def test_ab_verdicts(self):
        with tempfile.TemporaryDirectory() as d:
            a, b, slow = (os.path.join(d, n) for n in ("a.log", "b.log", "slow.log"))
            make_log(a, 16)
            make_log(b, 16, ticks=600)           # 50 ms tick: 17% faster
            make_log(slow, 16, ticks=400)        # 75 ms tick: drifted
            run = lambda *logs: ab_verdict_main(*logs)
            self.assertEqual(run(a, b), 0)
            self.assertEqual(run(b, a), 1)
            self.assertEqual(run(a, a), 3)
            self.assertEqual(run(a, b, slow), 4)


def ab_verdict_main(*logs):
    saved = sys.argv, sys.stdout
    try:
        sys.argv = ["ab_verdict"] + list(logs)
        sys.stdout = open(os.devnull, "w")
        return ab_verdict.main()
    finally:
        sys.stdout.close()
        sys.argv, sys.stdout = saved


@unittest.skipUnless(os.path.exists(KNOWN), "R153 log not present")
class KnownLog(unittest.TestCase):
    def test_r153_minutes_10_to_15(self):
        row = bps.summarise(KNOWN, 10, 15)
        self.assertAlmostEqual(row["tick_ms"], 61, delta=3)
        self.assertAlmostEqual(row["core_ms"], 41, delta=3)
        self.assertAlmostEqual(row["bot_pass_ms"], 19.8, delta=1.5)
        self.assertEqual(bps.sanity(row), [])


if __name__ == "__main__":
    unittest.main()
