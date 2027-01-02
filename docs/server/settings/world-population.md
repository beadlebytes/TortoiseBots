---
id: server-settings-world-population
title: World population & immersion settings
category: server
summary: Configuration settings for random bot population, level seeding, wandering, lifecycle, and social interactions.
tags: [config, world, population, immersion]
relates_to:
  - world-living-world
  - world-social
  - server-bot-pool
---

# World Population & Immersion Settings

These settings configure autonomous random bots roaming the open world, including population limits, level distribution, wandering behavior, gear upkeep, and social interactions. Settings go in `aiplayerbot.conf`; see [How configuration works](../configuration.md).

## Summary

| Setting | Default | What it does |
| :--- | :---: | :--- |
| [`AiPlayerbot.MinRandomBots` / `MaxRandomBots`](#aiplayerbotminrandombots--maxrandombots) | `500` / `500` | Sets minimum and maximum active random bot population in the world. |
| [`AiPlayerbot.RandomBotAutologin`](#aiplayerbotrandombotautologin) | `1` | Automatically logs in random pool bots once the service starts. |
| [`AiPlayerbot.RandomBotLoginWithPlayer`](#aiplayerbotrandombotloginwithplayer) | `0` | Delays pool bot logins until a real human player enters the world. |
| [`AiPlayerbot.RandomBotLoginAtStartup`](#aiplayerbotrandombotloginatstartup) | `1` | Starts logging in random bots immediately at boot instead of waiting. |
| [`AiPlayerbot.RandomBotAutoCreate`](#aiplayerbotrandombotautocreate) | `1` | Automatically generates new bot accounts and characters if below minimum. |
| [`AiPlayerbot.RandomBotPoolReset`](#aiplayerbotrandombotpoolreset) | `off` | Controls full rebuilding and re-seeding of the managed bot pool. |
| [`AiPlayerbot.RandomBotAccountPrefix`](#aiplayerbotrandombotaccountprefix) | `RNDBOT` | Prefix string used to name newly created managed bot pool accounts. |
| [`AiPlayerbot.PinnedBots`](#aiplayerbotpinnedbots) | `(empty)` | Comma-separated pool bot names kept logged in, skipping rotation. |
| [`AiPlayerbot.RandomBotStartLevelMin` / `RandomBotStartLevelMax`](#aiplayerbotrandombotstartlevelmin--randombotstartlevelmax) | `5` / `60` | Sets level range randomly assigned to a newly seeded bot on creation. |
| [`AiPlayerbot.LevelLadder`](#aiplayerbotlevelladder) | `1` | Rotates online pool bots across level bands instead of flat round-robin. |
| [`AiPlayerbot.LevelLadderBandSize`](#aiplayerbotlevelladderbandsize) | `5` | Number of character levels grouped into each ladder band. |
| [`AiPlayerbot.LevelLadderMaxLevelShare`](#aiplayerbotlevelladdermaxlevelshare) | `10` | Maximum percentage share of total online bot population at level 60. |
| [`AiPlayerbot.LevelLadderLogMinutes`](#aiplayerbotlevelladderlogminutes) | `5` | Interval in minutes between bot population ladder distribution logs. |
| [`AiPlayerbot.RandomBotLineage`](#aiplayerbotrandombotlineage) | `1` | Level 60 pool bots roll level 1 alts when the low level bands run short. |
| [`AiPlayerbot.LineageLowBandReserve`](#aiplayerbotlineagelowbandreserve) | `2` | Alts are rolled while the pool below 60 holds fewer than this many times its online target. |
| [`AiPlayerbot.LineagePerHour`](#aiplayerbotlineageperhour) | `10` | Maximum lineage alts created per hour, spaced evenly. |
| [`AiPlayerbot.LineagePoolCeiling`](#aiplayerbotlineagepoolceiling) | `10` | Safety ceiling: maximum pool characters as a multiple of the online bot count. |
| [`AiPlayerbot.LineageJoinParentGuild`](#aiplayerbotlineagejoinparentguild) | `1` | A lineage alt joins its parent's all-bot guild when it has room. |
| [`AiPlayerbot.RandomBotTimedLogout`](#aiplayerbotrandombottimedlogout) | `1` | Enables automatic timed logout rotation for random pool bots. |
| [`AiPlayerbot.MaxRandomBotInWorldTime`](#aiplayerbotmaxrandombotinworldtime) | `21600` | Maximum duration in seconds a random bot stays online before session relog. |
| [`AiPlayerbot.MinRandomBotRandomizeTime` / `MaxRandomBotRandomizeTime`](#aiplayerbotminrandombotrandomizetime--maxrandombotrandomizetime) | `21600` / `86400` | Interval range in seconds between unseeded-gear backstop sweeps. |
| [`AiPlayerbot.RandomBotStallRelogMinutes`](#aiplayerbotrandombotstallrelogminutes) | `45` | Relogs sub-60 bots that fail to earn experience within this timeframe. |
| [`AiPlayerbot.RandomBotMaxLevel`](#aiplayerbotrandombotmaxlevel) | `60` | Caps the gear and item level tables that random bots roll from. |
| [`AiPlayerbot.minEnchantingBotLevel`](#aiplayerbotminenchantingbotlevel) | `10` | Minimum character level required for bots to receive gear enchantments. |
| [`AiPlayerbot.RandomBotInvitePlayer`](#aiplayerbotrandombotinviteplayer) | `0` | Allows open-world random bots to invite nearby solo players to groups. |
| [`AiPlayerbot.RandomBotGroupNearby`](#aiplayerbotrandombotgroupnearby) | `0` | Allows masterless pool bots to form spontaneous questing groups together. |
| [`AiPlayerbot.RandomBotRaidNearby`](#aiplayerbotrandombotraidnearby) | `1` | Lets a small share of pool bots roll raid-group types. |
| [`AiPlayerbot.RandomBotGuildNearby`](#aiplayerbotrandombotguildnearby) | `1` | Allows masterless pool bots to invite nearby unguilded bots into their guild. |
| [`AiPlayerbot.RandomBotFormGuild`](#aiplayerbotrandombotformguild) | `0` | Allows random bots to buy guild charters and establish autonomous guilds. |
| [`AiPlayerbot.GuildMaxBotLimit`](#aiplayerbotguildmaxbotlimit) | `1000` | Guild size where new bot invites stop. |
| [`AiPlayerbot.TalentsInPublicNote`](#aiplayerbottalentsinpublicnote) | `1` | Bots write spec, talents and professions into their guild public note. |
| [`AiPlayerbot.ProfessionsGrowWithLevel`](#aiplayerbotprofessionsgrowwithlevel) | `1` | Pool bots get profession skill and recipes with their level. |
| [`AiPlayerbot.BotProfessionSpecializations`](#aiplayerbotbotprofessionspecializations) | `2` | Pool bots earn profession specialization spells at the skill gate. |
| [`AiPlayerbot.EnableGreet`](#aiplayerbotenablegreet) | `1` | Enables text emote greetings when a bot encounters a human player. |
| [`AiPlayerbot.GreetCooldown`](#aiplayerbotgreetcooldown) | `600` | Cooldown in seconds before a bot may greet the same player again. |
| [`AiPlayerbot.RandomBotGreet`](#aiplayerbotrandombotgreet) | `0` | Allows masterless pool bots to greet players in addition to owned bots. |
| [`AiPlayerbot.PassingBuffs`](#aiplayerbotpassingbuffs) | `1` | Pool bots buff (and sometimes heal) real players they pass in the world. |
| [`AiPlayerbot.PassingBuffChance`](#aiplayerbotpassingbuffchance--passingbuffpauseseconds--passingbuffretryseconds) | `20` | Chance in percent that a try to buff a passed player goes ahead. |
| [`AiPlayerbot.PassingBuffPauseSeconds`](#aiplayerbotpassingbuffchance--passingbuffpauseseconds--passingbuffretryseconds) | `600` | Seconds before the same bot buffs the same player again. |
| [`AiPlayerbot.PassingBuffRetrySeconds`](#aiplayerbotpassingbuffchance--passingbuffpauseseconds--passingbuffretryseconds) | `0` | Seconds between two tries of the same bot on the same player. |
| [`AiPlayerbot.TownDuels`](#aiplayerbottownduels) | `0` | Now and then two free pool bots walk to a marked spot outside a city and duel each other. |
| [`AiPlayerbot.OpenGroupQuest`](#aiplayerbotopengroupquest) | `0` | Two free pool bots near a player that have the same open quest do it together. |
| [`AiPlayerbot.OpenGroupArea`](#aiplayerbotopengroupquest) | `0` | The same for bots that grind in the same place. |
| [`AiPlayerbot.OpenGroupChatMinutes`](#aiplayerbotopengroupquest) | `0` | A free bot asks in General chat for company for a quest the player near it has too. |
| [`AiPlayerbot.EventHelpers`](#aiplayerboteventhelpers) | `0` | Free pool bots help at timed events that ask for them. |
| [`AiPlayerbot.RandomBotShowHelmet` / `RandomBotShowCloak`](#aiplayerbotrandombotshowhelmet--randombotshowcloak) | `1` / `1` | Helmet/cloak visibility for pool bots; `0` hides them on the bots' next login. |
| [`AiPlayerbot.PoolBotTradeMode`](#aiplayerbotpoolbottrademode) | `0` | Governs whether masterless pool bots accept trade requests from players. |
| [`AiPlayerbot.TradeActionExcludedPrefixes`](#aiplayerbottradeactionexcludedprefixes) | `RPLL_H_,DBMv4` | Chat prefixes ignored by bots so addons do not trigger trade windows. |
| [`AiPlayerbot.TurtleMountAtLevel`](#aiplayerbotturtlemountatlevel) | `18` | Level where bots learn the custom Swift Riding Turtle slow mount. |
| [`AiPlayerbot.LevelUpMounts`](#aiplayerbotlevelupmounts) | `1` | Teaches standard racial mounts automatically when bots reach level 40 and 60. |
| [`AiPlayerbot.RandomBotShopMounts`](#aiplayerbotrandombotshopmounts) | `0` | Restricts bots to racial mounts, blocking cross-race and rare shop mounts. |
| [`AiPlayerbot.LowLevelMountShare`](#aiplayerbotlowlevelmountshare) | `0` | Percent of pool bots of level 18 to 39 that ride a listed mount instead of the turtle. |
| [`AiPlayerbot.LowLevelMountList`](#aiplayerbotlowlevelmountlist) | 11 mounts | The mounts for `LowLevelMountShare`, as `item:level`. |
| [`AiPlayerbot.RepopAtGraveyard`](#aiplayerbotrepopatgraveyard) | `1` | Dead masterless bots release to nearest graveyard instead of starting zone. |
| [`AiPlayerbot.AvoidHostileTowns`](#aiplayerbotavoidhostiletowns) | `1` | Prevents masterless bots from traveling near enemy faction town guards. |
| [`AiPlayerbot.ExtraTownGuardEntries`](#aiplayerbotextratownguardentries) | `5996,5997,5998,5999,6000,6001,6002,6003` | Creatures that count as town guards although the data does not mark them. |
| [`AiPlayerbot.RelocateHopelessDeaths`](#aiplayerbotrelocatehopelessdeaths) | `1` (commented out in the template; uncomment to change it) | Relocates bots repeatedly killed near enemy guards or in death loops. |
| [`AiPlayerbot.AbandonedInstanceGraceSec`](#aiplayerbotabandonedinstancegracesec) | `90` | Grace period in seconds before an abandoned random or autonomous bot inside a dungeon or raid returns to its homebind. |
| [`AiPlayerbot.UnstuckHearthLevelFit`](#aiplayerbotunstuckhearthlevelfit) | `1` | Requires bot hearthstone bind point to be within 10 levels of bot level. |
| [`AiPlayerbot.StuckTravelTeleport`](#aiplayerbotstucktravelteleport) | `1` | Teleports long-stuck masterless bots directly to their travel destinations. |
| [`AiPlayerbot.TravelStandCountSec`](#aiplayerbottravelstandcountsec) | `0` | Seconds of standing still on a trip that count as one failed move; six give the target up. |
| [`AiPlayerbot.FlightPlanGoalYd`](#aiplayerbotflightplangoalyd) | `0` | How near its goal must be to the one its flight was picked for, in yards, for the flight to count. |
| [`AiPlayerbot.TravelRoads`](#aiplayerbottravelroads) | `0` | Bots on a trip of their own take the road. |
| [`AiPlayerbot.TravelRoadsFile`](#aiplayerbottravelroadsfile) | empty | The file with the road lines. |
| [`AiPlayerbot.TravelRoadsOffRoadCost`](#aiplayerbottravelroadsoffroadcost) | `1.5` | What a yard off the road counts, against 1 on it. |
| [`AiPlayerbot.TravelRoadsMinTripYd`](#aiplayerbottravelroadsmintripyd) | `100` | The shortest trip that looks for a road. |
| [`AiPlayerbot.TravelRoadsMaxTripYd`](#aiplayerbottravelroadsmaxtripyd) | `3000` | The longest trip that looks for a road. |
| [`AiPlayerbot.TravelRoadsRetrySec`](#aiplayerbottravelroadsretrysec) | `300` | Seconds until a trip that came to nothing over the road tries it again. |
| [`AiPlayerbot.TravelRoadsPlanMs`](#aiplayerbottravelroadsplanms) | `50` | Milliseconds after which a plan in a bot's turn stops looking for a road. |
| [`AiPlayerbot.TravelRoadsPoolPlanMs`](#aiplayerbottravelroadspoolplanms) | `250` | The same for a plan on the think pool. |
| [`AiPlayerbot.LandWalkFloor`](#aiplayerbotlandwalkfloor) | `0` | Short walks go on the floor instead of half a yard above it. |
| [`AiPlayerbot.PathFloorLookUpYd`](#aiplayerbotpathfloorlookupyd) | `2` | How far above a path point the search for its floor starts, in yards. |
| [`AiPlayerbot.PathFloorMaxUpYd`](#aiplayerbotpathfloormaxupyd) | `0` | How far above a path point its floor may lie, in yards; 0 = no limit. |
| [`AiPlayerbot.GapCutMinLegYd`](#aiplayerbotgapcutminlegyd) | `0` | A move does not end at a long step of its route when it would end right behind its first point. |
| [`AiPlayerbot.RouteKeepOnBadJoin`](#aiplayerbotroutekeeponbadjoin) | `0` | A route is not dropped when there is no path to a later point of it that is close in a straight line. |
| [`AiPlayerbot.RouteKeepMaxYd`](#aiplayerbotroutekeepmaxyd) | `15` | How far the bot may be from the point of a route that is kept that way; 0 = no limit. |
| [`AiPlayerbot.KeepPartOverNoPath`](#aiplayerbotkeeppartovernopath) | `0` | A path search that fails does not replace the part of the way already found. |
| [`AiPlayerbot.LongSearchNodes`](#aiplayerbotlongsearchnodes) | `0` | Room for a second try when the direct way of a travel plan ends short. |
| [`AiPlayerbot.LongSearchAreas`](#aiplayerbotlongsearchareas) | (empty) | Its own room for that second try in single zones and subzones. |
| [`AiPlayerbot.LongSearchCorners`](#aiplayerbotlongsearchnodes) | `16` | Corners the second try looks ahead. |
| [`AiPlayerbot.LongSearchMaxMs`](#aiplayerbotlongsearchnodes) | `40` | Milliseconds after which the second try is given up. |
| [`AiPlayerbot.TravelTriggerCheck`](#aiplayerbottraveltriggercheck) | `0` | Bots leave teleport triggers alone whose condition they do not meet, also the round ones. |
| [`AiPlayerbot.UnstuckHearthMinDistance`](#aiplayerbotunstuckhearthmindistance) | `300` | Minimum distance from bind point before an unstuck bot casts hearthstone. |
| [`AiPlayerbot.BotQuestLogUpkeep`](#aiplayerbotbotquestlogupkeep) | `1` | Enables autonomous quest log pruning, turn-in prioritization, and cleanup. |
| [`AiPlayerbot.AutoDoQuests`](#aiplayerbotautodoquests) | `1` | Pool bots quest and travel on their own; off also disables guild orders. |
| [`AiPlayerbot.GuildOrderBotRank`](#aiplayerbotguildorderbotrank) | `1` | Whether bots in a guild with a real player share one rank for guild bank access. |
| [`AiPlayerbot.LeaveOutgrownZones`](#aiplayerbotleaveoutgrownzones) | `1` | Forces bots to travel to level-appropriate zones when outleveling an area. |
| [`AiPlayerbot.AllowIsolatedCustomStartingZones`](#aiplayerbotallowisolatedcustomstartingzones) | `0` | Normalizes bots created in isolated custom islands to mainland start zones. |
| [`AiPlayerbot.EnableRandomTeleports`](#aiplayerbotenablerandomteleports) | `1` | Scatters newly seeded bots to level-appropriate overworld destinations. |
| [`AiPlayerbot.RandomBotEvenStartZones`](#aiplayerbotrandombotevenstartzones) | `1` | Distributes new character creation evenly across racial starter zones. |
| [`AiPlayerbot.RandomBotFactionRatio`](#aiplayerbotrandombotfactionratio) | `50` | Target percentage of created pool bots belonging to the Alliance faction. |
| [`AiPlayerbot.RandomBotNameStyleWeights`](#aiplayerbotrandombotnamestyleweights) | `55,20,25` | Weight distribution (three non-negative integers, positive sum) of race-flavor, compound, and fun name styles. |
| [`AiPlayerbot.RandomBotNamesFile`](#aiplayerbotrandombotnamesfile) | `(empty)` | Optional external text file defining custom names and name patterns. |
| [`AiPlayerbot.RandomBotStartZoneWeights`](#aiplayerbotrandombotstartzoneweights) | `(empty)` | Custom weighting per starting zone for newly generated characters. |
| [`AiPlayerbot.AllowRepairedTaxiPaths`](#aiplayerbotallowrepairedtaxipaths) | `0` | Disables broken client flight paths (paths 274 and 355) unless core repairs. |
| [`AiPlayerbot.BotInstantFlight`](#aiplayerbotbotinstantflight) | `0` | Lands a bot that boards a taxi at the destination node at once (testing shortcut). |
| [`AiPlayerbot.AmmoStacksNonHunter`](#aiplayerbotammostacksnonhunter) | `2` | Number of ammo stacks stocked for ranged warriors and rogues. |
| [`AiPlayerbot.UseWanderAsDefaultFollowStrategy`](#aiplayerbotusewanderasdefaultfollowstrategy) | `1` | Sets masterless bots to wander freely instead of tightly following. |
| [`AiPlayerbot.WanderMinDistance`](#aiplayerbotwandermindistance) | `5.0` (commented out in the template; uncomment to change it) | Inner wander trigger band. |
| [`AiPlayerbot.WanderMaxDistance`](#aiplayerbotwandermaxdistance) | `50.0` (commented out in the template; uncomment to change it) | Maximum yard radius bots roam from anchor while running wander strategy. |
| [`AiPlayerbot.AutoLearnQuestSpells`](#aiplayerbotautolearnquestspells) | `1` | Automatically teaches spells rewarded by completed class quests. |
| [`AiPlayerbot.AutoLearnQuestSpellsAlts`](#aiplayerbotautolearnquestspellsalts) | `0` | Lets your own alts learn class-quest spells on level-up too. |
| [`AiPlayerbot.AutoLearnTrainerSpells`](#aiplayerbotautolearntrainerspells) | `1` | Grants free trainer spell sweeps on level-up for random pool bots. |
| [`AiPlayerbot.AutoLearnDroppedSpells`](#aiplayerbotautolearndroppedspells) | `0` | Grants free dungeon and raid book spells to random pool bots at level 60. |
| [`AiPlayerbot.PetAutoTrain`](#aiplayerbotpetautotrain) | `1` | Hunter and warlock pets of pool bots and hires train themselves on every level-up. |
| [`AiPlayerbot.PetAutoTrainAlts`](#aiplayerbotpetautotrainalts) | `0` | The same for your own alts' pets. |
| [`AiPlayerbot.RandomGearUpgradeEnabled`](#aiplayerbotrandomgearupgradeenabled) | `1` (commented out in the template; uncomment to change it) | Seeds newly created pool bots with level-appropriate starter equipment. |
| [`AiPlayerbot.RandomGearWhitelist`](#aiplayerbotrandomgearwhitelist) | `(empty)` (commented out in the template; uncomment to change it) | Item IDs that skip stat-weight scoring; other equip rules still apply. |
| [`AiPlayerbot.RandomGearProgression`](#aiplayerbotrandomgearprogression) | `1` (commented out in the template; uncomment to change it) | Controls quality-band variety when pool bots generate gear. |
| [`AiPlayerbot.RandomGearBlacklist`](#aiplayerbotrandomgearblacklist) | `10,163,19972,58260,21524,21525,7` | Comma-separated list of item IDs excluded from random equipment pools. |
| [`AiPlayerbot.AutoEquipUpgradeLoot`](#aiplayerbotautoequipupgradeloot) | `1` | Automatically equips stat upgrades acquired from questing or creature loot. |
| [`AiPlayerbot.ClaimedBotSelfEquip`](#aiplayerbotclaimedbotselfequip) | `1` | Allows claimed guild bots at level 60 to auto-equip upgrades. |
| [`AiPlayerbot.EquipUpgradeThreshold`](#aiplayerbotequipupgradethreshold) | `1.1` | Stat weight multiplier required for an item to replace current equipment. |
| [`AiPlayerbot.AutoPickReward`](#aiplayerbotautopickreward) | `yes` | Controls how bots select equipment rewards when completing quests. |
| [`AiPlayerbot.AutoPickTalents`](#aiplayerbotautopicktalents) | `full` | Automates talent point allocation based on the bot's chosen specialization. |
| [`AiPlayerbot.AutoTrainSpells`](#aiplayerbotautotrainspells) | `yes` | Instructs bots to visit trainers and purchase available rank upgrades. |
| [`AiPlayerbot.XPRate`](#aiplayerbotxprate) | `3` | Multiplier applied to server experience rates for autonomous bots. |
| [`AiPlayerbot.RandomGearMaxSourceTier`](#aiplayerbotrandomgearmaxsourcetier) | `0` | Restricts seed and hire gear sources to world, dungeon, or raid tiers. |
| [`AiPlayerbot.RandomGearAllowReputation`](#aiplayerbotrandomgearallowreputation) | `0` | Allows or disallows reputation-gated items on newly seeded bots. |
| [`AiPlayerbot.RandomGearAllowPvP`](#aiplayerbotrandomgearallowpvp) | `0` | Allows or disallows PvP honor rank items on newly seeded bots. |
| [`AiPlayerbot.RandomGearSeedEpicChance`](#aiplayerbotrandomgearseedepicchance) | `0.02` | Probability per equipment slot that a fresh seed rolls a rare world epic. |
| [`AiPlayerbot.RandomGearMaxLevel`](#aiplayerbotrandomgearmaxlevel) | `100` | Maximum item level considered when generating random equipment. |
| [`AiPlayerbot.RandomGearMaxItemLevelAboveLevel`](#aiplayerbotrandomgearmaxitemlevelabovelevel) | `1` | Item-level allowance above a pool bot's own level for generated gear. |
| [`AiPlayerbot.ForceRebuffOnReadyCheck`](#aiplayerbotforcerebuffonreadycheck) | `0` | Delays ready check confirmation until all party buffs are refreshed. |
| [`AiPlayerbot.RpgDelay`](#aiplayerbotrpgdelay) | `10000` | Delay in milliseconds between autonomous roleplay interactions. |
| [`AiPlayerbot.RndBotCheats`](#aiplayerbotrndbotcheats) | `repair,breath,item` | Sustenance and repair cheats active on masterless random pool bots. |
| [`AiPlayerbot.RandomBotNonCombatStrategies`](#aiplayerbotrandombotnoncombatstrategies) | `+grind,+loot,... (full string below)` | Baseline non-combat strategy kit assigned to autonomous pool bots. |
| [`AiPlayerbot.RandomBotCombatStrategies`](#aiplayerbotrandombotcombatstrategies) | `+dps assist,-threat` | Baseline combat strategy modifications applied to masterless pool bots. |
| [`AiPlayerbot.CombatStrategies`](#aiplayerbotcombatstrategies) | `(empty)` | Combat strategy modifiers for owned non-random bots. |

## Settings

### `AiPlayerbot.MinRandomBots` / `MaxRandomBots`
Sets the target minimum and maximum population of active random bots roaming the world. Raise both on fast servers, lower them on modest hosts.
**Default:** `500` / `500` · **Values:** integer count (1..N) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

The default of 500 bots suits modest hosts.

Below `MinRandomBots`, the manager logs in or creates more bots. Above target, no new logins happen; the pool shrinks through timed logout and rotation.

</details>

### `AiPlayerbot.RandomBotAutologin`
Enables automatic login of random bots once the bot service has started. Disable this only if you want the world to start without autonomous bots until manually logged in.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When enabled, the server logs in characters on registered managed pool accounts once the service has started (immediately at boot only with `RandomBotLoginAtStartup = 1`, otherwise after the first human login).

If set to `0`, no random bots log in on their own. Bots you added with `.bot add` and hired companions enter the world when you request them.

</details>

### `AiPlayerbot.RandomBotLoginWithPlayer`
Controls whether pool bot logins are delayed until a human player logs in.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When enabled (`1`), pool bots do not log into the world while the realm is devoid of human players; logins commence when the first real player enters the world.

When set to `0`, the pool logs in independently according to `RandomBotAutologin` and `RandomBotLoginAtStartup`.

</details>

### `AiPlayerbot.RandomBotLoginAtStartup`
Starts logging in the configured random bot pool immediately on server startup instead of waiting for player activity.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When disabled (`0`), the server waits for the first human player login before starting pool bot logins.

Setting this to `1` starts logging in pool bots immediately at boot (batched, 30 logins per interval) to prevent CPU spikes.

</details>

### `AiPlayerbot.RandomBotAutoCreate`
Allows the system to automatically generate new bot accounts and characters if active pool characters fall below `MinRandomBots`.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When enabled, the server creates new characters across registered pool accounts whenever there are not enough existing characters to meet `MinRandomBots`.

This setting is strictly required when using `RandomBotPoolReset`. If pool reset is requested while auto-create is disabled, the reset is refused so the world is never left completely unpopulated.

</details>

### `AiPlayerbot.RandomBotPoolReset`
Controls managed bot pool resets at server startup. Use with care, as resetting deletes all existing bot progression and equipment. Bots claimed by a player's guild and bots on a player's friends list are kept.
**Default:** `off` · **Values:** `off`, `once:<token>`, `always` · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Controls whether the managed bot pool database is rebuilt during startup:

- `off`: Default for production servers. Pool characters keep their progression, gear, and guild memberships indefinitely.
- `once:<token>`: Performs a one-time pool reset on the next startup. The server marks `<token>` in `tortoise_bots_pool_state` as applied, preventing repeated resets on subsequent reboots.
- `always`: Resets the pool on every server restart. This is intended strictly for development and testing environments, as all bot progression is wiped every reboot.

Resetting requires `AiPlayerbot.RandomBotAutoCreate = 1`. For complete operational instructions, see [Resetting the managed bot pool](../bot-pool.md#reset-modes). Logins are batched through `AiPlayerbot.RandomBotsMaxLoginsPerInterval` (30 per interval).

</details>

### `AiPlayerbot.RandomBotAccountPrefix`
Sets the username prefix used when auto-creating new managed pool accounts.
**Default:** `RNDBOT` · **Values:** string text · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Defines the account name prefix assigned to newly created bot accounts (such as `RNDBOT004213`).

This prefix is also used at the server console to list legacy accounts available for adoption. Note that naming prefix alone does not grant pool status: an account must be registered in the `tortoise_bots_pool_account` database table to be recognized as a managed pool account.

</details>

### `AiPlayerbot.PinnedBots`
Comma-separated pool bot names kept logged in, skipping rotation.
**Default:** `(empty)` · **Values:** comma-separated names · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Names of pool bots that stay logged in continuously while the pool is active, skipping normal rotation and idle logouts.

Pinned bots log in when pool logins run (still gated by `RandomBotLoginWithPlayer` when enabled, so they stay offline while no human is online). Names that do not exist or do not belong to the managed bot pool are ignored with a log notice.
</details>

### `AiPlayerbot.RandomBotStartLevelMin` / `RandomBotStartLevelMax`
Defines the level range randomly assigned to a newly created pool bot on its very first login.
**Default:** `5` / `60` · **Values:** integers 1..60 · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Newly generated random bots get a level between `RandomBotStartLevelMin` and `RandomBotStartLevelMax` on their first login, before starter skills, professions, and starter gear. This spreads a fresh pool across level brackets at once.

To test specific brackets, narrow the range (for example `10` / `15`). Gear seeding starts at level 5: a bot that rolled level 1-4 keeps its level-1 outfit until it gears from loot and quests. To start all bots at level 1 and have them level naturally, set both keys to `1`.

Lineage alts (see [`RandomBotLineage`](#aiplayerbotrandombotlineage)) always start at level 1, whatever these keys say: the range only populates a fresh world.

</details>

### `AiPlayerbot.LevelLadder`
Rotates the active online bot population across structured level bands.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When enabled, the server ensures online pool bots are distributed evenly across level brackets (such as 1-5, 6-10, up to 56-59, with level 60 capped at a set percentage). This prevents high-level bots from crowding out low-level leveling zones.

Related tuning settings:

- `AiPlayerbot.LevelLadderBandSize` (default `5`): Width in levels for each ladder band.
- `AiPlayerbot.LevelLadderMaxLevelShare` (default `10`): Percentage ceiling for level 60 bots in the online pool.
- `AiPlayerbot.LevelLadderLogMinutes` (default `5`): Frequency in minutes for logging ladder distribution summaries.

Setting `LevelLadder = 0` reverts to ring rotation over the whole managed pool.

</details>

### `AiPlayerbot.LevelLadderBandSize`
Number of character levels grouped into each ladder band when calculating level distribution.
**Default:** `5` · **Values:** integer levels · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Defines the width of each leveling bracket (for example, 5 levels groups characters into 1-5, 6-10, 11-15, etc.).

When bots log in, the level ladder evaluates shortfalls in each band to keep bot numbers balanced across leveling zones rather than clustering in one level range.

</details>

### `AiPlayerbot.LevelLadderMaxLevelShare`
Maximum percentage share of total online target bot population allocated to level 60 characters.
**Default:** `10` · **Values:** percentage (1..100) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Caps the proportion of max-level (level 60) characters permitted in the active online pool.

A ceiling of 10% ensures end-game bots do not crowd out leveling bots in open-world zones, while still keeping capital cities and high-level dungeons populated.

</details>

### `AiPlayerbot.LevelLadderLogMinutes`
Interval in minutes between log messages reporting active bot population distribution by level band.
**Default:** `5` · **Values:** minutes (minimum effective 1) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Emits a periodic summary table in the server log showing how many bots are currently online in each level band and how closely the ladder matches target quotas.

Values below 1 are clamped to a 1-minute cadence.

</details>

### `AiPlayerbot.RandomBotLineage`
Level 60 pool bots roll level 1 alts when the level bands below 60 run short of pool characters, so the low zones never empty and no pool reset is needed.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Once a minute the server counts every pool character below level 60 (online or not). While that count is below `LineageLowBandReserve` times the level ladder's online target for those bands, the level 60 with the smallest lineage rolls an alt: a new level 1 character of its faction, in a class the line does not have yet, with a new name and nothing from the parent. The 60 stays in the pool. The online bot count does not change, so this costs no CPU. Nothing is ever deleted; creation stops at `LineagePoolCeiling`. See [Lineages](../bot-pool.md#lineages-level-60s-roll-new-level-1-alts).

</details>

### `AiPlayerbot.LineageLowBandReserve`
How many pool characters below level 60 the lineages keep in stock, as a multiple of the level ladder's online target for those bands.
**Default:** `2` · **Values:** integer multiple (`0` never rolls) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

With 1,000 bots online and level 60 capped at 10 %, the bands below 60 want 900 online, so the default keeps 1,800 pool characters below 60. Lower means slower database growth but thinner low zones between relogs; higher means busier low zones and faster growth.

</details>

### `AiPlayerbot.LineagePerHour`
Maximum lineage alts created per hour.
**Default:** `10` · **Values:** count per hour (`0` stops new alts) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Alts are spaced evenly (one every 3600 / value seconds) rather than created in a burst, so a fresh realm where many bots reach 60 at once does not spawn hundreds of characters in a day. The spacing uses the last creation time from the lineage table, so a restart does not reset it.

</details>

### `AiPlayerbot.LineagePoolCeiling`
Safety ceiling for the pool, as a multiple of the online bot count. At or above it no lineage alt is created.
**Default:** `10` · **Values:** integer multiple (minimum `1`) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

With 1,000 bots online the default allows 10,000 pool characters, roughly 3 GB of character data. Reaching it only stops new alts: nothing is deleted. The server log says so once and the dashboard's Server panel shows "ceiling reached".

</details>

### `AiPlayerbot.LineageJoinParentGuild`
A lineage alt joins its parent's guild.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Only when the parent's guild has no real player's character in it and is below `AiPlayerbot.GuildMaxBotLimit`. An alt never lands in a player's guild unasked. The alt joins at the lowest rank.

</details>

### `AiPlayerbot.RandomBotTimedLogout`
Enables timed logout rotation for random pool bots.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When enabled (`1`), pool bots are logged out and rotated once their online time exceeds `MaxRandomBotInWorldTime`.

Set to `0` to stop time-based rotation. Stall detection still applies: also set `RandomBotStallRelogMinutes = 0` to fully switch off idle relogs.

</details>

### `AiPlayerbot.MaxRandomBotInWorldTime`
Maximum duration in seconds a random bot remains logged into the world before session relog.
**Default:** `21600` (6 hours) · **Values:** seconds · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Configures the upper session duration limit (default 6 hours) an autonomous pool bot may stay online before being cycled out for another character from the offline pool.

Requires `AiPlayerbot.RandomBotTimedLogout = 1`.

</details>

### `AiPlayerbot.MinRandomBotRandomizeTime` / `MaxRandomBotRandomizeTime`
Minimum and maximum interval in seconds between unseeded-gear backstop sweeps.
**Default:** `21600` / `86400` · **Values:** seconds · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Defines a timer (default 6 to 24 hours) that retries gear seeding for pool bots that entered the world unseeded.

When the timer fires, a level 5+ bot that never got its starter gear gets it then. This needs `AiPlayerbot.RandomGearUpgradeEnabled = 1`, never touches earned gear, and skips claimed bots.

</details>

### `AiPlayerbot.RandomBotStallRelogMinutes`
Relogs a sub-60 bot that earns no experience for this many minutes.
**Default:** `45` · **Values:** `0` disabled, `1`..N minutes · **Restart:** needed

Relogs a bot below level 60 that earns no experience for this many minutes.

<details>
<summary>How it works in detail</summary>

A small fraction of leveling bots stall after a level-up. When enabled, a bot below level 60 that gains no experience within this time is logged out and cycled back into the pool. Set to `0` to switch stall detection off.
</details>

### `AiPlayerbot.RandomBotMaxLevel`
Caps the equipment and item lookup tables used when random bots roll for gear.
**Default:** `60` · **Values:** integers 1..60 · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Item tables used when random bots roll gear. It does not cap bot levels: a bot still levels normally past whatever value this sets. Lower it (for example `40`) for low-level realm experiments.

</details>

### `AiPlayerbot.minEnchantingBotLevel`
Sets the minimum character level at which bots automatically receive permanent gear enchantments.
**Default:** `10` · **Values:** integers 1..61 · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Bots at or above this level get permanent enchantments matched to class and spec from non-reputation tier-0 sources. Grey items never get them; white items start at 10 levels above, green at 5 above, and epics get the best ones.

Below this level, gear remains unenchanted. Setting this to `61` completely disables autonomous bot enchanting.

</details>

### `AiPlayerbot.RandomBotInvitePlayer`
Allows masterless pool bots in the open world to invite solo human players to questing groups.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When enabled, wandering random bots near a solo human player of similar level (within spell distance) will periodically send group invitations to form questing parties.

Off by default because the repeated invitations annoy players. Claimed guild bots never send these invitations, whatever this setting says.

</details>

### `AiPlayerbot.RandomBotGroupNearby`
Allows masterless pool bots to spontaneously form questing parties and dungeon groups with one another.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

By default, random bots do not form bot-only groups in the open world. Invites inside shared guilds are additionally supported via `RandomBotGuildNearby` (default `1`).

Setting this to `1` lets pool bots group with each other. This does not affect player invites, which are handled by `RandomBotInvitePlayer`.

</details>

### `AiPlayerbot.RandomBotRaidNearby`
Lets a small share of pool bots roll raid-group types, so five-member bot groups can convert to raids.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

With this on, about 5% of grouping rolls pick a raid group type. Group-to-raid conversion itself is unconditional once five bots group.

</details>

### `AiPlayerbot.RandomBotGuildNearby`
Allows masterless pool bots to invite nearby unguilded bots into their guild.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When enabled, bot guild members will periodically invite nearby guildless bots into their guild.

</details>

### `AiPlayerbot.RandomBotFormGuild`
Off by default: bots do not found guilds on their own. When on, eligible pool bots travel to a guild master, buy a charter, gather the signatures the core requires from nearby bots and register the guild.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When on, an eligible bot (above level 10, no guild and no invite, enough spare coin) walks to a guild master and buys a charter named "<Bot> Guild".

It then asks nearby unguilded bots of its own faction to sign; once the core's signature count is reached it walks back and registers the guild.

Founded guilds keep inviting bots and interested players.

</details>

### `AiPlayerbot.GuildMaxBotLimit`
Membership limit for bot invites into a single guild.
**Default:** `1000` · **Values:** integer count (1..N) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Guilds at this size stop getting new bot invites. Bots in over-full guilds leave through the normal guild-size rules.

</details>

### `AiPlayerbot.TalentsInPublicNote`
Bots write their spec, talents and both primary professions with skill into their guild public note.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

A guilded bot shows a line like `Arms 31/20/0 Mi245 BS230`: a short spec label, spent talent points per tree, then each primary profession as a two-letter code plus skill (Al, BS, En, Eg, Hb, LW, Mi, Sk, Ta). Short labels keep spec, talents and both professions inside the 31-character guild note cap.

The note refreshes at once when talents change and at most every few minutes when only profession skill changed. Writing the bot's own public note needs no guild rank right. Bots never read or write officer notes.

</details>

### `AiPlayerbot.ProfessionsGrowWithLevel`
Pool bots get profession skill of level x 5 and every trainer recipe they qualify for.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

With this on, a pool bot's profession pair keeps pace with its level: skill randomly between level x 4 and level x 5, with all qualifying trainer recipes granted automatically.

With this off, bots still get their profession pair at level 5, but only as the real rank-1 Apprentice of each profession (skill 1, no automatic recipes). Further ranks and recipes come only from trainers, which bots already visit, and skill from gathering and from crafting when it gives a skill-up. Switching the setting changes nothing for existing bots: they keep the skill and recipes they already have.

Use at your own risk: bots levelling a profession from 1 to 300 on their own has not been tested.

</details>

### `AiPlayerbot.BotProfessionSpecializations`
Pool bots earn profession specialization spells directly at the skill gate:

- Engineering Goblin/Gnomish at skill 200; Blacksmithing Armorsmith/Weaponsmith plus Axe/Hammer/Swordsmith at 200.
- Leatherworking Dragonscale/Elemental/Tribal at 225; Turtle Jewelcrafting Gemology/Goldsmith at 225.
- The player quest chains are exclusive per branch, but bots never run them, so knowing all branches together is safe.
- Only pool bots; real players are never touched. Tailoring, alchemy and enchanting have no specialization spells in this core's data.
**Default:** `2` · **Values:** `0` off, `1` one branch per bot (by guid, never flips), `2` all branches · **Restart:** needed

<details>
<summary>How it works in detail</summary>

The grant runs on every profession skill pass (seed, level-up, login), so a bot that skills up to the gate earns the spells without visiting the quest chain. With `ProfessionsGrowWithLevel` on, the spec-gated schematics, patterns and plans land too; organic bots (`ProfessionsGrowWithLevel` off) earn them from the world instead.

</details>

### `AiPlayerbot.EnableGreet`
Master switch for bot greetings when passing real players.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Controls whether bots acknowledge passing human players with friendly text emotes. Greetings trigger at most once per encounter.

Bots never greet other bots, preventing chat spam in crowded areas. Setting this to `0` completely silences all greetings across all bots.

</details>

### `AiPlayerbot.GreetCooldown`
Cooldown in seconds before a bot may greet the same human player again.
**Default:** `600` · **Values:** seconds (0..N) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Prevents repetitive greeting spam when a player repeatedly walks in and out of a bot's perception radius. A player is greeted at most once within this time window by any given bot.

</details>

### `AiPlayerbot.RandomBotGreet`
Allows masterless pool bots to greet players in addition to player-owned bots.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

By default (`0`), greeting emotes are restricted to bots with a live (online) master. This prevents hundreds of roaming pool bots in starting zones from overwhelming visitors with greeting emotes.

Set to `1` to allow all masterless open-world pool bots to greet players.

### `AiPlayerbot.PassingBuffs`
Pool bots buff (and sometimes heal) real players they pass in the world.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

A passing priest casts Power Word: Fortitude, a druid Mark of the Wild, a mage Arcane Intellect (mana users only), a paladin one Blessing fitting the player's class; a passing priest or druid lands Renew or Rejuvenation on a player below 35% health. Only instant casts on the move: the bot never stops, turns around or leaves its travel. Buffs roll 1 in 5 per try with a 10-minute cooldown per bot-player pair (both are settings, see below); heals roll 1 in 2 with a 60-second cooldown.

</details>

### `AiPlayerbot.PassingBuffChance` / `PassingBuffPauseSeconds` / `PassingBuffRetrySeconds`
How often a pool bot buffs a real player it passes. Needs `AiPlayerbot.PassingBuffs = 1`.
**Default:** `20` / `600` / `0` · **Values:** percent (0-100) / seconds / seconds · **Restart:** not needed (`.reload config`)

<details>
<summary>How it works in detail</summary>

- **`PassingBuffChance`:** the chance per try. `100` always goes ahead, `0` never. A try can still fail after the roll: the bot has too little mana, or the player already has the buff.
- **`PassingBuffPauseSeconds`:** after a buff, the same bot leaves the same player alone for this long.
- **`PassingBuffRetrySeconds`:** at least this long between two tries of the same bot on the same player, won or lost, also when the player leaves and comes back. `0` adds no wait: from the second check on (one every 2.5 seconds) a bot in range tries at every check.
- Heals don't use these settings.
- **Log:** `TortoiseBots: PASSBUFF settings chance=<n> pauseSec=<n> retrySec=<n>` at the start and on every change. `TortoiseBots: passing buff <bot> -> <player> (<buff>)` for each buff. `TortoiseBots: PASSBUFF player skipped: <name> (<reason>), ...`, at most once a minute, names the players online that no bot can buff: `GM mode` (neutral to every bot, also with `.gm visible on`) or `invisible`. With nobody to name there is no line.

</details>

### `AiPlayerbot.TownDuels`
Now and then two free pool bots walk to a marked spot outside a city and duel each other, while a player is near.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** not needed (read again within 10 s of `.reload config`, as are the five settings below)

| Setting | Default | Meaning |
| :--- | :--- | :--- |
| `AiPlayerbot.TownDuelEverySeconds` | `300` | Average pause between two duels at one spot (10-86400): each is half to one and a half times this, from the end of one. |
| `AiPlayerbot.TownDuelMaxPairs` | `1` | Pairs at the same time at one spot (1-5). |
| `AiPlayerbot.TownDuelPlayerYards` | `100` | How near a player, or a test anchor, has to be to the spot (10-1000). |
| `AiPlayerbot.TownDuelPickYards` | `200` | How far from the spot the bots may be picked (20-500). |
| `AiPlayerbot.TownDuelSpots` | three spots | `name\|map x y z;name\|map x y z`, at most 16. With one bad entry none is used (logged). |

<details>
<summary>How it works in detail</summary>

Picked are pool bots of level 10 and up, at most 3 levels apart and on the same side, with 90% health or more, awake, standing, in no group, fight, queue, hire or run. A bot on a guild order, a forced trip or one just choosing its next trip is left alone; any other trip gives way to the duel and is not put back, the bot chooses a new one afterwards. They walk to the spot, stop 10 yards apart, and one asks the other. A pair is called off when one logs out, dies, teleports, is claimed, joins a group or is attacked on the way, and when the duel lasts longer than 3 minutes. Either way both go back to their own routine. The capitals allow no duels, so the spots are outside the gates: `stormwind-gate`, `goldshire` and `orgrimmar-gate`. The pause runs on without a player, so a spot nobody has been near for a while has its first duel soon after someone comes.

The server log has one line per step, and `bot_events.csv` a `TownDuel` row:

```text
TortoiseBots: town duel picked id=7 spot=goldshire a=Anna b=Bert levels=12/14 yards=80/35
TortoiseBots: town duel asked id=7 spot=goldshire by=Anna to=Bert walkSeconds=21
TortoiseBots: town duel started id=7 spot=goldshire by=Anna to=Bert waitSeconds=4
TortoiseBots: town duel ended id=7 spot=goldshire winner=Bert loser=Anna how=won seconds=38 petDebuffs=0
TortoiseBots: town duel debuffs id=7 spot=goldshire petDebuffs=1
TortoiseBots: town duel cancelled id=8 spot=goldshire a=Cara b=Dirk reason=combat who=Dirk phase=walk seconds=12 accepted=0
TortoiseBots: town duel death id=7 spot=goldshire bot=Anna phase=after killer=creature name="Mangy Wolf"
TortoiseBots: town duel after id=7 spot=goldshire bot=Bert state=alive movedYards=143 goal=1 combat=0 duel=0 health=100
TortoiseBots: town duel no pair spot=goldshire free=1 gone=0 fighting=2 grouped=0 busy=3 noTrip=0 forced=1 choosing=0 order=0 noDuel=0 level=4 health=1 rested=2
```

- `ended` is a duel with a winner (`how=fled`: the loser left the area or gave up). `cancelled` with `phase=fight` is a duel that had started. Once no pair is open, `started` = `ended` + `cancelled phase=fight`, and `asked` = `started` + `cancelled phase=asked`.
- `petDebuffs` on `ended` is how many debuffs of the partner's pet were taken off the two when the duel ended, `0` when there were none. The core takes off only the partner's own, and a pet's poison would kill a loser left with 1 health.
- `debuffs` is the same for those no `ended` line counts: found in the seconds after it, or left by a duel that was called off. It is written only when there was one.
- `reason` is `switchedOff`, `offline`, `died`, `teleported`, `claimed`, `grouped`, `combat`, `tripLost`, `walkTimeout`, `lowHealth`, `noDuelArea`, `otherDuel`, `refused`, `notAccepted`, `declined`, `tooLong` or `interrupted`. `who=-`: no one bot is the cause. `accepted=1`: the other bot had said yes to the challenge (always so with `phase=fight`); `0` it had not, or was not asked yet.
- `death` is a real death of one of the two, from the pick until 2 minutes after the duel. `killer` is `partner`, `player`, `creature`, `self` or `none`; `name="-"` when nobody did it.
- `after` comes 2 minutes after the end of a duel that had started, one per bot; its last five fields are `-` for a bot that is `offline` or `dead`.
- `no pair` counts the pool bots in reach by why they were not picked (`free`: nothing against it, but no partner), at most every 5 minutes per spot. A trip holds one back as `noTrip` (it has no travel target), `forced` (sent by a command or another service), `choosing` (a search for the next trip is running) or `order` (a leg of a guild order or meeting).

</details>

### `AiPlayerbot.OpenGroupQuest`
Two free pool bots near a player that need the same creatures or drops for a quest form a party and do it together.
**Default:** `0` · **Values:** `0` off, `1` count only (matches are logged, no party is made), `2` form pairs · **Restart:** not needed (read again within 10 s of `.reload config`, as are the settings below)

| Setting | Default | Meaning |
| :--- | :--- | :--- |
| `AiPlayerbot.OpenGroupMaxNear` | `2` | Pairs around one player at the same time (0-20). A pair sent off from there still counts. |
| `AiPlayerbot.OpenGroupNearPct` | `33` | At most this part, in percent, of the free bots in the field around the player is in a pair, rounded (0-100). |
| `AiPlayerbot.OpenGroupMaxBots` | `24` | Bots in these groups on the whole server (0-200). |
| `AiPlayerbot.OpenGroupLevels` | `3` | How many levels the two may be apart (0-10). |
| `AiPlayerbot.OpenGroupPartnerYards` | `100` | How far apart the two may stand when they are picked (10-300). |
| `AiPlayerbot.OpenGroupTargetYards` | `500` | How far the quest target may be from both (50-2000). |
| `AiPlayerbot.OpenGroupMinutes` | `20` | A pair parts after this long at the latest (1-120). |
| `AiPlayerbot.OpenGroupLoseYards` | `150` | Farther apart than this they have lost each other (60-1000) ... |
| `AiPlayerbot.OpenGroupLoseSeconds` | `60` | ... and part after this long (5-600). The clock stands still while one is dead or fights. |
| `AiPlayerbot.OpenGroupDeadMinutes` | `5` | They part when one is dead this long (1-60). |
| `AiPlayerbot.OpenGroupStallMinutes` | `5` | They part this long after the last kill; before the first one, after they got there or, if they never do, after the start (1-60). |
| `AiPlayerbot.OpenGroupTownYards` | `150` | A bot this near an innkeeper or flight master is in a town and is not picked (0-1000; `0`: only inns and capitals count as town). |
| `AiPlayerbot.OpenGroupSearches` | `10` | How many quests at most are looked up for targets in one look around a player (1-100). Two bots that share more of them go on at the next look. |
| `AiPlayerbot.OpenGroupControlPct` | `0` | For a test: this part of the matches, in percent, is only watched and forms no pair (0-100). |
| `AiPlayerbot.OpenGroupArea` | `0` | Bots that grind in the same place, without a shared quest: `0` off, `1` count only, `2` form pairs. It works with `OpenGroupQuest` on or off. |
| `AiPlayerbot.OpenGroupAreaLevels` | `2` | How many levels bots of an area group may be apart (0-10). |
| `AiPlayerbot.OpenGroupAreaMinutes` | `10` | An area group parts after this long at the latest (1-120). |
| `AiPlayerbot.OpenGroupSizeMax` | `3` | Bots in one group of either kind (2-3). |
| `AiPlayerbot.OpenGroupChatMinutes` | `0` | At most this often a player gets a line in General chat from a free bot that looks for company (0-1440; `0` never, a good start is `10`). |

All other limits hold for both kinds of group together.

Set `AiPlayerbot.ReapEmptyGroups = 1` before the server starts when you form groups here: every party that ends leaves an empty group in memory, and only that setting frees it. It is read once, so a reload is not enough.

"Around a player" is `AiPlayerbot.LivingNearRadiusYd` (200 yd). A test anchor counts as a player.

<details>
<summary>How it works in detail</summary>

Every 5 seconds the free pool bots around each player are looked at: alive, awake, out of combat, out of towns and dungeons, in no group, queue, hire or run, not on a guild order or a forced trip, with room in their bags and whole gear. The two sides are parted before any two bots are compared, and the side is checked once more right before the party is made, so a party never has both. Of the possible pairs the first is one with two different roles (tank, healer, damage), then the nearest two. One new pair at most per player and look, and none while the average server tick is above 45 ms.

The target is a creature that is not elite, for an objective both still need, at the spawn point nearest the player. The bot nearer to it leads and walks there, the other one follows. Loot is free for all; a quest item still goes to one of them only. After 90 seconds without a kill the leader goes on to the next spawn point. When one of the two is finished with the quest, they go on until the other one is too. As long as the pair lasts, neither chooses a trip of its own, and both keep away from elites like a bot alone. Neither goes after an enemy player, but both fight back. One that is dead or lost has no say in the next spawn point. A pair never invites a player.

An area pair is looked for only when no quest pair was made. One of the two has to be on a grinding trip: it leads and keeps that trip. The other one is on such a trip too or fights nearby. Two that share a quest are left for a quest pair while `OpenGroupQuest` is on, unless no target of it was found in reach during the last minute. After 90 seconds without a kill the leader goes on to another spawn point of the same creatures.

A third one joins a pair around the same player by the rule that made the pair, measured against the leader. It counts toward `OpenGroupNearPct` and `OpenGroupMaxBots`, not toward `OpenGroupMaxNear`. When one of three is lost, dead too long, taken, invited, offline or has an errand, only that one leaves; if it led, another one takes over. Of two, both part. While one of them is between two maps, the group waits for it, for 5 minutes at most.

The chat line is said by the nearest free bot of the player's side, within `OpenGroupLevels`, that needs something for a quest the player has not finished either: "Anyone up for ...?". The bot stays without a group for the next 3 minutes, so an invite finds it free. Everybody on that channel reads it. Without anybody on it nothing is said, and a test anchor gets no line.

Only the parties made here are counted, limited and ended. Raids, players' groups and dungeon crews are left alone, and so is a bot of a pair that turns up in one. When a player of the same side invites one of the two, the pair ends first and the invite goes through; the bot answers it as always. A party with a player in it, or one that a commander's `cmd` binding took over, is no pair any more and goes on as theirs; its loot goes back from free for all to what it was before.

The server log has one line per step, and `bot_events.csv` an `OpenGroup` row:

```text
TortoiseBots: open group matched id=7 kind=real reason=quest quest=33 objective=1 target=299 a=Anna aLevel=5 aSide=alliance b=Bert bLevel=6 bSide=alliance playerYards=80 yards=42 targetYards=130
TortoiseBots: open group formed id=7 kind=real ... (the same fields)
TortoiseBots: open group ended id=7 kind=real ... playerYards=95 end=done seconds=412 arrivedSec=31 firstKillSec=12 kills=9 deaths=0 togetherPct=93 inSightPct=100 points=2 deadMaxSec=0 aKills=5 aDeaths=0 aQuest=2/8/8 aEliteFights=0 aEliteKills=0 bKills=4 bDeaths=0 bQuest=1/8/8 bEliteFights=0 bEliteKills=0 strategies=same
TortoiseBots: open groups mode=2 area=0 real=1 watched=0 oldestSec=96 matched=1 formed=1 joinFailed=0 mixedRefused=0 noGoal=0 capped=8 busy=0 joined=0 left=0 chat=0 noChannel=0 | ended off=0 ... | near players free=1 gone=0 ...
```

- `kind=watched` is a match that was only watched (`OpenGroupQuest` 1, or `OpenGroupControlPct`): the same bots, limits and fields, but no party. It ends only with `off`, `offline`, `gone`, `taken`, `done` or `time`.
- `reason` is `quest` or `area`; an area group has `quest=0 objective=0`. A third bot has the fields `c`, `cLevel` and so on.
- `open group joined` (the third one came: `seconds` since the group's start, `yards` from the leader) and `open group left` (one of three went: the head names the two that stay, `left` the one that went, with its own `end`, `seconds` and counts). `kills` and `deaths` at the end are those of the bots still in the group.
- `open group chat id=0 bot=Cleo level=13 side=alliance quest=33 playerYards=60` is a line said in General. `noChannel` in the minute line counts those not said because nobody is on the channel.
- `a` is the leader. `aQuest` is how much of the quest it had at the start, at the end, and needs, over all objectives together.
- `end` is `done` (neither needs anything of the quest any more), `time`, `stall` (at the target, `OpenGroupStallMinutes` without a kill), `notArrived` (never got to the target in that time), `dead`, `lost`, `errand` (full bags or broken gear), `noTarget` (no spawn point left in reach), `goalLost` (the leader's trip was taken away over and over), `taken` (claimed, hired, queued or in another group), `player` (a player is in the party), `invited` (a player invited one of the two), `gone` (between maps, in a dungeon or on a flight for 30 seconds), `offline` or `off` (the setting).
- `arrivedSec` counts from the start, `firstKillSec` from the arrival. `-1` in any field: it never happened, or there was nothing to measure.
- `togetherPct` is the time within 60 yd of each other, after the arrival and with both alive. `inSightPct` is the time one of the two was within `LivingNearRadiusYd` of a player. `deadMaxSec` is the longest one of them lay dead.
- `aEliteFights` counts the elites the bot fought, each once, looked at once a second, whoever began the fight. Each one also has its own line when it begins, `open group eliteFight id=7 kind=real bot=Anna level=12 elite=448 eliteLevel=11 began=pair`. `began` is `elite` (it was after one of the two, or a pet, a look earlier), `pair` (it was not after them when the bot went for it), `unclear` (both were at it at the first look) or `helps` (the other one of the pair had fought it first).
- `strategies=changed`: a bot does not have the same strategies as before the party; `-` for a watched pair or a bot that is gone.
- The last line comes once a minute while the setting is on or a pair is open. `mixedRefused` counts pairs of two sides stopped right before the join and has to stay `0`. `near players` counts the bots of the last look by the first reason they were not picked (`free`: none).
- `joinFailed` instead of `formed`: the party could not be made; both bots go back to their own routine.

</details>

### `AiPlayerbot.EventHelpers`
Free pool bots help at a timed event when its module asks for them.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** not needed (read again within 10 s of `.reload config`, as are the settings below)

| Setting | Default | Meaning |
| :--- | :--- | :--- |
| `AiPlayerbot.EventHelpersMax` | `10` | Helpers on the whole server at the same time (0-50). They do not count in `OpenGroupMaxBots`. |
| `AiPlayerbot.EventHelperLandMinYards` | `100` | A parked helper comes into the world at least this far from the place where the helpers meet (0-1000) ... |
| `AiPlayerbot.EventHelperLandMaxYards` | `300` | ... and at most this far (50-2000). |
| `AiPlayerbot.EventHelperFightYards` | `150` | The helpers fight an enemy of the event that is this near to the place where they meet, or that fights one of them (10-300). |

Set `AiPlayerbot.ReapEmptyGroups = 1` before the server starts when you use helpers: every party of theirs leaves an empty group in memory, and only that setting frees it.

<details>
<summary>How it works in detail</summary>

It needs a core with `WorldEventShared.h` and an event module that asks, such as mod-world-events; without them it does nothing. It does not need any `OpenGroup` setting. A request names the side, the levels, how many bots are wanted and how many are needed at least. While some are missing, the free pool bots are looked at every 5 seconds: alive, in no group, queue, hire or run, not on a guild order or a forced trip, with room in their bags and whole gear. Awake ones must be in the event's zone and near enough to walk there before the start; parked ones come from anywhere. One that can tank and one that can heal by the dungeon finder's own check go first, damage dealers take the other places, and the place of a role nobody can fill. A party has five bots at most. The side and the level are checked again for every bot that is picked.

A parked helper comes into the world between the two distances above, at a point no real player can see (the same check as for a bot that lands near a player), and walks in. If no such point is found for a minute, it is let go, and only awake bots are looked for during the next minute. Every helper is on a forced trip to the meeting place and stands still there; hurt ones eat and drink first. As soon as two are there they make a party. One that can tank leads it: the others wait for it until 30 seconds before the start, and it takes over the lead if it comes later. A helper chooses no trip of its own, goes after no enemy player and counts for elites as a bot alone. They do not start the event: they wait until it runs, a real player is near and one of its enemies is within `EventHelperFightYards` or fights one of them. A boss that is still on its way is left alone, and until the fight the helpers go on to the meeting place. If something attacks them on the way, they fight back.

In the fight the tank opens on the boss, and the others follow once it fights (at once without a tank). Damage dealers go for the boss first and for the other enemies after it, but take whatever attacks the healer. Nobody runs to an enemy farther away than that. The healer stays near and heals its party; a player outside the party gets no heals from it. Only for these helpers, only for the enemies the event names and only while its fight is on, the rules that keep a bot alone away from elites do not hold; any other elite stays forbidden. A helper never loots the event's enemies, also not in the 10 minutes after it was let go. One that dies runs back and joins in again while at least 3 minutes are left; later it is let go. At the end each helper leaves as soon as it is out of its fight, after a minute at the latest. While one of the party is between two maps, nobody leaves the party until it is back, for 5 minutes at most.

Nobody is picked with less than 3 minutes of the event left (`late`), while the average server tick is above 45 ms (`busy`), at the cap (`full`), or when the cap leaves too few for the event (`tooFew`).

```text
TortoiseBots: event help asked event=world-events:stitches number=3 side=alliance levels=33-38 wanted=5 atLeast=3 startsInSec=240
TortoiseBots: event help picked event=world-events:stitches number=3 bot=Anna level=35 side=alliance class=1 role=tank from=awake yards=210
TortoiseBots: event help look event=world-events:stitches number=3 have=0 picked=5 | free=22 gone=0 ... canTank=2 canHeal=4
TortoiseBots: event help landed event=world-events:stitches number=3 bot=Berta yards=180 tries=1
TortoiseBots: event help arrived event=world-events:stitches number=3 bot=Anna role=tank startsInSec=150
TortoiseBots: event help party event=world-events:stitches number=3 leader=Anna members=5
TortoiseBots: event help fights event=world-events:stitches number=3 bot=Anna enemy=412 enemies=1
TortoiseBots: event help ended event=world-events:stitches ... end=over coming=5 there=5 thereAtStart=5 dead=1 result=won
```

- `number` is new for each turn of the event. `yards=-1`: the bot was parked. `startsInSec` is below 0 when the event runs already.
- `look` comes for the first look, for each one that finds somebody, and once a minute while nobody is found. Its counts are the bots of the right side and level by the first reason they were not picked (`free`: none). Of the parked ones up to 60 free ones are looked at, in random order.
- `refused` gives the reason once, when it changes. `left` comes for each helper that is let go: at the end of the event (`why` is the `end`), or before it, and then its place is filled again: `offline` for 30 seconds, `taken` by something else, `noLanding`, `strayed` (it had arrived and was more than 150 yards away for a minute), or `dead` (with too little time left to come back).
- `strategies=same` on `left`: the bot has the strategies it had before. `-`: it was still parked, or is offline.
- `joinFailed` (once per event): a helper could not get into the party; it is tried again every second.
- `end` is `over` (the request is gone), `timeUp` or `off` (the setting). `thereAtStart` is how many were there when the event began (`-1`: it did not begin), `dead` counts deaths of helpers. `result` is `won` (the helpers saw the boss, or every enemy, dead), `lost` (they fought, but not that) or `noFight` (they never attacked).
- `fights` comes once, with the first attack. `enemy` is the creature entry.
- `bot_events.csv` gets a row `EventHelp` for each helper when it is `picked`, has `arrived` the first time and has `left`: event, number, bot, level, side, class, role, from (`awake` or `parked`), seconds from the pick to the arrival (`-1`: not arrived), deaths, and end (the `why` of `left`; `-` until then).

</details>

### `AiPlayerbot.RandomBotShowHelmet` / `RandomBotShowCloak`
Controls whether pool bots wear their helmet and cloak.
**Default:** `1` / `1` · **Values:** `0` hide, `1` show · **Restart:** needed (takes effect on the bots' next login after restart; no database reset required)

<details>
<summary>How it works in detail</summary>

Set to `0` and pool bots (the masterless bots of the shared pool) hide their helmet and/or cloak on their next login. The setting does not touch hired companions or a player's own bots: they keep the character's display flags, which individual players manage per character with the `flag helm|cloak on|off|toggle` chat command. The setting lives in the character's flags, so it survives restarts and follows the bot.

</details>

### `AiPlayerbot.PoolBotTradeMode`
Controls whether masterless pool bots accept direct trade window requests from human players.
**Default:** `0` · **Values:** `0` off, `1` trusted, `2` buy-only, `3` sell-only, `4` unrestricted · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Governs player trading with masterless random bots:

- `0` (off): A masterless pool bot refuses trade windows opened by stranger players.
- `1` (trusted): The bot trades only with its party master, group members, or hire master.
- `2` (buy-only): The bot accepts items or gold from players but gives nothing back.
- `3` (sell-only): The bot gives items or gold to players but accepts nothing.
- `4` (unrestricted): Full open trading with any player.

Owned bots and hired companions always trade freely with their master regardless of this setting. Out-of-range values fail closed to `0`. Empty handoffs (enchant-style, nothing changing hands either way) always complete so a blocked mode cannot strand an open window. Background bot-to-bot trading (roleplay item giveaways, enchanting services) remains active regardless of this setting.

</details>

### `AiPlayerbot.TradeActionExcludedPrefixes`
Defines chat prefixes that bots ignore so addon communications do not trigger trade interactions.
**Default:** `RPLL_H_,DBMv4` · **Values:** comma-separated prefix strings · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Addon chatter with these prefixes never opens a trade window, even when the bot is named.

</details>

### `AiPlayerbot.TurtleMountAtLevel`
Grants the custom Swift Riding Turtle slow mount to random bots once they reach this level.
**Default:** `18` · **Values:** `0` disabled, integer level (1..39; higher never grants, only fires below 40) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Random pool bots between this level and level 39 automatically learn the Swift Riding Turtle mount (associated with quest 40302 and spell 30174) during character seeding and level-up updates.

Setting this to `0` disables early turtle mounting. Standard mounts at level 40 (60% speed) and level 60 (100% speed) function independently of this setting.

</details>

### `AiPlayerbot.LevelUpMounts`
Automatically awards standard racial riding skills and mounts when bots reach level 40 and 60.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When enabled, a pool bot that levels up to 40 automatically learns apprentice riding and its race's 60% speed ground mount. At level 60, it learns journeyman riding and its race's 100% epic mount.

This award is idempotent and will not duplicate mounts already owned. If set to `0`, bots leveled up from 1 keep only their turtle mount until manually re-seeded.

</details>

### `AiPlayerbot.RandomBotShopMounts`
Restricts random bots and hired companions to mounts matching their own character race.
**Default:** `0` · **Values:** `0` racial only, `1` any mount · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When set to `0`, random bots and hired companions ride strictly standard vendor mounts that correspond to their race (normal mounts at 40, epic mounts at 60). Cross-race mounts, store mounts, and rare raid or dungeon mount drops are omitted.

Setting this to `1` restores older behavior, allowing bots to ride any mount including cross-race and rare drop mounts. Player-owned alternate characters are never restricted by this setting.

</details>

### `AiPlayerbot.LowLevelMountShare`
Percent of the random pool bots (hired companions too) of level 18 to 39 that ride a mount from `LowLevelMountList` instead of the Swift Riding Turtle.
**Default:** `0` · **Values:** `0` turtle only, `1`-`100` percent · **Restart:** not needed (`.reload config`)

<details>
<summary>How it works in detail</summary>

Who gets a listed mount, and which one, follows from the bot's id, so it stays the same after a restart, and raising the share keeps the bots that already had one. A bot still below the level of its mount rides the turtle until then. Existing bots learn theirs the next time they are about to mount; a bot needs a usable mount (normally the turtle, see `TurtleMountAtLevel`) to get that far. Without riding skill every mount is as slow as the turtle.

From level 40 the racial rule (`RandomBotShopMounts`) decides again and the listed mount is left alone; with `RandomBotShopMounts = 1` a bot of 40 or more may still ride it. Setting the share back to `0` returns every bot to the turtle; the learned mount stays in its spell book, unused.

Log lines: `LOWLEVELMOUNT settings share= mounts= unreadable= dropped=` at the start and when a value changes (`dropped=-` means none), `LOWLEVELMOUNT learning bot= level= item= spell= result=` when a bot learns its mount, and, while the share is above 0, `LOWLEVELMOUNT mounting bot= guid= level= spell= item= listed=` each time a pool bot of any level starts to mount within sight of a real player or a test anchor. `listed=1` is the bot's own listed mount, `item=0` a mount without an item (class mounts, travel forms such as spell 783). A bot that mounts twice writes two lines, so count different `guid` values.

</details>

### `AiPlayerbot.LowLevelMountList`
The mounts for `LowLevelMountShare`, as `item:lowest bot level`, comma separated.
**Default:** `8630:18,12303:18,12325:18,12326:18,12327:18,50072:18,50073:18,50400:18,81251:30,81252:30,81253:30` · **Values:** item ids with a level from 1 to 39 · **Restart:** not needed (`.reload config`)

<details>
<summary>How it works in detail</summary>

Left out and named in the log: items that teach no mount, mounts that drop from loot (raid and dungeon bosses, rare drops) and mounts with their own speed. Changing the list can give a bot a different mount.

</details>

### `AiPlayerbot.RepopAtGraveyard`
Causes dead masterless pool bots to release spirit at the nearest graveyard instead of racial starter zones.
**Default:** `1` · **Values:** `0` starter zone, `1` nearest graveyard · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When enabled, dead pool bots without a live player master release to the nearest suitable graveyard (falling back to starting area coordinates). If disabled (`0`), dead bots repopulate at their race's default starting coordinates.

</details>

### `AiPlayerbot.AvoidHostileTowns`
Prevents masterless random bots from entering towns and travel paths guarded by hostile faction guards.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When enabled, masterless bots reject travel destinations, grind hubs, and movement paths that pass within 120 yards (60 yards for routes and destinations) of hostile faction town guards. Neutral town bruisers (such as Booty Bay or Gadgetzan) do not block travel, but bots will avoid starting fights in those zones.

This setting also enables the town death-loop rescue (requiring [`AiPlayerbot.RelocateHopelessDeaths = 1`](#aiplayerbotrelocatehopelessdeaths)): a bot killed near hostile town guards twice within 30 minutes is safely relocated to a friendly area on its next revive.

</details>

### `AiPlayerbot.ExtraTownGuardEntries`
Creature entries that count as town guards for `AiPlayerbot.AvoidHostileTowns`, although the data gives them no guard flag and no guard word in the name.
**Default:** `5996,5997,5998,5999,6000,6001,6002,6003` (commented out in the template; uncomment to change it) · **Values:** comma-separated creature entries · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Guards are normally found by the guard flag or by a guard title in the name (Guard, Sentinel, Grunt, Elite and similar). The default adds the Nethergarde Keep garrison and miners (Miner, Engineer, Foreman, Soldier, Cleric, Analyst, Riftwatcher, Officer): without it, Horde bots around level 50 took the soldiers for ordinary mobs and died to the keep's elites. Each listed creature still counts only against the faction it is hostile to, so Alliance bots keep using the keep.

</details>

### `AiPlayerbot.RelocateHopelessDeaths`
Rescues bots stuck in fatal death loops by relocating them to a safe nearby hub.
**Default:** `1` (commented out in the template; uncomment to change it) · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When a masterless bot suffers repeated deaths in the same hostile area or becomes trapped in an inescapable graveyard loop, the unstuck engine teleports the bot's spirit or corpse to its starting area (< level 10) or a level-fitting overworld point. The town death-loop rescue additionally needs `AiPlayerbot.AvoidHostileTowns = 1`.

</details>

### `AiPlayerbot.AbandonedInstanceGraceSec`
Grace period in seconds before a random or autonomous bot left inside a dungeon or raid instance without a real player in its group teleports back to its homebind.
**Default:** `90` · **Values:** `0` disables, `>= 1` seconds · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When a real player leaves a dungeon or raid party without disbanding it, any random or autonomous bots remaining in the instance without a real player in their group or a master in the same instance are evacuated to their homebind after the grace period elapses (no hearthstone cooldown is consumed). Re-inviting a bot before the grace period expires cancels the timer so it stays. Hired companions, non-autonomous owned alts, pinned bots, and autonomous LFG dungeon crews are excluded.

</details>

### `AiPlayerbot.UnstuckHearthLevelFit`
Requires a bot's homebind location to match its current level bracket before allowing hearthstone unstuck casts.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When a masterless bot is stuck, it will only cast its Hearthstone if its bound inn is within 10 levels of the bot's current character level. If the bind point is outgrown, the bot repopulates at a local graveyard instead.

Setting this to `0` allows a stuck bot to hearth to its bound inn regardless of how severely under-leveled that location is.

</details>

### `AiPlayerbot.StuckTravelTeleport`
Safely teleports masterless bots to their travel destination if pathfinding makes no progress after multiple attempts.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

If a masterless pool bot's travel trip hits the stuck retry limit (about six failed moves), it teleports directly to the destination point or the nearest route node within 200 yards.

Teleporting only functions on the same map, never fires while any human player is near either the bot or the destination, is rate-limited to once per 10 minutes per bot, and never applies to player-owned bots or hired companions (autonomous alts still qualify for the same-map recovery). This frees bots stranded swimming in ocean geometry.

Setting this to `0` causes the bot to abandon the destination and pick a new target instead.

</details>

### `AiPlayerbot.TravelStandCountSec`
How many seconds a bot may stand still on a trip before it counts as one failed move. Six failures give the target up.
**Default:** `0` (the old count) · **Values:** `0`, or `2` to `60` · **Restart:** not needed, `.reload config`

<details>
<summary>How it works in detail</summary>

A move can report success while the bot does not take a step, for example when the walking map only gives part of the way and the bot already stands at its end. With `0`, 5 seconds within 2 yd count as one failure, but every other move takes one off again, so the count hardly ever reaches six and the bot can stand for many minutes.

Above `0` a failure only comes off when the bot has walked out of the 2 yd circle. A bot that stands gives up after about six times the setting:
- It teleports to its goal (`StuckTravelTeleport`), when no player is within sight range of either end or the landing. Sight range is `Visibility.Distance.Continents` plus 15 yd, or `ReactDistance` when that is more. The height between player and bot does not matter.
- Otherwise it drops the target and leaves that kind of trip for 5 minutes.
- When a player can see it, it takes one small step toward the goal first. The next time at that place it drops the target.

Waiting for a boat, a lift or a group member does not count. A trip whose route holds a boat never counts, not even on the walk to the dock. The `travel stands` line (see [Logging](logging.md)) is written with either value.

</details>

### `AiPlayerbot.FlightPlanGoalYd`
How near a bot's goal must be to the goal its flight was picked for, in yards, for the flight to count.
**Default:** `0` · **Values:** `0` off (it counts for any goal), yards, try `500` · **Restart:** not needed (`.reload config`)

A bot picks its flight once, together with its trip. When it is then sent somewhere else, with `go` or for a world buff, it still walks to that flight master first. Above `0` it forgets the flight when its goal is on another map or farther than this from the old one, and walks to the new goal. See the flight plan lines in [Logging](logging.md).

### `AiPlayerbot.TravelRoads`
Whether bots on a trip of their own take the road instead of the straight way across the country.
**Default:** `0` (as before) · **Values:** `0` or `1` · **Restart:** not needed (`.reload config`)

With `1` a bot compares two ways: straight to its goal, and to the road, along it and off it again. A yard off the road counts more than one on it (`AiPlayerbot.TravelRoadsOffRoadCost`), and a piece of road beside creatures far above the bot's level counts more too. With `AiPlayerbot.AvoidHostileTowns` `1` neither the road nor the way to it or off it leads within 60 yards of guards that attack the bot's side (50 where the walk bends beside the straight line); a bot that starts there may walk out, up to 300 yards. The level of the area is not looked at. The cheaper way wins, so a bot leaves the road where cutting across gets cheaper: the closer the goal, the straighter it goes. Every piece is checked on the walking map. Where no walk is found, or the walks turn out to be such long ways round that straight on is better, the trip is planned as before. A bot keeps the way it has planned to the end of the trip, with or without roads. On the road it walks the planned line, bends and bridges included; when its speed changes on the way, it takes the shortest walk to the end of that leg (up to 150 yards).

It holds for bots that are alive, out of combat, not fleeing, without a real player to follow, and alone or the leader of their group. It needs road lines (`AiPlayerbot.TravelRoadsFile`) and works in the Eastern Kingdoms and Kalimdor. See the travel roads line in [Logging](logging.md).

### `AiPlayerbot.TravelRoadsFile`
The file with the road lines.
**Default:** empty (none) · **Values:** a path, from the server's folder or in full · **Restart:** not needed (`.reload config`)

One point a row, separated by tabs or spaces: line number, `road` or `gap` (a bridge or another break in the paint), place in the line (counting up by one), map, x, y, z. Points of a line follow each other; lines that meet share a point. The module does not bring such a file, because it is made from the game's own ground textures. One bad row refuses the whole file, with a line in the log that names it.

The file is read at the server start, also with `TravelRoads` `0`, so switching the roads on later costs next to nothing as long as the file has not changed. With `0` the bots do not use what was read. After that it is looked at again on `.reload config` while `TravelRoads` is `1`; the same file as before is not worked through again. The world stands still while a new or changed file is read. The line `roads: <n> points and <n> stretches read from <file> in <n> ms` says how long that took: over 200 ms, change the file before a start instead.

### `AiPlayerbot.TravelRoadsOffRoadCost`
What a yard off the road counts, against 1 on it.
**Default:** `1.5` · **Values:** `1` to `10` · **Restart:** not needed (`.reload config`)

At `1.5` a way over the road may be up to half as long again as the straight one, also once it is walked. At `1` the straight way always wins.

### `AiPlayerbot.TravelRoadsMinTripYd`
The shortest trip, in yards straight to the goal, that looks for a road.
**Default:** `100` · **Values:** yards · **Restart:** not needed (`.reload config`)

### `AiPlayerbot.TravelRoadsMaxTripYd`
The longest trip, in yards straight to the goal, that looks for a road.
**Default:** `3000` · **Values:** yards · **Restart:** not needed (`.reload config`)

Longer trips go over the travel nodes, with flights and boats. The road is looked for first, so with more than `3000` a bot walks trips it would have flown or sailed.

### `AiPlayerbot.TravelRoadsRetrySec`
Seconds until a trip that found no walk over the road, or was too long or out of time once walked, tries it again. A piece of road with no walk is left out 12 times as long.
**Default:** `300` · **Values:** seconds, up to `86400` · **Restart:** not needed (`.reload config`)

### `AiPlayerbot.TravelRoadsPlanMs`
Milliseconds after which a plan made in a bot's turn looks for no more walks over the road; the trip is then planned without it.
**Default:** `50` · **Values:** milliseconds, `0` = no limit · **Restart:** not needed (`.reload config`)

It is checked between two walks, so a plan can take longer by one walk (to or from the road up to 40 searches). A turn with `AiPlayerbot.BotTurnDeadlineMs` stops at that limit, if it is the lower one, and goes on in a later turn.

The first plans over a road check it piece by piece; the results are kept for all bots until the walking map or `AiPlayerbot.KeepPartOverNoPath` changes. After `.reload config` pieces and trips that failed are tried again. So right after a start some bots still go across the country. To have a road checked at once, plan it both ways with `.bot travelroute` (needs `TravelRoads` `1`; name a bot that is alone, on land and out of combat), again while it says `plan time`.

### `AiPlayerbot.TravelRoadsPoolPlanMs`
The same limit for a plan on the think pool (`AiPlayerbot.AsyncMovePlan`).
**Default:** `250` · **Values:** milliseconds, `1` to `500` (`0` counts as `500`) · **Restart:** not needed (`.reload config`)

No turn waits for such a plan, so it may check a whole road at once. A swap of walking map squares does wait for it, hence the limit. A plan that runs out of time sends the bot across the country for that trip.

### `AiPlayerbot.LandWalkFloor`
Whether the short checked walks go on the floor instead of half a yard above it.
**Default:** `0` (as before) · **Values:** `0` or `1` · **Restart:** not needed, `.reload config`

The core draws every path half a yard above the walking map. The bots' main walk sets its path on the floor, but the short walks, for example to a vendor or a door, did not, so some bots came to rest in the air. `1` treats them the same way, with the same rules for stairs and for floors over magma. In water less than 2 yards deep the short walk stays on the ground; the core's own answer there is under it. Where those rules would refuse the walk, it goes as it does at `0`. When a bot's speed changes on its way, the core draws the rest of the path anew, half a yard up again: this setting does not change that. See the floor lines in [Logging](logging.md).

### `AiPlayerbot.PathFloorLookUpYd`
How far above a path point the search for its floor starts, in yards.
**Default:** `2` (as before) · **Values:** `0.5` to `2`, try `1`; 0 or less counts as 2 · **Restart:** not needed, `.reload config`

A path point lies half a yard over the walking map, and the core looks for the floor from 2 yards above it. Where the next storey is lower than about 2.5 yards over the ground, as in a dock house, that search begins over its planks, and the bot is put up there instead of on the ground. With `1` the floor is looked for again from 1 yard above the point, by the core's own rule, wherever the core took one higher than that; with none within 4 yards below, the core's floor stands. Deep water under a low dock keeps the point 2 yards under the surface, as open water does. The rules for stairs, water and floors over magma stay the same. It holds for the main walk, and for the short walks while `AiPlayerbot.LandWalkFloor` is `1`. Paths that the core draws anew when a bot's speed changes are not touched. See the path floor line in [Logging](logging.md).

### `AiPlayerbot.PathFloorMaxUpYd`
How far above a path point its floor may lie, in yards.
**Default:** `0` (no limit, as before) · **Values:** `0`, or `2.5` and more, try `4`; over 0 and below 2.5 counts as 2.5 · **Restart:** not needed, `.reload config`

Under a wall set into a hill there is no building floor. The core then answers the hill's surface, up to 100 yards above, and the bot climbed into the air and came down again. With `4` a floor more than 4 yards above the point is not taken, and the point keeps the walking map's height. On stairs, bridges and ordinary slopes the floor lies nearer to the point than that, so they stay as they are. In dungeons nothing changes, such points are only counted: one that lies in magma or slime has to be lifted out. It holds for the main walk, and for the short walks while `AiPlayerbot.LandWalkFloor` is `1`; other places that ask the core for a height are not touched. See the path floor line in [Logging](logging.md).

### `AiPlayerbot.GapCutMinLegYd`
How short a move may get, in yards, before it goes on over a long step of its route.
**Default:** `0` (as before) · **Values:** `0` to `20`, try `3` · **Restart:** not needed, `.reload config`

Saved paths have a point every few yards, but nearly all of them also have steps of more than 11 yards. A move ends before such a step, unless it is the step from its very first point. When the long step comes right behind the first point, the move ends there, with a yard of the route or less. At the harbour of Booty Bay the bot then ran on over the step, the next move began at that first point again, and the bot went to and fro for over a minute. With `3` a move goes on over a long step that comes less than 3 yards along the route from its first point; the next long step ends it as usual. A move also starts at the point right before the long step, and not at one less than 3 yards earlier, when the bot is already on that step; else it would be led back. On it means within 5 yards of its line and no nearer to one of the steps before it, back to the one that leads to the nearest point. A bot that stands off its route beside such a step can still leave out a bend of less than 3 yards. Enemies, hazards and the length limit end a move as before. Swimming moves that go straight to their goal keep the old rule. See the long step line in [Logging](logging.md).

### `AiPlayerbot.RouteKeepOnBadJoin`
Whether a bot keeps its route when it can't get to the point where it wants to go on with it.
**Default:** `0` (as before) · **Values:** `0` or `1` · **Restart:** not needed, `.reload config`

At every move a bot looks for the point of its route to go on from. That may be a later one that is close in a straight line, up to `AiPlayerbot.ReactDistance`, so that a bot doesn't walk a loop it can cut. When such a point lies behind a wall there is no path to it. The whole route was then dropped and planned again, with the same result at the next move. On the stairs of the cathedral in Stormwind bots ran up and down for minutes. With `1` the bot goes on from where it is on its route: at once when it is within `AiPlayerbot.TooCloseDistance` (5 yards) of a point of it or of the line between two points, where it heads for the end of that line. For that it must see the place where it takes the route up, or find a path to it, for a wall can lie between. Farther away it needs a path to the nearest point, or to the one behind that when the bot is already past it; it is never sent back. If there is no path, the route is dropped as before; also when the end of the bot's own line is the point without a path and the move would end there. Cutting a loop works as before when there is a path. See the bad join lines in [Logging](logging.md).

### `AiPlayerbot.RouteKeepMaxYd`
How far a bot may be from its route when `AiPlayerbot.RouteKeepOnBadJoin` keeps it.
**Default:** `15` · **Values:** `0` (no limit) to `1000`, in yards · **Restart:** not needed, `.reload config`

It counts from the bot to the point of the route it is at, `the point it is at` in the `bad join` line. A route farther off is dropped and planned again, as without `RouteKeepOnBadJoin`. A bot in the middle of a stretch of more than about 28 yards between two points can be over the default at both ends.

### `AiPlayerbot.KeepPartOverNoPath`
Whether a path search that fails may replace the part of the way already found.
**Default:** `0` (as before) · **Values:** `0` or `1` · **Restart:** not needed, `.reload config`

A path is searched without steep ground first. On a long way that often gets only part of it, and a second search that may take steep ground follows, because some stairs are marked as steep. When the second fails, because there is no path or it has too many points for the core, the core answers with a straight line to the goal. The check for steep climbs can let that line pass, and then it took the place of the part: the route ended there. With `1` the part is kept. A route is planned on from its end, up to the usual number of steps, which costs more searches; a short walk goes only as far as the part. A bot may then stand at a dead end instead of where it started. Walks and route checks that bots keep for later are forgotten when the setting changes. The old rule stays for the links of the travel graph that bots work out (`.bot repathlink` follows the setting), for the walk orders of dungeon runs, and for the second try of the path test (travel debug command, `deadzone.csv`). See the second path searches line in [Logging](logging.md).

### `AiPlayerbot.LongSearchNodes`
Room, in nodes, for a second try when the direct way of a bot's travel plan ends short of the goal.
**Default:** `0` (no second try, as before) · **Values:** `0`, or `2049` to `16384`, try `4096`; up to 2048 counts as 0 · **Restart:** not needed, `.reload config`

A travel plan first asks the walking map for the direct way, and the travel graph (roads, flights, boats) when that ends short. The core's path search stops at 2048 nodes and hands back the part it has, and a long way through hills can need more. With this setting a direct way that ends short is tried once more before the graph is asked: with this many nodes, `AiPlayerbot.LongSearchCorners` corners looked ahead instead of 3, and at each step the part that ends nearer the goal. When it arrives, within `AiPlayerbot.SpellDistance` yards and less than 2 yards in height as for the first try, the bot walks it; else the plan goes on exactly as without it. A direct way that arrives at the first try costs nothing more.

It holds for goals less than 3,000 yards away on maps 0 and 1, and only for plans made on the think pool (`AiPlayerbot.AsyncMovePlan 1`), where the server does not wait for them. Plans made in a bot's turn, moves in a fight, short moves, walks to and from the points of the travel graph, dungeons and creatures are not touched. The second try stops at the first step that ends `AiPlayerbot.LongSearchMaxMs` milliseconds after the start of the first one; one step can still run past that. A way already found is walked to its end after a change of the setting. Each think thread that makes a second try keeps a search object of about 170 KB per map at 4096 nodes. See the direct ways line in [Logging](logging.md).

### `AiPlayerbot.LongSearchAreas`
`AiPlayerbot.LongSearchNodes` for single zones and subzones.
**Default:** empty (`LongSearchNodes` everywhere, as before) · **Values:** `area:nodes`, with commas between; the area is a number from `area_template`, the nodes are as for `LongSearchNodes`, `0` = no second try there · **Restart:** not needed, `.reload config`

`28:4096` turns the second try on in Western Plaguelands and leaves the rest of the world as it is. `28:4096,2298:0` does the same without Caer Darrow, one of its subzones. At one place the entry of the subzone counts, else that of its zone, else `LongSearchNodes`.

Start and goal of the way are looked up each for itself, and the smaller number counts: when one end is off, there is no second try. An entry above `LongSearchNodes` leaves trips from or to other zones as they are; a smaller one, or `0`, also holds for trips that start or end there. A bot from outside gets the second try once it plans again inside the zone, and a way between two places inside may cut a corner of a neighbour zone. `LongSearchCorners` and `LongSearchMaxMs` hold everywhere, and so do the limits of `LongSearchNodes` (goals less than 3,000 yards away, maps 0 and 1, plans on the think pool). The areas are looked up only when a direct way ended short, and that time counts in `LongSearchMaxMs`.

An entry that is not two whole numbers, names no known area or repeats one is skipped; the others count. Each change writes `TortoiseBots: second try by area ...` with the whole list and the skipped entries. Use the same number of nodes everywhere if you can: a think thread keeps one search object per map and makes it anew when the number changes.

### `AiPlayerbot.TravelTriggerCheck`
Whether bots leave a teleport trigger alone when they do not meet its condition, also a round one.
**Default:** `0` (the old check) · **Values:** `0` or `1` · **Restart:** not needed, `.reload config`

<details>
<summary>How it works in detail</summary>

Some teleport triggers need an item or a quest. The route planner leaves those out for a bot that does not have it, but it looked the map up from the trigger's box, and a round trigger has no box. So five were never asked: the two transporter pads of Booty Bay and Gnomeregan (Goblin Transponder), the Molten Core window, Onyxia's Lair and the Emerald Sanctum.

With `1`:
- The planner asks with the bot's own map, so round triggers count too. Only triggers on the bot's own map are asked: a trip that starts on the other continent can still lead to the pad, and is planned again on arrival.
- A pool bot the server refuses because of the condition stays where it is and leaves the trigger out for 30 minutes. With `0` it teleports itself across, when the other end is in the open world. For any other refusal, such as leaving a raid in combat, it still does.

The `travel routes`, `travel replan` and `travel trigger` lines (see [Logging](logging.md)) are written with either value.

</details>

### `AiPlayerbot.UnstuckHearthMinDistance`
Minimum yard distance between a stuck bot and its homebind location required before casting Hearthstone.
**Default:** `300` · **Values:** yards (0..N) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

A stuck bot must be at least this many yards away from its bound innkeeper before using its Hearthstone. If closer than this threshold, the unstuck handler repopulates the bot locally rather than burning a 30-minute cooldown to move a trivial distance.

Set to `0` to allow hearthstone unstuck casting at any distance.

</details>

### `AiPlayerbot.BotQuestLogUpkeep`
Enables autonomous quest log cleaning and quest progression prioritization on masterless pool bots.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When enabled, masterless pool bots actively manage their quest logs:

- Completed quests are prioritized for turn-in until none remain.
- Grey quests lacking gear upgrades are skipped.
- Obsolete or failed quests are abandoned when the quest log nears capacity.
- War-effort item turn-ins and banned joke quests are declined.

Banned quests are dropped across all bots including owned companions. An alt playing on its own also skips grey quests lacking gear upgrades, but it never drops quests already in its log. Setting this to `0` restores legacy unmanaged questing behavior. Owned bots and alts are otherwise unaffected.

</details>

### `AiPlayerbot.AutoDoQuests`
Pool bots pick up quests on their own and try to complete them.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

With this off, pool bots get no quest travel data and never pick the travel, fishing-trip or RPG strategies (plain `grind` still applies), so they stop questing and roaming on their own. Guild orders need the same travel data: with this off the order source index stays empty and `.bot order` answers `disabled`. See [Guild Orders](../../play/guild-orders.md).

</details>

### `AiPlayerbot.GuildOrderBotRank`
Whether bots share one guild rank for guild bank access.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When on, bots that join a guild with a real player member get the guild's bot rank. This defaults to the guild's lowest rank, or the rank picked with `.bot order rank` (which also moves every bot already in the guild). A rank a player gives a bot by hand stays. All-bot guilds keep their own ranks.

- Bank tab 1 is opened to the bot rank in the database at startup and shutdown; the core reads tab ranks at startup, so it applies from the next start.
- When off, ranks stay as they are. `.bot order access` answers `TBM:ORDER_ACCESS|-|-|-|-|0|0`, and the addon shows that the server does not manage bot ranks.
- Your own characters are never moved. See [Guild Orders](../../play/guild-orders.md#guild-bank-access).

</details>

### `AiPlayerbot.LeaveOutgrownZones`
Directs leveling bots to migrate out of low-level zones into level-appropriate areas.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

A masterless bot at level 10 or higher that outlevels its current non-capital zone by 5 or more levels will automatically walk to a grind hub matching its level. Bots idling in capitals without pending trainer, vendor, repair, mount, mailbox, or auction errands (after a 10-minute grace period or upon an empty grind streak) will similarly depart for level-appropriate zones. Guild-order bots working an order and bots with hand-in-able quests stay put.

</details>

### `AiPlayerbot.AllowIsolatedCustomStartingZones`
Controls whether newly created random bots are permitted to spawn in custom isolated starting zones.
**Default:** `0` · **Values:** `0` normalize to mainland, `1` allow custom zones · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When set to `0`, newly created random bots generated for custom starting islands (Blackstone Island 5536, Thalassian Highlands 5225, Alah'Thalas 2040) are automatically normalized and relocated to standard mainland racial starting zones.

Set to `1` to permit random bots to spawn directly into custom island zones.

</details>

### `AiPlayerbot.EnableRandomTeleports`
Scatters newly seeded random bots at level 10 and above to validated level-fitting overworld destinations on first login.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When enabled, random bots at level 10 and above scatter to a validated level-fitting overworld spot upon initial login instead of lingering in their racial starting zone.

Level appropriateness is validated via zone level tables and area data; capitals and Moonglade are never picked. Bots also never walk to Moonglade to grind, roam, gather or explore; a quest, trainer or service there still takes them. Pinned bots and dead bots stay with their corpse and are skipped.

</details>

### `AiPlayerbot.RandomBotEvenStartZones`
Distributes newly created pool bots evenly across all standard racial starter zones.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When enabled, the character auto-creation routine evaluates character counts across all six starter zones and generates new bots in the least-populated zones, keeping starting valleys balanced.

Goblins and High Elves have no mainland starting zone of their own, so each one is placed in the emptiest of the three starting zones of its faction instead of always in Valley of Trials or Northshire. Explicit zone weights (`RandomBotStartZoneWeights`) keep them in those two.

Setting this to `0` uses uniform random race rolls without population balancing.

</details>

### `AiPlayerbot.RandomBotFactionRatio`
Target percentage of newly created random bots assigned to the Alliance faction.
**Default:** `50` · **Values:** percentage (0..100) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Specifies the faction split for newly generated pool characters. A value of `50` balances Alliance and Horde populations equally. Set to `90` for an Alliance-dominated realm, or `10` for Horde dominance. Values outside 0..100 log an error and clamp to the nearest edge (0 or 100).

The level ladder service uses this ratio as a soft preference when filling online level bands (without forced logouts).

</details>

### `AiPlayerbot.RandomBotNameStyleWeights`
Weight distribution of character naming styles used when generating new bot names.
**Default:** `55,20,25` · **Values:** three non-negative integers with a positive sum (e.g. `55,20,25`) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Defines the distribution among three distinct naming styles for pool bots and hires:

1. **Race-flavored (55%):** Names generated using letter frequency chains trained on lore-appropriate racial names.
2. **Compound (20%):** Two-word names combining class and fantasy roots.
3. **Fun / Casual (25%):** Creative puns, jokes, and memorable casual character names.

Every generated name passes standard server character-name validation filters (length, profanity, duplicate checks, plus a built-in crude-word filter). Use `100,0,0` for a strict roleplay realm, or `0,0,100` for a meme-heavy realm.

</details>

### `AiPlayerbot.RandomBotNamesFile`
Specifies an optional external text file containing custom name lists for new bot characters.
**Default:** `(empty)` · **Values:** file path string · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Provides an optional path to a text file containing structured name lists (e.g. `[rp:human:male]`, `[fun:mage]`, `[pet:hunter]`). Names loaded from this file supplement the built-in naming pools.

Read once at the first name pick; restart to reload. If the file cannot be opened, an error is logged and built-in name generators are used; words that fail parsing are silently skipped.

</details>

### `AiPlayerbot.RandomBotStartZoneWeights`
Specifies custom population weights for each racial starting zone.
**Default:** `(empty)` · **Values:** comma-separated name=weight pairs · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Allows administrators to weight specific starter zones during bot creation (for example `Durotar=100,Elwynn=50`). If left empty, bots are distributed evenly across starter zones via `RandomBotEvenStartZones`.

Malformed (or all-zero) text logs an error and keeps the even spread; weights only control where level-1 bots start (level 10+ seeds still scatter).

</details>

### `AiPlayerbot.AllowRepairedTaxiPaths`
Enables or disables flight paths known to have missing waypoint data in client data.
**Default:** `0` · **Values:** `0` disabled, `1` enabled · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Certain taxi paths in game data (such as path 355 from Shimmerstar Lake to Valormok, and path 274) have missing nodes that crash world servers if flown by bots without node reconstruction.

Leaving this at `0` prevents bots from taking these routes while leaving all standard flight paths active. Set to `1` only if running a core build that rebuilds missing nodes on startup.

</details>

### `AiPlayerbot.BotInstantFlight`
Testing shortcut: a bot that boards a taxi lands on the destination flight-master node at once instead of flying the route.
**Default:** `0` · **Values:** `0` fly the route, `1` land at once · **Restart:** needed

<details>
<summary>How it works in detail</summary>

The bot still boards normally (fare paid, `TaxiFlight` logged as today), then skips the flight and appears at the destination node, continuing its errand from there. Real players always fly. Leave at `0` outside testing.

</details>

### `AiPlayerbot.AmmoStacksNonHunter`
Number of 200-round ammunition stacks stocked by warriors and rogues using ranged weapons.
**Default:** `2` · **Values:** integers 1..10 · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Determines how many stacks of arrows or bullets a warrior or rogue carries for pulling and ranged attacks. Clamped between 1 and 10 stacks. Hunters are governed separately by dedicated ammunition stocking rules.

</details>

### `AiPlayerbot.UseWanderAsDefaultFollowStrategy`
Assigns the wander strategy by default to masterless bots after strategy resets.
**Default:** `1` · **Values:** `0` follow, `1` wander · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When enabled, a masterless bot that undergoes a strategy rebuild or respawn receives the `wander` strategy, allowing it to explore the surrounding area within its leash distance.

Bots with a live human player master always rebuild with `follow` so they stay anchored to their party leader.

</details>

### `AiPlayerbot.WanderMinDistance`
Inner wander trigger band for bots running the `wander` strategy.
**Default:** `5.0` (commented out in the template; uncomment to change it) · **Values:** distance in yards · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Inner wander range trigger; no evidence it rejects gather, grind, or roleplay candidates.

</details>

### `AiPlayerbot.WanderMaxDistance`
Maximum yard radius masterless bots roam from their anchor while wandering.
**Default:** `50.0` (commented out in the template; uncomment to change it) · **Values:** distance in yards · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Sets the outer free-move boundary radius for bots running the `wander` strategy. Candidates for gathering, grinding, and roleplay interactions outside this radius are rejected.

</details>

### `AiPlayerbot.AutoLearnQuestSpells`
Automatically teaches class spells awarded upon completing specific class quests.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Teaches abilities rewarded by completed class quests (for example paladin resurrection, warlock pet summons, or shaman totems). This is free for random pool bots, including hired companions. Your own alts get it only with [`AiPlayerbot.AutoLearnQuestSpellsAlts`](#aiplayerbotautolearnquestspellsalts).

</details>

### `AiPlayerbot.AutoLearnQuestSpellsAlts`
Lets your own alts learn class-quest spells on level-up, the same way pool bots do.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Covers characters you add with `.bot add` and autonomous alt bots. When the alt logs in, and on each level-up or talent change, it learns every class-quest spell it is old enough for, plus the quest's reward item (for example shaman totems). It does not depend on `AiPlayerbot.AutoLearnQuestSpells`. Trainer spells stay paid: take the alt to a trainer as usual. The spells stay on the character when you log in to it yourself.

</details>


### `AiPlayerbot.AutoLearnTrainerSpells`
Grants random pool bots free class trainer spells immediately upon leveling up.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When enabled, random pool bots (including hired companions) automatically learn all eligible trainer spells for free upon gaining a level.

When disabled (`0`), bots do not receive free sweeps, but instead visit class trainers and spend their earned gold to purchase spells. Owned bots never get free spells either way.

</details>

### `AiPlayerbot.AutoLearnDroppedSpells`
Teaches dungeon and raid dropped ability books to high-level random pool bots for free.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When set to `1`, random pool bots automatically learn dungeon and raid spell book ranks for free once they reach the required level (entries at levels 48, 50, 56, and 60 depending on class). When `0`, these spells must be acquired through normal item drops.

</details>

### `AiPlayerbot.PetAutoTrain`
Hunter and warlock pets of pool bots and hired companions train themselves on every level-up.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

- **Hunter pets** get their family's best build, re-planned on every level-up:
    - Growl plus up to three abilities, because a pet holds at most four active abilities. For example, a wolf gets Bite, Furious Howl and Dash, a raptor gets Bite and Savage Rend, and a spider gets Bite and Web.
    - Then Great Stamina, Natural Armor and the resistances with the training points left.
    - The budget is the game's own, (loyalty level − 1) × pet level: 300 points at level 60.
    - Bite and Claw never share a build, because a pet with both on autocast only uses Claw. Cower is left out.
- **Pets that know more** (for example, from older versions) are rebuilt to the plan.
- **Warlock demons** learn every Grimoire rank of their level.

With `0`, pets keep what they have and new ranks stop coming.

</details>

### `AiPlayerbot.PetAutoTrainAlts`
Lets your own alts' hunter and warlock pets train themselves on every level-up, the same way pool pets do.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Covers characters you add with `.bot add` and autonomous alt bots. It differs from pool pets in two ways:

- A hunter alt's pet keeps every ability you taught it yourself, and those abilities rank up too. The family build only fills the free slots, and nothing the pet knows is ever removed.
- It spends the pet's real training points, so a pet with low loyalty gets less until its loyalty grows.

</details>

### `AiPlayerbot.RandomGearUpgradeEnabled`
Seeds newly created pool characters with a full set of level-appropriate starter equipment.
**Default:** `1` (commented out in the template; uncomment to change it) · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

On a newly created bot's first login (played time 0), this feature equips the character with a complete set of level-appropriate armor, weapons, and accessories suited to its specialization.

This routine only fills initial equipment slots and never overwrites gear earned by active veteran bots. It is a one-time seed, not an upgrade pass: it does not upgrade gear as bots level up. After the seed a bot gears from loot, quest rewards and vendor buys.

</details>

### `AiPlayerbot.RandomGearWhitelist`
Comma-separated list of item IDs that pool bots are explicitly allowed to equip.
**Default:** `(empty)` (commented out in the template; uncomment to change it) · **Values:** comma-separated item IDs · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Whitelisted items skip stat-weight scoring and are always considered. Level, item level, source tier, and equip rules still apply. A whitelisted ID also skips the rules for items players cannot really have (see `AiPlayerbot.RandomGearBlacklist`). An ID that is also on the blacklist stays blocked: the blacklist wins.

</details>

### `AiPlayerbot.RandomGearProgression`
Controls quality-band variety when pool bots generate gear.
**Default:** `1` (commented out in the template; uncomment to change it) · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When enabled (`1`), equipment rolls use quality-band variety and sorting. Setting this to `0` rolls any item fitting the bot's level without that gating.

</details>

### `AiPlayerbot.RandomGearBlacklist`
Excludes specific item IDs from being generated by random gear seeding or upgrade systems.
**Default:** `10,163,19972,58260,21524,21525,7` · **Values:** comma-separated item IDs; empty means the default, `0` blocks nothing · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Defines a blacklist of item IDs that no auto-gear path hands out. The default blocks the GM-only Gamemaster's Broom of Doom (`10`), the unobtainable trinket Fang of Alichos (`58260`), the prize hats Lucky Top Hat (`163`) and Lucky Fishing Hat (`19972`), and the event hats Red and Green Winter Hat (`21524`, `21525`) and The Greatest Wizzard Hat (`7`).

- Random seeds, hire gear sets, owned-bot `.bot autogear`, the `.autogear` player command, the gear progression system (`AiPlayerbot.GearProgressionSystem`), and upgrade suggestions.
- The empty-slot fallback and shirts/tabards. The ban wins over the whitelist.
- A pool or hired bot already wearing a blocked item gets it replaced or removed on its next gear pass.
- Real players and owned bots never have their own gear taken off.
- Items a bot finds itself (loot, quest rewards, auction house) are unaffected. Use IDs from database.turtle-wow.org, for example `12345,23456`.

Besides the list, the same auto-gear paths (all of the above except the gear progression system and the curated hire kits) never hand out items players cannot really have. These rules are always on and have no key:

- No known source: the item is not dropped by any creature or object, sold by any vendor, crafted, fished, found in a container or given by a quest. This covers GM, developer and unreleased items.
- Deprecated or test data: the item's deprecated flag, or a name marked deprecated, unused, placeholder, `[PH]`, `(OLD)`, `zzz` or with the word "test", in any letter case.
- Item level 0 outside the shirt and tabard slots.
- Legendary quality or better.

A pool or hired bot already wearing such an item gets it replaced or removed on its next gear pass. A whitelisted ID skips these rules; the blacklist always applies.

</details>

### `AiPlayerbot.AutoEquipUpgradeLoot`
Directs bots to automatically equip better gear acquired from looting or quest rewards.
**Default:** `1` · **Values:** `0` owned-only off (pool bots always auto-equip), `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When enabled, bots evaluate items from looting, trades, or quest rewards and equip anything beating current gear by the upgrade threshold. Pool bots always auto-equip, even with `0`. Tier-kit hires skip auto-replacement, and claimed level-60 bots follow [`AiPlayerbot.ClaimedBotSelfEquip`](#aiplayerbotclaimedbotselfequip).

</details>

### `AiPlayerbot.ClaimedBotSelfEquip`
Allows claimed guild bots at level 60 to automatically equip stat upgrades they find or receive.
**Default:** `1` · **Values:** `0` locked at level 60, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When enabled, claimed guild bots at level 60 use the same upgrade rules as leveling claimed bots. Displaced gear stays in their bags marked to keep (never sold, vendored, auctioned, disenchanted, or destroyed by automation), and items equipped by the bot's master or claim owner via `equip`, the addon, or a trade that the bot equips are pinned so auto-equip never replaces them until cleared with `keep none <item>`. Setting `0` restores the level-60 lock so only the player distributes gear at max level.

</details>

### `AiPlayerbot.EquipUpgradeThreshold`
Minimum stat weight advantage required before a bot replaces an equipped item.
**Default:** `1.1` · **Values:** float multiplier (1.0..N) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Defines how much better an item must be before a bot swaps it in. A value of `1.1` requires an item to beat the current item's stat score by at least 10%, preventing constant gear swapping over trivial stat differences.

A value of `1.0` allows any marginal stat gain to trigger an equipment swap.

</details>

### `AiPlayerbot.AutoPickReward`
Automates quest reward item selection when bots complete quests.
**Default:** `yes` · **Values:** `yes`, `no`, `ask` · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Controls how alt bots handle a quest with a choice of rewards. Other bots always pick themselves.

- `yes`: The bot always picks the best item itself.
- `no`: The bot always lists every reward in chat and waits for you to choose with `r [item]`.
- `ask`: The bot takes the reward itself when only one is useful to it, and lists the useful ones and waits for `r [item]` only when more than one is useful. In the same party, some bots may ask while others pick right away.

</details>

### `AiPlayerbot.AutoPickTalents`
Automates talent point spending based on the bot's specialization.
**Default:** `full` · **Values:** `full`, `semi`, `no` · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When set to `full`, pool bots (including hires) automatically spend talent points on level-up by picking a spec template. `semi` and `no` only gate owned non-random bots; owned autonomous bots never auto-spend.

</details>

### `AiPlayerbot.AutoTrainSpells`
Directs bots to purchase available spell ranks when visiting class trainers.
**Default:** `yes` · **Values:** `yes`, `free`, `no` · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When set to `yes`, bots visiting class trainers automatically spend accumulated gold to train all available spells and ability upgrades.

`free` auto-trains spells with no gold cost; `no` lists only for owned non-free bots, while pool and other free bots still train.

</details>

### `AiPlayerbot.XPRate`
Multiplier applied to the server's base experience rate specifically for bots.
**Default:** `3` · **Values:** float multiplier · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Sets the bot experience gain multiplier relative to the core server XP rate (`Server XP Rate * AiPlayerbot.XPRate`) for masterless pool bots and hired companions. Autonomous alts and player-owned bots use the standard server experience rate directly.

</details>

### `AiPlayerbot.RandomGearMaxSourceTier`
Restricts the highest loot source tier permitted when generating seed or hire equipment.
**Default:** `0` · **Values:** `0` base/world, `1` endgame dungeons, `2` raids · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Controls item sourcing tiers for bot seeds and hires alike:

- `0`: Base tier only (world drops, vendors, normal quests, crafting recipes).
- `1`: Base tier plus end-game dungeons (Stratholme, Scholomance, Blackrock Spire, Karazhan Crypt).
- `2`: Base and dungeon tiers plus raid content.

</details>

### `AiPlayerbot.RandomGearAllowReputation`
Allows reputation-gated items to appear in bot equipment generation.
**Default:** `0` · **Values:** `0` disallowed, `1` allowed · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When set to `0`, items needing reputation standing are excluded from seed, hire, re-gear, and owned `.bot autogear` generation. Set to `1` to allow them.

</details>

### `AiPlayerbot.RandomGearAllowPvP`
Allows PvP honor rank gear to appear in fresh bot equipment seed rolls.
**Default:** `0` · **Values:** `0` disallowed, `1` allowed · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When set to `0`, PvP honor rank rewards and PvP-set items are excluded from seed gear generation. Hired bots similarly skip PvP-flagged items. Does not strip earned PvP gear.

</details>

### `AiPlayerbot.RandomGearSeedEpicChance`
Probability per equipment slot that a fresh seed rolls a rare world epic item.
**Default:** `0.02` · **Values:** float probability (0.0..1.0) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Level 30+ only; below level 30 the roll never fires. Sets the per-slot chance (default 2%) that a generated bot rolls a Bind-on-Equip world epic item instead of standard green or blue equipment. If no eligible epic exists for that slot, it falls back to standard gear. This covers seeds, hires, re-gears, and owned `.bot autogear`.

</details>

### `AiPlayerbot.RandomGearMaxLevel`
Caps the maximum item level considered when selecting random equipment.
**Default:** `100` · **Values:** integer item level · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Defines the absolute item level ceiling for random equipment pools, accommodating high-tier end-game items.

</details>

### `AiPlayerbot.RandomGearMaxItemLevelAboveLevel`
Caps generated pool-bot gear relative to the bot's own level.
**Default:** `1` · **Values:** integer item levels · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Generated item level must not exceed `bot level + this value`, and never exceeds `AiPlayerbot.RandomGearMaxLevel`. The default `1` means a level-60 pool bot tops out at item level 61, roughly what its own drops and dungeons give.

It applies to fresh seeding and to pool-bot re-gears on respec. Gear a bot earns itself — loot, quest rewards, vendor and auction purchases — is organic and is not capped. `0` keeps `AiPlayerbot.RandomGearMaxLevel` as the only ceiling. Standard (tier 0) hired companions use [`AiPlayerbot.HireGearMaxItemLevelAboveLevel`](hiring.md#aiplayerbothiregearmaxitemlevelabovelevel) instead, and the curated tier 1-7 hire kits are unaffected.

</details>

### `AiPlayerbot.ForceRebuffOnReadyCheck`
Delays ready check confirmation until out-of-combat buffs are refreshed.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When enabled, a bot receiving an out-of-combat ready check immediately reports its pending status but delays final confirmation until all expiring party buffs are refreshed (with an 8-second grace window after casting or a 30-second total safety cap). This needs the `force rebuff` strategy for the 2-minute top-off.

When disabled (`0`), bots confirm ready immediately and may begin buffing during the pull.

</details>

### `AiPlayerbot.RpgDelay`
Delay in milliseconds between autonomous roleplay interactions.
**Default:** `10000` · **Values:** milliseconds · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Controls the delay cadence between autonomous roleplay (RPG) interactions.

</details>

### `AiPlayerbot.RndBotCheats`
List of convenience cheats granted to masterless random pool bots and hired companions.
**Default:** `repair,breath,item` · **Values:** comma-separated cheat names · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Enables baseline cheats for autonomous pool bots and hired companions to sustain themselves in the open world:

- `repair`: No durability loss, including resurrection sickness.
- `breath`: Grants underwater breathing to prevent pathing bots from drowning during water navigation.
- `item`: Grants basic conjured sustenance items (water, food, ammo) as needed.

Player-owned alts use `BotCheats` instead.

</details>

### `AiPlayerbot.RandomBotNonCombatStrategies`
Baseline non-combat strategy kit assigned to autonomous pool bots.
**Default:** `+grind,+loot,+custom::say,+tfish,+wander,+rpg craft` · **Values:** strategy change string · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Defines the default non-combat behavior package assigned to masterless pool bots. These strategies govern autonomous gathering, grinding, looting, fishing, wandering, and crafting.

When a pool bot enters a dungeon or raid, or when it is invited into a party by a human player, the `grind`, `travel`, `tfish`, `rpg`, `rpg craft`, and `wander` strategies are stripped so the bot follows its party master.

</details>

### `AiPlayerbot.RandomBotCombatStrategies`
Default combat strategy modifications applied to masterless pool bots.
**Default:** `+dps assist,-threat` · **Values:** strategy change string · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Defines baseline combat strategy adjustments applied to pool bots after their specialization defaults are initialized.

Note that `-threat` only applies to masterless pool bots; once a bot joins a human player's party, standard threat management is restored. Tank bots maintain tank-assist behavior regardless of these settings.

A bot still in a group keeps a role the dungeon finder (or `.bot role`) handed it: the timed re-apply never runs for it, so an LFT-filled healer keeps its heal kit and a player's own combat or non-combat strategy changes stand until the bot leaves the group. The re-apply also skips any pool bot in a group with a real player's character, online or offline, whether or not it holds a role: the dungeon finder assigns no role to a bot whose natural kit already matches its slot, and that bot's kit belongs to the player's run as well. A group of module bots alone still re-rolls.

</details>

### `AiPlayerbot.CombatStrategies`
Combat strategy modifiers for owned non-random bots.
**Default:** `(empty)` · **Values:** strategy change string · **Restart:** needed

<details>
<summary>How it works in detail</summary>

These apply to owned non-random, non-autonomous bots. Hires and autonomous alts use `RandomBotCombatStrategies`.

</details>

### `AiPlayerbot.CampEnabled`
Allows autonomous pool bots from `CampMinLevel` to set up a Traveler's Tent and campfire at hand-picked camp spots.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When enabled (`1`), autonomous bots from `AiPlayerbot.CampMinLevel` carry maxed Survival, a Traveler's Tent, and Simple Wood. Passing an unoccupied camp spot rolls `AiPlayerbot.CampChancePct` to pitch a tent and campfire, sit with eating/cooking/dancing emotes, and move on when the tent despawns or `AiPlayerbot.CampSitDurationSec` elapses. Hired companions and bots in a party with a real player never camp.

</details>

### `AiPlayerbot.CampChancePct`
Percent chance per pass that an autonomous bot sets up camp when passing an unoccupied camp spot.
**Default:** `15` · **Values:** `0` to `100` · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Checked when an eligible bot passes within 40 yards of a spot from `ai_playerbot_camp_spot` that has no tent standing within 25 yards.

</details>

### `AiPlayerbot.CampMinLevel`
Minimum bot level required for the Survival + tent kit and camping at spots.
**Default:** `10` · **Values:** `1` to `60` · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Autonomous bots below this level do not receive the Survival skill or tent item and skip camp spots.

</details>

### `AiPlayerbot.CampSitDurationSec`
Maximum seconds an autonomous bot remains seated at its camp before resuming normal activity.
**Default:** `1200` · **Values:** seconds (`1200` = 20 minutes, matching tent lifetime) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Bots also leave early if the tent despawns or if they enter combat.

</details>

### `AiPlayerbot.CampKeepRestedXp`
Allows bots to keep rested XP gained while sitting at their own camp.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

When `0`, a bot's rest bonus is saved before pitching camp and restored on leaving so bot levelling speed is unchanged. Real players sitting near a bot's tent still gain rested XP normally.

</details>

### `AiPlayerbot.CampNightChancePct`
Percent chance per pass at night (game time 21:00–06:00) that an autonomous bot sets up camp at an unoccupied spot.
**Default:** `30` · **Values:** `0` to `100` · **Restart:** needed

<details>
<summary>How it works in detail</summary>

At night bots are more likely to pitch camp and spend part of their stay sleeping under the tent.

</details>

### `AiPlayerbot.CampJoinChancePct`
Percent chance per pass that a passing autonomous bot sits down at an already-occupied camp for a short visit.
**Default:** `10` · **Values:** `0` to `100` · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Joining bots never place a second tent; they wave, sit by the fire for `CampJoinMinSec`–`CampJoinMaxSec` seconds, wave again, and move on.

</details>

### `AiPlayerbot.CampJoinMinSec`
Minimum seconds a joining bot stays at an existing camp.
**Default:** `60` · **Values:** seconds · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Lower bound of the random visit duration when a bot joins an existing camp.

</details>

### `AiPlayerbot.CampJoinMaxSec`
Maximum seconds a joining bot stays at an existing camp.
**Default:** `180` · **Values:** seconds · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Upper bound of the random visit duration when a bot joins an existing camp.

</details>

### `AiPlayerbot.CampGreetChancePct`
Percent chance a camping bot says a short friendly line when waving or nodding at a real player within 10 yards.
**Default:** `15` · **Values:** `0` to `100` · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Controls how often a camping bot adds a spoken line to its wave/nod greeting.

</details>

### `AiPlayerbot.CampGreetCooldownSec`
Minimum seconds between camp greetings per bot and per real player.
**Default:** `120` · **Values:** seconds · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Rate-limits both how often a bot greets and how often any given player is greeted by camping bots.

</details>
