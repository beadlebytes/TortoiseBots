#pragma once
// Towns where no parked bot could land (AiPlayerbot.LivingEmptyTown, default 0): every hidden spot is too high, too far or
// too near. Only when the normal list is empty, in this order: spots farther out and higher, spots nearer than
// LivingHiddenYd that nobody can see (the wake checks that, never the planner), a gryphon. The planner and the wake ask the
// same function. A town with a normal spot is not touched. A spot that AiPlayerbot.LivingNearSpotRecord closed is in neither
// list of an empty town, so the next way in is tried; only a town with normal spots uses a closed one as its last resort.
// World thread only.

#include "FarParkPolicy.h"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace TortoiseBots {
namespace EmptyTown {

enum class Via : uint8_t { Normal, Wide, Nearer, Air, None };

inline char const* ViaName(Via via)
{
    switch (via)
    {
        case Via::Normal: return "normal";
        case Via::Wide: return "wide";
        case Via::Nearer: return "near";
        case Via::Air: return "air";
        default: return "none";
    }
}

struct Conf
{
    bool on = false;
    float heightYd = 80;         // a wide spot may be this far above or below the player; 0: any height
    float spotYd = 900;          // ... this far away
    float routeYd = 1500;        // ... with a walk in this long, if the trip time allows it
    uint32_t retryMs = 45 * 1000; // after a wake that found every nearer spot in view
};

inline Conf ReadConf(int on, int heightYd, int spotYd, int routeYd, int retrySec)
{
    Conf c;
    c.on = on != 0;
    c.heightYd = static_cast<float>(std::clamp(heightYd, 0, 5000));
    c.spotYd = static_cast<float>(std::clamp(spotYd, 600, 3000));
    c.routeYd = static_cast<float>(std::clamp(routeYd, 1000, 5000));
    c.retryMs = static_cast<uint32_t>(std::clamp(retrySec, 0, 3600)) * 1000;
    return c;
}

inline std::string ConfText(Conf const& c)
{
    return std::string(c.on ? "1" : "0") + " heightYd=" + std::to_string(static_cast<int>(c.heightYd)) +
        " yd=" + std::to_string(static_cast<int>(c.spotYd)) + " routeYd=" + std::to_string(static_cast<int>(c.routeYd)) +
        " retrySec=" + std::to_string(c.retryMs / 1000);
}

constexpr float kRunYdPerSec = 7.0f;               // on foot
constexpr uint32_t kDefaultTripMs = 20 * 60 * 1000; // LivingNearTripSec 0: the walk has the near stay's own limit

// How far out a wide spot may be. A walk that does not fit the trip time would only be given up on the way.
inline FarPark::SpotLimits Limits(Conf const& c, uint32_t tripMs)
{
    float const walkYd = kRunYdPerSec * ((tripMs ? tripMs : kDefaultTripMs) / 1000.0f);
    return {c.spotYd, std::min(c.routeYd, walkYd), c.spotYd + 300.0f};
}

// The height limit of a wide spot: never tighter than the normal one. 0 (either): none.
inline float HeightYd(float normalYd, Conf const& c)
{
    return normalYd <= 0 || c.heightYd <= 0 ? 0.0f : std::max(normalYd, c.heightYd);
}

struct Town
{
    bool empty = false; // it has goals, but no normal spot: the lists below are asked
    std::vector<FarPark::Spot> normal;
    std::vector<FarPark::Spot> wide;   // LivingHiddenYd from every viewer, but farther out or higher than normal
    std::vector<FarPark::Spot> nearer; // LivingNearSightYd from every viewer: only good if nobody sees them
};

// Does the wake's own search hold a normal spot? It may look nearer (LivingNearSightYd) and at the extra points, neither of
// which makes a town normal. Yes is the same answer as !Look().empty, without a second search.
inline bool HasNormal(std::vector<FarPark::Spot> const& spots, std::vector<FarPark::Node> const& nodes, float hiddenYd)
{
    return std::any_of(spots.begin(), spots.end(),
        [&](FarPark::Spot const& s) { return !nodes[s.node].extra && s.viewerYd >= hiddenYd; });
}

// sightYd: LivingNearSightYd, 0 = the wake does not look, so there are no nearer spots. record: null with
// LivingNearSpotRecord 0. The planner and the wake must both pass it, or the planner plans wakes that find nothing.
// side: the same one the goals were asked for.
inline Town Look(std::vector<FarPark::Node> const& nodes, std::vector<uint32_t> const& goals,
    std::vector<FarPark::Viewer> const& viewers, uint32_t map, float x, float y, float z, float hiddenYd, float sightYd,
    float normalHeightYd, Conf const& conf, uint32_t tripMs, bool extras, FarPark::SpotRecord const* record,
    FarPark::Side side = FarPark::Side::Any)
{
    Town town;
    if (goals.empty())
        return town;
    town.normal = FarPark::HiddenSpots(nodes, goals, viewers, map, x, y, hiddenYd, z, normalHeightYd, false,
        {}, side);
    if (!town.normal.empty())
        return town;

    town.empty = true;
    bool const maybe = sightYd > 0 && sightYd < hiddenYd;
    std::vector<FarPark::Spot> spots = FarPark::HiddenSpots(nodes, goals, viewers, map, x, y, maybe ? sightYd : hiddenYd, z,
        HeightYd(normalHeightYd, conf), extras, Limits(conf, tripMs), side);
    if (record)
        spots.erase(std::remove_if(spots.begin(), spots.end(), [record](FarPark::Spot const& s)
            { return record->StateOf(s.node) == FarPark::SpotRecord::State::Closed; }), spots.end());
    for (FarPark::Spot const& s : spots)
        if (s.viewerYd >= hiddenYd)
            town.wide.push_back(s);
    if (maybe)
        town.nearer = std::move(spots);
    return town;
}

// Does any spot suit this bot, the extra points of LivingSpotExtra included?
template <typename PlaceOk>
bool Fits(std::vector<FarPark::Spot> const& spots, std::vector<FarPark::Node> const& nodes, PlaceOk const& placeOk,
    FarPark::Lander const& who)
{
    return std::any_of(spots.begin(), spots.end(), [&](FarPark::Spot const& s)
    {
        FarPark::Node const& n = nodes[s.node];
        return placeOk(n) && !FarPark::Dangerous(who.horde ? n.mobLevelH : n.mobLevelA, who.level, who.dangerLevels);
    });
}

// May a nearer spot be tried for this bot? The planner and the wake both ask. paused: Pauses::Paused.
template <typename PlaceOk>
bool TryNearer(Town const& town, std::vector<FarPark::Node> const& nodes, PlaceOk const& placeOk, FarPark::Lander const& who,
    bool paused)
{
    return town.empty && !paused && Fits(town.nearer, nodes, placeOk, who);
}

// A wide spot that is an extra point can be taken or out of LivingSpotPickYd at the wake, so it pauses like a nearer one.
template <typename PlaceOk>
bool TryWideExtra(Town const& town, std::vector<FarPark::Node> const& nodes, PlaceOk const& placeOk, FarPark::Lander const& who,
    bool paused)
{
    return town.empty && !paused && Fits(town.wide, nodes, placeOk, who);
}

// The planner's answer for one bot. airOk is asked last.
template <typename PlaceOk, typename AirOk>
Via ViaFor(Town const& town, std::vector<FarPark::Node> const& nodes, PlaceOk const& placeOk, FarPark::Lander const& who,
    bool paused, AirOk&& airOk)
{
    if (!town.empty)
        return Via::Normal;
    if (FarPark::PickSpot(town.wide, nodes, placeOk, 0, who) || TryWideExtra(town, nodes, placeOk, who, paused))
        return Via::Wide;
    if (TryNearer(town, nodes, placeOk, who, paused))
        return Via::Nearer;
    return airOk() ? Via::Air : Via::None;
}

// The planner's answers for one town in one pass. Bots of the same side and level get the same one, so each is worked out
// once however many are parked. One gryphon a pass: after it, Air is None.
class Answers
{
public:
    // ask: ViaFor, with an airOk that does not look at gryphons planned before.
    template <typename Ask>
    Via For(bool horde, uint32_t level, Ask&& ask)
    {
        auto it = m_via.find({horde, level});
        if (it == m_via.end())
            it = m_via.emplace(std::make_pair(horde, level), ask()).first;
        if (it->second != Via::Air)
            return it->second;
        bool const first = !m_airPlanned;
        m_airPlanned = true;
        return first ? Via::Air : Via::None;
    }

private:
    std::map<std::pair<bool, uint32_t>, Via> m_via;
    bool m_airPlanned = false;
};

// A wake that found every nearer spot in view or taken would find the same a second later. The player's nearer spots pause
// for that faction until the time is up or the player has moved; wide spots and gryphons go on. Only a wake that got a yes
// from TryNearer or TryWideExtra and still found no spot starts a pause: it must not renew itself, nor start over a bot
// nothing suits.
class Pauses
{
public:
    static constexpr float kMovedYd = 100.0f;
    static constexpr uint32_t kForgetMs = 60 * 60 * 1000;

    bool Paused(uint32_t guid, bool horde, uint32_t map, float x, float y, uint32_t nowMs, uint32_t retryMs) const
    {
        auto const it = m_failed.find({guid, horde});
        return it != m_failed.end() && nowMs - it->second.ms < retryMs && it->second.map == map &&
            Director::Dist2D(it->second.x, it->second.y, x, y) <= kMovedYd;
    }

    void Fail(uint32_t guid, bool horde, uint32_t map, float x, float y, uint32_t nowMs)
    {
        for (auto it = m_failed.begin(); it != m_failed.end();)
            it = nowMs - it->second.ms > kForgetMs ? m_failed.erase(it) : std::next(it);
        m_failed[{guid, horde}] = {nowMs, map, x, y};
    }

    size_t Size() const { return m_failed.size(); }

private:
    struct Entry
    {
        uint32_t ms = 0, map = 0;
        float x = 0, y = 0;
    };
    std::map<std::pair<uint32_t, bool>, Entry> m_failed;
};

} // namespace EmptyTown
} // namespace TortoiseBots
