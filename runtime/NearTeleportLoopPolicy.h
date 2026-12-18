#pragma once

// A bot whose near teleport is acknowledged again and again on its own spot (BotManager's headless ack).
//
// R105 2026-12-18, Deadmines step 17 (lab_tunnel): two lead bots stood "in teleport" for 15 and 12 min at the
// plan's point -73 -404 (dead sweep: near=1 far=0, dest = pos, acks rising 8 a second, ignored=0). Every ack
// completed the teleport (the near flag was clear right after it), and something started a new one to the same spot
// before the next look, so the bot never left "teleporting": its run reset was refused "being teleported or
// summoned" over and over, and its AI did nothing. What re-arms it is not logged; the loop's line says what could.
//
// Note counts the acks that land the bot where it stood (a teleport to its own spot), on one spot, each within
// kGapMs of the last. kLoopAcks of them in a row is a loop: Report, and the count starts over (a loop that goes
// on is reported again every kLoopAcks acks). Any ack that moves the bot, a new spot or a gap ends the count.

#include <cmath>
#include <cstdint>

namespace TortoiseBots {
namespace NearTeleportLoop {

constexpr std::uint32_t kLoopAcks = 40;  // ~5 s at the ack pass rate (R105: 8 a second)
constexpr std::uint32_t kGapMs = 2000;   // acks further apart are no loop
constexpr float kSameSpotYd = 1.0f;      // 3D: a teleport this short moved nothing
constexpr std::uint32_t kLogEveryLoops = 12; // with the break off: the first loop and then about once a minute

struct State
{
    std::uint32_t count = 0;   // acks of the loop so far
    std::uint32_t firstMs = 0; // the loop's first ack
    std::uint32_t lastMs = 0;  // its last
    float x = 0.0f, y = 0.0f, z = 0.0f; // its spot
    std::uint32_t loops = 0;   // loops reported for this bot
};

struct Ack
{
    float fromX, fromY, fromZ; // where the bot stood before the ack
    float destX, destY, destZ; // the teleport's destination
    std::uint32_t nowMs;
};

enum class Step : std::uint8_t { None, Report };

inline float Dist3(float ax, float ay, float az, float bx, float by, float bz)
{
    float const dx = ax - bx, dy = ay - by, dz = az - bz;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

inline Step Note(State& s, Ack const& a)
{
    if (Dist3(a.fromX, a.fromY, a.fromZ, a.destX, a.destY, a.destZ) > kSameSpotYd)
    {
        s.count = 0; // a real teleport
        return Step::None;
    }
    bool const goesOn = s.count > 0 && a.nowMs - s.lastMs <= kGapMs &&
        Dist3(s.x, s.y, s.z, a.destX, a.destY, a.destZ) <= kSameSpotYd;
    if (!goesOn)
    {
        s.count = 1;
        s.firstMs = a.nowMs;
        s.lastMs = a.nowMs;
        s.x = a.destX;
        s.y = a.destY;
        s.z = a.destZ;
        return Step::None;
    }
    ++s.count;
    s.lastMs = a.nowMs;
    if (s.count < kLoopAcks)
        return Step::None;
    s.count = 0;
    ++s.loops;
    return Step::Report;
}

// The line for a reported loop: always with the break on (each break is news), else the first and every
// kLogEveryLoops-th.
inline bool LogLoop(std::uint32_t loops, bool breakOn)
{
    return breakOn || loops == 1 || loops % kLogEveryLoops == 0;
}

} // namespace NearTeleportLoop
} // namespace TortoiseBots
