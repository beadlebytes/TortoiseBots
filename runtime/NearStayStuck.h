#pragma once

// LivingNearStayStranded, a bot in the capital with no path to any city spot from the place it stands at.
// The cure: a hop nobody sees to the nearest floor point around it that has a path to a spot the bot just failed to reach
// (another spot can lie on the same cut-off ground, so a path to it proves nothing); if no point has one, the old rescue. Pure rules: no game objects here, the caller passes floor, sight and path in. Tests: test_near_stay_policy.

#include "NearStayPolicy.h"

namespace TortoiseBots
{
namespace NearStay
{
constexpr float kStuckMovedYd = 8.0f;    // further than this and it is another place
constexpr float kStuckFloorYd = 10.0f;   // ... and so is another floor
constexpr float kViewerYd = 25.0f;       // no hop with a viewer this close, seen or not
constexpr float kViewerSightYd = 150.0f; // sight counts for viewers this far off, or as far as the server shows things
constexpr float kEyeYd = 2.0f;           // a viewer's eye above its feet
constexpr float kBodyYd[] = {0.5f, 1.0f, 2.0f}; // one clear line to any of these heights and the bot is seen
constexpr uint32_t kViewerCheckMs = 10 * 1000;  // refused because of a viewer: asked again this often
constexpr uint32_t kRingPauseMs = 60 * 1000;    // from one ring search of a bot to its next
constexpr uint32_t kRingAngles = 12;
constexpr float kRingYd[] = {4.0f, 8.0f, 12.0f, 16.0f, 20.0f};
constexpr uint32_t kRingPoints = kRingAngles * (sizeof(kRingYd) / sizeof(kRingYd[0]));
constexpr float kRingMaxYd = 24.0f;      // the navmesh may move a point outwards: this far at most
constexpr float kRingFloorYd = 8.0f;     // ... and this far up or down
constexpr float kRingApartYd = 1.0f;     // two points closer than this are one
constexpr uint32_t kRingSearches = 60;   // path searches per ring search
constexpr uint32_t kRingTurnSearches = 4; // ... and per bot turn
constexpr uint32_t kRingTurnPoints = 15; // points looked at per bot turn
constexpr size_t kRingKept = 8;          // points with a path kept for when the viewer is gone
constexpr size_t kTargetTries = 3;       // spots asked for a stand point, per point

// --- who sees it ---

// Unknown: the check could not be made (no map, no floor height, no coordinates).
enum class Sight : uint8_t { Hidden, Seen, Unknown };
enum class Unseen : uint8_t { Ok, Close, Seen };
inline char const* UnseenName(Unseen u)
{
    return u == Unseen::Close ? "near" : u == Unseen::Seen ? "seen" : "-";
}
// One place. yds: how far off each viewer is; sight(i) is asked for those in range only.
template <class F>
Unseen UnseenAt(std::vector<float> const& yds, float sightYd, F&& sight)
{
    for (float const yd : yds)
        if (!(yd > kViewerYd))
            return Unseen::Close;
    for (size_t i = 0; i < yds.size(); ++i)
        if (yds[i] <= sightYd && sight(i) != Sight::Hidden)
            return Unseen::Seen;
    return Unseen::Ok;
}
// Where it leaves and where it lands: one bad end is enough.
inline Unseen UnseenBoth(Unseen from, Unseen to) { return from != Unseen::Ok ? from : to; }

// --- the ring ---

struct RingPoint
{
    float x = 0.0f, y = 0.0f, z = 0.0f;
};
// The i-th point around x, y, near to far.
inline void RingXY(uint32_t i, float x, float y, float& outX, float& outY)
{
    float const yd = kRingYd[i / kRingAngles];
    float const angle = (i % kRingAngles) * 6.2831853f / kRingAngles;
    outX = x + std::cos(angle) * yd;
    outY = y + std::sin(angle) * yd;
}

enum class StuckStep : uint8_t
{
    None,   // not stuck
    Search, // looks for a ring point, a few per turn
    Hop,    // has one, for the next serial turn
    Wait,   // has some, but a viewer is in the way
    Rescue, // has none: the old rescue, in the next serial turn
    Done    // nothing more to try at this place
};

struct Stuck
{
    // The place, and the city spots it has no path to from there.
    bool placed = false;
    uint32_t map = 0;
    float x = 0.0f, y = 0.0f, z = 0.0f;
    std::set<uint32_t> spots;

    StuckStep step = StuckStep::None;
    uint32_t cursor = 0;              // the next ring point
    size_t second = 0;                // the next of refused to search a path from
    std::vector<RingPoint> points;    // on the floor and apart from each other
    std::vector<RingPoint> refused;   // ... where a viewer was in the way
    std::vector<RingPoint> kept;      // ... with a path
    RingPoint hop;
    Unseen why = Unseen::Ok;          // what is in the way
    uint32_t searches = 0;
    uint32_t searchUs = 0;
    uint32_t checkMs = 0;             // Wait: last looked
    bool noneLogged = false;

    // These outlive the place.
    bool ringed = false;              // it has searched a ring, begun at ringMs
    uint32_t ringMs = 0;
    bool hopped = false;              // hopped at hopMs, and the next path is still to come
    uint32_t hopMs = 0;

    bool At(uint32_t m, float px, float py, float pz) const
    {
        return placed && m == map && std::hypot(px - x, py - y) <= kStuckMovedYd && std::fabs(pz - z) <= kStuckFloorYd;
    }
    bool On() const { return step != StuckStep::None; }
    // Does it still work on the cure, so that no walk may take the bot away?
    bool Working() const { return step == StuckStep::Search || step == StuckStep::Hop || step == StuckStep::Rescue; }

    void Clear()
    {
        Stuck fresh;
        fresh.ringed = ringed;
        fresh.ringMs = ringMs;
        fresh.hopped = hopped;
        fresh.hopMs = hopMs;
        *this = std::move(fresh);
    }
    void PlaceAt(uint32_t m, float px, float py, float pz)
    {
        if (At(m, px, py, pz))
            return;
        Clear();
        placed = true;
        map = m;
        x = px;
        y = py;
        z = pz;
    }
    // No path from here to this spot. True for a spot that is new at this place: only those count for the streak.
    bool NoPath(uint32_t m, float px, float py, float pz, uint32_t spotId)
    {
        PlaceAt(m, px, py, pz);
        return spots.insert(spotId).second;
    }
    void Begin()
    {
        if (!On())
            step = StuckStep::Search;
    }
    // Is there work for this turn? A search begins 60 s after the last one at the earliest.
    bool Due(uint32_t nowMs) const
    {
        switch (step)
        {
            case StuckStep::Search: return cursor || !ringed || SinceMs(ringMs, nowMs) >= kRingPauseMs;
            case StuckStep::Hop:
            case StuckStep::Rescue: return true;
            case StuckStep::Wait: return SinceMs(checkMs, nowMs) >= kViewerCheckMs;
            default: return false;
        }
    }
};

// On the floor the bot stands on, near enough, and not one it has already.
inline bool MayTakePoint(Stuck const& s, RingPoint const& p)
{
    float const yd = std::hypot(p.x - s.x, p.y - s.y);
    if (!(yd >= kRingApartYd && yd <= kRingMaxYd && std::fabs(p.z - s.z) <= kRingFloorYd))
        return false;
    for (RingPoint const& other : s.points)
        if (std::hypot(p.x - other.x, p.y - other.y) < kRingApartYd && std::fabs(p.z - other.z) < 2.0f)
            return false;
    return true;
}
// The spot the turn-th point of a ring needs a path to: a spot the bot failed to reach from here, a different one for each
// point, because one spot alone may be out of reach from everywhere. A spot without a stand point is passed over. Only when
// none of the failed ones has a stand point: one of the others, in the order given. At most kTargetTries of each are asked.
// Null when none of those has one. stand(target): does it have a place to stand?
template <class Target, class Stand>
Target const* HopTarget(std::vector<Target> const& failed, std::vector<Target> const& others, uint32_t turn, Stand&& stand)
{
    for (size_t i = 0; i < failed.size() && i < kTargetTries; ++i)
    {
        Target const& target = failed[(turn + i) % failed.size()];
        if (stand(target))
            return &target;
    }
    for (size_t i = 0; i < others.size() && i < kTargetTries; ++i)
        if (stand(others[i]))
            return &others[i];
    return nullptr;
}
// The first kept point nobody sees, else wait. No path searches.
template <class Rule>
void PickKept(Stuck& s, uint32_t nowMs, Rule&& rule)
{
    s.checkMs = nowMs;
    s.step = StuckStep::Wait;
    for (size_t i = 0; i < s.kept.size(); ++i)
    {
        Unseen const u = rule(s.kept[i]);
        if (u == Unseen::Ok)
        {
            s.hop = s.kept[i];
            s.why = u;
            s.step = StuckStep::Hop;
            return;
        }
        if (!i)
            s.why = u;
    }
}
// One turn of the search, near to far, the cheap checks first: floor(i, p), rule(p), path(p). The first point that passes
// all three ends it. A point a viewer is in the way of gets its path search after the ring, to be kept if it has one.
// over(): the turn's time is used up. At least one point is looked at per turn, so it ends.
template <class Floor, class Rule, class Path, class Over>
void SearchRing(Stuck& s, uint32_t nowMs, Floor&& floor, Rule&& rule, Path&& path, Over&& over)
{
    if (!s.cursor)
    {
        s.ringed = true;
        s.ringMs = nowMs;
    }
    uint32_t looked = 0, searched = 0;
    auto const hasPath = [&](RingPoint const& p)
    {
        ++s.searches;
        ++searched;
        return path(p);
    };
    while (s.step == StuckStep::Search)
    {
        if (looked >= kRingTurnPoints || searched >= kRingTurnSearches || (looked && over()))
            return;
        ++looked;
        if (s.cursor < kRingPoints)
        {
            RingPoint p;
            if (!floor(s.cursor++, p) || !MayTakePoint(s, p))
                continue;
            s.points.push_back(p);
            if (rule(p) != Unseen::Ok)
                s.refused.push_back(p);
            else if (s.searches < kRingSearches && hasPath(p))
            {
                s.hop = p;
                s.step = StuckStep::Hop;
            }
        }
        else if (s.second < s.refused.size() && s.searches < kRingSearches && s.kept.size() < kRingKept)
        {
            RingPoint const p = s.refused[s.second++];
            if (hasPath(p))
                s.kept.push_back(p);
        }
        else if (s.kept.empty())
            s.step = StuckStep::Rescue;
        else
            PickKept(s, nowMs, rule);
    }
}
// The check right before the teleport said no. The point has a path, so it is kept; the rest of the ring comes first.
inline void HopRefused(Stuck& s, Unseen why, uint32_t nowMs)
{
    bool known = false;
    for (RingPoint const& p : s.kept)
        known = known || (p.x == s.hop.x && p.y == s.hop.y && p.z == s.hop.z);
    if (!known)
        s.kept.push_back(s.hop);
    s.why = why;
    s.checkMs = nowMs;
    s.step = s.cursor < kRingPoints ? StuckStep::Search : StuckStep::Wait;
}

// info2 of NearStayStranded. yd: how far it hopped, viewerYd: how far off the nearest viewer is, both -1 for none.
inline std::string StuckText(Stuck const& s, float yd, float viewerYd, char const* why, std::string const& city)
{
    char text[200];
    std::snprintf(text, sizeof(text), "%.1f,%.1f,%.1f spots=%u yd=%.0f viewer=%.0f searches=%u ms=%.1f why=%s city=", s.x, s.y, s.z,
        static_cast<unsigned>(s.spots.size()), yd, viewerYd, s.searches, s.searchUs / 1000.0f, why);
    return text + Word(city);
}
} // namespace NearStay
} // namespace TortoiseBots
