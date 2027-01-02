#pragma once
// Test anchor (WOW Desktop 2026-12-19: rounds with no real player online): AiPlayerbot.TestAnchor = "<map> <x> <y> <z>"
// (default empty = off, read once) stands in for one real player at that spot on a continent map: the pool scan's
// player spots (near-first, passive wake, LOD distance band, M-near), PlayerbotAI::HasPlayerNearby (activity, the
// MinimalMove hop) and the director's player zones (zone from the position). Logged at start:
// "test anchor on: map= zone= x= y= z=". Never for a live server with players.
// AiPlayerbot.TestAnchorList: up to 8 anchors at once, each with a name, a city and a town spot, in place of the single
// one; AiPlayerbot.TestAnchorListHop lets them hop between the two, one after another (HopClock). A 4th field gives an
// anchor its own number of minutes between hops.

#include <cstddef>
#include <cstdint>
#include <sstream>
#include <string>
#include <vector>

namespace TortoiseBots {
namespace TestAnchor {

constexpr uint32_t kGuidLow = 0xFFFFFFFFu; // the first anchor's id in the player spots (no character has it)
constexpr uint32_t kMaxAnchors = 8;        // as many as the core's array (Map.cpp SetCellAnchorSpot)
constexpr size_t kMaxNameLen = 24;

// An anchor's id where players go by guidLow. The first keeps its two old ones: 0 for the director (trips, wakes,
// donors, near=) and kGuidLow in the pool scan's player spots. The others have one id for both, below kGuidLow.
inline uint32_t SpotId(uint32_t index) { return kGuidLow - index; }
inline uint32_t DirectorId(uint32_t index) { return index ? SpotId(index) : 0; }
inline bool IsAnchorId(uint32_t id) { return !id || id > kGuidLow - kMaxAnchors; }
inline uint32_t IndexOf(uint32_t anchorId) { return anchorId ? kGuidLow - anchorId : 0; } // of an IsAnchorId() id

// The index of the test anchor a far-parked bot was woken for, -1 for a real player or nobody. Only a wake for a player
// (near, air) is for someone: the others (claimed, switched off) pass player 0 too, which is also the first anchor's DirectorId.
inline int OfWake(std::string const& how, uint32_t playerId)
{
    return (how == "near" || how == "air") && IsAnchorId(playerId) ? static_cast<int>(IndexOf(playerId)) : -1;
}

struct Spot
{
    bool on = false;
    uint32_t map = 0;
    float x = 0.0f, y = 0.0f, z = 0.0f;
};

// "<map> <x> <y> <z>"; anything else (empty, missing or extra fields) is off.
inline Spot Parse(std::string const& text)
{
    Spot spot;
    std::istringstream in(text);
    long map = -1;
    if (!(in >> map >> spot.x >> spot.y >> spot.z) || map < 0)
        return Spot{};
    std::string rest;
    if (in >> rest)
        return Spot{};
    spot.map = static_cast<uint32_t>(map);
    spot.on = true;
    return spot;
}

struct Entry
{
    std::string name; // empty: the single anchor (AiPlayerbot.TestAnchor)
    Spot spot[2];     // 0 city (home), 1 town (hop)
    uint32_t hopMin = 0; // its own minutes between hops, 0: TestAnchorListHop's
};
struct List
{
    std::vector<Entry> entries;
    std::string error; // why there are none
};

inline std::vector<std::string> Split(std::string const& text, char by)
{
    std::vector<std::string> parts(1);
    for (char const c : text)
        if (c == by)
            parts.emplace_back();
        else
            parts.back() += c;
    return parts;
}

// Letters, digits, _ and - only: the name goes into log fields.
inline bool NameOk(std::string const& name)
{
    if (name.empty() || name.size() > kMaxNameLen)
        return false;
    for (char const c : name)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return false;
    return true;
}

// "[1-9][0-9]*", at most 1440 (a day); 0: not that.
inline uint32_t ParseMinutes(std::string const& text)
{
    std::istringstream in(text);
    std::string word, rest;
    if (!(in >> word) || in >> rest || word.size() > 4)
        return 0;
    uint32_t minutes = 0;
    for (char const c : word)
    {
        if (c < '0' || c > '9')
            return 0;
        minutes = minutes * 10 + static_cast<uint32_t>(c - '0');
    }
    return minutes <= 1440 ? minutes : 0;
}

// "<name>|<city: map x y z>|<town: map x y z>[|<minutes between hops>];<name>|...". One bad entry and there is no list: a test must not run at
// other places than it was asked to.
inline List ParseList(std::string const& text)
{
    List off;
    if (text.find_first_not_of(" \t") == std::string::npos)
    {
        off.error = "empty";
        return off;
    }
    std::vector<std::string> const parts = Split(text, ';');
    if (parts.size() > kMaxAnchors)
    {
        off.error = std::to_string(parts.size()) + " entries, at most " + std::to_string(kMaxAnchors);
        return off;
    }
    List list;
    for (std::string const& part : parts)
    {
        std::string const which = "entry " + std::to_string(list.entries.size() + 1) + ": ";
        std::vector<std::string> const fields = Split(part, '|');
        if (fields.size() != 3 && fields.size() != 4)
        {
            off.error = which + "not name|city|town";
            return off;
        }
        Entry entry;
        size_t const from = fields[0].find_first_not_of(" \t");
        if (from != std::string::npos)
            entry.name = fields[0].substr(from, fields[0].find_last_not_of(" \t") - from + 1);
        entry.spot[0] = Parse(fields[1]);
        entry.spot[1] = Parse(fields[2]);
        if (fields.size() == 4)
            entry.hopMin = ParseMinutes(fields[3]);
        if (!NameOk(entry.name))
            off.error = which + "bad name";
        else if (!entry.spot[0].on)
            off.error = which + "bad city spot";
        else if (!entry.spot[1].on)
            off.error = which + "bad town spot";
        else if (fields.size() == 4 && !entry.hopMin)
            off.error = which + "bad hop minutes";
        for (Entry const& other : list.entries)
            if (other.name == entry.name)
                off.error = which + "name used twice";
        if (!off.error.empty())
            return off;
        list.entries.push_back(entry);
    }
    return list;
}

// One listed anchor's hops: every `minutes` (or its own number), the first after its share of `minutes`, so the anchors
// take turns. Anchors with their own number stay on their offset: 8 min next to 4 min still never hops in the same turn.
struct HopClock
{
    uint32_t minutes = 0; // the running schedule's, 0: none
    uint32_t dueMs = 0;
    uint32_t stepMin = 0; // between its hops

    static uint32_t FirstMs(uint32_t index, uint32_t count, uint32_t minutes)
    {
        return count ? static_cast<uint32_t>(static_cast<uint64_t>(minutes) * 60000u * index / count) : 0;
    }
    // asked: TestAnchorListHop now (another number starts anew from now). True: go to the other spot. At 0 an anchor in
    // its town goes home at its next hop time and stays. own: this anchor's own minutes, 0: `asked`.
    bool Due(uint32_t nowMs, uint32_t index, uint32_t count, uint32_t asked, bool inTown, uint32_t own = 0)
    {
        if (asked && asked != minutes)
        {
            minutes = asked;
            stepMin = own ? own : asked;
            dueMs = nowMs + FirstMs(index, count, asked);
        }
        if (!asked && !inTown)
            minutes = 0;
        if (!minutes || static_cast<int32_t>(nowMs - dueMs) < 0)
            return false;
        while (static_cast<int32_t>(nowMs - dueMs) >= 0)
            dueMs += stepMin * 60000u;
        return true;
    }
};

// Did this player's near demand (shortBy) go short in a pass because the budget ran out? given: the bots steered to it
// or planned to wake for it; used: all of the pass's. A pass with no budget at all is noBudget instead.
// A demand that got the whole budget itself is not starved: the budget is just smaller than what it is short.
inline bool Starved(uint32_t shortBy, uint32_t given, uint32_t used, uint32_t budget)
{
    return budget && used >= budget && used > given && shortBy > given;
}

// Since the minute line, per listed anchor. Parks and bounces are of the bots a near wake landed for it.
struct Tally
{
    uint32_t wakes = 0, parks = 0, bounce = 0, bounceMoved = 0, noBudget = 0, starved = 0;
    // How the wakes landed (EmptyTown::Via), and the times that nothing fitted. The director asks once a pass per side.
    uint32_t viaNormal = 0, viaWide = 0, viaNear = 0, viaAir = 0, viaNone = 0;
};

// lit= split up: the bots woken for the anchor that are awake and not within its near radius now.
struct Awake
{
    uint32_t walkIn = 0;     // on the way to it
    uint32_t leftAgain = 0;  // arrived, and out of the radius since
    uint32_t failedWalk = 0; // its walk ended dead, lost or expired
    uint32_t other = 0;      // none of these: its walk was called off (the anchor hopped, the bot was claimed)
};
inline void CountAwake(Awake& a, bool enRoute, bool failedWalk, bool arrived)
{
    ++(enRoute ? a.walkIn : failedWalk ? a.failedWalk : arrived ? a.leftAgain : a.other);
}

// What the bots within the radius have as their goal now, woken for the anchor or not.
struct Doing
{
    uint32_t bank = 0, auction = 0, mail = 0, trainer = 0, inn = 0, quest = 0, other = 0, none = 0;
};
// kind: a city routine spot's (banker, ...) or a travel purpose's name (AH, QuestGiver, ...); active: it has a goal.
inline void CountDoing(Doing& d, bool active, std::string const& kind)
{
    ++(!active ? d.none : kind == "banker" ? d.bank : kind == "auctioneer" || kind == "AH" ? d.auction :
        kind == "mailbox" || kind == "Mail" ? d.mail : kind == "trainer" || kind == "Trainer" ? d.trainer :
        kind == "innkeeper" ? d.inn : kind == "quest" || kind.compare(0, 5, "Quest") == 0 ? d.quest : d.other);
}

// "test anchor minute name= at=city|town near= wakes= parks= bounce= bounceMoved= lit= noBudget= starved= walkIn=
// leftAgain= failedWalk= otherAwake= doBank= doAuction= doMail= doTrainer= doInn= doQuest= doOther= doNone=
// viaNormal= viaWide= viaNear= viaAir= viaNone="
// bots: within the near radius at the director's last pass, "-" if it did not count this anchor then (no zone there).
// lit: bots woken for it, at any of its spots, that are still awake. walkIn to otherAwake: those of them outside the
// radius when the line is written. do*: every bot inside it then. near is up to a director pass older, so neither
// has to add up with it.
inline std::string MinuteLine(std::string const& name, bool inTown, uint32_t const* bots, uint32_t lit, Tally const& t,
    Awake const& a, Doing const& d)
{
    return "test anchor minute name=" + name + " at=" + (inTown ? "town" : "city") + " near=" +
        (bots ? std::to_string(*bots) : "-") + " wakes=" + std::to_string(t.wakes) + " parks=" + std::to_string(t.parks) +
        " bounce=" + std::to_string(t.bounce) + " bounceMoved=" + std::to_string(t.bounceMoved) + " lit=" +
        std::to_string(lit) + " noBudget=" + std::to_string(t.noBudget) + " starved=" + std::to_string(t.starved) +
        " walkIn=" + std::to_string(a.walkIn) + " leftAgain=" + std::to_string(a.leftAgain) + " failedWalk=" +
        std::to_string(a.failedWalk) + " otherAwake=" + std::to_string(a.other) + " doBank=" + std::to_string(d.bank) +
        " doAuction=" + std::to_string(d.auction) + " doMail=" + std::to_string(d.mail) + " doTrainer=" +
        std::to_string(d.trainer) + " doInn=" + std::to_string(d.inn) + " doQuest=" + std::to_string(d.quest) +
        " doOther=" + std::to_string(d.other) + " doNone=" + std::to_string(d.none) +
        " viaNormal=" + std::to_string(t.viaNormal) + " viaWide=" + std::to_string(t.viaWide) +
        " viaNear=" + std::to_string(t.viaNear) + " viaAir=" + std::to_string(t.viaAir) + " viaNone=" + std::to_string(t.viaNone);
}

// The configured anchors, each at the spot it stands on now (BotManager.cpp; any thread may read them). index < Count().
uint32_t Count(); // 0 while they sleep
// The quiet world of the walk test: nobody counts the anchors and no bot is woken for them, as if there were none. Their
// spots stay, so a number from before is still good in Get. Set on the world thread; any thread may ask Count.
void Sleep(bool asleep);
Spot const& Get(uint32_t index);

} // namespace TestAnchor
} // namespace TortoiseBots
