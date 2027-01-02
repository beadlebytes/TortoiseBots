---
id: server-settings-performance
title: Performance & tick budget settings
category: server
summary: Configuration settings for AI time budgets, activity throttling, world tick targets, and core server tuning for large bot populations.
tags: [config, performance, tick, budget, optimization, mangosd]
relates_to:
  - server-settings-world-population
  - server-dashboard
---

# Performance & Tick Budget Settings

These settings control AI execution scheduling, per-tick time budgets, activity throttling, and core server optimizations for hosting large bot populations. Settings go in `aiplayerbot.conf` and `mangosd.conf`; see [How configuration works](../configuration.md).

The total bot population is a major factor in server CPU and memory usage. When hosting hundreds or thousands of bots, adjusting per-tick budgets and core memory caching ensures smooth gameplay.

## Summary

| Setting | Default | What it does |
| :--- | :---: | :--- |
| [`AiPlayerbot.DisableActivityPriorities`](#aiplayerbotdisableactivitypriorities) | `1` | Disables bot activity throttling so all bots remain fully reactive. |
| [`AiPlayerbot.botActiveAlone`](#aiplayerbotbotactivealone) | `10` | Percentage of isolated bots kept active when throttling is enabled. |
| [`AiPlayerbot.ForceActiveWhenNearPlayer`](#aiplayerbotforceactivewhennearplayer) | `0` | Forces bots within human visibility range to remain fully active. |
| [`AiPlayerbot.PoolTickBudgetUs`](#aiplayerbotpooltickbudgetus) | `22000` | Microsecond time budget per world tick for processing pool bots. |
| [`AiPlayerbot.PoolNearPlayerYd`](#aiplayerbotpoolnearplayeryd) | `0` | Yards around a real player whose pool bots run first when the budget cuts (off by default). |
| [`AiPlayerbot.PoolPassiveSleep`](#aiplayerbotpoolpassivesleep) | `1` | Inactive pool bots wait their passive delay (up to 10 s) instead of 3 s; woken by combat, orders or a nearby player. |
| [`AiPlayerbot.PoolPassiveWakeYd`](#aiplayerbotpoolpassivewakeyd) | `200` | Yards around a real player inside which no pool bot sleeps passively. |
| [`AiPlayerbot.PoolTravelLegSleep`](#aiplayerbotpooltravellegsleep) | `1` | Active pool bots on a long trip, far from players, wake once per travel leg instead of every 3 s. |
| [`AiPlayerbot.PoolBudgetWhenTickOverMs`](#aiplayerbotpoolbudgetwhentickoverms) | `0` | World tick latency threshold in milliseconds where budgets engage. |
| [`AiPlayerbot.TargetWorldTickMs`](#aiplayerbottargetworldtickms) | `100` | Target world tick duration used by the self-tuning budget controller. |
| [`AiPlayerbot.ValueRefreshAtInterval`](#aiplayerbotvaluerefreshatinterval) | `0` | Refreshes cached AI sensory values at full intervals to reduce CPU usage. |
| [`AiPlayerbot.TravelPickBudgetUs`](#aiplayerbottravelpickbudgetus) | `4000` | Microsecond budget limit per bot visit for travel destination calculations. |
| [`AiPlayerbot.BotTurnDeadlineMs`](#aiplayerbotbotturndeadlinems) | `20` | Milliseconds a pool bot's turn may spend on travel picks, routes and moves before it stops and goes on next turn. |
| [`AiPlayerbot.BotTurnGraceMs`](#aiplayerbotbotturngracems) | `0` | Milliseconds limit of the turn a bot gets without that deadline after 3 stopped turns. |
| [`AiPlayerbot.MoveLegBudgetMs`](#aiplayerbotmovelegbudgetms) | `0` | Milliseconds a bot's short move may spend on navmesh legs after its first leg. |
| [`AiPlayerbot.RouteReachKeep`](#aiplayerbotroutereachkeep) | `0` | A failed route search keeps its list of reachable nodes, so hopeless end nodes are not searched again. |
| [`AiPlayerbot.AsyncTravelPartitions`](#aiplayerbotasynctravelpartitions) | `0` | Enables asynchronous partitioning of world travel destination lookups. |
| [`AiPlayerbot.ThinkThreads`](#aiplayerbotthinkthreads) | `0` | Worker threads for bot think work off the world tick (travel destination searches first). |
| [`AiPlayerbot.TravelRouteCheckNodesOnly`](#aiplayerbottravelroutechecknodesonly) | `0` | The travel pick's route-safety check plans only the node route, without navmesh walks. |
| [`AiPlayerbot.FleeStepCap`](#aiplayerbotfleestepcap) | `0` | A bot's flee search stops after 8 ms of a turn and goes on in the next one. |
| [`AiPlayerbot.JumpSearchSpots`](#aiplayerbotjumpsearchspots) | `0` | How many spots a bot tries per turn when it looks for a place to jump from. |
| [`AiPlayerbot.EliteAvoidRetrySec`](#aiplayerboteliteavoidretrysec) | `0` | Seconds a bot waits after it found no way away from an elite; its search stops at the turn limit. |
| [`AiPlayerbot.RpgRelevanceCache`](#aiplayerbotrpgrelevancecache) | `0` | The rpg target pick works out the trigger list, the quest items and the bots per target once per pick, not once per candidate, and asks the best action first. Bots search for a player to greet only when a real player is near. |
| [`AiPlayerbot.ActionPickCache`](#aiplayerbotactionpickcache) | `0` | A bot's list of possible actions is filled with less work; the list is the same. |
| [`AiPlayerbot.ActionPickSkipTriggers`](#aiplayerbotactionpickcache) | `0` | Chat and packet triggers are only checked after their event came in. |
| [`AiPlayerbot.ActionPickCompare`](#aiplayerbotactionpickcache) | `0` | Test only: `1` compares both with the old way, `2` times them. |
| [`AiPlayerbot.ShortWalkGuardsFirst`](#aiplayerbotshortwalkguardsfirst) | `0` | A bot without a trip asks the guards before it plans a short walk. |
| [`AiPlayerbot.LeaseScanWhenDue`](#aiplayerbotleasescanwhendue) | `0` | Looks for ended bot leases only when one is due, not every update. |
| [`AiPlayerbot.SettledBotSlices`](#aiplayerbotsettledbotslices) | `0` | Gives each update's whole look at a bot to one in this many; the others are only asked whether they are in the world. |
| [`AiPlayerbot.RandomBotSlices`](#aiplayerbotrandombotslices) | `0` | Spreads the pool service's round over its bots in this many parts. |
| [`AiPlayerbot.RpgTargetsSkipPlayers`](#aiplayerbotrpgtargetsskipplayers) | `0` | A travel target without an entry no longer makes every nearby player an rpg target. |
| [`AiPlayerbot.AsyncMovePlan`](#aiplayerbotasyncmoveplan) | `0` | A travel move's long plan runs on the think pool; the bot waits in place for it. |
| [`AiPlayerbot.AsyncMovePlanRelaunch`](#aiplayerbotasyncmoveplanrelaunch) | `0` | How many times in a row an unusable pool plan is asked of the pool again. |
| [`AiPlayerbot.AsyncMovePlanWaitMs`](#aiplayerbotasyncmoveplanwaitms) | `0` | How long a bot waits after a travel move's turn that ended without a route. |
| [`AiPlayerbot.GenerateItemCaches`](#aiplayerbotgenerateitemcaches) | `1` | Builds equipment and item candidate database tables on first boot. |
| [`AiPlayerbot.GenerateTravelNodes`](#aiplayerbotgeneratetravelnodes) | `1` | Builds the bot travel graph once on startup when the travel tables are empty. |
| [`AiPlayerbot.LogInGroupOnly`](#aiplayerbotlogingrouponly) | `1` | Restricts detailed per-action logging output to bots currently in groups. |
| [`AiPlayerbot.Enabled`](#aiplayerbotenabled) | `1` | Master kill-switch enabling or disabling bot artificial intelligence updates. |
| [`AiPlayerbot.PoolMeleeHoldGround`](#aiplayerbotpoolmeleeholdground) | `0` | Disables generic fleeing behaviors on pool melee classes during combat. |
| [`AiPlayerbot.FailedActionRetryBase`](#aiplayerbotfailedactionretrybase) | `250` | Base exponential backoff delay in milliseconds for repeated failed actions. |
| [`AiPlayerbot.FailedActionRetryMax`](#aiplayerbotfailedactionretrymax) | `2000` | Maximum exponential backoff cap in milliseconds for repeated failed actions. |
| [`AiPlayerbot.FailedActionCacheTtl`](#aiplayerbotfailedactioncachettl) | `30000` | Time-to-live in milliseconds for cached failed action backoff records. |
| [`AiPlayerbot.FailedActionCacheMaxEntries`](#aiplayerbotfailedactioncachemaxentries) | `64` (built in) | Maximum number of entries stored in the failed action cache. |
| [`AiPlayerbot.IterationsPerTick`](#aiplayerbotiterationspertick) | `100` | Maximum action evaluation iterations allowed per bot per world tick. |
| [`AiPlayerbot.MaxWaitForMove`](#aiplayerbotmaxwaitformove) | `3000` | Timeout in milliseconds to wait for a movement arrival before expiring. |
| [`AiPlayerbot.RemoteCommander`](#aiplayerbotremotecommander) | `0` | Enables remote commander commands for leading bot-only parties from afar. |
| [`AiPlayerbot.RemoteCommanderViewMs`](#aiplayerbotremotecommanderviewms) | `1000` | Milliseconds between visual perception updates sent to remote commanders. |

### Recommended Core Settings (`mangosd.conf`)

| Setting | Recommended | What it does |
| :--- | :---: | :--- |
| [`CleanupTerrain`](#cleanupterrain) | `0` | Keeps extracted continent terrain in memory, eliminating 2-second map stalls. |
| [`PlayerSave.Interval`](#playersaveinterval) | `300000` | Increases character save interval to 5 minutes to avoid mass write waves. |
| [`DynamicRespawn.MaxReductionRate` / `MinRespawnTime`](#dynamicrespawnmaxreductionrate--dynamicrespawnminrespawntime) | `0.75` / `15` | Speeds up mob respawn rates in crowded bot starter and grinding zones. |
| [`LootsLogFile` / `CharLogFile`](#lootslogfile--charlogfile) | `""` | Disables unrotated core character and loot log files to save disk space. |

## Settings

### `AiPlayerbot.DisableActivityPriorities`
Controls whether distant bots without nearby players are throttled or kept fully active.
**Default:** `1` · **Values:** `0` throttling on, `1` full activity · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Governs how the server handles bots roaming alone in empty zones:

- `1`: Default behavior. Every bot's AI runs at full capability regardless of whether a human player is nearby. All bots remain active, level, and gather naturally.
- `0`: Opt-in throttling mode. Bots near human players, in combat, in instances, or grouped with players remain fully active. "Alone" bots have their update rate significantly reduced.

All bots remain logged into the world in either mode; only their AI decision frequency is throttled.

</details>

### `AiPlayerbot.botActiveAlone`
Percentage of isolated bots kept fully active when activity throttling is enabled.
**Default:** `10` · **Values:** percentage (0..100) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When `DisableActivityPriorities = 0`, this setting defines what percentage of "alone" bots (bots with no human player nearby or in an empty zone) are selected to run full updates. The active subset rotates approximately 1% per minute.

For example, with 20 bots in an empty world, approximately 2 bots will be actively moving and grinding at any given moment.

</details>

### `AiPlayerbot.ForceActiveWhenNearPlayer`
Forces bots visible to human players to always run at maximum reaction rates.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Reserved: bots within human visibility range already run at full update frequency, so this flag changes nothing today. Leave it at `0`.

</details>

### `AiPlayerbot.PoolTickBudgetUs`
Microsecond execution budget ceiling per world tick for processing pool bots.
**Default:** `22000` · **Values:** microseconds (1000..100000, or 0) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Defines the time budget allocated for updating random pool bots during each server world tick (22,000 microseconds = 22 milliseconds).

Player-owned bots and companions hired by online players always update first, on every tick, and are completely exempt from this budget. The random pool runs afterward as one turn queue, most-overdue-first with bots near real players ahead; bots it does not reach run first on the next tick. The budget is checked between bots so a single pass can overshoot by one bot. Setting either budget to `0` disables the whole combined budget.

</details>


### `AiPlayerbot.PoolNearPlayerYd`
Yards around a real player whose pool bots run ahead of the rest when the budget cuts the pass.
**Default:** `0` · **Values:** yards (0..N; 0 off) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Due pool bots on the same map and instance within this many yards of a real (network-session) player run first, most overdue first among themselves; the rest keep today's most-overdue order and run after, never dropped, so a bot next to you answers at once (for example it starts its next task right after arriving) while distant bots just wait a little longer. Combat, teleport, death and battleground situation caps still apply inside each group.

Costs nothing measurable: player spots per map are cached once per tick and the radius check is squared 2D distance from positions the server already tracks.

Off by default: with it off every bot is equally late, so distant bots act as smoothly as the ones you see. Turn it on (for example `80`) only for a large pool on a machine that cannot keep up; bots outside the radius then wait longer. If bots still feel slow, raise `PoolTickBudgetUs` first or run fewer bots.

</details>
### `AiPlayerbot.PoolPassiveSleep`
Lets inactive pool bots wait their own passive delay for the next turn instead of being looked at every 3 seconds.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

With activity throttling on (`DisableActivityPriorities = 0`), a bot the activity gate runs as inactive asks to think again after `AiPlayerbot.PassiveDelay` (10 s). The turn queue used to cap every out-of-combat bot at 3 s, so those bots took about three times the turns they asked for, and those turns came out of the same budget as fights and bots near players.

With this on, such a bot is scheduled as *passive* and may wait up to 10 s. It is due at once when it is pulled into combat, dies, starts a teleport, receives a chat order (whisper, party, raid) or a request (group or guild invite, trade, duel, resurrection, summon), or a real player comes within `PoolPassiveWakeYd`. A bot with a real player inside that range is never passive.

A bot on a flight path sleeps the same way, whoever is near, and is due at once when it lands: the core flies it and nothing can reach it in the air. That part works with `DisableActivityPriorities = 1` too.

Apart from flights it has no effect while `DisableActivityPriorities = 1`, because no bot is inactive then. Compare `passiveBots`, `passiveTurns`, `otherLateAvgMs` and `combatLateAvgMs` in `BOTPERF` with the setting on and off.

</details>

### `AiPlayerbot.PoolPassiveWakeYd`
Yards around a real player inside which no pool bot sleeps passively.
**Default:** `200` · **Values:** yards (0..N) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Same map and instance, 2D distance. Keep it above the distance at which a player can see a bot, so a bot in view is never on the 10 s cadence. `0` means a nearby player neither prevents nor ends passive sleep.

</details>

### `AiPlayerbot.PoolTravelLegSleep`
Lets an active pool bot on a long trip wait for its travel leg to be walked instead of looking around every 3 seconds.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

A trip is walked or ridden in legs of about 150 yards, each one core spline. A turn that runs while a leg is being walked finds nothing to do for the trip, yet `MaxWaitForMove` (3 s) woke the bot four to seven times per leg. With this on, a pool bot travelling alone (not in a group), with no real player within `PoolPassiveWakeYd`, out of combat and outside battlegrounds, asks to be woken when the leg is nearly done (1.5 s before its end, so the next leg chains without a stop), at most 10 s later. An attack, a chat order, a request, a real player coming within range, or its movement being stopped (knockback, root, a fall) wakes it at once.

What changes for such a bot: it looks around for things on the way (a mob to grind, a corpse to loot, a buff to renew) about every 10 s instead of every 3 s. Bots within range of a real player are untouched. Needs `PoolPassiveSleep = 1`. `cruisingBots` in `BOTPERF` counts the bots sleeping through a leg.

</details>

### `AiPlayerbot.CombatTickBudgetUs`
Microsecond execution budget ceiling per world tick for processing bots in combat.
**Default:** `15000` · **Values:** microseconds (1000..100000, or 0) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Combines with `PoolTickBudgetUs` to form the overall module execution ceiling per server tick (the two values are added). The pool runs as one turn queue under this combined budget; combat turns are ordered by the scheduler's urgency (combat has a 400 ms cap, so combat bots naturally sort first when late).

Setting this to `0` disables the whole combined budget, so all pool turns run.

</details>

### `AiPlayerbot.PoolBudgetWhenTickOverMs`
Latency threshold in milliseconds where per-tick time budgets begin to throttle pool turns.
**Default:** `0` · **Values:** milliseconds (0..N) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Specifies when the tick budget engages based on previous world tick latency:

- `0`: Budgets apply to every tick (recommended). The automated self-tuning controller reclaims unused budget on healthy ticks automatically.
- `>0`: Budgets only engage when the previous world tick exceeded this duration in milliseconds (for example `150`).

</details>

### `AiPlayerbot.TargetWorldTickMs`
Target world tick duration in milliseconds used by the automated self-tuning budget controller.
**Default:** `100` · **Values:** milliseconds (0..N) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

On every tick, the controller feeds the measured world tick through an exponential moving average (window 8) and dynamically scales the effective pool budgets:

- If the smoothed reading exceeds `TargetWorldTickMs + 10 ms`, budgets shrink fast (x0.7 per tick) — but only when the pool turns are what keep the tick over the line. If the core and other services alone keep the tick over, budgets hold instead of starving bot logic.
- If the smoothed reading is at or under the target, budgets grow back slowly (+1 ms per tick) up to their configured ceilings.

Setting this to `0` disables dynamic adjustment and locks budgets to static ceilings.

</details>

### `AiPlayerbot.ValueRefreshAtInterval`
Refreshes cached AI sensory values at their full configured interval instead of half-intervals.
**Default:** `0` · **Values:** `0` half-interval, `1` full interval · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Bots access world data (targets, inventory, quest states) through cached AI values. By default (`0`), caches refresh after half their interval (for example, a 2-second value refreshes every second).

Setting this to `1` refreshes values only after their full interval elapses, cutting calculation overhead by up to half for eligible values. Critical combat and situational values remain on legacy rapid refresh cycles: attackers and attacker counts, aggro, possible attack targets and all targets, nearest adds, stealthed units, possible triggers, damaging traps, boss target, AoE heal, the single-enemy-player value, free-move values, and grind target.

To evaluate performance gains safely, compare `BOTPERF` metrics (`usPerTurn`, `passUs`, and `turnLateAvgMs`) under each setting and verify bot combat responsiveness.

</details>

### `AiPlayerbot.TravelPickBudgetUs`
Microsecond budget ceiling per bot visit for calculating long-distance travel destinations.
**Default:** `4000` · **Values:** microseconds (0..N) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Bounds the CPU time spent evaluating candidate travel destinations for a single bot during an AI pass. If candidate evaluation exceeds 4,000 microseconds (4 ms), the calculation pauses and resumes on the bot's next update pass.

This bounds worst-case single-bot latency, preventing expensive path evaluations from creating tick latency spikes. Setting this to `0` runs the entire destination search in a single pass.

</details>

### `AiPlayerbot.BotTurnDeadlineMs`
Milliseconds one pool bot's turn may spend on its travel pick, route search, travel move, rpg move or corpse run before it stops and goes on next turn.
**Default:** `20` · **Values:** milliseconds, `0` off · **Restart:** not needed (`.reload config`)

<details>
<summary>How it works in detail</summary>

Applies to random-pool bots only, not a party bot under a real player. When a turn passes the deadline inside one of those steps, the step stops and the bot picks it up on its next turn. A stop is not a failure: no unstuck, no park, no no-path mark and no fail count.

After 3 stopped turns in a row, the next turn runs without a deadline, so a bot with a long route still gets through. A turn that stopped or ran past the deadline gets no follow-up step that tick.

With `AiPlayerbot.BotPerfHost = 1`, the 30 s report adds a `BOTPERF turnDeadline` line (`cappedTurns=`, `abortedTurns=`, `deadlineAborts=<route>/<pick>/<move>`, `deadlineGraceTurns=`, `overrunTurns=`, `overrunNoFollowUp=`, `rpgStops=`, `graceMs=`, `graceRanOut=`, `setAside=`). `graceMs=` is the live `AiPlayerbot.BotTurnGraceMs`; `graceRanOut=` and `setAside=` stay 0 while it is 0. The line is not printed when `BotTurnDeadlineMs` is `0`. `rpgStops=` counts the rpg target lists that `AiPlayerbot.RpgTargetYield = 1` cut short because the turn was past `BotTurnDeadlineMs`; it is not an abort, and it prints 0 with the setting off.

The 20 ms default comes from the R158 A-B test: world ticks of 200 ms or more fell from 12 to 1 and the worst went from 286 to 201 ms, with no deadline reason in any failure.

</details>

### `AiPlayerbot.BotTurnGraceMs`
Limits the turn a pool bot gets without a deadline after 3 stopped turns in a row (see `AiPlayerbot.BotTurnDeadlineMs`).
**Default:** `0` (no limit) · **Values:** milliseconds, `0` off · **Restart:** not needed (`.reload config`)

<details>
<summary>How it works in detail</summary>

With `0` that turn runs as long as its searches take. With a limit, its travel pick, route search and moves stop when the limit has passed. Set it above `BotTurnDeadlineMs`, or the turn gets no more time than the ones before it. No effect when `BotTurnDeadlineMs` is `0`.

The target whose search was cut short is not tried again at once, or the same long search would start over every few turns. A candidate in the travel pick is judged `no route (turn limit)` for 5 minutes. A travel target the bot already had is dropped and blocked for 5 minutes, and `bot_events.csv` gets a `TravelTargetSetAside` row with its purpose and distance. An rpg target is dropped like one with no way to it, and a ghost on its corpse run goes on to the spirit healer check. A target whose search only started late in such a turn is set aside too.

On the `BOTPERF turnDeadline` line, `graceRanOut=` counts these turns that hit their limit (they are not in `abortedTurns=`, but the searches they stopped are in `deadlineAborts=`), and `setAside=` counts the targets set aside.

</details>

### `AiPlayerbot.MoveLegBudgetMs`
Limits the time a bot's short move may spend asking the navmesh for legs.
**Default:** `0` (no limit) · **Values:** milliseconds, `0` off · **Restart:** not needed (`.reload config`)

<details>
<summary>How it works in detail</summary>

A short move asks the navmesh for its path leg by leg, up to 40 legs, all in one turn. With a limit the walk always finishes its first leg. After that it stops once the time is used up, and the bot walks the part found and plans on from there. Checks that only ask whether a place can be reached are not limited, because a part found would read as "no".

With `AiPlayerbot.BotPerfHost = 1`, the 30 s report has a `BOTPERF moveLegs` line, also when the limit is `0`: `budgetMs=`, `walks=` (short moves that asked for legs), `legMaxMs=` (the longest single leg, which the limit cannot cut), `legsMax=` (most legs in one walk), `walkMaxMs=` (longest walk) and `stoppedEarly=` (walks the limit ended). All counts are 0 when no bot made a short move.

</details>

### `AiPlayerbot.RouteReachKeep`
A route search that finds no way keeps its list of the nodes it could reach, so the same plan does not search for end nodes outside it. Read from `aiplayerbot.conf`, else `tortoise_bots.conf`.
**Default:** `0` (off) · **Values:** `0` off, `1` on · **Restart:** not needed (`.reload config`)

<details>
<summary>How it works in detail</summary>

A route plan tries up to 5 end nodes from up to 5 start nodes. A search that finds no way has been to every node the bot can get to from that start node, and an end node that is not among them needs no search. That list was dropped when the search had refused a flight the bot could not pay, or a node with no known way to the goal's map, because another goal could have got past those. A bot with little money then ran all 25 searches in one turn.

With `1` the list is finished instead: from each node refused for one of those two reasons it goes on over every link the bot can use, as if any flight were paid for and any map were fine. The list then holds at least every node the bot could get to, so an end node outside it can be skipped. One inside it still gets its own search, so no route is lost. When the goal is inside a dungeon the list is dropped as before.

With `AiPlayerbot.BotPerfHost = 1`, the 30 s report has a `BOTPERF routeReach` line, also with `0`. It counts the searches that found no way by why their list could or could not be kept: `sameForAny=` (kept, as always), `price=`, `noWayToMap=`, `priceAndMap=` (dropped with `0`, finished with `1`) and `dungeonGoal=` (always dropped). `keep=` is the live setting, `finished=` the lists finished, `finishMaxMs=` the longest time that took, and `pairsSkipped=` the searches saved, including those saved by lists that were always kept. With `1` each start node gets one list per route plan, so a later failed search from it is not counted again. All counts are 0 when no search failed.

</details>

### `AiPlayerbot.AsyncTravelPartitions`
Enables asynchronous partitioning for world travel destination lookups.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Spreads long-range travel destination evaluations across partitioned background passes.

Keep `0` on cores without concurrent terrain loading; only enable on cores with concurrent terrain support to avoid crashes.

</details>

### `AiPlayerbot.ThinkThreads`
Worker threads that take heavy bot "think" work off the world tick. Read from `aiplayerbot.conf`, else `tortoise_bots.conf`.
**Default:** `0` (off) · **Values:** `0`-`8` threads · **Restart:** needed

<details>
<summary>How it works in detail</summary>

The per-tick budget (`PoolTickBudgetUs`, `TargetWorldTickMs`) can only stop between bot turns, so one slow turn still stretches the world tick. The think pool runs such work on its own threads instead: the world thread hands a job a plain-data copy of what it needs, a worker computes the answer, and the bot reads it on a later turn. A job never touches a live player, creature or map.

What runs there today: the travel destination search (the search behind `AsyncTravelPartitions`). It reads terrain (area lookups), so the pool takes it only when the core loaded all terrain at startup and never unloads it: `Terrain.Preload.Continents = 1`, `Terrain.Preload.Instances = 1` and `GridUnload = 0` in `mangosd.conf`. Without those the pool starts but the search runs as before (inline, or on its own thread with `AsyncTravelPartitions = 1`), and the startup log says so. When the pool queue is full (16 jobs per thread) a search also runs as before.

Each `BOTPERF` window adds a `BOTTHINK` line while the pool runs: `launched`, `ran`, `refused` (queue full), `dropped` (never started, shutdown), `queuedMax`, and the queue wait and worker run time (`waitAvgUs`, `waitMaxUs`, `runAvgUs`, `runMaxUs`).

</details>

### `AiPlayerbot.TravelRouteCheckNodesOnly`
Makes the travel pick's route-safety check plan only the travel-node route, without asking the navmesh for walks. Read from `aiplayerbot.conf`, else `tortoise_bots.conf`.
**Default:** `0` (off) · **Values:** `0` off, `1` on, `2` on with a shadow sample · **Restart:** not needed (`.reload config`; verdicts already cached stay up to 5 minutes)

<details>
<summary>How it works in detail</summary>

When a bot picks a travel destination, each new candidate's route is checked for zones above the bot's level and for hostile towns (cached five minutes per bot and place). The check looks at the travel nodes of the route and the legs between them. With `0` it gets that route from the full route planner, which also asks the navmesh for the walk from each of up to five end nodes to the target and from the bot to the first node. Those walks cost up to about 100 ms each and are not used by the check, so one check could take 240-300 ms of the world tick.

With `1` the check takes the same nearest five start and end nodes in the same order, and the first pair the node search joins is the route; no navmesh walk is asked. The verdict can differ when an end node's walk to the target would have failed: the check then judges the node route instead of the straight line. The route the bot then walks is planned as before. `BOTPROF` shows the check as `route nodes only`.

With `2` the check works as with `1`, and one check in 20 also runs the old full check for the same candidate, only to compare. Whenever the two verdicts differ, a `ROUTECHECK differ` line names the bot, both places, the distance, each route (empty or not) and verdict, how far the node route's last node is from the target (`tailYd`), and each blocker. Every 25 samples a `ROUTECHECK summary` line gives the totals: `sampled`, `differ`, `looser` (nodes-only passed what the full check refused), `looserFullEmpty` (of those, the full route was empty, so the old check judged the straight line the bot then walks), `stricter`, `stricterFullEmpty` (stricter verdicts where the full route was empty: every end node's walk to the target failed, so the old check judged the straight line; the target itself cannot be walked to from the nodes), `startWalk` (whether `TravelRouteCheckStartWalk` is on) and that check's counts over all checks: `walksAsked`, `walksSkipped` (joined pairs passed over for their start node) and `walksAllFailed` (checks where no start node could be walked to, which judge the first joined route as before). A `ROUTECHECK walks` line follows each summary: `passAt` counts passing walks by their place in the check (1st/2nd/3rd/4th/5th walk), then `budget` and `budgetStops` (see `TravelRouteCheckStartWalkBudget`).

</details>

### `AiPlayerbot.TravelRouteCheckStartWalk`
Makes the nodes-only route-safety check (`TravelRouteCheckNodesOnly` 1 or 2) pass over a start node the bot cannot walk to, as the full route planner does. Read from `aiplayerbot.conf`, else `tortoise_bots.conf`.
**Default:** `0` (off) · **Values:** `0` off, `1` on · **Restart:** not needed (`.reload config`)

<details>
<summary>How it works in detail</summary>

The full planner takes a joined start and end node pair only when the bot can walk to the start node; nodes-only took the first joined pair. In the A/B of 2026-12-17, 7 of 31 stricter verdicts were a node route through a start node the bot could not reach (a level-16 bot in Coldridge Valley refused six destinations for a route through Northwind). With `1` the check asks the walk to each start node once per check, from the same kept walks the planner uses (by bot spot and node, to a tenth of a yard), and skips a pair whose start node fails, and that start node for the rest of the check. The end walks (up to about 100 ms each) are still not asked. If no start node can be walked to, the first joined route is judged as before. `BOTPROF` shows a walk not found in the kept walks as `route nodes only start walk asked`. No effect when `TravelRouteCheckNodesOnly` is `0`.

</details>

### `AiPlayerbot.TravelRouteCheckStartWalkBudget`
Caps how many start walks one nodes-only route-safety check asks (`TravelRouteCheckStartWalk` on). Read from `aiplayerbot.conf`, else `tortoise_bots.conf`.
**Default:** `0` (no limit) · **Values:** `0` to `5` · **Restart:** not needed (`.reload config`)

<details>
<summary>How it works in detail</summary>

In the think A/B of 2026-12-17 the start walk was asked 5,202 times over 3,500 checks and failed 1,957 times. A failed walk sends the check on to the next start node's node search and walk, so a check whose walks all failed paid for up to five of each (`route nodes only` max went from 54 to 164 ms). With a budget of `n`, a check whose `n` walks failed stops before the node search of a start node it has not walked to (it would need walk `n+1`) and judges the first joined route, the same answer it gives when every walk fails. Those checks are counted as `budgetStops` on the `ROUTECHECK walks` line, and `passAt` shows how many passes came at each walk, so a run with `0` shows what a budget would cut. No effect when `TravelRouteCheckStartWalk` is `0`.

</details>

### `AiPlayerbot.TravelRouteCheckFarNoRoute`
Makes the nodes-only route-safety check (`TravelRouteCheckNodesOnly` 1 or 2) refuse a target on the same map more than 3,000 yd away when no node route reaches it. Read from `aiplayerbot.conf`, else `tortoise_bots.conf`.
**Default:** `0` (off) · **Values:** `0` off, `1` on · **Restart:** not needed (`.reload config`)

<details>
<summary>How it works in detail</summary>

With no node route, the check judges a same-map target on the straight line, so such a target can be picked. Over 3,000 yd the move plan then asks the nodes first and, with no route, makes an 8-leg direct try. In the think A/B of 2026-12-17 one side made 338 of those tries (7.6 s, max 106 ms) and none reached the target; over both sides it was 1 in 469. With `1` the check refuses that target (blocker `no node route over 3000 yd`). Targets nearer than 3,000 yd are judged as before. `BOTPROF` shows why far plans fall to the direct try (`count far direct try after no link`, `end walk`, `start walk`, `hearth route`, `other`); only `no link` is what this switch can prevent. With `TravelRouteCheckNodesOnly` `2` the `ROUTECHECK walks` line adds `farNoRoute`, `farNoRouteRefused`, and from the shadow sample `farCandSampled` and `farCandHearth`: targets this switch refuses (or would refuse, when it is `0`) and those of them the full planner would reach by hearthstone. If that share is not small, a ready hearthstone needs an exemption. The refusals show as `stricter` in the shadow sample (`stricterFullEmpty` unless the full planner found a hearthstone route). `GuildOrderSources` uses the same check for zone reachability, so a far zone with no node route counts as unreachable there too. No effect when `TravelRouteCheckNodesOnly` is `0`.

</details>

### `AiPlayerbot.GrindPathCheckCap`
Bounds the path checks of the grind target pick. Read from `aiplayerbot.conf`, else `tortoise_bots.conf`.
**Default:** `0` (off) · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

The grind pick checks that the bot can walk to the mob it picked. When nothing is in its normal range and it has no journey, an idle masterless bot also looks up to 150 yd for the nearest mob it can fight, and checks the walk to each candidate nearer than its best so far, in the order the grid lists them. Each check chains up to 40 pathfinder steps while a step still gets closer, which is the dearest answer for a mob the bot cannot reach; a bot that could reach none of its candidates paid it for all of them (the `grind target` value took up to 0.75-0.95 s of one bot's turn in the think A/Bs of December 2026).

With `1` each check takes at most four steps, and the idle fallback sorts its candidates nearest first, asks the danger gates and then the walk, and takes the first that passes, after at most three walk checks. The pick is the same as before whenever one of the nearest three safe candidates can be reached in four steps. `BOTPROF` shows the checks as `grind pick path check` and `grind fallback path check` (with either value), and a fallback that gave up after three as `count grind fallback path checks capped`.

</details>

### `AiPlayerbot.FleeStepCap`
Spreads a bot's search for a place to flee to over several turns. Read from `aiplayerbot.conf`, else `tortoise_bots.conf`.
**Default:** `0` (off) · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

A bot that has no real player as master steps away from its attackers: it asks up to nine headings, straight back first, and takes the first landing it can see, can walk to and gets a move for. The walk check chains up to 40 pathfinder steps, each of which can search the navmesh three times, and a landing the bot cannot reach is the dearest answer. On broken ground one bot could ask all nine in one turn, and again a few seconds later.

With `1`:
- No further walk check starts once the flee has taken 8 ms of the turn. The first one always runs, so each turn gets at least one heading further. The bot fights for the rest of that turn, as it does after a search that found nothing, and the next turn goes on with the heading that was not asked. That holds for 10 s, for the same attacker, while the bot has moved less than 1.5 yd and the direction away from its attackers has turned less than 22.5 degrees; otherwise the search starts over at straight back.
- A walk check takes at most two pathfinder steps. A landing is 8 to 16 yd away; one that only a long detour reaches is refused.
- A landing the bot could not walk to is not asked again for 10 s from the same place (1.5 yd).
- The run to a group member, which comes first, tries no further side of the member once it has taken 8 ms. If it found no way by then, the step away is used alone for 2 s.

One walk check or one move is never cut short, so a turn can still take 8 ms plus one of each. A bot led by a real player, and a flee from a real player, use another search that this setting does not touch.

The `flee searches` line and the flee part of the slow turn line (see [Logging](logging.md)) are written with either value.

</details>

### `AiPlayerbot.JumpSearchSpots`
Limits how many spots a bot tries in one turn when it looks for a place to jump from. Read from `aiplayerbot.conf`.
**Default:** `0` (the old search) · **Values:** `0` to `99` · **Restart:** not needed, `.reload config`

<details>
<summary>How it works in detail</summary>

A bot that chases a target, follows its master or heads for a battleground spot may look for a place to jump from (`JumpChase`, `JumpFollow`). It tests jumps from where it stands, then from up to 99 random spots around it, then along the walk path. Each jump test looks in about nine directions, and a search that found nothing took 50 to 61 ms of one turn.

Above `0`:
- The bot asks for the walk to the target first. If there is one of 20 yd or less it does not search, because such a jump is refused after the search anyway.
- It tries at most this many random spots, and asks for at most five times as many random points to find them.
- Along the walk path it makes at most this many jump tests.
- The tests from where it stands stay. The bot looks again a few seconds later, at other random spots.

A player's jump command (`tome`) keeps the old search. Fewer spots make shorter turns, more find a jump sooner.

The `jump searches` line (see [Logging](logging.md)) is written with either value.

</details>

### `AiPlayerbot.EliteAvoidRetrySec`
How many seconds a bot waits after it found no way away from an elite, before it looks again. Read from `aiplayerbot.conf`.
**Default:** `0` (looks again on its next turn) · **Values:** `0` to `600` · **Restart:** not needed, `.reload config`

<details>
<summary>How it works in detail</summary>

A bot that steps away from a dangerous elite tries five directions: straight away, then to the sides. Each one is a full route plan of 10 to 55 ms. A bot in a cave with the elite behind the rock found no way in any of them and tried all five again about once a second, 53 to 70 ms each time.

Above `0`:
- After a failed direction the turn stops when it has used `BotTurnDeadlineMs` (at `0` it does not stop). The next turn goes on with the next direction, or starts over when it is another elite, the bot moved 5 yd or more than 10 seconds passed. The first direction of a turn is always tried, so one turn can still take as long as one route plan.
- When all five failed, the bot does other things for this many seconds. The wait ends early when the bot moved 5 yd, when it is another elite, or when the elite came 5 yd nearer.
- In a fight a stopped search lets the bot fight on in the same turn.

The `elite step away` line (see [Logging](logging.md)) is written with either value.

</details>

### `AiPlayerbot.RpgRelevanceCache`
Makes the rpg target pick work out once per pick what is the same for all its candidate targets. Read from `aiplayerbot.conf`, else `tortoise_bots.conf`.
**Default:** `0` (off) · **Values:** `0` off, `1` on, `2` on with a shadow sample · **Restart:** needed

<details>
<summary>How it works in detail</summary>

To score a nearby npc, object or player as an rpg target (up to 50 per pick), the pick looks for the most relevant rpg action that would fire there. With `0` it does that from scratch for every candidate: it lists all strategies, builds each enabled rpg strategy's trigger list, looks every trigger and action up by name and frees the list again. It also searches the bags for quest items, asks what the bot can craft, and goes through all players nearby to count the bots that have this target.

With `1` these are worked out once per pick, when a candidate first needs them: the trigger list, the quest items, what can be crafted and the number of bots per target. Only triggers that lead to an rpg action are kept, the best first. Per candidate they are asked from the best down, and the first that fires gives the score, so the rest are not asked. The score is the same. When two actions of the same score would fire, the reason named in debug lines can be the other one. A bot that looks for a new player to greet first asks whether a real player is near (sight distance plus 10 yards), and searches the crowd only then. An invisible game master alone does not count as near; with another real player or a test anchor near they can still be greeted, as before. `BOTPROF` shows `rpg relevance build` and `rpg relevance eval`, and inside the eval each trigger's own time in a line `rpg eval <trigger>`.

With `2` the pick works as with `1`, and one candidate in 20 is also scored once more the new way and twice the old way, only to compare. Whether a quest item can be used on a target counts one time in 21 by a roll. In these extra runs the roll is always won. No other dice change a pool bot's score; a bot with the strategy `rpg player` still rolls for trading with or enchanting for a player, so its rows don't count. The selected target and the reason are put back afterwards. An `RPGCACHE differ` line names the bot, the target's entry and the three scores when they are not all equal (`itemUsable=1`: a quest item could be used there). Every 50 samples an `RPGCACHE summary` line gives the counts since the server start:

- `sampled`: Candidates scored both ways.
- `differ`: The new score was another one, and the old way agreed with itself. Should be `0`.
- `oldSelfDiffer`: The two old runs gave different scores, so the candidate says nothing.
- `itemUsable`: Candidates on which the new way found a quest item that could be used.
- `botsSampled`, `botsYes`, `botsDiffer`: One question in 20 "do too many bots have this target" asked both ways with the same limit, how often the old way said yes, and how often the answers differed. A bot that changes its target during the pick can make a difference.

</details>

### `AiPlayerbot.ShortWalkGuardsFirst`
A bot that found no trip looks at up to four random places 20 to 50 yards away for a short walk. `0` plans the path to the place first and then asks whether guards close it for the bot. `1` asks the guards first, which is a look in a list, so no path is planned to a place where the bot may not stand. The bot takes the same walks either way, with one exception: a path search also loads the navmesh squares around it. With `1` that search is missing at a guarded place, so a later place in a square that is not loaded yet is skipped.
**Default:** `0` (off) · **Values:** `0` off, `1` on · **Restart:** not needed (`.reload config`)

With `BotPerfHost = 1`, a `BOTPERF shortWalk` line comes about every 30 s, also at `0`: `guardsFirst` the setting, `places` asked about, `paths` planned, `pathUs` their time together, `guarded` places that guards close, `walks` that began. At `0` the guards are only asked about places that had a path, so `guarded` is the least number of paths that `1` would save, and it can not be compared with `guarded` at `1`. Compare `paths` per place, `walks` per place and places per window instead. Leave out the window in which the setting changed.

### `AiPlayerbot.LeaseScanWhenDue`
A lease says what keeps a bot busy: grinding, parked, a queue, a trade. Some have an end. `0` looks at every lease in each world update to find the ones that ended. `1` remembers the earliest end and looks only when that has passed. A lease ends at the same update either way.
**Default:** `0` (off) · **Values:** `0` off, `1` on · **Restart:** not needed (`.reload config`)

With `BotPerfHost = 1`, a `BOTPERF leases` line comes about every 30 s, also at `0`: `scanWhenDue` the setting, `leases` held now, `updates` of the world, `scans` looks at all leases (at `0` one per update), `ends` leases that ended by their time, `late` those that ended later than the first update after their time, `overdue` leases still held now although their time is over. `late` and `overdue` should be `0`; `late` only says something when `ends` is above `0`. Leave out the window in which the setting changed. The time is in the `BOTPERF host` line as `leases`.

### `AiPlayerbot.SettledBotSlices`
Each world update looks at every bot to see whether it logged in, left, changed maps or was taken over by a player. With `8`, one bot in eight gets the whole look in an update. The others are only asked whether they are still attached and in the world. A bot that is logging in, leaving or changing maps always gets the whole look, so these are seen as fast as before.
**Default:** `0` (all bots) · **Values:** `0` or `1` all, `2` to `64` slices, try `8` · **Restart:** not needed (`.reload config`)

With `BotPerfHost = 1`, a `BOTPERF slices` line comes about every 30 s, also at `0`: `settled` the setting, `updates` of the world, `looks` whole looks, `glances` bots that were only asked, `hidden` whole looks that found something wrong with a bot the short question calls fine. `hidden` should be `0`, and it counts at `0` too, so that shows beforehand whether the short question is enough. The time is in the `BOTPERF host` line as `botsLoop`.

### `AiPlayerbot.RandomBotSlices`
The pool service goes round all its bots once per `RandomBotUpdateInterval` (at least once a second): level, clean-up, strategy and gear timers, timed logout. At `0` all in one update. With `10`, a tenth of the bots after each tenth of that time. A bot always belongs to the same part, by its guid, so each comes once a round, also when bots come and go. Its timers count its own time since the last visit. Logins and the count of the pool stay once a round, so the place of a bot that was logged out is filled up to a round later than at `0`.
**Default:** `0` (all at once) · **Values:** `0` or `1` all at once, `2` to `64` parts, try `10` · **Restart:** not needed (`.reload config`)

In the `BOTPERF slices` line: `randomBots` the setting, `visits` at a bot, `gapMinMs` and `gapMaxMs` the shortest and longest time between two visits at the same bot, `sliceUsMax` the longest time for one part (at `0` for all bots). Both gaps should be near the length of a round. An update of half a round or longer runs several parts at once and leaves shorter and longer gaps behind; leave such a window out, and the one in which the setting changed. Whether the setting helps shows in the `BOTPERF host` line, in the maximum of `randomBot`, the whole service. Parts of it that the setting does not spread: `randomPrices` (the copy of the auction prices, every `AuctionPriceRefreshInterval`, so not in every line), `randomCreate` (new characters) and `randomUpkeep` (who is there, logins).

### `AiPlayerbot.ActionPickCache`
Fills a bot's list of possible actions (the queue) each turn with less work and the same result, together with `AiPlayerbot.ActionPickSkipTriggers`. Read from `aiplayerbot.conf`, else `tortoise_bots.conf`.
**Default:** `0` (off) · **Values:** `0` off, `1` on · **Restart:** not needed (`.reload config`)

<details>
<summary>How it works in detail</summary>

- **`ActionPickCache`:** the engine remembers the action behind each name. An action that is already in the queue is found before anything is built for it. The default actions of all strategies are one list, made again when the strategies change.
- **`ActionPickSkipTriggers`:** a chat command or packet trigger can only fire after its event came in, so until then it is not checked. The actions of a trigger that fired are read from its own list instead of a copy.
- **`ActionPickCompare = 1`:** for tests only, it costs time. Each step that fills the queue is also done the old way on a copy, and the two are compared: order, name, action, relevance, event, "skip prerequisites" mark and age, and whether anything was queued. Set the two switches to `1` first: with both at `0` the old way is compared with itself. Leave out the window in which a setting changed.
- **`ActionPickCompare = 2`:** for tests only, it costs time. After each decision of the combat, non-combat and dead engines, the same triggers and default actions are queued again on copies of the queue, in four ways in changing order: old, `ActionPickCache` alone, `ActionPickSkipTriggers` alone, both. The two switches themselves can stay at `0`. The turn profile does not see these extra rounds, except as one line `engine pick compare`. Don't read speed from any other line while `ActionPickCompare` is on.

With `BotPerfHost = 1`, a `BOTPERF actionPick` line comes about every 30 s, also with all three at `0`:

- `cache`, `skipTriggers`, `compare`: The three settings.
- `passes`: Passes over the triggers of one engine (combat, non-combat, dead or reaction).
- `pushes`, `duplicates`: Actions newly queued, and actions asked for while they were queued already. Actions put back while the bot picks count too, actions queued by a command don't.
- `skipped`: Chat and packet triggers left out. `0` with `ActionPickSkipTriggers = 0`.
- `queueTurns`, `queueAvg`, `queueMax`: Turns counted, and the length of the queue before the bot picks from it.
- `cmpCombat`, `cmpNonCombat`, `cmpDead`, `cmpReaction`: Passes compared, by engine. `cmpDungeon`: how many of them in a dungeon or raid; `cmpTown`: resting in a city or an inn. All `cmp` fields are `0` unless `ActionPickCompare = 1`.
- `cmpSteps`: Everything compared: the passes, the default actions, and the actions queued while the bot picks.
- `cmpDiffer`, `cmpSkippedFired`, `cmpMarks`: Steps with a different queue, skipped triggers that would have fired, and actions with the wrong reaction mark. All three should be `0`, and that only counts with `cmpSteps` above `0`. `cmpSkippedFired` can only rise when a trigger class is marked wrongly in the code. The first 5 of each kind per window also get a `BOTPERF actionPick differ` line.

With `ActionPickCompare = 2`, a line `BOTPERF actionPickTime` per window:

- `decisions`: Decisions timed in all four ways. `interrupted`: left out because one way took over 1 ms, so something else ran in between.
- `oldNs`, `cacheNs`, `skipNs`, `bothNs`: Average time of one decision in each way. Only the work the switches change is in it, so compare them with each other, not with the whole turn. Use windows with at least 1,000 decisions. A way is faster beyond the noise when it is below `oldNs` in at least nine of ten windows.

</details>

### `AiPlayerbot.RpgTargetsSkipPlayers`
Stops a travel target without an entry from making every nearby player an rpg target. Read from `aiplayerbot.conf`, else `tortoise_bots.conf`.
**Default:** `0` (off) · **Values:** `0` off, `1` on · **Restart:** not needed (`.reload config`)

<details>
<summary>How it works in detail</summary>

A unit with the same entry as the bot's travel target is always an rpg target. Some travel targets have no entry (`0`), and a player's entry is `0` too, so every player in range matches, hostile ones included. With `1` entry `0` matches nothing. This changes what bots pick, so it has its own switch.

With `BotPerfHost = 1`, a `BOTPERF cheapLookups` line comes about every 30 s, also with `0`. It counts the three lookups that get slower the more units are nearby:

- `skipPlayers`: This setting.
- `craftChecks`, `friendlyChecks`, `rpgTargetsChecks`: Answers given in the window to "can I craft here" (the `rpg craft` trigger, counted only after the bag-space check), `nearest friendly players` and `possible rpg targets`.
- `craftYes`, `friendlyYes`, `rpgTargetsYes`: How many of those were "can craft here", or a list that was not empty.
- `entryZero`: `possible rpg targets` searches by a bot whose travel target has entry 0.
- `playersLetIn`: Players that became rpg targets that way. `0` with this setting on, by design.
- `listsForOther`, `listsForService`, `listsForVendor`, `listsForChoice`, `listsForUseful` (temporary): `possible rpg targets` lists made new, by the question that had them made: another one, the service nearby, a vendor in reach, the choice of an rpg target, and whether that choice is useful.
- `listsServiceAlone` (temporary): Lists made for the service or vendor question that no other question read before they were made anew. Only these would be saved by a smaller search of its own.
- `greetAsked`, `greetNear`: With `RpgRelevanceCache` on: how often bots looked for a new player to greet, and how often a real player or a test anchor was near. Questions, not meetings: one meeting asks at least twice.
- `greetFound`: Meetings: a bot met a real player it had not seen yet.
- `greetMissed`: Only with `RpgRelevanceCache` `2`: nobody was near, but the full search would have found somebody. Should be `0`. A bot near a test anchor always searches, so it can't count a miss: compare away from the anchors. An invisible game master does not count. A player whose connection broke can count for the seconds the character stays in the world.

</details>

### `AiPlayerbot.AsyncMovePlan`
Makes a travel move's long plan (the travel-node route) on a think pool worker instead of in the bot's turn. Read from `aiplayerbot.conf`, else `tortoise_bots.conf`.
**Default:** `0` (off) · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

A long move plan asks the travel-node map for a route. For a grounded bot in the Eastern Kingdoms or Kalimdor that is not on a transport, everything the plan needs to know about the bot (level, team, speeds, gold, flight paths, refused area triggers, hearthstone and teleport spells, place and movement flags) is read once, on the bot's own map thread, when the plan starts. The plan then reads only that snapshot. Other plans read the live bot. `BOTPROF` shows taking the snapshot as `route plan snapshot`.

With `1`, when a travel move needs a new long plan, the bot's turn takes the snapshot and hands the plan to a think pool worker. The bot stands in place while the plan runs; each turn it checks the plan again. When the plan is done the move uses it at once.

It needs `AiPlayerbot.ThinkThreads` > 0 and the terrain preloaded (the pool's `terrainSafe`). Without them, and for anything else, the plan is made in the turn as before. Only these plans go to the pool:
- a travel move (one that may stop at the turn deadline);
- of the bot itself, grounded and not on a transport;
- starting and ending on Eastern Kingdoms or Kalimdor.

A finished plan is dropped, and the move plans in the turn the old way, when:
- the bot changed map or is more than 10 yd from where the plan started;
- the move now goes to another map, or its end moved more than 10% of the move (at least 5 yd);
- the plan is still not done 3 s after the launch (`timeout`), or the pool stopped before it ran (`broken`);
- the plan is done but the bot came back to it more than 60 s after the launch (`expired`);
- the bot died, revived, or got on a transport, flight or taxi since, or the route uses a hearthstone or class teleport the bot can't use any more, or its home changed (`changed`).

The pool's travel graph reads and writes go through the graph cache lock (paths a worker makes go to its own scratch). Every BOTTHINK window a `BOTTHINK movePlan` line gives `launched`, `installed`, `pendingTurns` (turns a bot stood waiting), `stale`, `refused` (pool queue full), `timeout`, `broken`, `waitTurnsMax`, `runMaxUs`, `scratchPaths`, `scratchMax`, `expired`, `changed`, `relaunched` and `gaveUp` (see `AiPlayerbot.AsyncMovePlanRelaunch`), `flagLeft` ("no route yet" marks left by a move that does not wait for its plan, cleared by the next move on that thread), and `lookAgeAvgMs` / `lookAgeMaxMs`: the time from a launch to the bot's first look at the plan on its next travel move, whatever came of it. A bot's turns run late when the server is busy, so this age is mostly that wait, not the planning. `BOTPROF` shows the launch as `route plan pool launch` and a used plan as `route plan installed from pool`.

</details>

### `AiPlayerbot.AsyncMovePlanRelaunch`
How many times in a row a pool plan that came back unusable is asked of the pool again before the bot's turn plans the move itself. Read from `aiplayerbot.conf`, else `tortoise_bots.conf`.
**Default:** `0` · **Values:** number of tries, `0` off · **Restart:** not needed (`.reload config`)

<details>
<summary>How it works in detail</summary>

With `0`, a plan that is `stale`, `timeout`, `expired` or `changed` (see `AiPlayerbot.AsyncMovePlan`) is dropped and the move is planned in the turn, which is the long turn the pool was meant to avoid. With `n`, the same turn hands a new plan to the pool instead, up to `n` times in a row. The count goes on when the bot's goal changes in between, so a goal that keeps changing cannot make it wait without end. After that the turn plans the move itself. A full pool queue (`refused`) and a stopped pool (`broken`) are not tried again.

On the `BOTTHINK movePlan` line, `relaunched` counts the new tries (also in `launched`) and `gaveUp` the moves planned in the turn after the last try. Both print 0 with the setting at `0`.

</details>

### `AiPlayerbot.AsyncMovePlanWaitMs`
How long a bot waits (ms) after a travel move's turn that ended without a route. Read from `aiplayerbot.conf`, else `tortoise_bots.conf`.
**Default:** `0` · **Values:** ms, `0` off (try `250`; kept between `ReactDelay` and `MaxWaitForMove`) · **Restart:** not needed (`.reload config`)

<details>
<summary>How it works in detail</summary>

Such a turn ends when the plan is still with the think pool (`AiPlayerbot.AsyncMovePlan`) or when `AiPlayerbot.BotTurnDeadlineMs` cut the route search short. The action counts as done, so the bot waits as long as that action last said. With `0` that is the wait of its last move, 3 s to about 25 s, in which it stands still although a plan is done in well under a second. With `n` it looks again after `n` ms. The short wait is for that turn only; turns that end some other way wait as before.

On the `BOTTHINK movePlan` line, `waitSet` counts the turns that got this wait (0 with the setting at `0`). A bot now looks sooner, so a plan that waits more than 3 s in the pool's queue is seen as not done: watch `timeout` and `gaveUp` when the queue is long. Searches the turn deadline cuts are tried again sooner too; the longer turn after three of them still ends that.

</details>

### `AiPlayerbot.GenerateItemCaches`
Builds equipment and item candidate database tables on first startup.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

On initial server boot, if the `ai_playerbot_equip_cache` and `ai_playerbot_rnditem_cache` character-database tables are empty, this setting generates them from the loaded item prototypes.

Once generated, the tables are loaded directly from SQL on subsequent restarts. Leave this setting enabled; if disabled with empty tables, bots only fill empty slots from loot.

</details>

### `AiPlayerbot.GenerateTravelNodes`
Builds the bot travel network once on first startup when the travel tables are empty.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

On initial server boot, if the `ai_playerbot_travelnode`, `ai_playerbot_travelnode_link`, and `ai_playerbot_travelnode_path` world-database tables are empty, this setting generates the travel network from the server's loaded world data (creatures, flight masters, area triggers, transports, portals, and extracted navmesh tiles) and saves it in one transaction.

Once generated, later boots load the saved network directly from the database without regenerating it. First boot takes a few minutes and logs progress every few percent. Setting this to `0` skips generation when the tables are empty (bots fall back to direct navmesh movement).

</details>

### `AiPlayerbot.LogInGroupOnly`
Restricts detailed per-action debug logging output to bots currently in a party.
**Default:** `1` · **Values:** `0` all bots, `1` grouped bots only · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When detailed engine logging is enabled, setting this to `1` filters out logging lines from roaming pool bots, writing action detail lines only for bots in an active party.

</details>

### `AiPlayerbot.Enabled`
Master switch enabling or disabling all bot artificial intelligence processing. Set `0` to keep the module built in but inert (no pool bots, no bot AI).
**Default:** `1` · **Values:** `0` disabled, `1` enabled · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Global enable switch for the playerbot AI subsystem. When enabled, periodic AI performance metrics are logged every 30 seconds at module log level 1 or higher (`TB_LOG_BASIC` / `TortoiseBots.LogLevel = 1`).

</details>

### `AiPlayerbot.PoolMeleeHoldGround`
Disables generic out-of-combat fleeing behaviors for masterless warrior and rogue pool bots.
**Default:** `0` · **Values:** `0` flee enabled, `1` hold ground · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When set to `1`, masterless pool warriors and rogues are not granted the generic fleeing strategy at all. Instead, they stand their ground and fight using their own defensive abilities, matching classic melee behaviors.

Grouped pool warriors and rogues without a real master also lose flee; player-owned bots never had it. Party companions are otherwise not affected by this toggle.

</details>

### `AiPlayerbot.FailedActionRetryBase`
Base exponential backoff delay in milliseconds when an autonomous action repeatedly fails.
**Default:** `250` · **Values:** milliseconds (`0..2000`; `0` disables failure backoff) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When an autonomous bot action fails (such as an unreachable gathering node or a vendor out of line of sight), this value sets the initial delay before the action may be attempted again.

Combat, reactions, owner commands, and player-owned bots are never throttled. Setting base or max to `0` disables failure backoff entirely.

</details>

### `AiPlayerbot.FailedActionRetryMax`
Maximum exponential backoff delay ceiling in milliseconds for failed actions.
**Default:** `2000` · **Values:** milliseconds (`0..10000`; clamped >= RetryBase) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Caps the exponential backoff delay for persistently failing actions, preventing bots from spinning CPU cycles retrying impossible actions while ensuring they periodically re-check valid targets.

</details>

### `AiPlayerbot.FailedActionCacheTtl`
Time-to-live in milliseconds for cached failed action backoff entries.
**Default:** `30000` · **Values:** milliseconds (`1000..300000`) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Defines how long a failed action state remains cached before being purged from memory.

</details>

### `AiPlayerbot.FailedActionCacheMaxEntries`
Maximum number of entries stored in the failed action cache per bot.
**Default:** `64` (built in; the key is not in the template — add it to `aiplayerbot.conf` to change it) · **Values:** `1` to `256` · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Limits memory footprint of the failed action backoff cache by capping the maximum number of unique tracked failing actions per bot.

Clamped internally between 1 and 256 entries.

</details>

### `AiPlayerbot.IterationsPerTick`
Maximum action engine evaluation iterations allowed per bot per world tick (multiplied by action queue size).
**Default:** `100` · **Values:** integer count (1..N) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Sets an upper limit on how many sequential candidate actions the bot strategy engine evaluates during a single world tick. The engine multiplies this limit by queue size and halves it for minimal moves.

Prevents infinite evaluation loops when complex trigger conditions or multiple falling-through action priorities occur.

</details>

### `AiPlayerbot.MaxWaitForMove`
Timeout in milliseconds to wait for a movement arrival before expiring the move action.
**Default:** `3000` · **Values:** milliseconds · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Specifies how long the bot waits for movement execution before declaring a movement action timed out.

If pathing fails to arrive at the destination within this duration, the move action expires so the bot can reconsider targets or recalculate paths.

</details>

### `AiPlayerbot.RemoteCommander`
Enables remote commander commands for leading parties from outside them, of up to five bots from another zone.
**Default:** `0` · **Values:** `0` disabled, `1` enabled · **Restart:** needed

<details>
<summary>How it works in detail</summary>

What it does:
- remote binds (`.bot commander bind` without `inparty`) and every other `.bot cmd` order typed by a player
- the commander view (`.bot commander view`)
- without it (`0`), `inparty` bind, `cmd enter`, `cmd summon`, and the run leader still work
- with it (`1`), a GameMaster, owner, claimer, or master of every bot binds a bot-only party of up to five
- that party is commanded by GUID or 3D coordinates from anywhere in the world

When disabled (`0`), remote binds and the other commander orders report that the feature is off and any existing remote bindings terminate (inparty bindings stay while `AiPlayerbot.DungeonSelfClear = 1`).

</details>

### `AiPlayerbot.RemoteCommanderViewMs`
Milliseconds between visual perception updates sent to remote commanders.
**Default:** `1000` · **Values:** milliseconds (`250..60000`, clamped) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Controls how often a bound commander with the feed on gets a `TBM:VIEW` frame. The snapshot is read from what the bots already hold, with no world scan. New bindings start with the feed off.

</details>
---

## Core Server Settings (`mangosd.conf`)

When hosting hundreds of always-active bots across both continents, the core server configuration in `mangosd.conf` must be tuned to handle continuous world activity:

### `CleanupTerrain`
Controls whether unused continent terrain maps are unloaded from memory.
**Recommended:** `0` · **Restart:** needed

<details>
<summary>How it works in detail</summary>

With terrain cleanup on, terrain maps without active players are freed on a timer. Because roaming bots frequently re-enter these tiles, the core is forced to reload terrain synchronously, creating world server stalls.

Setting `CleanupTerrain = 0` keeps extracted continent maps permanently in memory. This eliminates terrain-reload stalls, at the cost of approximately 2 GB of system RAM.

> [!NOTE]
> Keep `CleanupTerrain = 0` even with the upstream grid fix ([#588](https://github.com/tortoise-wow/tortoise-wow/pull/588)) on bot-heavy realms.

</details>

### `PlayerSave.Interval`
Defines the interval in milliseconds between periodic character database saves.
**Recommended:** `300000` (5 minutes) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Saving hundreds of active bots every 60 seconds produces severe database I/O write spikes. Increasing this interval to 5 minutes (300,000 ms) smooths database throughput. In the event of a crash, at most 5 minutes of character progress is lost.

</details>

### `DynamicRespawn.MaxReductionRate` / `DynamicRespawn.MinRespawnTime`
Controls dynamic creature respawn rate acceleration in crowded zones.
**Recommended:** `0.75` / `15` · **Restart:** needed

<details>
<summary>How it works in detail</summary>

The core shortens creature respawn timers when groups of players gather in the same area. In bot-populated realms, starting valleys and popular grinding camps are cleared rapidly.

The recommended values let creature spawns keep pace with bot grinding demand.

</details>

### `LootsLogFile` / `CharLogFile`
Specifies log files for recording all character logins and creature looting events.
**Recommended:** `""` (disabled) · **Core Defaults:** `loot.log` / `char.log` · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Because the core treats every bot as a native player, every bot loot roll and login creates an entry in these files. On a busy realm these files grow fast without log rotation.

Setting both filename keys to empty strings (`""`) disables these files, saving disk space and eliminating unnecessary file writes.

</details>

---

## AI Pass Telemetry (`BOTPERF`)

When AI is enabled (`AiPlayerbot.Enabled = 1`), the module outputs an AI performance pass summary line to the server log approximately once every 30 seconds at module log level 1 or higher (`TB_LOG_BASIC` / `TortoiseBots.LogLevel = 1`):

```text
TortoiseBots: BOTPERF passUs=812 playerBots=5 ownedBots=5 masterBots=0 poolBots=495 poolProcessed=4 due=9 budgetHit=1 maxUs=9820 ticks=62 poolBudgetUs=10000 combatBudgetUs=15000 turnLateAvgMs=180 turnLateMaxMs=1400 turns=410 usPerTurn=1900 coreMs=78 combatTurns=95 combatLateAvgMs=60 otherTurns=315 otherLateAvgMs=240
```

The sample above predates `routeReuse`, `routeRebuild`, `keepoutScans`, `keepoutBudgetMiss` and the near/far, percentile and demand fields (`realPlayers` onward); current log lines always append them.

<details>
<summary>Field Reference & Log Interpretation</summary>

- `passUs`: Average `UpdateBots` pass cost in the window in microseconds.
- `maxUs`: Worst single-tick bot update cost in the sample window.
- `ticks`: World ticks in the window.
- `playerBots`: Count of player-owned bots updated first and unbudgeted. Split into `ownedBots` (owner's own account) and `masterBots` (live real-player master).
- `poolBots`: Total registered pool bots in the background turn queue.
- `poolProcessed`: Pool turns run in the last pass of the window, out of `due` bots due.
- `due`: Number of bots due for evaluation when the window closed.
- `budgetHit`: Set to `1` when the tick budget halted pool updates before all due bots ran.
- `poolBudgetUs` / `combatBudgetUs`: Effective microsecond budgets active during that window. Their sum is the one budget; equal to the configured ceilings when the server is healthy.
- `turnLateAvgMs` / `turnLateMaxMs`: Average and maximum delay beyond a bot's scheduled turn time. This is the direct measure of how far behind the bot queue is running.
- `turns`: Total pool turns run in the window.
- `usPerTurn`: Average microseconds to run one pool turn (turn-loop wall time divided by turns).
- `coreMs`: Average world tick minus the average bot pass (the share of the tick spent by the core and other services, which cutting bots cannot reduce).
- `combatTurns` / `combatLateAvgMs`: Turn count and average lateness for pool turns whose situation was combat.
- `otherTurns` / `otherLateAvgMs`: Turn count and average lateness for all other pool turns.
- `routeReuse` / `routeRebuild`: Counts of movement path lookups answered by cached route versus expensive full recalculations.
- `keepoutScans` / `keepoutBudgetMiss`: Counts of grid visits made for shared creature-aura hazard snapshots versus lookups due a refresh after the tick's snapshot budget was spent.
- `realPlayers`: Real (network) players in the world in the last pass of the window.
- `nearYd`: Radius in yards used to count a pool bot as near a real player for the fields below: `PoolNearPlayerYd`, or 80 when that setting is off (the split is measured either way; only the turn order depends on the setting).
- `lateP95Ms` / `combatLateP95Ms`: The lateness 95% of the served pool turns (all, combat) did not exceed. Read from a fixed histogram, so the value is the upper bound of its bucket, never below the true figure.
- `nearTurns` / `nearLateAvgMs` / `nearLateP95Ms` / `nearLateMaxMs`: Count, average, 95th percentile and maximum lateness of turns served to pool bots near a real player. This is what a player sees.
- `farTurns` / `farLateAvgMs` / `farLateP95Ms`: The same for pool bots far from every real player.
- `dueAvg` / `unservedAvg` / `nearUnservedAvg`: Average per tick of turns wanted (bots due), turns the budget left unserved, and unserved turns of bots near a real player. `unservedAvg` near `dueAvg` means demand far exceeds what the budget serves.
- `unservedLateMaxMs`: Longest wait among the bots a pass did not reach. Served-turn lateness never includes those bots, so read this next to `turnLateMaxMs`.
- `passiveBots`: Pool bots scheduled as passive (sleeping up to 10 s) in the last pass of the window. See `PoolPassiveSleep`.
- `passiveTurns`: Turns served to passive bots in the window.
- `cruisingBots`: Of `passiveBots`, those sleeping through a travel leg (`PoolTravelLegSleep`).
- `wakeRequests`: Sleeping bots made due at once in the window by a chat order or a request (group or guild invite, trade, duel, resurrection, summon).

**Dungeon copies (`BOTINST`):** with `AiPlayerbot.TurnProfile = 1`, each window also logs one `BOTINST` line per dungeon or raid copy that has pool bots in it: what that group's AI turns cost.

- `map`, `instance`: The map id and the copy's instance id.
- `lead`: The group leader's name (the run's lead bot for a dungeon run).
- `bots`: Pool bots in the copy, averaged over the passes of the window.
- `turns`, `combatTurns`: Turns served to those bots, and how many of them were combat turns.
- `turnUs`, `avgTurnUs`, `maxTurnUs`: Their total, average and longest turn, in microseconds.
- `usPerPass`: `turnUs` divided by the passes of the window: what this group's AI adds to one world tick.

It times the whole turn of a bot, so the sum over copies compares with `turnLoopUs` times `turns` on the `BOTPERF` line. Bots owned by a player (alts, hired bots) are not pool turns and are not counted.

**Turn profile (`BOTPROF`):** set `AiPlayerbot.TurnProfile = 1` to log, with each `BOTPERF` line, what the bot turns of that window spent their time on. One `BOTPROF window` line gives the total timed microseconds (all AI turns, player-owned bots included) and the pool turns of the window, then one `BOTPROF kind=... name=...` line per name, costliest first (`AiPlayerbot.TurnProfileTop` lines, default 40, plus `rpg eval rpg craft`, `nearest friendly players` and `possible rpg targets`, which are always listed; read at startup and on `.reload config`, a list of 1,000 makes one update per window about 0.2 s long):

- `kind`: `V` value (a `Calculate()`), `T` trigger (a `Check()`), `A` action (an `Execute()`), `S` section. The `turn` section is the whole AI update of one bot; its self time is what a turn spends outside any value, trigger or action.
- `calls`: How often it ran in the window.
- `selfUs`: Its own time, without the timed calls it made. Self times add up to the whole.
- `inclUs`: Its time including the timed calls it made.
- `maxUs`: Its longest single call.

Jumps have four `S` lines: `travel jump jumped` and `travel jump refused` (tries on a trip that ended in a jump or not), `jump arc search` (the search for the landing spot, for every kind of jump; its time is in `inclUs` of the line that asked for it) and `jump landing` (every landing, after a knockback too). The action that starts a run of jumps keeps its line too (`A`, `travel jump`); its tries are in its `inclUs`. `update ai stop and jump` no longer holds landings and tries in its `selfUs`: compare its `inclUs` with logs from before. `engine push actions` has fewer `calls` with `AiPlayerbot.ActionPickCache = 1`: compare its `selfUs` per turn, not per call.

`need purpose <name>` (temporary) is the whole question whether a bot needs a trip of that kind (`need purpose Vendor`, `need purpose Repair` and so on; trainer trips are not asked this way). It takes nearly all of the `selfUs` of `need travel purpose`: compare that value's `inclUs` with logs from before. To follow a name that costs little, raise `AiPlayerbot.TurnProfileTop` (200), else it is missing in the windows where it was cheap.

**Standing bots (`STANDING`, `STANDPROF`):** a turn counts as standing when the bot stood there before it, with no fight, dungeon run or master (kind `idle` of `BOTPERF kinds`). What the turn then did is another matter. With `AiPlayerbot.BotPerfHost = 1`, one `STANDING` line per window sorts these turns, each name as turns/microseconds in all/longest turn. A turn goes to one name only:

- `fight`: In a fight, or with a victim, after the turn.
- `cut`: Stopped at the turn deadline (`AiPlayerbot.BotTurnDeadlineMs`) or at the grace limit after it; the work mostly goes on next turn. Lists of people to visit that were cut short are not in here (`rpgStops`).
- `route`: Planned a route, or put a finished one from the think pool in place. Any walk whose route was not kept counts, short ones too, so walks to a person to visit are mostly here.
- `routeWait`: Gave a route to the think pool (`AiPlayerbot.AsyncMovePlan`), or asked for it and it was not ready. Turns in between where the engine did not run are `waited`.
- `trip`: Searched for, chose or set off on a trip.
- `tripEnd`: Arrived, or its trip was dropped. At most once per trip.
- `noTrip`: A search ended without a trip, or a pause between trips began or ended (the end of the work at the goal too).
- `visit`: Chose the next person or thing to visit.
- `walk`: Moves now (a flight or a jump too), for none of the reasons above.
- `busy`, `waited`: Held by a cast, a reaction or a wait order; the engine did not run.
- `cast`, `left`: Started a cast that takes time; not in the world any more (a teleport).
- `rest`: The engine ran and left none of these traces. That is a bot with nothing to do, but also loot, a quest hand-in, a sale, food or an emote.
- `turns`, `us`: All of them. `kindTurns`, `kindUs`: The same kind on the `BOTPERF kinds` side, a little more: turns that returned before the AI update and the work around it are in there too.
- `routeUnread`: Turns run in a parallel phase, where `route` can't be told apart (it is counted for all bots together); they are under another name.

With `AiPlayerbot.TurnProfile = 1` as well, `STANDPROF` lines repeat the `BOTPROF` list for the standing turns alone. `BOTPROF` still holds every turn. Read them with `botprof_summary.py --standing`.

Summarise a log with `python tools/botprof_summary.py <log> --from-min 10 --to-min 15`. The profile costs about 1% of a turn while on and one branch per call while off.

With the profile on, one `BOTPROF graphcache` line per window shows the travel-graph cache lock (the walks between travel nodes, their links and the node routes, shared by all map threads). A walk or link is written on a map thread under a short lock. A move plan that runs on the think pool never writes them: it reads under a hold and keeps its own walks in a scratch that only it sees, which is emptied for the next plan. All counts are for the window:

- `writes`: walks and links written to the shared cache.
- `contended`, `waitUs`, `waitMaxUs`: writes that had to wait for a hold or another write, their total and longest wait. The longest wait should stay under 1,000 µs; a pool hold makes way at least every 64 node steps and around each navmesh walk.
- `poolRefused`: shared writes a pool plan asked for and kept in its scratch instead.
- `scratchPaths`: walks a pool plan built into its scratch.
- `holds`, `holdMaxUs`: read holds taken and the longest one.
- `breathes`: times a hold made way because a write was waiting.
- `routeFills`, `routeContended`, `routeWaitMaxUs`: node route lists filled, fills or reads that waited, and the longest wait.
- `waitSlow`: writes that waited over 1 ms. Should stay 0.
- `holdWaitMaxUs`, `holdWaitSlow`: the longest wait to take a pool hold (a new hold waits while a write waits), and holds that waited over 1 ms.
- `unheldReads`: pool reads of the shared cache made without a hold. Must stay 0; anything else is a bug.
- `manageCalls`, `manageMisses`: graph upkeep calls from bot turns, and the ones skipped because the graph was busy (a pool plan, or an ordinary route search in a bot turn, holds it). Misses are not 0 with `AsyncMovePlan` `0`: record that run as the baseline and judge `1` against it; misses should also stay under half of the calls.

While `AiPlayerbot.AsyncMovePlan` is `0` no plan runs on the pool, so `poolRefused`, `scratchPaths`, `holds`, `holdMaxUs`, `breathes`, `holdWaitMaxUs`, `holdWaitSlow` and `unheldReads` stay 0 and `contended` should too.

**Tuning Guidance:**
- To compare two runs over the same minutes after start, summarise their logs with `python tools/botperf_summary.py <log> --baseline <other log> --from-min 10 --to-min 15`.
- `budgetHit = 1` with a low `passUs` indicates the budget throttle is operating normally.
- High `turnLateAvgMs` with frequent `budgetHit = 1` indicates the pool budget is too tight for the active bot count; increase `PoolTickBudgetUs`.
- High overall tick latency with low `passUs` and high `coreMs` indicates the bottleneck is inside core server systems rather than the bot module.

</details>
