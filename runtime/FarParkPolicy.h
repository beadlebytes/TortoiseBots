#pragma once
// Flashlight (AiPlayerbot.LivingFarLod 1, planner 2026-12-21, brief FL-b revision 2). The policy, plain C++
// (tools/test_far_park_policy.cpp); BotManager gathers the inputs and acts on the world thread.
// - Park: a free pool bot with no viewer within kParkFromYd leaves the world. It keeps its session and stands on paper
//   at an inn, a flight master or a graveyard that fits it (a far teleport whose ack is held back).
// - Wake: only when a player is short of bots nearby, or something claims the bot. It lands on a hidden spot: a travel
//   node at least LivingHiddenYd from every viewer, with a walking route to a node near the player, and walks in.
// A viewer is a real player or the test anchor (else the anchor's own bots would be parked and woken in a loop).

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <queue>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "BotOverridePolicy.h"
#include "PopulationDirector.h"
#include "TestAnchor.h"

namespace TortoiseBots {
namespace FarPark {

constexpr float kParkFromYd = 600.0f;     // no viewer this near: a free bot may park
constexpr float kMaxSpotYd = 600.0f;      // a hidden spot is no farther than this from the player it is for
constexpr float kMaxRouteYd = 1000.0f;    // ... and its walk in no longer than this
constexpr float kSearchYd = 900.0f;       // the route search stays this near the player
constexpr float kGoalMovedYd = 400.0f;    // a walk to a node farther than this from its player is let go (they moved on)
constexpr uint32_t kParksPerTick = 2;
constexpr uint32_t kWakesPerTick = 1;      // LivingFarWakesPerTick's default
constexpr uint32_t kMaxWakesPerTick = 5;   // ... and its limit: each one is a spot search with sight checks
constexpr uint32_t kClaimTriesPerTick = 2; // claims tried in a tick, landed or not (each miss is a spot search)
constexpr uint32_t kClaimRetryMs = 5 * 1000; // a claim with nowhere hidden to land waits this long for its next try
constexpr uint32_t kParkScanPerTick = 40; // pool bots looked at for a park
constexpr uint32_t kSweepPerTick = 100;   // parked bots looked at for a claim, or a mark left behind
constexpr uint32_t kSettleMs = 30 * 1000; // a parked bot still in the world after this was brought back by someone else
constexpr size_t kSpotChoices = 4;        // the wake picks one of the shortest this many walks (against ganging)
constexpr uint32_t kOrderSetMs = 1000;    // the order bots and the guilds to keep awake are listed again this often
constexpr uint32_t kBounceMs = 5 * 60 * 1000; // parked again this soon after its wake: a bounce
constexpr float kNoViewerYd = 99999.0f;

struct Viewer
{
    uint32_t map = 0;
    float x = 0, y = 0;
    // For the sight check of LivingNearSightYd only.
    float z = 0;
    bool flying = false; // on a taxi or a transport: what it sees changes too fast to check
};

// 2D, so a viewer above or below counts as near (a spot is then refused too often, never too rarely).
inline float NearestViewerYd(std::vector<Viewer> const& viewers, uint32_t map, float x, float y)
{
    float best = kNoViewerYd;
    for (Viewer const& v : viewers)
        if (v.map == map)
            best = std::min(best, Director::Dist2D(v.x, v.y, x, y));
    return best;
}

// The near ring's own fit rule (capitals): DirectorFits refuses every bot in a capital, so a player in a city never got one.
// A capital takes any level of a faction at home there (its guards kill the other one); elsewhere the zone rule holds.
inline Director::DonorCheck NearFit(bool known, bool capital, bool closed, bool enemyHome, Director::DonorCheck zoneRule)
{
    if (!known || !capital)
        return zoneRule;
    if (closed)
        return Director::DonorClosed;
    return enemyHome ? Director::DonorEnemy : Director::DonorOk;
}

// May a bot land in this zone on its way to a player? Never enemy or closed land; the level must fit, unless the
// player is in a capital, which takes any level (Elwynn is the way into Stormwind).
inline bool SpotZoneOk(bool known, bool closed, bool enemyHome, bool levelFits, bool targetCapital)
{
    return known && !closed && !enemyHome && (levelFits || targetCapital);
}

// Does the other side's home land refuse a bot here? Not at a player in a neutral town (Director::NearPlayer::openTown), nor
// at the landing spots round him. A capital stays closed whatever the list says of its districts.
inline bool HomeRefuses(bool enemyHome, bool capital, bool open)
{
    return enemyHome && (capital || !open);
}

// ... and which spots are round him: in his zone, no farther than withinYd (LivingHiddenYd).
inline bool OpenSpot(Director::NearPlayer const& p, uint32_t zone, float x, float y, float withinYd)
{
    return p.openTown && zone == p.zone && Director::Dist2D(x, y, p.x, p.y) <= withinYd;
}

enum class PaperKind : uint8_t
{
    None,
    Inn,
    FlightMaster,
    Graveyard,
};

// The travel nodes are named after what stands there ("Aerie Peak spirithealer").
inline PaperKind PaperKindOf(std::string const& nodeName)
{
    if (nodeName.find("innkeeper") != std::string::npos)
        return PaperKind::Inn;
    if (nodeName.find("flightMaster") != std::string::npos)
        return PaperKind::FlightMaster;
    if (nodeName.find("spirithealer") != std::string::npos)
        return PaperKind::Graveyard;
    return PaperKind::None;
}

// Inns and flight masters belong to a faction, and only a home zone says to which: elsewhere the graveyard, which is safe
// for both.
inline bool PaperSpotOk(PaperKind kind, bool zoneFits, bool ownHomeZone)
{
    return zoneFits && (kind == PaperKind::Graveyard || (kind != PaperKind::None && ownHomeZone));
}

// Whose guard posts close a node (AiPlayerbot.LivingNearGuardYd). Any: nobody's, every node is open.
enum class Side : uint8_t { Alliance, Horde, Any };
inline Side SideOf(bool horde) { return horde ? Side::Horde : Side::Alliance; }

// A walk link into a node.
struct Link
{
    uint32_t node = 0; // where it comes from
    float yd = 0;      // its length
    bool closedA = false, closedH = false; // LivingNearGuardYd: a guard post hostile to the Alliance, to the Horde, is near the way
    Link(uint32_t from, float lengthYd) : node(from), yd(lengthYd) {}
};

// An elite that may reach a landing spot from where it stands or wanders (AiPlayerbot.LivingNearEliteReach).
struct EliteBy
{
    uint32_t level = 0;
    float gapYd = 0;    // from the spot to the nearest place it wanders to; 0: it comes there
    float detectYd = 0; // its creature_template.detection_range
    bool alliance = false, horde = false; // hostile to them
    int bossLevels = -1; // a world boss: this many levels above whoever it looks at (WorldBossLevelDiff). -1: it is none
};

struct Node
{
    uint32_t map = 0;
    float x = 0, y = 0;
    uint32_t zone = 0;
    bool usable = false;                             // no portal, no transport
    std::vector<Link> from;                          // the walk links to this one
    float z = 0;
    uint32_t mobLevelA = 0, mobLevelH = 0;           // CampLevel of the mobs there hostile to the Alliance, to the Horde
    uint8_t extra = 0; // ArrivalSpots::Kind, a landing point only: no goal, no way through. 0: a travel node
    bool closedA = false, closedH = false; // LivingNearGuardYd: a guard post hostile to the Alliance, to the Horde, is near
    std::vector<EliteBy> elites;           // the elites that can reach some bot here; the bot's level decides
};

// No goal, no landing spot and no way through for that side. A Node or a Link.
template <typename Place> bool Closed(Place const& place, Side side)
{
    return side == Side::Alliance ? place.closedA : side == Side::Horde && place.closedH;
}

// AiPlayerbot.LivingNearMaxHeight: is a place at most maxYd above or below another? 0: any height will do.
inline bool HeightOk(float z, float placeZ, float maxYd)
{
    return maxYd <= 0.0f || std::fabs(z - placeZ) <= maxYd;
}

constexpr float kDangerYd = 60.0f;  // a mob this near a node counts for its mob level (LivingNearDangerYd 0)
constexpr size_t kDangerMobs = 3;   // fewer: no mob level

// How far around a node its mobs count: as set, 0 = kDangerYd.
inline float DangerRingYd(int asked) { return asked > 0 ? static_cast<float>(std::min(asked, 500)) : kDangerYd; }
inline bool InDangerRing(Node const& node, float x, float y, float ringYd)
{
    return Director::Dist2D(node.x, node.y, x, y) <= ringYd;
}

// The middle level of the mobs around a node; 0: too few to call it dangerous.
inline uint32_t MobLevel(std::vector<uint32_t> levels)
{
    if (levels.size() < kDangerMobs)
        return 0;
    auto const middle = levels.begin() + levels.size() / 2;
    std::nth_element(levels.begin(), middle, levels.end());
    return *middle;
}

// A mob near a landing spot, with its own level. elite: an elite, a rare elite or a boss; a plain rare is none.
struct CampMob
{
    uint32_t level = 0;
    bool elite = false;
};

// MobLevel with every elite counted eliteLevels higher (AiPlayerbot.LivingNearEliteLevels; 0: as its level says).
inline uint32_t CampLevel(std::vector<CampMob> const& mobs, uint32_t eliteLevels)
{
    std::vector<uint32_t> levels;
    levels.reserve(mobs.size());
    for (CampMob const& mob : mobs)
        levels.push_back(mob.level + (mob.elite ? eliteLevels : 0));
    return MobLevel(std::move(levels));
}

// AiPlayerbot.LivingNearDangerLevels: are the mobs there this many levels above the bot, or more? 0: never asked.
inline bool Dangerous(uint32_t mobLevel, uint32_t botLevel, uint32_t dangerLevels)
{
    return dangerLevels && mobLevel && mobLevel >= botLevel + dangerLevels;
}

constexpr float kEliteHeightYd = 20.0f;  // an elite farther above or below does not come
constexpr uint32_t kMaxAggroLevels = 25; // the core's MAX_LEVEL_DIFF_FOR_AGGRO_RANGE

// From how far a mob attacks a bot of this level, as Creature::GetAttackDistance has it (no auras). rate: Rate.Creature.Aggro.
inline float AggroYd(float detectYd, uint32_t mobLevel, uint32_t botLevel, float rate)
{
    if (rate <= 0.0f || detectYd < 1.0f)
        return 0.0f;
    int const levels = std::max(static_cast<int>(botLevel) - static_cast<int>(mobLevel), -static_cast<int>(kMaxAggroLevels));
    return std::max(detectYd - static_cast<float>(levels), std::min(detectYd, 5.0f)) * rate;
}

// From the nearest place the elite wanders to. A world boss is always a few levels above the bot.
inline float ReachYd(EliteBy const& e, uint32_t botLevel, float rate)
{
    return AggroYd(e.detectYd, e.bossLevels < 0 ? e.level : botLevel + static_cast<uint32_t>(e.bossLevels), botLevel, rate);
}

inline bool Reaches(EliteBy const& e, uint32_t botLevel, float rate)
{
    float const yd = ReachYd(e, botLevel, rate);
    return yd > 0.0f && e.gapYd <= yd; // 0 (Rate.Creature.Aggro 0): it never attacks first, not even at its feet
}

// A mob with a spawn point at x, y, z that wanders up to wanderYd from it: is there a level it attacks at the node?
// by.gapYd is set here.
inline bool EliteMayReach(Node const& node, float x, float y, float z, float wanderYd, float rate, EliteBy& by)
{
    by.gapYd = std::max(0.0f, Director::Dist2D(node.x, node.y, x, y) - std::max(0.0f, wanderYd));
    return std::fabs(node.z - z) <= kEliteHeightYd && Reaches(by, 0, rate); // level 0: the widest reach there is
}

// Which bot lands, and the settings it is judged by. The default lands anywhere.
struct Lander
{
    uint32_t level = 0;
    bool horde = false;
    uint32_t dangerLevels = 0;
    bool eliteReach = false;  // AiPlayerbot.LivingNearEliteReach
    uint32_t eliteLevels = 0; // LivingNearEliteLevels
    float aggroRate = 1.0f;   // the server's Rate.Creature.Aggro
};

// Can an elite too strong for the bot reach it here? Whether LivingNearEliteReach is on or not (elite= in the log).
inline bool EliteReaches(Node const& node, Lander const& who)
{
    return std::any_of(node.elites.begin(), node.elites.end(), [&who](EliteBy const& e)
    {
        return (who.horde ? e.horde : e.alliance) && Dangerous(e.level + who.eliteLevels, who.level, who.dangerLevels) &&
            Reaches(e, who.level, who.aggroRate);
    });
}

// The whole danger question of a landing spot, for the planner of the wakes and for the landing: ask nothing else.
inline bool TooDangerous(Node const& node, Lander const& who)
{
    return Dangerous(who.horde ? node.mobLevelH : node.mobLevelA, who.level, who.dangerLevels) ||
        (who.eliteReach && EliteReaches(node, who));
}

struct Spot
{
    uint32_t node = 0, goal = 0; // land here, walk there
    float routeYd = 0;
    float viewerYd = 0;
};

// The goals of a walk in: up to 3 usable nodes inside the radius, nearest first. None in reach is none (a farther one
// would leave the bot outside the ring it was woken for). With maxHeightYd, only nodes about as high as the player (z).
// side: only nodes open to it.
inline std::vector<uint32_t> Goals(std::vector<Node> const& nodes, uint32_t map, float x, float y, float radiusYd,
    float z = 0, float maxHeightYd = 0, Side side = Side::Any)
{
    std::vector<std::pair<float, float>> xy;
    std::vector<uint32_t> index;
    for (uint32_t i = 0; i < nodes.size(); ++i)
        if (nodes[i].usable && !nodes[i].extra && nodes[i].map == map && Director::Dist2D(nodes[i].x, nodes[i].y, x, y) <= radiusYd &&
            HeightOk(z, nodes[i].z, maxHeightYd) && !Closed(nodes[i], side))
        {
            xy.emplace_back(nodes[i].x, nodes[i].y);
            index.push_back(i);
        }
    std::vector<uint32_t> goals;
    for (size_t const i : Director::NearNodes(xy, x, y, radiusYd, false))
        goals.push_back(index[i]);
    return goals;
}

// How far out HiddenSpots looks. The default is every town's; EmptyTown.h has wider ones.
struct SpotLimits
{
    float spotYd = kMaxSpotYd, routeYd = kMaxRouteYd, searchYd = kSearchYd;
};

// Every spot a bot could walk in from (at least hiddenYd from every viewer), shortest walk first: the walk links followed
// backwards from the goals. maxHeightYd holds for the spot only: the way there may climb.
// extras: the points of AiPlayerbot.LivingSpotExtra too. side: no spot at, and no way through, a node or a link closed to it.
inline std::vector<Spot> HiddenSpots(std::vector<Node> const& nodes, std::vector<uint32_t> const& goals,
    std::vector<Viewer> const& viewers, uint32_t map, float x, float y, float hiddenYd, float z = 0, float maxHeightYd = 0, bool extras = false,
    SpotLimits const& limits = {}, Side side = Side::Any)
{
    std::vector<Spot> spots;
    std::vector<float> best(nodes.size(), -1.0f);
    std::vector<uint32_t> goalOf(nodes.size(), 0);
    using Step = std::pair<float, uint32_t>;
    std::priority_queue<Step, std::vector<Step>, std::greater<Step>> open;
    for (uint32_t const goal : goals)
    {
        if (Closed(nodes[goal], side))
            continue;
        best[goal] = 0.0f;
        goalOf[goal] = goal;
        open.emplace(0.0f, goal);
    }
    while (!open.empty())
    {
        auto const [route, i] = open.top();
        open.pop();
        if (route > best[i])
            continue; // a shorter way was found since
        Node const& n = nodes[i];
        float const viewerYd = NearestViewerYd(viewers, map, n.x, n.y);
        if (viewerYd >= hiddenYd && Director::Dist2D(n.x, n.y, x, y) <= limits.spotYd && HeightOk(z, n.z, maxHeightYd))
            spots.push_back({i, goalOf[i], route, viewerYd});
        for (auto const& link : n.from)
        {
            if (link.node >= nodes.size() || Closed(link, side))
                continue;
            Node const& m = nodes[link.node];
            float const next = route + link.yd;
            if (!m.usable || (m.extra && !extras) || Closed(m, side) || m.map != map || next > limits.routeYd || Director::Dist2D(m.x, m.y, x, y) > limits.searchYd ||
                (best[link.node] >= 0.0f && best[link.node] <= next))
                continue;
            best[link.node] = next;
            goalOf[link.node] = goalOf[i];
            open.emplace(next, link.node);
        }
    }
    return spots; // popped in route order
}

// Those between minYd and maxYd from a place.
inline std::vector<Spot> SpotsInRing(std::vector<Spot> spots, std::vector<Node> const& nodes, float x, float y, float minYd, float maxYd)
{
    auto const outside = [&](Spot const& s)
    {
        float const yd = Director::Dist2D(nodes[s.node].x, nodes[s.node].y, x, y);
        return yd < minYd || yd > maxYd;
    };
    spots.erase(std::remove_if(spots.begin(), spots.end(), outside), spots.end());
    return spots;
}

// What the wake plan finds at one place for the bots of one side.
struct SideView
{
    std::vector<uint32_t> goals;
    std::vector<Spot> spots; // the normal ones: LivingHiddenYd from every viewer
    bool guarded = false;    // guards alone leave it without a goal, or with a goal but without a normal spot
};
inline SideView ViewFor(std::vector<Node> const& nodes, std::vector<Viewer> const& viewers, uint32_t map, float x, float y,
    float z, float ringYd, float hiddenYd, float maxHeightYd, Side side)
{
    auto const goalsOf = [&](Side who) { return Goals(nodes, map, x, y, ringYd, z, maxHeightYd, who); };
    auto const spotsOf = [&](std::vector<uint32_t> const& goals, Side who)
        { return HiddenSpots(nodes, goals, viewers, map, x, y, hiddenYd, z, maxHeightYd, false, {}, who); };
    SideView view;
    view.goals = goalsOf(side);
    view.spots = spotsOf(view.goals, side);
    if (side != Side::Any && view.spots.empty())
    {
        std::vector<uint32_t> const all = goalsOf(Side::Any);
        view.guarded = view.goals.empty() ? !all.empty() : !spotsOf(all, Side::Any).empty();
    }
    return view;
}

// Has the player moved on from the node a bot is walking to? The trip then no longer counts as on its way to them, so the
// place they are at now can get bots. Never nearer than twice the ring: a goal may lie anywhere inside it.
inline bool PlayerMoved(bool on, Viewer const& goal, Viewer const& player, float ringYd)
{
    return on && (goal.map != player.map ||
        Director::Dist2D(goal.x, goal.y, player.x, player.y) > std::max(kGoalMovedYd, 2.0f * ringYd));
}

// A walk to a player that did not end there: does it count against the bot and its landing spot? Not when the player left
// (playerThere, nearLost: gone, or on another map than the bot) or moved on, as a test anchor does on its hop.
inline bool WalkCountsAsFailed(bool toPlayer, bool playerThere, bool nearLost, bool playerMoved)
{
    return toPlayer && playerThere && !nearLost && !playerMoved;
}

// AiPlayerbot.LivingNearSpotRecord: how the last landings at each spot ended, so that bots stop landing where the walk in
// keeps failing. Memory only, by node index (a name stands for up to 200 nodes). World thread only: the director notes
// each landing once and picks from it.
class SpotRecord
{
public:
    static constexpr uint32_t kLandings = 10;           // the last ones of a spot that count
    static constexpr uint32_t kCloseAt = 3;             // that many of them failed: closed
    static constexpr uint32_t kCloseMs = 60 * 60 * 1000;
    static constexpr uint32_t kSlowSec = 120;           // the middle walk of a slow spot takes longer
    static constexpr size_t kSlowWalks = 5;             // fewer walks: not called slow
    static constexpr uint32_t kDeathMs = 2 * 60 * 1000; // a death this soon after the landing is the spot's

    // A walk that ended because the player left, or a bot that went offline, says nothing of the spot: it is not noted.
    enum class End : uint8_t { Arrived, Died, Lost, Expired };
    enum class State : uint8_t { Open, Slow, Closed };

    // walkSec: Arrived only. True: this landing closed the spot. While it is closed its landings count, but do not
    // close it for longer.
    bool Note(uint32_t node, End end, uint32_t walkSec, uint32_t nowMs)
    {
        Entry& e = m_spots[node];
        e.last.push_back({end, walkSec});
        if (e.last.size() > kLandings)
            e.last.pop_front();
        // On trial (open again, its old failures still among the last ones) one more is enough.
        if (e.closed || end == End::Arrived || Failures(e) < kCloseAt)
            return false;
        e.closed = true;
        e.closedMs = nowMs;
        return true;
    }

    // The spots whose time is up; they are open again.
    std::vector<uint32_t> Reopen(uint32_t nowMs)
    {
        std::vector<uint32_t> opened;
        for (auto& [node, e] : m_spots)
            if (e.closed && nowMs - e.closedMs >= kCloseMs)
            {
                e.closed = false;
                opened.push_back(node);
            }
        return opened;
    }

    State StateOf(uint32_t node) const
    {
        auto const it = m_spots.find(node);
        if (it == m_spots.end())
            return State::Open;
        return it->second.closed ? State::Closed : MiddleWalkSec(it->second) > kSlowSec ? State::Slow : State::Open;
    }
    uint32_t Failures(uint32_t node) const
    {
        auto const it = m_spots.find(node);
        return it == m_spots.end() ? 0 : Failures(it->second);
    }
    // "died=1 lost=0 expired=2 of=7 walkSec=54" (the middle walk, "-": fewer than kSlowWalks arrived)
    std::string Text(uint32_t node) const
    {
        auto const it = m_spots.find(node);
        Entry const e = it == m_spots.end() ? Entry{} : it->second;
        auto const count = [&e](End end) { return std::to_string(std::count_if(e.last.begin(), e.last.end(),
            [end](Landing const& l) { return l.end == end; })); };
        uint32_t const walk = MiddleWalkSec(e);
        return "died=" + count(End::Died) + " lost=" + count(End::Lost) + " expired=" + count(End::Expired) + " of=" +
            std::to_string(e.last.size()) + " walkSec=" + (walk ? std::to_string(walk) : "-");
    }
    void Clear() { m_spots.clear(); }

private:
    struct Landing
    {
        End end = End::Arrived;
        uint32_t walkSec = 0;
    };
    struct Entry
    {
        std::deque<Landing> last;
        bool closed = false;
        uint32_t closedMs = 0;
    };
    static uint32_t Failures(Entry const& e)
    {
        return static_cast<uint32_t>(std::count_if(e.last.begin(), e.last.end(),
            [](Landing const& l) { return l.end != End::Arrived; }));
    }
    static uint32_t MiddleWalkSec(Entry const& e) // 0: too few
    {
        std::vector<uint32_t> walks;
        for (Landing const& l : e.last)
            if (l.end == End::Arrived)
                walks.push_back(l.walkSec);
        if (walks.size() < kSlowWalks)
            return 0;
        std::nth_element(walks.begin(), walks.begin() + walks.size() / 2, walks.end());
        return std::max(1u, walks[walks.size() / 2]);
    }
    std::unordered_map<uint32_t, Entry> m_spots;
};

// Which spots a pick may take by their record (LivingNearSpotRecord 2 asks for the closed ones apart).
enum class Take : uint8_t { All, NotClosed, OnlyClosed };
inline bool MayTake(Take take, SpotRecord::State state)
{
    return take == Take::All || (take == Take::OnlyClosed) == (state == SpotRecord::State::Closed);
}

inline char const* StateName(SpotRecord::State state)
{
    return state == SpotRecord::State::Closed ? "closed" : state == SpotRecord::State::Slow ? "slow" : "open";
}

// LivingNearSightYd: may a bot land at a spot nearer than LivingHiddenYd to a viewer? Only where no viewer within that
// distance can see it: no clear line from any place their eyes or camera may be to any part of the bot. Which way they
// look does not count. One check lasts one landing: the bot lands in the same call, so nobody has moved since.
struct Point { float x = 0, y = 0, z = 0; };

// Near spots left out, by reason. One spot counts again at each landing that looks at it.
struct SightRefused
{
    uint32_t seen = 0;    // a clear line to it, or one that could not be checked
    uint32_t taxi = 0;    // a viewer within LivingHiddenYd of it is on a taxi or a transport
    uint32_t stacked = 0; // a bot landed there less than kStackMs ago, or someone stands within kStackYd
    uint32_t cap = 0;     // kMaxSightLines were used up before it was checked to the end
};

class SightCheck
{
public:
    static constexpr float kEyeYd = 2.0f;                      // as in NearStayStuck.h
    static constexpr float kBodyYd[] = {0.5f, 1.0f, 2.0f};     // likewise
    static constexpr float kCameraUpYd = 6.0f;                 // a camera drawn back also looks from higher up
    static constexpr float kRingYd = 15.0f;                    // ... and from this far around the player
    static constexpr uint32_t kRingPoints = 8;
    static constexpr uint32_t kMaxSightLines = 400;            // per landing, those that find the ring's walls included
    static constexpr uint32_t kStackMs = 60 * 1000;
    static constexpr float kStackYd = 5.0f;

    using Clear = std::function<bool(Point const&, Point const&)>;  // nothing in between; true if it can't be told
    using Clip = std::function<Point(Point const&, Point const&)>;  // the second point, or just before a wall on the way
    using Stacked = std::function<bool(uint32_t)>;                  // node index: used or taken, see SightRefused

    SightCheck(std::vector<Viewer> viewers, float hiddenYd, Clear clear, Clip clip, Stacked stacked)
        : m_viewers(std::move(viewers)), m_eyes(m_viewers.size()), m_hiddenYd(hiddenYd), m_clear(std::move(clear)),
          m_clip(std::move(clip)), m_stacked(std::move(stacked)) {}

    // Nearer than LivingHiddenYd to a viewer; any other spot needs no check.
    bool Needed(Spot const& s) const { return s.viewerYd < m_hiddenYd; }

    // May a bot land at this node (the cheap reasons first)? Counts why not.
    bool Unseen(uint32_t index, Node const& node)
    {
        std::vector<size_t> const who = InSight(node);
        if (std::any_of(who.begin(), who.end(), [&](size_t i) { return m_viewers[i].flying; }))
            return ++m_refused.taxi, false;
        if (m_stacked(index))
            return ++m_refused.stacked, false;
        for (size_t const i : who)
        {
            if (!Eyes(i))
                return ++m_refused.cap, false;
            for (Point const& eye : m_eyes[i])
                for (float const up : kBodyYd)
                {
                    if (!Line())
                        return ++m_refused.cap, false;
                    if (m_clear(eye, {node.x, node.y, node.z + up}))
                        return ++m_refused.seen, false;
                }
        }
        return true;
    }

    uint32_t Lines() const { return m_lines; }
    SightRefused const& Refused() const { return m_refused; }

    // For the "flash wake" line: the landing point and the feet of every viewer checked for it.
    std::string Points(Node const& node) const
    {
        std::string text = " at=" + Text({node.x, node.y, node.z}) + " viewers=";
        std::vector<size_t> const who = InSight(node);
        for (size_t n = 0; n < who.size(); ++n)
            text += (n ? ";" : "") + Text({m_viewers[who[n]].x, m_viewers[who[n]].y, m_viewers[who[n]].z});
        return text;
    }

private:
    std::vector<size_t> InSight(Node const& node) const
    {
        std::vector<size_t> who;
        for (size_t i = 0; i < m_viewers.size(); ++i)
            if (m_viewers[i].map == node.map &&
                Director::Dist2D(m_viewers[i].x, m_viewers[i].y, node.x, node.y) < m_hiddenYd)
                who.push_back(i);
        return who;
    }
    bool Line() { return m_lines < kMaxSightLines && ++m_lines; }
    // Where this viewer may look from: the eye, the camera above it, and both around it as far as the walls let it. The
    // same for every spot of a landing, so found once. False: out of lines.
    bool Eyes(size_t i)
    {
        if (!m_eyes[i].empty())
            return true;
        Viewer const& v = m_viewers[i];
        Point const eye{v.x, v.y, v.z + kEyeYd};
        std::vector<Point> eyes{eye};
        for (float const up : {0.0f, kCameraUpYd})
        {
            if (up > 0.0f)
            {
                if (!Line())
                    return false;
                eyes.push_back(m_clip(eye, {eye.x, eye.y, eye.z + up}));
            }
            for (uint32_t k = 0; k < kRingPoints; ++k)
            {
                float const angle = 6.2831853f * k / kRingPoints;
                if (!Line())
                    return false;
                eyes.push_back(m_clip(eye, {eye.x + kRingYd * std::cos(angle), eye.y + kRingYd * std::sin(angle), eye.z + up}));
            }
        }
        m_eyes[i] = std::move(eyes);
        return true;
    }
    static std::string Text(Point const& p)
    {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%.2f,%.2f,%.2f", p.x, p.y, p.z);
        return buf;
    }

    std::vector<Viewer> m_viewers;
    std::vector<std::vector<Point>> m_eyes; // per viewer; empty: not looked for yet
    float m_hiddenYd;
    Clear m_clear;
    Clip m_clip;
    Stacked m_stacked;
    uint32_t m_lines = 0;
    SightRefused m_refused;
};

// The end of the "flash wake" line: " inside=<0|1> viewYd=<n> rays=<n> sightUs=<n> at=<x,y,z> viewers=<x,y,z>[;...]".
// inside=1: landed nearer than LivingHiddenYd, unseen; viewYd: to its nearest viewer. With inside=0 viewYd, at and viewers
// are "-", and rays and sightUs are what a check that found no such spot cost (0: none was made).
inline std::string SightText(SightCheck const* sight, Spot const* spot, std::vector<Node> const& nodes, uint64_t us)
{
    bool const inside = sight && spot && sight->Needed(*spot);
    return std::string(" inside=") + (inside ? "1" : "0") + " viewYd=" +
        (inside ? std::to_string(std::lround(spot->viewerYd)) : "-") + " rays=" + std::to_string(sight ? sight->Lines() : 0) +
        " sightUs=" + std::to_string(sight ? us : 0) + (inside ? sight->Points(nodes[spot->node]) : " at=- viewers=-");
}

// The spot for one bot: at random (roll) among the shortest walks whose zone takes it and whose mobs are not too strong for
// it; null: none. With a record, a slow spot only if no other fits, and a closed one (the one with the fewest failures)
// only if there is no slow one either: the record alone never leaves a player without bots. With a sight check (spots then
// also holds some nearer than LivingHiddenYd), those need its yes too; it is asked last, and only about spots that matter.
inline Spot const* PickSpot(std::vector<Spot> const& spots, std::vector<Node> const& nodes,
    std::function<bool(Node const&)> const& placeOk, uint32_t roll, Lander const& who = {}, SpotRecord const* record = nullptr,
    SightCheck* sight = nullptr, Take take = Take::All)
{
    auto const unseen = [&](Spot const& s) { return !sight || !sight->Needed(s) || sight->Unseen(s.node, nodes[s.node]); };
    std::vector<Spot const*> open, slow;
    Spot const* closed = nullptr;
    for (Spot const& s : spots)
    {
        if (nodes[s.node].extra || !placeOk(nodes[s.node]) || // extra points: ArrivalSpots::PickEven's
            TooDangerous(nodes[s.node], who))
            continue;
        SpotRecord::State const state = record ? record->StateOf(s.node) : SpotRecord::State::Open;
        if (!MayTake(take, state))
            continue;
        if (state == SpotRecord::State::Closed)
        {
            if ((!closed || record->Failures(s.node) < record->Failures(closed->node)) && unseen(s))
                closed = &s;
        }
        else if (state == SpotRecord::State::Slow)
        {
            if (slow.size() < kSpotChoices && unseen(s))
                slow.push_back(&s);
        }
        else if (unseen(s))
        {
            open.push_back(&s);
            if (open.size() >= kSpotChoices)
                break;
        }
    }
    std::vector<Spot const*> const& fit = open.empty() ? slow : open;
    return fit.empty() ? closed : fit[roll % fit.size()];
}

// How many of the spots only LivingNearEliteReach refuses this bot (log only).
inline uint32_t EliteRefused(std::vector<Spot> const& spots, std::vector<Node> const& nodes,
    std::function<bool(Node const&)> const& placeOk, Lander who)
{
    if (!who.eliteReach)
        return 0;
    who.eliteReach = false;
    return static_cast<uint32_t>(std::count_if(spots.begin(), spots.end(), [&](Spot const& s)
        { return EliteReaches(nodes[s.node], who) && !TooDangerous(nodes[s.node], who) && placeOk(nodes[s.node]); }));
}

// Would the bot have a normal spot here (LivingHiddenYd from everybody, no extra point) if LivingNearEliteReach were off?
// False with a spot that suits it as things are, and where another rule closes them all.
inline bool OnlyEliteShuts(std::vector<Spot> const& spots, std::vector<Node> const& nodes,
    std::function<bool(Node const&)> const& placeOk, Lander const& who, float hiddenYd)
{
    if (!who.eliteReach)
        return false;
    Lander without = who;
    without.eliteReach = false;
    bool elite = false;
    for (Spot const& s : spots)
    {
        Node const& n = nodes[s.node];
        if (n.extra || s.viewerYd < hiddenYd || TooDangerous(n, without) || !placeOk(n))
            continue;
        if (!EliteReaches(n, who))
            return false;
        elite = true;
    }
    return elite;
}

// A closed spot was taken: was an open or slow one free, LivingHiddenYd from everybody? (log only)
inline bool OpenLeft(std::vector<Spot> const& spots, std::vector<Node> const& nodes,
    std::function<bool(Node const&)> const& placeOk, Lander const& who, SpotRecord const& record, float hiddenYd)
{
    return std::any_of(spots.begin(), spots.end(), [&](Spot const& s)
    {
        return !nodes[s.node].extra && s.viewerYd >= hiddenYd && record.StateOf(s.node) != SpotRecord::State::Closed &&
            !TooDangerous(nodes[s.node], who) && placeOk(nodes[s.node]);
    });
}

// The test anchors stand aside while a real player is short: they take no budget and no parked bots from them.
inline void AnchorYields(std::vector<Director::NearPlayer>& players)
{
    bool const realShort = std::any_of(players.begin(), players.end(),
        [](Director::NearPlayer const& p) { return !TestAnchor::IsAnchorId(p.guid) && p.shortBy; });
    if (realShort)
        for (Director::NearPlayer& p : players)
            if (TestAnchor::IsAnchorId(p.guid))
                p.shortBy = 0;
}

struct Donor
{
    uint32_t guid = 0;
    uint32_t level = 0;
    bool horde = false;
    uint32_t parkedMs = 0; // how long it has been parked
};
struct WakeMove
{
    uint32_t guid = 0;
    size_t playerIndex = 0;
    bool horde = false; // the bot's side
    uint32_t toss = 0;  // Director::SideToss::id it was picked for; 0: none
};
struct WakePlan
{
    std::vector<WakeMove> moves;
    uint32_t noGoal = 0, noSpot = 0; // players short with no goal node; donors with no spot whose zone takes them
    std::vector<size_t> nobody;      // players with a wish that get no wake at all, though budget and room were left
};

// LivingNearNeutralSplit: the players no parked bot of either side could land near when last tried. Until one can, or the
// player has moved on, walking bots of the other side need not wait for a parked one of the wanted side.
class NoLanding
{
public:
    static constexpr float kMovedYd = Director::SideTosses::kMovedYd;

    void Set(Director::NearPlayer const& p) { m_at[p.guid] = {p.map, p.x, p.y}; }
    void Clear(uint32_t guid) { m_at.erase(guid); }
    bool Holds(Director::NearPlayer const& p) const
    {
        auto const it = m_at.find(p.guid);
        return it != m_at.end() && it->second.map == p.map && Director::Dist2D(it->second.x, it->second.y, p.x, p.y) <= kMovedYd;
    }
    // After a pass; players: with shortBy as PlanWakes got it. One it did not ask (budget or room spent) stays as he was.
    void Judge(std::vector<Director::NearPlayer> const& players, WakePlan const& plan)
    {
        for (auto it = m_at.begin(); it != m_at.end();)
        {
            auto const p = std::find_if(players.begin(), players.end(),
                [&it](Director::NearPlayer const& one) { return one.guid == it->first; });
            it = p == players.end() || !p->shortBy ? m_at.erase(it) : std::next(it);
        }
        for (WakeMove const& move : plan.moves)
            Clear(players[move.playerIndex].guid);
        for (size_t const pi : plan.nobody)
            Set(players[pi]);
    }
    size_t Size() const { return m_at.size(); }

private:
    struct Place
    {
        uint32_t map = 0;
        float x = 0, y = 0;
    };
    std::map<uint32_t, Place> m_at;
};

// How many wakes each place still takes in one plan (AiPlayerbot.LivingSpotExtra: the wait after a landing). Players at
// one place share its room. Empty: no limit.
struct WakeRoom
{
    std::vector<size_t> placeOf;            // by player
    std::map<size_t, uint32_t> left;        // by place
    bool Has(size_t playerIndex) const { return placeOf.empty() || left.at(placeOf[playerIndex]) > 0; }
    void Take(size_t playerIndex)
    {
        if (!placeOf.empty())
            --left.at(placeOf[playerIndex]);
    }
};

// Parked bots for what the lit ones left short (players[i].shortBy is the rest). Director::ServedFirst, longest parked first.
// Where a bot is parked does not matter; its level and faction must fit the player's zone. The spots here only tell
// whether a wake can work: the wake itself looks again with the viewers of that moment.
// NearPlayer::wish: the wanted side first, asked anew for each pick; the other side only when none of it can be taken, and
// never for SideWish::Rule::Own. A spent budget or room is no such reason: the next pass goes on.
// walkerWaits: for a toss, a walking bot of the wanted side could still come. Then the other side is not asked, and the next
// pass, where that toss is the first, sends the walking one.
// unfit (log only): a donor `fits` refused for that player.
inline WakePlan PlanWakes(std::vector<Director::NearPlayer> const& players, std::vector<Donor> donors,
    std::function<bool(Director::NearPlayer const&, uint32_t level, bool horde)> const& fits,
    std::function<int(size_t playerIndex, Donor const&)> const& spotFor /* 1 yes, 0 no spot, -1 no goal for anyone: the player is
        done, -2 not this bot, already counted (no spot, or guards close every goal to its side): the next one is asked */, uint32_t budget, WakeRoom room = {},
    std::function<void(size_t playerIndex, Donor const&)> const& unfit = {},
    std::function<bool(size_t playerIndex, bool horde)> const& walkerWaits = {})
{
    WakePlan plan;
    std::stable_sort(donors.begin(), donors.end(), [](Donor const& a, Donor const& b)
        { return a.parkedMs != b.parkedMs ? a.parkedMs > b.parkedMs : a.guid < b.guid; });
    std::vector<size_t> order;
    for (size_t i = 0; i < players.size(); ++i)
        if (players[i].shortBy)
            order.push_back(i);
    std::stable_sort(order.begin(), order.end(),
        [&players](size_t a, size_t b) { return Director::ServedFirst(players[a], players[b]); });
    std::vector<bool> used(donors.size(), false);
    for (size_t const pi : order)
    {
        uint32_t taken = 0;
        bool waits = false;
        Director::SideWish const& wish = players[pi].wish;
        using Rule = Director::SideWish::Rule;
        size_t next[2] = {0, 0}; // the first donor not asked yet: Alliance, Horde (no wish: [0], for both)
        // Takes the longest parked one left, of that side or (any) of either. 1: done, 0: there is none, -1: no goal for anyone.
        auto const take = [&](bool any, bool horde) -> int
        {
            for (size_t& i = next[!any && horde ? 1 : 0]; i < donors.size();)
            {
                size_t const at = i++;
                Donor const& donor = donors[at];
                if (used[at] || (!any && donor.horde != horde))
                    continue;
                if (!fits(players[pi], donor.level, donor.horde))
                {
                    if (unfit)
                        unfit(pi, donor);
                    continue;
                }
                int const spot = spotFor(pi, donor);
                if (spot == -2)
                    continue;
                if (spot < 0)
                {
                    ++plan.noGoal;
                    return -1;
                }
                if (!spot)
                {
                    ++plan.noSpot;
                    continue;
                }
                used[at] = true;
                plan.moves.push_back({donor.guid, pi, donor.horde, wish.Toss(taken)});
                room.Take(pi);
                ++taken;
                return 1;
            }
            return 0;
        };
        for (int got = 1; got > 0 && taken < players[pi].shortBy && plan.moves.size() < budget && room.Has(pi) && wish.Asks(taken);)
        {
            bool const horde = wish.Horde(taken);
            got = wish.rule == Rule::None ? take(true, false) : take(false, horde);
            waits = !got && wish.rule == Rule::Split && walkerWaits && walkerWaits(pi, horde);
            if (!got && !waits && wish.rule != Rule::None && wish.rule != Rule::Own)
                got = take(false, !horde);
        }
        if (wish.rule != Rule::None && !taken && !waits && plan.moves.size() < budget && room.Has(pi))
            plan.nobody.push_back(pi);
    }
    return plan;
}

// The parked bots something else wants back (a claim, or the switch going off), oldest first. One that finds nowhere hidden
// to land waits kClaimRetryMs and then goes to the back: it neither uses up the tick's wake nor holds up the others.
class ClaimQueue
{
public:
    enum class Result : uint8_t { Gone, Woke, Missed };

    void Add(uint32_t guid, uint32_t nowMs)
    {
        auto const missed = m_missedMs.find(guid);
        if (missed != m_missedMs.end() && nowMs - missed->second < kClaimRetryMs)
            return;
        if (std::find(m_queue.begin(), m_queue.end(), guid) == m_queue.end())
            m_queue.push_back(guid);
    }
    // No longer parked: nothing to wait for. A place in the queue is found Gone when its turn comes.
    void Forget(uint32_t guid) { m_missedMs.erase(guid); }

    // Tries claims until maxWakes landed or kClaimTriesPerTick were tried; returns how many landed.
    template <typename Wake> uint32_t Run(uint32_t nowMs, uint32_t maxWakes, Wake&& wake)
    {
        uint32_t woke = 0, tries = 0;
        while (woke < maxWakes && tries < kClaimTriesPerTick && !m_queue.empty())
        {
            uint32_t const guid = m_queue.front();
            m_queue.pop_front();
            Result const result = wake(guid);
            if (result == Result::Missed)
                m_missedMs[guid] = nowMs;
            else
                m_missedMs.erase(guid);
            if (result != Result::Gone)
                ++tries;
            if (result == Result::Woke)
                ++woke;
        }
        return woke;
    }

private:
    std::deque<uint32_t> m_queue;
    std::unordered_map<uint32_t, uint32_t> m_missedMs; // when its last try found no spot
};

// Since the minute line.
struct Counts
{
    uint32_t parks = 0, wakes = 0, noSpot = 0, noGoal = 0, donors = 0;
    uint64_t wakeUs = 0, wakeMaxUs = 0;
    uint32_t noPaper = 0, refused = 0, orphans = 0, dropped = 0, bounce = 0, bounceMoved = 0;
    SightRefused sight;      // LivingNearSightYd
    uint64_t sightMaxUs = 0; // its longest check, landed or not
    uint32_t eliteRefused = 0; // spots LivingNearEliteReach refused in the wakes for a player
    uint32_t closedTaken = 0, closedEarly = 0; // their landings at a closed spot; those with an open or slow one free
    uint32_t eliteDropped = 0; // wakes given up in the pause of LivingNearEliteReach, planned before it
    uint32_t nearMiss = 0;     // wakes for a player that looked for a spot and found none; noSpot has the planner's refusals too
    void Woke(uint64_t us)
    {
        ++wakes;
        wakeUs += us;
        wakeMaxUs = std::max(wakeMaxUs, us);
    }
    void Sight(SightRefused const& r, uint64_t us)
    {
        sight.seen += r.seen;
        sight.taxi += r.taxi;
        sight.stacked += r.stacked;
        sight.cap += r.cap;
        sightMaxUs = std::max(sightMaxUs, us);
    }
};

// Was a bot that parks now woken only just before? wokenMs: when.
inline bool Bounced(uint32_t wokenMs, uint32_t nowMs) { return nowMs - wokenMs < kBounceMs; }

// The viewer nearest to x, y; none on another map.
inline std::optional<Viewer> NearestViewer(std::vector<Viewer> const& viewers, uint32_t map, float x, float y)
{
    std::optional<Viewer> best;
    for (Viewer const& v : viewers)
        if (v.map == map && (!best || Director::Dist2D(v.x, v.y, x, y) < Director::Dist2D(best->x, best->y, x, y)))
            best = v;
    return best;
}

// Such a bot, and nobody is left where the viewer it was woken for stood: the viewer went away, not the bot.
inline bool BouncedMoved(uint32_t wokenMs, uint32_t nowMs, std::optional<Viewer> const& wokenFor,
    std::vector<Viewer> const& viewers)
{
    return wokenFor && Bounced(wokenMs, nowMs) &&
        NearestViewerYd(viewers, wokenFor->map, wokenFor->x, wokenFor->y) > kGoalMovedYd;
}

// Bots meant to stay awake wherever they are. This is the only way in, and it reads what the bot is, never what steers it
// (travel target, forced flag, override record, enRoute): a leftover must not pass for a member.
enum class Always { None, Guild, Friend, Order, Count };
inline char const* AlwaysName(Always kind)
{
    static char const* const names[] = {"none", "guild", "friend", "order"};
    static_assert(sizeof(names) / sizeof(names[0]) == static_cast<size_t>(Always::Count), "a name per kind");
    return names[static_cast<size_t>(kind)];
}
struct AlwaysFacts
{
    bool guild = false;    // its guild is one GuildAwake keeps (AiPlayerbot.LivingFarGuildAwake 1)
    bool isFriend = false; // of a real player: nothing sets it yet
    bool order = false;    // an unfinished guild order on record (AiPlayerbot.LivingFarRepark 1)
};
// guilds: those with a real player online or an unfinished order. Order commands and the helper search only take a member
// that is in the world.
inline bool GuildAwake(bool on, uint32_t guildId, std::unordered_set<uint32_t> const& guilds)
{
    return on && guildId && guilds.count(guildId) != 0;
}
inline Always AlwaysAwake(AlwaysFacts const& f)
{
    return f.guild ? Always::Guild : f.isFriend ? Always::Friend : f.order ? Always::Order : Always::None;
}

// Does the owner of an override keep its bot awake? repark (AiPlayerbot.LivingFarRepark): a Go trip no longer does.
inline bool OwnerHolds(bool repark, Overrides::Owner owner)
{
    return owner == Overrides::Owner::Director || Overrides::IsHold(owner) || (owner == Overrides::Owner::Go && !repark);
}

struct TargetFacts
{
    bool conditions = false;               // it has any
    bool forced = false;
    std::optional<Overrides::Owner> owner; // of the bot's override record
};
// May a far bot park, for all its travel target says? Without repark a condition or a forced target nobody answers for
// keeps it awake. With it only the owner does: a running search is dropped with the target.
inline bool TargetLetsPark(bool repark, TargetFacts const& f)
{
    if (f.owner && OwnerHolds(repark, *f.owner))
        return false;
    return repark || (!f.conditions && (f.owner || !f.forced));
}

// Why a bot the park scan looked at stays awake (FL-b2 phase 1, log only: nothing acts on it). In the order they are
// tried: Near and Always come first, so every later reason is a far bot nobody chose to keep.
enum class Awake { Near, Always, EnRoute, Dead, Combat, Group, Bg, Owned, Lease, Hold, Busy, Preparing, Forced, Order, Routine,
    Stale, Other, Count };
inline char const* AwakeName(Awake reason)
{
    static char const* const names[] = {"near", "always", "enRoute", "dead", "combat", "group", "bg", "owned", "lease", "hold",
        "busy", "preparing", "forced", "order", "routine", "stale", "other"};
    static_assert(sizeof(names) / sizeof(names[0]) == static_cast<size_t>(Awake::Count), "a name per reason");
    return names[static_cast<size_t>(reason)];
}

// A leg of a guild order (IsGuildOrderTravelCondition, ChooseTravelTargetAction.cpp) or a guild meeting.
inline bool IsOrderCondition(std::string const& condition)
{
    return condition == "has guild travel order" || condition == "has guild order delivery" ||
        condition.rfind("should travel named::order ", 0) == 0 || condition == "should travel named::guild meeting";
}

struct AwakeFacts
{
    Always always = Always::None;
    bool viewerNear = false, enRoute = false, dead = false, combat = false;
    bool group = false;        // in one, or invited to one
    bool bg = false;           // instance, battleground or its queue
    bool owned = false;        // a master, player-owned or hired
    bool lease = false;        // pinned, leased or kept by a run
    bool hold = false;         // an override whose owner keeps it (OwnerHolds)
    bool busy = false;         // cannot be parked now, whatever its target says: a flight, a boat, downtime...
    bool preparing = false;    // its travel search is still running, which holds nothing (repark only)
    bool forced = false;       // a forced target without a record
    bool targetActive = false; // the travel target the conditions belong to
};
inline Awake AwakeReason(AwakeFacts const& f, std::vector<std::string> const& conditions)
{
    if (f.viewerNear) return Awake::Near;
    if (f.always != Always::None) return Awake::Always;
    if (f.enRoute) return Awake::EnRoute;
    if (f.dead) return Awake::Dead;
    if (f.combat) return Awake::Combat;
    if (f.group) return Awake::Group;
    if (f.bg) return Awake::Bg;
    if (f.owned) return Awake::Owned;
    if (f.lease) return Awake::Lease;
    if (f.hold) return Awake::Hold;
    if (f.busy) return Awake::Busy;
    if (f.preparing) return Awake::Preparing;
    if (f.forced) return Awake::Forced;
    if (std::any_of(conditions.begin(), conditions.end(), IsOrderCondition)) return Awake::Order;
    if (!conditions.empty()) return f.targetActive ? Awake::Routine : Awake::Stale;
    return Awake::Other;
}

// One pass of the park scan over the pool. Bots already on paper are not in it: scanned = parks + every reason.
struct Pass
{
    uint32_t scanned = 0, parks = 0;
    uint32_t awake[static_cast<size_t>(Awake::Count)] = {};
    uint32_t always[static_cast<size_t>(Always::Count)] = {}; // Awake::Always by kind
    void Parked() { ++scanned; ++parks; }
    void Stays(Awake reason, Always kind = Always::None)
    {
        ++scanned;
        ++awake[static_cast<size_t>(reason)];
        if (reason == Awake::Always)
            ++always[static_cast<size_t>(kind)];
    }
};
// The scan takes many ticks over a pass and many passes a minute: the line shows the last complete one, not a sum.
struct PassTally
{
    Pass running, last;
    bool whole = true; // the running pass began at the pool's start
    void Close() // the scan is back at the pool's start
    {
        if (whole)
            last = running;
        running = Pass();
        whole = true;
    }
    void Stop() // switched off part way
    {
        running = last = Pass();
        whole = false;
    }
};

// Bots a wake brought back that are awake now, and how many of them are still held by what steered them.
struct Woken { uint32_t now = 0, director = 0, go = 0, enRoute = 0; };

// "flash lit=<n> parked=<n> parks=<n> wakes=<n> wakeMs=<sum> wakeMaxMs=<n> heldMaxSec=<n> noSpot=<n> noGoal=<n>
// donors=<n> noPaper=<n> refused=<n> orphans=<n> dropped=<n> bounce=<n> bounceMoved=<n> scanned=<n> passParks=<n>
// awake=near:<n>,...,other:<n> always=guild:<n>,friend:<n>,order:<n> woken=<n> wokenHeld=director:<n>,go:<n>,enRoute:<n>
// stay=<n> nearRefused=seen:<n>,taxi:<n>,stacked:<n>,cap:<n> sightMaxMs=<n> eliteRefused=<n> closedTaken=<n>
// closedEarly=<n> eliteDropped=<n> nearMiss=<n>"   stay: bots on a near stay now (LivingNearStay); nearRefused and sightMaxMs: LivingNearSightYd, all 0
// without it; then four of LivingNearEliteReach and LivingNearSpotRecord
inline std::string Line(uint32_t lit, uint32_t parked, uint32_t heldMaxSec, Counts const& c, Pass const& pass,
    Woken const& woken, uint32_t stay)
{
    char buf[512];
    std::snprintf(buf, sizeof(buf), "flash lit=%u parked=%u parks=%u wakes=%u wakeMs=%.1f wakeMaxMs=%.1f heldMaxSec=%u "
        "noSpot=%u noGoal=%u donors=%u noPaper=%u refused=%u orphans=%u dropped=%u bounce=%u bounceMoved=%u", lit, parked, c.parks, c.wakes,
        c.wakeUs / 1000.0, c.wakeMaxUs / 1000.0, heldMaxSec, c.noSpot, c.noGoal, c.donors, c.noPaper, c.refused,
        c.orphans, c.dropped, c.bounce, c.bounceMoved);
    std::string line = buf;
    line += " scanned=" + std::to_string(pass.scanned) + " passParks=" + std::to_string(pass.parks) + " awake=";
    for (size_t i = 0; i < static_cast<size_t>(Awake::Count); ++i)
        line += std::string(i ? "," : "") + AwakeName(static_cast<Awake>(i)) + ":" + std::to_string(pass.awake[i]);
    line += " always=";
    for (size_t i = 1; i < static_cast<size_t>(Always::Count); ++i) // from 1: no None
        line += std::string(i > 1 ? "," : "") + AlwaysName(static_cast<Always>(i)) + ":" + std::to_string(pass.always[i]);
    std::snprintf(buf, sizeof(buf), " woken=%u wokenHeld=director:%u,go:%u,enRoute:%u stay=%u", woken.now, woken.director,
        woken.go, woken.enRoute, stay);
    line += buf;
    std::snprintf(buf, sizeof(buf), " nearRefused=seen:%u,taxi:%u,stacked:%u,cap:%u sightMaxMs=%.1f eliteRefused=%u "
        "closedTaken=%u closedEarly=%u eliteDropped=%u nearMiss=%u",
        c.sight.seen, c.sight.taxi, c.sight.stacked, c.sight.cap, c.sightMaxUs / 1000.0, c.eliteRefused, c.closedTaken, c.closedEarly,
        c.eliteDropped, c.nearMiss);
    return line + buf;
}

} // namespace FarPark
} // namespace TortoiseBots
