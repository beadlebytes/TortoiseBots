#pragma once

#include "BotActivityLease.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// AiPlayerbot.LivingNearStay: a bot that arrived near a player keeps its own goals near the spot it was sent to, for
// 10-20 minutes. Without it 15% of the woken bots picked a goal a zone away and were parked again within 5 minutes.
// Only the rules, no game types: tools/test_near_stay_policy.cpp. The marks are in NearStay.h.
// It is not a parking exemption: FarParkPolicy.h must never ask about a mark.
namespace TortoiseBots
{
namespace NearStay
{
constexpr uint32_t kCheckMs = 5 * 1000;  // how often the director looks at the marks
constexpr uint32_t kIdleMs = 90 * 1000;  // not getting nearer to a goal and without work
constexpr float kNearerYd = 5.0f;        // this much nearer than ever before is getting nearer
constexpr uint32_t kWorkMs = 5 * 60 * 1000; // at a goal it reached, without a work row
constexpr float kMovedYd = 400.0f;       // no viewer this close to the centre: the player went on
constexpr float kAwayYd = 400.0f;        // the bot itself this far from the centre: something sent it away
constexpr uint32_t kBlockSec = 60;       // a kind of goal the stay emptied is tried again after this
// LivingNearStaySpotMinSec, ...MaxSec and ...SpotBots: these are their defaults (SpotRules).
constexpr uint32_t kSpotMinMs = 2 * 60 * 1000, kSpotMaxMs = 4 * 60 * 1000; // at one city spot, the walk there not counted
constexpr uint32_t kSpotBots = 3;        // bots on a stay at one spot
constexpr float kSpotNearYd = 5.0f;      // this close to where it was going to stand: it is there
constexpr float kLegYd = 200.0f;         // a longer way goes in legs: one walk order does not reach further
constexpr float kMailboxYd = 1.5f;       // this far from its middle one is past a mailbox's model
constexpr uint32_t kStepInMs = 20 * 1000; // LivingNearStayKeepBusy 2: idle this long the city routine steps in
constexpr float kPlaceYd = 1.0f;         // LivingNearStayKeepBusy: this close is the same place
constexpr size_t kPlaces = 64;           // ... and this many places with nothing are remembered
constexpr uint32_t kSkipMs = 10 * 1000;  // ... and a cooldown is skipped once in this time, so no search every turn

// Where the player stood when the bot arrived. It does not follow the player.
struct Centre
{
    uint32_t map = 0;
    float x = 0.0f, y = 0.0f;
};

// Another map is never near.
inline float Yd(Centre const& centre, uint32_t map, float x, float y)
{
    return map == centre.map ? std::hypot(x - centre.x, y - centre.y) : FLT_MAX;
}
inline bool Allowed(Centre const& centre, float radiusYd, uint32_t map, float x, float y)
{
    return Yd(centre, map, x, y) <= radiusYd;
}

// How far a search looks. It only saves work: the pick still tests every point against the centre, and the bot may
// stand on the far side of it, hence twice the radius.
inline float SearchYd(float asked, float radiusYd) { return std::min(asked, 2.0f * radiusYd); }

enum class End { None, Time, Idle, Moved, Order, Need, Group, Invite, Battleground, Lft, Instance, Owner, Run, Away, Parked,
    Gone, Off, Count };
inline char const* EndName(End end)
{
    static char const* const names[] = {"none", "time", "idle", "moved", "order", "need", "group", "invite", "battleground",
        "lft", "instance", "owner", "run", "away", "parked", "gone", "off"};
    static_assert(sizeof(names) / sizeof(names[0]) == static_cast<size_t>(End::Count), "a name for every End");
    return end < End::Count ? names[static_cast<size_t>(end)] : "?";
}

// What the bot belongs to besides itself.
struct MarkFacts
{
    bool toPlayer = false; // the trip was to a player or the test anchor
    bool battleground = false; // in one or in its queue
    bool lft = false;      // queued by the dungeon finder
    bool instance = false;
    bool owned = false;    // a master, a player's bot, hired
    bool run = false;      // held by a dungeon run
    bool ownPair = false;  // one of an open-world pair: the group is that one
    bool group = false;
    bool invite = false;   // to a group
    bool order = false;    // carries an unfinished guild order
    bool trading = false;  // the auction seller works with it: busy, not taken
};
inline void AddLease(MarkFacts& f, BotActivity lease)
{
    switch (lease)
    {
        case BotActivity::Idle:
        case BotActivity::Grinding: break;
        case BotActivity::Trading: f.trading = true; break;
        case BotActivity::LftQueued: f.lft = true; break;
        case BotActivity::BgQueued: f.battleground = true; break;
        case BotActivity::PlayerMaster: f.owned = true; break;
        case BotActivity::Dungeon:
        case BotActivity::Parked:
        case BotActivity::Duel: f.run = true; break;
        case BotActivity::OpenGroup: f.ownPair = true; break;
    }
}
// Who took it, None: nobody. The most telling first: a battleground, the finder and a run bring a group along.
inline End TakenBy(MarkFacts const& f)
{
    if (f.battleground)
        return End::Battleground;
    if (f.lft)
        return End::Lft;
    if (f.instance)
        return End::Instance;
    if (f.owned)
        return End::Owner;
    if (f.run)
        return End::Run;
    if (f.ownPair) // its party is the pair, and the pair is near the player
        return End::None;
    if (f.group)
        return End::Group;
    return f.invite ? End::Invite : End::None;
}
inline bool MayMark(MarkFacts const& f)
{
    return f.toPlayer && TakenBy(f) == End::None && !f.order && !f.trading && !f.ownPair;
}

// A bot on a stay is not sent out of its zone: not from a city, not from a zone it has outgrown, not after 2 minutes
// without a goal. on: the setting without a stay.
inline bool MayLeaveZone(bool marked, bool on) { return on && !marked; }

// roll: 0 to 1.
inline uint32_t StayMs(uint32_t minMin, uint32_t maxMin, float roll)
{
    uint32_t const lo = std::min(minMin, maxMin) * 60000u;
    uint32_t const hi = std::max(minMin, maxMin) * 60000u;
    return lo + static_cast<uint32_t>((hi - lo) * static_cast<double>(std::min(1.0f, std::max(0.0f, roll))));
}

// What the director sees of the bot's travel target. Travel: on its way. Work: there. There: at a city spot.
// Other: it has one and waits.
enum class GoalPhase { None, Travel, Work, There, Other };

// The city routine: in a capital, a bot on a stay that finds no goal walks to a service NPC or a mailbox near the centre,
// stands there for a while and takes the next. Without it the bot stood still and the stay ended as idle.
struct Spot
{
    uint32_t id = 0; // its place in the list of all spots, from 1; 0: no spot
    uint32_t entry = 0;
    char const* kind = "";
    uint32_t map = 0;
    float x = 0.0f, y = 0.0f, z = 0.0f, o = 0.0f;
};
// An idle stand (LivingIdleStandShare): not from the list. x, y, z: the stand itself, o: where the bot looks.
constexpr uint32_t kIdleSpotId = 0xFFFFFFFF;
constexpr float kIdleApartYd = 3.0f; // from every other bot's stand

inline std::vector<Spot> SpotsNear(std::vector<Spot> const& all, Centre const& centre, float radiusYd)
{
    std::vector<Spot> found;
    for (Spot const& spot : all)
        if (Allowed(centre, radiusYd, spot.map, spot.x, spot.y))
            found.push_back(spot);
    return found;
}
// How the city routine uses its spots, from the settings.
struct SpotRules
{
    uint32_t bots = kSpotBots;
    uint32_t minMs = kSpotMinMs, maxMs = kSpotMaxMs; // max is never below min
};
inline SpotRules ReadSpotRules(uint32_t bots, uint32_t minSec, uint32_t maxSec)
{
    return SpotRules{bots, minSec * 1000, std::max(minSec, maxSec) * 1000};
}
// A random one, null for none: not the last one, not one the bot could not walk to, not one maxBots others hold.
inline Spot const* PickSpot(std::vector<Spot> const& spots, uint32_t last, std::set<uint32_t> const& failed,
    std::unordered_map<uint32_t, uint32_t> const& held, uint32_t roll, uint32_t maxBots = kSpotBots)
{
    std::vector<Spot const*> open;
    for (Spot const& spot : spots)
    {
        auto const it = held.find(spot.id);
        if (spot.id != last && !failed.count(spot.id) && (it == held.end() || it->second < maxBots))
            open.push_back(&spot);
    }
    return open.empty() ? nullptr : open[roll % open.size()];
}
// How long a spot is the bot's: the walk (7 yd a second) and the rules' time there. roll: 0 to 1.
inline uint32_t SpotMs(float walkYd, float roll, SpotRules const& rules = SpotRules())
{
    return static_cast<uint32_t>(walkYd / 7.0f * 1000.0f) + rules.minMs +
        static_cast<uint32_t>((rules.maxMs - rules.minMs) * std::min(1.0f, std::max(0.0f, roll)));
}
// On its way to a spot or there: busy, like a bot with a goal.
inline bool OnSpot(uint32_t spotId, uint32_t untilMs, uint32_t nowMs)
{
    return spotId != 0 && untilMs - nowMs - 1 < 0x7fffffffu;
}
// Where a bot that stands at x, y has to see to: the spot, but for a mailbox a point in front of it. Its own model is
// 2.0 to 3.5 yd high and stops every look at its middle (no stand was ever found at one: 183 of 183, 2026-12-23).
inline void LookAt(Spot const& spot, float x, float y, float& lookX, float& lookY)
{
    lookX = spot.x;
    lookY = spot.y;
    float const dx = x - spot.x, dy = y - spot.y;
    float const yd = std::sqrt(dx * dx + dy * dy);
    if (std::string(spot.kind) != "mailbox" || yd <= kMailboxYd)
        return;
    lookX += dx / yd * kMailboxYd;
    lookY += dy / yd * kMailboxYd;
}
// LivingNearStayKeepBusy 2: may the city routine step in for a bot no search of its own brings there? idleMs: the director
// has not seen it busy for that long. atSpot: it stands at a spot that is still its own.
struct StepInFacts
{
    int keepBusy = 0;
    uint32_t idleMs = 0;
    GoalPhase phase = GoalPhase::None;
    bool cooldown = false; // that goal is over and only waits
    bool alive = true, combat = false, moving = false, trading = false, atSpot = false;
};
inline bool MayStepIn(StepInFacts const& f)
{
    return f.keepBusy == 2 && f.idleMs >= kStepInMs && (f.phase == GoalPhase::None || f.cooldown) && f.alive && !f.combat &&
        !f.moving && !f.trading && !f.atSpot;
}

// Why the city routine did nothing for a bot that is not busy. Each time counts, until the bot is busy again.
enum class Quiet : uint8_t
{
    None,      // it did something, or was not due yet
    Off,       // LivingNearStayKeepBusy is not 2
    Goal,      // the bot has a goal that is not over
    Moving,
    Busy,      // casting, trading, fighting or dead
    Ride,      // on a flight, a transport, the tram or a lift
    Owner,     // with a player, not a free bot, or in a battleground
    Waiting,   // its last try was less than 20 s ago
    NoTurn,    // the director asked, the bot had no turn since
    NoMesh,    // the walk map is not loaded there
    Outside,   // not in the capital's area
    NoList,    // no city spot in reach of the centre
    NoSpot,    // all of them given up, full or the last one
    SpotFails, // it tried up to three, each refused (NearStaySpotFailed)
    NoWalk,    // ... and found no short walk either
    Streak,    // no path to any spot from this place: the cure is on, or done
    Other,
    Count
};
inline char const* QuietName(Quiet why)
{
    static char const* const names[] = {"none", "off", "goal", "moving", "busy", "ride", "owner", "waiting", "noturn", "nomesh",
        "outside", "nolist", "nospot", "spotfails", "nowalk", "streak", "other"};
    static_assert(sizeof(names) / sizeof(names[0]) == static_cast<size_t>(Quiet::Count), "a name for each");
    return names[static_cast<size_t>(why)];
}
// Why MayStepIn says no; None when it says yes, at a spot, and before the bot has been idle for long enough.
inline Quiet StepInQuiet(StepInFacts const& f)
{
    if (MayStepIn(f) || f.idleMs < kStepInMs || f.atSpot)
        return Quiet::None;
    if (f.keepBusy != 2)
        return Quiet::Off;
    if (f.phase != GoalPhase::None && !f.cooldown)
        return Quiet::Goal;
    if (!f.alive || f.combat || f.trading)
        return Quiet::Busy;
    return f.moving ? Quiet::Moving : Quiet::Other;
}
struct QuietCount
{
    uint16_t times[static_cast<size_t>(Quiet::Count)] = {};
    void Add(Quiet why)
    {
        uint16_t& n = times[static_cast<size_t>(why)];
        if (why != Quiet::None && n < UINT16_MAX)
            ++n;
    }
    // "outside:4,moving:2", the most frequent first; "-" for none.
    std::string Text() const
    {
        std::vector<size_t> order;
        for (size_t i = 0; i < static_cast<size_t>(Quiet::Count); ++i)
            if (times[i])
                order.push_back(i);
        std::stable_sort(order.begin(), order.end(), [this](size_t a, size_t b) { return times[a] > times[b]; });
        std::string text;
        for (size_t const i : order)
            text += (text.empty() ? "" : ",") + std::string(QuietName(static_cast<Quiet>(i))) + ":" + std::to_string(times[i]);
        return text.empty() ? "-" : text;
    }
};

// LivingNearStayStranded: what the routine last did for a bot that stood outside the capital.
enum class OutsideAct : uint8_t { None, WalkIn, Wander };
inline char const* OutsideName(OutsideAct act)
{
    return act == OutsideAct::WalkIn ? "walkin" : act == OutsideAct::Wander ? "wander" : "-";
}
// May the routine look for a city spot from here? held: it is on its way to one. noWayIn: one had no path from outside.
inline bool MaySeekSpot(bool inCity, bool stranded, bool noWayIn)
{
    return inCity || (stranded && !noWayIn);
}
inline bool MayRunRoutine(bool inCity, bool held, int keepBusy, bool stranded, bool noWayIn)
{
    return MaySeekSpot(inCity, stranded, noWayIn) || (keepBusy && held);
}

// Which check refused the 8 points around a city spot: each point counts once, for the first that did.
struct PointRefusals
{
    uint32_t snap = 0, water = 0, dist = 0, sight = 0, guards = 0;
    std::string Text() const
    {
        char buf[96];
        std::snprintf(buf, sizeof(buf), "snap=%u water=%u dist=%u sight=%u guards=%u", snap, water, dist, sight, guards);
        return buf;
    }
};
// Why no idle stand was found: each of the tries counts once, for the first check that refused it. busy=1: the travel
// graph was locked and nothing was tried.
struct IdleRefusals
{
    uint32_t snap = 0, dist = 0, water = 0, indoors = 0, road = 0, crowd = 0, tight = 0, guards = 0, path = 0, busy = 0;
    std::string Text() const
    {
        char buf[192];
        std::snprintf(buf, sizeof(buf),
            "snap=%u dist=%u water=%u indoors=%u road=%u crowd=%u tight=%u guards=%u path=%u busy=%u",
            snap, dist, water, indoors, road, crowd, tight, guards, path, busy);
        return buf;
    }
};
// Is the next leg any nearer than the last one was? Both: the way left when the leg began.
inline bool LegProgress(float beforeYd, float nowYd) { return beforeYd - nowYd >= kNearerYd; }

// Fishing goes to the water at the edge of the city, so a bot on a stay does not fish in a capital.
inline bool MayFish(bool marked, bool inCapital) { return !marked || !inCapital; }

// The bot_events.csv rows that mean the bot got something done. It loots, sells, trains or hands in without a travel goal,
// so without them a busy bot counted as idle (end=idle for 60 of 113 stays, 2026-12-22).
inline bool IsWork(std::string const& event)
{
    static std::unordered_set<std::string> const names = {
        "LootMoney", "StoreLootAction", "GatherLoot", "RollWon", "XpGainAction",
        "SellAction", "BuyAction", "RepairAllAction", "MailAction", "NearbyService",
        "AhAction", "AhBidAction", "AhMarket", "AhMarketBuy", "GuildAhBuy",
        "AcceptQuestAction", "AcceptQuestShareAction", "QuestUpdateAddItemAction", "QuestUpdateAddKillAction",
        "QuestUpdateCompleteAction", "QuestCompleted", "QuestRewarded", "QuestAutoHandIn", "TalkToQuestGiverAction",
        "TrainerAction", "Craft", "EquipAction",
    };
    return names.count(event) != 0;
}

// Both are getMSTime. Work can be noted by another thread after the director took its time: that is 0 ms ago.
inline uint32_t SinceMs(uint32_t thenMs, uint32_t nowMs)
{
    uint32_t const ms = nowMs - thenMs;
    return ms > 0x7fffffffu ? 0 : ms;
}

struct GoalSeen
{
    GoalPhase phase = GoalPhase::None;
    uint32_t map = 0;
    float x = 0.0f, y = 0.0f;
    float leftYd = FLT_MAX; // straight; FLT_MAX: on another map
    std::string kind;
    char const* status = "none";
};
// The goal it has, or had last. The same place is the same goal: picking it again gives no new 5 minutes.
struct GoalClock
{
    bool any = false;
    uint32_t map = 0;
    float x = 0.0f, y = 0.0f;
    uint32_t pickMs = 0;     // the director first saw it
    uint32_t workMs = 0;     // ... and first saw the bot at work there, once worked
    float bestYd = FLT_MAX;  // the nearest it came on its way, in steps of kNearerYd
    float leftYd = FLT_MAX;
    bool counts = false;     // setting out for it is progress by itself
    bool travelled = false, progressed = false, worked = false;
    std::string kind, status;
};
// Is the bot busy with its goal? Only while it gets nearer or for its first 5 minutes there. Having a goal is not enough:
// a bot kept one it could not walk to, or stood waiting with one. Setting out counts for the first goal and for one after
// a goal that came to something, so a chain of goals it can't get to does not keep it busy.
inline bool GoalBusy(GoalClock& clock, GoalSeen const& seen, uint32_t nowMs)
{
    clock.status = seen.status;
    if (seen.phase == GoalPhase::None)
        return false;
    if (!clock.any || clock.map != seen.map || clock.x != seen.x || clock.y != seen.y)
    {
        bool const counts = !clock.any || clock.progressed || clock.worked || (clock.counts && !clock.travelled);
        clock = GoalClock();
        clock.any = true;
        clock.map = seen.map;
        clock.x = seen.x;
        clock.y = seen.y;
        clock.pickMs = nowMs;
        clock.counts = counts;
        clock.status = seen.status;
    }
    clock.kind = seen.kind;
    clock.leftYd = seen.leftYd;
    if (seen.phase == GoalPhase::Work)
    {
        if (!clock.worked)
            clock.workMs = nowMs;
        clock.worked = true;
        return SinceMs(clock.workMs, nowMs) < kWorkMs;
    }
    if (seen.phase == GoalPhase::There) // for as long as the spot is its own (SpotMs)
        return clock.worked = true;
    if (seen.phase != GoalPhase::Travel)
        return false;
    if (!clock.travelled)
    {
        clock.travelled = true;
        clock.bestYd = seen.leftYd;
        return clock.counts;
    }
    if (clock.bestYd - seen.leftYd < kNearerYd)
        return false;
    clock.bestYd = seen.leftYd;
    clock.progressed = true;
    return true;
}

struct EndFacts
{
    bool on = true;         // the switch
    bool parked = false;
    bool inWorld = true;
    bool sameMap = true;    // as the centre
    End taken = End::None;  // TakenBy
    End asked = End::None;  // by the bot itself: Order or Need
    float botYd = 0.0f;     // the bot, from the centre
    float viewerYd = 0.0f;  // the nearest viewer, from the centre
    bool timeUp = false;
    uint32_t noGoalMs = 0;
    uint32_t noWorkMs = 0;
};
// The first that holds, so one bot gives one reason. Parked before gone: a parked bot is out of the world too.
inline End EndReason(EndFacts const& f)
{
    if (!f.on)
        return End::Off;
    if (f.parked)
        return End::Parked;
    if (!f.inWorld)
        return End::Gone;
    if (f.taken != End::None)
        return f.taken;
    if (f.asked != End::None)
        return f.asked;
    if (!f.sameMap)
        return End::Gone;
    if (f.botYd > kAwayYd)
        return End::Away;
    if (f.timeUp)
        return End::Time;
    if (f.viewerYd > kMovedYd)
        return End::Moved;
    if (f.noGoalMs >= kIdleMs && f.noWorkMs >= kIdleMs)
        return End::Idle;
    return End::None;
}

// Did the stay empty this search? rejects: SetBestTargetSliced's "reason=count,..." ("" without a candidate). A pick can
// take several turns and the stay can end between them; what it rejected stays rejected, so that counts without limited.
// capped: the search itself looked no further than SearchYd.
inline bool MissedByStay(bool limited, std::string const& rejects, bool noCandidates, bool capped)
{
    return noCandidates ? limited && capped : rejects.find("nearstay=") != std::string::npos ||
        rejects.find("nearstayempty=") != std::string::npos;
}

// How long an empty search blocks its kind of goal; normalSec: without a stay. A quest search keeps that time while the bot
// carries a finished quest: the hand-in outranks grinding, so a search every minute would leave no time to grind.
inline uint32_t BlockSec(bool stayMiss, bool finishedQuest, uint32_t normalSec)
{
    return stayMiss && !finishedQuest ? std::min(kBlockSec, normalSec) : normalSec;
}

// One word of a line: names have spaces ("trainer class").
inline std::string Word(std::string text)
{
    std::replace(text.begin(), text.end(), ' ', '_');
    return text.empty() ? "-" : text;
}

// A place where the bot found nothing to do.
struct Place
{
    uint32_t map = 0;
    float x = 0.0f, y = 0.0f;
};
inline bool HasPlace(std::vector<Place> const& places, uint32_t map, float x, float y)
{
    for (Place const& p : places)
        if (p.map == map && std::hypot(p.x - x, p.y - y) <= kPlaceYd)
            return true;
    return false;
}
// The oldest goes when the list is full.
inline void AddPlace(std::vector<Place>& places, uint32_t map, float x, float y)
{
    if (HasPlace(places, map, x, y))
        return;
    if (places.size() >= kPlaces)
        places.erase(places.begin());
    places.push_back({map, x, y});
}
// May it skip the wait after a goal that is gone? lastMs: when it last did, 0 for never.
inline bool MaySkip(uint32_t lastMs, uint32_t nowMs) { return !lastMs || nowMs - lastMs >= kSkipMs; }

// Where the bot stood at the director's checks of the last kIdleMs: did an idle bot walk at all?
struct Step
{
    uint32_t ms = 0, map = 0;
    float x = 0.0f, y = 0.0f, z = 0.0f;
};
struct Moves
{
    std::vector<Step> steps; // oldest first

    void Add(Step const& step)
    {
        steps.push_back(step);
        while (steps.size() > 2 && step.ms - steps[1].ms >= kIdleMs)
            steps.erase(steps.begin());
    }
    // The way from check to check; a change of map counts nothing.
    float Yd() const
    {
        float yd = 0.0f;
        for (size_t i = 1; i < steps.size(); ++i)
            if (steps[i].map == steps[i - 1].map)
                yd += std::hypot(steps[i].x - steps[i - 1].x, steps[i].y - steps[i - 1].y);
        return yd;
    }
};

struct EndDetail
{
    uint32_t ms = 0;        // how long it lasted
    uint32_t goals = 0;
    float farYd = 0.0f;
    std::string work;       // the last IsWork event, "" for none
    uint32_t workMs = 0;    // how long ago
    std::string goal;       // the last search: "<kind>:picked", ":empty" or ":failed", "" for none
    uint32_t spots = 0;     // city spots it stood at
    uint32_t spotFails = 0; // ... and could not walk to
    GoalClock seen;         // the last goal the director saw
    uint32_t seenMs = 0;    // ... since it first saw it
    char const* lease = ""; // BotActivityName, for End::Run
    Moves moves;            // the last kIdleMs
    std::string node;       // the travel node it landed at, "" for a bot that was awake
    uint32_t skips = 0;     // LivingNearStayKeepBusy: cooldowns it did not wait out
    uint32_t empties = 0;   // ... and places it will not go back to
    QuietCount quiet;       // why the city routine did nothing since it was last busy
    OutsideAct outside = OutsideAct::None;
    int32_t citySec = -1;   // from the first of those until it stood in the capital, -1: it did not
};
inline std::string EndLine(char const* bot, uint32_t level, uint32_t zone, End end, EndDetail const& d)
{
    char buf[384];
    std::snprintf(buf, sizeof(buf), "near stay end bot=%.32s level=%u zone=%u end=%s sec=%u goals=%u farYd=%.0f", bot, level,
        zone, EndName(end), d.ms / 1000, d.goals, d.farYd >= FLT_MAX ? -1.0f : d.farYd);
    std::string line = buf;
    line += " lastWork=" + (d.work.empty() ? std::string("-") : d.work + ":" + std::to_string(d.workMs / 1000));
    line += " lastGoal=" + Word(d.goal);
    line += " spots=" + std::to_string(d.spots) + " spotFails=" + std::to_string(d.spotFails);
    line += " goalKind=" + Word(d.seen.kind) + " goalStatus=" + Word(d.seen.status);
    std::snprintf(buf, sizeof(buf), " goalSec=%d goalLeftYd=%.0f goalWorked=%d", d.seen.any ? static_cast<int>(d.seenMs / 1000) : -1,
        d.seen.leftYd >= FLT_MAX ? -1.0f : d.seen.leftYd, d.seen.worked ? 1 : 0);
    line += buf;
    Step const last = d.moves.steps.empty() ? Step() : d.moves.steps.back();
    std::snprintf(buf, sizeof(buf), " pos=%.0f,%.0f,%.0f movedYd=%.0f bestYd=%.0f skips=%u empties=%u node=", last.x, last.y, last.z, d.moves.Yd(),
        d.seen.bestYd >= FLT_MAX ? -1.0f : d.seen.bestYd, d.skips, d.empties);
    line += buf + Word(d.node) + " quiet=" + d.quiet.Text() + " outside=" + OutsideName(d.outside);
    if (d.outside != OutsideAct::None)
        line += ":" + std::to_string(d.citySec);
    if (end == End::Run)
        line += std::string(" lease=") + d.lease;
    return line;
}
} // namespace NearStay
} // namespace TortoiseBots
