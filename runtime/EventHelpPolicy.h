#pragma once
// Pool bots that help at a timed event (AiPlayerbot.EventHelpers): the settings' limits, who is picked for which role, how
// many, what counts as there, and the texts of the log lines. Pure: no core includes (test:
// tools/test_event_help_policy.cpp). The service: EventHelpService.h. The event's side of it is the help request in the
// core's WorldEventShared.h; Request holds the part of it that the rules need.

#include "OpenGroupPolicy.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace TortoiseBots
{
namespace EventHelp
{

using OpenGroup::Role;
using OpenGroup::SameSide;
using OpenGroup::Side;
using OpenGroup::SideName;

constexpr uint32_t kPickMs = 5000;          // between two looks for helpers while some are missing
constexpr uint32_t kMaxCrew = 5;            // a party
constexpr int64_t kWorthSeconds = 3 * 60;   // with less time left nobody sets out any more
constexpr float kThereYards = 60.0f;        // of the gather point or the place: there (the request's own rule)
constexpr float kWalkYardsPerSecond = 4.0f; // straight line, on foot, with bends and a fight on the way
constexpr int64_t kMinWalkSeconds = 75;     // a bot this near is taken, however soon the event starts
constexpr int64_t kMaxWalkSeconds = 10 * 60;
constexpr float kStrayYards = 15.0f;        // moved this much farther off while waiting: back to the gather point
constexpr float kFarYards = 150.0f;         // once it has been there: this far away ...
constexpr uint32_t kFarMs = 60 * 1000;      // ... for this long, and it is not counted on any more
constexpr uint32_t kNoLandMs = 60 * 1000;   // no hidden place to land for so long: let go, and no parked ones for as long
constexpr uint32_t kHoldMs = 2500;          // a waiting bot's turns are held this long, again every second
constexpr float kRestedPct = 70.0f;         // below that (health or mana) it may eat, drink and heal while it waits
constexpr uint32_t kFinishMs = 60 * 1000;   // at the end a fight may go on for so long before they part
constexpr uint32_t kOrderMs = 3000;         // the same target is ordered again after so long, if the bot has another one
constexpr float kHealYards = 25.0f;         // the healer stays this near to the enemy the others fight
constexpr int64_t kTankWaitSeconds = 30;    // until then before the start the party waits for its tank to lead

struct Settings
{
    bool on = false;
    uint32_t max = 10;
    uint32_t landMinYards = 100;
    uint32_t landMaxYards = 300;
    uint32_t fightYards = 150;
};

// get(name): the setting's text, empty when it is not set.
template <class Get>
Settings ReadSettings(Get const& get)
{
    Settings s;
    s.on = TownDuel::ReadNumber(get("AiPlayerbot.EventHelpers"), 0, 0, 1) != 0;
    s.max = TownDuel::ReadNumber(get("AiPlayerbot.EventHelpersMax"), s.max, 0, 50);
    s.landMinYards = TownDuel::ReadNumber(get("AiPlayerbot.EventHelperLandMinYards"), s.landMinYards, 0, 1000);
    s.landMaxYards = TownDuel::ReadNumber(get("AiPlayerbot.EventHelperLandMaxYards"), s.landMaxYards, 50, 2000);
    s.landMaxYards = std::max(s.landMaxYards, s.landMinYards);
    s.fightYards = TownDuel::ReadNumber(get("AiPlayerbot.EventHelperFightYards"), s.fightYards, 10, 300);
    return s;
}

inline std::string SettingsText(Settings const& s)
{
    return "AiPlayerbot.EventHelpers: " + std::to_string(s.on ? 1 : 0) + " (max=" + std::to_string(s.max) + " landMinYards=" +
        std::to_string(s.landMinYards) + " landMaxYards=" + std::to_string(s.landMaxYards) + " fightYards=" +
        std::to_string(s.fightYards) + ")";
}

struct Point
{
    float x = 0.0f, y = 0.0f, z = 0.0f;
};

struct Request
{
    std::string name;     // module:row, for the log
    uint32_t number = 0;  // a new one for each turn of the event
    uint32_t map = 0, zone = 0;
    Point place, gather;
    Side side = Side::None;
    uint32_t levelFrom = 0, levelTo = 0;
    uint32_t wanted = 0, atLeast = 0;
    int64_t start = 0, end = 0;
    bool running = false; // the fight may begin
    bool playerNear = false;
    std::vector<uint64_t> enemies;
};

inline bool IsOpen(Request const& r, int64_t now) { return r.number && r.side != Side::None && r.end > now; }

// ---- who can be picked ----------------------------------------------------

// Why a pool bot of the right side and level is not picked. The first that holds.
enum class Skip : uint8_t { None, Gone, Elsewhere, Far, Grouped, Owned, Fighting, Trip, NoTravel, Errand, Count };
inline char const* SkipName(Skip skip)
{
    static char const* const names[] = { "free", "gone", "elsewhere", "far", "grouped", "busy", "fighting", "trip", "noTravel",
        "errand" };
    static_assert(sizeof(names) / sizeof(names[0]) == static_cast<size_t>(Skip::Count), "a name for every Skip");
    return skip < Skip::Count ? names[static_cast<size_t>(skip)] : "?";
}
struct Facts
{
    bool parked = false;
    bool present = false; // alive; awake: in the open world, not between maps, on a flight or a boat. Parked: still on paper
    bool inZone = false;  // awake ones only
    float yards = 0.0f;   // awake ones only: to the gather point
    bool grouped = false;
    bool owned = false;   // hired, claimed, held by a run, in a queue, on a downtime errand
    bool fighting = false;
    bool trip = false;    // a forced trip, a guild order, or a search for the next trip is running
    bool travels = false; // has the strategy to walk to a place
    bool errand = false;  // full bags or broken gear
};

// How far an awake bot may have to walk. Until the start there is so much time; once it runs, only the near ones help.
inline float WalkLimitYards(Request const& r, int64_t now)
{
    int64_t const seconds = std::min(kMaxWalkSeconds, std::max(kMinWalkSeconds, r.running ? 0 : r.start - now));
    return static_cast<float>(seconds) * kWalkYardsPerSecond;
}

inline Skip SkipOf(Facts const& f, float limitYards)
{
    if (!f.present)
        return Skip::Gone;
    if (!f.parked && !f.inZone)
        return Skip::Elsewhere;
    if (!f.parked && f.yards > limitYards)
        return Skip::Far;
    if (f.grouped)
        return Skip::Grouped;
    if (f.owned)
        return Skip::Owned;
    if (f.fighting)
        return Skip::Fighting;
    if (f.trip)
        return Skip::Trip;
    if (!f.travels)
        return Skip::NoTravel;
    return f.errand ? Skip::Errand : Skip::None;
}

inline bool Fits(Request const& r, Side side, uint32_t level)
{
    return SameSide(r.side, side) && level >= r.levelFrom && level <= r.levelTo;
}

// ---- how many -------------------------------------------------------------

struct Have
{
    uint32_t count = 0;
    bool tank = false, heal = false;
};

// Why nobody new is picked for a request that is short of helpers. Full: AiPlayerbot.EventHelpersMax.
enum class Refuse : uint8_t { None, Late, Busy, Full, TooFew, Count };
inline char const* RefuseName(Refuse why)
{
    static char const* const names[] = { "-", "late", "busy", "full", "tooFew" };
    static_assert(sizeof(names) / sizeof(names[0]) == static_cast<size_t>(Refuse::Count), "a name for every Refuse");
    return why < Refuse::Count ? names[static_cast<size_t>(why)] : "?";
}

inline uint32_t Wanted(Request const& r) { return std::min(r.wanted, kMaxCrew); }

// used: helpers on the whole server.
inline uint32_t Missing(Request const& r, uint32_t have, uint32_t used, Settings const& s)
{
    uint32_t const wanted = Wanted(r);
    return std::min(wanted > have ? wanted - have : 0, s.max > used ? s.max - used : 0);
}

// Asked before the bots are looked at. have < Wanted(r).
inline Refuse RefuseOf(Request const& r, uint32_t have, uint32_t used, int64_t now, uint32_t averageTickMs, Settings const& s)
{
    if (r.end - now < kWorthSeconds)
        return Refuse::Late;
    if (averageTickMs > OpenGroup::kMaxAverageTickMs)
        return Refuse::Busy;
    uint32_t const missing = Missing(r, have, used, s);
    if (!missing)
        return Refuse::Full;
    return have + missing < r.atLeast ? Refuse::TooFew : Refuse::None; // too few for the event: nobody walks there in vain
}

// ---- who --------------------------------------------------------------------

struct Candidate
{
    uint32_t guid = 0;
    Side side = Side::None;
    uint32_t level = 0;
    bool tank = false, heal = false; // can do it with its talents and gear (the dungeon finder's role check)
    bool parked = false;
    float order = 0.0f; // awake: yards to walk; parked: any number, the lowest first
};
struct Picked
{
    size_t at = 0; // place in the candidates
    Role role = Role::Damage;
};

// Up to count helpers: one who can tank and one who can heal if the group has none yet, the rest damage, a bot that can
// only do damage before one that could do more. In each role awake ones first, then the nearest. A role nobody can fill
// goes to a damage dealer. Side and level are checked here for every one of them.
inline std::vector<Picked> Pick(std::vector<Candidate> const& all, Request const& r, Have const& have, uint32_t count)
{
    std::vector<size_t> own;
    for (size_t i = 0; i < all.size(); ++i)
        if (Fits(r, all[i].side, all[i].level))
            own.push_back(i);
    std::stable_sort(own.begin(), own.end(), [&all](size_t l, size_t m)
    {
        if (all[l].parked != all[m].parked)
            return !all[l].parked;
        return all[l].order < all[m].order;
    });
    std::vector<Picked> picked;
    auto const take = [&](Role role, auto const& can)
    {
        if (picked.size() >= count)
            return false;
        auto const it = std::find_if(own.begin(), own.end(), [&](size_t i) { return can(all[i]); });
        if (it == own.end())
            return false;
        picked.push_back({ *it, role });
        own.erase(it);
        return true;
    };
    if (!have.tank)
        take(Role::Tank, [](Candidate const& c) { return c.tank; });
    if (!have.heal)
        take(Role::Heal, [](Candidate const& c) { return c.heal; });
    while (take(Role::Damage, [](Candidate const& c) { return !c.tank && !c.heal; }))
        ;
    while (take(Role::Damage, [](Candidate const&) { return true; }))
        ;
    if (have.count + picked.size() < r.atLeast)
        picked.clear();
    return picked;
}

inline bool IsThere(bool alive, float yardsToGather, float yardsToPlace)
{
    return alive && std::min(yardsToGather, yardsToPlace) <= kThereYards;
}

// ---- the end --------------------------------------------------------------

enum class End : uint8_t { None, SwitchedOff, Over, TimeUp, Count };
inline char const* EndName(End end)
{
    static char const* const names[] = { "-", "off", "over", "timeUp" };
    static_assert(sizeof(names) / sizeof(names[0]) == static_cast<size_t>(End::Count), "a name for every End");
    return end < End::Count ? names[static_cast<size_t>(end)] : "?";
}
// open: the request still stands under the crew's own number (null: it does not).
inline End EndOf(bool on, Request const* open, int64_t now)
{
    if (!on)
        return End::SwitchedOff;
    if (!open)
        return End::Over;
    return open->end <= now ? End::TimeUp : End::None;
}

// Why one helper is not counted on any more.
enum class Lost : uint8_t { None, Offline, Taken, NoLanding, Strayed, Dead, Count };
inline char const* LostName(Lost lost)
{
    static char const* const names[] = { "-", "offline", "taken", "noLanding", "strayed", "dead" };
    static_assert(sizeof(names) / sizeof(names[0]) == static_cast<size_t>(Lost::Count), "a name for every Lost");
    return lost < Lost::Count ? names[static_cast<size_t>(lost)] : "?";
}
struct HelperFacts
{
    bool parked = false; // still waits on paper
    bool found = false;  // in the world, with its AI
    bool between = false; // two maps: not found, but it comes back
    uint32_t goneMs = 0; // not found for so long
    bool ours = false;   // parked: still parked. Awake: still holds our claim, and nobody else has one
    uint32_t landMs = 0; // parked: looked for a place to land for so long
    uint32_t farMs = 0;  // FarMs
    bool gaveUp = false; // MayRunBack said no
};
inline Lost LostOf(HelperFacts const& f)
{
    if (f.parked)
        return !f.ours ? Lost::Taken : f.landMs >= kNoLandMs ? Lost::NoLanding : Lost::None;
    if (!f.found)
        return f.goneMs >= (f.between ? OpenGroup::kBetweenMs : OpenGroup::kGoneMs) ? Lost::Offline : Lost::None;
    if (!f.ours)
        return Lost::Taken;
    return f.gaveUp ? Lost::Dead : f.farMs >= kFarMs ? Lost::Strayed : Lost::None;
}
struct Mate
{
    bool claimed = false;
    bool between = false; // two maps
    uint32_t goneMs = 0;
};
// Leaves this one the crew's party later, because another member is between two maps? The core does not find that one: out of a
// party of two it would stay a member of nothing (OpenGroup::BetweenMaps).
inline bool WaitsForMate(std::vector<Mate> const& crew, size_t self, bool inParty)
{
    for (size_t i = 0; i < crew.size(); ++i)
        if (inParty && i != self && crew[self].claimed && crew[i].claimed && crew[i].between && crew[i].goneMs < OpenGroup::kBetweenMs)
            return true;
    return false;
}
// A dead helper comes back while it is still worth it.
inline bool MayRunBack(Request const& r, int64_t now) { return r.end - now >= kWorthSeconds; }
// How long a helper is too far away. Only one that has been there: they land and walk in on any side. Stands still while it
// is dead or fights.
inline uint32_t FarMs(uint32_t farMs, uint32_t passedMs, bool arrived, float yards, bool free)
{
    if (!arrived || yards <= kFarYards)
        return 0;
    return free ? farMs + passedMs : farMs;
}

// ---- the walk and the wait ------------------------------------------------

// Each stops a little farther out than the one before it, so they do not stand in one another.
inline float ArriveYards(size_t place) { return 4.0f + 2.0f * static_cast<float>(place); }

enum class Step : uint8_t { None, Walk, Arrive, Hold };
struct StepFacts
{
    bool free = false;    // in the world, alive, out of combat
    bool arrived = false; // has been there
    bool walking = false; // our walk is still its trip
    bool rested = false;
    float yards = 0.0f;   // to the gather point
    float arriveYards = 0.0f;
};
inline Step StepOf(StepFacts const& f)
{
    if (!f.free)
        return Step::None;
    bool const waits = f.arrived && !f.walking;
    if (f.yards > f.arriveYards + (waits ? kStrayYards : 0.0f))
        return f.walking ? Step::None : Step::Walk;
    if (!waits)
        return Step::Arrive;
    return f.rested ? Step::Hold : Step::None;
}

// Is an enemy of the event where the helpers are? Near the gather point, or in a fight with one of them. "A player is near"
// is measured from the boss, and that one may start its walk a long way off.
inline bool IsHere(float yardsToGather, bool fightsHelper, Settings const& s)
{
    return fightsHelper || yardsToGather <= static_cast<float>(s.fightYards);
}
// May the helpers begin? They never start without a player: he is to win it with them.
inline bool MayFight(Request const& r, bool enemyHere) { return r.running && r.playerNear && enemyHere; }

// Once begun they do not hold back; when it is over (the boss went home) they wait for a player again.
inline bool IsFighting(bool before, bool mayFight, bool inCombat) { return mayFight || (before && inCombat); }

struct Enemy
{
    uint64_t guid = 0;
    bool alive = false;    // and found
    bool onHealer = false; // attacks the party's healer
    bool inCombat = false;
    bool here = true;      // IsHere
};
// Whom a helper attacks, or -1: nobody who is not here. enemies: as the event names them, the boss first. The boss first, but the damage dealers take
// what attacks the healer; the tank keeps the boss.
inline int TargetOf(std::vector<Enemy> const& enemies, Role role)
{
    int first = -1;
    for (size_t i = 0; i < enemies.size(); ++i)
    {
        if (!enemies[i].alive || !enemies[i].here)
            continue;
        if (first < 0)
            first = static_cast<int>(i);
        // first != 0: the boss is gone, so the tank helps the healer too.
        if (enemies[i].onHealer && (role != Role::Tank || first != 0))
            return static_cast<int>(i);
    }
    return first;
}
// The tank opens; the others come in once the enemy fights, or at once when there is no tank.
inline bool MayStrike(Role role, bool tankThere, bool enemyInCombat) { return role == Role::Tank || !tankThere || enemyInCombat; }

enum class Result : uint8_t { NoFight, Won, Lost };
inline char const* ResultName(Result r) { return r == Result::Won ? "won" : r == Result::Lost ? "lost" : "noFight"; }
inline Result ResultOf(bool fought, bool won) { return won ? Result::Won : fought ? Result::Lost : Result::NoFight; }
// After each look at the enemies: the first one (the boss) is dead, or all are. Bodies that are gone change nothing.
inline bool IsWon(bool before, bool firstDead, uint32_t dead, uint32_t alive)
{
    return firstDead || (dead && !alive) || (before && !alive);
}

// At the end: does this helper finish its fight first?
inline bool StillFinishes(bool inCombat, uint32_t endedMs) { return inCombat && endedMs < kFinishMs; }

struct Member
{
    bool there = false; // waits at the gather point
    bool tank = false;
    bool leads = false; // the party, now
};
// Who leads the party, or -1: not yet. The tank, as soon as it is there; without one the first who came.
inline int LeaderOf(std::vector<Member> const& crew, bool soon)
{
    int first = -1, leads = -1;
    uint32_t there = 0;
    bool tankComes = false;
    for (size_t i = 0; i < crew.size(); ++i)
    {
        if (!crew[i].there)
        {
            tankComes |= crew[i].tank;
            leads = crew[i].leads ? static_cast<int>(i) : leads; // away for a moment: it stays the leader
            continue;
        }
        ++there;
        first = first < 0 || crew[i].tank ? static_cast<int>(i) : first;
        leads = crew[i].leads ? static_cast<int>(i) : leads;
    }
    if (leads >= 0)
        return first >= 0 && crew[static_cast<size_t>(first)].tank ? first : leads;
    if (there < 2 || (tankComes && !soon))
        return -1;
    return first;
}
inline bool IsSoon(Request const& r, int64_t now) { return r.running || r.start - now <= kTankWaitSeconds; }

// ---- the log ----------------------------------------------------------------

inline char const* RoleName(Role role) { return role == Role::Tank ? "tank" : role == Role::Heal ? "heal" : "damage"; }

// One row in bot_events.csv for a helper that is picked, arrives or is let go. seconds: from the pick to the arrival, -1 not
// there yet. end: "-" while it helps.
struct RowFacts
{
    std::string event, bot;
    uint32_t number = 0, level = 0, cls = 0, deaths = 0;
    Side side = Side::None;
    Role role = Role::Damage;
    bool parked = false;
    int seconds = -1;
    std::string end = "-";
};
inline std::string RowText(RowFacts const& f)
{
    return "event=" + f.event + " number=" + std::to_string(f.number) + " bot=" + f.bot + " level=" + std::to_string(f.level) +
        " side=" + SideName(f.side) + " class=" + std::to_string(f.cls) + " role=" + RoleName(f.role) + " from=" +
        (f.parked ? "parked" : "awake") + " seconds=" + std::to_string(f.seconds) + " deaths=" + std::to_string(f.deaths) +
        " end=" + f.end;
}

inline std::string RequestText(Request const& r)
{
    return "event=" + r.name + " number=" + std::to_string(r.number) + " side=" + SideName(r.side) + " levels=" +
        std::to_string(r.levelFrom) + "-" + std::to_string(r.levelTo) + " wanted=" + std::to_string(r.wanted) + " atLeast=" +
        std::to_string(r.atLeast);
}

// One look for helpers: skipped counts the pool bots of the right side and level by the first reason they were not picked.
struct LookCount
{
    uint32_t skipped[static_cast<size_t>(Skip::Count)] = {}; // free: could be picked
    uint32_t canTank = 0, canHeal = 0;                       // of the free ones
};
inline std::string LookText(LookCount const& look)
{
    std::string text;
    for (size_t i = 0; i < static_cast<size_t>(Skip::Count); ++i)
        text += std::string(i ? " " : "") + SkipName(static_cast<Skip>(i)) + "=" + std::to_string(look.skipped[i]);
    return text + " canTank=" + std::to_string(look.canTank) + " canHeal=" + std::to_string(look.canHeal);
}

} // namespace EventHelp
} // namespace TortoiseBots
