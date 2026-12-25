#pragma once
// Duel pairs outside the cities (AiPlayerbot.TownDuels, default 0): with a player (or a test anchor) near a marked
// spot, now and then two free pool bots walk there, stand apart, and one asks the other for a duel. This header is the
// pure part: the spot list, the settings' limits, who may be picked, and the log lines a test counts. The part that
// touches the game is TownDuelService.
//
// The numbers here are limits and stay in code; what may be tuned is in Settings (aiplayerbot.conf).

#include "FarParkPolicy.h"
#include "TestAnchor.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <string>
#include <vector>

namespace TortoiseBots {
namespace TownDuel {

constexpr uint32_t kMaxSpots = 16;
constexpr uint32_t kMaxFightMs = 3 * 60 * 1000;   // a longer duel is called off
constexpr uint32_t kMaxWalkMs = 3 * 60 * 1000;    // both must stand there by then
constexpr uint32_t kMaxAskMs = 20 * 1000;         // asked to started (the countdown is 3 s of it)
constexpr uint32_t kPlaceMs = 8 * 1000;           // the last steps to its own side of the spot
constexpr uint32_t kAfterMs = 2 * 60 * 1000;      // then what became of each bot is logged; not picked again before
constexpr uint32_t kSweepMs = 4 * 1000;           // late pet debuffs are looked for this long (the core's guard is 2 s)
constexpr uint32_t kRetryMs = 15 * 1000;          // no pair found: look again
constexpr uint32_t kNoPairLogMs = 5 * 60 * 1000;  // and say so this often per spot
constexpr uint32_t kLeaseMs = kMaxWalkMs + kPlaceMs + kMaxAskMs + kMaxFightMs + 60 * 1000; // backstop only
constexpr uint32_t kMinLevel = 10;
constexpr uint32_t kLevelGap = 3;
constexpr float kMinHealthPct = 90.0f;            // AcceptDuelAction turns a duel down below this
constexpr float kApartYards = 10.0f;
constexpr float kArriveYards = 8.0f;              // the travel walk stops up to 5 yd off its point
constexpr float kPlacedYards = 1.5f;

// Not yet looked at in game: taken from where bots stood and a check for flat, walkable ground 16 yd around.
constexpr char const* kDefaultSpots =
    "stormwind-gate|0 -9120 330 93.22;goldshire|0 -9422 89 57.22;orgrimmar-gate|1 1355 -4370 26.22";

struct Place
{
    std::string name;
    TestAnchor::Spot spot;
};
struct PlaceList
{
    std::vector<Place> entries;
    std::string error; // why there are none
};

// "<name>|<map x y z>;<name>|...". One bad entry and there is no list, as for the test anchors.
inline PlaceList ParsePlaces(std::string const& text)
{
    PlaceList off;
    if (text.find_first_not_of(" \t") == std::string::npos)
    {
        off.error = "empty";
        return off;
    }
    std::vector<std::string> const parts = TestAnchor::Split(text, ';');
    if (parts.size() > kMaxSpots)
    {
        off.error = std::to_string(parts.size()) + " entries, at most " + std::to_string(kMaxSpots);
        return off;
    }
    PlaceList list;
    for (std::string const& part : parts)
    {
        std::string const which = "entry " + std::to_string(list.entries.size() + 1) + ": ";
        std::vector<std::string> const fields = TestAnchor::Split(part, '|');
        if (fields.size() != 2)
        {
            off.error = which + "not name|map x y z";
            return off;
        }
        Place place;
        size_t const from = fields[0].find_first_not_of(" \t");
        if (from != std::string::npos)
            place.name = fields[0].substr(from, fields[0].find_last_not_of(" \t") - from + 1);
        place.spot = TestAnchor::Parse(fields[1]);
        if (!TestAnchor::NameOk(place.name))
            off.error = which + "bad name";
        else if (!place.spot.on)
            off.error = which + "bad spot";
        for (Place const& other : list.entries)
            if (other.name == place.name)
                off.error = which + "name used twice";
        if (!off.error.empty())
            return off;
        list.entries.push_back(place);
    }
    return list;
}

struct Settings
{
    bool on = false;
    uint32_t everySec = 300;
    uint32_t maxPairs = 1;
    uint32_t playerYards = 100;
    uint32_t pickYards = 200;
};

// A whole number within its limits; empty or not a number: the default.
inline uint32_t ReadNumber(std::string const& text, uint32_t fallback, uint32_t low, uint32_t high)
{
    char* end = nullptr;
    double const value = std::strtod(text.c_str(), &end);
    if (end == text.c_str() || !std::isfinite(value))
        return fallback;
    return static_cast<uint32_t>(std::min<double>(high, std::max<double>(low, value)));
}

inline Settings ReadSettings(std::string const& on, std::string const& every, std::string const& pairs,
    std::string const& playerYards, std::string const& pickYards)
{
    Settings s;
    s.on = std::atoi(on.c_str()) != 0;
    s.everySec = ReadNumber(every, s.everySec, 10, 86400);
    s.maxPairs = ReadNumber(pairs, s.maxPairs, 1, 5);
    s.playerYards = ReadNumber(playerYards, s.playerYards, 10, 1000);
    s.pickYards = ReadNumber(pickYards, s.pickYards, 20, 500);
    return s;
}

// The pause before a spot's next duel: half to one and a half times the setting, so on average the setting. roll: 0-1.
inline uint32_t PauseMs(uint32_t everySec, float roll)
{
    return static_cast<uint32_t>(static_cast<double>(everySec) * 1000.0 * (0.5 + roll));
}

inline float Distance2d(float x1, float y1, float x2, float y2)
{
    return std::sqrt((x1 - x2) * (x1 - x2) + (y1 - y2) * (y1 - y2));
}

// The two bots' own points, one on each side of the spot. turn: 0-1 of a full circle.
inline TestAnchor::Spot StandPoint(TestAnchor::Spot const& spot, float turn, int side)
{
    TestAnchor::Spot point = spot;
    float const angle = turn * 6.2831853f + (side ? 3.1415927f : 0.0f);
    point.x += std::cos(angle) * kApartYards * 0.5f;
    point.y += std::sin(angle) * kApartYards * 0.5f;
    return point;
}

// Why a pool bot in reach of the spot is not picked, the first that holds.
enum class Skip : uint8_t { None, Gone, Fighting, Grouped, Busy, NoTrip, Forced, Choosing, Order, NoDuel, Level, Health, Rested, Count };
inline char const* SkipName(Skip skip)
{
    static char const* const names[] =
        { "free", "gone", "fighting", "grouped", "busy", "noTrip", "forced", "choosing", "order", "noDuel", "level", "health",
          "rested" };
    return skip < Skip::Count ? names[static_cast<size_t>(skip)] : "?";
}

// Does its trip hold a bot back? Only one that matters: forced, or a leg of a guild order or meeting. Any other condition is
// just why the trip was chosen (nearly every trip has one): a duel may replace it, and the bot picks a new trip afterwards.
// Not while a search for the next one runs: its answer would replace the walk to the spot.
struct Trip
{
    bool found = false;    // it has a travel target at all
    bool forced = false;
    bool choosing = false; // TRAVEL_STATUS_PREPARE
    std::vector<std::string> conditions;
};
inline Skip SkipOfTrip(Trip const& trip)
{
    if (!trip.found)
        return Skip::NoTrip;
    if (trip.forced)
        return Skip::Forced;
    if (trip.choosing)
        return Skip::Choosing;
    return std::any_of(trip.conditions.begin(), trip.conditions.end(), FarPark::IsOrderCondition) ? Skip::Order : Skip::None;
}

struct Facts
{
    bool present = false;  // in the world, alive, awake (not far parked), not between maps, on a flight or a boat
    bool fighting = false;
    bool grouped = false;  // a group or an invite to one
    bool owned = false;    // hired, held by a run or a command, queued, trading, on a downtime errand
    Skip trip = Skip::None; // SkipOfTrip
    bool standing = false; // not eating, drinking or resting
    bool duels = false;    // plays along with duels ("duel" strategy, travels) and is in none; not hardcore
    bool rested = true;    // not in a duel pair in the last minutes
    uint32_t level = 0;
    float healthPct = 0.0f;
};

// minLevel: the level under which bots turn duels down (AcceptDuelAction), at least kMinLevel here.
inline Skip SkipOf(Facts const& f, uint32_t minLevel)
{
    if (!f.present)
        return Skip::Gone;
    if (f.fighting)
        return Skip::Fighting;
    if (f.grouped)
        return Skip::Grouped;
    if (f.owned)
        return Skip::Busy;
    if (f.trip != Skip::None)
        return f.trip;
    if (!f.duels)
        return Skip::NoDuel;
    if (f.level < std::max(minLevel, kMinLevel))
        return Skip::Level;
    if (!f.standing || f.healthPct < kMinHealthPct)
        return Skip::Health;
    if (!f.rested)
        return Skip::Rested;
    return Skip::None;
}

struct Candidate
{
    uint32_t guid = 0;
    uint32_t level = 0;
    uint32_t team = 0;
    float yards = 0.0f; // from the spot
};

// A first bot from the roll on, and the nearest one that fits it: the same side, at most kLevelGap levels apart.
inline bool ChoosePair(std::vector<Candidate> const& free, uint32_t roll, Candidate& first, Candidate& second)
{
    for (size_t i = 0; i < free.size(); ++i)
    {
        Candidate const& one = free[(roll + i) % free.size()];
        Candidate const* best = nullptr;
        for (Candidate const& other : free)
        {
            uint32_t const gap = one.level > other.level ? one.level - other.level : other.level - one.level;
            if (other.guid != one.guid && other.team == one.team && gap <= kLevelGap && (!best || other.yards < best->yards))
                best = &other;
        }
        if (best)
        {
            first = one;
            second = *best;
            return true;
        }
    }
    return false;
}

enum class Phase : uint8_t { Walk, Asked, Fight, After, Count };
inline char const* PhaseName(Phase phase)
{
    static char const* const names[] = { "walk", "asked", "fight", "after" };
    return phase < Phase::Count ? names[static_cast<size_t>(phase)] : "?";
}

// Why a pair was called off.
enum class Cancel : uint8_t
{
    None,
    SwitchedOff, // TownDuels set to 0
    Offline,     // one logged out
    Died,        // one died (of anything)
    Teleported,  // one is on its way elsewhere
    Claimed,     // a player, a run or another service took one
    Grouped,     // one joined a group or was invited
    Combat,      // one was attacked before the duel
    TripLost,    // something else gave one another trip
    WalkTimeout, // not both there in time
    LowHealth,   // one was under the health a bot accepts a duel with
    NoDuelArea,  // the ground there does not allow duels
    OtherDuel,   // one is in a duel with somebody else
    Refused,     // the core did not take the challenge
    NotAccepted, // no answer in time
    Declined,    // the other one said no
    TooLong,     // still fighting after kMaxFightMs
    Interrupted, // the core ended it without a winner
    Count
};
inline char const* CancelName(Cancel cancel)
{
    static char const* const names[] = { "none", "switchedOff", "offline", "died", "teleported", "claimed", "grouped",
        "combat", "tripLost", "walkTimeout", "lowHealth", "noDuelArea", "otherDuel", "refused", "notAccepted", "declined",
        "tooLong", "interrupted" };
    return cancel < Cancel::Count ? names[static_cast<size_t>(cancel)] : "?";
}

// What ends the pair for one of its bots. fighting: the duel is on, so combat is part of it.
struct State
{
    bool found = true, alive = true, moving = false /* between maps */, claimed = false, grouped = false, combat = false;
};
inline Cancel CancelOf(State const& h, bool fighting)
{
    if (!h.found)
        return Cancel::Offline;
    if (!h.alive)
        return Cancel::Died;
    if (h.moving)
        return Cancel::Teleported;
    if (h.claimed)
        return Cancel::Claimed;
    if (h.grouped)
        return Cancel::Grouped;
    if (h.combat && !fighting)
        return Cancel::Combat;
    return Cancel::None;
}

// The core takes the partner's own debuffs off when a duel ends, but not its pet's, and the loser stands there with 1
// health: once the core's 2 s without damage are over, a pet's poison would kill it. A pet that is gone counts as the
// partner's, since nothing tells any more; one that is still there and somebody else's does not.
struct Debuff
{
    bool positive = false, byPet = false, othersPet = false;
    std::time_t applied = 0;
};
inline bool IsDuelPetDebuff(Debuff const& d, std::time_t duelStart)
{
    return duelStart != 0 && !d.positive && d.byPet && !d.othersPet && d.applied >= duelStart;
}

// Who struck the blow a paired bot died of. Partner is the one that must never happen.
enum class Killer : uint8_t { None, Partner, Player, Creature, Self, Count };
inline char const* KillerName(Killer killer)
{
    static char const* const names[] = { "none", "partner", "player", "creature", "self" };
    return killer < Killer::Count ? names[static_cast<size_t>(killer)] : "?";
}

// The server log's lines (docs/server/settings/world-population.md has one of each). Every pair has one "picked" and
// ends with one "ended" or one "cancelled"; phase=fight on a "cancelled" is a duel that had started. So
// started = ended + cancelled phase=fight, and asked = started + cancelled phase=asked, once no pair is open.
inline std::string Line(char const* what, uint32_t id, std::string const& spot)
{
    return std::string("TortoiseBots: town duel ") + what + " id=" + std::to_string(id) + " spot=" + spot;
}
inline std::string PickedLine(uint32_t id, std::string const& spot, std::string const& a, uint32_t levelA,
    std::string const& b, uint32_t levelB, uint32_t yardsA, uint32_t yardsB)
{
    return Line("picked", id, spot) + " a=" + a + " b=" + b + " levels=" + std::to_string(levelA) + "/" +
        std::to_string(levelB) + " yards=" + std::to_string(yardsA) + "/" + std::to_string(yardsB);
}
inline std::string AskedLine(uint32_t id, std::string const& spot, std::string const& by, std::string const& to, uint32_t walkSec)
{
    return Line("asked", id, spot) + " by=" + by + " to=" + to + " walkSeconds=" + std::to_string(walkSec);
}
inline std::string StartedLine(uint32_t id, std::string const& spot, std::string const& by, std::string const& to, uint32_t waitSec)
{
    return Line("started", id, spot) + " by=" + by + " to=" + to + " waitSeconds=" + std::to_string(waitSec);
}
inline std::string EndedLine(uint32_t id, std::string const& spot, std::string const& winner, std::string const& loser, bool fled,
    uint32_t seconds, uint32_t petDebuffs)
{
    return Line("ended", id, spot) + " winner=" + winner + " loser=" + loser + " how=" + (fled ? "fled" : "won") +
        " seconds=" + std::to_string(seconds) + " petDebuffs=" + std::to_string(petDebuffs);
}
// Pet debuffs taken off that no "ended" line counts: after it, or of a duel that was called off. Never with 0.
inline std::string DebuffsLine(uint32_t id, std::string const& spot, uint32_t petDebuffs)
{
    return Line("debuffs", id, spot) + " petDebuffs=" + std::to_string(petDebuffs);
}
// accepted: the other one had said yes, whether or not the countdown was over.
inline std::string CancelledLine(uint32_t id, std::string const& spot, std::string const& a, std::string const& b,
    Cancel reason, std::string const& who, Phase phase, uint32_t seconds, bool accepted)
{
    return Line("cancelled", id, spot) + " a=" + a + " b=" + b + " reason=" + CancelName(reason) + " who=" +
        (who.empty() ? "-" : who) + " phase=" + PhaseName(phase) + " seconds=" + std::to_string(seconds) +
        " accepted=" + (accepted ? "1" : "0");
}
// killerName "-": nobody (a fall, drowning).
inline std::string DeathLine(uint32_t id, std::string const& spot, std::string const& bot, Phase phase, Killer killer, std::string const& killerName)
{
    return Line("death", id, spot) + " bot=" + bot + " phase=" + PhaseName(phase) + " killer=" + KillerName(killer) +
        " name=\"" + (killerName.empty() ? "-" : killerName) + "\"";
}

// What became of a bot kAfterMs after its duel. Offline or dead: the rest is "-".
struct AfterFacts
{
    bool found = false, alive = false, goal = false /* has a travel goal */, combat = false, duel = false;
    uint32_t movedYards = 0; // from where the duel ended
    uint32_t healthPct = 0;
};
inline std::string AfterLine(uint32_t id, std::string const& spot, std::string const& bot, AfterFacts const& f)
{
    std::string const line = Line("after", id, spot) + " bot=" + bot + " state=" + (!f.found ? "offline" : f.alive ? "alive" : "dead");
    if (!f.found || !f.alive)
        return line + " movedYards=- goal=- combat=- duel=- health=-";
    return line + " movedYards=" + std::to_string(f.movedYards) + " goal=" + (f.goal ? "1" : "0") + " combat=" +
        (f.combat ? "1" : "0") + " duel=" + (f.duel ? "1" : "0") + " health=" + std::to_string(f.healthPct);
}
// skipped: how many pool bots in reach each Skip held back; the first is the free ones (no two of them fit).
inline std::string NoPairLine(std::string const& spot, uint32_t const (&skipped)[static_cast<size_t>(Skip::Count)])
{
    std::string line = "TortoiseBots: town duel no pair spot=" + spot;
    for (size_t i = 0; i < static_cast<size_t>(Skip::Count); ++i)
        line += std::string(" ") + SkipName(static_cast<Skip>(i)) + "=" + std::to_string(skipped[i]);
    return line;
}

} // namespace TownDuel
} // namespace TortoiseBots
