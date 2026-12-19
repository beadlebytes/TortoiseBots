#pragma once
// Test anchor (WOW Desktop 2026-12-19: rounds with no real player online): AiPlayerbot.TestAnchor = "<map> <x> <y> <z>"
// (default empty = off, read once) stands in for one real player at that spot on a continent map: the pool scan's
// player spots (near-first, passive wake, LOD distance band, M-near), PlayerbotAI::HasPlayerNearby (activity, the
// MinimalMove hop) and the director's player zones (zone from the position). Logged at start:
// "test anchor on: map= zone= x= y= z=". Never for a live server with players.

#include <cstdint>
#include <sstream>
#include <string>

namespace TortoiseBots {
namespace TestAnchor {

constexpr uint32_t kGuidLow = 0xFFFFFFFFu; // the anchor's id in the player spots (no character has it)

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

// The configured anchor (BotManager.cpp; read once, any thread may read it after).
Spot const& Get();

} // namespace TestAnchor
} // namespace TortoiseBots
