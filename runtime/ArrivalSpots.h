#pragma once
// More landing points (AiPlayerbot.LivingSpotExtra, default 0): the travel nodes give a town only a few points out of
// sight, so bots woken for a player kept coming from the same corner. The first time a player is due bots at a place, the
// director looks for points beside its trainers, bankers, mailboxes and so on, and in a ring around a small town. Every
// point is checked once and joins the travel nodes as a landing point only: no bot walks to it. This header holds the
// settings, the rules and the pick; the world side is ArrivalPlaceStep in BotManager.cpp. World thread only.

#include "FarParkPolicy.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <functional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace TortoiseBots {
namespace ArrivalSpots {

constexpr float kApartYd = 15.0f;       // to the next landing point, travel nodes included
constexpr float kFloorYd = 2.0f;        // a point farther above or below the floor is not used
constexpr float kPathEndYd = 3.0f;      // the walk to the travel node must end this near it
constexpr float kLinkYd = 150.0f;       // a travel node farther off is not tried as the way in
constexpr size_t kLinkTries = 3;        // the nearest ones
constexpr float kStandMinYd = 3.0f, kStandMaxYd = 8.0f; // what is left of the 4 to 7 yd once the mesh moved the point
constexpr uint32_t kStandTries = 8;     // stand points tried per service, one a tick
constexpr uint32_t kRingTries = 6;      // points tried per ring point wanted
constexpr float kPlaceYd = 100.0f;      // a player this near the middle of a place gets that place
constexpr size_t kMaxPlaces = 256;      // at once; full: one that found no point makes room, else travel nodes only
constexpr size_t kMaxPoints = 6000;     // since the server start; full: no more
constexpr uint32_t kRestMs = FarPark::SightCheck::kStackMs; // a landing point rests this long, at any distance

// What a landing point stands at. None: a travel node (FarPark::Node::extra is 0).
enum class Kind : uint8_t { None, Trainer, Quest, Banker, Auctioneer, Innkeeper, Mailbox, Ring, Count };
constexpr std::array<char const*, static_cast<size_t>(Kind::Count)> kKindNames{
    "node", "trainer", "quest", "banker", "auctioneer", "innkeeper", "mailbox", "ring"};

inline char const* KindName(Kind kind)
{
    return kind < Kind::Count ? kKindNames[static_cast<size_t>(kind)] : "?";
}
inline Kind KindOf(std::string const& name) // None: no such kind
{
    for (size_t i = 1; i < kKindNames.size(); ++i)
        if (name == kKindNames[i])
            return static_cast<Kind>(i);
    return Kind::None;
}
inline uint32_t KindBit(Kind kind) { return 1u << static_cast<uint32_t>(kind); }
constexpr uint32_t kAllKinds = (1u << static_cast<uint32_t>(Kind::Count)) - 2; // not None

// Where a player looks at who is there: no landing with one within LivingSpotServiceYd, in sight or not.
inline bool Watched(Kind kind) { return kind == Kind::Trainer || kind == Kind::Banker || kind == Kind::Auctioneer; }

struct Conf
{
    bool on = false;
    uint32_t kinds = kAllKinds;
    float extraYd = 250.0f;
    float pickYd = 400.0f;
    float serviceYd = 100.0f;
    uint32_t ringCount = 12;
    float ringMinYd = 60.0f, ringMaxYd = 150.0f;
    uint32_t gapMinMs = 500, gapMaxMs = 3500;
    bool Allows(Kind kind) const { return kind == Kind::None || (kinds & KindBit(kind)); }
};

// "trainer, ring": those. Empty or "all": every kind. A text with no known kind in it: none.
inline uint32_t ReadKinds(std::string text)
{
    for (char& c : text)
        c = c == ',' || c == ';' ? ' ' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    std::istringstream in(text);
    uint32_t kinds = 0;
    bool any = false;
    for (std::string word; in >> word; any = true)
        if (word == "all")
            kinds |= kAllKinds;
        else if (Kind const kind = KindOf(word); kind != Kind::None)
            kinds |= KindBit(kind);
    return any ? kinds : kAllKinds;
}

// The numbers come clamped to their range; a minimum above its maximum counts as the maximum.
inline Conf ReadConf(int on, std::string const& kinds, int extraYd, int pickYd, int serviceYd, int ringCount, int ringMinYd,
    int ringMaxYd, int gapMinMs, int gapMaxMs)
{
    Conf conf;
    conf.on = on != 0;
    conf.kinds = ReadKinds(kinds);
    conf.extraYd = static_cast<float>(extraYd);
    conf.pickYd = static_cast<float>(pickYd);
    conf.serviceYd = static_cast<float>(serviceYd);
    conf.ringCount = static_cast<uint32_t>(ringCount);
    conf.ringMaxYd = static_cast<float>(ringMaxYd);
    conf.ringMinYd = static_cast<float>(std::min(ringMinYd, ringMaxYd));
    conf.gapMaxMs = static_cast<uint32_t>(gapMaxMs);
    conf.gapMinMs = static_cast<uint32_t>(std::min(gapMinMs, gapMaxMs));
    return conf;
}

inline std::string ConfText(Conf const& conf)
{
    std::string kinds;
    for (size_t i = 1; i < kKindNames.size(); ++i)
        if (conf.Allows(static_cast<Kind>(i)))
            kinds += (kinds.empty() ? "" : ",") + std::string(kKindNames[i]);
    auto const yd = [](float v) { return std::to_string(static_cast<int>(v)); };
    return std::string(conf.on ? "1" : "0") + " kinds=" + (kinds.empty() ? "none (no known kind in the list)" :
        conf.kinds == kAllKinds ? "all" : kinds) + " extraYd=" + yd(conf.extraYd) + " pickYd=" + yd(conf.pickYd) +
        " serviceYd=" + yd(conf.serviceYd) + " ring=" + std::to_string(conf.ringCount) + "@" + yd(conf.ringMinYd) + "-" +
        yd(conf.ringMaxYd) + " gapMs=" + std::to_string(conf.gapMinMs) + "-" + std::to_string(conf.gapMaxMs);
}

// The wait after a landing before the next one at that place, so that they come unevenly. underHalf (the crowd is under
// half its minimum): half as long.
inline uint32_t GapMs(Conf const& conf, uint32_t roll, bool underHalf)
{
    uint32_t const gap = conf.gapMinMs + roll % (conf.gapMaxMs - conf.gapMinMs + 1);
    return underHalf ? gap / 2 : gap;
}

// How many landings fit in ms at one place with that wait, on average: the wakes worth planning for it.
inline uint32_t LandingsIn(Conf const& conf, uint32_t ms, bool underHalf)
{
    uint64_t const twoGaps = uint64_t(conf.gapMinMs) + conf.gapMaxMs;
    if (!conf.on || !twoGaps)
        return UINT32_MAX;
    return static_cast<uint32_t>(uint64_t(ms) * (underHalf ? 4 : 2) / twoGaps) + 1;
}

// Why a point is left out, in the order asked.
enum class Drop : uint8_t { None, Mesh, Moved, Water, Floor, Wall, Close, Zone, NoNode, Path, Count };
constexpr std::array<char const*, static_cast<size_t>(Drop::Count)> kDropNames{
    "kept", "mesh", "moved", "water", "floor", "wall", "close", "zone", "noNode", "path"};

struct Candidate
{
    Kind kind = Kind::None;
    float x = 0, y = 0, z = 0, o = 0;   // the service
    uint32_t tries = 0;                 // stand points tried so far
};

struct Tally
{
    uint32_t tried = 0;                 // services and ring points, each once
    std::array<uint32_t, static_cast<size_t>(Drop::Count)> ends{};
    std::array<uint32_t, static_cast<size_t>(Kind::Count)> kept{};
    void Note(Kind kind, Drop end)
    {
        ++tried;
        ++ends[static_cast<size_t>(end)];
        if (end == Drop::None)
            ++kept[static_cast<size_t>(kind)];
    }
    uint32_t Kept() const { return ends[0]; }
    // "tried=31 kept=14 (trainer=5 ... ring=0) mesh=2 ... path=4"
    std::string Text() const
    {
        std::string text = "tried=" + std::to_string(tried) + " kept=" + std::to_string(Kept()) + " (";
        for (size_t i = 1; i < kept.size(); ++i)
            text += (i > 1 ? " " : "") + std::string(kKindNames[i]) + "=" + std::to_string(kept[i]);
        text += ")";
        for (size_t i = 1; i < ends.size(); ++i)
            text += " " + std::string(kDropNames[i]) + "=" + std::to_string(ends[i]);
        return text;
    }
};

struct Place
{
    uint32_t map = 0;
    float x = 0, y = 0, z = 0;          // where the first player due bots here stood
    std::string name;
    std::vector<Candidate> todo;        // services still to check, the last one next
    uint32_t ringWanted = 0;            // 0: no ring (a city)
    uint32_t ringTries = 0;             // left
    Tally tally;
    uint32_t sinceMs = 0;
    uint64_t maxStepUs = 0;
    bool done = false;
    bool waiting = false;               // no landing before nextMs
    uint32_t nextMs = 0;

    bool RingLeft() const { return ringTries && tally.kept[static_cast<size_t>(Kind::Ring)] < ringWanted; }
    void Wait(uint32_t nowMs, uint32_t gapMs)
    {
        waiting = gapMs != 0;
        nextMs = nowMs + gapMs;
    }
    bool Ready(uint32_t nowMs)
    {
        if (waiting && static_cast<int32_t>(nowMs - nextMs) >= 0)
            waiting = false;
        return !waiting;
    }
};

// The place a player stands in; places.size(): none yet.
inline size_t PlaceAt(std::vector<Place> const& places, uint32_t map, float x, float y)
{
    size_t best = places.size();
    float bestYd = kPlaceYd;
    for (size_t i = 0; i < places.size(); ++i)
        if (float const yd = Director::Dist2D(places[i].x, places[i].y, x, y); places[i].map == map && yd <= bestYd)
        {
            best = i;
            bestYd = yd;
        }
    return best;
}

inline float Dist3D(FarPark::Node const& n, float x, float y, float z)
{
    return std::sqrt((n.x - x) * (n.x - x) + (n.y - y) * (n.y - y) + (n.z - z) * (n.z - z));
}

// Is another landing point nearer than kApartYd? Floors count apart, as in the Undercity.
inline bool TooClose(std::vector<FarPark::Node> const& nodes, uint32_t map, float x, float y, float z)
{
    return std::any_of(nodes.begin(), nodes.end(), [&](FarPark::Node const& n) {
        return n.usable && n.map == map && Dist3D(n, x, y, z) < kApartYd; });
}

// The travel nodes to try as the way in from a point, nearest first.
inline std::vector<uint32_t> LinkNodes(std::vector<FarPark::Node> const& nodes, uint32_t map, float x, float y, float z)
{
    std::vector<std::pair<float, uint32_t>> found;
    for (uint32_t i = 0; i < nodes.size(); ++i)
        if (nodes[i].usable && !nodes[i].extra && nodes[i].map == map)
            if (float const yd = Dist3D(nodes[i], x, y, z); yd <= kLinkYd)
                found.emplace_back(yd, i);
    std::sort(found.begin(), found.end());
    std::vector<uint32_t> links;
    for (size_t i = 0; i < found.size() && i < kLinkTries; ++i)
        links.push_back(found[i].second);
    return links;
}

constexpr uint32_t kRollMax = 1000001; // the dice of FarPark::PickSpot: 0 to a million

// What the even pick refused and how it ended, for the minute line.
struct Counts
{
    uint32_t extra = 0, node = 0;       // landings picked at an extra point, at a travel node
    uint32_t fallback = 0;              // nothing fitted: today's rule was asked
    uint32_t used = 0;                  // a landing there less than kRestMs ago, or someone stands there
    uint32_t service = 0;               // a trainer, banker or auctioneer with a player within LivingSpotServiceYd
    uint32_t unseen = 0;                // refused by the sight check (its own reasons are on the flash line)
    uint32_t waits = 0;                 // gaps set
    bool Any() const { return extra || node || fallback || used || service || unseen || waits; }
};

struct Ask
{
    float x = 0, y = 0;                                 // the player
    std::function<bool(FarPark::Node const&)> placeOk;  // the zone and level rules
    std::function<bool(uint32_t)> taken;                // node index: used or taken, as SightRefused::stacked
    std::function<uint32_t(uint32_t)> roll;             // 0 to n - 1
    FarPark::Lander who;
    FarPark::SpotRecord const* record = nullptr;
    FarPark::SightCheck* sight = nullptr;               // null: every spot is LivingHiddenYd off
    FarPark::Take take = FarPark::Take::All;            // which spots, by their record
};

// AiPlayerbot.LivingSpotExtra: every spot within LivingSpotPickYd of the player has the same chance. Open spots go before
// slow ones and those before closed ones, as in FarPark::PickSpot. Null: none fits, ask that one (it leaves the extra
// points out, so the kRestMs of an extra point always holds).
inline FarPark::Spot const* PickEven(std::vector<FarPark::Spot> const& spots, std::vector<FarPark::Node> const& nodes,
    Conf const& conf, Ask const& ask, Counts& counts)
{
    using State = FarPark::SpotRecord::State;
    struct Choice { FarPark::Spot const* spot; State state; uint32_t failures; };
    std::vector<Choice> fit;
    for (FarPark::Spot const& s : spots)
    {
        FarPark::Node const& n = nodes[s.node];
        if (Director::Dist2D(n.x, n.y, ask.x, ask.y) > conf.pickYd || !conf.Allows(static_cast<Kind>(n.extra)) ||
            !ask.placeOk(n) || FarPark::TooDangerous(n, ask.who))
            continue;
        State const state = ask.record ? ask.record->StateOf(s.node) : State::Open;
        if (!FarPark::MayTake(ask.take, state))
            continue;
        fit.push_back({&s, state, state == State::Closed ? ask.record->Failures(s.node) : 0});
    }
    for (size_t i = fit.size(); i > 1; --i)
        std::swap(fit[i - 1], fit[ask.roll(static_cast<uint32_t>(i)) % i]);
    std::stable_sort(fit.begin(), fit.end(), [](Choice const& a, Choice const& b) {
        return a.state != b.state ? a.state < b.state : a.failures < b.failures; });
    for (Choice const& c : fit)
    {
        FarPark::Spot const& s = *c.spot;
        Kind const kind = static_cast<Kind>(nodes[s.node].extra);
        if (Watched(kind) && s.viewerYd < conf.serviceYd)
            ++counts.service;
        else if (ask.taken(s.node))
            ++counts.used;
        else if (ask.sight && ask.sight->Needed(s) && !ask.sight->Unseen(s.node, nodes[s.node]))
            ++counts.unseen;
        else
            return ++(kind == Kind::None ? counts.node : counts.extra), &s;
    }
    return ++counts.fallback, nullptr;
}

// The spot of one wake from one list: PickEven, and FarPark::PickSpot when that finds none (or with LivingSpotExtra off).
// closedLast (LivingNearSpotRecord 2): a closed spot near the player does not go before an open one farther out. Every open
// and slow spot is tried first, then the closed one with the fewest failures, near or far, an extra point or not.
inline FarPark::Spot const* Pick(std::vector<FarPark::Spot> const& spots, std::vector<FarPark::Node> const& nodes,
    Conf const& conf, Ask ask, bool closedLast, Counts& counts)
{
    using FarPark::Take;
    auto const even = [&]() { return conf.on ? PickEven(spots, nodes, conf, ask, counts) : nullptr; };
    auto const nearest = [&]()
    { return FarPark::PickSpot(spots, nodes, ask.placeOk, ask.roll(kRollMax), ask.who, ask.record, ask.sight, ask.take); };
    if (!closedLast || !ask.record)
    {
        FarPark::Spot const* const spot = even();
        return spot ? spot : nearest();
    }
    ask.take = Take::NotClosed;
    if (FarPark::Spot const* const spot = even())
        return spot;
    if (FarPark::Spot const* const spot = nearest())
        return spot;
    ask.take = Take::OnlyClosed;
    Counts const before = counts; // the wake is in fallback already
    FarPark::Spot const* const evenSpot = even();
    FarPark::Spot const* const farther = nearest();
    // PickSpot does not ask whether somebody has just landed there or stands there.
    if (evenSpot && (!farther || ask.taken(farther->node) ||
        ask.record->Failures(evenSpot->node) <= ask.record->Failures(farther->node)))
        return --counts.fallback, evenSpot;
    counts.extra = before.extra;
    counts.node = before.node;
    counts.fallback = before.fallback;
    return farther;
}

// "points=<n> places=<n> ..." for the minute line.
inline std::string CountsText(Counts const& c, size_t points, size_t places, size_t open)
{
    return "points=" + std::to_string(points) + " places=" + std::to_string(places) + " checking=" + std::to_string(open) +
        " extra=" + std::to_string(c.extra) + " node=" + std::to_string(c.node) + " fallback=" + std::to_string(c.fallback) +
        " used=" + std::to_string(c.used) + " service=" + std::to_string(c.service) + " sight=" + std::to_string(c.unseen) +
        " gaps=" + std::to_string(c.waits);
}

} // namespace ArrivalSpots
} // namespace TortoiseBots
