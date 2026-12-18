#!/usr/bin/env python3
"""Danger map: which steps of a dungeon plan kill bot groups.

Reads the run leader's status lines (TBM:RUN|...) and lead-death lines from
one or more mangosd server logs, and member deaths from bot_events.csv, and
writes one row per plan step: pulls, deaths, joiners, killers, fight time and
the party's state when the pull went out (the "; state: ..." note).

    python tools/danger_map.py --logs logs/server_2026-12-17_*.log \
        --events logs/bot_events.csv --out-dir out/

Output: danger-map.tsv (ranked, most dangerous first) and danger-map.md.
Read-only: it opens the logs and writes the two files, nothing else.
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

STATUS = re.compile(
    r'^(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d) TortoiseBots: (?:system )?run of (\w+): '
    r'TBM:RUN\|([^|]*)\|(\w+)\|(\d+)/(\d+)\|([^|]*)\|(\w+)\|(\w+)\|(.*)$')
BOUND = re.compile(r'^(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d) TortoiseBots: (?:system )?run of (\w+): bound: (.*)$')
LEAD_DEATH = re.compile(
    r'^(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d) TortoiseBots: run lead (\w+) died at step (\d+)/\d+ \((\w+), (\w+)\) '
    r'at (-?[\d.]+) (-?[\d.]+) (-?[\d.]+): killed by (.+?)(?: \(entry (\d+), level (\d+)\))?(?:; guid \d+)?$')
MEMBER_DEATH = re.compile(
    r'^(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d) TortoiseBots: run member (\w+) \((\w+)\) of (\w+) died at step (\d+)/\d+ '
    r'\((\w+), (\w+)\) at (-?[\d.]+) (-?[\d.]+) (-?[\d.]+): killed by (.+?)(?: \(entry (\d+), level (\d+)\))?(?:; guid \d+)?$')
JOINERS = re.compile(r'joiners (\d+)(?: \(entry ([^)]*)\))?')
STATE = re.compile(r'state: tank (\d+)% hp, party low (\d+)% hp, healer (\d+)% mana, others (\d+)% mana')
PULLING = re.compile(r'pulling (\d+)')


def ts(text):
    return datetime.datetime.strptime(text, '%Y-%m-%d %H:%M:%S')


class Step:
    def __init__(self):
        self.kind = ''
        self.area = ''
        self.groups = set()          # run ids that reached the step
        self.pulls = 0
        self.fights = []             # seconds each
        self.joiners = []            # per fight, the highest count reported
        self.joiner_entries = collections.Counter()
        self.tank_deaths = 0
        self.other_deaths = 0
        self.healer_deaths = 0       # of other_deaths; known only from "run member" lines
        self.killers = collections.Counter()
        self.tank_hp = []
        self.party_hp = []
        self.healer_mana = []
        self.pulled = collections.Counter()


def in_fight(note):
    return ('fighting' in note or note.startswith('pulling') or '; pulling' in note
            or 'the lead bot is dead: the others fight on' in note)


def read_logs(paths):
    """-> steps[(plan, step)], runs: list of (run id, lead, plan, members, [(time, step)])"""
    steps = collections.defaultdict(Step)
    runs = []
    for path in paths:
        open_runs = {}       # lead -> run dict
        members = {}         # lead -> names
        with open(path, encoding='utf-8', errors='replace') as handle:
            for line in handle:
                if 'TortoiseBots' not in line:
                    continue
                line = line.rstrip('\r\n')
                match = BOUND.match(line)
                if match:
                    members[match.group(2)] = [n.strip() for n in match.group(3).split(',')]
                    continue
                match = LEAD_DEATH.match(line)
                if match:
                    when, lead, step = ts(match.group(1)), match.group(2), int(match.group(3))
                    run = open_runs.get(lead)
                    if run:
                        entry = steps[(run['plan'], step)]
                        entry.tank_deaths += 1
                        killer = match.group(9)
                        entry.killers[killer + (' (%s)' % match.group(10) if match.group(10) else '')] += 1
                    continue
                match = MEMBER_DEATH.match(line)
                if match:
                    run = open_runs.get(match.group(4))
                    if run:
                        run['member_lines'] = True  # this build logs member deaths: bot_events.csv is not needed
                        entry = steps[(run['plan'], int(match.group(5)))]
                        entry.other_deaths += 1
                        if match.group(3) == 'healer':
                            entry.healer_deaths += 1
                        entry.killers[match.group(11) + (' (%s)' % match.group(12) if match.group(12) else '')] += 1
                    continue
                match = STATUS.match(line)
                if not match:
                    continue
                when, lead, plan, state = ts(match.group(1)), match.group(2), match.group(3), match.group(4)
                step, area, kind, phase, note = int(match.group(5)), match.group(7), match.group(8), match.group(9), match.group(10)
                if plan in ('-', ''):
                    continue
                plan = '%s/%s' % (plan, match.group(6))  # a plan of another length is another plan version
                run = open_runs.get(lead)
                # A new run of the same lead: the plan changed, or the step fell back to the start.
                if run is None or run['plan'] != plan or (note == 'started' and step <= 1):
                    run = {'id': '%s@%s#%d' % (lead, os.path.basename(path), len(runs)), 'lead': lead, 'plan': plan,
                           'members': members.get(lead, [lead]), 'trail': [], 'fight': None, 'file': path}
                    open_runs[lead] = run
                    runs.append(run)
                run['members'] = members.get(lead, run['members'])
                run['trail'].append((when, step))
                entry = steps[(plan, step)]
                entry.kind = kind
                entry.area = area
                entry.groups.add(run['id'])
                fight = run['fight']
                # A fight ends when the step moves on or the note is no longer a fight's.
                if fight and (fight['step'] != step or not in_fight(note)):
                    done = steps[(plan, fight['step'])]
                    done.fights.append((when - fight['start']).total_seconds())
                    done.joiners.append(fight['joiners'])
                    run['fight'] = fight = None
                pulled = PULLING.search(note)
                if pulled and (kind in ('pull', 'boss')):
                    entry.pulls += 1
                    entry.pulled[pulled.group(1)] += 1
                    state_note = STATE.search(note)
                    if state_note:
                        entry.tank_hp.append(int(state_note.group(1)))
                        entry.party_hp.append(int(state_note.group(2)))
                        entry.healer_mana.append(int(state_note.group(3)))
                if in_fight(note):
                    if not fight:
                        run['fight'] = fight = {'step': step, 'start': when, 'joiners': 0}
                    joined = JOINERS.search(note)
                    if joined:
                        count = int(joined.group(1))
                        if count > fight['joiners']:
                            fight['joiners'] = count
                        if joined.group(2):
                            for part in joined.group(2).split(','):
                                bits = part.strip().split(' x')
                                if bits[0].isdigit():
                                    entry.joiner_entries[bits[0]] = max(entry.joiner_entries[bits[0]],
                                        int(bits[1]) if len(bits) > 1 and bits[1].isdigit() else 1)
        for run in open_runs.values():
            if run['fight']:
                run['fight'] = None  # the log ended in a fight: its length is unknown
    return steps, runs


def read_member_deaths(path, steps, runs):
    """Member (non-lead) deaths from bot_events.csv BotDeath rows, placed at the step the run was on."""
    if not path or not os.path.exists(path):
        return None
    by_member = collections.defaultdict(list)
    for run in runs:
        if not run['trail'] or run.get('member_lines'):
            continue  # its log has "run member" lines: counted there, never twice
        for name in run['members']:
            if name != run['lead']:
                by_member[name].append(run)
    placed = 0
    first = last = None
    with open(path, encoding='utf-8', errors='replace', newline='') as handle:
        for row in csv.reader(handle):
            if len(row) < 3:
                continue
            try:
                when = ts(row[0][:19])
            except ValueError:
                continue
            first = first or when
            last = when
            if row[2] != 'BotDeath' or row[1] not in by_member:
                continue
            for run in by_member[row[1]]:
                trail = run['trail']
                if not (trail[0][0] <= when <= trail[-1][0] + datetime.timedelta(seconds=60)):
                    continue
                step = trail[0][1]
                for at, number in trail:
                    if at > when:
                        break
                    step = number
                entry = steps[(run['plan'], step)]
                entry.other_deaths += 1
                if len(row) > 7 and row[7]:
                    entry.killers[row[7]] += 1
                placed += 1
                break
    return placed, first, last


def median(values):
    return statistics.median(values) if values else None


def fmt(value, digits=0):
    if value is None:
        return ''
    return ('%.' + str(digits) + 'f') % value


def danger(entry):
    # Deaths first (a tank death costs the run about three minutes), then how often the pull grew.
    big = sum(1 for count in entry.joiners if count >= 3)
    return entry.tank_deaths * 10 + entry.other_deaths * 4 + big * 2 + (max(entry.joiners) if entry.joiners else 0) * 0.1


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--logs', nargs='+', required=True, help='server logs (globs allowed)')
    parser.add_argument('--events', help='bot_events.csv, for member deaths')
    parser.add_argument('--out-dir', default='.', help='where danger-map.tsv and danger-map.md go')
    parser.add_argument('--top', type=int, default=15, help='rows in the markdown summary')
    args = parser.parse_args()

    paths = []
    for pattern in args.logs:
        found = sorted(glob.glob(pattern))
        paths.extend(found if found else [pattern])
    paths = [p for p in paths if os.path.exists(p)]
    if not paths:
        sys.exit('no log file found')
    steps, runs = read_logs(paths)
    runs = [run for run in runs if run['trail']]
    member = read_member_deaths(args.events, steps, runs)

    rows = [(key, entry) for key, entry in steps.items() if entry.pulls or entry.tank_deaths or entry.other_deaths]
    rows.sort(key=lambda item: (-danger(item[1]), item[0]))
    os.makedirs(args.out_dir, exist_ok=True)
    tsv_path = os.path.join(args.out_dir, 'danger-map.tsv')
    header = ['plan', 'step', 'area', 'kind', 'danger', 'groups', 'pulls', 'tank_deaths', 'other_deaths', 'healer_deaths',
              'fights', 'joiners_median', 'joiners_max', 'fights_3plus_joiners', 'joiner_entries', 'killers',
              'fight_s_median', 'fight_s_max', 'pulled_entries', 'tank_hp_median', 'party_hp_median',
              'healer_mana_median', 'pulls_tank_under_80', 'pulls_healer_under_50', 'pulls_with_state']
    with open(tsv_path, 'w', encoding='utf-8', newline='') as handle:
        out = csv.writer(handle, delimiter='\t', lineterminator='\n')
        out.writerow(header)
        for (plan, step), entry in rows:
            out.writerow([
                plan, step, entry.area, entry.kind, fmt(danger(entry), 1), len(entry.groups), entry.pulls,
                entry.tank_deaths, entry.other_deaths, entry.healer_deaths, len(entry.fights),
                fmt(median(entry.joiners), 1),
                max(entry.joiners) if entry.joiners else '', sum(1 for count in entry.joiners if count >= 3),
                ', '.join('%s x%d' % item for item in sorted(entry.joiner_entries.items())),
                ', '.join('%s x%d' % item for item in entry.killers.most_common()),
                fmt(median(entry.fights)), fmt(max(entry.fights) if entry.fights else None),
                ', '.join(sorted(entry.pulled)), fmt(median(entry.tank_hp)), fmt(median(entry.party_hp)),
                fmt(median(entry.healer_mana)), sum(1 for hp in entry.tank_hp if hp < 80),
                sum(1 for mana in entry.healer_mana if mana < 50), len(entry.tank_hp)])

    total_tank = sum(entry.tank_deaths for _, entry in rows)
    total_other = sum(entry.other_deaths for _, entry in rows)
    total_fights = sum(len(entry.fights) for _, entry in rows)
    all_joiners = [count for _, entry in rows for count in entry.joiners]
    with_state = sum(len(entry.tank_hp) for _, entry in rows)
    md_path = os.path.join(args.out_dir, 'danger-map.md')
    with open(md_path, 'w', encoding='utf-8', newline='\n') as handle:
        handle.write('# Danger map\n\n')
        handle.write('Made by `tools/danger_map.py` from %d log file(s), %s to %s.\n\n' % (
            len(paths), os.path.basename(paths[0]), os.path.basename(paths[-1])))
        handle.write('## Totals\n')
        by_plan = collections.Counter(run['plan'] for run in runs)
        handle.write('- Runs: %d (%s).\n' % (len(runs), ', '.join('%s %d' % item for item in sorted(by_plan.items()))))
        handle.write('- Fights: %d. Fights with 2 or more joiners: %d. With 3 or more: %d.\n' % (
            total_fights, sum(1 for c in all_joiners if c >= 2), sum(1 for c in all_joiners if c >= 3)))
        handle.write('- Tank deaths: %d. Other deaths: %d' % (total_tank, total_other))
        if member is None:
            handle.write(' (no bot_events.csv given, so member deaths are not counted).\n')
        else:
            handle.write(' (member deaths come from the "run member" lines of the log where the build writes them, '
                         'else from bot_events.csv, which covers %s to %s only).\n' % (member[1], member[2]))
        if with_state:
            handle.write('- Pulls with a state note: %d.\n' % with_state)
        else:
            handle.write('- No pull carries a state note yet (the "; state: ..." line is in builds from 7f9f0807f on), '
                         'so the health and mana columns are empty.\n')
        handle.write('- A plan is named with its step count (deadmines/247). Rows moved inside a plan of the same '
                     'length keep the name, so step numbers from before and after such a move are mixed.\n')
        handle.write('\n## Most dangerous steps\n')
        handle.write('Danger = 10 per tank death + 4 per other death + 2 per fight with 3 or more joiners.\n\n')
        handle.write('| Plan | Step | Area | Danger | Groups | Tank deaths | Other deaths | Joiners (median / max) | '
                     'Killers | Fight (median s) |\n|---|---|---|---|---|---|---|---|---|---|\n')
        for (plan, step), entry in rows[:args.top]:
            handle.write('| %s | %d | %s | %s | %d | %d | %d | %s / %s | %s | %s |\n' % (
                plan, step, entry.area, fmt(danger(entry), 1), len(entry.groups), entry.tank_deaths,
                entry.other_deaths, fmt(median(entry.joiners), 1), max(entry.joiners) if entry.joiners else '',
                ', '.join('%s x%d' % item for item in entry.killers.most_common(3)) or '-',
                fmt(median(entry.fights))))
        handle.write('\nAll steps: `danger-map.tsv` in the same folder.\n')
    print('%d runs, %d steps with pulls, %d tank deaths, %d other deaths' % (len(runs), len(rows), total_tank, total_other))
    print(tsv_path)
    print(md_path)


if __name__ == '__main__':
    main()
