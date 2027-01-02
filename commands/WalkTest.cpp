// pi-lens-ignore-file: all
// .bot walktest: a swarm of pool bots walks from A to B, pair by pair, to map where the real
// route and movement code gets a bot through and where it does not (Jeff, 2026-12-14).
//
//   .bot walktest start <bots at once> <file> [zone name] [stoprules=plan]
//       (a zone name also takes that zone's "<zone> edges" rows, run after it)
//   .bot walktest status
//   .bot walktest speed <1 to 10>  (bots run that many times their speed; time limits shrink by it)
//   .bot walktest stop
//
// The file is tab-separated with a first line of column names: map, zone, ax, ay, az, bx, by,
// bz, label. Zones are run one after the other in the order the file first names them: every
// pair of a zone is finished before the next zone starts.
//
// An optional column "group" makes a chain: the rows of one zone that share a group are walked
// in file order by one bot, which goes on from where it arrived (A to B, then on to C, ...). Only
// when a leg failed, or the next row starts somewhere else, is the bot teleported to the next A.
//
// For each pair a pool bot that is doing nothing special is borrowed: it is held by the Dungeon
// activity lease (so the random-bot service leaves it alone), put in game-master mode (creatures
// ignore it), stripped of its grinding and wandering, teleported to A and given B as a forced
// travel target. From there the module's own travel action walks it. A bot that has not moved
// for a while is hopped up to 50 yd onward (along its route if it has one, else straight
// towards B) and walks again, up to five times; every hop is logged with the spot it was stuck
// at. The bot is then put back where it stood, with its strategies reset.
//
// "stoprules=plan" on the start command judges "stuck" along the bot's own plan and lets it wait for a lift
// (WalkTestStopPolicy.h). The result word stays the one of the old rules, which are only noted then; the new
// one stands at the end of the line. Without it everything is as before.
//
// Every borrowed bot also leaves a trail in LogsDir/walktest_trail.csv: a line about every two
// seconds or ten yards, whichever comes first, and one at each landing, hop and result.
// Finer near the start and the goal with AiPlayerbot.TravelWalkTestNearTrailMs (off by default),
// AiPlayerbot.TravelWalkTestArriveYd sets how near the goal counts as there, and
// AiPlayerbot.TravelWalkTestWake (off by default) wakes a bot at rest as soon as it has landed, and
// AiPlayerbot.TravelWalkTestCleanStart (off by default) drops the flight plan of its old trip and fills it up.
// The errand of that trip (purpose, conditions) is dropped before every walk, whatever that setting says.
//
// AiPlayerbot.TravelWalkTestQuiet (off by default) gives the run a quiet world (WalkTestQuietPolicy.h): the test anchors
// sleep, so the crowd around them parks; parked bots are woken to walk when no free one that fits is left and go back on
// paper after it; and the walkers have no reactions.
//
// Log only: nothing is written to the world database. Bots are moved, so their saved positions
// (characters database) change while a test runs and are restored after it.
// World thread only, like every command and service tick.
#include "BotCommandHandlers.h"
#include "BotCommands.h"
#include "CommandShared.h"
#include "../runtime/BotManager.h"
#include "../runtime/BotActivityLease.h"
#include "../runtime/BotOverrides.h"
#include "../runtime/PlayerbotAIStorage.h"
#include "../runtime/DungeonRunPolicy.h"
#include "../runtime/TestAnchor.h"
#include "../runtime/WalkTestQuietPolicy.h"
#include "../runtime/WalkTestTrailPolicy.h"
#include "../runtime/WalkTestStopPolicy.h"
#include "../ai/playerbot/UnreachablePointPolicy.h"
#include "../ai/playerbot/policy/travel/MesaLiftPolicy.h"
#include "../ai/playerbot/UndercityLiftTops.h"
#include "Maps/PathFinder.h"
#include "Maps/MoveMap.h"
#include "../ai/playerbot/PlayerbotAI.h"
#include "../ai/playerbot/PlayerbotAIConfig.h"
#include "../ai/playerbot/BotState.h"
#include "../ai/playerbot/TravelMgr.h"
#include "../ai/playerbot/TravelNode.h"
#include "../ai/playerbot/WorldPosition.h"
#include "../ai/playerbot/strategy/AiObjectContext.h"
#include "../ai/playerbot/strategy/values/LastMovementValue.h"
#include "../ai/playerbot/strategy/values/TravelValues.h"
#include "../runtime/ServiceTrip.h"
#include "Chat.h"
#include "Config/Config.h"
#include "Log.h"
#include "Map.h"
#include "ObjectAccessor.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "Spell.h"
#include "Timer.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <deque>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>
#include "../ai/playerbot/MmapGate.h"

namespace TortoiseBots {
namespace BotCommands {
namespace
{
    // How near B (flat) counts as there: Trace().arriveYd, 12 by default, and no more than ArriveHeight above
    // or below it (2026-12-15: bots on the hill over Dawning Wood Catacombs counted as arrived at the crypt
    // floor 40 yd below).
    constexpr float kByBYards = 12.0f;        // a hop that lands this near B lands on B's own level
    // Standing still, and moving but getting no nearer B (2026-12-15: bots swam to and fro in Menethil Bay for
    // minutes, never "stuck", and timed out with no hop and no clue where): WalkTestStop::OldClocks.
    constexpr uint32 kNoProgressMs = 90000;
    // At a high walk speed the scaled limits never drop below this: planning a path and the first
    // steps take real time at any speed, and the no-progress window must stay longer than WalkTestStop::kStuckMs.
    constexpr uint32 kScaledFloorMs = 30000;
    constexpr uint32 kSettleMs = 30000;       // a teleport that has not landed by then failed
    constexpr uint32 kFarSettleMs = 120000;   // the same for a teleport to another map: with 250 bots
                                              // borrowed at once a far teleport waits for the bot's
                                              // next turn to be acknowledged (Redridge, 2026-12-14)
    constexpr float kHopYards = 50.0f;
    constexpr uint32 kMaxHops = 5;
    constexpr uint32 kMinTestMs = 120000;
    constexpr float kRunYardsPerSecond = 7.0f; // the time allowed is 3 times the straight line at this pace
    constexpr uint32 kCheckEveryMs = 1000;
    constexpr uint32 kTrailEveryMs = 2000;    // a trail line this often,
    constexpr float kTrailYards = 10.0f;      // or after this many yards

    struct Pair
    {
        uint32 mapId = 0;
        std::string zone, label, group;
        float ax = 0, ay = 0, az = 0, bx = 0, by = 0, bz = 0;
    };

    enum class Stage { Landing, Walking };

    struct Test
    {
        Pair pair;
        std::deque<Pair> rest;                       // the later legs of a chain, for the same bot
        ObjectGuid bot;
        std::string botName;
        uint32 originMap = 0;
        float ox = 0, oy = 0, oz = 0, oo = 0;
        Stage stage = Stage::Landing;
        uint32 stageSinceMs = 0, startedMs = 0, allowedMs = 0;
        float lastX = 0, lastY = 0, lastZ = 0;       // last place seen, for the yards walked
        WalkTestStop::OldClocks clocks;              // stuck by the old rules
        WalkTestStop::PlanClocks planClocks;         // stuck by the new ones (stoprules=plan)
        WalkTestStop::OldMark oldMark;               // when the old ones would have stopped it, while the new ones decide
        float yards = 0;
        uint32 hops = 0;
        bool hopLanding = false;
        bool farTeleport = false;                    // the teleport to A changes map
        uint32 landingRetries = 0;                   // teleports to A sent again after another one overrode it
        bool castLogged = false;
        uint8 againLines = 0;  // the "start state" lines written for a goal handed back during this leg
        uint8 noStepLines = 0; // the "no first step" lines written for this leg (after 3 s and after 15 s)
        std::vector<std::pair<float, float>> stuckAt; // where this leg's hops left from
        uint32 id = 0;                               // number of the test in this run, for the trail file
        float trailX = 0, trailY = 0;
        float startX = 0, startY = 0;                // where this leg's walk began, for the finer trail
        bool aimSeen = false;
        float aimX = 0, aimY = 0, aimZ = 0;          // where the bot's last route ended: the spot it aimed at
        uint32 trailMs = 0;
        float appliedRun = 0;                        // the run rate this test last set (WalkSpeed)
        uint32 lookMs = 0;                           // the last walking look, for the time spent swimming; 0 = none yet
        uint32 unservedMs = 0;                       // walking time the bot's turn was overdue, left out of the clocks
        uint32 checkMs = 0;                          // the last walking check, for unservedMs
        bool quiet = false;                          // the run has a quiet world: also given back when out of the world now
        bool fromPaper = false;                      // it was parked before: back on paper
        uint32 owedMs = 0;                           // since when it is owed
        bool owedLetGo = false;                      // ... and no longer held: too long out of the world
    };

    // The settings of the run in hand (WalkTestTrailPolicy.h). World thread only.
    WalkTestTrail::Settings& Trace()
    {
        static WalkTestTrail::Settings settings; // T4: world-thread
        return settings;
    }

    // The stop rules of the run in hand, from the start command (WalkTestStopPolicy.h). World thread only.
    WalkTestStop::Settings& Stops()
    {
        static WalkTestStop::Settings settings; // T4: world-thread
        return settings;
    }

    std::string ReadSetting(char const* key, char const* name, char const* fallback)
    {
        std::string value;
        for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries(key))
            if (entry.first == name)
                value = entry.second;
        return value.empty() ? sConfig.GetStringDefault(name, fallback) : value;
    }

    // From aiplayerbot.conf, else mangosd.conf; read at each start of a run, so a .reload config before it is enough.
    WalkTestQuiet::Settings ReadQuiet()
    {
        WalkTestQuiet::Settings const quiet = WalkTestQuiet::Clean(
            std::atoi(ReadSetting("TravelWalkTestQuiet", "AiPlayerbot.TravelWalkTestQuiet", "0").c_str()),
            std::atoi(ReadSetting("TravelWalkTestWakesPerTick", "AiPlayerbot.TravelWalkTestWakesPerTick",
                std::to_string(WalkTestQuiet::kDefaultWakesPerTick).c_str()).c_str()));
        sLog.outString("TRAVELWALKTEST run quiet world: %s", quiet.on ? ("on, at most " + std::to_string(quiet.wakesPerTick) +
            " parked bots woken in one update").c_str() : "off");
        return quiet;
    }

    void ReadTrace()
    {
        auto const read = ReadSetting;
        Trace() = WalkTestTrail::Clean(
            std::atoi(read("TravelWalkTestNearTrailMs", "AiPlayerbot.TravelWalkTestNearTrailMs", "0").c_str()),
            static_cast<float>(std::atof(read("TravelWalkTestNearTrailYd", "AiPlayerbot.TravelWalkTestNearTrailYd", "15").c_str())),
            static_cast<float>(std::atof(read("TravelWalkTestArriveYd", "AiPlayerbot.TravelWalkTestArriveYd", "12").c_str())));
        Trace().wake = std::atoi(read("TravelWalkTestWake", "AiPlayerbot.TravelWalkTestWake", "0").c_str()) != 0;
        Trace().cleanStart = std::atoi(read("TravelWalkTestCleanStart", "AiPlayerbot.TravelWalkTestCleanStart", "0").c_str()) != 0;
        sLog.outString("TRAVELWALKTEST run settings: arrival within %.1f yd; wake at the start %s; clean start %s; %s", Trace().arriveYd,
            Trace().wake ? "on" : "off", Trace().cleanStart ? "on" : "off",
            Trace().nearMs ? ("a trail line every " + std::to_string(Trace().nearMs) + " ms within " +
                std::to_string(static_cast<int>(Trace().nearYd)) + " yd of start and goal").c_str() : "no finer trail");
    }

    // Walk-test bots run this many times their normal speed (".bot walktest speed", Jeff
    // 2026-12-15: the run is bound by walking time; the paths are the same at any speed). The
    // time allowed and the no-progress window shrink by it. 1 = off.
    float& WalkSpeed()
    {
        static float factor = 1.0f;
        return factor;
    }

    // A time limit at the walk speed. Not the limit divided by the speed: planning, mounting and
    // the pauses between moves take real time, so a bot at 2x covered ground only 1.7 times as
    // fast (10.5 against 6.3 yd/s, median, speed ramp 2026-12-15) and 2x had twice the "out of
    // time" failures of 1x. Half the limit is kept whole and the other half divided by the speed,
    // and never under kScaledFloorMs.
    uint32 ScaledMs(uint32 atRunSpeed)
    {
        float const factor = std::max(1.0f, WalkSpeed());
        return std::max<uint32>(kScaledFloorMs, static_cast<uint32>(atRunSpeed * (0.5f + 0.5f / factor)));
    }

    // The walking time the hold on the bot has to cover. The new rules may lengthen a walk later (a longer plan,
    // a wait at a lift), so they hold it for their most and the longest wait at two lifts after each hop.
    uint32 HoldMs(uint32 allowedMs)
    {
        constexpr uint32 kLiftRoundMs = 31000; // the slowest of MesaLiftPolicy.h
        return Stops().plan ? std::max(allowedMs, Stops().mostMs) + (kMaxHops + 1) * 2 * (kLiftRoundMs + Stops().liftExtraMs) : allowedMs;
    }

    // Swimming keeps the bot's own rate (ApplySpeed), so time in the water is charged at the
    // limits' own share: each look in the water adds (1 - share) of the time since the last look
    // to the time allowed. Arathi at 3x (2026-12-15): 11 of 21 failures started at an underwater
    // spawn and ran out of time swimming at 1x.
    // The hold on the bot was taken for the time allowed when the leg began: when the credit
    // lengthens it, the hold is taken again (the same activity re-grants and restarts its clock)
    // to cover the rest of the leg. False when that is refused: the leg is cut, as when the hold
    // is lost at the next leg of a chain (wow review).
    bool CreditSwimTime(Test& test, ::Player* bot, uint32 now)
    {
        float const factor = std::max(1.0f, WalkSpeed());
        bool const inWater = bot->IsInWater() || bot->IsUnderwater() || bot->HasMovementFlag(MOVEFLAG_SWIMMING);
        bool credited = false;
        if (factor > 1.0f && inWater && test.lookMs && now > test.lookMs)
        {
            test.allowedMs += static_cast<uint32>((now - test.lookMs) * (0.5f - 0.5f / factor));
            credited = true;
        }
        test.lookMs = now;
        if (!credited)
            return true;
        uint32 const end = test.startedMs + HoldMs(test.allowedMs) + kSettleMs;
        uint32 const rest = end > now ? end - now : 0;
        return BotActivityLeaseManager::Instance().TryAcquire(bot->GetGUIDLow(), BotActivity::Dungeon, rest + 60000);
    }

    // Keeps a walking bot at WalkSpeed times its own run and walk rate, the way the commander's run speed
    // does (Commander.cpp ApplyBotSpeed): UpdateSpeed forced, so no client ack and no read-modify-write,
    // the bot's own base and auras times the factor, so it cannot compound. Mounting and auras reset it,
    // so it is checked at every look against the rate it last set. Left alone (and put back if it was
    // set): on a transport or a flight (their timing), a slowed bot (UpdateSpeed scales the slow by
    // the factor too), a bot with the movespeed cheat, and while it is in water on a moving spline
    // (DungeonRun::SpeedChangeWaits). Swimming keeps the bot's own rate: the movement code resets it
    // on every swim move, so swim legs run at 1x (wow review).
    void ApplySpeed(Test& test, ::Player* bot)
    {
        float const factor = WalkSpeed();
        bool const inWater = bot->IsInWater() || bot->IsUnderwater() || bot->HasMovementFlag(MOVEFLAG_SWIMMING);
        if (TortoiseBots::DungeonRun::SpeedChangeWaits(inWater, !bot->movespline->Finalized()))
            return;
        PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot);
        bool const off = factor <= 1.0f || bot->GetTransport() || bot->IsTaxiFlying() ||
            bot->HasAuraType(SPELL_AURA_MOD_DECREASE_SPEED) || (ai && ai->HasCheat(BotCheatMask::movespeed));
        if (off)
        {
            if (test.appliedRun > 0.0f)
            {
                bot->UpdateSpeed(MOVE_RUN, true);
                bot->UpdateSpeed(MOVE_WALK, true);
                test.appliedRun = 0.0f;
            }
            return;
        }
        if (test.appliedRun > 0.0f && std::fabs(bot->GetSpeedRate(MOVE_RUN) - test.appliedRun) < 0.001f)
            return;
        bot->UpdateSpeed(MOVE_RUN, true, factor);
        bot->UpdateSpeed(MOVE_WALK, true, factor);
        test.appliedRun = bot->GetSpeedRate(MOVE_RUN);
    }

    // island: B lies on a navmesh island the walkable mesh does not reach (UnreachablePointPolicy.h
    // PathEndsOffNavIsland), counted apart so a zone's score counts the targets a bot can reach.
    struct ZoneTally { uint32 clean = 0, hopped = 0, failed = 0, island = 0; };

    struct Run
    {
        bool active = false;
        uint32 botsAtOnce = 0;
        uint32 perZone = 0;                          // 0 = no cap: a zone takes every free slot, in file order
        std::vector<std::string> zones;              // in file order
        size_t zoneIndex = 0;                        // the first zone not yet reported done
        std::map<std::string, std::deque<std::deque<Pair>>> waiting; // per zone: chains of one or more legs
        std::vector<Test> tests;
        std::map<std::string, ZoneTally> tallies;    // per zone
        ZoneTally total;
        uint32 sinceCheckMs = 0;
        uint32 noBotLoggedMs = 0;
        uint32 testsStarted = 0;
        std::vector<uint32> passedOver;              // bots whose lease would not take
        std::vector<uint32> notWoken;                // quiet: parked bots that could not be woken, left alone for a minute
        WalkTestQuiet::Settings quiet;
        WalkTestQuiet::WakeBudget wakes;             // of this update
        WalkTestQuiet::Counts quietCounts;
        uint32 quietLineMs = 0;
        uint32 lastWalkMs = 0;                       // when somebody last walked; at first the run's start
        WalkTestQuiet::Empties empties;              // where nobody was left at the last look
    };

    // The trail file of the run in hand. Kept apart from Run, which is copied.
    std::ofstream& TrailFile()
    {
        static std::ofstream file;
        return file;
    }

    void OpenTrail()
    {
        std::string logsDir = sConfig.GetStringDefault("LogsDir", "");
        if (!logsDir.empty() && logsDir.back() != '/' && logsDir.back() != '\\')
            logsDir += '/';
        std::string const fileName = logsDir + "walktest_trail.csv";
        bool const fresh = !std::ifstream(fileName).good();
        std::ofstream& file = TrailFile();
        if (file.is_open())
            file.close();
        file.clear();
        file.open(fileName, std::ios::app);
        if (!file)
        {
            sLog.outString("TRAVELWALKTEST cannot write the trail file %s; the test runs without a trail", fileName.c_str());
            return;
        }
        if (fresh)
            file << "unix_time,test,zone,label,bot_guid,bot_name,seconds,map,x,y,z,state,hops\n";
        sLog.outString("TRAVELWALKTEST trail file: %s", fileName.c_str());
    }

    // The gap file of the run in hand: one line per hop, the gap the bot could not cross (Jeff's
    // "gap prober", 2026-12-15). Walk-test bots only, and log only: nothing is changed.
    std::ofstream& GapFile()
    {
        static std::ofstream file;
        return file;
    }

    void OpenGapFile()
    {
        std::string logsDir = sConfig.GetStringDefault("LogsDir", "");
        if (!logsDir.empty() && logsDir.back() != '/' && logsDir.back() != '\\')
            logsDir += '/';
        std::string const fileName = logsDir + "walktest_gaps.csv";
        static char const* const header = "unix_time,test,zone,label,bot_name,hop,map,ax,ay,az,bx,by,bz,flat,dz,max_step,max_down,"
            "max_slope_deg,no_floor,two_layers,los,mesh_path,slope_2yd_deg,total_drop,steepest_descent_deg,verdict";
        // A file from an older build has other columns: it is kept under a dated name, and a new one started.
        {
            std::ifstream old(fileName);
            std::string first;
            if (old.good() && std::getline(old, first) && !first.empty() && first.back() == '\r')
                first.pop_back();
            old.close();
            if (!first.empty() && first != header)
                std::rename(fileName.c_str(), (logsDir + "walktest_gaps_" + std::to_string(static_cast<unsigned long long>(time(nullptr))) + ".csv").c_str());
        }
        bool const fresh = !std::ifstream(fileName).good();
        std::ofstream& file = GapFile();
        if (file.is_open())
            file.close();
        file.clear();
        file.open(fileName, std::ios::app);
        if (!file)
        {
            sLog.outString("TRAVELWALKTEST cannot write the gap file %s; hops are not probed", fileName.c_str());
            return;
        }
        if (fresh)
            file << header << '\n';
        sLog.outString("TRAVELWALKTEST gap file: %s", fileName.c_str());
    }

    // Probes the line from where a bot is stuck (a) to where its hop will land (b) on the collision
    // data: the floor every kGapStepYards (searched from just above the last floor), a rise over the
    // mesh's climb re-sampled every quarter yard to tell a ramp (max_slope_deg) from a step
    // (max_step), the largest drop, samples with no floor, places with a second surface above,
    // line of sight at chest height, and whether the navmesh has a path. The verdict names the
    // likely reason the bot could not get across, and "jump candidate" where the collision data
    // says it is walkable but the navmesh does not: those are the offmesh-link candidates for Jeff.
    void ProbeGap(Test& test, ::Player* bot, float bx, float by, float bz)
    {
        std::ofstream& file = GapFile();
        Map* const map = bot ? bot->GetMap() : nullptr;
        if (!map || !file.is_open())
            return;
        constexpr float kGapStepYards = 2.0f;
        constexpr float kSubStepYards = 0.25f;
        constexpr float kChest = 1.5f;
        constexpr float kSearchAbove = 2.5f;   // just above a climb: from higher up, a tunnel or crypt
                                               // ceiling's top would be found as the "floor" (wow review)
        constexpr float kHighSearch = 6.0f;    // a second look, for ledges taller than kSearchAbove
        constexpr float kClimbYards = 1.8f;    // the mesh's walkable climb on terrain (mmapSettings
                                               // agentMaxClimbTerrain; 1.2 at model/terrain seams)
        constexpr float kPlayerSlopeDeg = 52.0f;   // the steepest ground a player climbs (SteepSlopePolicy.h)
        constexpr float kSafeDropYards = 15.0f;    // a fall from higher hurts (first run: a 96 yd drop was a "jump candidate")
        auto floorAt = [map](float x, float y, float from)
        {
            float const h = map->GetHeight(x, y, from, true, 80.0f);
            return h < -5000.0f ? -100000.0f : h;
        };
        float const ax = bot->GetPositionX(), ay = bot->GetPositionY(), az = bot->GetPositionZ();
        float const flat = std::sqrt((bx - ax) * (bx - ax) + (by - ay) * (by - ay));
        uint32 const samples = std::max<uint32>(1, static_cast<uint32>(std::ceil(flat / kGapStepYards)));
        float last = az, lastX = ax, lastY = ay, maxStep = 0.0f, maxDown = 0.0f, maxSlope = 0.0f;
        // On a 2 yd base (one sample pair): a staircase reads above 52 degrees on the quarter-yard
        // samples (a 0.32 yd step over 0.25 yd) but not here, so the slope verdict uses these.
        // The quarter-yard figure (maxSlope) still decides step against ramp. (wow review)
        float pairSlope = 0.0f, totalDrop = 0.0f, steepestDescent = 0.0f;
        uint32 noFloor = 0, twoLayers = 0;
        for (uint32 i = 1; i <= samples; ++i)
        {
            float const t = static_cast<float>(i) / samples;
            float const x = ax + (bx - ax) * t, y = ay + (by - ay) * t, lineZ = az + (bz - az) * t;
            float const low = floorAt(x, y, last + kSearchAbove);
            float const high = floorAt(x, y, std::max(lineZ, last) + kHighSearch);
            bool const lowFound = low > -5000.0f, highFound = high > -5000.0f;
            if (lowFound && highFound && high - low > kClimbYards && std::fabs(low - last) > 1.0f)
                ++twoLayers; // the floor changes here and another surface is over 1.8 yd above it (not "has a roof")
            float const floor = lowFound ? low : high;
            if (floor < -5000.0f)
            {
                ++noFloor;
                continue;
            }
            float const rise = floor - last;
            float const pairFlat = std::sqrt((x - lastX) * (x - lastX) + (y - lastY) * (y - lastY));
            if (rise > kClimbYards)
            {
                // Steep over 2 yd: a ramp (every short rise climbable) or a real step.
                uint32 const subs = std::max<uint32>(1, static_cast<uint32>(std::ceil(pairFlat / kSubStepYards)));
                float subLast = last, worstSub = 0.0f;
                for (uint32 k = 1; k <= subs; ++k)
                {
                    float const u = static_cast<float>(k) / subs;
                    float const sx = lastX + (x - lastX) * u, sy = lastY + (y - lastY) * u;
                    float sub = floorAt(sx, sy, subLast + kSearchAbove);
                    if (sub < -5000.0f)
                        sub = floorAt(sx, sy, subLast + kHighSearch);
                    if (sub < -5000.0f)
                        continue;
                    worstSub = std::max(worstSub, sub - subLast);
                    subLast = sub;
                }
                if (worstSub > kClimbYards)
                    maxStep = std::max(maxStep, worstSub);
                else
                    maxSlope = std::max(maxSlope, std::atan2(worstSub, pairFlat / subs) * 57.29578f);
            }
            else if (pairFlat > 0.01f)
                maxSlope = std::max(maxSlope, std::atan2(std::max(rise, 0.0f), pairFlat) * 57.29578f);
            if (pairFlat > 0.01f)
            {
                pairSlope = std::max(pairSlope, std::atan2(std::max(rise, 0.0f), pairFlat) * 57.29578f);
                steepestDescent = std::max(steepestDescent, std::atan2(std::max(last - floor, 0.0f), pairFlat) * 57.29578f);
            }
            totalDrop += std::max(last - floor, 0.0f);
            maxDown = std::max(maxDown, last - floor);
            last = floor;
            lastX = x;
            lastY = y;
        }
        bool const los = map->isInLineOfSight(ax, ay, az + kChest, bx, by, bz + kChest);
        WorldPosition const from(bot), to(bot->GetMapId(), bx, by, bz);
        bool const meshPath = to.isPathTo(from.getPathTo(to, bot), 5.0f);
        char const* verdict = meshPath ? "mesh has a path (route or movement problem)"
            : noFloor ? "no floor under part of the line"
            : maxStep > kClimbYards ? "a step up taller than the mesh climbs (ledge or wall)"
            : !los ? "line of sight blocked"
            : pairSlope > kPlayerSlopeDeg ? "too steep for a player (ground over 52 degrees)"
            : maxDown > kSafeDropYards ? "a drop too far to jump down (fall damage)"
            : "jump candidate: walkable on the collision data, no mesh path";
        std::string label = test.pair.label, zone = test.pair.zone;
        std::replace(label.begin(), label.end(), ',', ';');
        std::replace(zone.begin(), zone.end(), ',', ';');
        char numbers[360];
        snprintf(numbers, sizeof(numbers), "%u,%u,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.0f,%u,%u,%s,%s,%.0f,%.1f,%.0f", test.hops, bot->GetMapId(),
            ax, ay, az, bx, by, bz, flat, bz - az, maxStep, maxDown, maxSlope, noFloor, twoLayers, los ? "yes" : "no", meshPath ? "yes" : "no",
            pairSlope, totalDrop, steepestDescent);
        file << static_cast<unsigned long long>(time(nullptr)) << ',' << test.id << ',' << zone << ',' << label << ','
            << test.botName << ',' << numbers << ',' << verdict << '\n';
        file.flush();
    }

    // state: landed, moving, still, stuck (the place a hop leaves from), hopped (where it lands), arrived, failed.
    void Trail(Test& test, ::Player* bot, char const* state, uint32 now, bool fine = false)
    {
        std::ofstream& file = TrailFile();
        if (!bot || !file.is_open())
            return;
        std::string label = test.pair.label, zone = test.pair.zone;
        std::replace(label.begin(), label.end(), ',', ';');
        std::replace(zone.begin(), zone.end(), ',', ';');
        char numbers[160];
        snprintf(numbers, sizeof(numbers), fine ? "%.2f,%u,%.2f,%.2f,%.2f" : "%.1f,%u,%.2f,%.2f,%.2f", (now - test.startedMs) / 1000.0f, bot->GetMapId(),
            bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ());
        file << static_cast<unsigned long long>(time(nullptr)) << ',' << test.id << ',' << zone << ',' << label << ','
            << bot->GetGUIDLow() << ',' << test.botName << ',' << numbers << ',' << state << ',' << test.hops << '\n';
        test.trailX = bot->GetPositionX();
        test.trailY = bot->GetPositionY();
        test.trailMs = now;
    }

    Run& TheRun()
    {
        static Run run;
        return run;
    }

    std::string Lower(std::string text)
    {
        for (char& c : text)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return text;
    }

    ai::TravelTarget* TravelTargetOf(PlayerbotAI* ai)
    {
        return ai && ai->GetAiObjectContext() ? ai->GetAiObjectContext()->GetValue<ai::TravelTarget*>("travel target")->Get() : nullptr;
    }

    // Drops the bot's remembered path. A pool bot with no player near skips along that path by
    // teleports (MovementAction::MinimalMove), so a path from before a teleport sends it straight
    // back near where it was (2026-12-15: 24 of 24 overridden landings, and silent give-backs).
    // Called before every teleport the test makes.
    void ForgetLastPath(PlayerbotAI* ai)
    {
        if (ai && ai->GetAiObjectContext())
            ai->GetAiObjectContext()->GetValue<LastMovement&>("last movement")->Get().clear();
    }

    // An answer the bot's AI holds, and its age: "yes/12s", "-" when it holds none. Never works one out, which would change
    // what the walk then acts on. A target that has never been looked for reads "no" with the time since the bot's AI began.
    template <class T>
    std::string HeldAnswer(ai::AiObjectContext* context, char const* name)
    {
        if (!context->HasValue(name))
            return "-";
        auto* const value = dynamic_cast<ai::CalculatedValue<T>*>(context->GetValue<T>(name));
        if (!value || !value->HasCachedValue())
            return "-";
        uint32 const age = WalkTestTrail::AgeSec([value](uint32 sec) { return value->Expired(sec); });
        return std::string(value->LazyGet() ? "yes/" : "no/") + std::to_string(age) + "s";
    }

    // The wait in place of a skipped walk (LastMovement::nextTeleport): the seconds left ("off": MoveTo2 took it
    // back early), who set it and how long ago.
    std::string TeleportWait(ai::LastMovement const& move)
    {
        if (move.nextTeleportBy == ai::NextTeleportBy::None)
            return "-";
        time_t const now = time(nullptr);
        char const* const by = move.nextTeleportBy == ai::NextTeleportBy::Passive ? "passive" :
            move.nextTeleportBy == ai::NextTeleportBy::Hop ? "hop" : "far";
        std::string const left = !move.nextTeleport ? "off" :
            std::to_string(move.nextTeleport > now ? static_cast<long long>(move.nextTeleport - now) : 0LL) + "s";
        return left + "/" + by + "/" +
            std::to_string(static_cast<long long>(now - move.nextTeleportSetAt)) + "s";
    }

    // What the bot's own life left behind and a walk still acts on: the errand of its old trip (a service purpose ends a walk
    // of up to 10 yd at once), the flight plan of that trip (the travel action walks to that flight master first), and what
    // "group ready" reads: health, mana and the three fight answers, however old.
    std::string Leftovers(PlayerbotAI* ai, ::Player* bot)
    {
        ai::AiObjectContext* const context = ai->GetAiObjectContext();
        int32 const from = context->GetValue<int32>("manual int", "flight from node")->Get();
        int32 const to = context->GetValue<int32>("manual int", "flight to node")->Get();
        std::ostringstream out;
        ai::TravelTarget* const target = TravelTargetOf(ai);
        std::string const purpose = context->GetValue<std::string>("manual string", "future travel purpose")->Get();
        out << "purpose=[" << (purpose.empty() ? "-" : purpose) << "] conditions=";
        if (target && !target->GetConditions().empty())
            for (std::string const& condition : target->GetConditions())
                out << "[" << condition << "]";
        else
            out << "-";
        out << " nextteleport=" << TeleportWait(context->GetValue<ai::LastMovement&>("last movement")->Get());
        out << " flight=" << from << ">" << to;
        if (TaxiNodesEntry const* const node = from > 0 ? sObjectMgr.GetTaxiNodeEntry(from) : nullptr)
            out << " master=map " << node->map_id << " (" << static_cast<int>(node->x) << " " << static_cast<int>(node->y) << " "
                << static_cast<int>(node->z) << ") known=" << (bot->GetTaxi().IsTaximaskNodeKnown(from) ? "yes" : "no");
        else
            out << " master=- known=-";
        uint32 const maxMana = bot->GetMaxPower(POWER_MANA);
        out << " health=" << static_cast<uint32>(bot->GetHealthPercent()) << "% mana="
            << (maxMana ? static_cast<int>(bot->GetPower(POWER_MANA) * 100 / maxMana) : -1)
            << "% attackers=" << HeldAnswer<bool>(context, "has attackers")
            << " enemies=" << HeldAnswer<bool>(context, "has enemy player targets")
            << " dpstarget=" << HeldAnswer<Unit*>(context, "dps target");
        return out.str();
    }

    // Logs what is left over (always, before anything is cleared) and, with AiPlayerbot.TravelWalkTestCleanStart, takes it away.
    // The fight answers are not reset: that only has them worked out once more and kept again. With health and mana full
    // "group ready" does not ask them. The bot keeps the health and mana it was given.
    void CleanStart(Test& test, PlayerbotAI* ai, ::Player* bot, char const* why, bool again)
    {
        if (!again || test.againLines < 3)
        {
            test.againLines += again ? 1 : 0;
            sLog.outString("TRAVELWALKTEST start state zone=[%s] label=[%s] test=%u why=%s clean=%s %s bot=%s side=%s", test.pair.zone.c_str(),
                test.pair.label.c_str(), test.id, why, Trace().cleanStart ? "yes" : "no", Leftovers(ai, bot).c_str(), test.botName.c_str(),
                bot->GetTeam() == ALLIANCE ? "alliance" : "horde");
        }
        if (!Trace().cleanStart)
            return;
        ai::AiObjectContext* const context = ai->GetAiObjectContext();
        context->GetValue<int32>("manual int", "flight from node")->Set(0);
        context->GetValue<int32>("manual int", "flight to node")->Set(0);
        bot->SetHealth(bot->GetMaxHealth());
        if (uint32 const maxMana = bot->GetMaxPower(POWER_MANA))
            bot->SetPower(POWER_MANA, maxMana);
    }

    // why: "start" after the teleport to A, "chain" for a leg walked on from the last one, "again" for a goal handed back.
    void GiveTarget(Test& test, PlayerbotAI* ai, char const* why, bool again = false)
    {
        Pair const& pair = test.pair;
        ai::TravelTarget* target = TravelTargetOf(ai);
        if (!target)
            return;
        if (::Player* const bot = ai->GetBot())
            CleanStart(test, ai, bot, why, again);
        if (::Player* const bot = ai->GetBot())
            if (Overrides::Service::Instance().Register(bot->GetGUIDLow(), bot->GetName(), Overrides::Owner::WalkTest,
                "walk-test", WorldTimer::getMSTime(), 0, false, true))
                ai->ChangeStrategy("-travel once", BotState::BOT_STATE_NON_COMBAT); // StateGuard: the former owner's
        // Owned by the travel target from here: SetTarget deletes a temporary destination it replaces.
        ai::TemporaryTravelDestination* destination = new ai::TemporaryTravelDestination(WorldPosition(pair.mapId, pair.bx, pair.by, pair.bz));
        destination->SetRadiusMin(WalkTestTrail::AimRadius(Trace(), destination->GetRadiusMin()));
        target->SetTarget(destination, destination->getPosition());
        target->SetForced(true); // no expiry, and none of the pool's stuck-travel teleports
        ServiceTrip::DropErrand(ai, target); // whatever TravelWalkTestCleanStart says: the last errand is no part of this walk
        if (!ai->HasStrategy("travel once", BotState::BOT_STATE_NON_COMBAT))
            ai->ChangeStrategy("+travel once", BotState::BOT_STATE_NON_COMBAT);
    }

    // A pool bot at rest takes its first turn after the landing as a short one, before it has the walk test's strategy,
    // and then waits PassiveDelay (10 s): 49 of 135 walks set off 9 to 12 s late (2026-12-27). With the strategy it counts
    // as always active, so ask afresh (the old answer is kept for 5 s) and give it its next turn now.
    // AiPlayerbot.TravelWalkTestWake; call it after GiveTarget.
    void WakeForWalk(PlayerbotAI* ai)
    {
        if (!Trace().wake)
            return;
        ai->AllowActivity(ALL_ACTIVITY, true);
        ai->AllowActivity(TRAVEL_ACTIVITY, true); // the travel action asks this one, kept on its own
        ai->ClearActionClock();
        ai->RequestTurnWake();
    }

    // Quiet world: walkers still to be given back (ReturnOwed): lent ones waiting their turn after a run, and any that were
    // between two maps when their walk ended. They outlive the run. World thread only.
    std::vector<Test>& Owed()
    {
        static std::vector<Test> owed; // T4: world-thread
        return owed;
    }

    void Owe(Test const& test)
    {
        Owed().push_back(test);
        Owed().back().rest.clear();
        Owed().back().owedMs = WorldTimer::getMSTime();
    }

    // Held a little longer each time it is looked at, so nobody else takes the bot before it has its strategies back.
    bool HoldOwed(Test const& test)
    {
        return BotActivityLeaseManager::Instance().TryAcquire(test.bot.GetCounter(), BotActivity::Dungeon, 60000);
    }

    // taken: the hold is somebody else's by now, and may be of the same kind (the bot dungeon finder's).
    void EndHold(Test const& test, bool taken = false)
    {
        Overrides::Service::Instance().Release(test.bot.GetCounter(), Overrides::Owner::WalkTest, Overrides::How::Exit,
            WorldTimer::getMSTime());
        if (!taken)
            BotActivityLeaseManager::Instance().Release(test.bot.GetCounter(), BotActivity::Dungeon);
    }

    // Was it taken by a player or a group since? Once its hold was let go, any claim on it is a new one.
    bool TakenMeanwhile(Test const& test)
    {
        return (test.owedLetGo && !BotActivityLeaseManager::Instance().IsAvailableForBackground(test.bot.GetCounter())) || !HoldOwed(test);
    }

    // In the world and able to be parked or sent off: neither between two places nor on a gryphon.
    bool Landed(::Player* bot) { return bot->IsInWorld() && !bot->IsBeingTeleported() && !bot->IsTaxiFlying(); }

    // Puts a borrowed bot back as it was found, whether or not it is where the test left it. waited: one of the owed, which is
    // not put off again.
    void GiveBack(Test const& test, bool waited = false)
    {
        ::Player* bot = sObjectAccessor.FindPlayer(test.bot);
        ::Player* const online = bot ? bot : sObjectAccessor.FindPlayerNotInWorld(test.bot);
        if (test.quiet && !waited && online && !Landed(online))
        {
            sLog.outString("TRAVELWALKTEST given back later test=%u bot=%s: %s just now; ms=%u", test.id, test.botName.c_str(),
                online->IsInWorld() ? "on its way to another place" : "out of the world", WorldTimer::getMSTime());
            return Owe(test);
        }
        bool const taken = bot && test.quiet && TakenMeanwhile(test); // it gets its own self back, and stays
        if (bot)
        {
            if (PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot))
            {
                if (ai::TravelTarget* target = TravelTargetOf(ai))
                {
                    sTravelMgr.SetNullTravelTarget(target);
                    if (test.quiet)
                        target->SetForced(false); // the walk's (GiveTarget); without LivingFarRepark it would never park again
                }
                ForgetLastPath(ai);
                ai->ResetStrategies();
            }
            bot->SetGameMaster(false);
            bot->UpdateSpeed(MOVE_RUN, true); // its own speed again (WalkSpeed; forced, as it was set)
            bot->UpdateSpeed(MOVE_WALK, true);
        }
        bool const lent = bot && !taken && test.fromPaper;
        if (lent)
            EndHold(test); // or it could not be parked
        bool const parked = lent && BotManager::Instance().ParkLentBot(test.bot.GetCounter(), WorldTimer::getMSTime());
        if (!bot)
            sLog.outString("TRAVELWALKTEST given back test=%u bot=%s: not found, hold released; ms=%u", test.id, test.botName.c_str(), WorldTimer::getMSTime());
        else if (parked || taken)
            sLog.outString("TRAVELWALKTEST given back test=%u bot=%s: %s; ms=%u", test.id, test.botName.c_str(),
                parked ? "parked again" : "taken by someone else meanwhile, stays where it is", WorldTimer::getMSTime());
        else
        {
            // Also a lent one that can't park here (a player near, aboard a ship, dead): its paper spot is where it was woken.
            // A player who is there by now sees it arrive, as with every bot that goes back to where it was borrowed.
            bool const sent = bot->IsInWorld() && !bot->IsBeingTeleported() &&
                bot->TeleportTo(test.originMap, test.ox, test.oy, test.oz, test.oo, 0);
            // Who sends a bot to its borrow spot, and when (2026-12-15: landings overridden by it).
            sLog.outString("TRAVELWALKTEST given back test=%u bot=%s to map %u (%.1f %.1f %.1f): %s; ms=%u", test.id, test.botName.c_str(),
                test.originMap, test.ox, test.oy, test.oz, sent ? "teleport sent" : "no teleport (not in world or mid teleport)", WorldTimer::getMSTime());
        }
        if (!lent)
            EndHold(test, taken);
    }

    // Each update, also after the run: a few of the owed bots that have landed. Once a second the others are held on.
    void ReturnOwed(bool look, uint32 now)
    {
        std::vector<Test>& owed = Owed();
        uint32 left = WalkTestQuiet::kBackPerTick;
        for (size_t i = owed.size(); i-- > 0 && (look || left);)
        {
            ::Player* const bot = sObjectAccessor.FindPlayer(owed[i].bot);
            bool const offline = !bot && !sObjectAccessor.FindPlayerNotInWorld(owed[i].bot);
            bool const late = WorldTimer::getMSTimeDiff(owed[i].owedMs, now) >= WalkTestQuiet::kOwedHoldMs;
            // A teleport nobody answered is not waited for without end; a flight ends by itself.
            bool const ready = bot && (Landed(bot) || (late && !bot->IsTaxiFlying()));
            if ((ready && left) || offline)
            {
                Test const test = std::move(owed[i]);
                owed.erase(owed.begin() + i);
                left -= ready;
                GiveBack(test, true); // offline: only the hold; it gets its strategies anew at its next login
                continue;
            }
            if (!look || owed[i].owedLetGo)
                continue;
            if (bot || !late)
            {
                HoldOwed(owed[i]);
                continue;
            }
            owed[i].owedLetGo = true;
            EndHold(owed[i]);
            sLog.outString("TRAVELWALKTEST owed test=%u bot=%s: out of the world for ten minutes, no longer held; it gets its strategies back "
                "when it returns; ms=%u", owed[i].id, owed[i].botName.c_str(), now);
        }
    }

    // What the count lines go on with after a quiet run.
    struct QuietAfter
    {
        bool on = false;
        bool owed = false;
        uint32 asked = 0;
        uint32 endMs = 0;
        uint32 lineMs = 0;
        WalkTestQuiet::Counts counts;
    };
    QuietAfter& AfterRun()
    {
        static QuietAfter after; // T4: world-thread
        return after;
    }

    uint32 WalksWaiting(Run const& run)
    {
        size_t walks = 0;
        for (auto const& [zone, chains] : run.waiting)
            for (std::deque<Pair> const& chain : chains)
                walks += chain.size();
        for (Test const& test : run.tests)
            walks += test.rest.size();
        return static_cast<uint32>(walks);
    }

    void QuietLine(char const* at, uint32 asked, WalkTestQuiet::Counts const& counts, std::vector<Test> const& tests, uint32 waiting)
    {
        WalkTestQuiet::Moment moment;
        moment.asked = asked;
        moment.walking = static_cast<uint32>(tests.size());
        moment.waiting = waiting;
        moment.owed = static_cast<uint32>(Owed().size());
        uint32 ours = 0;
        for (std::vector<Test> const* list : { &tests, static_cast<std::vector<Test> const*>(&Owed()) })
            for (Test const& test : *list)
                ours += sObjectAccessor.FindPlayer(test.bot) != nullptr;
        uint32 const awake = static_cast<uint32>(BotManager::Instance().GetAllBots().size());
        moment.crowdAwake = awake > ours ? awake - ours : 0;
        sLog.outString("TRAVELWALKTEST %s", WalkTestQuiet::Line(at, counts, moment).c_str());
    }

    // Once a second while no run is active: the crowd comes back, and nobody is left behind.
    void LookAfterRun(uint32 now)
    {
        QuietAfter& after = AfterRun();
        if (!after.on)
            return;
        bool const owed = !Owed().empty();
        bool const back = after.owed && !owed;
        after.owed = owed;
        bool const goOn = WalkTestQuiet::LinesGoOn(after.endMs, now, static_cast<uint32>(Owed().size()));
        if (!back && goOn && WorldTimer::getMSTimeDiff(after.lineMs, now) < WalkTestQuiet::kMinuteMs)
            return;
        after.lineMs = now;
        after.on = goOn;
        QuietLine(back ? "back" : "after", after.asked, after.counts, {}, 0);
    }

    // A failing bot's B on a navmesh island (Hatecrest, 2026-12-16: naga in a sealed cave under a Feralas hill,
    // the bots on the hilltop over them): the raw core path from the bot to B is NORMAL but ends off B, apart
    // in the plane or well above it. Asked only as a test is about to fail.
    char const* const kIslandWhy = "refused: B is on a navmesh island the walkable mesh does not reach";
    // A on a navmesh island of its own (Ironforge, 2026-12-17: Innkeeper Firebrew stands behind the bar on a
    // mesh piece the inn floor does not reach, so the on-mesh test above passes and 48 of 141 IF tests hopped
    // at A). Trapped: the path from A to B is not NORMAL and ends within kTrappedYd of A while B lies farther
    // than kTrappedMinBYd (a long trip that fails outright gets the 2-point shortcut [A, B] and ends at B, so it
    // is left alone). Then the nearest start on a ring of 4-20 yd round A, within 8 yd of its height, that is not
    // trapped the same way (its path is NORMAL, or is a real path ending more than kTrappedYd from it: the 256-poly
    // and smooth-path caps cut long trips short even from good ground) is taken instead, and logged. Corner-point
    // paths (setUseStrightPath): enough for an island question, no smooth-path cap. At most 60 path searches,
    // only for a trapped A.
    constexpr float kTrappedYd = 12.0f;
    constexpr float kTrappedMinBYd = 30.0f;
    void LeaveStartIsland(Test const& test, ::Player* bot, WorldPosition const& here)
    {
        Pair const& pair = test.pair;
        Vector3 const b(pair.bx, pair.by, pair.bz);
        float const toB = std::sqrt((here.getX() - pair.bx) * (here.getX() - pair.bx) + (here.getY() - pair.by) * (here.getY() - pair.by));
        if (toB < kTrappedMinBYd)
            return;
        {
            PathFinder probe(bot);
            probe.setUseStrightPath(true);
            probe.calculate(Vector3(here.getX(), here.getY(), here.getZ()), b, false);
            if (probe.getPathType() & PATHFIND_NORMAL)
                return;
            PointsArray const& path = probe.getPath();
            if (!path.empty())
            {
                Vector3 const& last = path.back();
                if (std::sqrt((last.x - here.getX()) * (last.x - here.getX()) + (last.y - here.getY()) * (last.y - here.getY())) > kTrappedYd)
                    return;
            }
        }
        for (float ring : { 4.0f, 8.0f, 12.0f, 16.0f, 20.0f })
            for (int i = 0; i < 12; ++i)
            {
                float const angle = i * (2.0f * float(M_PI) / 12.0f);
                WorldPosition start(here.GetMapId(), here.getX() + ring * std::cos(angle), here.getY() + ring * std::sin(angle), here.getZ());
                if (!start.ClosestCorrectPoint(4.0f, 6.0f, bot->GetInstanceId()) || std::abs(start.getZ() - here.getZ()) > 8.0f)
                    continue;
                PathFinder probe(bot);
                probe.setUseStrightPath(true);
                probe.calculate(Vector3(start.getX(), start.getY(), start.getZ()), b, false);
                uint32 const type = probe.getPathType();
                if (!(type & PATHFIND_NORMAL))
                {
                    PointsArray const& path = probe.getPath();
                    if ((type & PATHFIND_NOPATH) || path.size() <= 2)
                        continue;
                    Vector3 const& last = path.back();
                    if (std::sqrt((last.x - start.getX()) * (last.x - start.getX()) + (last.y - start.getY()) * (last.y - start.getY())) <= kTrappedYd)
                        continue;
                }
                sLog.outString("TRAVELWALKTEST A left its mesh island zone=[%s] label=[%s]: from (%.1f %.1f %.1f) to (%.1f %.1f %.1f), %.1f yd bot=%s",
                    pair.zone.c_str(), pair.label.c_str(), here.getX(), here.getY(), here.getZ(), start.getX(), start.getY(), start.getZ(),
                    here.distance(start), test.botName.c_str());
                bot->NearTeleportTo(start.getX(), start.getY(), start.getZ() + 0.5f, bot->GetOrientation());
                return;
            }
        sLog.outString("TRAVELWALKTEST A or B on a mesh island zone=[%s] label=[%s]: no start within 20 yd of (%.1f %.1f %.1f) gets off it bot=%s",
            pair.zone.c_str(), pair.label.c_str(), here.getX(), here.getY(), here.getZ(), test.botName.c_str());
    }

    // At A, a bot off the walkable mesh is put on it (see the landing): ground within 4 yd, the floor at
    // or under its feet before one above. Already on the mesh: left as it is, unless that piece is an island (LeaveStartIsland).
    void SettleOntoMesh(Test const& test, ::Player* bot)
    {
        // Not in water: the mesh takes no water polys, so a swim or dive A would be moved onto the bed or the
        // bank, and the start of every swim test with it (wow review). A in liquid too, for the first tick
        // after the teleport, before the bot's own flags catch up.
        if (bot->IsInWater() || bot->IsUnderwater() || bot->HasMovementFlag(MOVEFLAG_SWIMMING))
            return;
        WorldPosition const here(bot);
        WorldPosition const a(test.pair.mapId, test.pair.ax, test.pair.ay, test.pair.az);
        if (here.isInWater() || a.isInWater())
            return;
        if (!ai::MmapLoadedAt(here, bot->GetInstanceId(), ai::MmapGateSite::WalkTestSettle))
            return;
        WorldPosition onMesh = here;
        if (onMesh.ClosestCorrectPoint(0.5f, 1.5f, bot->GetInstanceId()) && here.distance(onMesh) < 1.5f)
        {
            LeaveStartIsland(test, bot, here);
            return;
        }
        WorldPosition floor(here.GetMapId(), here.getX(), here.getY(), here.getZ() - 2.5f);
        if (!floor.ClosestCorrectPoint(4.0f, 3.0f, bot->GetInstanceId()))
        {
            floor = here;
            if (!floor.ClosestCorrectPoint(4.0f, 6.0f, bot->GetInstanceId()))
                return;
        }
        float const moved = here.distance(floor);
        if (moved > 1.0f)
            sLog.outString("TRAVELWALKTEST A settled onto the mesh zone=[%s] label=[%s]: from (%.1f %.1f %.1f) to (%.1f %.1f %.1f), %.1f yd bot=%s",
                test.pair.zone.c_str(), test.pair.label.c_str(), here.getX(), here.getY(), here.getZ(), floor.getX(), floor.getY(), floor.getZ(),
                moved, test.botName.c_str());
        bot->NearTeleportTo(floor.getX(), floor.getY(), floor.getZ() + 0.5f, bot->GetOrientation());
    }

    // Asked from A, not from the bot (rerun 2026-12-16: the hops had put the Hatecrest bots on the cave roof
    // right over B, a mesh island of its own, so the bot's path was INCOMPLETE and never matched). A is on
    // the walkable mesh the test starts from; from there NORMAL or INCOMPLETE both say where that mesh gets
    // closest to B, and a closest point off B means B lies on an island of its own.
    bool BOnNavIsland(::Player* bot, Pair const& pair)
    {
        if (!bot || !bot->IsInWorld() || bot->GetMapId() != pair.mapId || bot->GetTransport())
            return false;
        PathFinder probe(bot);
        probe.calculate(Vector3(pair.ax, pair.ay, pair.az), Vector3(pair.bx, pair.by, pair.bz), false);
        PointsArray const& path = probe.getPath();
        if (path.empty())
            return false;
        Vector3 const& last = path.back();
        float const gap2d = std::sqrt((last.x - pair.bx) * (last.x - pair.bx) + (last.y - pair.by) * (last.y - pair.by));
        uint32 const type = probe.getPathType();
        if (type & PATHFIND_NOPATH)
            return false;
        return ai::NavIslandFromStart((type & PATHFIND_NORMAL) != 0, (type & PATHFIND_INCOMPLETE) != 0, gap2d, last.z - pair.bz);
    }

    void Finish(Run& run, Test& test, ::Player* bot, char const* result, char const* why)
    {
        Trail(test, bot, result[0] == 'a' ? "arrived" : result[0] == 'i' ? "island" : "failed", WorldTimer::getMSTime());
        float const left = bot ? std::sqrt((bot->GetPositionX() - test.pair.bx) * (bot->GetPositionX() - test.pair.bx) +
            (bot->GetPositionY() - test.pair.by) * (bot->GetPositionY() - test.pair.by)) : -1.0f;
        float const straight = std::sqrt((test.pair.ax - test.pair.bx) * (test.pair.ax - test.pair.bx) +
            (test.pair.ay - test.pair.by) * (test.pair.ay - test.pair.by));
        // With stoprules=plan the word is the old rules' and the new one stands at the end; else the end is empty.
        std::string const lineEnd = Stops().plan ? WalkTestStop::LineEnd(result, test.hops, test.oldMark) : std::string();
        why = WalkTestStop::OldWhy(result, test.oldMark, why); // before the word changes
        result = WalkTestStop::OldWord(result, test.oldMark);
        sLog.outString("TRAVELWALKTEST result zone=[%s] label=[%s] map=%u %s hops=%u seconds=%u unserved=%u walked=%.0f straight=%.0f left=%.0f at=(%.1f %.1f %.1f) bot=%s%s%s%s",
            test.pair.zone.c_str(), test.pair.label.c_str(), test.pair.mapId, result, test.hops,
            (WorldTimer::getMSTime() - test.startedMs) / 1000, test.unservedMs / 1000, test.yards, straight, left,
            bot ? bot->GetPositionX() : 0.0f, bot ? bot->GetPositionY() : 0.0f, bot ? bot->GetPositionZ() : 0.0f,
            test.botName.c_str(), why[0] ? " why=" : "", why, lineEnd.c_str());
        if (WalkTestTrail::LogAim(Trace()))
        {
            float const ax = test.aimX - test.pair.bx, ay = test.aimY - test.pair.by;
            char aim[96] = "none seen";
            if (test.aimSeen)
                snprintf(aim, sizeof(aim), "(%.2f %.2f %.2f), %.2f yd from the goal, %.2f yd above it", test.aimX, test.aimY, test.aimZ,
                    std::sqrt(ax * ax + ay * ay), test.aimZ - test.pair.bz);
            sLog.outString("TRAVELWALKTEST aim zone=[%s] label=[%s] test=%u goal=(%.2f %.2f %.2f) aimed at %s", test.pair.zone.c_str(),
                test.pair.label.c_str(), test.id, test.pair.bx, test.pair.by, test.pair.bz, aim);
        }
        ZoneTally* tallies[2] = { &run.tallies[test.pair.zone], &run.total };
        for (ZoneTally* tally : tallies)
        {
            if (result[0] == 'f')
                ++tally->failed;
            else if (result[0] == 'i')
                ++tally->island;
            else if (result[7]) // "arrived-with-hops"
                ++tally->hopped;
            else
                ++tally->clean;
        }
    }

    // Is (x y z) in a capital city of the faction opposing 'team'? The area's own zone decides,
    // as in WorldPosition::isEnemyHomeZoneFor (not WorldPosition::GetArea, which reads the area
    // flag as an id).
    bool InEnemyCapital(uint32 mapId, float x, float y, float z, Team team)
    {
        WorldPosition const where(mapId, x, y, z);
        if (!where.isEnemyHomeZoneFor(team))
            return false;
        AreaEntry const* area = AreaEntry::GetByAreaFlagAndMap(where.getAreaFlag(), mapId);
        if (area && area->ZoneId)
            if (AreaEntry const* zone = AreaEntry::GetById(area->ZoneId))
                area = zone;
        return area && (area->Flags & AREA_FLAG_CAPITAL);
    }

    // The side whose bots a walk should not get: it starts or ends in their enemies' capital. From one side's capital to the
    // other's it takes either.
    WalkTestQuiet::Avoid AvoidedSide(Pair const& pair)
    {
        auto const enemy = [&pair](Team team)
        {
            return InEnemyCapital(pair.mapId, pair.ax, pair.ay, pair.az, team) || InEnemyCapital(pair.mapId, pair.bx, pair.by, pair.bz, team);
        };
        bool const alliance = enemy(ALLIANCE), horde = enemy(HORDE);
        return alliance == horde ? WalkTestQuiet::Avoid::Nobody : alliance ? WalkTestQuiet::Avoid::Alliance : WalkTestQuiet::Avoid::Horde;
    }

    // A pool bot that nothing else is using right now.
    // A free bot, one already on mapId if there is one (no far teleport then). For a test that
    // starts or ends in a capital city, one of that city's faction first: the route planner
    // prices links past guards of the other faction far higher (GetCreatureLevelRouteModifier),
    // so an enemy bot routes around the city. Rerun 2026-12-16: both Ironforge failures were
    // Undead bots walked out of the gate to Kharanos and towards Loch Modan. Random bots don't
    // go to enemy capitals, so that tests nothing real. Any free bot when none of the faction is.
    // (Until 2026-12-31 a Horde test bot, being a game master, was priced as Alliance, so enemy prices don't explain those two.)
    // fits: one of that faction may be asked for (pass 0-1); any: one of either (2-3).
    ::Player* BorrowBot(Run const& run, Pair const& pair, WalkTestQuiet::Avoid avoid, bool fits, bool any)
    {
        uint32 const mapId = pair.mapId;
        std::vector<::Player*> const bots = BotManager::Instance().GetAllBots();
        bool const preferFaction = avoid != WalkTestQuiet::Avoid::Nobody;
        for (int pass = preferFaction && fits ? 0 : 2; pass < (any ? 4 : 2); ++pass)
        for (::Player* bot : bots)
        {
            if (bot && pass % 2 == 0 && bot->GetMapId() != mapId)
                continue;
            if (bot && pass < 2 && avoid == (bot->GetTeam() == ALLIANCE ? WalkTestQuiet::Avoid::Alliance : WalkTestQuiet::Avoid::Horde))
                continue;
            if (!bot || !bot->IsInWorld() || !bot->IsAlive() || bot->IsInCombat() || bot->GetGroup() || bot->InBattleGround() ||
                bot->IsTaxiFlying() || bot->IsBeingTeleported() || bot->IsGameMaster())
                continue;
            if (!BotManager::Instance().IsRandomBot(bot->GetObjectGuid()))
                continue;
            if (!bot->FindMap() || bot->GetMap()->IsDungeon() || bot->GetMap()->IsBattleGround())
                continue;
            if (!BotActivityLeaseManager::Instance().IsAvailableForBackground(bot->GetGUIDLow()))
                continue;
            bool inUse = false;
            for (Test const& test : run.tests)
                inUse = inUse || test.bot == bot->GetObjectGuid();
            PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot);
            if (inUse || !ai || ai->HasPlayerNearby()) // not a bot a player is standing next to
                continue;
            if (std::find(run.passedOver.begin(), run.passedOver.end(), bot->GetGUIDLow()) != run.passedOver.end())
                continue;
            // Logged so a capitals run shows the pick took (DECISIONS: check every change): which
            // faction the test wanted, and whether a bot of it was free (pass 0-1) or not (2-3).
            if (preferFaction)
                sLog.outString("TRAVELWALKTEST faction pick zone=[%s] label=[%s]: wants %s, got bot=%s (%s)%s",
                    pair.zone.c_str(), pair.label.c_str(), avoid == WalkTestQuiet::Avoid::Alliance ? "horde" : "alliance", bot->GetName(),
                    bot->GetTeam() == ALLIANCE ? "alliance" : "horde", pass < 2 ? "" :
                    run.quiet.on ? ", none of that faction free or parked" : ", none of that faction free");
            return bot;
        }
        return nullptr;
    }

    // The height to put a bot at for a listed A: the ground found within a few yards of the
    // listed z when the map knows one there (a guessed z otherwise leaves the bot in the air or
    // under the floor), else the listed z. In a small room not the floor above it (WalkTestTrailPolicy.h).
    float StartHeight(Pair const& pair)
    {
        return WalkTestTrail::StartHeight(Trace(), pair.az, [&pair](float z)
        {
            return WorldPosition(pair.mapId, pair.ax, pair.ay, z).getHeight();
        });
    }

    uint32 AllowedMs(Pair const& pair)
    {
        float const straight = std::sqrt((pair.ax - pair.bx) * (pair.ax - pair.bx) + (pair.ay - pair.by) * (pair.ay - pair.by));
        uint32 const atRunSpeed = std::max<uint32>(kMinTestMs, static_cast<uint32>(3.0f * straight / kRunYardsPerSecond * 1000.0f));
        return ScaledMs(atRunSpeed);
    }

    // The next leg of a chain, on the same bot. After an arrival the bot walks on from where it
    // stands when that is the next leg's A; otherwise it is teleported there. False ends the chain.
    bool NextLeg(Run& run, Test& test, ::Player* bot, PlayerbotAI* ai, bool arrived, uint32 now)
    {
        if (test.rest.empty() || !bot || !ai || !bot->IsAlive() || !bot->IsInWorld() || bot->IsBeingTeleported())
            return false;
        test.pair = test.rest.front();
        test.rest.pop_front();
        test.id = ++run.testsStarted;
        test.hops = 0;
        test.yards = 0;
        test.unservedMs = test.checkMs = 0;
        test.hopLanding = false;
        test.castLogged = false;
        test.noStepLines = 0;
        test.againLines = 0;
        test.aimSeen = false;
        test.farTeleport = bot->GetMapId() != test.pair.mapId;
        test.landingRetries = 0;
        test.stuckAt.clear();
        test.startedMs = test.stageSinceMs = test.clocks.markMs = now;
        test.clocks.bestMs = 0;
        test.oldMark = {};
        test.allowedMs = AllowedMs(test.pair);
        test.lookMs = 0;
        if (!BotActivityLeaseManager::Instance().TryAcquire(bot->GetGUIDLow(), BotActivity::Dungeon, HoldMs(test.allowedMs) + kFarSettleMs + kSettleMs + 60000)) // longer, for this leg
        {
            sLog.outString("TRAVELWALKTEST chain cut zone=[%s] group=[%s] at label=[%s]: the hold on the bot was lost; %u later legs not run bot=%s",
                test.pair.zone.c_str(), test.pair.group.c_str(), test.pair.label.c_str(), static_cast<uint32>(test.rest.size()), test.botName.c_str());
            test.rest.clear();
            return false;
        }
        if (arrived && bot->GetMapId() == test.pair.mapId && bot->GetDistance2d(test.pair.ax, test.pair.ay) < 40.0f)
        {
            GiveTarget(test, ai, "chain");
            test.stage = Stage::Walking;
            test.lastX = test.startX = bot->GetPositionX();
            test.lastY = test.startY = bot->GetPositionY();
            test.lastZ = bot->GetPositionZ();
            test.clocks.Restart(test.lastX, test.lastY, now);
            test.planClocks.Start(test.lastX, test.lastY, now);
            Trail(test, bot, "walks on", now);
            return true;
        }
        if (ai::TravelTarget* target = TravelTargetOf(ai))
            sTravelMgr.SetNullTravelTarget(target);
        ForgetLastPath(ai);
        if (!bot->TeleportTo(test.pair.mapId, test.pair.ax, test.pair.ay, StartHeight(test.pair), bot->GetOrientation(), 0))
        {
            sLog.outString("TRAVELWALKTEST chain cut zone=[%s] group=[%s] at label=[%s]: the teleport to its A was refused; %u later legs not run bot=%s",
                test.pair.zone.c_str(), test.pair.group.c_str(), test.pair.label.c_str(), static_cast<uint32>(test.rest.size()), test.botName.c_str());
            return false;
        }
        sLog.outString("TRAVELWALKTEST teleport sent test=%u bot=%s to A (chain leg), destination now map %u (%.1f %.1f %.1f), being teleported=%s; ms=%u", test.id,
            test.botName.c_str(), bot->GetTeleportDest().mapId, bot->GetTeleportDest().x, bot->GetTeleportDest().y, bot->GetTeleportDest().z,
            bot->IsBeingTeleported() ? "yes" : "no", now);
        test.stage = Stage::Landing;
        return true;
    }

    // Quiet world: a parked bot, woken for this walk. In the world when it is returned. avoid: never one of that side.
    ::Player* LendBot(Run& run, Pair const& pair, WalkTestQuiet::Avoid avoid)
    {
        while (run.wakes.Take(run.quiet)) // one that can't be woken uses up a try as well
        {
            uint32_t tried = 0;
            if (::Player* const bot = BotManager::Instance().LendFarParked(pair.mapId, avoid == WalkTestQuiet::Avoid::Alliance,
                avoid == WalkTestQuiet::Avoid::Horde, run.notWoken, WorldTimer::getMSTime(), tried))
            {
                ++run.quietCounts.wakes;
                return bot;
            }
            if (!tried)
            {
                run.wakes.Untake();
                return nullptr;
            }
            ++run.quietCounts.missed;
            run.notWoken.push_back(tried);
        }
        return nullptr;
    }

    // Quiet off: a free bot. On: also a parked one, in the order of WalkTestQuiet::Source.
    ::Player* FindBot(Run& run, Pair const& pair, bool& fromPaper)
    {
        using WalkTestQuiet::Source;
        fromPaper = false;
        WalkTestQuiet::Avoid const avoid = AvoidedSide(pair);
        if (!run.quiet.on)
            return BorrowBot(run, pair, avoid, true, true);
        return WalkTestQuiet::FindWalker(run.empties, avoid, run.wakes, [&](Source source) -> ::Player*
        {
            if (source == Source::FreeFits || source == Source::FreeAny)
                return BorrowBot(run, pair, avoid, source == Source::FreeFits, source == Source::FreeAny);
            ::Player* const bot = LendBot(run, pair, source == Source::ParkedFits ? avoid : WalkTestQuiet::Avoid::Nobody);
            fromPaper = bot != nullptr;
            if (bot && source == Source::ParkedAny && avoid != WalkTestQuiet::Avoid::Nobody)
                sLog.outString("TRAVELWALKTEST faction pick zone=[%s] label=[%s]: lent bot=%s (%s), none of the other faction free or parked",
                    pair.zone.c_str(), pair.label.c_str(), bot->GetName(), bot->GetTeam() == ALLIANCE ? "alliance" : "horde");
            return bot;
        });
    }

    bool StartTest(Run& run, std::deque<Pair> const& chain)
    {
        Pair const& pair = chain.front();
        bool fromPaper = false;
        ::Player* const bot = FindBot(run, pair, fromPaper);
        if (!bot)
            return false;
        float const straight = std::sqrt((pair.ax - pair.bx) * (pair.ax - pair.bx) + (pair.ay - pair.by) * (pair.ay - pair.by));
        Test test;
        test.pair = pair;
        test.bot = bot->GetObjectGuid();
        test.botName = bot->GetName();
        test.originMap = bot->GetMapId();
        test.ox = bot->GetPositionX();
        test.oy = bot->GetPositionY();
        test.oz = bot->GetPositionZ();
        test.oo = bot->GetOrientation();
        test.farTeleport = bot->GetMapId() != pair.mapId;
        test.startedMs = test.stageSinceMs = WorldTimer::getMSTime();
        test.id = ++run.testsStarted;
        test.allowedMs = AllowedMs(pair);
        test.lookMs = 0;
        test.rest.assign(chain.begin() + 1, chain.end());
        test.quiet = run.quiet.on;
        test.fromPaper = fromPaper;
        if (!BotActivityLeaseManager::Instance().TryAcquire(bot->GetGUIDLow(), BotActivity::Dungeon, HoldMs(test.allowedMs) + kFarSettleMs + kSettleMs + 60000))
        {
            run.passedOver.push_back(bot->GetGUIDLow()); // another bot is tried on the next check
            if (fromPaper)
            {
                ++run.quietCounts.missed;
                run.notWoken.push_back(bot->GetGUIDLow());
            }
            return false;
        }
        run.quietCounts.lent += fromPaper;
        PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot);
        // The bot only walks: nothing but the travel move out of combat (added in GiveTarget), and
        // nothing at all in a fight. The first run had a bot kill its way along and level up.
        // GiveBack's ResetStrategies puts the bot's own set back.
        ai->ClearStrategies(BotState::BOT_STATE_NON_COMBAT);
        ai->ChangeStrategy("+passive", BotState::BOT_STATE_COMBAT);
        // "passive" has no effect on the reactions: a walker of a normal run still enters a fight, drinks and answers chat. In
        // a quiet run it does none of that and walks on.
        if (run.quiet.on)
            ai->ClearStrategies(BotState::BOT_STATE_REACTION);
        ai->ChangeStrategy("+passive", BotState::BOT_STATE_REACTION);
        if (ai::TravelTarget* target = TravelTargetOf(ai))
            sTravelMgr.SetNullTravelTarget(target);
        ForgetLastPath(ai);
        bot->SetGameMaster(true); // creatures ignore it; taken off again in GiveBack
        // A bot fresh from a fight, or mid cast, did not take the teleport in the chains run.
        bot->InterruptNonMeleeSpells(false);
        bot->CombatStop(true);
        if (!bot->TeleportTo(pair.mapId, pair.ax, pair.ay, StartHeight(pair), bot->GetOrientation(), 0))
        {
            sLog.outString("TRAVELWALKTEST result zone=[%s] label=[%s] map=%u failed hops=0 seconds=0 walked=0 straight=%.0f left=%.0f at=(%.1f %.1f %.1f) bot=%s why=the teleport to A was refused%s",
                pair.zone.c_str(), pair.label.c_str(), pair.mapId, straight, straight, pair.ax, pair.ay, pair.az, test.botName.c_str(),
                Stops().plan ? WalkTestStop::LineEnd("failed", 0, test.oldMark).c_str() : "");
            ++run.tallies[pair.zone].failed;
            ++run.total.failed;
            GiveBack(test);
            return true; // the pair is spent
        }
        sLog.outString("TRAVELWALKTEST teleport sent test=%u bot=%s to A, destination now map %u (%.1f %.1f %.1f), being teleported=%s; ms=%u", test.id,
            test.botName.c_str(), bot->GetTeleportDest().mapId, bot->GetTeleportDest().x, bot->GetTeleportDest().y, bot->GetTeleportDest().z,
            bot->IsBeingTeleported() ? "yes" : "no", WorldTimer::getMSTime());
        run.tests.push_back(test);
        return true;
    }

    // Moves a stuck bot up to kHopYards on: along the route the module would take when there is
    // one, else straight towards B on the ground found there. False when no place was found.
    bool Hop(Test& test, ::Player* bot)
    {
        WorldPosition const here(bot);
        WorldPosition const goal(test.pair.mapId, test.pair.bx, test.pair.by, test.pair.bz);
        float x = 0, y = 0, z = 0;
        bool found = false;
        char const* how = "straight towards B";
        // Stuck at a place it was already hopped from: its route leads back there, so the route is
        // not followed again. The first repeat goes straight towards B, later ones to either side.
        uint32 repeats = 0;
        for (std::pair<float, float> const& spot : test.stuckAt)
            if ((spot.first - bot->GetPositionX()) * (spot.first - bot->GetPositionX()) +
                (spot.second - bot->GetPositionY()) * (spot.second - bot->GetPositionY()) < 15.0f * 15.0f)
                ++repeats;
        test.stuckAt.emplace_back(bot->GetPositionX(), bot->GetPositionY());
        static float const kTurns[] = { 0.0f, 1.05f, -1.05f, 2.1f, -2.1f }; // radians off the line to B
        float const turn = repeats ? kTurns[std::min<uint32>(repeats, 5) - 1] : 0.0f;
        if (repeats)
            how = turn == 0.0f ? "straight towards B (same place again)" : "to one side of B (same place again)";
        std::vector<WorldPosition> const route = repeats ? std::vector<WorldPosition>() : ai::TravelNodeMap::GetFullPath(here, goal, bot).GetPointPath();
        float along = 0.0f;
        for (size_t i = 1; i < route.size() && !found; ++i)
        {
            if (route[i].GetMapId() != here.GetMapId())
                break;
            along += route[i - 1].distance(route[i]);
            if (along >= kHopYards * 0.6f)
            {
                x = route[i].getX();
                y = route[i].getY();
                z = route[i].getZ();
                found = here.distance(route[i]) <= kHopYards * 1.5f;
                how = "along its route";
                break;
            }
        }
        if (!found)
        {
            float const dx = test.pair.bx - bot->GetPositionX(), dy = test.pair.by - bot->GetPositionY();
            float const flat = std::sqrt(dx * dx + dy * dy);
            if (flat < 1.0f)
                return false;
            float const step = std::min(kHopYards, flat);
            float const ux = dx / flat * std::cos(turn) - dy / flat * std::sin(turn);
            float const uy = dx / flat * std::sin(turn) + dy / flat * std::cos(turn);
            x = bot->GetPositionX() + ux * step;
            y = bot->GetPositionY() + uy * step;
            // The ground nearest the bot's own height first: from 40 yd up, each hop could land on
            // a rock or roof over the way on, and the next one higher still (Kegdesh 2026-12-15:
            // bots ended on a 61 sq yd rock top 63 yd above B). From high up only when there is
            // no ground within a step-up of the bot (a slope rising more than that over the hop).
            // A hop that lands by B looks from B's height when B is higher: B on a ledge or a
            // building floor is then reached on its own level (wow review).
            bool const byB = flat - step < kByBYards;
            // By B, land on B's own level, on ground the navmesh walks: looking down from the bot's height
            // found the roof of the cave over B (Hatecrest 2026-12-17: the roof 30 yd over B's floor, and the
            // next hop had "no place to hop to"). Down from B.z + 6 first, kept only with a poly within 2 yd
            // of it; else the poly nearest B's height. Neither: the old way below.
            bool placedByB = false;
            // Not for a B in water: under deep water the sea bed is ground-flagged, so the look below found it,
            // and the surface rule after it lifted the bot straight back up (Prince Nazjak, Arathi 2026-12-17).
            if (byB && !WorldPosition(test.pair.mapId, test.pair.bx, test.pair.by, test.pair.bz).isInWater() &&
                MMAP::MMapFactory::createOrGetMMapManager()->GetNavMesh(here.GetMapId()))
            {
                float const fromB = WorldPosition(here.GetMapId(), x, y, test.pair.bz + 6.0f).getHeight();
                WorldPosition onMesh(here.GetMapId(), x, y, fromB);
                if (fromB > -5000.0f && onMesh.ClosestCorrectPoint(2.0f, 2.0f, bot->GetInstanceId()) &&
                    std::abs(onMesh.getZ() - fromB) <= 2.0f)
                    placedByB = true;
                else
                {
                    onMesh = WorldPosition(here.GetMapId(), x, y, test.pair.bz);
                    placedByB = onMesh.ClosestCorrectPoint(5.0f, 4.0f, bot->GetInstanceId());
                }
                if (placedByB)
                {
                    x = onMesh.getX();
                    y = onMesh.getY();
                    z = onMesh.getZ();
                    how = "to B's level by B";
                    // Kept visible: the pair still counts as arrived with hops (this is a hop), and the
                    // landing says how far from B it put the bot.
                    sLog.outString("TRAVELWALKTEST hop by B zone=[%s] label=[%s]: landed %.1f yd from B (%.1f yd flat, dz %+.1f) bot=%s",
                        test.pair.zone.c_str(), test.pair.label.c_str(),
                        std::sqrt((x - test.pair.bx) * (x - test.pair.bx) + (y - test.pair.by) * (y - test.pair.by) + (z - test.pair.bz) * (z - test.pair.bz)),
                        std::sqrt((x - test.pair.bx) * (x - test.pair.bx) + (y - test.pair.by) * (y - test.pair.by)), z - test.pair.bz,
                        test.botName.c_str());
                }
            }
            if (!placedByB)
            {
                float const fromZ = (byB ? std::max(bot->GetPositionZ(), test.pair.bz) : bot->GetPositionZ()) + 6.0f;
                z = WorldPosition(here.GetMapId(), x, y, fromZ).getHeight();
                if (z < -5000.0f)
                    z = WorldPosition(here.GetMapId(), x, y, bot->GetPositionZ() + 40.0f).getHeight();
                if (z < -5000.0f)
                    return false;
                // Under a city model the terrain runs on below its floors (Stormwind 2026-12-16: flat ground at
                // z 59.5 under streets at 92-107). A hop over a canal or a gap found that terrain, and every later
                // hop stayed down there, 50 yd at a time. Navmesh ground near the bot's own height well above the
                // terrain found is the floor to land on; never one above the bot (a roof or ledge, an island one
                // level up; wow review).
                {
                    // 5 yd around the hop point first, then 15: a hop into a Stormwind canal (rerun 2026-12-16) has
                    // no ground within 5 yd, only water, and the banks lie 8-12 yd off.
                    for (float const reach : { 5.0f, 15.0f })
                    {
                        WorldPosition floor(here.GetMapId(), x, y, bot->GetPositionZ());
                        if (ai::MmapLoadedAt(floor, bot->GetInstanceId(), ai::MmapGateSite::WalkTestHop) && floor.ClosestCorrectPoint(reach, 40.0f, bot->GetInstanceId()) &&
                            floor.getZ() > z + 5.0f && floor.getZ() <= bot->GetPositionZ() + 3.0f)
                        {
                            x = floor.getX();
                            y = floor.getY();
                            z = floor.getZ();
                            break;
                        }
                    }
                }
            }
            z += 0.5f;
            found = true;
        }
        // Ground under water is the sea or lake floor (the mmaps mesh it as ground): a hop there made a dive
        // of its own that the walk then had to come back up from (Balor SI:7 2026-12-15, a hop to z -28 under
        // the surface at -2). Land 1 yd under the surface instead (wow review).
        {
            float const level = WorldPosition(here.GetMapId(), x, y, z).getWaterLevel();
            if (level > z + 1.0f)
                z = level - 1.0f;
        }
        ++test.hops;
        sLog.outString("TRAVELWALKTEST hop zone=[%s] label=[%s] map=%u hop=%u stuck at=(%.1f %.1f %.1f) %.0f yd from B, in water=%s moving=%s; moved %s to (%.1f %.1f %.1f) bot=%s",
            test.pair.zone.c_str(), test.pair.label.c_str(), test.pair.mapId, test.hops, bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(),
            here.distance(goal), bot->IsInWater() ? "yes" : "no", bot->IsMoving() ? "yes" : "no", how, x, y, z, test.botName.c_str());
        Trail(test, bot, "stuck", WorldTimer::getMSTime());
        ProbeGap(test, bot, x, y, z);
        ForgetLastPath(PlayerbotAIStorage::Instance().GetAI(bot));
        bot->NearTeleportTo(x, y, z, bot->GetOrientation());
        test.hopLanding = true; // the next sight of the bot is where the hop put it
        return true;
    }

    // stoprules=plan: the old rules would have stopped the walk here. Noted once a leg; the walk goes on.
    void NoteOldRule(Test& test, ::Player* bot, WalkTestStop::Rule rule, uint32 now)
    {
        if (!test.oldMark.Open())
            return;
        test.oldMark.rule = rule;
        test.oldMark.second = (now - test.startedMs) / 1000;
        sLog.outString("TRAVELWALKTEST old rule zone=[%s] label=[%s] bot=%s: rule=%s second=%u at=(%.1f %.1f %.1f); only noted, the walk goes on",
            test.pair.zone.c_str(), test.pair.label.c_str(), test.botName.c_str(), WalkTestStop::RuleName(rule), test.oldMark.second,
            bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ());
    }

    uint32 PlanAllowedMs(Test const& test)
    {
        float const planMs = Stops().planTimes * test.planClocks.LongestPlan() / kRunYardsPerSecond * 1000.0f;
        return WalkTestStop::PlanAllowedMs(test.allowedMs, ScaledMs(static_cast<uint32>(std::min(planMs, 1.0e9f))),
            test.planClocks.LiftMs(), Stops());
    }

    // The lift this bot stands on, or waits for at its shaft because its trip to B takes it (the travel action's own
    // choice, TryMesaLift: a lift is no point of the route, which ends at the shaft). Null anywhere else, so standing
    // beside a lift it doesn't need is no reason. 18 yd covers the waiting spot (up to 14 yd from the car, reached
    // within 4 yd) and the walk onto the car.
    ai::MesaLift const* LiftOf(Test const& test, ::Player* bot, PlayerbotAI* ai)
    {
        constexpr float kAtShaftYd = 18.0f, kAtLevelYd = 12.0f;
        if (ObjectGuid const on = bot->m_movementInfo.GetTransportGuid())
        {
            auto const riding = [&](ai::MesaLift const& lift)
            {
                for (int i = 0; i < lift.carCount; ++i)
                    if (lift.cars[i].entry == on.GetEntry() &&
                        WalkTestStop::Flat(bot->GetPositionX() - lift.cars[i].x, bot->GetPositionY() - lift.cars[i].y) <= ai::kLiftAtCarYd)
                        return true;
                return false;
            };
            for (ai::Mesa const& mesa : ai::kMesas)
                for (int i = 0; i < mesa.liftCount; ++i)
                    if (mesa.mapId == bot->GetMapId() && riding(mesa.lifts[i]))
                        return &mesa.lifts[i];
            for (ai::ZoneLift const& link : ai::kZoneLifts)
                if (link.mapId == bot->GetMapId() && riding(*link.lift))
                    return link.lift;
            return nullptr;
        }
        AiObjectContext* const context = ai->GetAiObjectContext();
        if (!context || bot->IsTaxiFlying() || (context->GetValue<int32>("manual int", "flight from node")->Get() > 0 &&
            context->GetValue<int32>("manual int", "flight to node")->Get() > 0))
            return nullptr; // its next step is the flight master
        uint32 const botZone = bot->GetZoneId();
        uint32 goalZone = 0;
        if (botZone == ai::kBarrensZone || botZone == ai::kThousandNeedlesZone)
            if (AreaTableEntry const* area = WorldPosition(test.pair.mapId, test.pair.bx, test.pair.by, test.pair.bz).GetArea())
                goalZone = area->ZoneId ? area->ZoneId : area->Id;
        ai::MesaLiftPick const pick = ai::MesaLiftFor(bot->GetMapId(), bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(),
            botZone, test.pair.mapId, test.pair.bx, test.pair.by, test.pair.bz, goalZone, ai::MesaLiftTopsOn());
        if (pick.dir == ai::MesaLiftDir::None)
            return nullptr;
        for (int i = 0; i < pick.lift->carCount; ++i)
        {
            ai::LiftCar const& car = pick.lift->cars[i];
            if (WalkTestStop::Flat(bot->GetPositionX() - car.x, bot->GetPositionY() - car.y) <= kAtShaftYd &&
                std::fabs(bot->GetPositionZ() - ai::LiftLevelZ(car, pick.dir == ai::MesaLiftDir::Down)) <= kAtLevelYd)
                return pick.lift;
        }
        return nullptr;
    }

    // What the new rules look at. The plan is the route the bot's last move kept (shortened to the part before the
    // bot); empty after a refused move, until the next one.
    WalkTestStop::Sight SightOf(Test const& test, ::Player* bot, PlayerbotAI* ai, float straight, float step, uint32 now)
    {
        WalkTestStop::Sight sight;
        sight.now = now;
        sight.x = bot->GetPositionX();
        sight.y = bot->GetPositionY();
        sight.straight = straight;
        sight.step = step;
        // A route's flight has no length, so the plan stands still in the air.
        sight.carried = bot->IsTaxiFlying() || !bot->m_movementInfo.GetTransportGuid().IsEmpty();
        if (AiObjectContext* const context = ai->GetAiObjectContext())
        {
            std::vector<ai::PathNodePoint> const& plan = context->GetValue<LastMovement&>("last movement")->Get().lastPath.getPath();
            WalkTestStop::PlanMeter meter(bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ());
            for (size_t i = 0; i < plan.size(); ++i)
                if (plan[i].point.GetMapId() == test.pair.mapId)
                    meter.Add(plan[i].point.getX(), plan[i].point.getY(), plan[i].point.getZ(), i && plan[i].isWalkable() &&
                        plan[i - 1].isWalkable() && plan[i - 1].point.GetMapId() == test.pair.mapId);
            sight.hasPlan = !meter.Empty();
            if (sight.hasPlan)
            {
                // A route may end short of B: at a lift, a flight master, or where the search gave up.
                WorldPosition const& end = plan.back().point;
                sight.planLeft = meter.Left() + (end.GetMapId() == test.pair.mapId ?
                    WalkTestStop::Flat(end.getX() - test.pair.bx, end.getY() - test.pair.by) : 0.0f);
            }
        }
        if (ai::MesaLift const* const lift = LiftOf(test, bot, ai))
        {
            sight.lift = lift;
            for (int i = 0; i < lift->carCount; ++i)
                sight.liftRoundMs = std::max<uint32>(sight.liftRoundMs, ai::LiftPeriod(lift->cars[i]));
        }
        return sight;
    }

    void UpdateTest(Run& run, size_t index, uint32 now)
    {
        Test& test = run.tests[index];
        ::Player* bot = sObjectAccessor.FindPlayer(test.bot);
        auto drop = [&](char const* result, char const* why)
        {
            Finish(run, test, bot, result, why);
            if (NextLeg(run, test, bot, bot ? PlayerbotAIStorage::Instance().GetAI(bot) : nullptr, result[0] == 'a', now))
                return;
            if (!test.rest.empty())
                sLog.outString("TRAVELWALKTEST chain ended zone=[%s] group=[%s] after label=[%s]: %u later legs not run bot=%s",
                    test.pair.zone.c_str(), test.pair.group.c_str(), test.pair.label.c_str(), static_cast<uint32>(test.rest.size()), test.botName.c_str());
            GiveBack(test);
            run.tests.erase(run.tests.begin() + index);
        };
        if (!bot)
        {
            // Mid far teleport the bot is out of the world for a moment; only a long absence ends the test.
            if (now - test.stageSinceMs > (test.farTeleport && test.stage == Stage::Landing ? kFarSettleMs : kSettleMs))
                drop("failed", "the bot left the world");
            return;
        }
        PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot);
        if (!ai)
            return drop("failed", "the bot has no AI");
        if (!bot->IsAlive())
            return drop("failed", "the bot died");

        if (test.stage == Stage::Landing)
        {
            bool const landed = bot->IsInWorld() && !bot->IsBeingTeleported() && bot->GetMapId() == test.pair.mapId &&
                bot->GetDistance2d(test.pair.ax, test.pair.ay) < 40.0f;
            // Another teleport can override ours before the bot lands (arm 2, 2026-12-15: 18 bots ended
            // far from A with a different destination, not being teleported). Send ours again.
            WorldLocation const& dest = bot->GetTeleportDest();
            bool const overridden = !landed && bot->IsInWorld() && !bot->IsBeingTeleported() &&
                (dest.mapId != test.pair.mapId || (dest.x - test.pair.ax) * (dest.x - test.pair.ax) + (dest.y - test.pair.ay) * (dest.y - test.pair.ay) > 40.0f * 40.0f);
            if (overridden && test.landingRetries < 3)
            {
                ++test.landingRetries;
                WorldLocation const home = bot->GetHomeBindLocation();
                sLog.outString("TRAVELWALKTEST landing retried label=[%s]: bot=%s was sent to map %u (%.1f %.1f %.1f) instead; it is at (%.1f %.1f %.1f), "
                    "was borrowed at map %u (%.1f %.1f %.1f), homebind map %u (%.1f %.1f %.1f), in combat=%s; teleport to A again (%u of 3)",
                    test.pair.label.c_str(), test.botName.c_str(), dest.mapId, dest.x, dest.y, dest.z, bot->GetPositionX(), bot->GetPositionY(),
                    bot->GetPositionZ(), test.originMap, test.ox, test.oy, test.oz, home.mapId, home.x, home.y, home.z, bot->IsInCombat() ? "yes" : "no",
                    test.landingRetries);
                test.farTeleport = bot->GetMapId() != test.pair.mapId;
                test.stageSinceMs = now;
                ForgetLastPath(PlayerbotAIStorage::Instance().GetAI(bot));
                if (bot->TeleportTo(test.pair.mapId, test.pair.ax, test.pair.ay, StartHeight(test.pair), bot->GetOrientation(), 0))
                    return;
            }
            if (!landed)
            {
                if (now - test.stageSinceMs > (test.farTeleport ? kFarSettleMs : kSettleMs))
                {
                    sLog.outString("TRAVELWALKTEST landing missed label=[%s]: bot=%s on map %u (A on map %u), %.0f yd from A, being teleported=%s, in world=%s, far teleport=%s; teleport destination map %u (%.1f %.1f %.1f); homebind map %u",
                        test.pair.label.c_str(), test.botName.c_str(), bot->GetMapId(), test.pair.mapId,
                        bot->GetMapId() == test.pair.mapId ? bot->GetDistance2d(test.pair.ax, test.pair.ay) : -1.0f,
                        bot->IsBeingTeleported() ? "yes" : "no", bot->IsInWorld() ? "yes" : "no", test.farTeleport ? "yes" : "no",
                        bot->GetTeleportDest().mapId, bot->GetTeleportDest().x, bot->GetTeleportDest().y, bot->GetTeleportDest().z, bot->GetHomeBindMap());
                    drop("failed", "the teleport to A did not land");
                }
                return;
            }
            // A point at an NPC's own spot can lie off the walkable mesh: Ironforge's innkeeper stands behind
            // the bar, and the bot landed on the counter at 507 between floors at 502 and 510, and every test
            // from there needed a hop to start (rerun 2026-12-16, 48 of them). Settle the bot onto walkable
            // ground within 4 yd, the floor at or below it first, then any. Logged past 1 yd.
            SettleOntoMesh(test, bot);
            GiveTarget(test, ai, "start");
            WakeForWalk(ai);
            test.stage = Stage::Walking;
            test.stageSinceMs = now;
            test.startedMs = now; // the time allowed counts from the landing, however long the teleport took
            test.lookMs = 0;
            test.checkMs = 0;
            test.lastX = test.startX = bot->GetPositionX();
            test.lastY = test.startY = bot->GetPositionY();
            test.lastZ = bot->GetPositionZ();
            test.clocks.Restart(test.lastX, test.lastY, now);
            test.planClocks.Start(test.lastX, test.lastY, now);
            Trail(test, bot, "landed", now);
            return;
        }

        if (bot->IsBeingTeleported() || !bot->IsInWorld())
            return; // a hop in flight
        if (bot->GetMapId() != test.pair.mapId)
            return drop("failed", "the bot left the map");
        if (bot->IsInCombat())
            bot->CombatStop(true); // a walker does not fight
        // A bot whose turn is overdue cannot move: at 1000 bots the start of a run left hundreds
        // unserved for seconds at a time, and they were hopped as stuck (2026-12-17, hops 2-3x the
        // 250-bot runs, all in the first 2-3 minutes). Time spent overdue past a second is left out
        // of the stuck, no-progress and time-limit clocks by moving their marks forward.
        {
            uint32 const sinceCheck = test.checkMs ? now - test.checkMs : 0;
            test.checkMs = now;
            uint32 const lateMs = BotManager::Instance().PoolTurnLateMs(test.bot, now);
            if (lateMs > kCheckEveryMs && sinceCheck)
            {
                // At most the time allowed in all, so a bot that is never served still times out (wow review).
                uint32 const room = test.allowedMs > test.unservedMs ? test.allowedMs - test.unservedMs : 0;
                uint32 const skip = std::min({ sinceCheck, lateMs - kCheckEveryMs, room });
                test.unservedMs += skip;
                test.startedMs += skip;
                test.clocks.Skip(skip);
                test.planClocks.Skip(skip);
            }
        }
        ApplySpeed(test, bot);
        if (!CreditSwimTime(test, bot, now))
            return drop("failed", "the hold on the bot was lost while swimming");
        // The route out of a place with no way on foot is the hearthstone (six legs of the chains
        // run left Stormwind that way). A walker does not hearth: the cast is stopped, said once
        // a leg, and the bot is then stuck where it stands, which the hop deals with.
        // Only a spell that teleports is stopped (the hearthstone, Astral Recall, a mage's own
        // teleport), so the bot still mounts as a real one would.
        Spell const* casting = bot->GetCurrentSpell(CURRENT_GENERIC_SPELL);
        bool teleports = false;
        if (casting && casting->m_spellInfo)
            for (uint32 effect = 0; effect < MAX_EFFECT_INDEX; ++effect)
                teleports = teleports || casting->m_spellInfo->Effect[effect] == SPELL_EFFECT_TELEPORT_UNITS;
        if (teleports)
        {
            if (!test.castLogged)
            {
                test.castLogged = true;
                sLog.outString("TRAVELWALKTEST cast stopped zone=[%s] label=[%s] map=%u spell=%u at=(%.1f %.1f %.1f) bot=%s (8690 is the hearthstone: the route had no way on foot from here)",
                    test.pair.zone.c_str(), test.pair.label.c_str(), test.pair.mapId, casting->m_spellInfo->Id,
                    bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(), test.botName.c_str());
            }
            bot->InterruptNonMeleeSpells(false);
        }

        float const dx = bot->GetPositionX() - test.lastX, dy = bot->GetPositionY() - test.lastY, dz = bot->GetPositionZ() - test.lastZ;
        float const step = std::sqrt(dx * dx + dy * dy + dz * dz);
        // A hop is not walking: the sight right after one (hopLanding) is left out. The landing
        // teleport to A resets the last place, so it never counts. The fixed 80 yd cut-off used
        // before took out ordinary running steps at a high walk speed (wow review); what is left of
        // it, scaled by the speed, only guards against a teleport nobody here sent.
        if (!test.hopLanding && step < kHopYards * 1.6f * std::max(1.0f, WalkSpeed()) * 2.0f)
            test.yards += step;
        test.lastX = bot->GetPositionX();
        test.lastY = bot->GetPositionY();
        test.lastZ = bot->GetPositionZ();

        {
            float const tx = bot->GetPositionX() - test.trailX, ty = bot->GetPositionY() - test.trailY;
            if (test.hopLanding)
            {
                test.hopLanding = false;
                Trail(test, bot, "hopped", now);
            }
            else if (now - test.trailMs >= kTrailEveryMs || tx * tx + ty * ty >= kTrailYards * kTrailYards)
                Trail(test, bot, bot->IsMoving() ? "moving" : "still", now);
        }

        if (WalkTestTrail::LogAim(Trace()) && ai->GetAiObjectContext())
        {
            LastMovement& last = ai->GetAiObjectContext()->GetValue<LastMovement&>("last movement")->Get();
            if (!last.lastPath.empty() && last.lastPath.GetBack().GetMapId() == test.pair.mapId)
            {
                WorldPosition const aim = last.lastPath.GetBack();
                test.aimSeen = true;
                test.aimX = aim.getX();
                test.aimY = aim.getY();
                test.aimZ = aim.getZ();
            }
        }

        bool const overB = bot->GetDistance2d(test.pair.bx, test.pair.by,
            WalkTestTrail::FromCentre(Trace()) ? SizeFactor::None : SizeFactor::BoundingRadius) <= Trace().arriveYd;
        if (overB && std::fabs(bot->GetPositionZ() - test.pair.bz) <= WalkTestTrail::ArriveHeight(Trace()))
            return drop(test.hops ? "arrived-with-hops" : "arrived", "");
        // A failure at B's spot on the map but at another height says so, with the gap: a listed
        // B height that is wrong then shows as this reason on the same row in every run.
        std::string heightNote;
        if (overB)
        {
            char note[96];
            float const gap = bot->GetPositionZ() - test.pair.bz;
            snprintf(note, sizeof(note), ", at B's spot but %.0f yd %s", std::fabs(gap), gap > 0.0f ? "above" : "below");
            heightNote = note;
        }
        bool const oldOutOfTime = WalkTestStop::OutOfTime(now, test.startedMs, test.allowedMs, kSettleMs);
        if (Stops().plan && oldOutOfTime)
            NoteOldRule(test, bot, WalkTestStop::Rule::Time, now);
        if (Stops().plan ? WalkTestStop::OutOfTime(now, test.startedMs, PlanAllowedMs(test), kSettleMs) : oldOutOfTime)
        {
            if (BOnNavIsland(bot, test.pair))
                return drop("island", kIslandWhy);
            return drop("failed", ("out of time" + heightNote).c_str());
        }

        // A walk that has not taken its first step (2026-12-27: 49 of 135 started after about 10 s, 4 not before the
        // first hop): what the bot waits for, 3 s and 15 s after the landing. Log only.
        if (!test.hops && test.yards < 0.5f && !bot->IsMoving() && test.noStepLines < 2 &&
            now - test.startedMs >= (test.noStepLines ? 15000u : 3000u))
        {
            ++test.noStepLines;
            ai::TravelTarget* const aim = TravelTargetOf(ai);
            Action const* const did = ai->GetLastExecutedAction(BotState::BOT_STATE_NON_COMBAT);
            std::string const left = Leftovers(ai, bot); // before "group ready" is asked, which may work the answers out
            bool const groupReady = ai->GetAiObjectContext()->GetValue<bool>("group ready")->Get();
            sLog.outString("TRAVELWALKTEST no first step zone=[%s] label=[%s] after=%.1fs unserved=%u late=%u aiwait=%u minimal=%s once=%s target=%d entry=%d state=%d eats=%s drinks=%s casts=%s last=[%s] groupready=%s (asked now) %s %s bot=%s",
                test.pair.zone.c_str(), test.pair.label.c_str(), (now - test.startedMs) / 1000.0f,
                test.unservedMs, BotManager::Instance().PoolTurnLateMs(test.bot, now), ai->GetAIInternalUpdateDelay(),
                ai->LastTurnWasMinimal() ? "yes" : "no", ai->HasStrategy("travel once", BotState::BOT_STATE_NON_COMBAT) ? "yes" : "no",
                aim ? static_cast<int>(aim->GetStatus()) : -1, aim ? static_cast<int>(aim->GetEntry()) : 0, static_cast<int>(ai->GetState()),
                ai->HasSeatedMeal(false) ? "yes" : "no", ai->HasSeatedMeal(true) ? "yes" : "no",
                bot->IsNonMeleeSpellCasted(true) ? "yes" : "no",
                did ? const_cast<Action*>(did)->getName().c_str() : "-", groupReady ? "yes" : "no", left.c_str(),
                ai->MoveFreezeFacts().c_str(), test.botName.c_str());
        }

        // The travel action drops a target it has given up on; the walk test hands it back.
        ai::TravelTarget* target = TravelTargetOf(ai);
        if (target && (!target->IsActive() || !target->IsForced()))
            GiveTarget(test, ai, "again", true);

        float const leftNow = bot->GetDistance2d(test.pair.bx, test.pair.by);
        uint32 const noProgressMs = ScaledMs(kNoProgressMs);
        WalkTestStop::Rule stuck = WalkTestStop::Rule::None;
        if (!Stops().plan || test.oldMark.Open())
            stuck = test.clocks.Look(bot->GetPositionX(), bot->GetPositionY(), leftNow, now, noProgressMs);
        if (Stops().plan)
        {
            if (stuck != WalkTestStop::Rule::None)
                NoteOldRule(test, bot, stuck, now);
            WalkTestStop::Sight const sight = SightOf(test, bot, ai, leftNow, step, now);
            stuck = test.planClocks.Look(sight, Stops());
            if (stuck != WalkTestStop::Rule::None)
                sLog.outString("TRAVELWALKTEST stuck by the plan rules zone=[%s] label=[%s] bot=%s: rule=%s second=%u at=(%.1f %.1f %.1f) planleft=%s straight=%.0f longest=%.0f restarts=%u liftseconds=%u",
                    test.pair.zone.c_str(), test.pair.label.c_str(), test.botName.c_str(), WalkTestStop::RuleName(stuck),
                    (now - test.startedMs) / 1000, bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(),
                    sight.hasPlan ? std::to_string(static_cast<int>(sight.planLeft)).c_str() : "-", leftNow,
                    test.planClocks.LongestPlan(), test.planClocks.Restarts(), test.planClocks.LiftMs() / 1000);
        }
        if (stuck == WalkTestStop::Rule::None)
            return;
        bool const noProgress = stuck == WalkTestStop::Rule::NoNearer;
        if (noProgress && !Stops().plan)
            sLog.outString("TRAVELWALKTEST no progress zone=[%s] label=[%s] bot=%s: no nearer B than %.0f yd for %u s, at (%.1f %.1f %.1f), in water=%s; counted as stuck",
                test.pair.zone.c_str(), test.pair.label.c_str(), test.botName.c_str(), test.clocks.bestLeft, noProgressMs / 1000,
                bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(), bot->IsInWater() ? "yes" : "no");
        if (test.hops >= kMaxHops)
        {
            if (BOnNavIsland(bot, test.pair))
                return drop("island", kIslandWhy);
            return drop("failed", ("stuck again after the last hop" + std::string(noProgress ? " (no progress: moving, no nearer B)" : "") + heightNote).c_str());
        }
        if (!Hop(test, bot))
        {
            if (BOnNavIsland(bot, test.pair))
                return drop("island", kIslandWhy);
            return drop("failed", "stuck, and no place to hop to");
        }
        // Progress counts afresh from where the hop put it.
        test.clocks.Restart(bot->GetPositionX(), bot->GetPositionY(), now);
        test.planClocks.Hopped(bot->GetPositionX(), bot->GetPositionY(), now);
        test.oldMark.closed = Stops().plan;
    }

    // The finer trail lines near a walk's start and goal (AiPlayerbot.TravelWalkTestNearTrailMs), looked at every
    // world update; UpdateTest looks once a second only. Log only.
    void NearTrail(Run& run)
    {
        if (!Trace().nearMs)
            return;
        uint32 const now = WorldTimer::getMSTime();
        for (Test& test : run.tests)
        {
            if (test.stage != Stage::Walking || test.hopLanding || now - test.trailMs < Trace().nearMs)
                continue;
            ::Player* const bot = sObjectAccessor.FindPlayer(test.bot);
            if (!bot || !bot->IsInWorld() || bot->IsBeingTeleported() || bot->GetMapId() != test.pair.mapId)
                continue;
            float const sx = bot->GetPositionX() - test.startX, sy = bot->GetPositionY() - test.startY;
            float const gx = bot->GetPositionX() - test.pair.bx, gy = bot->GetPositionY() - test.pair.by;
            if (WalkTestTrail::NearLineDue(Trace(), now - test.trailMs, std::sqrt(sx * sx + sy * sy), std::sqrt(gx * gx + gy * gy)))
                Trail(test, bot, bot->IsMoving() ? "moving" : "still", now, true);
        }
    }

    void StopRun(Run& run, char const* why)
    {
        uint32 const cutOff = static_cast<uint32>(run.tests.size());
        uint32 const neverStarted = WalksWaiting(run);
        for (Test const& test : run.tests)
            if (test.fromPaper)
                Owe(test); // a few in each update (ReturnOwed): each one costs a search for a paper spot
            else
                GiveBack(test);
        run.tests.clear();
        if (run.quiet.on)
        {
            TestAnchor::Sleep(false);
            uint32 const now = WorldTimer::getMSTime();
            AfterRun() = { true, !Owed().empty(), run.botsAtOnce, now, now, run.quietCounts };
            QuietLine("end", run.botsAtOnce, run.quietCounts, run.tests, neverStarted);
        }
        if (TrailFile().is_open())
            TrailFile().close();
        sLog.outString("TRAVELWALKTEST %s: %u arrived, %u arrived with hops, %u failed, %u on an island; %u tests were cut off", why,
            run.total.clean, run.total.hopped, run.total.failed, run.total.island, cutOff);
        run = Run();
    }

    bool LoadPairs(std::string const& fileName, std::string const& zoneWanted, Run& run, std::string& error)
    {
        std::ifstream in(fileName);
        if (!in)
        {
            error = "cannot open the file";
            return false;
        }
        std::string line;
        if (!std::getline(in, line))
        {
            error = "the file is empty";
            return false;
        }
        std::vector<std::string> names;
        {
            std::stringstream head(line);
            std::string name;
            while (std::getline(head, name, '\t'))
                names.push_back(Lower(Trim(name)));
        }
        auto column = [&](char const* name) -> int
        {
            auto const it = std::find(names.begin(), names.end(), name);
            return it == names.end() ? -1 : static_cast<int>(it - names.begin());
        };
        int const cMap = column("map"), cZone = column("zone"), cAx = column("ax"), cAy = column("ay"), cAz = column("az"),
            cBx = column("bx"), cBy = column("by"), cBz = column("bz"), cLabel = column("label"), cGroup = column("group");
        if (cMap < 0 || cZone < 0 || cAx < 0 || cAy < 0 || cAz < 0 || cBx < 0 || cBy < 0 || cBz < 0)
        {
            error = "the first line must name the columns map, zone, ax, ay, az, bx, by, bz (and label)";
            return false;
        }
        uint32 bad = 0, kept = 0;
        while (std::getline(in, line))
        {
            if (Trim(line).empty())
                continue;
            std::vector<std::string> cells;
            std::stringstream row(line);
            std::string cell;
            while (std::getline(row, cell, '\t'))
                cells.push_back(Trim(cell));
            int const needed = std::max({ cMap, cZone, cAx, cAy, cAz, cBx, cBy, cBz });
            if (static_cast<int>(cells.size()) <= needed)
            {
                ++bad;
                continue;
            }
            Pair pair;
            try
            {
                pair.mapId = static_cast<uint32>(std::stoul(cells[cMap]));
                pair.ax = std::stof(cells[cAx]);
                pair.ay = std::stof(cells[cAy]);
                pair.az = std::stof(cells[cAz]);
                pair.bx = std::stof(cells[cBx]);
                pair.by = std::stof(cells[cBy]);
                pair.bz = std::stof(cells[cBz]);
            }
            catch (std::exception const&)
            {
                ++bad;
                continue;
            }
            pair.zone = cells[cZone];
            pair.label = cLabel >= 0 && cLabel < static_cast<int>(cells.size()) ? cells[cLabel] : "";
            if (pair.mapId > 1) // the two continents only
            {
                ++bad;
                continue;
            }
            // A zone asked for by name brings its "<zone> edges" rows with it (the walks into the
            // neighbouring zones), which start after it when the file lists them after it: once all
            // of its own rows have started, beside its last walks (one queue over the zones).
            if (!zoneWanted.empty() && Lower(pair.zone) != zoneWanted && Lower(pair.zone) != zoneWanted + " edges")
                continue;
            if (!run.waiting.count(pair.zone))
                run.zones.push_back(pair.zone);
            pair.group = cGroup >= 0 && cGroup < static_cast<int>(cells.size()) ? cells[cGroup] : "";
            std::deque<std::deque<Pair>>& chains = run.waiting[pair.zone];
            bool joined = false;
            if (!pair.group.empty())
                for (std::deque<Pair>& chain : chains)
                    if (chain.front().group == pair.group)
                    {
                        chain.push_back(pair);
                        joined = true;
                        break;
                    }
            if (!joined)
                chains.push_back(std::deque<Pair>(1, pair));
            ++kept;
        }
        if (!kept)
        {
            error = zoneWanted.empty() ? "no usable rows" : "no rows for that zone";
            return false;
        }
        sLog.outString("TRAVELWALKTEST read %u pairs in %u zones from %s (%u lines left out)", kept, static_cast<uint32>(run.zones.size()), fileName.c_str(), bad);
        return true;
    }

    // As many waiting walks as there are places and bots for; in a quiet world also as many as may be woken in one update.
    // newLook: the look of each second. Between two looks nobody is looked for again where the last one found none.
    void StartWaiting(Run& run, uint32 now, bool newLook)
    {
        run.wakes.NewTick();
        if (newLook)
            run.empties = {};
        // One queue over the zones, in file order: when a zone has nothing left to start, the next
        // zone's rows start beside its last walks (2026-12-15: each zone used to wait for its slowest
        // walk, and a 19-walk edges zone then ran on its own). Each zone is still reported done, in
        // file order, once none of its rows is waiting or walking.
        for (size_t z = run.zoneIndex; z < run.zones.size() && run.tests.size() < run.botsAtOnce; ++z)
        {
            std::string const& zone = run.zones[z];
            std::deque<std::deque<Pair>>& waiting = run.waiting[zone];
            bool noBot = false;
            // perzone=N: at most N walks of one zone at once, so a big run spreads its bots over
            // more zones instead of filling the first zones of the file (the 1000-bot load test).
            uint32 zoneWalking = 0;
            if (run.perZone)
                for (Test const& test : run.tests)
                    if (test.pair.zone == zone)
                        ++zoneWalking;
            while (!waiting.empty() && run.tests.size() < run.botsAtOnce && (!run.perZone || zoneWalking < run.perZone))
            {
                if (!StartTest(run, waiting.front()))
                {
                    if (!run.wakes.Wanted() && now - run.noBotLoggedMs > 30000)
                    {
                        run.noBotLoggedMs = now;
                        sLog.outString("TRAVELWALKTEST zone=[%s]: no free pool bot to borrow just now%s (%u tests walking, %u pairs waiting)", zone.c_str(),
                            run.quiet.on ? ", nor a parked one that can be woken" : "",
                            static_cast<uint32>(run.tests.size()), static_cast<uint32>(waiting.size()));
                    }
                    noBot = true;
                    break;
                }
                waiting.pop_front();
                ++zoneWalking;
            }
            if (noBot)
                break;
        }
    }
} // namespace

void UpdateWalkTest(uint32_t diff)
{
    Run& run = TheRun();
    if (!Owed().empty() || (AfterRun().on && !run.active))
    {
        static uint32 s_sinceMs = 0; // T4: world-thread
        s_sinceMs += diff;
        bool const look = s_sinceMs >= kCheckEveryMs;
        if (look)
            s_sinceMs = 0;
        ReturnOwed(look, WorldTimer::getMSTime());
        if (look && !run.active)
            LookAfterRun(WorldTimer::getMSTime());
    }
    if (!run.active)
        return;
    NearTrail(run);
    run.sinceCheckMs += diff;
    if (run.sinceCheckMs < kCheckEveryMs)
    {
        if (run.wakes.Wanted()) // quiet world: walks wait only for this update's wakes
            StartWaiting(run, WorldTimer::getMSTime(), false);
        return;
    }
    run.sinceCheckMs = 0;
    uint32 const now = WorldTimer::getMSTime();

    if (!run.tests.empty())
        run.lastWalkMs = now;
    for (size_t i = run.tests.size(); i-- > 0;)
        UpdateTest(run, i, now);
    if (TrailFile().is_open())
        TrailFile().flush();

    StartWaiting(run, now, true);
    if (run.quiet.on)
    {
        if (WorldTimer::getMSTimeDiff(run.quietLineMs, now) >= WalkTestQuiet::kMinuteMs)
        {
            run.quietLineMs = now;
            run.notWoken.clear(); // the player who stood there may have moved on
            QuietLine("minute", run.botsAtOnce, run.quietCounts, run.tests, WalksWaiting(run));
        }
        if (WalkTestQuiet::NobodyWalks(static_cast<uint32>(run.tests.size()), run.lastWalkMs, now))
            // Or the crowd would stay parked for good.
            return StopRun(run, ("ended early, no bot to borrow for ten minutes, " + std::to_string(WalksWaiting(run)) + " walks never started").c_str());
    }
    while (run.zoneIndex < run.zones.size())
    {
        std::string const& zone = run.zones[run.zoneIndex];
        if (!run.waiting[zone].empty())
            return;
        for (Test const& test : run.tests)
            if (test.pair.zone == zone)
                return;
        ZoneTally const& tally = run.tallies[zone];
        sLog.outString("TRAVELWALKTEST zone=[%s] done: %u arrived, %u arrived with hops, %u failed, %u on an island", zone.c_str(),
            tally.clean, tally.hopped, tally.failed, tally.island);
        ++run.zoneIndex;
    }
    StopRun(run, "all zones done");
}

bool HandleWalkTest(ChatHandler* handler, char const* args)
{
    // The server console or a remote GM console, or a game master in the game.
    if (!IsGmCliHandler(handler))
    {
        WorldSession* session = handler ? handler->GetSession() : nullptr;
        if (!session || session->GetSecurity() < SEC_GAMEMASTER)
        {
            handler->PSendSysMessage("The walk test is for game masters and the server console.");
            return true;
        }
    }
    std::stringstream words(Trim(args ? args : ""));
    std::string sub;
    words >> sub;
    sub = Lower(sub);
    Run& run = TheRun();
    if (sub == "status")
    {
        if (!run.active)
            handler->PSendSysMessage("Walk test: not running.");
        if (!Owed().empty())
            handler->PSendSysMessage("Walk test: %u borrowed bots still to be given back.", static_cast<uint32>(Owed().size()));
        if (run.active)
        {
            size_t waitingAll = 0;
            for (auto const& [zone, chains] : run.waiting)
                waitingAll += chains.size();
            handler->PSendSysMessage("Walk test: first unfinished zone %u of %u [%s], %u walking, %u waiting in all zones; so far %u arrived, %u with hops, %u failed, %u on an island.",
                static_cast<uint32>(run.zoneIndex + 1), static_cast<uint32>(run.zones.size()), run.zones[run.zoneIndex].c_str(),
                static_cast<uint32>(run.tests.size()), static_cast<uint32>(waitingAll),
                run.total.clean, run.total.hopped, run.total.failed, run.total.island);
        }
        return true;
    }
    if (sub == "speed")
    {
        float factor = 0.0f;
        if (!(words >> factor) || factor < 1.0f || factor > 10.0f)
        {
            handler->PSendSysMessage("Usage: bot walktest speed <1 to 10>   (now %.1f; 1 = normal speed)", WalkSpeed());
            return true;
        }
        WalkSpeed() = factor;
        sLog.outString("TRAVELWALKTEST speed factor %.1f (time allowed and the no-progress window divided by it)", factor);
        handler->PSendSysMessage("Walk test bots run at %.1f times their speed from their next look; time limits are divided by it.", factor);
        return true;
    }
    if (sub == "stop")
    {
        if (!run.active)
            handler->PSendSysMessage("Walk test: not running.");
        else
        {
            StopRun(run, "stopped by command");
            if (Owed().empty())
                handler->PSendSysMessage("Walk test stopped; the borrowed bots were put back.");
            else
                handler->PSendSysMessage("Walk test stopped; the borrowed bots were put back, %u of them in the next moments (bot walktest status).",
                    static_cast<uint32>(Owed().size()));
        }
        return true;
    }
    if (sub == "start")
    {
        if (run.active)
        {
            handler->PSendSysMessage("Walk test: already running. Use: bot walktest stop");
            return true;
        }
        uint32 bots = 0, perZone = 0;
        bool badPerZone = false, badStop = false, stopLimit = false;
        WalkTestStop::Settings stops;
        std::string fileName, zone, word;
        words >> bots >> fileName;
        while (words >> word)
        {
            if (Lower(word).compare(0, 8, "perzone=") == 0)
            {
                std::string const value = word.substr(8);
                bool const bad = value.empty() || value.find_first_not_of("0123456789") != std::string::npos || value.size() > 5;
                perZone = bad ? 0 : static_cast<uint32>(std::stoul(value));
                badPerZone = badPerZone || bad || perZone == 0;
                continue;
            }
            WalkTestStop::Option const option = WalkTestStop::ReadOption(Lower(word), stops, stopLimit);
            badStop = badStop || option == WalkTestStop::Option::Bad;
            if (option != WalkTestStop::Option::NotMine)
                continue;
            zone += (zone.empty() ? "" : " ") + word;
        }
        badStop = badStop || (stopLimit && !stops.plan); // a limit without the rules it belongs to
        if (!bots || bots > 1500 || fileName.empty() || badPerZone || perZone > bots || badStop)
        {
            handler->PSendSysMessage("Usage: bot walktest start <bots at once, 1 to 1500> <file> [zone name] [perzone=<most walks of one zone at once>] [stoprules=plan [liftextra=<0 to 600 s>] [nonearer=<20 to 600 s>] [restarts=<0 to 20>] [plantimes=<1 to 10>] [mosttime=<2 to 120 min>]]");
            return true;
        }
        Run fresh;
        std::string error;
        if (!LoadPairs(fileName, Lower(zone), fresh, error))
        {
            handler->PSendSysMessage("Walk test: %s (%s).", error.c_str(), fileName.c_str());
            return true;
        }
        fresh.active = true;
        fresh.botsAtOnce = bots;
        fresh.perZone = perZone;
        run = fresh;
        Stops() = stops;
        ReadTrace();
        run.quiet = ReadQuiet();
        run.lastWalkMs = run.quietLineMs = WorldTimer::getMSTime();
        AfterRun().on = false; // its lines are about the run before, whatever this one is
        if (run.quiet.on)
        {
            QuietLine("start", run.botsAtOnce, run.quietCounts, run.tests, WalksWaiting(run));
            TestAnchor::Sleep(true);
            if (!BotManager::Instance().FarParkOn(WorldTimer::getMSTime()))
            {
                char const* const warning = "quiet world: no crowd parks and no parked bot can be lent now: LivingWorld and LivingFarLod are not both on, or the server has just started";
                sLog.outString("TRAVELWALKTEST run %s", warning);
                handler->PSendSysMessage("Walk test: %s.", warning);
            }
        }
        OpenTrail();
        OpenGapFile();
        sLog.outString("TRAVELWALKTEST run speed factor %.1f", WalkSpeed());
        sLog.outString("TRAVELWALKTEST run: up to %u bots at once, %s", bots,
            perZone ? ("at most " + std::to_string(perZone) + " per zone").c_str() : "no cap per zone");
        if (stops.plan)
            sLog.outString("TRAVELWALKTEST run stop rules: plan; a lift's round trip and %u s, no nearer for %u s, %u longer plans, %u times the longest plan, at most %u min",
                stops.liftExtraMs / 1000, stops.noNearerMs / 1000, stops.restarts, stops.planTimes, stops.mostMs / 60000);
        handler->PSendSysMessage("Walk test started: %u zones, up to %u bots at once%s. Results are TRAVELWALKTEST lines in the server log.",
            static_cast<uint32>(run.zones.size()), bots,
            perZone ? (", at most " + std::to_string(perZone) + " per zone").c_str() : "");
        return true;
    }
    handler->PSendSysMessage("Usage: bot walktest start <bots at once> <file> [zone name] | status | stop | speed <1 to 10>");
    return true;
}

} // namespace BotCommands
} // namespace TortoiseBots
