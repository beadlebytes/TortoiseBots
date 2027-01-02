---
id: server-settings-logging
title: Logging & telemetry settings
category: server
summary: Configuration settings for module diagnostic log levels, CSV event logs, per-bot action logs, action counts, and retention.
tags: [config, logging, telemetry, diagnostics]
relates_to:
  - server-dashboard
  - server-settings-performance
---

# Logging & Telemetry Settings

These settings configure server diagnostic logging, event CSV files, per-bot action traces, and action performance analytics. Settings go in `aiplayerbot.conf` and `modules/tortoise_bots.conf`; see [How configuration works](../configuration.md).

The native module has its own independent logging system. This allows administrators to trace bot behavior in detail without enabling heavy core server engine debugging, and vice versa.

## Summary

| Setting | Default | What it does |
| :--- | :---: | :--- |
| [`TortoiseBots.LogLevel`](#tortoisebotsloglevel) | `2` (Detail) | Sets module logging verbosity independently of the core server log level. |
| [`AiPlayerbot.AllowedLogFiles`](#aiplayerbotallowedlogfiles) | `bot_events.csv,deaths.csv` | Comma-separated list of structured diagnostic CSV files enabled for writing. |
| [`AiPlayerbot.RaidBossDiagnostics`](#aiplayerbotraidbossdiagnostics) | `0` | Opt-in raid boss threat snapshots, spell-hit observations and bot speed-change acks in `bot_events.csv`. |
| [`AiPlayerbot.BlindWalkLineSec`](#aiplayerbotblindwalklinesec) | `300` | Seconds between two lines that count walks on saved points without the walking map. |
| [`AiPlayerbot.CasterMoveStuckLog`](#aiplayerbotcastermovestucklog) | `0` | Names the move that keeps a caster walking in a fight although it could stand and cast. |
| [`AiPlayerbot.LogRetentionDays`](#aiplayerbotlogretentiondays) | `3` | Days to keep compressed historical CSV logs before automatic deletion. |
| [`AiPlayerbot.UpdateCheck`](#aiplayerbotupdatecheck) | `1` | Looks up the newest TortoiseBots and addon releases on GitHub once at server start. |
| [`AiPlayerbot.EnableActionLog`](#aiplayerbotenableactionlog) | `1` | Writes dedicated per-bot execution logs under `logs/bots/`. |
| [`AiPlayerbot.ActionLogScope`](#aiplayerbotactionlogscope) | `commanded` | Filters which bots generate action log files (`commanded`, `all`, `none`). |
| [`AiPlayerbot.ActionLogMaxAgeDays`](#aiplayerbotactionlogmaxagedays) | `3` | Maximum age in days for per-bot action log files before cleanup. |
| [`AiPlayerbot.ActionLogMaxTotalMB`](#aiplayerbotactionlogmaxtotalmb) | `2048` | Maximum cumulative disk space in megabytes for the `logs/bots/` folder. |
| [`AiPlayerbot.ActionLogMaxFileMB`](#aiplayerbotactionlogmaxfilemb) | `100` | Maximum size in megabytes of a single bot log file before rotating. |
| [`AiPlayerbot.ActionCountsLog`](#aiplayerbotactioncountslog) | `0` | Records cumulative action execution counts and failure rates to CSV. |
| [`AiPlayerbot.HealerDiagnostics`](#aiplayerbothealerdiagnostics) | `0` | Writes grouped-healer snapshots and failed heal checks to `bot_events.csv`. |
| [`AiPlayerbot.PriestShieldSoloLog`](#aiplayerbotpriestshieldsololog) | `0` | One server-log line per Power Word: Shield a solo priest casts in combat (mana, attacker, target, last actions). |
| [`AiPlayerbot.Observability`](#aiplayerbotobservability) | `1` | Enables non-blocking UDP telemetry stream to the observability daemon. |
| [`AiPlayerbot.ObservabilityAutoStart`](#aiplayerbotobservabilityautostart) | `1` | Automatically starts the dashboard binary alongside `mangosd` when telemetry is on. |
| [`AiPlayerbot.ObservabilityBin`](#aiplayerbotobservabilitybin) | `""` | Optional path to the dashboard binary (empty = look next to `mangosd`). |
| [`AiPlayerbot.ObservabilityHost`](#aiplayerbotobservabilityhost) | `127.0.0.1` | Destination host IP address or service name for UDP observability telemetry. |
| [`AiPlayerbot.ObservabilityPort`](#aiplayerbotobservabilityport) | `9195` | Destination UDP port for the observability telemetry daemon. |
| [`AiPlayerbot.ObservabilityHttpPort`](#aiplayerbotobservabilityhttpport) | `8095` | Web port of the auto-started dashboard (next free port when another program uses it). |
| [`AiPlayerbot.RunTrace.Enabled`](#aiplayerbotruntraceenabled) | `0` | Opt-in run recorder (`.bot trace`): a party's run as a `bt-trace` v1 JSONL file plus a summary. |
| [`AiPlayerbot.RunTrace.IntervalMs`](#aiplayerbotruntraceintervalms) | `500` | Milliseconds between two frames of a run trace. |
| [`AiPlayerbot.RunTrace.GmOnly`](#aiplayerbotruntracegmonly) | `1` | Only a GameMaster may start a run trace. |
| [`AiPlayerbot.RunTrace.Dir`](#aiplayerbotruntracedir) | `traces` | Folder for run traces and their summaries (relative to `LogsDir`). |
| [`AiPlayerbot.RunTrace.MaxFileMb`](#aiplayerbotruntracemaxfilemb) | `64` | Size cap of one run trace file in megabytes. |
| [`AiPlayerbot.ObservabilityDungeonMobs`](#aiplayerbotobservabilitydungeonmobs) | `1` | Sends the mobs, threat and target lines of every dungeon run to the dashboard's Dungeons tab. |
| [`AiPlayerbot.ObservabilityRaids`](#aiplayerbotobservabilityraids) | `0` | Sends the raid groups of every raid map copy (leader, offline members, live fight window) to the dashboard's Raids tab without a commander bind. |
| [`AiPlayerbot.ObservabilityRaidsDetail`](#aiplayerbotobservabilityraidsdetail) | `0` | Appends the ready check and the boss debuffs to the raid groups (sent at most every 5 s). |
| [`AiPlayerbot.ObservabilityRealtime`](#aiplayerbotobservabilityrealtime) | `1` | Streams the bound groups' fight events (deaths, pulls, taunts, interrupts, casts, kill/wipe) to the dashboard as they happen. |
| [`AiPlayerbot.ObservabilityRealtime.Events`](#aiplayerbotobservabilityrealtimeevents) | `1` | Turns the fight-event stream on or off without touching the rest of the realtime feed. |
| [`AiPlayerbot.ObservabilityRealtime.EventGapMs`](#aiplayerbotobservabilityrealtimeeventgapms) | `250` | Minimum milliseconds between two event datagrams of one commander (100..2000). |
| [`AiPlayerbot.ObservabilityRealtime.CombatMs`](#aiplayerbotobservabilityrealtimecombatms) | `500` | Milliseconds between two position reports of a fighting commander group (250..2000). |
| [`AiPlayerbot.ObservabilityRealtime.IdleMs`](#aiplayerbotobservabilityrealtimeidlems) | `2000` | Milliseconds between two position reports out of combat (250..2000; `2000` = only the regular 2 s report). |

## Settings

### `TortoiseBots.LogLevel`
Controls module logging verbosity in `modules/tortoise_bots.conf`.
**Default:** `2` (Detail) · **Values:** `0` Minimal, `1` Basic, `2` Detail, `3` Debug · **Restart:** not needed (`.reload config` applies live)

<details>
<summary>How it works in detail</summary>

This setting lives in `modules/tortoise_bots.conf` and governs logging output for all bot lifecycle systems, the Auction House service, battleground queues, and Looking for Turtles backfill:

- `0` (Minimal): Logs fatal errors and critical issues only.
- `1` (Basic): Logs startup and shutdown events, diagnostic test results, and periodic `BOTPERF` performance lines.
- `2` (Detail): Default level. Logs per-bot state transitions, logins, logouts, party joins, auction postings, and battleground queue movements.
- `3` (Debug): Logs high-volume per-tick evaluations and network packet traces. Intended for short diagnostic sessions.

Errors are always logged regardless of this level. This setting is re-read dynamically when running `.reload config` in the server console, allowing log levels to be adjusted without restarting the world server.

</details>

### `AiPlayerbot.AllowedLogFiles`
Specifies which structured CSV event log files are written to the server's logs directory.
**Default:** `bot_events.csv,deaths.csv` · **Values:** comma-separated filenames · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Defines the active CSV log streams:

- `bot_events.csv`: Records high-level bot behavioral events, travel destination changes, vendor trips, and unstuck interventions.
- `deaths.csv`: Records character deaths, death position, killer identity and level, other attackers, and travel destination.
- `pvp_seek.csv`: Records open-world PvP seek-role grants and new seek engagements (bot, target, level, map, zone).
- Additional diagnostic logs (such as `travel_route_gate.csv` and `ghost_moves.csv`) can be added to the list as needed.

Setting this key to an empty string (`""`) disables all CSV event logging. An omitted key falls back to `bot_events.csv,deaths.csv`; set it explicitly to empty to disable.

If a file cannot be written (for example, if the directory is missing or permissions are denied), the server logs an error, backs off for 5 minutes, and retries.

</details>

### `AiPlayerbot.LogRetentionDays`
Number of days historical compressed CSV log files are retained on disk.
**Default:** `3` · **Values:** days (0 = keep indefinitely) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Active CSV logs are automatically compressed into `<filename>_<date>_<time>.csv.gz` archives every hour and at server startup. Packing occurs in the background; a packing operation stopped mid-pack finishes on the next server start.

Compressed archives older than `LogRetentionDays` are automatically purged during background cleanup passes.

Setting this to `0` disables automated deletion, preserving all archives permanently.

</details>

### `AiPlayerbot.UpdateCheck`
Looks up the newest TortoiseBots and TortoiseBotsManager releases on GitHub once at server start.
**Default:** `1` · **Values:** `0` (never connect), `1` · **Restart:** needed

<details>
<summary>How it works in detail</summary>

The lookup runs once in the background with `curl` (standard on Linux and Windows 10+) and a 5-second limit. When a newer module exists, the server log and every player's login message say so. Players also see the newest addon version at login, and the addon shows an "update available" note when theirs is older. Offline servers, a missing `curl` or a failed lookup change nothing.

</details>

### `AiPlayerbot.EnableActionLog`
Enables verbose per-bot execution logs written to the `logs/bots/` directory.
**Default:** `1` · **Values:** `0` disabled, `1` enabled · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When enabled, the server generates detailed execution logs for individual bots at `logs/bots/<botname>_acc<id>_<timestamp>.log`. These logs track decision-making, target evaluations, and ability priority evaluations.

Because logging all bots simultaneously can produce gigabytes of data daily, file creation is filtered by `ActionLogScope` and capped by the retention limits below.

A failed move line (`A:move to position - FAILED ...`) ends with:
- `why=<reason>` (fail site of the tried move: `dispatch-short`, `empty-path`, `cantmove`; `no-move-try` when no move was tried)
- `water=` and `under=` (bot in or under water)
- `swim=` (swimming flag)
- `path=0x..` (core PathFinder type for that try; `0x0` when the route was reused)

Strategy AI action traces can also be enabled on an individual bot in-game via `.bot strategy +debug` (executed actions; also add `debug action` for considered actions). Both still need `EnableActionLog=1`, scope, and `LogInGroupOnly`.

</details>

### `AiPlayerbot.ActionLogScope`
Filters which categories of bots generate per-bot action log files.
**Default:** `commanded` · **Values:** `commanded`, `all`, `none` · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Controls the scope of active action logs:

- `commanded`: Generates log files only for bots in parties bound to a remote commander (`.bot commander bind`) or hired companions. Masterless pool bots are ignored.
- `all`: Logs every bot on the server, including roaming pool bots. Use caution, as this generates significant disk I/O.
- `none`: Completely disables per-bot log generation.

Any unknown word logs an error and uses `commanded`.

Eligibility is re-evaluated every 15 seconds. If a bot is hired or bound, logging begins within 15 seconds; when dismissed, its log file closes cleanly.

Detailed per-action lines are further filtered by [`AiPlayerbot.LogInGroupOnly`](performance.md#aiplayerbotlogingrouponly), which restricts action detail messages to grouped bots.

</details>

### `AiPlayerbot.ActionLogMaxAgeDays`
Maximum age in days for per-bot action log files before automatic deletion.
**Default:** `3` · **Values:** days (0 = no age limit) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Files in `logs/bots/` whose last modification exceeds this age in days are automatically deleted during periodic cleanup cycles.

</details>

### `AiPlayerbot.ActionLogMaxTotalMB`
Total disk storage limit in megabytes for the `logs/bots/` directory.
**Default:** `2048` · **Values:** megabytes (0 = unlimited) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Places a hard ceiling on cumulative storage for the `logs/bots/` folder (default 2 GB). When folder size exceeds this limit, the oldest closed log files are pruned first until disk usage falls below the threshold. Open files currently in use by active bots are never deleted.

Cleanup executes at server startup, every hour on the world thread, or whenever bots write 25% of the total size limit.

</details>

### `AiPlayerbot.ActionLogMaxFileMB`
Maximum size in megabytes of a single bot action log file before rotating to a new file.
**Default:** `100` · **Values:** megabytes (0 = unlimited) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When an individual bot log file reaches this size, the file notes this on its last line, closes cleanly, and logging continues in a new numbered file for that character.

</details>

### `AiPlayerbot.ActionCountsLog`
Records cumulative action execution counts and success/failure rates to CSV.
**Default:** `0` · **Values:** `0` disabled, `1` enabled · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When enabled, every executed bot action is tracked by class and action name, tallying successful versus failed executions. Every 5 minutes, a cumulative snapshot (`utc_time,class,action,ok_count,fail_count`) is appended to `logs/action_counts.csv`.

Because the file is written while the server is active, copy twice and compare before using a live copy.

When disabled (`0`), the tracking branch costs negligible CPU time.

Administrators can analyze rotation efficiency and identify failing actions by taking snapshots over a measurement window and comparing them with the analysis script:

```bash
cp logs/action_counts.csv /tmp/actions_early.csv
# Wait 30+ minutes during active server gameplay...
cp logs/action_counts.csv /tmp/actions_late.csv
python3 tools/action_counts_report.py /tmp/actions_early.csv /tmp/actions_late.csv --top 10
```

</details>

### `AiPlayerbot.HealerDiagnostics`
Writes grouped-healer snapshots and failed heal checks to `bot_events.csv`.
**Default:** `0` · **Values:** `0` disabled, `1` enabled · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Only acts when `bot_events.csv` is allowed, and only for a grouped healer:
- at most every 10 s, one `HealState` row (injured members, heal range, mana, movement, casting, lowest health, distance, line of sight, motion, destination, last action)
- at most every 10 s, one `HealSkip` row (why no heal: range, line of sight, mana, moving, bad target)
- reads the group roster only, never the world; changes no decision

</details>

### `AiPlayerbot.PriestShieldSoloLog`
Writes one server-log line per Power Word: Shield a priest with no group casts in combat.
**Default:** `0` · **Values:** `0` disabled, `1` enabled · **Restart:** not needed (read every 10 s, so `.reload config` takes)

<details>
<summary>How it works in detail</summary>

For the solo priest that stands by a mob re-shielding until it dies (2026-12-20). Only after a shield cast that went out:
- `TortoiseBots: priest shield solo: bot= lvl= hp= mana=<pct> (<mana>) attackers=<n> att=<name>/<entry or player> att_lvl= att_d= target=<its own target> moving=0|1 shieldup=0|1 since=<s>s|first actions=<newest>older>oldest>`
- `att` is the nearest unit attacking the priest; `since` is the time since this priest's last line (`first` for the first, or after 10 min)
- `actions` lists the last three actions run, newest first (the newest is the shield)
- changes no decision

</details>

### `AiPlayerbot.Observability`
Enables the non-blocking UDP telemetry emitter streaming bot lifecycle events to the observability daemon.
**Default:** `1` · **Values:** `0` disabled, `1` enabled · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When enabled in `modules/tortoise_bots.conf` or `aiplayerbot.conf`, the server emits structured telemetry packets over UDP to the external observability collector.

Telemetry feeds the live [Observability Dashboard](../dashboard.md), including real-time bot locations, combat engagements, level-up milestones, deaths, and dungeon runs without writing excessive logs to disk.

Because UDP emission is non-blocking, disabling or losing connection to the daemon never blocks the game server tick.

</details>

### `AiPlayerbot.ObservabilityAutoStart`
Automatically starts the observability dashboard binary alongside `mangosd` when telemetry is enabled.
**Default:** `1` · **Values:** `0` disabled, `1` enabled · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When both `AiPlayerbot.Observability` and `AiPlayerbot.ObservabilityAutoStart` are `1`, `mangosd` launches the dashboard binary in the background on startup on port `AiPlayerbot.ObservabilityHttpPort` (see that key for what happens when the port is busy), passes the database settings from `mangosd.conf`, writes dashboard output to `dashboard.log` next to the binary, and stops it when `mangosd` shuts down.

</details>

### `AiPlayerbot.ObservabilityBin`
Optional path to the observability dashboard binary.
**Default:** `""` · **Values:** file path (empty = look next to `mangosd`) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When empty, `mangosd` looks in its own executable folder for `tortoise-observability-windows-amd64.exe` / `tortoise-observability.exe` on Windows or `tortoise-observability-linux-amd64` / `tortoise-observability` on Linux. Set this to override the path.

</details>

### `AiPlayerbot.ObservabilityHost`
Destination hostname or IP address for the UDP observability telemetry collector.
**Default:** `127.0.0.1` (built in; the key is not in `aiplayerbot.conf.dist.in` — add it to `aiplayerbot.conf` to change it) · **Values:** IP address or hostname · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Specifies the network destination where UDP telemetry packets are routed. An empty string defaults to loopback (`127.0.0.1`).

In containerized environments, set this to the service name of the observability container (e.g. `observability`) or specify it via the `OBSERVABILITY_HOST` environment variable.

</details>

### `AiPlayerbot.ObservabilityPort`
Destination UDP port listened to by the observability daemon.
**Default:** `9195` · **Values:** UDP port (1..65535) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Configures the destination UDP port for telemetry packet dispatch. Must match the listening port configured in the observability daemon service.

</details>

### `AiPlayerbot.ObservabilityHttpPort`
Web port of the dashboard that `mangosd` starts: open `http://localhost:<port>/dashboard`.
**Default:** `8095` · **Values:** TCP port (1..65535) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Before starting the dashboard, `mangosd` checks this port and the next 9. If the dashboard already answers on one of them, it is left running and no second copy starts. Otherwise the dashboard starts on the first port no other program uses: when Docker or another web server holds `8095`, it ends up on `8096`. The server log (`started observability dashboard ... -> http://localhost:<port>/dashboard`) and the message GMs get at login show the port actually in use. If all 10 ports are taken, the log says so and the dashboard does not start.

Read from `aiplayerbot.conf`; `tortoise_bots.conf` counts only while `aiplayerbot.conf` keeps `8095`. Only the auto-started dashboard uses it: a dashboard started by hand takes `--http-port` or `HTTP_PORT`.

</details>

### `AiPlayerbot.ObservabilityDungeonMobs`
Sends the mobs of every dungeon run (with their threat and the bots' target lines) to the dashboard's Dungeons tab.
**Default:** `1` · **Values:** `0` disabled, `1` enabled · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Needs [`AiPlayerbot.Observability`](#aiplayerbotobservability) and `AiPlayerbot.CombatMonitor = 1`:
- while a bound group fights, sends `COMBAT_EVENTS` every `EventGapMs` (start, pulls, deaths, taunts, interrupts, elite and boss casts, kill or wipe)
- events often arrive before the `COMBAT_FIGHT` summary
- `0` stops events and positions at once (use it to cut traffic on a busy server)
- a fight that outlives `.bot run stop` is still followed to its end and recorded

Once per 2 s telemetry cycle the server sends a `DUNGEON_MOBS` datagram built from the run members' own victims, attackers and cached lists, without a world scan: up to 48 mobs per party run and 64 per raid run, fewer when many runs share the 384-mob cycle budget, packed by whole runs into parts of at most 96 mobs and 8 runs.

</details>

### `AiPlayerbot.ObservabilityRaids`
Sends the raid groups of every raid map copy to the dashboard's Raids tab, without a commander bind.
**Default:** `0` · **Values:** `0` disabled, `1` enabled · **Restart:** not needed (`.reload config` applies live)

<details>
<summary>How it works in detail</summary>

Only acts while [`AiPlayerbot.Observability`](#aiplayerbotobservability) is on. Both `modules/tortoise_bots.conf` and `aiplayerbot.conf` carry the key and the feed is on only when both say `1`; setting it to `0` in either switches it off, and a `.reload config` applies the change without a restart.

This key adds, on top of the roster and `DUNGEON_MOBS` lines:
- the leader and the offline members
- the live fight window and finished fights of unlisted groups (window needs `AiPlayerbot.CombatMonitor = 1`)
- one `RAIDS` row per group per 2 s cycle, filed under the map copy a bot stands in
- per member: guid, subgroup, name, offline flag
- while the group fights: the window raw JSON
- when a row would pass the datagram cap, it first loses the window, then offline names, then members, and says so in `trimmed`
- turning the flag off with `.reload config` closes the open fight (marked unfinished) and sends `"raids":[]` once

</details>

### `AiPlayerbot.ObservabilityRaidsDetail`
Appends the ready check and the boss debuffs to the raid groups of the dashboard's Raids tab.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** not needed (`.reload config` applies live)

<details>
<summary>How it works in detail</summary>

Only acts while [`AiPlayerbot.ObservabilityRaids`](#aiplayerbotobservabilityraids) is on (both config files).

- The ready check (buffs, consumables, key cooldowns) and the boss debuffs of every online member ride a `detail` array at the END of each `RAIDS` group object, keyed by member guid. It comes after the window, so a dashboard that does not know the key ignores the tail.
- The collection reads the same per-bot data the bound path reads (ready cache, aura holders), at most every 5 s. Cycles between two detail reads repeat the last read.
- With the key off the card says "detail off (AiPlayerbot.ObservabilityRaidsDetail)".

</details>

### `AiPlayerbot.ObservabilityRealtime`
Streams a commander group's fight events to the dashboard as they happen.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** not needed (`.reload config` applies live)

<details>
<summary>How it works in detail</summary>

Needs [`AiPlayerbot.Observability`](#aiplayerbotobservability) and `AiPlayerbot.CombatMonitor = 1`:

- while a bound group fights, sends `COMBAT_EVENTS` every `EventGapMs`
- each event carries start, pulls, deaths, taunts, interrupts, elite and boss casts, kill or wipe
- events often arrive before the `COMBAT_FIGHT` summary
- `0` stops events and positions at once (use it to cut traffic on a busy server)
- a fight that outlives `.bot run stop` is still followed to its end and recorded

</details>

### `AiPlayerbot.ObservabilityRealtime.Events`
Turns the fight-event stream on or off on its own.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** not needed (`.reload config` applies live)

<details>
<summary>How it works in detail</summary>

Only acts with [`AiPlayerbot.ObservabilityRealtime`](#aiplayerbotobservabilityrealtime) on. With it at `0` the module keeps the regular 2 s telemetry (and any faster position reports) but sends no `COMBAT_EVENTS`; the finished fight still arrives as a `COMBAT_FIGHT` summary.

</details>

### `AiPlayerbot.ObservabilityRealtime.EventGapMs`
Minimum time between two event datagrams of the same commander group.
**Default:** `250` · **Values:** `100`..`2000` (milliseconds, clamped) · **Restart:** not needed (`.reload config` applies live)

<details>
<summary>How it works in detail</summary>

Events are queued per group and drained every 100 ms, but one datagram per group goes out at most once per this interval; whatever happened in between rides the next one. A higher value means fewer, fuller datagrams; the fight header (state and `fight_ms`) rides every one. While a fight is open and nothing was sent for 5 s, a keepalive with an empty event list keeps the dashboard's timer live.

</details>

### `AiPlayerbot.ObservabilityRealtime.CombatMs`
How often a fighting commander group's positions are sent, in milliseconds.
**Default:** `500` · **Values:** `250`..`2000` (clamped) · **Restart:** not needed (`.reload config` applies live)

<details>
<summary>How it works in detail</summary>

While at least one bot of a bound group is in combat, the module sends one `COMMANDER_POS` datagram per group every this many milliseconds with the group's bots (place, facing, health, alive) and the enemies the lead's last 2 s report listed (place, health, victim). The report is a few field reads and one guid lookup per watched enemy, with no grid or world scan. Casts do not ride this report; their start arrives as a `COMBAT_EVENTS` line.

Only acts with [`AiPlayerbot.ObservabilityRealtime`](#aiplayerbotobservabilityrealtime) on and needs [`AiPlayerbot.Observability`](#aiplayerbotobservability). At most 40 bots and 24 enemies per group per datagram.

</details>

### `AiPlayerbot.ObservabilityRealtime.IdleMs`
How often positions are sent while a bound group does not fight, in milliseconds.
**Default:** `2000` · **Values:** `250`..`2000` (clamped) · **Restart:** not needed (`.reload config` applies live)

<details>
<summary>How it works in detail</summary>

The regular 2 s `COMMANDERS` report already carries every standing group, so the default `2000` sends no out-of-combat positions at all. A lower value adds `COMMANDER_POS` datagrams for the groups that are not fighting on their own period, which costs traffic on an idle server and is meant for a dashboard watching a group walk.

Only acts with [`AiPlayerbot.ObservabilityRealtime`](#aiplayerbotobservabilityrealtime) on and needs [`AiPlayerbot.Observability`](#aiplayerbotobservability).

</details>

---

### `AiPlayerbot.RunTrace.Enabled`
Opt-in run recorder (`.bot trace`): a party's run as a `bt-trace` v1 JSONL file plus a summary.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

**Run trace (opt-in):** records a party run for offline scoring:
- who: a GM, or the player who controls (or commands) the bots
- how: `.bot trace start <run_id> [party|bot <Name>]`
- what: a `bt-trace` v1 JSONL file plus `<run_id>.summary.json` (hp, power, position, target, strategy, hostiles, actions, deaths, edges, loot)
- score it with `tools/trace_score.py`
- costs nothing while no run is active; writes on its own thread
- with `0` the command answers that it is off, and a run in progress ends at the next tick
- see [run trace](../run-trace.md) and [`.bot trace`](../../play/commands/bot-panel.md#bot-trace)

</details>

### `AiPlayerbot.RunTrace.IntervalMs`
Milliseconds between two frames of a run trace.
**Default:** `500` · **Values:** `250`-`10000` · **Restart:** needed

<details>
<summary>How it works in detail</summary>

**Run trace frame period:** milliseconds between two frames of a run. Clamped to 250-10000.

</details>

### `AiPlayerbot.RunTrace.GmOnly`
Only a GameMaster may start a run trace.
**Default:** `1` · **Values:** `0` the controlling player may too, `1` GMs only · **Restart:** needed

<details>
<summary>How it works in detail</summary>

**Run trace: who may start one:** with `1` only a GameMaster may start a trace (each run takes up to `MaxFileMb` of disk); with `0` the player who controls (or commands) the bots may too.

</details>

### `AiPlayerbot.RunTrace.Dir`
Folder for run traces and their summaries (relative to `LogsDir`).
**Default:** `traces` · **Values:** a path · **Restart:** needed

<details>
<summary>How it works in detail</summary>

**Run trace output directory:** where `<run_id>.jsonl` and `<run_id>.summary.json` are written. A relative path is under `LogsDir`.

</details>

### `AiPlayerbot.RunTrace.MaxFileMb`
Size cap of one run trace file in megabytes.
**Default:** `64` · **Values:** `1`-`1024` · **Restart:** needed

<details>
<summary>How it works in detail</summary>

**Run trace size cap:** megabytes per trace file (clamped to 1-1024). When reached the run ends (end reason `size_cap`) with its end record intact.

</details>

### Slow turn line (no setting)

`TortoiseBots: slow turn: <bot> map <m> instance <i> band=<near|mid|far|na>: <n> ms, ...` is written for a bot turn of 50 ms or more, at most one a second, and for **every** turn of 100 ms or more. `band` is the bot's distance to the nearest real player (near: within `PerfNearYd`, 250 yd when unset, or a real player in its dungeon copy; mid: up to 1000 yd; far: beyond, or none on its map; na: not a pool bot, or not scanned yet). Besides the slowest action and the route end walks it gives `grace=0/1` (1: the turn ran without its deadline after three aborted turns, see `BotTurnDeadlineMs`) and splits the turn's route plans into the direct try, the start walks, the node searches and the end walks. Route plan time beyond those four went to picking nodes and building the path.

A turn in which the bot tried to flee ends with that split: `flee <n> (<ms>, <result>): setup, headings (skipped), sight, path checks, moves, member runs, trail`. `setup` is the attackers and the list of mobs not to wake, `member runs` the run to a group member, `trail` the way back along the leader's trail in a dungeon. The rest of the flee's time went to picking the member, ground heights and the mob check. `skipped` headings were known not to work. The result is the last flee's: `step`, `member`, `trail` or `manager` (moving), `still running` (the last flee is not over), `no spot`, `backed off` (no spot in the last 2 s), `capped` (`FleeStepCap`: goes on next turn), or `not now` (fleeing is off, or the bot can't move or is casting).

A turn in which the bot tried to jump ends with `jump <n> (<ms>, slowest <kind> <ms>): sight <n> (<ms>), path checks <n> (<ms>)`. `n` counts the tries, also those that found nowhere to jump. The kind is `random`, `chase` (looks for a place to jump from towards its target), `follow` (the same towards its master), `position` (a battleground spot), `travel` (`TravelJump`), `tome`, `hop` (`LivingWaitJumpShare`) or `plain` (a player's command). `sight` is the line-of-sight checks of the jump arc, `path checks` the walks compared with the jump. The rest of the time went to picking random points and ground heights. Without a jump the part is missing.

A turn in which the bot looked for something to do near by (after an empty search, after its goal was reset, or while its searches wait out a block) has `town spots <n> (<ms>), short walk <n> tries (<ms>)`: the spots of a town stay it looked at for a place to stand, and the places it asked for a short walk. The time is that of the whole town routine, also the way to a spot, the next leg of a walk under way and the search for a place to stand idle, which add nothing to the count, so `town spots 0 (80 ms)` is possible.

Every line ends with `ran <ms>, waited <ms>: server log <n> (<ms>), bot log <n> (<ms>), module locks (<ms>), map square lock <n> (<ms>), map squares read <n> (<ms>)`. `ran` is how long the processor worked on the turn, `waited` the rest; `?` means the system gave no count. The parts need not add up to `waited`: they have some processor time in them too, and one can lie inside another (an error line while a square is read, a log write during the town spots).

| Part | What it has |
|---|---|
| `server log` | calls to the server's log or to `BotLogFile`, with the wait for the log's lock. Also calls whose line the log level drops. Not the core's named log files (`Log::out`) |
| `bot log` | lines to files such as `bot_events.csv`, with the wait for their lock. Not the files of the bot action log (off by default) |
| `module locks` | waits for the stored values, the list of bots and the lock of the parallel bot phase |
| `map square lock` | times another thread held a map's navmesh squares |
| `map squares read` | squares (ground, buildings, navmesh) read from disk or looked for there in vain, with the wait for another thread that reads one of the same map |

- `ran` close to the whole turn: the bot computed for that long, the parts before it say where.
- `waited` long and one part long: that is the cause.
- `waited` long and all parts short: something that is not counted. A database answer (the server log has the time of each statement), another lock, memory fetched back from disk, or another program on the PC.

The line covers the bot's decision (`Engine::DoNextAction`). A turn of 100 ms or more in `BOTPERF slow` without a slow turn line had a decision of under 100 ms; the rest went to other parts, for example a jump landing or the reaction pass. Leave the line out of every count while `ActionPickCompare` is on, the compare is part of the turn.

The line itself is written after the measuring: a wait in that write belongs to no turn. Before this version turns of 100 to 150 ms were held to one line a second, so a count of lines can go up by itself; compare turns of 150 ms and more with older logs.

### Jumps shown to players line (`AiPlayerbot.ShowJumpsToPlayers`)

**Default:** `0` (off) · **Restart:** not needed, `.reload config`

A bot's jump, turn in the air and landing used to go through the bot's own session, where the core drops them because a packet a bot makes has no receive time. The server moved the bot, but no player saw it leave the ground. With `1` each of them goes straight to the real players that have the bot in sight, for every kind of jump. The bot itself moves as before.

`JUMPSHOW sent to players: jumps <n> (packets <n>; not sent: noPlayer <n>, teleporting <n>, onTransport <n>, onPath <n>, badPlace <n>) | turns ... | landings ... | run-ups ... | places ... | stops ...` is written every minute while it is on, also when all are 0. It counts where a packet is handed to a real player's connection, so it is the proof that a client got it; `jumps` in the `TRAVELJUMP` line only says that the bot jumped.

- The first number is the moves that at least one player got, `packets` one per player.
- `noPlayer`: no real player has the bot in sight. A test anchor counts as nobody.
- `teleporting`: the bot was being teleported or not in the world. `onTransport`: it was on a ship or zeppelin, where players do not see jumps. `onPath`: a server path was moving it. `badPlace`: coordinates outside the map.
- `turns` are the steps of a turn in the air, up to a few per jump. `run-ups` are the run that starts with a jump; a jump on the spot has none.
- `places` and `stops` are sent between two running jumps and stay 0 without `ShowJumpRunStyle` 1 or 2. Out of a run a jump then has no run-up either.
- A bot that is in the air when the switch goes to 0 lands unseen; its next walk puts it right.
- `landings` includes those after a knockback, so it can be above `jumps`. Well below `jumps` means that players see bots leave the ground and not come down.

A player's client flies a jumping bot along the arc of its speeds until the landing arrives, and then puts it where the landing says. So while this is on, a running jump ends where and when that arc meets the floor, does not start when something stands in the way before that or it would end more than 2 yd below the planned spot, in lava or in slime, and a landing whose turn comes late goes further along the same line, at most 9 yd and only as far as the floor goes on with nothing in between. Jumps on the spot, jumps that hit something and fall, and knockbacks land as before.

`JUMPLAND foot <n> (late p50/p95/max <ms> ms, pull-back p50/p95/max <yd> yd, cut short <n>) | mounted <n> (...) | blocked <n>, plan kept <n>, replaced <n>, far up <n> (at most <yd> yd)` follows the `JUMPSHOW` line every minute, also when all are 0. It counts every such landing, also those no player saw.

- `late`: from the moment the arc met the floor to the landing. `pull-back`: how far the landing moves the bot on the client's screen, flat, calculated from the arc and not measured in a client. The p50 and p95 are the upper edges of steps of 10 ms and 0.10 yd, so 0.10 means below 0.10; 0 only when there was no landing. `max` is exact up to 0.01 yd.
- `cut short`: late, and the way on was not free all the way. These make up the pull-back.
- `blocked`: jumps not started, because a wall or another thing ends them before the client's arc comes down, or because the arc ends in a gap, in lava or slime, or (on a fast mount) a steep way down. `plan kept`: the same for a jump to a chosen spot or on a player's order; it starts and lands as before, and is not in `pull-back`.
- `far up`: running jumps started to a landing more than 4 yards above both their start and the spot they were planned to, and the farthest. No jump rises that far: under a wall set into a hill the core finds no building floor and answers the hill's surface, and the bot would land up there. Only counted, nothing is changed. `TortoiseBots: jump lands far above its plan: <name> map <id> from <x> <y> <z> to <x> <y> <z>, planned <z>, by the <arc|plan>` names such a place, one line a minute at most for all bots together; `arc`: the client's own arc ended there, `plan`: the planned landing itself was lifted. Not looked at: jumps in place, backward or on a ship, a fall after a jump that hits something, and landings `AiPlayerbot.JumpFloorGuard` moved.
- `replaced`: another jump took over in the air (knockback, teleport), or `JumpFloorGuard` moved the landing.

### Running jumps line (`AiPlayerbot.ShowJumpRunStyle`)

**Default:** `0` (as before) · **Restart:** not needed, `.reload config` · **Needs:** `TravelJump`, `ShowJumpsToPlayers` 1, a core with `Movement/spline/HiddenPath.h` (without it the style stays 0)

A player's client plays jumps and landings a little later, by their time stamp. A server path starts at once and throws away what still waits. With style 0 a bot's next path goes out right at its landing, so about half of the landings never play and the run looks choppy.

- `1`: the jump and the landing keep "forward" on, the stop before the jump is not sent, and the next path goes out `ShowJumpPathHoldMs` (150) after the landing.
- `2`: as 1, and between two jumps players get no path, only the bot's place: at each bend, each half yard up or down, and at least every `ShowJumpHeartbeatMs` (500). When the jumps end the path goes out again.

With style 2, `ShowJumpLeadMs` (default 0, try 100, at most 300) sends each running jump that long before it takes off. The client starts the jump pose only for a jump that has to wait there; one that is due at once flies with running legs. In the same moment players get the bot's place with "forward" on (after a landing the landing is that place), then the jump from the spot the bot runs to by then. The server takes off at that time too, so the arc, a turn in the air and the landing count from there. A bend, or the end of the way, before the take-off skips the jump, counted in `cornerSkips`. The time from a mounted landing to the next jump in the `TRAVELJUMP` line is without the lead.

A bot takes a new style at its next jump or landing. A bot in a hidden run when the style, `TravelJump` or `ShowJumpsToPlayers` is switched off gets its path or a stop within a turn.

A player who comes into view during a hidden run gets the bot with its whole path, because the core puts it into the packet for a new object, and the places after that on top of it.

`JUMPRUN style <n> | take-offs <n> (announced <n>, cancelled <n>), landings <n> (run on <n>) | paths held <n> (never sent <n>), hidden <n> (stops <n>, spare <n>), shown again <n> | places <n>, stops <n> (moved back <n>) | paths soon after a landing <n> (<name> <n>, ..., other <n>)` is written every minute once the style was above 0 since the start, also when all are 0. It counts all bots in a burst, also those no player sees.

- `take-offs`: jumps out of the run in style 1 or 2. `announced`: those sent `ShowJumpLeadMs` early. `cancelled`: announced, and ended without a landing (a teleport or a reset); it should be near 0. `landings`: landings of those bursts after which the bot goes on. `run on`: with "forward" on; the rest had too short a way left, or could not move.
- `paths held`: held back after a landing. `never sent`: the next jump came first, or the bot was stopped, attacked or teleported.
- `hidden`: paths of style 2 that players did not get. `stops`: the stops before a jump. `spare`: the straight path that comes with every kept route and used to go out right before it.
- `shown again`: hidden runs that ended with their path sent.
- `places`: places sent in a run. `stops`: stops sent because nothing else had told players that the bot stands, or in place of the core's own stop. `moved back`: the server was more than 0.25 yd further than the bot on the players' screens, so the stop went to the players' spot and the bot with it. The `JUMPSHOW` line has the same two, with what players really got.
- `paths soon after a landing`: paths and stops that went out within `ShowJumpPathHoldMs` of a landing in style 1 or 2, by the name of what sent them. These can still swallow a landing. Without any, the brackets are missing.

### One path per walk line (`AiPlayerbot.ShowOnePathPerWalk`)

**Default:** `0` (off) · **Restart:** not needed, `.reload config` · **Needs:** nothing; it works with the jump settings off

When a bot sets off, the core's point movement sends a path of its own and the checked route goes out right after it. With `1` players get the route only. The server moves the bot the same way in both cases.

`WALKPATH walks <n> | first path hidden <n>, shown after all <n>` is written every minute while the setting is on, also when all are 0. It counts all bots, also those no player sees.

- `walks`: routes started. `first path hidden`: the core's own paths that players did not get; it should be nearly the same number. It is lower when the point movement found no path to send.
- `shown after all`: the core refused the route, so the first path went out again for players to see. It should be 0.

### Hops while waiting line (`AiPlayerbot.LivingWaitJumpShare`)

**Default:** `0` (off) · **Restart:** not needed, `.reload config` · **Needs:** `LivingNearStay` 1, `ShowJumpsToPlayers` 1

A bot that stands at its city spot or idle stand near a player hops on the spot, always with one full turn in the air. `LivingWaitJumpShare` is the share of stops with a hop, rolled once per stop. The first hop comes 1 to 8 seconds after the bot got there. `LivingWaitJumpEverySec` 0 is one hop per stop, else the seconds from one hop to the next.

`IDLEHOP stops <n> (first hops <n>) hops <n> (turn unfinished <n>, cut <n>, landed off <n>) | seen by players: hops <n>, without a turn <n>, landings <n> | not now: notShown <n>, noPlayer <n>, combat <n>, mounted <n>, water <n>, casting <n>, seated <n>, trading <n>, duel <n>, moving <n>, held <n>, refused <n>` is written every minute while the share is above 0, also when all are 0.

- `stops` are arrivals at a spot, with or without a player near, `first hops` the stops whose first hop came in this minute. So `first hops` / `stops` is lower than the share a player sees.
- `seen by players` counts where the packet goes to a real player's connection. `without a turn` should be 0: a player got the hop, but no step of its turn. A test anchor is nobody, so with anchors alone these stay 0 while `hops` goes up.
- `turn unfinished`: the bot landed before the last step of the turn, its own turns came late. `cut`: a knockback or teleport took the hop over. `landed off`: over 1 yard from where it stood, or not facing the same way.
- `not now` counts looks, about one a second per waiting bot at most, not bots. `notShown`: `ShowJumpsToPlayers` is off. `seated`: sits, eats, drinks or sleeps. `held`: dead, rooted, stunned, on a boat or flight. `refused`: the jump code said no, mostly a low ceiling.
- A hop is no `idleJumps` in the `TRAVELJUMP` line. It is one of the `jumps` in the `JUMPSHOW` line.

### Flee searches line (no setting)

`TortoiseBots: flee searches (<s> s, FleeStepCap <0|1>): moved <n>, no spot <n>, <n> turns stopped by the cap in <n> searches (then moved <n>, no spot <n>), headings skipped <n>, <n> ms in all, longest turn <n> ms` is written about every five minutes while bots without a real player search for a place to flee to. A search that the cap stopped counts once, as `moved` or `no spot`, when it ends; one that never ends (the attacker died, or 10 s went by) is only in the stopped searches. `moved` / (`moved` + `no spot`) is how often a search got the bot away. The times leave out the run to a group member.

### Jump searches line (no setting)

`TortoiseBots: jump searches (<s> s, JumpSearchSpots <n>): tries <n>, short walk <n>, no spot <n> (stopped by the limit <n>), walking faster <n>, went <n>, move refused <n>, jump tests <n>, <n> ms in all, longest <n> ms` is written every five minutes, also when no bot searched. A try is one search for a place to jump from towards a target, a master or a battleground spot; a player's jump command and a target out of sight distance or on another map are not counted. `tries` is the sum of the five ends:
- `short walk`: not searched, a walk of 20 yd or less leads there. Always 0 with `JumpSearchSpots` 0.
- `no spot`: nowhere to jump from. `stopped by the limit` are those in which the random spots, the random points or the path tests ran out; with `JumpSearchSpots` 0 that is the old limit of 99 spots or 499 points.
- `walking faster`: a spot was found, but the jump would not save enough.
- `went`: the bot walked to the spot or jumped.
- `move refused`: the jump was worth it, but the walk or the jump did not start.

The times are the walk check and the search, without the move after it. After a `.reload config` the next line covers both values of the setting.

### Elite step away line (no setting)

`TortoiseBots: elite step away (<s> s, EliteAvoidRetrySec <n>): tries <n>, moved <n>, stopped at the limit <n>, all blocked <n>, waits <n>, longest <n> ms` is written every five minutes, also when no bot met an elite. A try is one turn in which a bot looked for a way in at least one direction. `tries` is the sum of the three ends:
- `moved`: the bot stepped away.
- `stopped at the limit`: a direction failed and the turn's time was spent; the next turn goes on with the next direction. Always 0 with `EliteAvoidRetrySec` 0 or `BotTurnDeadlineMs` 0.
- `all blocked`: the last direction failed too. Above 0 the wait begins.

`waits` counts the turns that did not look because of the wait; they are not tries. It is always 0 with `EliteAvoidRetrySec` 0. `longest` is the longest try. After a `.reload config` the next line covers both values of the setting.

### `AiPlayerbot.BlindWalkLineSec`
Seconds between two `walks on saved points` lines. Temporary, log only.
**Default:** `300` · **Values:** `0` (off), or `30` to `3600` · **Restart:** not needed, `.reload config`

Before a bot walks a leg of its trip, the walking map is asked for a way to the leg's end. When there is none, the map leads to a nearer point and the bot walks the saved points after that without it, or it walks the saved points from the first step ("blind").

`TortoiseBots: walks on saved points (<s> s, in brackets with a player close by): sent <n> (<n>): led by the map to the end ..., part of the way, then blind ..., blind from the start ...; left out: road ..., off a road ..., water ..., around a hazard ..., one point ..., refused by the core ...; blind and steep climbs <n> (<n>), highest <yd> yd | dungeons: <the same>`

- `sent` is counted apart from the rest: all the others together make the same number. It holds every walk of the bots' main walk, also short ones whose points come from a fresh path search and not from saved links; most of those are led to the end. So `blind` against `sent` is not the share of the walks on saved links.
- `close by`: within `AiPlayerbot.ReactDistance`.
- `left out`: the road planner's own roads, swimming, ways bent around a hazard, single points, and points the core did not accept (it then walks a way of its own). `off a road`: a walk that goes along such a road and leaves it for the goal. That last piece is fresh from the walking map too, not from saved points, so it is not looked at for climbs. A walk that is blind before it reaches the road counts under `part of the way, then blind` or `blind from the start`, with that first piece only. One case still gets in there: the bot is already behind the road, sets off anew for the goal, and the map does not lead all the way. Nothing marks that walk as part of a road trip.
- `climbs`: walks that rise more than 1.2 yards in one piece, steeper than 50 degrees, on points walked blind.
- The same way counts again each time the bot sets off on it. Long legs that a bot without a player close by skips by teleport are not walks.

`TortoiseBots: worst walk on saved points: <bot>: map <n>[ (dungeon)] from <the bot's place> to <the end of the blind stretch>, <kind>, climb <yd> yd (saved points rise <yd> there) at <its foot>, player <0/1>, links <a>><b> ..., climb on <a>><b>, goal <map> <x> <y> <z>[ <kind>][ <entry>]` comes at most once a minute, only when there was a climb, and passes over the places of the last 16 lines. The numbers are node ids of `ai_playerbot_travelnode`. When the saved points hardly rise there and `climb on` is `-`, no link is to blame: the bot, or the end of the map's way, was below them. `climb on` names only links that are steep there themselves; when the climb is the bot's first step, that can be the last step of the link before, if the bot stands within 5 yards of its point. `links -`: no saved link has these points, they are from a path search; `links busy`: the travel graph was being changed. `goal` is the trip the bot was on when it set off, with the kind of place (`vendor`, `questgiver`, ...) and the creature's entry, below 0 an object's; for `explore` the number is the area's id, for a fishing trip (`gather`) the zone's. It is the end of the whole trip: the walk may lead to a flight master or a lift first. `goal none`: the bot was not on a trip, or had arrived. A bot on a trip that walks for another reason at that moment (a fight, a group) still gets its trip named.

### `AiPlayerbot.CasterMoveStuckLog`
Counts casters, healers and hunters that keep moving in a fight although they could stand and cast. Temporary, log only.
**Default:** `0` (off) · **Values:** `0`, `1` · **Restart:** not needed, `.reload config`

A stuck stretch: the bot is in combat, its current target is alive, hostile or neutral, in spell range and in sight, and in every turn the bot is "moving" by the test that refuses a spell with a cast time. Left out: the flee action and the spread step in dungeons (for 8 seconds at most, or until a newer chase), and bots that are rooted, stunned, feared, charmed, polymorphed or silenced. Other ways out, such as leaving an area spell, count: `lastmove` names them. A bot without mana counts too (the line has its mana), and so does a hunter that backs off from a target too close to shoot (`att_d`).

- `AiPlayerbot.CasterMoveStuckSeconds` (default `5`, `1` to `60`): a stretch counts from this length on.
- `AiPlayerbot.CasterMoveStuckLogEverySeconds` (default `10`, `0` to `3600`): at most one line a bot in this time, `0` = every one. The totals count all.

`TortoiseBots: caster stuck moving: bot=<name> id= class= lvl= secs= turns= yards= spline=<0/1> move= flags=<hex> att_d= mana= lastmove= moveage_ms= walks= lastjump_ms= lastknock_ms= refused= newest= end=` comes when the stretch ends. What the bot did is that of its last stuck turn.
- `turns`: turns seen in it. `yards`: the way between them, in straight pieces.
- `spline` 1: a walk is really running. 0 with `flags` above 0: only the "moving" mark is left. `flags`: the moving marks.
- `move`: the running move: `chase`, `point`, `follow`, `flee`, `confused`, `effect` (a jump or push), `charge`, `distancing`, `idle` (a walk the module started itself, or none) or `other`.
- `att_d`: yards to the target. `mana`: per cent.
- `lastmove`: the action that began the walk. `moveage_ms`: how long the walk had been running. For a chase both are exact, `-` and -1 when the walk began before the setting was switched on or was not begun by the module. Any other walk counts from the first turn of the fight that saw it, and `lastmove` is the newest action of that turn. Both are those of the last stuck turn, not of a walk begun as the stretch ended.
- `walks`: different walks in the stretch; 1 = the same one all the time.
- `lastjump_ms`, `lastknock_ms`: since the last jump and the last knockback, -1 = none seen. Jumps and knockbacks are only seen while the setting is on.
- `refused`: how often a spell with a cast time was refused for moving; one wish can ask several times.
- `newest`: the newest action of the last stuck turn. It is noted before it runs, so it may have been refused.
- `end`: `cast`, `instant-cast`, `stopped`, `target-dead`, `target-gone` (no target, and the old one is not to be found or still lives), `target-changed`, `not-hostile` (friendly), `out-of-range`, `no-sight`, `flee`, `held`, `died`, `combat-over`, `not-ranged` (a druid that changed its form) or `no-turn` (no turn for over 7 seconds, not counting a cast's own time).

`TortoiseBots: caster stuck totals id%4=<0|1|2|3>: last <s> s fights= fightsec= targetsec= fleesec= stucksec= stretches= over10s= casts= instants= cut= deaths= refused= noturn= linesheldback= servercut= restms= restmaxms= walkcut= walkrestms= heldcut= heldrestms= stops= nextcasts= nextcastms= nextlate= heldnextcasts= heldnextcastms= heldnextlate= waitsended=` comes four times every five minutes, for the bots whose id (`id=`) leaves 0, 1, 2 or 3 when divided by 4, also when all are 0. With [`CasterStopsInRange`](combat.md#aiplayerbotcasterstopsinrange) at 2 the bots of lines 0 and 2 have it on, with [`CutCastEndsWait`](combat.md#aiplayerbotcutcastendswait) at 2 those of lines 0 and 1; at 3 it is the other two lines. The first lines after a change of one of the two settings cover both values: leave them out. All numbers are of the bots named above, in combat.
- `targetsec`: the part of `fightsec` with a living target that is not friendly. `stucksec`, `stretches` and `over10s` are counted when a stretch ends.
- `casts`: accepted casts with a cast time or channel. `instants`: the others, also the start of a wand or bow that repeats by itself. `cut`: casts with a cast time that did not go off, for any reason (the bot moved, was hit by an interrupt, its target went away or out of range, the module cancelled it). A channel cut short is not in it: the server sends the bot nothing. The first cast of a fight, begun before the bot was in combat, is not in them.
- `servercut`: the part of `cut` the server broke off ("interrupted") outside the bot's own turn, while the bot stood and could act: an interrupt such as Kick, a target that is gone, or a knockback that hit a standing bot (far from players the bot doesn't fly, it stands on and waits). `restms`: how long the bot's wait for the cast still ran on at those moments, all added up; `restmaxms`: the longest. The wait holds the cast's time and, if longer, the global cooldown. A cancel by a player's order counts here too.
- `nextcasts`, `nextcastms`: from such a cut to the next cast of the bot in the same fight, how many and all added up. An instant counts as a cast, a wand or bow that repeats by itself does not. `heldnextcasts`, `heldnextcastms`: the same for the cuts in `heldcut`. A fight that ends first is not in them. `nextlate`, `heldnextlate`: next casts that came more than 3 seconds after the wait for the broken-off cast would have run out (a walk to the next target, a stretch with the wand); they are in neither of the other two. Compare their share between two groups too: a bot with `CutCastEndsWait` on is free sooner, so fewer of its casts come late.
- `stops`: how often `CasterStopsInRange` stopped a bot, normal arrivals in range too, so not the number of circles it ended. `waitsended`: how often `CutCastEndsWait` ended a wait, also outside a fight, for walking and held bots and for some casts the bot broke off itself; so it can be higher than `servercut`. 0 where the setting is off.
- `walkcut`, `walkrestms`: the same for a bot that was moving, most likely cut by its own walk. `heldcut`, `heldrestms`: for one that was just killed, stunned, feared, confused or silenced and could not have gone on anyway. Neither is in `servercut`.
- `noturn`: fights that were cut in two because the bot had no turn for over 7 seconds, not counting a cast's own time.

### Travel stands line (no setting)

`TortoiseBots: travel stands (<s> s, TravelStandCountSec <n>): stands <n>, over 60 s <n>, longest <n> s, gave up <n>, again <n>` is written every five minutes, also when all are 0. A stand is a bot whose travel moves report success while it stays within 2 yd of one place, toward one goal. Ten seconds without a travel move end it. Trips whose route holds a boat are left out for their whole length, also on the walk to the dock.
- `stands`: stands with at least one counted failure (`TravelStandCountSec` seconds of standing, 5 at 0). A failure on the very first move is the pause before it and does not make a stand.
- `over 60 s`: stands that passed 60 seconds. It is counted when it happens, so one can appear in a later line than its stand.
- `longest`: the longest stand so far, from its first move. A stand that goes on over several lines shows in each.
- `gave up`: stands that ended with the target dropped or a teleport to the goal.
- `again`: stands within 10 yd of the bot's own last give-up, at most 10 minutes after it.

After a `.reload config` the next line covers both values of the setting.

### Travel roads line

`TortoiseBots: travel roads (<s> s, TravelRoads <n>, <n> points): asked <n>, taken <n>, open country cheaper <n>, no road in reach <n>, not its own trip <n>, failed before <n>, no walk to the road <n>, no walk along it <n>, no walk off it <n>, plan time <n>, turn time <n>, left out after turn times <n>; planned road yards <n>, off road <n>, straight <n>; gaps crossed <n>, stretches closed <n>, longest plan in a turn <n> ms, on the pool <n> ms` is written every five minutes, also when all are 0.
- `asked`: plans for trips within `TravelRoadsMinTripYd` and `TravelRoadsMaxTripYd`. Each ends in one of the counts after it. A bot plans a trip more than once, so these are not trips.
- `not its own trip`: the bot is dead, in combat, fleeing or following. A plan without a snapshot of the bot (off the Eastern Kingdoms and Kalimdor, so in dungeons and battlegrounds; on a transport; in flight) takes no road and is not counted at all.
- `failed before`: the same trip came to nothing (no walk, too long once walked, or out of time) less than `TravelRoadsRetrySec` ago.
- `open country cheaper`: by air, or once the walks to and from the road were known.
- With `AvoidHostileTowns` `1` a way refused because of enemy town guards has no count of its own: it is under `open country cheaper`, `no walk to the road`, `no walk along it` or `no walk off it`, and later under `failed before`.
- `plan time`: the plan reached `TravelRoadsPlanMs` or `TravelRoadsPoolPlanMs`; that trip goes without roads.
- `turn time`: the bot's turn was over; it goes on in a later turn. `left out after turn times`: after three turns in a row that were cut short, for whatever reason, a bot gets one with extra time, and a plan in that one goes without roads.
- `planned road yards`, `off road`, `straight`: of the plans taken, added up. Road and off road together against straight is how much longer the way is.
- `gaps crossed`: bridges and other joined breaks in the plans taken. `stretches closed`: pieces of road where the walking map gave no walk, once for each time one was tried.
- `longest plan`: the longest time one plan spent on the road. The whole server waits for one `in a turn` (one by `.bot travelroute` counts there too); for one `on the pool` only its bot waits.

`.bot travelroute` says the same for one trip in a `roads:` line, with the place of each gap.

### Trainer lists line

`TortoiseBots: trainer lists (<s> s): spells kept <n>, made anew <n>, compared <n>, different <n>; trainers kept <n>, made anew <n>, compared <n>, different <n>` is written every five minutes, also when all are 0. Temporary, log only. Each bot keeps the list of spells a trainer can teach it now, and the list of trainers that can, until its level, spells, skills or free professions change. One list per trainer type.
- `kept`: the list was asked for and nothing had changed. `made anew`: something had changed, or the bot had no list yet.
- `compared`: in the first hour of a server run, one kept list in 50 is made anew all the same. `different` must be 0: anything else means a list was kept too long. The trainer list is made from the spell list, so a spell list kept too long can show under `trainers` too, in the same line or a later one: look at `spells` in the earlier lines as well.

### Trips out of time line

`TortoiseBots: trips out of time (<s> s): over a road <n>, arrived <n>; others <n>, arrived <n>` is written every five minutes, also when all are 0. Temporary, log only. A bot has twice the straight running time for a trip, at least 30 seconds, and more while it waits for a group member; then the trip ends and the bot picks another.
- The first count of each half: trips that ended because that time was up. Compare it with `arrived` of the same half, not with the other half: trips over a road are the longer ones.
- `arrived`: the bot reached its goal and begins what it came for. A service counts as reached in its own, wider radius.
- `over a road`: the bot set off on at least one walk that led over a road of `TravelRoads`. A walk bent around a hazard or begun in water does not count as one.
- Left out: trips that end in another way (dropped for something else, failed moves, a destination no longer wanted) and forced trips, which have no time limit. A trip whose target is set again, for example by the unstuck step, starts with new time.

### Ways into deep water line

`TortoiseBots: ways into deep water (<s> s, LiftWalkIntoWater <0/1>): ways from dry ground <n>, over deep water <n>, lifted whole <n>, in part <n>, not <n>; deepest <yd> yd; <us> us a way, longest <us> us` is written every five minutes, also at 0, where it says `would be lifted` instead of `lifted`.
- `ways from dry ground`: walks that begin on dry ground and take the walking map's own way. `over deep water`: of these, the ones with 3 yards of water or more on the first 120 yards. A stretch shorter than about 12 yards can be missed, and a way whose only deep water lies in the last 50 yards before a goal under water is not counted.
- `lifted whole`, `in part`, `not`: how much of the first deep stretch is a clear swim at the surface. `in part` also counts a way whose later points were saved at the surface already, so nothing dives there. A second stretch after a shallow spot is not looked at. The last 50 yards before the move's goal are left alone only when the goal lies 3 yards or more under water.
- `deepest`: the lowest point of those stretches under the surface, before the lift.
- The first line after a change of the setting covers both settings.

### Flight plan lines

`TortoiseBots: flight plans (<s> s, FlightPlanGoalYd <n>): made <n>, boarded <n>, dropped <n> (go <n>, world buff <n>, walk test <n>, new point <n>, other <n>)` is written every five minutes, also when all are 0.
- `made`: trips picked with a flight in them.
- `boarded`: flights taken. A flight made before the line can be boarded in the next one. Flights that a bot took in another way, such as with a party, are not counted.
- `dropped`: flights forgotten because the bot has another goal now. Always 0 with `FlightPlanGoalYd` 0. The brackets say who set that goal: a `go`, a world buff trip, the walk test, `new point` (another place of the same destination) or `other`. With `AiPlayerbot.LivingWorld` 0 the first three are counted as `new point` or `other`.

Flights lost for other reasons, for example a new trip before the bot reached the flight master, are in none of the counts.

`TortoiseBots: flight plan dropped bot=<name> nodes=<from>><to> then=map <id> (<x> <y> <z>) now=map <id> (<x> <y> <z>) yards=<n> by=<who> reason=<text>` is written for each dropped flight. `then` is the goal it was made for, `now` the bot's goal, `yards` the distance between them, -1 on another map. `reason` is what the bot was sent for (`-` = nothing on record). `then=map -1` means that no goal was stored.

### Floor lines

`TortoiseBots: walks on the floor (<s> s, LandWalkFloor <n>): short walks <n>, points <n>, lowered <n>, too far down <n>, over magma <n>, in shallow water <n>, as before <n>; high of stops: main <n> of <n>, main again <n> of <n>, short <n> of <n>, short again <n> of <n>, other <n> of <n>, no floor <n>; under the ground: main points <n> in shallow water, <n> under a floor over water, stops <n> and <n> of <n>` is written every five minutes, also when all are 0.
- `short walks`: checked short walks that began, at either setting. The next six are 0 with `LandWalkFloor` 0.
- `points`: path points looked at. `lowered`: points set lower. `too far down`: points left where they were because the floor below was more than 4 yards down, as on stairs. `over magma`: points kept on the floor over magma. `in shallow water`: points put on the ground because the core's answer, 2 yards under the surface, lay below it; planks of a low dock or bridge over water are included.
- `as before`: walks that went as at `LandWalkFloor` 0 because a point would have sunk into magma.
- `high of stops`: stops on land after which the bot stood .4 yards or more above the floor, and all stops, by the walk before them. `main` is the usual walk, `short` the short checked one. `again`: the bot came to the end of that walk on another path than the walk's own, for example one the core drew anew when the bot's speed changed. `other`: any other movement, and walks stopped on their way.
- `no floor`: stops where the floor below was more than 4 yards down. They are in none of the other counts.
- `under the ground`: the server keeps a bot 2 yards under the surface of any water. In water less deep than that, and on a bridge or dock over water, that is under what the bot should stand on. Counted at any setting, from .3 yards on. `main points`: path points of the usual walk that lie there, in shallow water and under a floor over water. `stops`: bots that came to rest there, the same two cases, of all stops in water less than 2 yards deep or under such a floor; a bot that swims under a low dock counts too. In dungeons points over magma or slime are not counted.

The floor is the module's own lookup, the one that sets the paths; on a dock or bridge over water it is the planks. A stop is looked at in the bot's next turn; one that ends and begins again before that is missed.

`TortoiseBots: path floor lookups (<s> s, PathFloorLookUpYd <yd>): points <n>, searched again <n>, other floor <n>, at most <yd> yd; <us> us per 1000 points; far up (PathFloorMaxUpYd <yd>) <n>, at most <yd> yd, kept down <n>` is written every five minutes, also when all are 0.
- `points`: path points put on the floor, of the main walk and, with `LandWalkFloor` 1, of the short ones.
- `searched again`: points where the core took a floor above the lower start. Always 0 at 2, like the next two.
- `other floor`: points that got another height than the core's. `at most`: the biggest difference. The number is no verdict: it counts a point taken off the planks of an upper floor (right) and also one that sinks because the walking map lies more than about 1.5 yards under the real floor (wrong).
- `far up`: points whose floor was found more than `PathFloorMaxUpYd` above them, at 0 more than 4 yards. It counts path points, not climbs: a place counts again with every path planned over it. `at most`: the farthest. `kept down`: points that kept the walking map's height instead; 0 at 0. With a limit set the rest of `far up` lay in dungeons, where the limit does not hold. A short walk that would sink into magma goes by its old path, but its points are counted.
- `us per 1000 points`: time of the whole step with its stairs and magma rules; compare the two settings in the same place. 0 = no points. The first line after a live change of the setting holds points of both; leave it out.

`TortoiseBots: path point far under its floor: <name> map <id> at <x> <y> <z>, floor <z>, kept down <0|1>, <main|short> walk` names the place of such a `far up` point, one line a minute at most for all bots together, so not every place shows.

The check of a stop (`walks on the floor`, `stop on land`) still asks the core from 2 yards up: under a low upper floor its `over` is below 0, and a bot that stands on such planks is not counted as high. A bot that sank under its real floor gives the same: an `over` clearly below 0 in `stop on land` says only that there is a floor over the bot, so look at that place.

`TortoiseBots: stopped above the floor bot=<name> walk=<main|main again|short|short again|other> over=<yd> at=map <id> (<x> <y> <z>)` names such a bot, once a minute per bot at most.

`TortoiseBots: stop on land bot=<name> walk=<as above> over=<yd> at=map <id> (<x> <y> <z>) path <n> by=<origin> end=(<x> <y> <z>) own path <n> end=(<x> <y> <z>)` is written for every stop on land that a bot's own turn sees, high or not and without a limit, with `AiPlayerbot.LandWalkFloorLines` 1. A path that ends and is replaced before the bot's next turn leaves no line. `path`: the path the bot moved on last, by any movement; `by`: the server's name for what began it, `-` if it has none. `own path`: the last walk the module began; 0 = the server refused its path, or none yet. The module's own walk arrived only if both numbers are the same and `at` lies on `end`: then the module sent that height. The same number with `at` elsewhere: the server ended the walk halfway. Two numbers with `by=StopMoving`: the walk before it was cut short, and `end` is only where the bot stood. Two numbers with another name: the server drew the later path. A change of the setting writes a line too. Temporary: it answers which walk leaves bots above the floor indoors.

`TortoiseBots: stopped under the ground bot=<name> walk=<as above> under=<yd> depth=<yd> at=map <id> (<x> <y> <z>)` names a bot at rest under the ground in water, within the same limit. `depth` is the water over the ground; 0 or less: a floor over water.

### Old fight answer lines (no setting)

`TortoiseBots: old fight answers (<s> s): held <n>, over 10 s <n>, fresh no <n>, no twice <n>, longest <n> s, oldest wrong answer <n> s` is written every five minutes, also when all are 0. It counts bots without a group, outside dungeons, that are below `AiPlayerbot.AlmostFullHealth` and do not travel on because one of three kept answers says yes: attackers, an enemy player near, a target. Every 10 s of such a wait the three are worked out afresh, only for this count.
- `held`: waits that began.
- `over 10 s`: waits that passed 10 seconds. It is counted when it happens, so one can appear in a later line than its wait.
- `fresh no`: waits in which a fresh answer was no at least once: from then on only the old answer held the bot.
- `no twice`: waits with two fresh noes in a row, so the bot was held for about 10 s or more by an answer that is no longer true.
- `longest`: the longest wait so far. `oldest wrong answer`: how old the kept answer was at a fresh no, an hour at most.

`TortoiseBots: old fight answer bot=<name> health=<n>% held=<n>s attackers=<n>s enemies=<n>s target=<n>s fresh=no` is written at the first fresh no of a wait. The last three are the ages of the kept answers that say yes, `-1s` = that one is no or was never asked. A no can also mean that the bot was not allowed to look: with its activity off, attackers, enemy players and targets come back empty. Read the count beside the bots' activity before a fix is chosen from it.

### Travel route lines (no setting)

`TortoiseBots: second path searches (<s> s, KeepPartOverNoPath <n>): searches <n>, no path after a part <n>, part kept <n>` is written every five minutes, also when all are 0.
- `searches`: path steps whose first search, without steep ground, did not get there, so a second one ran.
- `no path after a part`: those where the first had found part of the way, the second failed, and its straight line passed the check for steep climbs. Counted at both settings.
- `part kept`: how many of these kept the part. With `KeepPartOverNoPath` 0 always 0. With 1 it is the number before it less the steps for links of the travel graph that bots work out, which keep the old rule; a search counted while the line is written can shift either by a few, and the first line after a live change mixes both settings.

The steps of a travel plan's second try (`LongSearchNodes`) are left out.

These are path steps, not routes or bots: one bot that tries again and again counts each time, and so do checks that only ask for a path. The line says how often the setting acts, not whether a bot got further. For that compare the `TravelMoveFailed` rows, the rescues and teleports of stuck bots and, for the cost, the turn times (`BOTPERF moveLegs` covers short moves only).

`TortoiseBots: direct ways of travel plans (<s> s, LongSearchNodes <n>): <n>, ended short in the turn <n> (travel moves <n>), on the pool <n> (300 yd or more <n>), second tries <n>, won <n>, out of time <n>, second tries ms total <ms> longest <ms>, both tries longest <ms>, LongSearchAreas <n>, tries by area <list>, left out by area <list>` is written every five minutes, also when all are 0.
- The first number: travel plans to a goal less than 3,000 yards away on maps 0 and 1. Each asks the walking map for the direct way first.
- `ended short`: the direct way did not end within `SpellDistance` yards of the goal and less than 2 yards from its height, for plans made in the bot's turn and for plans on the think pool. In the first brackets those of travel moves that had to be planned in the turn; the rest of the turn's are such as fights, following, fishing and commands. The walks of a walk test are travel moves too: while one runs, the line and the two sums below describe its trips more than normal play. In the second brackets, of turn and pool together, those with a goal 300 yards or more away. Counted at both settings. Many are goals that cannot be walked to at all, or trips that then go over the travel graph.
- `second tries`, `won`: ways that ended short on the pool and were tried again (`LongSearchNodes`, or the entry in `LongSearchAreas`, above 2048), and how many then arrived. A plan can still be thrown away before the bot walks it (`BOTTHINK movePlan`), and counts again when it is made anew.
- `out of time`: stopped by `LongSearchMaxMs`, or not begun because the first try alone took that long (then not in `second tries`).
- `LongSearchAreas`: how many entries the setting has. With 0 no area is looked up and both lists stay `-`. The line that spans a change mixes both settings; judge from the second one after it.
- `tries by area`: the second tries by the zone of the start, as `<zone> x<n>`, or `<zone>><zone of the goal> x<n>` when the goal lies in another. A subzone counts as its zone; 0 = not known. All are shown. With `LongSearchNodes` 0 and only `28:4096` anything but `28` is a fault, and so is a sum that differs from `second tries`. The zones are those the setting itself went by, so the line cannot show that a place was taken for the wrong zone; compare with the places of the trips for that.
- `left out by area`: ways that ended short on the pool and got no second try because of an entry or a world-wide `LongSearchNodes` of 0, written the same way. The 20 most frequent, then `<n> more x<ways>`.
- The times: the second tries alone, together and the longest; then the longest first and second try together. They run on the think threads, so they are not world time. Time per second try = total / second tries.
- Think time a second try would cost, seen with the second try off everywhere: `on the pool` / seconds x the time per second try, which only a run with the setting on can give.
- Share that got no full second try, with `LongSearchNodes` on and no `LongSearchAreas`: (`out of time` + `travel moves`) / (`travel moves` + `on the pool`). With entries, first take the sum of `left out by area` from `on the pool`; `travel moves` still holds all zones. With `LongSearchNodes` 0 and no entry above 2048 `out of time` is always 0.
- If the core cannot set up the larger search, it says so once per map and size (`GetLongNavMeshQuery: Failed to initialize`), and the second tries run with the usual one.
- The first line after a change of the setting covers both settings.

`TortoiseBots: travel routes (<s> s, TravelTriggerCheck <n>): plans <n>, over a stub link <n>, bots <n>, top <from>-<to> x<n> ..., over a trigger on the bot's map it may not use <n>, refused by the check <n>` is written every five minutes, also when all are 0. It counts the route plans of travel moves; a kept route, a plan that is still running and one that ran out of time are not plans.
- `over a stub link`: plans over at least one walk link whose stored path ends more than 20 yd short of its node. `bots`: how many bots made them. `top`: the five links most often used, by node id (`ai_playerbot_travelnode`), or `-`; 0 is a node that is not in the database.
- `over a trigger ...`: plans whose finished path leads over a teleport trigger on the bot's own map whose condition the bot does not meet. Should be 0 with `TravelTriggerCheck` 1; a plan that was running during the `.reload config` can still count.
- `refused by the check`: plans whose search met such a trigger. With `TravelTriggerCheck` 1 it was left out of the route; with `0` this says how many plans the setting would touch.

`TortoiseBots: travel replan <bot>: target <x y z>, plan <n>, from node <id name>, last from <id>, at <x y z>, route left <yd>, why <reason>` is written at the third or later plan for the same target (bots of a walk test, with `AiPlayerbot.LivingWorld` on: the second), at most once a minute per bot. `from node` is the first node of the new route, `last from` that of the plan before. `0 -` is a plan without a route over the nodes; a name after 0 is a node that is not in the database. `route left` is the length of the route the bot holds after the move, plus the straight line from its end to the target when it ends short; -1 when it holds none on its map. `why` says why the bot asked for this plan: `no route held` (the route was dropped, used up, emptied by a swim that took over, or the plan before found none), or the first of these that fits a route ending well short of the target: `no entry` (nothing remembered about it), `destination` (another goal or map), `expired` (planned 8 s ago or more), `moved` (over 30 yd from where it was planned), `consumed` (at most one point left), `route swap` (its end is no longer the one planned). A route that ends within a tenth of the way left from the target is kept at any age and never asks. When the new route ends no nearer to the target than the held one, the bot keeps the held one; `route left` is then its length. Ten minutes without a plan start the count again.

`TortoiseBots: moves at a long step of their route (<s> s, GapCutMinLegYd <yd>): cut <n>, of them under 3 yd long <n>, gone over <n>, begun at the step <n>` is written every five minutes, also when all are 0. It counts ordinary moves that meet a step of over about 11 yards behind their first point.
- `cut`: the move ended before the step. `of them under 3 yd long`: the step came within 3 yards along the route from the move's first point, whatever the setting (the bot itself may stand farther away); with `GapCutMinLegYd` 0 this is what 3 would change, besides the moves `begun at the step`. With 3 or more it is always 0, which says nothing about bots that go to and fro: only walks over the same way show that.
- `gone over`: the move went on because of the setting; 0 with the setting at 0. One move counts once for each step it goes over, and again in `cut` when a later step ends it. An enemy or hazard further on can still end it.
- `begun at the step`: the bot was on the long step already, and the move started there and not at a nearer point just before it; 0 with the setting at 0. Such a move is in none of the other numbers for that step, so `gone over` at 3 is less than `under 3 yd long` at 0.
- The first line after a change of the setting covers both settings.

`TortoiseBots: routes with a bad join (<s> s, RouteKeepOnBadJoin <n>): dropped, no path to a far join <n>, no path to the nearest point <n>, out of reach <n>, kept, far join <n>, nearest point <n>, with the bot beside its route <n>` is written every five minutes, also when all are 0. It counts moves of bots that couldn't get to the point where they wanted to go on with their route.
- `no path to a far join`: another point of the route was nearer to the bot than that one, and no path led there. With `RouteKeepOnBadJoin` `1` only those where the route could not be taken up at the bot either.
- `no path to the nearest point`: there was no nearer one. `out of reach`: no point of the route lay on the bot's map within `AiPlayerbot.ReactDistance`. The setting does not change the last one; of the others, `1` keeps those with the bot beside its route, but not behind a wall without a path, not beyond `RouteKeepMaxYd`, and not when the move would have only the point without a path left.
- `kept`: there was no path to the join point, and the bot went on from where it was on the route; 0 with the setting at 0. `far join` and `nearest point` are the two cases above; in both the bot saw the place where it took the route up, or had a path to it. `with the bot beside its route`: it was within `AiPlayerbot.TooCloseDistance` of a point of its route or of the line between two, dropped or kept. At 0 this is the most that 1 would keep without a path to a point farther off: not where a wall lies between the bot and its route and no path leads round it, not where `RouteKeepMaxYd` is exceeded, and not where the point without a path is the end of the stretch the bot is on and the move would end there.
- With `1` the dropped routes and the failed moves go down by themselves, for a kept route is no failure. That says nothing about bots that go to and fro: only walks over the same way, arrivals and the trips out of time show that.
- The first line after a change of the setting covers both settings.

`TortoiseBots: places of routes with a bad join (<s> s, RouteKeepOnBadJoin <n>): <n> places, beyond the limit <n>, top map <id> <x y z> x<n> (dropped far <n>, kept far <n>, kept nearest <n>), ...` is written every hour, and when the setting changes for the time before. A place is a square of 60 yards, shown by the first bot there; the five with the most cases are named, kept routes included. `dropped far`: dropped, no path to a far join; `kept far`, `kept nearest`: the bot went on with its route; the rest had no path to the nearest point or were out of reach. `beyond the limit` are cases at places that no longer fitted in the list of 2,000.

`TortoiseBots: bad join <bot>: at map <id> <x y z>, <case>, join <x y z>, straight <yd>, along the route <yd>, the point it is at <yd>, <result>` is written at most once a minute per bot, and once more for far joins, so that another case can't hide them. `straight` is the way from the bot to the join point, `along the route` from the point of the route the bot is at to it, without portals, ships and flights, `the point it is at` from the bot to that point of its route: the last one within `AiPlayerbot.TooCloseDistance`, else the nearer end of the stretch between two points it is on, else the nearest. A route out of reach has no join point (`0 0 0`); -1 is not known. The result is `dropped`, `on a step, kept` (the bot was beside its route and saw the place where it took it up, at a point or between two) or `by a path of <yd> yd, kept` (a path search led there; its length shows a long way round).

`TortoiseBots: travel trigger <bot>: trigger <id>, condition <n> not met, teleported` (or `closed for 30 min`) is written when the server refuses a bot at a teleport trigger whose condition it does not meet. `teleported` only occurs with `TravelTriggerCheck` 0.

In a `TravelMoveFailed` row a refused special step has its own name: `special-hearth-` or `special-spell-` with the reason (`no-stone`, `cooldown`, `flying`, `not-useful`, `no-reagent`, `cast`), `special-flight`, `special-portal`, `special-boat`, `special-trigger-teleport`, `special-no-route` (no way was found at all) or `special-other`. `special-trigger-armed` is no failure: the bot stands at the trigger and uses it on its next turn.

The same field names what the move did when no reason was given. Before, these rows said `none`:
- Refused: `other-map` (a walk step on another map), `walk-blocked` (on a transport, in the water, flying, dead or held), `walk-near` (the point is too close to walk to), `swim-clipped` and `swim-too-long` (the swim hand-off: an enemy, hazard or pack on the line, or a line too long to check for magma), `plan-deadline` and `plan-pending` (no route yet: out of time, or still with the think pool), `far-teleport-refused` (the teleport that stands in for a walk nobody sees was refused, or put off to the bot's next serial turn), `place-unstick` (no way, so the bot was put beside its master).
- Sent, but the bot did not get on: `stood-map` (the walking map's way to the end of the leg), `stood-map-part` (that way, then saved points), `stood-road` (already on the road; a bot still led to its start has `stood-map-part`, or `stood-saved` when that failed), `stood-saved` (saved points: the walking map had no way, or one that was too long or ended short), `stood-water` (saved points of a swimmer), `stood-hazard` (bent round a hazard), `stood-point` (one point), `stood-refused` (the core refused the path), `stood-swim` (the core's own swim), `stood-special` (a portal, trigger, flight, boat or spell step), `stood-far-teleport` (a teleport in place of a walk nobody sees), `stood-fly`, `stood-teleport` and `stood-transport` (waits). It names the last move only; the moves before it may have been others.
- Hardly ever in a row, because such a move is not counted as failed or ends earlier: `plan-pending`, `plan-deadline`, `walk-near`, `stood-fly`, `stood-teleport`, `stood-transport`. None of these in the log does not mean that it never happens.
- `none` is left for a case without a name.

`TortoiseBots: swim rescue declined bot=<name> at=map <n> (<x> <y> <z>) to=map <n> (<x> <y> <z>) why=<reason> core=<reason>` is written when a bot that swims on one spot for 8 seconds gets no help, at most once a minute for each bot. It needs `TortoiseBots.LogLevel` 2, the default.
- `why`: `no-dry-spot` (no dry point of its route or shore within 30 yards), `tries-used-up` (three rescues to the same goal), `excluded` (a real player's character, a transport, a flight), `clipped`, `too-long-to-check`, `slime`, `magma` (the line was found and then refused), `core-path-empty` (not expected), or why it cannot swim up and out: `not-swimmable-here`, `end-in-water`, `end-without-ground`, `end-too-far`, `end-off-the-surface`, `line-blocked`.
- `core`: why the core's straight swim line did not do either: `no-straight-line`, `end-not-in-water`, `model-on-the-line`, `line-too-long`. `-` when it was not asked.
- No line, because such a swimmer is not looked at: one that follows a group and holds before a pack, one in a fight or casting, one whose route has fewer than two points, and one whose moves come more than 2 seconds after the last one's wait ended (a bot with turns far apart). So no line does not mean no stuck swimmer.

### PvP starts line (no setting)

`TortoiseBots: pvp starts grindPlayers=<n> guardsNear=<n> hunters=<n> huntersBack=<n> huntersGrave=<n> huntersGuard=<n> skipPlayers=<0/1> guardsYd=<n>` is written every minute, also when all are 0.
- `grindPlayers`: players and players' pets the search for a mob passed over because of `AiPlayerbot.GrindSkipPlayers`. It counts looks, not players: a bot that stands near one counts it again at each search. Always 0 while the setting is 0.
- `guardsNear`: enemy players a bot with the seek role left alone because of `AiPlayerbot.PvpKeepFromGuardsYd`. Looks too, not players. Always 0 while the setting is 0.
- `hunters`: fights that bots with the seek role began themselves. `huntersBack`: fights they took up because the other one (or its pet) already attacked them or had hurt them in the last 10 seconds.
- `huntersGrave`: those of `hunters` where either of the two stood within 80 yards of a spirit healer's graveyard. The seekers' rules refuse these, so anything but 0 means that a start went round them.
- `huntersGuard`: those of `hunters` where either of the two stood within `AiPlayerbot.PvpKeepFromGuardsYd` of a neutral guard's post, or within 80 yards while the setting is 0. With the setting on, anything but 0 means that a start went round the rule.
- `skipPlayers`, `guardsYd`: the settings.

Mob-killing orders on players are not in this line: they are `AttackAnythingAction` rows with entry 0 in `bot_events.csv`.

### PvP roll lines (while `AiPlayerbot.WorldPvpOddsSameLevel` is 0 or more)

`TortoiseBots: pvp roll bot=<name> botLevel=<n> target=<name> targetLevel=<n> real=<0/1> gap=<n> odds=<n> yes=<0/1> why=<own|assist>` is written each time a seeking bot decides whether to attack someone it could attack now, once per meeting. A kill between the two ends the meeting (`WorldPvpKill` and `WorldPvpDeath` rows in `bot_events.csv`), so a new roll can follow it.
- `real`: 1 when the target is a real player, 0 for a bot.
- `gap`: the target's level minus the bot's. `odds`: the percent chance used.
- `why`: `assist` when a friend's fight brought the bot to the target, else `own`.

No line is written when the chance is 0, for a duel opponent (a duel is no meeting), when the bot fights back, or when a running chase (60 seconds at most) goes on without an answer. That last one keeps a yes for the meeting: a bot that only fought back can go on attacking the same player without a roll.

`TortoiseBots: pvp minute rolls=<n> yes=<n> engaged=<n> dropped=<n> sameLevel=<n> perLevel=<n> floor=<n> keepMin=<n>` follows every minute, also when all are 0.
- `engaged`: fights seeking bots began, or took up when attacked. It can be above `yes`, because one yes covers every fight of a meeting.
- `dropped`: answers forgotten too early because the bot met more than 16 targets. Such a target can be rolled again within the meeting.

### Director donor line (no setting)

With `LivingWorld = 1` the director's minute line is followed by one line for each player and zone that wanted more bots nearby:

`TortoiseBots: director donors player=<guid> zone=<id> anchor=<0/1> passes=<n> noBudget=<n> checked=<n> offworld=<n> ... ok=<n>`

Every pool bot counts once per pass, at the first check it fails, so the counts add up to `checked`. They are summed over the minute's `passes`; `noBudget` counts passes with no move to spend, in which no bot was looked at. `anchor=1` is the test anchor, not a player.

| Count | The bot |
|---|---|
| `offworld`, `enroute` | is not in the world; is already on a director trip |
| `parked` | is on paper (`LivingFarLod`): it can't be steered, but it can be woken |
| `state` | is dead, in combat, on a taxi, teleporting or grouped |
| `map` | is on another map or in an instance |
| `lease` | is hired, pinned, leased or held by a run |
| `routine`, `target` | has no travel strategy or is in downtime; has no travel target, or one it must keep |
| `taken`, `band` | was given to another player this pass; is already near a player |
| `capital`, `closed`, `enemy`, `level`, `unknown` | does not fit the player's zone (`unknown`: the zone has no travel node or no known level) |
| `guards` | fits, but guards close every goal near the player to its side, or every straight way there (`LivingNearGuardYd`) |
| `far` | is farther than `LivingNearPullMaxYd` |
| `side` | fits, but the next toss (`LivingNearNeutralSplit`) or the town wants the other side, or parked ones of that side are asked first. Where none of them could land, it may come from the next pass on |
| `enough`, `budget` | fits, but nearer bots covered the shortage, or the pass had no moves left |
| `noGoal`, `steerNull` | was picked, but there was no travel node on the map, or it could not be steered |
| `ok` | was steered |

With `AiPlayerbot.LivingNearGuardYd` above 0, or where `AiPlayerbot.LivingNearNeutralSplit` holds, the line ends with ` refusedA=level:<n>,home:<n>,danger:<n>,closed:<n>,guards:<n>,spot:<n> refusedH=...`: the Alliance and the Horde bots, walking and parked, that were passed over for this place, by reason. Summed over the passes like the rest, so one bot can count in every pass; `0` means none was. Only bots that were asked count: the search ends when the place is full or the pass has no moves left. Elsewhere the two fields are left out.

| Reason | The bot |
|---|---|
| `level`, `home` | has not the zone's level; is in the other side's home zone there |
| `danger` | would land where the mobs are too strong for it (`LivingNearDangerLevels`), or one elite is (`LivingNearEliteReach`); without that check it had a spot. A town that `LivingEmptyTown` serves counts this as `spot` |
| `closed` | the zone takes no bots, or is not known |
| `guards` | `guards` in the table above; parked: guards leave its side no goal, or no normal landing spot and no other way in was found |
| `spot` | parked: there was no landing spot for it, for another reason |

`TortoiseBots: run switch AiPlayerbot.LivingNearGuardYd: <yd> (...) nodes=<n> closedA=<n> closedH=<n> links=<n> linksClosedA=<n> linksClosedH=<n> ms=<n>` comes once after a server start, when the travel nodes are listed, and on every change: the travel nodes and the points of `LivingSpotExtra` found so far, how many of them are closed to the Alliance and to the Horde, the same for the walk links between them (a link is closed when its way passes a post, looked at every 32 yd), and the time it took. With 0 the closed counts are 0.

### Flashlight lines (`LivingFarLod = 1`)

Free pool bots with no player within 600 yd leave the world and stand on paper at an inn, a flight master or a graveyard. They keep their session and are woken when a player is short of bots nearby or something claims them. The test anchor counts as a player here.

`LivingFarRepark = 1` (default 0) stops a travel target from keeping a far bot awake: it is dropped when the bot is parked. Only the owner of an override (`hold`), a target search still running and the `always` class can keep it then. A farm or buy guild order given to a parked bot wakes it. A craft or enchant order is refused, as for an offline bot, and a parked bot is not picked for sub-orders (also with `LivingFarRepark = 0`).

`LivingFarGuildAwake = 1` (default 0, works with `LivingFarRepark` 0 or 1) keeps the bots of a guild awake, and wakes the parked ones, while a real player of that guild is online or the guild has an unfinished guild order. Orders and sub-orders then reach every member. The members wake at most `LivingFarWakesPerTick` a tick (default 1, and never more than 2 of them), so an order in the first seconds after a login can still be refused.

Once a minute, after the director's lines:

`TortoiseBots: flash lit=<n> parked=<n> parks=<n> wakes=<n> wakeMs=<sum> wakeMaxMs=<n> heldMaxSec=<n> noSpot=<n> noGoal=<n> donors=<n> noPaper=<n> refused=<n> orphans=<n> dropped=<n> bounce=<n> bounceMoved=<n> scanned=<n> passParks=<n> awake=near:<n>,always:<n>,enRoute:<n>,dead:<n>,combat:<n>,group:<n>,bg:<n>,owned:<n>,lease:<n>,hold:<n>,busy:<n>,preparing:<n>,forced:<n>,order:<n>,routine:<n>,stale:<n>,other:<n> always=guild:<n>,friend:<n>,order:<n> woken=<n> wokenHeld=director:<n>,go:<n>,enRoute:<n> stay=<n> nearRefused=seen:<n>,taxi:<n>,stacked:<n>,cap:<n> sightMaxMs=<n> eliteRefused=<n> closedTaken=<n> closedEarly=<n> eliteDropped=<n> nearMiss=<n>`

| Count | Meaning |
|---|---|
| `lit`, `parked` | pool bots with their normal life, and on paper, right now |
| `parks`, `wakes` | parked and woken this minute (at most 2 and `LivingFarWakesPerTick`, default 1, a tick) |
| `wakeMs`, `wakeMaxMs` | world-thread time of the minute's wakes, and of the slowest one |
| `heldMaxSec` | how long the longest-parked bot has been on paper |
| `noSpot`, `noGoal` | wakes given up: no hidden spot fits the bot (also a parked bot that the planner refused for that, again in every pass, but not those in `eliteDropped`); no travel node within `LivingNearRadiusYd` of the player |
| `donors` | parked bots offered in the last pass that looked for some |
| `noPaper`, `refused` | parks given up: no paper spot fits the bot; the lease or the teleport was refused |
| `orphans` | bots found in the world with a parked lease and no mark (should stay 0) |
| `dropped` | packets thrown away because their bot was on paper |
| `bounce` | bots parked this minute that a wake had brought back less than 5 minutes before |
| `bounceMoved` | how many of those no longer have a player or the test anchor within 400 yd of where the one nearest to their wake spot stood then: the player went away, not the bot. `bounce` counts them too |
| `scanned`, `passParks` | the last complete pass of the park scan over the pool (not a sum over the minute; 0 until one is complete): bots it looked at that were not on paper, and how many of them it parked |
| `awake` | why the rest of that pass stayed awake, one reason a bot, so `passParks` and the reasons add up to `scanned` |
| `always` | the pass's `awake=always` bots by kind, and only the far ones: such a bot with a player within 600 yd counts as `near`. `order` has an unfinished guild order on record (only with `LivingFarRepark = 1`). `guild` is in a guild with a real player online or an unfinished guild order (only with `LivingFarGuildAwake = 1`), and comes before `order`. `friend` is not in use yet and stays 0 |
| `woken` | bots awake right now that a wake brought back (any `how`) and that have not parked since |
| `wokenHeld` | how many of those still have a director record, a `go` record, or a director trip under way |
| `stay` | bots on a near stay right now (`LivingNearStay`, below) |
| `nearRefused` | landing spots nearer than `LivingHiddenYd` left out this minute (`LivingNearSightYd`): `seen` someone could see the bot there, `taxi` a viewer near it is on a taxi or a transport, `stacked` a bot landed there in the last 60 seconds or someone stands within 5 yd, `cap` the 400 sight lines of that landing were used up. A spot counts again at every landing that looks at it. All 0 with the switch off |
| `sightMaxMs` | the longest sight check of one landing this minute, 0.0 if there was none |
| `eliteRefused` | landing spots that only `LivingNearEliteReach` refused, in all wakes for a player this minute; one wake can add several, and a wake that was never planned adds none |
| `closedTaken`, `closedEarly` | landings near a player at a spot that `LivingNearSpotRecord` closed, and those of them while an open or slow travel node at least `LivingHiddenYd` from every player was free; with the setting at 2 `closedEarly` must be 0 |
| `eliteDropped` | wakes given up without a search: only `LivingNearEliteReach` closed the town to the bot, and one of its side had just found no other way in there. They were planned before that |
| `nearMiss` | wakes for a player that looked for a landing spot and found none. With `eliteDropped` all such wakes that brought nobody for want of a place; `noSpot` is no measure of that, because it has the planner's refusals too |

The `awake` reasons, in the order they are tried. `near` is first, so all the others are far bots. With `LivingFarRepark = 1` the reasons `preparing`, `forced`, `order`, `routine` and `stale` no longer hold a bot: one counted there has such a target but was not parked for another cause (see `noPaper` and `refused`), so they should be close to 0:

| Reason | The bot |
|---|---|
| `near` | has a player or the test anchor within 600 yd |
| `always` | is meant to stay awake wherever it is (see `always` above) |
| `enRoute` | is on its way to a zone or a player for the director |
| `dead`, `combat` | is dead; is fighting |
| `group` | is in a group or invited to one |
| `bg` | is in an instance or a battleground, or queued for one |
| `owned` | has a master, belongs to a player or is hired |
| `lease` | is pinned, leased to another activity or kept by a dungeon run |
| `hold` | has a director, walk test, command or downtime record, or a `go` record with `LivingFarRepark = 0` |
| `busy` | cannot be parked now, whatever its travel target says: on a flight, a boat or a teleport, in downtime without a record, no travel strategy, or asked to go home as a lowbie |
| `preparing` | is in the middle of a travel search (only counted with `LivingFarRepark = 1`; the search is dropped when the bot parks) |
| `forced` | has a forced travel target and no record |
| `order` | travels for a guild order or a guild meeting (with `LivingFarRepark = 1` a bot with an unfinished order is `always` instead, so this is a leftover or a meeting) |
| `routine`, `stale` | has any other travel condition, on an active target; on one that is no longer active |
| `other` | anything else: no travel target, no paper spot or park refused |

A quiet walk test (`AiPlayerbot.TravelWalkTestQuiet` 1): `TRAVELWALKTEST quiet=1 asked=<n> walking=<n> waiting=<n> parkedLent=<n> crowdAwake=<n> wakes=<n> missed=<n> owed=<n> at=start|minute|end|after|back`. `asked` is the number of bots at once of the start, `walking` how many walk now or are on their way to the start, `waiting` how many walks have not started, later legs of a chain included: `walking` below `asked` means missing bots only while walks wait (and no `perzone=` holds them back). `parkedLent` counts walks begun with a bot that was parked, `wakes` the bots woken for that, `missed` those picked that could not walk. `crowdAwake` is the bots in the world that neither walk nor are owed: compare `at=start` with the `at=after` lines, one a minute for ten minutes after the end, to see the crowd come back. `waiting` is 0 in them, and the start of another run ends them. `owed` is walkers still to be given back. They are held by the walk test, except one that was out of the world for ten minutes: a line `TRAVELWALKTEST owed ... no longer held` names it; `at=back` is the moment none is left. While such a run goes on the lines of the test anchors below stop, and the lent bots count in `wakes` and `parks` of the flash line too.

Each test anchor, once a minute: `TortoiseBots: test anchor minute name=<name> at=city|town near=<n> wakes=<n> parks=<n> bounce=<n> bounceMoved=<n> lit=<n> noBudget=<n> starved=<n> walkIn=<n> leftAgain=<n> failedWalk=<n> otherAwake=<n> doBank=<n> doAuction=<n> doMail=<n> doTrainer=<n> doInn=<n> doQuest=<n> doOther=<n> doNone=<n> viaNormal=<n> viaWide=<n> viaNear=<n> viaAir=<n> viaNone=<n>`. `near` is the awake bots around it, `-` if they were not counted. `wakes`, `parks`, `bounce` and `bounceMoved` are this anchor's share of the flash line above. `noBudget` counts refill passes where bots were missing here and there were no moves left to spend at all. `starved` counts passes that did have moves, but used them all with bots still missing here, and at least one of them went to another player or anchor. A pass where this anchor got every move is in neither. `viaNormal`, `viaWide`, `viaNear` and `viaAir` count the wakes for this anchor by the `via=` of their `flash wake` line (below); a gryphon that failed is not in `viaAir`. `viaNone` counts the times no spot was found: each wake that found none and, with `LivingEmptyTown` 1, each director pass where a town without a normal spot had nothing for a bot, once a pass for Alliance and once for Horde. A pass that has planned its one gryphon counts there too when more bots of that side ask. All five are 0 when nothing happened.

`lit` is the bots woken for this anchor, at either of its two places, that are still awake. Those of them outside `LivingNearRadiusYd` when the line is written are split up: `walkIn` is on its way, `failedWalk` did not get there (died, lost or over the time limit), `leftAgain` got there and went off again, `otherAwake` is none of the three. The `do` counts cover every bot within the radius, woken for this anchor or not, by its goal or city spot: bank, auctioneer, mailbox, trainer, inn, quest, anything else, or none. The `near` count can be one director pass older, so the `do` counts need not add up to it. All of these print 0 when there is nothing to count.

The population director's minute line ends its own counts with ` near=<guidLow>:<n>/<min>-<max>,... steerNear=<n> nearA=<guidLow>:<n>,... nearH=<guidLow>:<n>,...`: for each real player and test anchor (each anchor has a number of its own, the first one 0) the bots within `LivingNearRadiusYd` at the last pass and the band it had there. The band is `LivingNearMin`-`LivingNearMax`, times the multiplier of the town when `LivingNearTowns` is filled, or, when it is empty, in a capital `LivingNearCityMin`-`LivingNearCityMax` when that is on. `nearA` and `nearH` are the same bots by side, Alliance and Horde. `near=-`, `nearA=-` and `nearH=-` mean no player and no anchor.

The same line ends with ` toss=<guidLow>:<A>/<H>/<other>,... tossLost=<guidLow>:<A>/<H>,...`, what became of the tosses of `LivingNearNeutralSplit` since the last line. `toss`: those used up, because a bot walks to the player or has landed for him, that said Alliance and Horde, and how many of these two together a bot of the other side filled, because none of the wanted one could come. `tossLost`: those thrown away because a parked bot was tried for them and did not come: it found no place to land, or it landed and could not be sent on to the player. A player or anchor without one is left out; `-` means there was none at all, as always while the setting is 0. A toss that waits (no moves left, no room at the landing spot) is not in either count yet.

These numbers are read again about every 10 seconds. Each has a line of its own, printed at the director's first pass and on every change, with the values in use after the limits in the conf file:

- `TortoiseBots: run switch AiPlayerbot.LivingNearMin/Max: 12-15 (bots near a player; ...)`
- `TortoiseBots: run switch AiPlayerbot.LivingMovesPerSecond: 1.00 (bots a second the director may send or wake, for all players together)`
- `TortoiseBots: run switch AiPlayerbot.LivingFarWakesPerTick: 1 (parked bots woken in one tick at most)`
- `TortoiseBots: run switch AiPlayerbot.LivingNearStaySpotBots/MinSec/MaxSec: 3 bots at one city spot at most, 120-240 s at each`, and `; LivingNearStay is 0, so it does nothing` when that is off.
- `TortoiseBots: run switch AiPlayerbot.LivingVisit*Sec/LivingSpotHold/LivingObjectStandYd: auction=0-0 bank=0-0 mail=0-0 vendor=0-0 trainer=0-0 inn=0-0 other=0-0 hold=0 holdMaxSec=180 objectStandYd=0.0 idleShare=0.00 idleSec=15-60 halfOnly=0 (seconds at a town place, 0-0: as before; halfOnly=1: even character ids only)`: at the start and on every change of one of them. `other` is `LivingVisitMinSec`/`MaxSec`, `halfOnly` is `LivingVisitHalfOnly`.
- `TortoiseBots: run switch AiPlayerbot.LivingAirArrive: 0 pct=25 startYd=1500 gapSec=60 hubYd=300 hubs=all`: the first number is the switch, then `LivingAirPct`, `StartYd`, `GapSec`, `HubYd` and `Hubs`. `hubs=none (no number in the list)` means text without a taxi node number, so no flight master is used.

`TortoiseBots: near stay settings read again slowly us=<n>` is one of those reads, of these and the other near stay settings together, that took more than 5 ms (`us` is microseconds, all in one tick). No line: every read was quicker. The first read after a start counts too.

`TortoiseBots: run switch AiPlayerbot.LivingNearCityMin/Max/Zones: <text>` is printed at the director's first pass and again when one of the three, or the band elsewhere, changes. Off: `0 (off: a player in a capital gets 12-15 bots like anywhere else)`. On: `100-110 in zone 1519 (bots near a player there; 12-15 elsewhere)`, with `in every capital` when the list is empty and `in no capital` when nothing in it is a capital's zone id. Entries left out stand at the end: `; not a capital's zone id, left out: <entries>`.

`TortoiseBots: run switch AiPlayerbot.LivingNearTowns: <text>` is printed at the director's first pass and when anything in it changes. Empty: `0 towns (empty: LivingNearCityMin/Max/Zones decide)`. Filled, several lines, each with that start: `<n> towns, <n> left out (...)`, which also says when the old city settings are set but not read; then ten towns a line, `towns: <name> = <id> <the server's own name for it>[ + <id> <name>...] x<multiplier> <A|H|N>; ...` (`N`: both sides), to check the ids by eye; then one line for each bad entry, `left out: <entry> (<why>)`. While it is filled the `LivingNearCityMin/Max/Zones` line is not printed.

- `TortoiseBots: run switch AiPlayerbot.LivingNearTownHoldYd: 200 (...)`
- `TortoiseBots: run switch AiPlayerbot.LivingNearTownAnchors: Stormwind,BootyBay (...)`, `none` or `all`. It is about their number of bots only: `LivingNearNeutralSplit` goes by the town at every anchor, named or not. Names no anchor has stand at the end: `; no anchor of that name, left out: <names>`.

- `TortoiseBots: run switch AiPlayerbot.LivingNearNeutralSplit: 50 (...)`: the odds in percent that the next bot is Alliance, 0 is off.

All three end with `LivingNearTowns is empty, so it does nothing` when they were read with an empty list.

`TortoiseBots: near town player=<guidLow> area=<id> name=<town> x=<multiplier> band=<min>-<max> side=<A|H|N> hold=<0|1>` is written for a real player, never an anchor, when the town that counts, its numbers or `hold` change. `hold=1`: outside the town, which still counts (`LivingNearTownHoldYd`). In no listed town: `name=- x=1 side=-`. `name` can hold spaces and ends at ` x=`. A player who has not been in a listed town since login gets no line until `LivingNearMin` or `LivingNearMax` changes.

`TestAnchorList` is `"<name>|<city: map x y z>|<town: map x y z>[|<minutes between hops>];..."`. The last part (1-1440) replaces `TestAnchorListHop` for that anchor. The start line `run switch AiPlayerbot.TestAnchorList: <n> anchors ... ownHopMin=<name>:<n>,...` shows those that have one, `-` if none does. The first hop of each anchor keeps its shared offset.

Each wake: `TortoiseBots: flash wake bot=<name> level=<n> player=<guid> how=near|claim|off|walktest landYd=<n> map=<n> node=<name> heldSec=<n> dz=<n> us=<n> inside=<0/1> viewYd=<n> rays=<n> sightUs=<n> at=<x,y,z> viewers=<x,y,z>[;<x,y,z>...]`. `landYd` is the distance from the spot to the nearest player and must not be under `LivingHiddenYd`, except with `inside=1`; 99999 means no player on that map. `dz` is how many yards the spot lies above (or, negative, below) the player or test anchor it was woken for, `-` if it was woken for none; `LivingNearMaxHeight` limits it. `how=off` is the switch going back to 0. `how=walktest` is a bot lent to `.bot walktest` (`TravelWalkTestQuiet`).

`inside=1` is a landing nearer than `LivingHiddenYd` to a player or test anchor (`LivingNearSightYd`), where none of them had a clear line of sight to the bot. `viewYd` is the distance to the nearest of them, `at` where the bot landed, and `viewers` the feet of each one within `LivingHiddenYd` of it, so a script can check the landing again against the map files. With `inside=0` these three are `-`. `rays` is the number of sight lines the choice of the spot took and `sightUs` its time in microseconds. Both are 0 if no check was made; with `inside=0` and `rays` over 0 a farther spot won or the near ones were refused. Only `how=near` ever checks. The lines go from the eye, from 6 yd above it and from two rings 15 yd around it (cut short at walls), to 0.5, 1 and 2 yd above the spot, against buildings, scenery and closed doors, but not the ground itself: a hill in between does not count as cover.

A wake by gryphon (`LivingAirArrive`) has its own fields: `flash wake bot=<name> level=<n> player=<guid> how=air landYd=<n> map=<n> node=<flight master> path=<n> hub=<n> from=<n> heightYd=<n> leftYd=<n> planSec=<n> heldSec=<n> us=<n>`. `landYd` is the distance from the start point in the air to the nearest player or test anchor, never under `LivingHiddenYd`; 99999 means none on that map. `path` is the taxi route, `from` and `hub` the taxi nodes it goes from and to. `heightYd` is how far the start lies above the flight master (negative: below), `leftYd` the yards left to fly and `planSec` the seconds for them. There is no `dz`, `inside`, `viewYd`, `rays`, `sightUs`, `at` or `viewers`. ` FAILED: <reason>` at the end means that no flight began and the bot goes to the spot it was parked at, on the ground. ` NO MOUNT: it flies without a gryphon` at the end means that the core did not mount it; the flight goes on. Neither is there on a good wake.

`via=` says which kind of spot a wake used (`LivingEmptyTown`): `normal` (the only one with the switch at 0), `wide` (higher, lower or farther out than usual), `near` (nearer than `LivingHiddenYd`, out of sight, in a town without other spots) or `air` (a gryphon, also where `LivingAirArrive` alone chose it). It is the last field of a `how=air` line and the last but one of a `how=near` line, before `elite=` (and before ` FAILED` or ` NO MOUNT`), and is not there for `how=claim|off|walktest`. `inside=1` with `via=normal` is a nearer spot in a town that has normal ones.

`elite=<0|1>` ends a `how=near` line, whatever `LivingNearEliteReach` says. 1: an elite that attacks the bot's side can reach the spot, and its level plus `LivingNearEliteLevels` is `LivingNearDangerLevels` or more above the bot's. With the switch at 1 it must always be 0; with `LivingNearDangerLevels` 0 it always is. Bots woken where they were parked, by gryphon or for an event are not judged in the log.

- `TortoiseBots: air landed bot=<name> hub=<flight master> path=<n> sec=<n> planSec=<n> hubYd=<n.n> dz=<n>`: the flight is over. `sec` is the real time, `hubYd` how far from the flight master the bot stands and `dz` how many yards above it (negative: below). A bot already on another map prints `hubYd=-1.0 dz=-`.
- `TortoiseBots: air noSteer bot=<name> hub=<flight master> path=<n>: it flies on and lands with no walk to the player`: the flight began and the director could not give it a goal. It has an `air landed` line like any other and no `steer-near` line; do not expect a stay.
- `TortoiseBots: air gone bot=<guid> hub=<flight master> path=<n> sec=<n> planSec=<n>`: the bot left the world before a landing was seen (a logout, or a teleport to another map).
- `TortoiseBots: air overdue bot=<name> hub=<flight master> path=<n> sec=<n> planSec=<n> flying=<0/1> at=<x,y,z>`: more than 60 s behind the plan, once per flight. `flying=0` is a last teleport that does not end.
- `TortoiseBots: air routes hubs=<n> routes=<n> noSide=<n> points=<n> maps=<n> end=<n> hole=<n> guard=<n> us=<n>`: once, when the director first builds its travel graph, also with the switch at 0. `routes` can be used, into `hubs` flight masters. The rest are left out: `noSide` boats, zeppelins and scripted flights, `points` fewer than two points, `maps` more than one map, `end` ends more than 20 yd from the flight master, `hole` two points more than 2000 yd apart, `guard` stopped by the crash guard for taxi routes.
- `TortoiseBots: air routes alliance <node>=<routes> ...` and `air routes horde ...`: the taxi node numbers of the flight masters that side can come in to, for `LivingAirHubs`, and by how many routes; `-` if there are none.
- `TortoiseBots: air arrivals flying=<n> started=<n> landed=<n> lost=<n> due=<n> tried=<n> noHub=<n> zone=<n> unfit=<n> gap=<n> playerNear=<n> failed=<n>`: once a minute, with the switch on or while something is left to report. `flying` is now, the others since the last line. `due` are the wakes for a player near a flight master with a route for the bot's side (`noHub`: not near one), `tried` those that `LivingAirPct` sent by air. A tried wake ends in one of: `zone` (the bot's level or side does not fit there), `unfit` (dead, logging out, not able to move, or no mount for the route), `gap` (every route would land within `LivingAirGapSec` of another landing), `playerNear` (every start point left is within `LivingHiddenYd` of a player), `failed` (no flight began) or `started`. All but the last two then land on the ground. `lost` counts the `air gone` lines.

With `LivingSpotExtra` a `flash wake` line ends with ` kind=<kind> gapMs=<n>`. `kind` is what the bot landed at: `node` (a point of the travel graph, as without the switch), `trainer`, `quest`, `banker`, `auctioneer`, `innkeeper`, `mailbox` or `ring`. `node=` then reads `<travel node> (<kind> #<n>)`. `gapMs` is the wait set before the next landing at that place; `-` with a kind before it means that the list of places is full, so no wait was set. Both are `-` with the switch at 0, for `how=claim|off|walktest` and for a gryphon that failed. A `how=air` line has `-` for both. The director plans no more wakes for a place than its waits let land before the next plan (`LivingDirectorSec`), so `wakes` can stay under `LivingMovesPerSecond` with one player short and the switch on.

- `TortoiseBots: arrival place map=<n> at=<x,y> name=<area> tried=<n> kept=<n> (trainer=<n> quest=<n> banker=<n> auctioneer=<n> innkeeper=<n> mailbox=<n> ring=<n>) mesh=<n> moved=<n> water=<n> floor=<n> wall=<n> close=<n> zone=<n> noNode=<n> path=<n> sec=<n> maxStepUs=<n>`: once for each place, when its points are all checked. `tried` counts each trainer, mailbox and so on once and every point tried for the ring; it is `kept` plus the reasons after the brackets, and for a service the reason is that of its last try of 8. `mesh`: nothing to walk on there. `moved`: the nearest ground lies too near the service or too far from the point. `water`. `floor`: more than 2 yd from the floor. `wall`: a wall between the point and the service. `close`: under 15 yd from another landing point. `zone`: in no known area. `noNode`: no travel node within 150 yd. `path`: no complete walk to any of the three nearest travel nodes. `sec` is the time from the first bot due there, `maxStepUs` the longest single check. ` FULL: no more points until a server restart` at the end: the limit of 6000 points was reached. A place with none of these services gets no line and no points, nor does one still being checked (`checking` below).
- `TortoiseBots: arrival spots points=<n> places=<n> checking=<n> extra=<n> node=<n> fallback=<n> used=<n> service=<n> sight=<n> gaps=<n>`: once a minute, with the switch on or while something is left to report. `points` are the points kept since the server start, `places` the places listed and `checking` those not finished; the others count since the last line. `extra` and `node` are the even choices that took a new point or a travel node, `fallback` those that found nothing free, so that the rule without the switch was asked. With `LivingNearSpotRecord` 2 a closed spot that the even choice takes at last counts in `extra` or `node`, not in `fallback`. With `LivingEmptyTown` a wake can try two lists, the wide spots and the nearer ones, so it can count twice in `fallback`, `used` and `service`. `used` (a landing there within 60 s, or someone stands there), `service` (a trainer, banker or auctioneer with a player within `LivingSpotServiceYd`) and `sight` (a player could see it) count spots refused on the way, so one wake can add several. `gaps` are the waits set.
- `TortoiseBots: run switch AiPlayerbot.LivingSpotExtra: <0/1> kinds=<all|list> extraYd=<n> pickYd=<n> serviceYd=<n> ring=<n>@<min>-<max> gapMs=<min>-<max>`: at the start and on every change of one of the ten settings. `kinds=none (no known kind in the list)` is a list with only unknown words: only travel nodes are used.
- `TortoiseBots: run switch AiPlayerbot.LivingEmptyTown: <0/1> heightYd=<n> yd=<n> routeYd=<n> retrySec=<n>`: at the start and on every change of one of the five settings.
- `TortoiseBots: empty towns switch=<0/1> nodes=<n> noGoal=<n> empty=<n> wide=<n> near=<n> air=<n> none=<n> us=<n> left=<names>`: once at the start, with the switch at 0 too. `nodes` is the inns and flight masters on maps 0 and 1, `noGoal` those with nothing to do in reach, `empty` those where a player would get no normal landing spot. The next four split `empty` by the first way in that `LivingEmptyTown` 1 would try there with the settings of that moment; `none` have no way in, and `left` names the first 20 of them (`-`: there are none). It does not look at zones, levels, the extra points of `LivingSpotExtra` or whether a player would see a nearer spot, so a wake can still find nothing.

`flash claim waits bot=<name> how=claim|off retrySec=5` (detail level) is a parked bot that is wanted back but has nowhere out of sight to land. It is tried again after that many seconds, and the other wakes go on meanwhile. Each try also counts in `noSpot`.

`flash mark dropped bot=<name> inWorld=<0/1>` means something other than a wake brought the bot back. Each park is logged at the detail level as `flash park bot= level= from= paper= map=`. `BOTPERF` ends with `parked=<n>`.

`director trip expired ... lost=0 why=playerMoved lastAction=...` is a walk let go because its player is now more than 400 yd from the node it was heading for (or twice `LivingNearRadiusYd`, if that is more). It no longer counts as on its way, and the bot can park again. It is in the director's `expired` count. A bot that came by gryphon has `air=flying` or `air=down` before `lastAction` on every `director trip expired` line, and other bots have no such field. With `lost=1` or `why=playerMoved` the player (or test anchor) left while it was on its way: it lands and begins no stay, which is no fault of the flight.

`director trip lost bot=<name> why=died near=<0/1> movedYd=<n> leftYd=<n>` (detail level) is a bot that died on its way. It is let go at once and never counts as arrived, however near it lay.

`director mob levels nodes=<n> alliance=<n> horde=<n> ms=<n> yd=<n> eliteLevels=<n> elite=<n> raised=<n> reached=<n> aggroRate=<n.nn> service=<n>` comes when the list for `LivingNearDangerLevels` is made, at the start and again after each change of `LivingNearEliteLevels` or `Rate.Creature.Aggro` (then with the points of `LivingSpotExtra` found so far): the landing points looked at, and those with enough mobs around them that attack the Alliance and the Horde to have a level. `yd` is how far around a node they count (`LivingNearDangerYd`). `eliteLevels` is `LivingNearEliteLevels`, `elite` the elites, rare elites and bosses near at least one point (also with the setting at 0), and `raised` the points on all maps whose level is higher because of them (always 0 with the setting at 0). `reached` is the points that an elite could reach for some bot (`LivingNearEliteReach`, counted at 0 too), with the server's `aggroRate`. `service` is the hostile elites on all maps that offer something (a quest, a flight) and attack first, without those of an event: they count for `reached`, but not for `alliance`, `horde`, `elite` and `raised`. It says that they were listed, not that they close a point: that shows in `reached`. `run switch AiPlayerbot.LivingNearEliteLevels: <n> (...)` comes at the start and on every change. With `TestAnchorList` set two more lines follow, with 60 and 100 yd, for the lines below only.

`near spot levels name=<anchor> at=city|town spot=<n> of=<n> node=<index> zone=<id> yd=<n> a60=<level> h60=<level> a100=<level> h100=<level> nodeName=<name>` comes once after a server start for each of the 16 nearest landing spots of every `TestAnchorList` place: the usual level of the mobs that attack the Alliance (`a`) and the Horde (`h`) within 60 and 100 yd, elites as `LivingNearEliteLevels` at the start counts them. 0 is fewer than 3 such mobs.

`near spot closed node=<index> died=<n> lost=<n> expired=<n> of=<n> walkSec=<n> name=<name>` (`LivingNearSpotRecord` 1 or 2) is a landing spot left out for the next 60 minutes (used all the same when a town with normal spots has no other; never in a town that `LivingEmptyTown` serves), with how its last landings (`of`, at most 10) ended: died on the way or within 2 minutes of landing, lost its way, or over the time limit. `walkSec` is the middle walk time of those that arrived, `-` with fewer than 5. `near spot open again` has the same fields and comes when the 60 minutes are over. Names are not unique, so count by `node`. A landing whose player or anchor moved on, or whose bot went offline, is not counted. `director steer-near ... woken` ends with `spot=open|slow|closed`, `-` with the record off.

### Near stay lines (`LivingNearStay = 1`)

A bot the director sent to a player (or the test anchor) gets a stay when it arrives. For `LivingNearStayMin` to `LivingNearStayMax` minutes its own goals must lie within `LivingNearStayYd` of where the player stood at that moment. A bot in a group, in an instance, on a dungeon run, with an owner or with a guild order gets none. Arriving at the same place again does not start the time over. A kind of goal that was not found because of the stay is tried again after one minute and does not count as an empty grind search. The exception is a quest search by a bot that carries a finished quest: it keeps its normal ten minutes, or until the stay ends.

When it ends: `TortoiseBots: near stay end bot=<name> level=<n> zone=<id> end=<why> sec=<n> goals=<n> farYd=<n> lastWork=<event>:<sec> lastGoal=<kind>:<result> spots=<n> spotFails=<n> goalKind=<kind> goalStatus=<status> goalSec=<n> goalLeftYd=<n> goalWorked=<0/1> pos=<x,y,z> movedYd=<n> bestYd=<n> skips=<n> empties=<n> node=<name> quiet=<why>:<n>[,...] outside=<what>[:<sec>]`. `goals` is the number of goals it took, `farYd` the furthest of them from the centre; -1 is one on another map. `lastWork` is the last `bot_events.csv` event that counts as work and how many seconds before the end it was. `lastGoal` is the last search: `picked`, `empty` or `failed` (it could not walk there). `-` is none. `spots` is the number of city spots it stood at, `spotFails` those it gave up for the rest of the stay. The `goal` fields are the last goal the director saw: its purpose, its travel status now, seconds since the director first saw it, straight yards left when it last looked (-1 is another map, or no goal; `goalSec` is -1 too when it never saw one) and whether the bot got to work there. `end=idle` is 90 seconds in which the bot got no 5 yards nearer to a goal than before and did no work; at a goal it reached, the first 5 minutes count as busy too. A bot of the city routine has `goalKind=spot`: `travel` on its way, `there` at the spot, where it is always busy. Setting out for a goal counts only if the goal before it came to something. `pos` is where the bot was last seen and `movedYd` how far it walked in the last 90 seconds, so 0 is a bot that stood still. `bestYd` is the nearest it came to its last goal, -1 without one. `skips` is the number of cooldowns it did not wait out and `empties` the places it remembers as having nothing for it; both stay 0 without `LivingNearStayKeepBusy`. `node` is the travel node it landed at, `-` for a bot that was awake already. `quiet` tells why the city routine did nothing for the bot since it was last busy, with how often, the most frequent first; `-` is none (see below). `outside` is what `LivingNearStayStranded` last did for a bot that stood outside the capital, `walkin` or `wander`, with the seconds from the first time until it was seen in the capital, -1 if it never was; `-` if there was no such case. `end=run` adds `lease=<name>`. `level` and `zone` are 0 for a bot that is offline.

When a stay ends in the other side's home land, which only a neutral town there makes possible (Ratchet for the Alliance, with `LivingNearNeutralSplit` on), one more line follows once it is known how the bot left: `TortoiseBots: open town left bot=<name> side=<A/H> how=<way> sec=<n> yd=<n> map=<n> zone=<id>`. `how`: `flight`, `boat` (it is on board one), `foot` (over 500 yd from where the stay ended), `jump` (moved faster than any mount, or to another map without a boat seen: hearthstone, teleport), `dead`, `parked`, `gone` (logged out) or `late` (still there after 30 minutes). `sec` is the time since the stay ended, `yd` the way from there in a straight line (-1: not in the world or on another map), `map` and `zone` where it is now (0: not in the world). Looked at once a director pass (`LivingDirectorSec`). No line if a new stay begins first; and none at all while no such town is listed.

Work is looting, money, XP, gathering, selling, buying, repairing, mail, auctions, a quest taken, moved on or handed in, a trainer, crafting, new gear and nearby errands. It counts with or without `bot_events.csv` in `AiPlayerbot.AllowedLogFiles`. During a stay the bot does not leave the zone for want of goals, because it outgrew it or because it has no business in a city. The two minutes without a goal start over when the stay ends. It also does not join a battleground of bots only, does not queue for one by itself, and is not lifted to an auctioneer.

In a capital, a bot on a stay that finds no goal walks to a service NPC or a mailbox within `LivingNearStayYd` of the centre (auctioneer, banker, innkeeper, trainer, quest giver; none that walks a route or belongs to an event). It stands there for `LivingNearStaySpotMinSec` to `LivingNearStaySpotMaxSec` (2 to 4 minutes by default) and takes another. At most `LivingNearStaySpotBots` (3 by default) bots on a stay share a spot. A goal always comes first, and it does not fish there. The list is made once, when the first stay begins: `TortoiseBots: near stay lists <n> service spots, <n> ms`. In `bot_events.csv`, `NearStaySpot` (`<kind>:<entry>`, yards to walk) is a bot setting out and `NearStaySpotFailed` one that did not get there: `nopoint` (nowhere to stand around it; `snap`, `water`, `dist`, `sight` and `guards` count the 8 points tried by the first check that refused each: no floor near it, in water, not 3 to 8 yards from the NPC, no clear view, hostile guards), `nopath` (no full path on foot; with the height of the bot, straight yards to the place to stand, points in the path, and yards from the end of the path to that place), `noleg` (only with `LivingNearStayStranded = 1`: there is a full path, but the first leg of it was refused; the same numbers) or `stuck` (it stopped before the spot and could not go on; `leftWas` and `left` are the yards of path left when its last leg began and now, `left=-1` with no path; `path` and `walk` are 1 if there is a full path and if the walk was started, so `path=1 walk=1` got less than 5 yards nearer; `legSec` is the seconds since the last leg began). After `nopoint` or `stuck` it does not try that spot again on this stay, after `nopath` or `noleg` only the second time; the first time it takes a short walk and tries again from there. `NearStayStepIn` (`LivingNearStayKeepBusy = 2`) is a bot that stood without a goal and was sent to a spot: `spot` with `<kind>:<entry>`, `wander` for a short walk because no spot worked, or `none` when that failed too, both with `-`.

Idle stands (`LivingIdleStandShare`). `NearStaySpot` with `idle:<x>/<y>/<z>` is a bot setting out for an open place instead of a spot. `NearStaySpotFailed` with `idle:0` and `nopoint` means none was found; it then takes a normal spot at once. Each of the four tries counts under the first check that refused it: `snap` (no floor there), `dist` (not 20 to 50 yards away, or outside the stay), `water`, `indoors`, `road` (within 5 yards of a walking line of the travel graph), `crowd` (someone within 3 yards), `tight` (not 4 yards free all round), `guards`, `path` (no way there on foot, or over 100 yards). `busy=1` with the rest at 0: the travel graph was locked and nothing was tried. An `idle:0` row with `stuck` cannot tell the place; the `TownVisit` row after it does. A city that counts as indoors gets none: all four tries end in `indoors`. As no two come in a row, a share of 0.15 gives about 13% of the stops.

Town visits. `TownVisit` in `bot_events.csv` is one stop of a bot at a place in town, written when it is over, also with `LivingVisit*Sec`, `LivingSpotHold`, `LivingObjectStandYd` and `LivingIdleStandShare` all at 0. Only bots without a group that are on a near stay or in the near band of a player get one (a test anchor counts as a player). Every bot uses the settings; with `LivingVisitHalfOnly` 1 only even character ids do, so the two halves can be compared. The fields:

| Field | Meaning |
|---|---|
| `<kind>:<entry>` | `auction`, `bank`, `mail`, `vendor` (also repair), `trainer`, `inn` or `other` with the entry of the NPC or object. For a city spot the kind is that of `NearStaySpot` (`mailbox`, `auctioneer`, `banker`...). `idle:<x>/<y>/<z>` is an idle stand and where it is; it counts as a city spot below |
| seconds | from its first pause there to the end; for a city spot from its arrival. -1: it never arrived |
| end | why it is over, see the next table |
| `yd=` | its distance from the middle of the place, in yards, when the visit began; -1.0 if it never arrived. With `step=ok` it is measured after that step |
| `aim=` | how far from the middle it meant to stand, `LivingObjectStandYd` included; -1.0 for an NPC, a city spot, or when the walk was not seen |
| `way=` | how that point was picked: `close` (it was within 5 yards already), `side` (the side it came from), `circle` (a place on a circle around it), `-` with `aim=-1.0` |
| `stay=` | 1 on a near stay |
| `spot=` | 1 for a city spot |
| `pauseSec=` | the longer pause drawn from `LivingVisit*Sec`; 0 if it got none |
| `standSec=` | the time `LivingSpotHold` drew for this spot, or the length of the idle stand; 0 if none. An idle stand that ends `done` can last longer than this: up to 5 seconds, and until the next turn of the bot. Without `LivingNearStayKeepBusy = 2` it can stand on until it finds a goal |
| `walkSec=` | seconds from the pick of the city spot to its arrival, or to the end when it never arrived; -1 if it is not a city spot |
| `step=` | the walk out of an object (`LivingObjectStandYd`): a bot whose first pause begins more than 0.25 yards short of that distance walks out to it. `-` none was needed, or the setting is 0; `ok` it did, and `yd=` was measured at its next turn, standing still (also if something stopped it short, so judge it by `fromYd=` and `yd=`); `unseen` it set out, but the visit ended before that turn; `moving` it still walked when its pause was over. With every other value it stayed where it was: `cast` (it was casting), `held` (it could not move), or the furthest check that any of the 8 points around the object reached: `snap` (no floor there), `dist` (the floor was too near or too far), `height` (over 1.5 yards up or down), `water`, `sight` (no clear view of the point 1.5 yards in front of the object's middle; an object wider than that, or a setting under 1.75, can give this at every point), `path` (no short way there), `walk` (the walk was refused). Except with `ok`, `yd=` is the distance before the step |
| `fromYd=` | the distance from the middle before that step; -1.0 with `step=-` |
| `movedYd=` | only on `away` rows, like the next two: straight yards from where it stood when the visit began to where it was found; -1 on another map, or if it never arrived |
| `act=` | the last three actions it ran, `newest>older>oldest`, with `_` for spaces; `-` for none. Read when it was found, up to 10 seconds after it left |
| `npc=` | its rpg target then: `same` is still this place (never on a city spot, `spot=1`: there it is the entry even when it is the same one), `npc:<entry>`, `object:<entry>` or `player:0` another one, `-` none |

| End | Meaning |
|---|---|
| `trip` | a new goal or another place won |
| `done` | it was finished there; for a city spot, it stood there and took the next one |
| `noway` | no path to the city spot, or stuck on the way |
| `stay` | its near stay ended |
| `dead`, `fight`, `group`, `order` | it died, was hurt or fought, joined a group, or got an order (a command the bot gave itself, such as mounting up again, is none). This ends a longer pause at once; the bot acts on its next turn. After a fight the near stay goes on and may pick the next spot |
| `away` | it was found more than 10 yards from where it should be, or out of the world, with none of the others seen. Checked every 10 seconds, so its seconds can be up to 10 too many |

A bot whose character is no longer loaded when that is found gets no row. A visit is not `done` because its pause ran out: it lasts until the bot goes on.

- `TortoiseBots: TOWNSTAND city=<name> half=<even|odd> bots=<n> place=<n> idle=<n> elsewhere=<n> moving=<n> standPct=<n> outdoors foot/ride/footToSpot lvl1-17=<n>/<n>/<n> lvl18-39=<n>/<n>/<n> lvl40+=<n>/<n>/<n> stopped=<n> noGoal=<n> goalStill=<n> atGoal=<n> other=<n> whyFoot lvl18-39=<10 numbers> lvl40+=<10 numbers>`: once a minute for each capital and half with a bot to count, also with everything at 0. The numbers are sums of a look every 10 seconds, so a bot that is there the whole minute counts 6 times. `bots` are those in the near band of a player, alive, not in a fight and without a group. `place` stood still on a visit or at a city spot, `idle` on a planned idle stand, `elsewhere` stood still somewhere else, `moving` walked or rode; `standPct` is the share that stood still. The three groups by level count only the moving ones outdoors: on foot, mounted, and how many of those on foot were on the way to a city spot. The last five split `elsewhere`: `stopped` on its way to a city spot, `noGoal` without a travel goal (none, choosing one, or waiting out a cooldown), `goalStill` with a goal it should be walking to, `atGoal` at a goal it reached, `other` with no goal to read at all. No line for a half means no such bot.

`whyFoot` splits the bots on foot of the two upper level groups, so its numbers add up to the first number of the group; all 0 means nobody walked outdoors. Each bot counts once. They are divided by commas and printed in this order; the check goes `form`, `noMount`, `enemy`, `spot`, `working`, `rpgNear`, then the rest:

| Number | Reason | Meaning |
|---|---|---|
| 1 | `noMount` | no mount it can use here |
| 2 | `enemy` | an enemy or attacker the mount rule read in the last 10 seconds holds it back |
| 3 | `spot` | walks to a city spot (the third number of the group, less those counted above) |
| 4 | `rpgNear` | an rpg target nearer than `FarDistance` keeps it on foot |
| 5 | `short` | has a target, but none far enough to ride: a travel target within the break-even distance, an rpg target within that or `SightDistance` |
| 6 | `long` | has a target far enough: it should ride and does not |
| 7 | `noTarget` | no travel target to go to or work at, and no rpg target |
| 8 | `other` | far enough, but it has no `mount` strategy, is in water, or `can move around` was false for a travel target when the rule last asked, up to 10 seconds ago |
| 9 | `working` | works at its travel target, where the rule wants it on foot |
| 10 | `form` | runs in travel form or ghost wolf, which the group's first number counts as on foot |

The reasons in `quiet`. The director looks every 5 seconds once the bot has been idle for 20; the bot's own turn adds what stopped it there. One step can count two, such as `outside` and then `nowalk`.

| `quiet` | Meaning |
|---|---|
| `off` | `LivingNearStayKeepBusy` is not 2 |
| `goal` | it has a goal that is not over |
| `moving` | it was walking |
| `busy` | dead, fighting, trading or casting |
| `ride` | on a flight, a boat, the tram or a lift |
| `owner` | with a player, not a free bot, or in a battleground |
| `waiting` | its last try was less than 20 seconds ago |
| `noturn` | the director asked and the bot had no turn since |
| `nomesh` | the walk map is not loaded there |
| `outside` | not in the capital's area, or no way in from there |
| `nolist` | no city spot in reach of the centre |
| `nospot` | every spot is given up, full or the last one |
| `spotfails` | it tried up to three spots and each was refused (`NearStaySpotFailed` says why) |
| `streak` | no path to several spots in a row from one place, so it tries no more from there (`NearStayStranded` says what came of it) |
| `nowalk` | no short walk worked either |
| `other` | none of these; it should not appear |

| `end` | Meaning |
|---|---|
| `time` | the stay was over |
| `idle` | no goal and no work for 90 s (dead, fighting, selling at the auctioneer, or at a city spot or on the way there does not count as idle) |
| `moved` | no player or test anchor within 400 yd of the centre, or the bot arrived at another player |
| `order` | a guild order or a guild meeting |
| `need` | full bags or broken gear and no vendor near |
| `group` | joined a group |
| `invite` | was invited to one |
| `battleground` | in a battleground or its queue (a real player's) |
| `lft` | queued by the dungeon finder |
| `instance` | in an instance |
| `owner` | got an owner: hired, or a player's own bot |
| `run` | taken for a dungeon run; `lease` says by what |
| `away` | the bot itself was more than 400 yd from the centre: a hearthstone, a rescue or a summons |
| `parked` | went on paper (`LivingFarLod`) |
| `gone` | offline, between maps or on another map |
| `off` | the switch went back to 0 |

With `LivingNearStayKeepBusy = 1` a place where the bot found nothing to do is not picked again until the stay ends (`nearstayempty=<n>` among the reasons a search gives for places it turned down), and a bot whose goal goes into its cooldown picks the next one at once, at most every 10 seconds. With 2 the city routine also steps in, in a capital, for a bot that has stood still without a goal for 20 seconds, and a mailbox is no longer turned down because it blocks the view of its own middle. A bot on a stay never picks PvP as its goal, with or without it.

With `LivingNearStayStranded = 1` (it needs `LivingNearStayKeepBusy = 2`) the city routine also works for a bot outside the capital's area whose centre has city spots in reach: it walks in to a spot if a full path leads there. If the first path search finds none, it tries no other spot as long as it is outside and only takes short walks. It does nothing on a lift ride. `NearStayOutside` in `bot_events.csv` is one such step: `walkin` or `wander`, then the place with its height and the numbers of the path (as for `nopath`). Two more actions mean that it took no step: `nopoint` when none of the spots it tried had a place to stand, `noleg` when a full path was there for at least one but its first leg was refused. `spots=` is how many it tried and `nopoint=` how many of them had no place to stand. These two are logged at most once a minute per bot and action, and change nothing: the bot tries other spots the next time. Some terraces of a city count as outside, because their area does not carry the capital flag, so a few of these lines come from bots that stand in the city. Whether the bot got into the capital is not known at that moment, so it is on the end line: `outside=walkin:<sec>` or `wander:<sec>` is how long after that step it was in, -1 is never, and `-` is a bot that took neither step. Short walks are not work, so a bot that only wanders still ends `idle` after 90 seconds.

`TortoiseBots: run switch AiPlayerbot.LivingNearStayNeutralTown: <0/1> (...)` comes at the director's first pass and at every change. With 1 the `guards` count of `NearStaySpotFailed` in a neutral town (Booty Bay, Gadgetzan, Everlook, Ratchet and others) holds only refusals of bots at war or Hostile with that town; with 0 it holds every bot's. Refusals near the other side's guards count there with both values. The short walk without a goal follows the same rule, for bots without a stay too, and logs no refusal.

The same switch frees a bot in the capital that stands where no path leads out. When the paths to three city spots in a row fail from one place (within 10 yards, in 20 minutes; failed paths of its goals count too), the place is at fault, not the spots. The bot may use those spots again, but picks none until it has moved more than 8 yards. It looks for a point within 24 yards that has a full path to one of the spots it just failed to reach, near to far, with at most 60 path searches, 4 per turn, and one such search a minute. The points take turns with those spots, because one spot can be out of reach from everywhere, and a spot without a place to stand is passed over. Only if none of them has one is another city spot near the bot used. Then it hops there, but only if no viewer is within 25 yards of either end and none has a clear line of sight to either end. Viewers are visible real players, their far-sight camera and the test anchors. A sight check that can't be made counts as seen. Both ends are checked again right before the hop. If a viewer is in the way, it checks the points it found again every 10 seconds. If no point has a path and no viewer is in the way, it uses the rescue of `NoPathTrapRescue`.

`NearStayStranded` in `bot_events.csv` is what it did: `hop`, `rescue` or `none`, then the place with its height, `spots=` (failed from there), `yd=` (length of the hop, -1 without one), `viewer=` (yards from the nearest viewer to the nearer end, -1 when none is on the map), `searches=` and `ms=` (path searches and their time), `why=` and `city=`. `why` is `-` for a hop. For `none` it is `near` (a viewer within 25 yards), `seen` (a clear line, or no check possible), `nopoint` (no point with a path, and a viewer in the way of the rescue or the rescue did nothing) or `failed` (the server refused the teleport). A `rescue` has `nopoint`. There is one `none` per place; a `hop` can still follow it. After a hop, a second line `result` says whether the first path to a city spot worked: `path=1` or `path=0`, and `sec=` after how many seconds. A bot that got a goal first or left tries no spot, so it has no `result` line.

### Jump landing lines

Always on. They show which bots end up far below where they stood (Stormwind's streets are a deck about 37 yd over the terrain).

- Every jump, knockback or teleport fall that ends more than 8 yd below its start: `TortoiseBots: jump landing bot=<name> how=jump|knockback|teleport branch=normal|fall map=<n> from=<x,y,z> end=<z> to=<x,y,z> drop=<yd> tile=<0/1> feet=<0/1> over=<yd|none> poly=<0/1> water=<0/1> verdict=<rule> act=<what was done>`. Also any smaller drop (from 5 yd) with the verdict `through`. With the guard on, also any other smaller drop that it changed, and a jump that it kept from starting.
- A bot more than 15 yd lower than at its last update, and more yards down than along, that no such landing, flight, boat or change of map explains: `TortoiseBots: jump landing bot=<name> how=other|teleport branch=none map=<n> from= to= drop=<yd> moved=<yd along> action="<last action>"`. `how=teleport` is a near teleport since the last update. `action=""` is a bot that has done nothing yet.
- Once a minute: `TortoiseBots: jump landings in the last minute: landings=<n> nopoly=<n> notile=<n> guard=<0/1> tofloor=<n> back=<n> nostart=<n>`. `landings` counts all of them, however small the drop. The last three count what the guard did and are 0 with `guard=0`; a jump in `nostart` is not in `landings`.

| Field | Meaning |
|---|---|
| `from` | where the bot stood before the jump. Hit again in the air, it is the place it last stood |
| `end` | the height where the jump ended, before any fall from there. For `normal` that is the start height again |
| `to` | where the jump puts it, before the guard changes anything |
| `branch` | `normal`: the landing was worked out before the jump. `fall`: the jump hit something in the air and the bot falls from there |
| `tile` | the navmesh is loaded at the landing (and at the level point). With 0 `feet`, `poly` and `water` are 0 and `over` is `none`, because nothing was looked up |
| `feet` | a walkable floor at or just under the point where the jump ended: for `normal`, where the arc is back at its start height; for `fall`, under the bot in the air |
| `over` | the walkable polygon found at the point where the jump ended, at about the height the jump began: its height minus the start height. `none`: nothing there, or not looked for (`feet=1` or `tile=0`). It can lie further off than the rule allows; within 4 yd up or down and still not `through` means it was more than 0.5 yd to the side |
| `poly`, `nopoly` | a walkable polygon within 2 yd of `to`; the landings without one (those with no navmesh are in `notile` only) |
| `water` | `to` is in water |
| `verdict` | what the rule says, whether or not anything acts on it: `floor` (land on that floor), `through` (the jump went through a floor: back to `from`), `polygon` or `water` (fine as it is), `refuse` (none of them: back to `from`), `untouched` (5 yd or less), `notile` (cannot tell) |
| `act` | what `AiPlayerbot.JumpFloorGuard` did: `keep` (nothing; always so with 0), `floor` (`tofloor`: landed on the floor under the end of the arc), `back` (put back at `from`) or `nostart` (the jump did not start) |

## Log Rotation & Previous-Run Logs

### Previous-Run Log Retention (packed archives)

Enabled logs opened in write mode (including `bot_events.csv` and startup travel and pathfinding dumps) pack the previous run's file at server start into `<name>_<date>_<time>.csv.gz` next to the live file, then start fresh.

- Packing of the previous run happens once per filename per process. Later opens in the same run truncate the live file and leave existing packs alone.
- Append-only log streams (such as `deaths.csv`) keep appending instead of truncating.
- No CSV headers or column structures are altered.
- If packing or rotation fails (for example, due to filesystem permissions), an error is logged, the existing file is preserved, and writes to that log are skipped for 5 minutes before the next retry.
- Disabled logs are left untouched.

## AiPlayerbot.RaidBossDiagnostics

Default: `0` (disabled). Set to `1` and include `bot_events.csv` in
`AiPlayerbot.AllowedLogFiles` to record engaged raid bosses (living, in-combat, non-evading world bosses in a raid map). `BossThreat` rows
sample the current victim and top five numeric threat entries at most once per
two seconds per boss/instance. `BossSpellHit` rows record supported victim-session
spell-damage packets. `hp_sample` is sampled at packet
send and `hp_est` is clamped subtraction of reported damage; neither guarantees
exact post-hit health. `SpeedChange` rows record a bot answering a forced speed
change: info1 is the move type (`walk`, `run`, `run_back`, `swim`, `swim_back`,
`turn_rate`) and info2 is `rate=<applied rate>|counter=<packet counter>|slowed=<1
while a speed-reducing aura is worn>`, at most one row per bot per second. They
show whether a slow aura applies and clears at once on a bot (the Sand Storm's
Harsh Winds pulses every second). The key also gates the `CastCancel` row: every
module-side cast cancel (the spread slot's step, the seek walk-out, the
wasteful-heal interrupt, the AI's interrupt choke point (a walk with no site
of its own reads `move_to`) and the encounter actions) writes the bot, `site=`, `slot=` (generic, channeled,
autorepeat or melee), `spell=`, `cast_pct=` (how far the cast had got, `-1` for
an instant), `target=` (resolved by guid when the row is written, `none` once the unit left the world) and `moved_yd=` (how far the cancel moved the bot). It
is observation only and changes no cast. Disable the option after collecting a
diagnostic capture.
See [column definitions and coverage](../../developers/host-api.md#csv-columns-unchanged-nine-column-layout).
