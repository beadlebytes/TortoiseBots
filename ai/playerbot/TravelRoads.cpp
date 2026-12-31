#include "TravelRoads.h"

#include <cstdio>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <unordered_map>
#include <utility>
#include "TravelNode.h"
#include "PlayerbotAI.h"
#include "ObjectMgr.h"
#include "Maps/NavMeshSwap.h"
#include "host/ModuleLog.h"
#include "runtime/GraphCacheLock.h"
#include "runtime/T5Audit.h"
#include "playerbot/RouteReplayPolicy.h"
#include "playerbot/policy/travel/KeepPartPolicy.h"
#include "playerbot/policy/travel/RoadNetworkPolicy.h"
#include "playerbot/policy/travel/RoadTownsPolicy.h"
#include "playerbot/policy/travel/RoadWalksPolicy.h"
#include "playerbot/policy/travel/TravelRoutePolicy.h"
#include "playerbot/policy/travel/TurnDeadlinePolicy.h"

namespace ai
{
namespace TravelRoads
{
namespace
{
    constexpr float kDangerYd = 50.0f;       // as TravelNodePath::calculateCost
    constexpr float kStretchReachYd = 3.0f;  // a walk ends at a road point within this, and
    constexpr float kStretchReachZ = 5.0f;   // this much higher or lower (the file's heights are the terrain's)
    constexpr uint8 kStretchLegs = 3;        // path searches for a stretch of about 15 yd
    constexpr uint8 kWalkLegs = 40;          // to and from the road, as the direct try of getFullPathPlan

    // What a walk was found under: the walking map, and what the path search does (KeepPartOverNoPath).
    uint32 WalkRuleNow() { return KeepPart::WalkRule(MMAP::NavMeshSwap::Instance().Count()); }

    struct Walk
    {
        std::vector<WorldPosition> points;
        float yards = 0.0f;
    };

    // One loaded file. The network never changes after Load; what was learned about it is under the mutex. A plan keeps its
    // table alive, so a new file never pulls one away under it.
    struct Table
    {
        std::string text;
        Roads::Network net;

        // The town guards that attack one side's bots.
        struct Guards
        {
            std::map<uint32, std::vector<Roads::Point>> posts; // by map, after SortPosts
            std::vector<bool> pieces;                          // by stretch: it comes near one
        };
        Guards guardsAgainstAlliance, guardsAgainstHorde;

        std::mutex mutex; // T4: locked. Guards learned; never held while the walking map is asked.
        Roads::LearnedWalks<Walk> learned;
    };

    std::mutex sTableMutex;         // T4: locked. Guards the pointer only.
    std::shared_ptr<Table> sTable;  // T4: locked (sTableMutex)

    std::shared_ptr<Table> CurrentTable()
    {
        std::lock_guard<std::mutex> lock(sTableMutex);
        return sTable;
    }

    void SetTable(std::shared_ptr<Table> table)
    {
        std::lock_guard<std::mutex> lock(sTableMutex);
        sTable.swap(table);
    }

    // The highest foes within kDangerYd of every road point. One pass over the creatures, with the road points in squares.
    void ReadLevels(Roads::Network& net)
    {
        auto const square = [](float v) { return static_cast<int32>(std::floor(v / kDangerYd)); };
        auto const key = [](uint32 map, int32 x, int32 y)
        {
            return (static_cast<uint64>(map) << 32) | (static_cast<uint64>(static_cast<uint16>(x)) << 16) | static_cast<uint16>(y);
        };
        std::unordered_map<uint64, std::vector<uint32>> squares;
        for (uint32 i = 0; i < net.points.size(); ++i)
            squares[key(net.mapOf[i], square(net.points[i].x), square(net.points[i].y))].push_back(i);

        auto look = [&](CreatureDataPair const& pair) -> bool
        {
            CreatureData const& data = pair.second;
            CreatureInfo const* const info = sObjectMgr.GetCreatureTemplate(data.creature_id[0]);
            // Triggers and creatures nobody can target fight no one (the level 60 cannon triggers of the Darkmoon Faire).
            if (!info || (info->flags_extra & CREATURE_FLAG_EXTRA_INVISIBLE) || (info->unit_flags & UNIT_FLAG_NOT_SELECTABLE))
                return false;
            FactionTemplateEntry const* const faction = sObjectMgr.GetFactionTemplateEntry(info->faction);
            if (!faction)
                return false;
            Roads::Point const place{ data.position.x, data.position.y, data.position.z };
            bool asked = false, aFriend = false, hFriend = false;
            int32 const sx = square(place.x), sy = square(place.y);
            for (int32 x = sx - 1; x <= sx + 1; ++x)
                for (int32 y = sy - 1; y <= sy + 1; ++y)
                {
                    auto const found = squares.find(key(data.position.mapId, x, y));
                    if (found == squares.end())
                        continue;
                    if (!asked)
                    {
                        asked = true;
                        aFriend = PlayerbotAI::friendToAlliance(faction);
                        hFriend = PlayerbotAI::friendToHorde(faction);
                    }
                    if (aFriend && hFriend)
                        return false;
                    for (uint32 const i : found->second)
                    {
                        if (Roads::Yards(net.points[i], place) >= kDangerYd)
                            continue;
                        Roads::Levels& levels = net.levels[i];
                        uint32& level = aFriend ? levels.allianceSide : hFriend ? levels.hordeSide : levels.both;
                        level = std::max<uint32>(level, info->level_max);
                    }
                }
            return false;
        };
        sObjectMgr.DoCreatureData(look);
    }

    // Fills one side's guards. Returns how many pieces of road are closed to it.
    uint32 ReadGuards(Roads::Network const& net, Team side, Table::Guards& guards)
    {
        auto look = [&](CreatureDataPair const& pair) -> bool
        {
            auto const& at = pair.second.position;
            // The one rule for who is a town guard; asked at the place of a spawn, it finds the guard that stands there.
            if (net.pointsOn.count(at.mapId) && WorldPosition(at.mapId, at.x, at.y, at.z).IsNearGuardPostAgainst(side, 0.1f))
                guards.posts[at.mapId].push_back({ at.x, at.y, at.z });
            return false;
        };
        sObjectMgr.DoCreatureData(look);
        for (auto& onMap : guards.posts)
            Roads::SortPosts(onMap.second);
        uint32 count = 0;
        guards.pieces.assign(net.stretches.size(), false);
        for (std::size_t i = 0; i < net.stretches.size(); ++i)
        {
            Roads::Stretch const& piece = net.stretches[i];
            auto const posts = guards.posts.find(net.mapOf[piece.a]);
            if (posts == guards.posts.end() ||
                !Roads::NearPost(posts->second, net.points[piece.a], net.points[piece.b], TRAVEL_ROUTE_SAMPLE_RADIUS_YD))
                continue;
            guards.pieces[i] = true;
            ++count;
        }
        return count;
    }

    float LengthOf(std::vector<WorldPosition> const& path)
    {
        float yards = 0.0f;
        for (std::size_t i = 1; i < path.size(); ++i)
            yards += path[i - 1].distance(path[i]);
        return yards;
    }

    // Adds more to path, no step longer than Roads::kStepYd and no point twice. A walk begins with the place it was asked
    // from. For a point of the file that is the terrain's height, not the walking map's, so only the bot's own place is kept.
    void Append(std::vector<WorldPosition>& path, std::vector<WorldPosition> const& more, bool fromTheBot)
    {
        for (std::size_t k = fromTheBot ? 0 : 1; k < more.size(); ++k)
        {
            WorldPosition const& p = more[k];
            if (path.empty())
            {
                path.push_back(p);
                continue;
            }
            WorldPosition const from = path.back();
            float const yards = from.distance(p);
            if (yards < 0.1f)
                continue;
            uint32 const steps = Roads::StepsFor(yards);
            for (uint32 i = 1; i < steps; ++i)
            {
                float const part = static_cast<float>(i) / steps;
                path.push_back(WorldPosition(p.GetMapId(), from.getX() + (p.getX() - from.getX()) * part,
                    from.getY() + (p.getY() - from.getY()) * part, from.getZ() + (p.getZ() - from.getZ()) * part));
            }
            path.push_back(p);
        }
    }

    // Trips from about the same place (50 yd, 10 yd up or down) to the same goal (5 yd) share a failure, of the same side and
    // both on land or both in water.
    std::string TripKey(WorldPosition const& start, WorldPosition const& goal, TravelPlanSnapshot const& snap)
    {
        auto const square = [](float v, float size) { return static_cast<int>(std::floor(v / size)); };
        char key[96];
        std::snprintf(key, sizeof(key), "%u %d %d %d %d %d %d %d %d", start.GetMapId(), square(start.getX(), 50.0f),
            square(start.getY(), 50.0f), square(start.getZ(), 10.0f), square(goal.getX(), 5.0f), square(goal.getY(), 5.0f),
            square(goal.getZ(), 5.0f), snap.isAlliance ? 1 : 0, snap.inWater ? 1 : 0);
        return key;
    }

    struct Planned
    {
        Roads::Way way;
        float offRoadYd = 0.0f, roadYd = 0.0f;
        uint32 learned = 0;      // walks kept for the next plan
        bool walkedLegs = false; // the walks to and from the road were asked for
    };

    // A walk is kept for every bot only when this one was on land and every map square was there.
    bool MayKeep(TravelPlanSnapshot const& snap)
    {
        return !snap.inWater && !TortoiseBots::T5::TurnSkippedTile();
    }

    Roads::End MakePlan(Table& table, WorldPosition const& start, WorldPosition const& goal, Unit* unit, TravelPlanSnapshot const& snap,
        uint32 rule, uint64 startUs, TravelPath& path, Planned& out)
    {
        using Roads::End;
        Roads::Settings const& live = Roads::Live();
        // On the think pool no turn waits for the plan, so it may take the time to learn a whole road at once.
        uint32 const planMs = (TortoiseBots::GraphCache::InPool() ? live.poolPlanMs : live.planMs).load(std::memory_order_relaxed);
        uint64 const retryUs = static_cast<uint64>(live.retrySec.load(std::memory_order_relaxed)) * 1000000;
        uint64 const stopUs = planMs ? startUs + static_cast<uint64>(planMs) * 1000 : 0;
        // Between two walks: must the plan stop here? A walk that has begun is finished, so a plan can take longer.
        auto const timeUp = [&](End& end)
        {
            if (turndeadline::Over())
                end = End::TurnTime;
            else if (stopUs && turndeadline::NowUs() >= stopUs)
                end = End::PlanTime;
            else
                return false;
            return true;
        };
        auto const placeOf = [&](uint32 point)
        {
            Roads::Point const& p = table.net.points[point];
            return WorldPosition(start.GetMapId(), p.x, p.y, p.z);
        };

        Roads::Ask ask;
        ask.start = { start.getX(), start.getY(), start.getZ() };
        ask.goal = { goal.getX(), goal.getY(), goal.getZ() };
        ask.map = start.GetMapId();
        ask.offRoadCost = live.offRoadCost.load(std::memory_order_relaxed);
        auto const danger = [&snap](Roads::Levels const& levels)
        {
            return GetCreatureLevelRouteModifier(snap.level, snap.isAlliance, levels.both, levels.allianceSide, levels.hordeSide);
        };
        std::vector<bool> closed(table.net.stretches.size() * 2, false);
        {
            std::lock_guard<std::mutex> lock(table.mutex);
            table.learned.MarkClosed(startUs, rule, closed);
        }
        // No road past the guards of an enemy town (RoadTownsPolicy.h).
        Table::Guards const& guards = snap.isAlliance ? table.guardsAgainstAlliance : table.guardsAgainstHorde;
        auto const posts = guards.posts.find(ask.map);
        Roads::EnemyTowns const towns = sPlayerbotAIConfig.avoidHostileTowns && posts != guards.posts.end() ?
            Roads::EnemyTowns(posts->second, ask.start, ask.goal) : Roads::EnemyTowns();
        auto const closedWay = [&](uint32 way)
        {
            return closed[way] || (guards.pieces[way / 2] && towns.ClosedPiece(table.net.points[table.net.From(way)], table.net.points[table.net.To(way)]));
        };
        auto const closedLeg = [&towns](Roads::Point const& road, bool toRoad) { return towns.ClosedLeg(road, toRoad); };
        auto const pastGuards = [&towns](std::vector<WorldPosition> const& walk)
        {
            for (std::size_t i = 1; i < walk.size(); ++i)
                if (towns.ClosedStep({ walk[i - 1].getX(), walk[i - 1].getY(), 0.0f }, { walk[i].getX(), walk[i].getY(), 0.0f }))
                    return true;
            return false;
        };

        float const straightYd = start.distance(goal);
        // The next try can join or leave the road at the same point as this one: the walk there holds.
        std::vector<WorldPosition> legOn, legOff;
        uint32 legOnTo = Roads::kNone, legOffFrom = Roads::kNone; // the road point of each
        float onYd = 0.0f, offYd = 0.0f;
        std::vector<std::shared_ptr<Walk const>> road; // the walks along out.way.ways
        uint32 offFailed = 0;
        End why = End::Stretch;
        for (uint32 attempt = 0; attempt < Roads::kTries; ++attempt)
        {
            Roads::Choice const choice = Roads::Choose(table.net, ask, danger, closedWay, closedLeg, out.way);
            if (choice != Roads::Choice::Road)
                return attempt ? why : choice == Roads::Choice::NoRoad ? End::NoRoad : End::Cheaper;

            // Along the road first: those walks are kept for every bot, so a plan that runs out of time was not for nothing.
            std::vector<uint32> const& ways = out.way.ways;
            road.assign(ways.size(), nullptr);
            {
                std::lock_guard<std::mutex> lock(table.mutex);
                for (std::size_t i = 0; i < ways.size(); ++i)
                    road[i] = table.learned.Find(ways[i], rule);
            }
            float roadYd = 0.0f;
            bool failed = false;
            for (std::size_t i = 0; i < ways.size(); ++i)
            {
                uint32 const way = ways[i];
                if (!road[i]) // another bot's plan may have learned it since
                {
                    std::lock_guard<std::mutex> lock(table.mutex);
                    road[i] = table.learned.Find(way, rule);
                }
                if (!road[i])
                {
                    if (timeUp(why))
                        return why;
                    WorldPosition const from = placeOf(table.net.From(way)), to = placeOf(table.net.To(way));
                    auto walk = std::make_shared<Walk>();
                    walk->points = to.GetPathFromPath({ from }, unit, kStretchLegs);
                    walk->yards = LengthOf(walk->points);
                    if (to.IsPathTo(walk->points, kStretchReachYd, kStretchReachZ) &&
                        Roads::StretchFits(table.net.stretches[way / 2].yards, walk->yards))
                        road[i] = std::move(walk);
                    // A swimmer's walk can start at the surface (LiftSeaFloorRoute): its own, not for the next bot.
                    bool kept = false;
                    if (MayKeep(snap))
                    {
                        uint64 const untilUs = turndeadline::NowUs() + retryUs * Roads::kStretchRetries;
                        std::lock_guard<std::mutex> lock(table.mutex);
                        kept = table.learned.Learn(way, road[i], untilUs, rule, WalkRuleNow());
                    }
                    out.learned += kept ? 1 : 0;
                    if (!road[i])
                    {
                        if (kept)
                            Roads::Counters().closed.fetch_add(1, std::memory_order_relaxed);
                        closed[way] = true;
                        why = End::Stretch;
                        failed = true;
                        break;
                    }
                }
                roadYd += road[i]->yards;
            }
            if (failed)
                continue;

            WorldPosition const on = placeOf(out.way.on), off = placeOf(out.way.off);
            if (legOnTo != out.way.on)
            {
                if (timeUp(why))
                    return why;
                legOn = on.GetPathFromPath({ start }, unit, kWalkLegs);
                legOnTo = out.way.on;
                onYd = LengthOf(legOn);
                out.walkedLegs = true;
            }
            if (!on.IsPathTo(legOn, kStretchReachYd, kStretchReachZ) || !Roads::LegFits(start.distance(on), onYd) || pastGuards(legOn))
            {
                ask.closedOn.push_back(table.net.points[out.way.on]);
                why = End::LegOn;
                continue;
            }

            if (legOffFrom != out.way.off)
            {
                if (timeUp(why))
                    return why;
                legOff = goal.GetPathFromPath({ off }, unit, kWalkLegs);
                legOffFrom = out.way.off;
                offYd = LengthOf(legOff);
            }
            // Within spell distance of the goal, as the direct walk of getFullPathPlan.
            if (!goal.IsPathTo(legOff, sPlayerbotAIConfig.spellDistance) || !Roads::LegFits(off.distance(goal), offYd) ||
                pastGuards(legOff))
            {
                ask.closedOff.push_back(table.net.points[out.way.off]);
                why = End::LegOff;
                if (++offFailed >= Roads::kTriesOff)
                    return why;
                continue;
            }

            // The way was chosen by air. Where the walks to or from the road are long ways round, straight on may be better.
            if (!Roads::StillCheaper(Roads::WalkedCost(out.way, ask.offRoadCost, roadYd, onYd + offYd), straightYd, ask.offRoadCost))
            {
                why = End::Cheaper;
                if (onYd - start.distance(on) > offYd - off.distance(goal))
                    ask.closedOn.push_back(table.net.points[out.way.on]);
                else
                    ask.closedOff.push_back(table.net.points[out.way.off]);
                continue;
            }

            std::size_t most = legOn.size() + legOff.size() + static_cast<std::size_t>((onYd + roadYd + offYd) / Roads::kStepYd);
            for (std::shared_ptr<Walk const> const& stretch : road)
                most += stretch->points.size();
            std::vector<WorldPosition> points;
            points.reserve(most);
            Append(points, legOn, true);
            std::size_t const roadFrom = points.size();
            for (std::shared_ptr<Walk const> const& stretch : road)
                Append(points, stretch->points, false);
            std::size_t const roadTo = points.size();
            Append(points, legOff, false);
            path.clear();
            for (std::size_t i = 0; i < points.size(); ++i)
                path.addPoint(points[i], PathNodeType::NODE_PATH, i >= roadFrom && i < roadTo ? kKeptPointEntry : 0);
            out.roadYd = roadYd;
            out.offRoadYd = onYd + offYd;
            return End::Taken;
        }
        return why;
    }
}

void Load(std::string const& fileName)
{
    std::shared_ptr<Table> const old = CurrentTable();
    if (fileName.empty())
    {
        SetTable(nullptr);
        return; // the settings line says that no road lines are loaded
    }
    std::ifstream file(fileName, std::ios::binary);
    std::ostringstream text;
    std::string error;
    if (file)
        text << file.rdbuf();
    else
        error = "cannot be opened";
    auto table = std::make_shared<Table>();
    table->text = text.str();
    if (error.empty() && old && old->text == table->text)
    {
        std::lock_guard<std::mutex> lock(old->mutex);
        old->learned.ForgetFailures();
        return;
    }
    std::istringstream rows(table->text);
    if (!error.empty() || !Roads::Parse(rows, table->net, error))
    {
        SetTable(nullptr);
        sLog.outError("TortoiseBots: roads: %s: %s, bots walk without roads", fileName.c_str(), error.c_str());
        return;
    }
    ReadLevels(table->net);
    uint32 const closedToAlliance = ReadGuards(table->net, ALLIANCE, table->guardsAgainstAlliance);
    uint32 const closedToHorde = ReadGuards(table->net, HORDE, table->guardsAgainstHorde);
    table->learned.Begin(table->net.stretches.size() * 2, WalkRuleNow());
    TB_LOG_BASIC("TortoiseBots: roads: %u points and %u stretches read from %s; stretches near town guards: %u closed "
        "to Alliance, %u to Horde%s", static_cast<uint32>(table->net.points.size()), static_cast<uint32>(table->net.stretches.size()),
        fileName.c_str(), closedToAlliance, closedToHorde, sPlayerbotAIConfig.avoidHostileTowns ? "" : " (all open: AvoidHostileTowns 0)");
    SetTable(std::move(table));
}

std::size_t PointCount()
{
    std::shared_ptr<Table> const table = CurrentTable();
    return table ? table->net.points.size() : 0;
}

std::string& LastNote()
{
    static thread_local std::string note;
    return note;
}

Answer Plan(WorldPosition const& start, WorldPosition const& goal, Unit* unit, TravelPlanSnapshot const* snap,
    TravelPath& path)
{
    using Roads::End;
    // No snapshot: TravelPlanSnapshot 0, or one of the plans its mode 2 makes the old way to compare.
    if (!snap)
        return Answer::AsBefore;
    LastNote().clear();
    Roads::Settings const& live = Roads::Live();
    if (!live.on.load(std::memory_order_relaxed) || start.GetMapId() != goal.GetMapId())
        return Answer::AsBefore;
    float const straight = start.distance(goal);
    if (!Roads::TripFits(straight, live.minTripYd.load(std::memory_order_relaxed), live.maxTripYd.load(std::memory_order_relaxed)))
        return Answer::AsBefore;
    std::shared_ptr<Table> const table = CurrentTable();
    if (!table)
        return Answer::AsBefore;

    uint64 const startUs = turndeadline::NowUs();
    Planned planned;
    End end = End::NotOwn;
    if (snap->ownTrip && turndeadline::GraceNow() && turndeadline::InYieldScope())
        end = End::GraceTurn; // where it has a limit too, running out sets the goal aside: the plan without roads gets it all
    else if (snap->ownTrip)
    {
        std::string const trip = TripKey(start, goal, *snap);
        bool failedBefore = false;
        uint32 rule = 0;
        {
            std::lock_guard<std::mutex> lock(table->mutex);
            rule = WalkRuleNow(); // under the lock: a plan with an older one must not drop newer walks
            table->learned.UseRule(rule);
            failedBefore = table->learned.TripFailedBefore(trip, startUs);
        }
        end = failedBefore ? End::FailedBefore : MakePlan(*table, start, goal, unit, *snap, rule, startUs, path, planned);

        if (!TortoiseBots::T5::TurnSkippedTile() && Roads::TripFailed(end, planned.learned, planned.walkedLegs, static_cast<uint32>(turndeadline::NowUs() - startUs)))
        {
            std::lock_guard<std::mutex> lock(table->mutex);
            uint64 const untilUs = turndeadline::NowUs() + static_cast<uint64>(live.retrySec.load(std::memory_order_relaxed)) * 1000000;
            table->learned.NoteFailedTrip(trip, untilUs, rule, WalkRuleNow());
        }
    }

    Roads::Stats& stats = Roads::Counters();
    Roads::NoteEnd(stats, end, static_cast<uint32>(turndeadline::NowUs() - startUs), TortoiseBots::GraphCache::InPool());
    LastNote() = std::string("roads: ") + Roads::Name(end);
    if (end == End::TurnTime)
        return Answer::TurnOver;
    if (end != End::Taken)
        return Answer::AsBefore;

    stats.roadYd.fetch_add(static_cast<uint64>(planned.roadYd), std::memory_order_relaxed);
    stats.offRoadYd.fetch_add(static_cast<uint64>(planned.offRoadYd), std::memory_order_relaxed);
    stats.straightYd.fetch_add(static_cast<uint64>(straight), std::memory_order_relaxed);
    stats.gaps.fetch_add(planned.way.gaps, std::memory_order_relaxed);
    char note[160];
    std::snprintf(note, sizeof(note), ", %.0f yd on the road, %.0f yd off it, %.0f yd straight, gaps %u", planned.roadYd,
        planned.offRoadYd, straight, planned.way.gaps);
    LastNote() += note;
    for (uint32 const way : planned.way.ways)
        if (table->net.stretches[way / 2].gap)
        {
            Roads::Point const& a = table->net.points[table->net.From(way)];
            Roads::Point const& b = table->net.points[table->net.To(way)];
            std::snprintf(note, sizeof(note), " (%.0f %.0f > %.0f %.0f)", a.x, a.y, b.x, b.y);
            LastNote() += note;
        }
    return Answer::Taken;
}
}
}
