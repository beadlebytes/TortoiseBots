#include "TravelRoads.h"

#include <cstdio>
#include <fstream>
#include <memory>
#include <mutex>
#include <sstream>
#include <unordered_map>
#include "TravelNode.h"
#include "PlayerbotAI.h"
#include "ObjectMgr.h"
#include "Maps/NavMeshSwap.h"
#include "host/ModuleLog.h"
#include "playerbot/policy/travel/RoadNetworkPolicy.h"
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
    constexpr std::size_t kMaxFailedTrips = 4096;

    struct Walk
    {
        std::vector<WorldPosition> points; // empty = none was found
        float yards = 0.0f;
        uint64 closedUntilUs = 0;          // 0 = open
    };

    // One loaded file. The network never changes after Load; what was learned about it is under the mutex. A plan keeps its
    // table alive, so a new file never pulls one away under it.
    struct Table
    {
        std::string text;
        Roads::Network net;

        std::mutex mutex; // T4: locked. Guards all below; never held while the walking map is asked.
        std::unordered_map<uint32, Walk> walks;         // by way (RoadNetworkPolicy.h)
        std::unordered_map<std::string, uint64> failed; // trip -> until when it goes without roads
        uint32 swapsSeen = 0;

        // Under the mutex. After "mmaps reload" nothing that was learned holds.
        void DropOldMap(uint32 swaps)
        {
            if (swapsSeen == swaps)
                return;
            swapsSeen = swaps;
            walks.clear();
            failed.clear();
        }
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

    float LengthOf(std::vector<WorldPosition> const& path)
    {
        float yards = 0.0f;
        for (std::size_t i = 1; i < path.size(); ++i)
            yards += path[i - 1].distance(path[i]);
        return yards;
    }

    // Adds more to path, no step longer than Roads::kStepYd and no point twice.
    void Append(std::vector<WorldPosition>& path, std::vector<WorldPosition> const& more)
    {
        for (WorldPosition const& p : more)
        {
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

    // Trips from about the same place (50 yd) to the same goal (5 yd) of the same side share a failure.
    std::string TripKey(WorldPosition const& start, WorldPosition const& goal, bool alliance)
    {
        auto const square = [](float v, float size) { return static_cast<int>(std::floor(v / size)); };
        char key[96];
        std::snprintf(key, sizeof(key), "%u %d %d %d %d %d %d", start.GetMapId(), square(start.getX(), 50.0f), square(start.getY(), 50.0f),
            square(goal.getX(), 5.0f), square(goal.getY(), 5.0f), square(goal.getZ(), 5.0f), alliance ? 1 : 0);
        return key;
    }

    struct Planned
    {
        Roads::Way way;
        float offRoadYd = 0.0f, roadYd = 0.0f;
        uint32 newWalks = 0;
    };

    Roads::End MakePlan(Table& table, WorldPosition const& start, WorldPosition const& goal, Unit* unit, TravelPlanSnapshot const& snap,
        uint64 startUs, std::vector<WorldPosition>& path, Planned& out)
    {
        using Roads::End;
        Roads::Settings const& live = Roads::Live();
        uint32 const planMs = live.planMs.load(std::memory_order_relaxed);
        uint64 const retryUs = static_cast<uint64>(live.retrySec.load(std::memory_order_relaxed)) * 1000000;
        uint64 const stopUs = planMs ? startUs + static_cast<uint64>(planMs) * 1000 : 0;
        uint32 const swaps = MMAP::NavMeshSwap::Instance().Count();
        // Between two walks: must the plan stop here?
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
        ask.danger = [&snap](Roads::Levels const& levels)
        {
            return GetCreatureLevelRouteModifier(snap.level, snap.isAlliance, levels.both, levels.allianceSide, levels.hordeSide);
        };
        std::vector<bool> closed(table.net.stretches.size() * 2, false);
        {
            std::lock_guard<std::mutex> lock(table.mutex);
            table.DropOldMap(swaps);
            for (auto const& walk : table.walks)
                closed[walk.first] = walk.second.closedUntilUs > startUs;
        }
        ask.closedWay = [&closed](uint32 way) { return static_cast<bool>(closed[way]); };

        End why = End::Stretch;
        for (uint32 attempt = 0; attempt < Roads::kTries; ++attempt)
        {
            Roads::Choice const choice = Roads::Choose(table.net, ask, out.way);
            if (choice != Roads::Choice::Road)
                return attempt ? why : choice == Roads::Choice::NoRoad ? End::NoRoad : End::Cheaper;

            // Along the road first: those walks are kept for every bot, so a plan that runs out of time was not for nothing.
            std::vector<WorldPosition> road;
            float roadYd = 0.0f;
            bool failed = false;
            for (uint32 const way : out.way.ways)
            {
                Walk walk;
                {
                    std::lock_guard<std::mutex> lock(table.mutex);
                    auto const found = table.walks.find(way);
                    if (table.swapsSeen == swaps && found != table.walks.end() && !found->second.points.empty())
                        walk = found->second;
                }
                if (walk.points.empty())
                {
                    if (timeUp(why))
                        return why;
                    WorldPosition const from = placeOf(table.net.From(way)), to = placeOf(table.net.To(way));
                    walk.points = to.GetPathFromPath({ from }, unit, kStretchLegs);
                    walk.yards = LengthOf(walk.points);
                    if (!to.IsPathTo(walk.points, kStretchReachYd, kStretchReachZ) ||
                        !Roads::StretchFits(table.net.stretches[way / 2].yards, walk.yards))
                    {
                        walk.points.clear();
                        walk.closedUntilUs = turndeadline::NowUs() + retryUs;
                    }
                    ++out.newWalks;
                    // A swimmer's walk can start at the surface (LiftSeaFloorRoute): its own, not for the next bot.
                    if (!snap.inWater)
                    {
                        std::lock_guard<std::mutex> lock(table.mutex);
                        if (table.swapsSeen == swaps)
                            table.walks[way] = walk;
                    }
                    if (walk.points.empty())
                    {
                        Roads::Counters().closed.fetch_add(1, std::memory_order_relaxed);
                        closed[way] = true;
                        why = End::Stretch;
                        failed = true;
                        break;
                    }
                }
                roadYd += walk.yards;
                Append(road, walk.points);
            }
            if (failed)
                continue;

            if (timeUp(why))
                return why;
            WorldPosition const on = placeOf(out.way.on), off = placeOf(out.way.off);
            std::vector<WorldPosition> const legOn = on.GetPathFromPath({ start }, unit, kWalkLegs);
            float const onYd = LengthOf(legOn);
            if (!on.IsPathTo(legOn, kStretchReachYd, kStretchReachZ) || !Roads::LegFits(start.distance(on), onYd))
            {
                ask.closedOn.push_back(table.net.points[out.way.on]);
                why = End::LegOn;
                continue;
            }

            if (timeUp(why))
                return why;
            std::vector<WorldPosition> const legOff = goal.GetPathFromPath({ off }, unit, kWalkLegs);
            float const offYd = LengthOf(legOff);
            // Within spell distance of the goal, as the direct walk of getFullPathPlan.
            if (!goal.IsPathTo(legOff, sPlayerbotAIConfig.spellDistance) || !Roads::LegFits(off.distance(goal), offYd))
            {
                ask.closedOff.push_back(table.net.points[out.way.off]);
                why = End::LegOff;
                continue;
            }

            path.clear();
            Append(path, legOn);
            Append(path, road);
            Append(path, legOff);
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
        return;
    std::istringstream rows(table->text);
    if (!error.empty() || !Roads::Parse(rows, table->net, error))
    {
        SetTable(nullptr);
        sLog.outError("TortoiseBots: roads: %s: %s, bots walk without roads", fileName.c_str(), error.c_str());
        return;
    }
    ReadLevels(table->net);
    table->swapsSeen = MMAP::NavMeshSwap::Instance().Count();
    TB_LOG_BASIC("TortoiseBots: roads: %u points and %u stretches read from %s", static_cast<uint32>(table->net.points.size()),
        static_cast<uint32>(table->net.stretches.size()), fileName.c_str());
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
    std::vector<WorldPosition>& path)
{
    using Roads::End;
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
    if (snap && snap->ownTrip)
    {
        std::string const trip = TripKey(start, goal, snap->isAlliance);
        bool failedBefore = false;
        {
            std::lock_guard<std::mutex> lock(table->mutex);
            table->DropOldMap(MMAP::NavMeshSwap::Instance().Count());
            auto const found = table->failed.find(trip);
            if (found != table->failed.end())
            {
                failedBefore = found->second > startUs;
                if (!failedBefore)
                    table->failed.erase(found);
            }
        }
        end = failedBefore ? End::FailedBefore : MakePlan(*table, start, goal, unit, *snap, startUs, path, planned);

        // Out of plan time with new stretches learned: the next plan gets further, so it may try again.
        if (end == End::LegOn || end == End::Stretch || end == End::LegOff || (end == End::PlanTime && !planned.newWalks))
        {
            std::lock_guard<std::mutex> lock(table->mutex);
            if (table->failed.size() >= kMaxFailedTrips)
                table->failed.clear();
            table->failed[trip] = turndeadline::NowUs() + static_cast<uint64>(live.retrySec.load(std::memory_order_relaxed)) * 1000000;
        }
    }

    Roads::Stats& stats = Roads::Counters();
    Roads::NoteEnd(stats, end, static_cast<uint32>(turndeadline::NowUs() - startUs));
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
