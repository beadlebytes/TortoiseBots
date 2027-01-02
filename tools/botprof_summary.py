#!/usr/bin/env python3
"""Summarise BOTPROF lines from a mangosd server log: where bot turns spend time.

BOTPROF is the turn profile the module logs with each BOTPERF line while
AiPlayerbot.TurnProfile = 1 (docs/server/settings/performance.md): for every
value, trigger and action name, how often it ran and how long it took in the
window (all AI turns: pool bots and player-owned bots). "Self" time is a name's own time without the timed calls it made, so
the self times add up to the whole; the "turn" section's self time is what a
turn spends outside any value, trigger or action.

Each window lists only its costliest names (AiPlayerbot.TurnProfileTop) and
three lookups that grow with the crowd, so any other
name that drops out of a window's list is undercounted here; the "listed"
percentage in the header says how much of the total the lines cover.

    python tools/botprof_summary.py logs/server.log --from-min 10 --to-min 15
    python tools/botprof_summary.py logs/server.log --top 25 --csv prof.csv
"""

import argparse
import csv
import re
import sys
from datetime import datetime

STAMP = re.compile(r"^(\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2})")
WINDOW = re.compile(r"BOTPROF window totalSelfUs=(\d+) lines=(\d+) (?:poolTurns|turns)=(\d+)")
LINE = re.compile(r"BOTPROF kind=(\w) calls=(\d+) selfUs=(\d+) inclUs=(\d+) maxUs=(\d+) name=(.*)$")
KINDS = {"V": "value", "T": "trigger", "A": "action", "S": "section"}


def read(path, from_min, to_min, standing=False):
    """Sum the BOTPROF windows (or the STANDPROF ones) inside the minutes asked for."""
    first = None
    inside = False
    names = {}
    total_us = 0
    turns = 0
    windows = 0
    with open(path, "r", encoding="utf-8", errors="replace") as handle:
        for raw in handle:
            if "BOTPERF" not in raw and "BOTPROF" not in raw and "STANDPROF" not in raw:
                continue
            line = raw.rstrip("\r\n")
            if standing:
                line = line.replace("BOTPROF ", "- ").replace("STANDPROF ", "BOTPROF ")
            stamp = STAMP.match(line)
            if not stamp:
                continue
            when = datetime.strptime(stamp.group(1), "%Y-%m-%d %H:%M:%S")
            if first is None:
                first = when
            window = WINDOW.search(line)
            if window:
                minutes = (when - first).total_seconds() / 60.0
                inside = minutes >= from_min and (to_min is None or minutes <= to_min)
                if inside:
                    total_us += int(window.group(1))
                    turns += int(window.group(3))
                    windows += 1
                continue
            entry = LINE.search(line)
            if entry and inside:
                key = (entry.group(1), entry.group(6))
                item = names.setdefault(key, {"calls": 0, "self": 0, "incl": 0, "max": 0})
                item["calls"] += int(entry.group(2))
                item["self"] += int(entry.group(3))
                item["incl"] += int(entry.group(4))
                item["max"] = max(item["max"], int(entry.group(5)))
    return names, total_us, turns, windows


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("log", help="mangosd server log holding BOTPROF lines")
    parser.add_argument("--from-min", type=float, default=10.0,
                        help="window start, minutes after the first BOTPERF/BOTPROF line (default 10)")
    parser.add_argument("--to-min", type=float, default=None,
                        help="window end, minutes after the first line (default: end of log)")
    parser.add_argument("--top", type=int, default=30, help="names to print (default 30)")
    parser.add_argument("--standing", action="store_true",
                        help="only the turns of standing bots (STANDPROF lines)")
    parser.add_argument("--csv", help="write every name to this CSV file")
    args = parser.parse_args()

    names, total_us, turns, windows = read(args.log, args.from_min, args.to_min, args.standing)
    if not windows or not total_us:
        print("No %s windows in that part of %s (is AiPlayerbot.TurnProfile = 1%s?)" % (
            "STANDPROF" if args.standing else "BOTPROF", args.log,
            " and BotPerfHost = 1" if args.standing else ""),
              file=sys.stderr)
        return 1

    seconds = 30.0 * windows
    ranked = sorted(names.items(), key=lambda pair: pair[1]["self"], reverse=True)
    listed_us = sum(item["self"] for _, item in ranked)
    by_kind = {}
    for (kind, _), item in ranked:
        by_kind[kind] = by_kind.get(kind, 0) + item["self"]

    print("Window: %g min to %s after the first line, %d profile windows (~%.0f s), %d %s turns" % (
        args.from_min, "end of log" if args.to_min is None else "%g min" % args.to_min,
        windows, seconds, turns, "standing" if args.standing else "pool"))
    print("Timed in total: %.1f ms per second of server time; the names below cover %.0f%% of it" % (
        total_us / 1000.0 / seconds, 100.0 * listed_us / total_us))
    print("By kind: " + ", ".join("%s %.0f%%" % (KINDS.get(kind, kind), 100.0 * value / total_us)
                                  for kind, value in sorted(by_kind.items(), key=lambda pair: -pair[1])))
    print()
    print("| # | Kind | Name | Share of time | ms per s | Calls per s | us per call | Worst call (us) |")
    print("|---|---|---|---|---|---|---|---|")
    for rank, ((kind, name), item) in enumerate(ranked[:args.top], 1):
        print("| %d | %s | %s | %.1f%% | %.2f | %.0f | %.1f | %d |" % (
            rank, KINDS.get(kind, kind), name, 100.0 * item["self"] / total_us,
            item["self"] / 1000.0 / seconds, item["calls"] / seconds,
            item["self"] / item["calls"] if item["calls"] else 0.0, item["max"]))

    if args.csv:
        with open(args.csv, "w", newline="", encoding="utf-8") as handle:
            writer = csv.writer(handle)
            writer.writerow(["kind", "name", "calls", "self_us", "inclusive_us", "max_us", "share_pct"])
            for (kind, name), item in ranked:
                writer.writerow([KINDS.get(kind, kind), name, item["calls"], item["self"], item["incl"],
                                 item["max"], round(100.0 * item["self"] / total_us, 3)])
    return 0


if __name__ == "__main__":
    sys.exit(main())
