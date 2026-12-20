#!/usr/bin/env python3
"""Summarise BOTPERF lines from a mangosd server log into one benchmark row.

BOTPERF is the bot AI pass telemetry the module logs every ~30 s of tick time
(docs/server/settings/performance.md). This reads a window of those lines and
prints one summary: how long bots waited for a turn (all, combat, near a real
player, far from one), how many turns were wanted against served, what a turn
cost and how long the world tick ran. Averages are weighted by the turns (or
ticks) each line covers, so a quiet window does not count as much as a busy
one. Percentile fields (p95) are per-window values; the summary reports their
median and their worst window.

The window is chosen relative to the first BOTPERF line of the log (server
start), so two runs are compared over the same minutes after start:

    python tools/botperf_summary.py logs/server_2026-12-13_23-13-35.log --from-min 10 --to-min 15
    python tools/botperf_summary.py new.log --baseline old.log
    python tools/botperf_summary.py run.log --label throttle-on --csv bench.csv

Older logs without the near/far fields still work; those columns show "-".
"""

import argparse
import csv
import os
import re
import statistics
import sys
from datetime import datetime, timedelta

LINE = re.compile(r"^(\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}).*?BOTPERF (.*)$")
FIELD = re.compile(r"(\w+)=(\d+)")


def read_windows(path):
    """The BOTPERF passUs lines of a log as (seconds since the first one, wall
    seconds since the previous one, fields).

    Only passUs lines are pass telemetry. The other BOTPERF kinds (host, t4,
    t5, world, kinds, c3, split) share field names such as turns and ticks and
    must not be counted as windows."""
    windows = []
    first = None
    previous = None
    with open(path, "r", encoding="utf-8", errors="replace") as handle:
        for line in handle:
            if "BOTPERF" not in line:
                continue
            match = LINE.match(line.strip())
            if not match or not match.group(2).startswith("passUs="):
                continue
            stamp = datetime.strptime(match.group(1), "%Y-%m-%d %H:%M:%S")
            if first is None:
                first = stamp
            fields = {key: int(value) for key, value in FIELD.findall(match.group(2))}
            gap = (stamp - previous).total_seconds() if previous else 30.0
            previous = stamp
            windows.append(((stamp - first).total_seconds(), gap, fields, stamp))
    return windows


WORLD = re.compile(r"^(\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}) COREPROF world: (\d+) ticks in [\d.]+ s \(([\d.]+) ms wall per tick\).*?"
                   r"update avg ([\d.]+) ms.*?mapsys ([\d.]+).*?scripts ([\d.]+)")
INTERVAL_FLOOR_MS = 50.0


def read_busy(perf_path, start, end):
    """Engine busy time from perf.log COREPROF world lines between two stamps:
    the World::Update time without the sleep that fills the tick to 50 ms.
    Returns {busy_ms, mapsys_ms, scripts_ms, lines} weighted by ticks, or None."""
    if not perf_path or not os.path.exists(perf_path):
        return None
    sums = [0.0, 0.0, 0.0]
    ticks = lines = 0
    with open(perf_path, "r", encoding="utf-8", errors="replace") as handle:
        for line in handle:
            if "COREPROF world:" not in line:
                continue
            match = WORLD.match(line)
            if not match:
                continue
            stamp = datetime.strptime(match.group(1), "%Y-%m-%d %H:%M:%S")
            if not (start < stamp <= end):
                continue
            n = int(match.group(2))
            ticks += n
            lines += 1
            for i, group in enumerate((4, 5, 6)):
                sums[i] += float(match.group(group)) * n
    if not ticks:
        return None
    return {"busy_ms": sums[0] / ticks, "mapsys_ms": sums[1] / ticks, "scripts_ms": sums[2] / ticks, "busy_lines": lines}


def weighted(windows, value, weight):
    """Mean of `value` weighted by `weight`; None when no window has both."""
    total = 0
    weights = 0
    for fields in windows:
        if value in fields and weight in fields:
            total += fields[value] * fields[weight]
            weights += fields[weight]
    return total / weights if weights else None


def total(windows, key):
    values = [fields[key] for fields in windows if key in fields]
    return sum(values) if values else None


def median(windows, key, weight=None):
    """Median over windows; windows with no samples (weight 0) are left out."""
    values = [fields[key] for fields in windows
              if key in fields and (weight is None or fields.get(weight, 0) > 0)]
    return statistics.median(values) if values else None


def worst(windows, key):
    values = [fields[key] for fields in windows if key in fields]
    return max(values) if values else None


def summarise(path, from_min, to_min, perf=None):
    all_windows = read_windows(path)
    chosen = [(gap, fields, stamp) for seconds, gap, fields, stamp in all_windows
              if seconds >= from_min * 60 and (to_min is None or seconds <= to_min * 60)]
    if not chosen:
        return None
    picked = [fields for _, fields, _ in chosen]
    ticks = total(picked, "ticks") or 0
    # Each passUs line covers the wall time since the previous one (30 s for the
    # first line of a log), so tick time is wall time over ticks.
    seconds = sum(gap for gap, _, _ in chosen)
    turns = total(picked, "turns") or 0
    pass_us = weighted(picked, "passUs", "ticks")
    core_ms = weighted(picked, "coreMs", "ticks")
    row = {
        "windows": len(picked),
        "pool_bots": median(picked, "poolBots"),
        "real_players": median(picked, "realPlayers"),
        "tick_ms": (seconds * 1000 / ticks) if ticks else None,
        "core_ms": core_ms,
        "bot_pass_ms": pass_us / 1000 if pass_us is not None else None,
        "budget_hit_pct": 100.0 * sum(f.get("budgetHit", 0) for f in picked) / len(picked),
        "turns_per_s": turns / seconds,
        "us_per_turn": weighted(picked, "usPerTurn", "turns"),
        "wait_avg_ms": weighted(picked, "turnLateAvgMs", "turns"),
        "wait_p95_ms": median(picked, "lateP95Ms", "turns"),
        "wait_max_ms": worst(picked, "turnLateMaxMs"),
        "combat_wait_avg_ms": weighted(picked, "combatLateAvgMs", "combatTurns"),
        "combat_wait_p95_ms": median(picked, "combatLateP95Ms", "combatTurns"),
        "other_wait_avg_ms": weighted(picked, "otherLateAvgMs", "otherTurns"),
        "near_turns": total(picked, "nearTurns"),
        "near_wait_avg_ms": weighted(picked, "nearLateAvgMs", "nearTurns"),
        "near_wait_p95_ms": median(picked, "nearLateP95Ms", "nearTurns"),
        "near_wait_max_ms": worst(picked, "nearLateMaxMs"),
        "far_wait_avg_ms": weighted(picked, "farLateAvgMs", "farTurns"),
        "far_wait_p95_ms": median(picked, "farLateP95Ms", "farTurns"),
        "due_per_tick": weighted(picked, "dueAvg", "ticks"),
        "unserved_per_tick": weighted(picked, "unservedAvg", "ticks"),
        "near_unserved_per_tick": weighted(picked, "nearUnservedAvg", "ticks"),
        "unserved_wait_max_ms": worst(picked, "unservedLateMaxMs"),
        "passive_bots": median(picked, "passiveBots"),
        "cruising_bots": median(picked, "cruisingBots"),
        "passive_turns_per_s": (total(picked, "passiveTurns") / seconds) if total(picked, "passiveTurns") is not None else None,
        "wake_requests": total(picked, "wakeRequests"),
    }
    # Independent checks for sanity(): wall span first-to-last stamp over the
    # ticks of every line but the first, and core + pass.
    span = (chosen[-1][2] - chosen[0][2]).total_seconds()
    later_ticks = sum(f.get("ticks", 0) for f in picked[1:])
    row["check_wall_ms"] = (span * 1000 / later_ticks) if span > 0 and later_ticks else None
    row["check_sum_ms"] = (row["core_ms"] + row["bot_pass_ms"]) if row["core_ms"] is not None and row["bot_pass_ms"] is not None else None
    # Engine busy time (no sleep) from perf.log, over the same wall window.
    start = chosen[0][2] - timedelta(seconds=chosen[0][0])
    busy = read_busy(perf if perf else os.path.join(os.path.dirname(os.path.abspath(path)), "perf.log"), start, chosen[-1][2])
    row["busy_ms"] = busy["busy_ms"] if busy else None
    row["mapsys_ms"] = busy["mapsys_ms"] if busy else None
    row["scripts_ms"] = busy["scripts_ms"] if busy else None
    # Served share: turns run against turns wanted (dueAvg per tick x ticks).
    wanted = sum(f.get("dueAvg", 0) * f.get("ticks", 0) for f in picked)
    row["served_pct"] = min(100.0, 100.0 * turns / wanted) if wanted else (100.0 if "dueAvg" in picked[0] else None)
    return row


def floor_notes(row):
    """Notes (not failures) when the tick sits near the 50 ms MapUpdateInterval
    floor: then "core" is mostly sleep and says little about engine work."""
    tick, core, busy = row.get("tick_ms"), row.get("core_ms"), row.get("busy_ms")
    notes = []
    if tick and tick < INTERVAL_FLOOR_MS * 1.15:
        notes.append("tick %.0f ms is within 15%% of the %.0f ms interval floor: core %.0f ms includes the sleep%s"
                     % (tick, INTERVAL_FLOOR_MS, core or 0,
                        "; engine busy is %.1f ms" % busy if busy is not None else "; add perf.log for the busy time"))
    elif busy is not None and core and core - busy > 0.25 * core:
        notes.append("core %.0f ms but engine busy %.1f ms: %.0f ms of core is sleep or loop overhead"
                     % (core, busy, core - busy))
    return notes


def sanity(row, limit=0.05):
    """Warnings when the tick time disagrees with an independent estimate by
    more than `limit`: wall span over ticks, and core + pass (core is defined
    as tick minus pass, so the two must add back up)."""
    problems = []
    tick = row.get("tick_ms")
    if not tick:
        return ["no tick time in window"]
    for key, name in (("check_wall_ms", "wall seconds / ticks"), ("check_sum_ms", "core + pass")):
        other = row.get(key)
        if other and abs(tick - other) / tick > limit:
            problems.append("tick %.1f ms differs from %s %.1f ms by %.0f%% (limit %.0f%%)"
                            % (tick, name, other, 100 * abs(tick - other) / tick, 100 * limit))
    return problems


LABELS = [
    ("windows", "BOTPERF lines in window", "{:.0f}"),
    ("pool_bots", "Pool bots", "{:.0f}"),
    ("real_players", "Real players in world", "{:.0f}"),
    ("tick_ms", "World tick (ms)", "{:.0f}"),
    ("core_ms", "  of which core (ms)", "{:.0f}"),
    ("bot_pass_ms", "  of which bot pass (ms)", "{:.1f}"),
    ("busy_ms", "Engine busy per tick, no sleep (ms, perf.log)", "{:.1f}"),
    ("mapsys_ms", "  of which map update (ms)", "{:.1f}"),
    ("scripts_ms", "  of which scripts and bot pass (ms)", "{:.1f}"),
    ("budget_hit_pct", "Windows ending on a budget cut (%)", "{:.0f}"),
    ("turns_per_s", "Bot turns served per second", "{:.0f}"),
    ("us_per_turn", "Cost per turn (us)", "{:.0f}"),
    ("due_per_tick", "Turns wanted per tick", "{:.0f}"),
    ("unserved_per_tick", "Turns left unserved per tick", "{:.0f}"),
    ("served_pct", "Wanted turns served (%)", "{:.0f}"),
    ("wait_avg_ms", "Wait for a turn, average (ms)", "{:.0f}"),
    ("wait_p95_ms", "Wait for a turn, p95 (ms)", "{:.0f}"),
    ("wait_max_ms", "Wait for a turn, worst served (ms)", "{:.0f}"),
    ("unserved_wait_max_ms", "Longest wait still in the queue (ms)", "{:.0f}"),
    ("combat_wait_avg_ms", "Combat bots: wait average (ms)", "{:.0f}"),
    ("combat_wait_p95_ms", "Combat bots: wait p95 (ms)", "{:.0f}"),
    ("other_wait_avg_ms", "Other bots: wait average (ms)", "{:.0f}"),
    ("near_turns", "Near a real player: turns", "{:.0f}"),
    ("near_wait_avg_ms", "Near a real player: wait average (ms)", "{:.0f}"),
    ("near_wait_p95_ms", "Near a real player: wait p95 (ms)", "{:.0f}"),
    ("near_wait_max_ms", "Near a real player: wait worst (ms)", "{:.0f}"),
    ("near_unserved_per_tick", "Near a real player: unserved per tick", "{:.1f}"),
    ("far_wait_avg_ms", "Far from players: wait average (ms)", "{:.0f}"),
    ("far_wait_p95_ms", "Far from players: wait p95 (ms)", "{:.0f}"),
    ("passive_bots", "Passive (sleeping) bots", "{:.0f}"),
    ("cruising_bots", "  of which sleeping through a travel leg", "{:.0f}"),
    ("passive_turns_per_s", "Passive bot turns per second", "{:.1f}"),
    ("wake_requests", "Sleeping bots woken by an order or request", "{:.0f}"),
]


def show(value, pattern):
    return "-" if value is None else pattern.format(value)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("log", help="mangosd server log holding BOTPERF lines")
    parser.add_argument("--from-min", type=float, default=10.0,
                        help="window start, minutes after the first BOTPERF line (default 10)")
    parser.add_argument("--to-min", type=float, default=None,
                        help="window end, minutes after the first BOTPERF line (default: end of log)")
    parser.add_argument("--baseline", help="second log to compare against, same window")
    parser.add_argument("--perf", help="perf.log with COREPROF world lines (default: perf.log next to the log)")
    parser.add_argument("--label", default="", help="name of this run, written to the CSV row")
    parser.add_argument("--csv", help="append the summary as one row to this CSV file")
    args = parser.parse_args()

    row = summarise(args.log, args.from_min, args.to_min, args.perf)
    if row is None:
        print("No BOTPERF lines in that window of %s" % args.log, file=sys.stderr)
        return 1
    base = summarise(args.baseline, args.from_min, args.to_min, args.perf) if args.baseline else None
    if args.baseline and base is None:
        print("No BOTPERF lines in that window of %s" % args.baseline, file=sys.stderr)
        return 1

    window = "%g min to %s after the first BOTPERF line" % (
        args.from_min, "end of log" if args.to_min is None else "%g min" % args.to_min)
    print("Window: " + window)
    if base:
        print("| Metric | Baseline | This run |")
        print("|---|---|---|")
        for key, label, pattern in LABELS:
            print("| %s | %s | %s |" % (label.strip(), show(base[key], pattern), show(row[key], pattern)))
    else:
        print("| Metric | Value |")
        print("|---|---|")
        for key, label, pattern in LABELS:
            print("| %s | %s |" % (label.strip(), show(row[key], pattern)))

    problems = sanity(row) + (["baseline: " + m for m in sanity(base)] if base else [])
    for message in problems:
        print("WARNING: " + message)
    for message in floor_notes(row) + (["baseline: " + m for m in floor_notes(base)] if base else []):
        print("NOTE: " + message)

    if args.csv:
        is_new = not os.path.exists(args.csv)
        with open(args.csv, "a", newline="", encoding="utf-8") as handle:
            writer = csv.writer(handle)
            if is_new:
                writer.writerow(["label", "log", "from_min", "to_min"] + [key for key, _, _ in LABELS])
            writer.writerow([args.label, os.path.basename(args.log), args.from_min,
                             "" if args.to_min is None else args.to_min] +
                            ["" if row[key] is None else round(row[key], 2) for key, _, _ in LABELS])
    return 2 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
