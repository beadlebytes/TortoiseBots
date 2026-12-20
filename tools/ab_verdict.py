#!/usr/bin/env python3
"""One-line A/B verdict over BOTPERF logs, so nobody has to read the numbers.

    python tools/ab_verdict.py <logA> <logB> [<logA2>] [--from-min 10 --to-min 15]

Every log is summarised over the same window (minutes after its first passUs
line) with botperf_summary. Prints tick, core, bot pass, turns/s and served %
for each run, B's delta against A in %, the A vs A2 drift when A2 is given, and
one VERDICT line. A/A2 are two runs of the same setting; B is the change.

B is better when its tick is lower by more than the noise band, or its turns/s
is higher by more than the band while the tick is not worse; worse is the
mirror image; otherwise within noise. The band is 5%. If A and A2 differ by
more than 8% on tick or turns/s the machine drifted and the verdict is
inconclusive-drift, whatever B did.

Exit code: 0 better, 1 worse, 2 sanity check failed (the numbers can't be
trusted), 3 within noise, 4 inconclusive-drift, 5 usage or no data.
"""

import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import botperf_summary as bps  # noqa: E402

NOISE_PCT = 5.0
DRIFT_PCT = 8.0
ROWS = [("tick_ms", "tick ms", "{:.1f}"), ("core_ms", "core ms", "{:.1f}"),
        ("bot_pass_ms", "pass ms", "{:.1f}"), ("turns_per_s", "turns/s", "{:.0f}"),
        ("served_pct", "served %", "{:.2f}")]


def pct(new, old):
    return 100.0 * (new - old) / old if old else 0.0


def verdict(a, b, a2):
    """(name, exit code, reason)."""
    if a2:
        drifts = [abs(pct(a2[k], a[k])) for k in ("tick_ms", "turns_per_s") if a[k] and a2[k]]
        if drifts and max(drifts) > DRIFT_PCT:
            return "inconclusive-drift", 4, "A vs A2 differ by %.1f%% (limit %.0f%%)" % (max(drifts), DRIFT_PCT)
    tick = pct(b["tick_ms"], a["tick_ms"])
    turns = pct(b["turns_per_s"], a["turns_per_s"])
    if tick < -NOISE_PCT or (turns > NOISE_PCT and tick <= NOISE_PCT):
        return "B better", 0, "tick %+.1f%%, turns/s %+.1f%%" % (tick, turns)
    if tick > NOISE_PCT or (turns < -NOISE_PCT and tick >= -NOISE_PCT):
        return "B worse", 1, "tick %+.1f%%, turns/s %+.1f%%" % (tick, turns)
    return "within noise", 3, "tick %+.1f%%, turns/s %+.1f%% (band %.0f%%)" % (tick, turns, NOISE_PCT)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("log_a")
    parser.add_argument("log_b")
    parser.add_argument("log_a2", nargs="?")
    parser.add_argument("--from-min", type=float, default=10.0)
    parser.add_argument("--to-min", type=float, default=15.0)
    args = parser.parse_args()

    names = [("A", args.log_a), ("B", args.log_b)] + ([("A2", args.log_a2)] if args.log_a2 else [])
    rows = {}
    for name, path in names:
        if not os.path.exists(path):
            print("VERDICT: no data (%s not found)" % path)
            return 5
        rows[name] = bps.summarise(path, args.from_min, args.to_min)
        if rows[name] is None:
            print("VERDICT: no data (no passUs lines in minutes %g-%g of %s)" % (args.from_min, args.to_min, path))
            return 5

    print("| metric | " + " | ".join(n for n, _ in names) + " | B vs A |")
    print("|---|" + "---|" * (len(names) + 1))
    for key, label, fmt in ROWS:
        cells = [bps.show(rows[n][key], fmt) for n, _ in names]
        delta = "-" if rows["A"][key] is None or rows["B"][key] is None else "%+.1f%%" % pct(rows["B"][key], rows["A"][key])
        print("| %s | %s | %s |" % (label, " | ".join(cells), delta))
    if "A2" in rows:
        print("drift A vs A2: tick %+.1f%%, turns/s %+.1f%% (limit %.0f%%)" % (
            pct(rows["A2"]["tick_ms"], rows["A"]["tick_ms"]),
            pct(rows["A2"]["turns_per_s"], rows["A"]["turns_per_s"]), DRIFT_PCT))

    bad = [("%s: %s" % (n, m)) for n, _ in names for m in bps.sanity(rows[n])]
    if bad:
        for message in bad:
            print("WARNING: " + message)
        print("VERDICT: sanity check failed, numbers not trusted")
        return 2

    name, code, reason = verdict(rows["A"], rows["B"], rows.get("A2"))
    print("VERDICT: %s (%s)" % (name, reason))
    return code


if __name__ == "__main__":
    sys.exit(main())
