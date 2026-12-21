#pragma once

// H5 (AiPlayerbot.DungeonChaseLog, default 0, log only): one "chase:" line when a bot in a dungeon takes a new
// target that is far from its leader or the run's pull anchor, on another floor, or that nobody in the group was
// fighting. The line says why the bot went (the reason) and what the target was (its pack cleared or not, who it
// was fighting), so the analyst can tell a fair chase from one that pulls the next pack. No behaviour change.
// Pure decision and text, unit-tested in tools/test_dungeon_chase.cpp; the glue is NoteDungeonChase
// (commands/Commander.cpp), called by AttackAction::Attack when the current target changes.

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace TortoiseBots
{
namespace DungeonChase
{

constexpr float kFarYd = 25.0f;        // d_leader or d_anchor beyond this fires
constexpr float kFloorYd = 8.0f;       // |dz| to the leader beyond this fires (another floor)
constexpr float kPackMatchYd = 15.0f;  // a pull or boss row counts as the target's pack within max(radius, this)
constexpr std::size_t kNone = static_cast<std::size_t>(-1);

// Why the bot took the target, in the order the glue checks them.
enum class Reason : std::uint8_t
{
    SkullRti,      // "attack rti target": the raid icon
    PlanPull,      // a run order ("attack my target" while the run issues it)
    FightForward,  // ... for the step a fight-forward pull jumped to
    MastersTarget, // "attack my target" outside a run order: the master's or commander's pick
    OwnAttacker,   // the target was hitting the bot itself
    GroupAssist,   // the target was hitting a group member, or a group assist pick
    Other,         // anything else (a boss tactic, a free pick): the action name goes in the line
};

inline char const* ReasonName(Reason r)
{
    switch (r)
    {
        case Reason::SkullRti: return "skull/RTI";
        case Reason::PlanPull: return "plan pull";
        case Reason::FightForward: return "fight forward";
        case Reason::MastersTarget: return "master's target";
        case Reason::OwnAttacker: return "own attacker";
        case Reason::GroupAssist: return "group-assist";
        default: return "other";
    }
}

// action: the calling action's name. runOrder: the run leader is issuing an order right now (same thread).
// forwardStep: the run's step is the one a fight-forward pull jumped to. victimIsBot / victimInGroup: whom the
// target was hitting.
inline Reason Classify(std::string const& action, bool runOrder, bool forwardStep, bool victimIsBot, bool victimInGroup)
{
    if (action == "attack rti target")
        return Reason::SkullRti;
    if (runOrder)
        return forwardStep ? Reason::FightForward : Reason::PlanPull;
    if (action == "attack my target")
        return Reason::MastersTarget;
    if (victimIsBot)
        return Reason::OwnAttacker;
    if (victimInGroup || action == "dps assist" || action == "tank assist")
        return Reason::GroupAssist;
    return Reason::Other;
}

// The line fires on any of: far from the leader, far from the run's anchor (anchorYd < 0: no anchor), another floor,
// or a target nobody in the group was fighting (new aggro).
inline bool ShouldFire(float leaderYd, float anchorYd, float dz, bool groupFighting)
{
    return leaderYd > kFarYd || anchorYd > kFarYd || std::fabs(dz) > kFloorYd || !groupFighting;
}

struct Step
{
    bool fight = false; // a pull or boss row
    float x = 0.0f, y = 0.0f, z = 0.0f;
    float radius = 0.0f;
    bool cleared = false; // before the run's current step (bot-led), or in the player-led done set
};

// The pack the target belongs to: the nearest pull or boss row within max(radius, kPackMatchYd) of it.
// Returns "1" (cleared), "0" (not yet), or "none" (no row matches, or no run).
inline char const* PackCleared(std::vector<Step> const& steps, float tx, float ty, float tz)
{
    std::size_t best = kNone;
    float bestYd = 0.0f;
    for (std::size_t i = 0; i < steps.size(); ++i)
    {
        Step const& s = steps[i];
        if (!s.fight)
            continue;
        float const yd = std::sqrt((s.x - tx) * (s.x - tx) + (s.y - ty) * (s.y - ty) + (s.z - tz) * (s.z - tz));
        float const reach = s.radius > kPackMatchYd ? s.radius : kPackMatchYd;
        if (yd <= reach && (best == kNone || yd < bestYd))
        {
            best = i;
            bestYd = yd;
        }
    }
    if (best == kNone)
        return "none";
    return steps[best].cleared ? "1" : "0";
}

struct Line
{
    std::string bot, role, led;     // led: run, player or plain
    bool hire = false;
    std::uint32_t entry = 0;
    std::uint32_t guidLow = 0;
    std::string packCleared = "none";
    float leaderYd = 0.0f, anchorYd = -1.0f, dz = 0.0f, pathYd = -1.0f;
    std::string tgtCombat = "none"; // the target's victim's name, "combat" (in combat, no victim), or none
    Reason reason = Reason::Other;
    std::string action;             // the action name, written for Reason::Other
};

inline std::string Format(Line const& l)
{
    char nums[160];
    std::snprintf(nums, sizeof(nums), "d_leader=%.1f d_anchor=%.1f dz=%.1f path=%.0f", l.leaderYd, l.anchorYd, l.dz,
        l.pathYd);
    std::string out = "chase: bot=" + l.bot + " role=" + l.role + " hire=" + (l.hire ? "1" : "0") + " led=" + l.led +
        " target=" + std::to_string(l.entry) + "/" + std::to_string(l.guidLow) + " packcleared=" + l.packCleared +
        " " + nums + " tgtcombat=" + l.tgtCombat + " reason=" + ReasonName(l.reason);
    if (l.reason == Reason::Other)
        out += "(" + l.action + ")";
    return out;
}

} // namespace DungeonChase
} // namespace TortoiseBots
