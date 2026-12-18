#pragma once

// TEMPORARY (Jeff, 2026-12-18: prove the melee flank / behind logic works). Remove once 2 rounds show the share
// (telemetry register row 15). AiPlayerbot.MeleeFlankProbe (default 0, read at load): counters only, no per-event
// lines; one "melee flank:" summary per bot class every 10 min (BotManager::UpdateBots).
//
// What it counts, for dungeon-run bots (marked on the world thread at their due turn: MarkMember):
//   - melee non-tanks' white swings (SMSG_ATTACKERSTATEUPDATE the bot receives as the attacker, BotPacketAdapter) by
//     the arc they came from on the target (Arc below), and their parried / blocked / dodged outcomes;
//   - the same bots' melee abilities cast OK (PlayerbotAI::CastSpell) by arc;
//   - "rear flank" actions that moved the bot;
//   - from-behind-only spells (Backstab, Ambush, Garrote, Shred, Ravage...) cast OK, refused at the cast as not
//     behind, and refused by the cast probe (CanCastSpell, many per wish: a "wanted it, was not behind" rate);
//   - tanks: white hits taken and how many they parried (parry haste).
//
// Plain C++ (tools/test_melee_flank_probe.cpp): the arc rule, the packet's layout and the counters.

#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace TortoiseBots
{
namespace MeleeFlankProbe
{

// The target's facing to the attacker. Front: within 45 degrees of its facing. Side: 45-90 degrees, still in the front
// half where a parry or block can happen. Rear: past 90 degrees, the half Backstab needs and no parry or block reaches.
enum class ArcKind : std::uint8_t
{
    Front,
    Side,
    Rear,
};

inline ArcKind Arc(float targetX, float targetY, float targetOrientation, float attackerX, float attackerY)
{
    constexpr float kPi = 3.14159265358979f;
    float const toAttacker = std::atan2(attackerY - targetY, attackerX - targetX);
    float d = std::fmod(toAttacker - targetOrientation, 2.0f * kPi);
    if (d > kPi)
        d -= 2.0f * kPi;
    else if (d < -kPi)
        d += 2.0f * kPi;
    float const a = std::fabs(d);
    if (a <= kPi / 4.0f)
        return ArcKind::Front;
    if (a <= kPi / 2.0f)
        return ArcKind::Side;
    return ArcKind::Rear;
}

// SMSG_ATTACKERSTATEUPDATE (Unit::SendAttackStateUpdate, 1.12): uint32 hitInfo, packed attacker, packed target,
// uint32 damage, uint8 count, count x (uint32 school, float share, uint32 damage, uint32 absorb, int32 resist),
// uint32 targetState, uint32, uint32 spell, uint32 blocked.
struct AttackState
{
    std::uint64_t attacker = 0;
    std::uint64_t target = 0;
    std::uint32_t targetState = 0;
    std::uint32_t blocked = 0;
};

constexpr std::uint32_t kVictimDodge = 2;  // VICTIMSTATE_DODGE
constexpr std::uint32_t kVictimParry = 3;  // VICTIMSTATE_PARRY
constexpr std::uint32_t kVictimBlocks = 5; // VICTIMSTATE_BLOCKS (a full block; a partial one sets `blocked`)

inline bool ReadPackedGuid(const std::uint8_t* p, std::size_t size, std::size_t& at, std::uint64_t& guid)
{
    if (at >= size)
        return false;
    std::uint8_t const mask = p[at++];
    guid = 0;
    for (int i = 0; i < 8; ++i)
        if (mask & (1u << i))
        {
            if (at >= size)
                return false;
            guid |= static_cast<std::uint64_t>(p[at++]) << (i * 8);
        }
    return true;
}

inline bool ReadU32(const std::uint8_t* p, std::size_t size, std::size_t& at, std::uint32_t& v)
{
    if (at + 4 > size)
        return false;
    v = static_cast<std::uint32_t>(p[at]) | static_cast<std::uint32_t>(p[at + 1]) << 8 |
        static_cast<std::uint32_t>(p[at + 2]) << 16 | static_cast<std::uint32_t>(p[at + 3]) << 24;
    at += 4;
    return true;
}

inline bool ParseAttackState(const std::uint8_t* p, std::size_t size, AttackState& out)
{
    std::size_t at = 0;
    std::uint32_t skip = 0;
    if (!ReadU32(p, size, at, skip) || !ReadPackedGuid(p, size, at, out.attacker) ||
        !ReadPackedGuid(p, size, at, out.target) || !ReadU32(p, size, at, skip) || at >= size)
        return false;
    std::size_t const count = p[at++];
    at += count * 20;
    return ReadU32(p, size, at, out.targetState) && ReadU32(p, size, at, skip) && ReadU32(p, size, at, skip) &&
        ReadU32(p, size, at, out.blocked);
}

// What the world thread marked a bot as at its last due turn (0: not a dungeon-run bot, or the probe off).
enum MemberFlag : std::uint8_t
{
    kNotMember = 0,
    kMelee = 1, // dungeon-run melee non-tank
    kTank = 2,  // dungeon-run tank
};

enum Field : std::size_t
{
    SwingFront,
    SwingSide,
    SwingRear,
    SwingParried,
    SwingBlocked,
    SwingDodged,
    AbilityFront,
    AbilitySide,
    AbilityRear,
    RearFlankFired,
    BehindCastOk,
    BehindRefusedCast,
    BehindRefusedProbe,
    TankHitsTaken,
    TankParried,
    kFieldCount,
};

constexpr std::size_t kClassCount = 12; // 1.12 class ids 1..11; 0 = unknown

class Counters
{
public:
    void Add(std::uint8_t cls, Field field, std::uint64_t n = 1)
    {
        m_counts[cls < kClassCount ? cls : 0][field].fetch_add(n, std::memory_order_relaxed);
    }
    void AddArc(std::uint8_t cls, Field front, ArcKind arc)
    {
        Add(cls, static_cast<Field>(front + static_cast<std::size_t>(arc)));
    }
    // Takes and zeroes one class's counts.
    std::array<std::uint64_t, kFieldCount> Take(std::uint8_t cls)
    {
        std::array<std::uint64_t, kFieldCount> out{};
        for (std::size_t f = 0; f < kFieldCount; ++f)
            out[f] = m_counts[cls][f].exchange(0, std::memory_order_relaxed);
        return out;
    }

private:
    std::array<std::array<std::atomic<std::uint64_t>, kFieldCount>, kClassCount> m_counts{};
};

// The summary line's body for one class's counts; empty when nothing was counted.
inline std::string Summary(const std::array<std::uint64_t, kFieldCount>& c)
{
    std::uint64_t any = 0;
    for (std::uint64_t v : c)
        any += v;
    if (!any)
        return std::string();
    auto pct = [](std::uint64_t part, std::uint64_t whole)
    {
        return whole ? std::to_string((part * 100 + whole / 2) / whole) + "%" : std::string("-");
    };
    std::uint64_t const swings = c[SwingFront] + c[SwingSide] + c[SwingRear];
    std::uint64_t const abilities = c[AbilityFront] + c[AbilitySide] + c[AbilityRear];
    return "swings " + std::to_string(swings) + " (front " + std::to_string(c[SwingFront]) + ", side " +
        std::to_string(c[SwingSide]) + ", rear " + std::to_string(c[SwingRear]) + ": rear " +
        pct(c[SwingRear], swings) + "), parried " + std::to_string(c[SwingParried]) + " (" +
        pct(c[SwingParried], swings) + "), blocked " + std::to_string(c[SwingBlocked]) + ", dodged " +
        std::to_string(c[SwingDodged]) + "; abilities " + std::to_string(abilities) + " (front " +
        std::to_string(c[AbilityFront]) + ", side " + std::to_string(c[AbilitySide]) + ", rear " +
        std::to_string(c[AbilityRear]) + ": rear " + pct(c[AbilityRear], abilities) + "); rear flank fired " +
        std::to_string(c[RearFlankFired]) + "; from-behind spells ok " + std::to_string(c[BehindCastOk]) +
        ", refused not behind " + std::to_string(c[BehindRefusedCast]) + " (probe " +
        std::to_string(c[BehindRefusedProbe]) + "); tank hits taken " + std::to_string(c[TankHitsTaken]) +
        ", parried " + std::to_string(c[TankParried]) + " (" + pct(c[TankParried], c[TankHitsTaken]) + ")";
}

// Member marks by character guid low, written on the world thread, read by the packet hook on map threads. A guid
// past the table is not counted.
constexpr std::size_t kMarkSlots = std::size_t(1) << 20;

class Marks
{
public:
    void Set(std::uint32_t guidLow, std::uint8_t flag)
    {
        if (guidLow < kMarkSlots)
            m_marks[guidLow].store(flag, std::memory_order_relaxed);
    }
    std::uint8_t Get(std::uint32_t guidLow) const
    {
        return guidLow < kMarkSlots ? m_marks[guidLow].load(std::memory_order_relaxed) : kNotMember;
    }

private:
    std::unique_ptr<std::atomic<std::uint8_t>[]> m_marks{new std::atomic<std::uint8_t>[kMarkSlots]()};
};

} // namespace MeleeFlankProbe
} // namespace TortoiseBots
