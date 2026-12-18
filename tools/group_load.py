#!/usr/bin/env python3
"""Group load: what one dungeon group costs the server, per load-test round.

Joins two diagnostics on (map, instance):
- BOTINST lines of the server log (AiPlayerbot.TurnProfile = 1): the bot-AI
  turns of the pool bots in a dungeon copy, in microseconds per world tick.
- COREPROF inst lines of perf.log (Diag.CoreProfile.IntervalSec > 0): the
  map update of that copy, in ms per update.
With them, per round: the world tick (COREPROF world), the bot pass (BOTPERF)
and the number of groups.

    python tools/group_load.py --server-log logs/server_*.log --perf-log logs/perf.log \
        --round "200=2026-12-18 01:00,2026-12-18 01:20" \
        --round "100=2026-12-18 01:25,2026-12-18 01:45" --out-dir out/

A round is NAME=START,END (server-log clock). With no --round, everything read
is one round named "all". Output: group-load.tsv (one row per round and group),
group-load-rounds.tsv (one row per round) and group-load.md.
Read-only on the logs.
"""
import argparse
import collections
import csv
import datetime
import glob
import os
import re
import statistics
import sys

STAMP = re.compile(r'^(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d) ')
BOTINST = re.compile(
    r'BOTINST map=(\d+) instance=(\d+) lead=(\S+) bots=([\d.]+) turns=(\d+) combatTurns=(\d+) turnUs=(\d+) '
    r'avgTurnUs=(\d+) maxTurnUs=(\d+) usPerPass=(\d+)')
BOTPERF = re.compile(r'BOTPERF passUs=(\d+) .*?poolBots=(\d+) .*?ticks=(\d+)')
INST = re.compile(
    r'COREPROF inst map (\d+) instance (\d+): (\d+) updates in ([\d.]+) s, (\d+) players \| '
    r'avg ([\d.]+) ms, max ([\d.]+) ms, total ([\d.]+) ms')
WORLD = re.compile(
    r'COREPROF world: (\d+) ticks in ([\d.]+) s \(([\d.]+) ms wall per tick\), (\d+) sessions \| '
    r'update avg ([\d.]+) ms, max ([\d.]+) ms(.*)$')
PART = re.compile(r'\| (\w+) ([\d.]+)')


def when(text):
    for form in ('%Y-%m-%d %H:%M:%S', '%Y-%m-%d %H:%M'):
        try:
            return datetime.datetime.strptime(text.strip(), form)
        except ValueError:
            pass
    sys.exit('not a time: %r (use "YYYY-MM-DD HH:MM")' % text)


class Group:
    def __init__(self):
        self.lead = '-'
        self.ai_windows = 0
        self.bots = []
        self.us_per_pass = []
        self.avg_turn_us = []
        self.max_turn_us = 0
        self.turns = 0
        self.combat_turns = 0
        self.map_windows = 0
        self.map_avg_ms = []
        self.map_max_ms = 0.0
        self.players = []


class Round:
    def __init__(self, name, start, end):
        self.name, self.start, self.end = name, start, end
        self.groups = collections.defaultdict(Group)
        self.pass_us = []
        self.pool_bots = []
        self.tick_ms = []
        self.update_ms = []
        self.update_max_ms = 0.0
        self.parts = collections.defaultdict(list)
        self.groups_per_window = collections.Counter()  # BOTINST lines per timestamp

    def holds(self, at):
        return (self.start is None or at >= self.start) and (self.end is None or at <= self.end)


def lines_of(paths):
    for path in paths:
        with open(path, encoding='utf-8', errors='replace') as handle:
            for line in handle:
                if 'BOTINST' not in line and 'BOTPERF' not in line and 'COREPROF' not in line:
                    continue
                stamp = STAMP.match(line)
                if stamp:
                    yield datetime.datetime.strptime(stamp.group(1), '%Y-%m-%d %H:%M:%S'), line.rstrip('\r\n')


def read(paths, rounds):
    for at, line in lines_of(paths):
        target = [entry for entry in rounds if entry.holds(at)]
        if not target:
            continue
        found = BOTINST.search(line)
        if found:
            for entry in target:
                group = entry.groups[(int(found.group(1)), int(found.group(2)))]
                group.lead = found.group(3)
                group.ai_windows += 1
                group.bots.append(float(found.group(4)))
                group.turns += int(found.group(5))
                group.combat_turns += int(found.group(6))
                group.avg_turn_us.append(int(found.group(8)))
                group.max_turn_us = max(group.max_turn_us, int(found.group(9)))
                group.us_per_pass.append(int(found.group(10)))
                entry.groups_per_window[at] += 1
            continue
        found = INST.search(line)
        if found:
            for entry in target:
                group = entry.groups[(int(found.group(1)), int(found.group(2)))]
                group.map_windows += 1
                group.players.append(int(found.group(5)))
                group.map_avg_ms.append(float(found.group(6)))
                group.map_max_ms = max(group.map_max_ms, float(found.group(7)))
            continue
        found = WORLD.search(line)
        if found:
            for entry in target:
                entry.tick_ms.append(float(found.group(3)))
                entry.update_ms.append(float(found.group(5)))
                entry.update_max_ms = max(entry.update_max_ms, float(found.group(6)))
                for name, value in PART.findall(found.group(7)):
                    entry.parts[name].append(float(value))
            continue
        found = BOTPERF.search(line)
        if found:
            for entry in target:
                entry.pass_us.append(int(found.group(1)))
                entry.pool_bots.append(int(found.group(2)))


def mean(values):
    return sum(values) / len(values) if values else None


def med(values):
    return statistics.median(values) if values else None


def pct(values, share):
    if not values:
        return None
    ordered = sorted(values)
    return ordered[min(len(ordered) - 1, int(round(share * (len(ordered) - 1))))]


def fmt(value, digits=2):
    return '' if value is None else ('%.' + str(digits) + 'f') % value


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--server-log', nargs='+', required=True, help='server logs with BOTINST and BOTPERF lines (globs allowed)')
    parser.add_argument('--perf-log', nargs='+', required=True, help='perf.log with COREPROF lines (globs allowed)')
    parser.add_argument('--round', action='append', default=[], help='NAME=START,END, e.g. "200=2026-12-18 01:00,2026-12-18 01:20"')
    parser.add_argument('--out-dir', default='.')
    args = parser.parse_args()

    rounds = []
    for text in args.round:
        if '=' not in text or ',' not in text:
            sys.exit('--round wants NAME=START,END')
        name, span = text.split('=', 1)
        start, end = span.split(',', 1)
        rounds.append(Round(name.strip(), when(start), when(end)))
    if not rounds:
        rounds.append(Round('all', None, None))

    paths = []
    for pattern in args.server_log + args.perf_log:
        found = sorted(glob.glob(pattern))
        paths.extend(found if found else [pattern])
    paths = [path for path in paths if os.path.exists(path)]
    if not paths:
        sys.exit('no log file found')
    read(paths, rounds)

    os.makedirs(args.out_dir, exist_ok=True)
    groups_path = os.path.join(args.out_dir, 'group-load.tsv')
    with open(groups_path, 'w', encoding='utf-8', newline='') as handle:
        out = csv.writer(handle, delimiter='\t', lineterminator='\n')
        out.writerow(['round', 'map', 'instance', 'lead', 'bots', 'ai_us_per_tick', 'ai_us_per_tick_max_window',
                      'avg_turn_us', 'max_turn_us', 'turns', 'combat_turn_share', 'map_ms_per_update',
                      'map_ms_per_update_max_window', 'map_max_ms', 'players', 'ai_windows', 'map_windows'])
        for entry in rounds:
            for (map_id, instance), group in sorted(entry.groups.items()):
                out.writerow([
                    entry.name, map_id, instance, group.lead, fmt(mean(group.bots), 1), fmt(mean(group.us_per_pass), 0),
                    max(group.us_per_pass) if group.us_per_pass else '', fmt(mean(group.avg_turn_us), 0),
                    group.max_turn_us or '', group.turns,
                    fmt(group.combat_turns / group.turns, 2) if group.turns else '', fmt(mean(group.map_avg_ms), 3),
                    fmt(max(group.map_avg_ms), 3) if group.map_avg_ms else '', fmt(group.map_max_ms, 1) if group.map_windows else '',
                    fmt(mean(group.players), 1), group.ai_windows, group.map_windows])

    rounds_path = os.path.join(args.out_dir, 'group-load-rounds.tsv')
    summary = []
    for entry in rounds:
        ai = [mean(group.us_per_pass) for group in entry.groups.values() if group.us_per_pass]
        maps = [mean(group.map_avg_ms) for group in entry.groups.values() if group.map_avg_ms]
        summary.append({
            'round': entry.name,
            'groups_seen': len(entry.groups),
            'groups_per_window': fmt(mean(list(entry.groups_per_window.values())), 1),
            'tick_ms': fmt(mean(entry.tick_ms)),
            'world_update_ms': fmt(mean(entry.update_ms)),
            'world_update_max_ms': fmt(entry.update_max_ms, 1) if entry.update_ms else '',
            'mapsys_ms': fmt(mean(entry.parts.get('mapsys', []))),
            'scripts_ms': fmt(mean(entry.parts.get('scripts', []))),
            'bot_pass_ms': fmt(mean(entry.pass_us) / 1000.0 if entry.pass_us else None),
            'pool_bots': fmt(mean(entry.pool_bots), 0),
            'ai_us_per_tick_group_median': fmt(med(ai), 0),
            'ai_us_per_tick_group_p90': fmt(pct(ai, 0.9), 0),
            'ai_ms_per_tick_all_groups': fmt(sum(ai) / 1000.0 if ai else None),
            'map_ms_group_median': fmt(med(maps), 3),
            'map_ms_group_p90': fmt(pct(maps, 0.9), 3),
            'map_ms_all_groups': fmt(sum(maps) if maps else None),
            'windows': len(entry.tick_ms),
        })
    with open(rounds_path, 'w', encoding='utf-8', newline='') as handle:
        out = csv.DictWriter(handle, fieldnames=list(summary[0].keys()), delimiter='\t', lineterminator='\n')
        out.writeheader()
        out.writerows(summary)

    md_path = os.path.join(args.out_dir, 'group-load.md')
    with open(md_path, 'w', encoding='utf-8', newline='\n') as handle:
        handle.write('# Group load\n\nMade by `tools/group_load.py`.\n\n')
        handle.write('| Round | Groups | World tick ms | Bot pass ms | AI µs per tick, one group (median / p90) | '
                     'AI ms per tick, all groups | Map ms, one group (median / p90) | Map ms, all groups |\n')
        handle.write('|---|---|---|---|---|---|---|---|\n')
        for row in summary:
            handle.write('| %s | %s | %s | %s | %s / %s | %s | %s / %s | %s |\n' % (
                row['round'], row['groups_per_window'] or row['groups_seen'], row['tick_ms'], row['bot_pass_ms'],
                row['ai_us_per_tick_group_median'], row['ai_us_per_tick_group_p90'], row['ai_ms_per_tick_all_groups'],
                row['map_ms_group_median'], row['map_ms_group_p90'], row['map_ms_all_groups']))
        handle.write('\n## How to read it\n')
        handle.write('- Groups: dungeon copies with pool bots, averaged over the 30 s windows of the round.\n')
        handle.write('- World tick: wall time per tick. Bot pass: the module\'s whole bot update per tick, all bots.\n')
        handle.write('- AI µs per tick: the AI turns of one group\'s bots. Map ms: the map update of that group\'s copy '
                     '(creatures, scripts, player updates). The two do not overlap.\n')
        handle.write('- "All groups" sums the per-group averages. Dungeon copies may update on several threads, so their '
                     'map sum is CPU time, not all of it wall time in the tick.\n')
        handle.write('- Bots owned by a player are not in the AI numbers.\n')
        handle.write('\nPer group: `group-load.tsv`. Per round, all columns: `group-load-rounds.tsv`.\n')
    for row in summary:
        print('%s: %s groups, tick %s ms, AI %s ms and map %s ms per tick over all groups' % (
            row['round'], row['groups_per_window'] or row['groups_seen'], row['tick_ms'],
            row['ai_ms_per_tick_all_groups'], row['map_ms_all_groups']))
    print(groups_path)
    print(rounds_path)
    print(md_path)


if __name__ == '__main__':
    main()
