#pragma once

// The regroup's forced return (AiPlayerbot.DungeonRunRegroupForceReturn, default 0): what to do with a bot of a
// dungeon run whose summon to the lead bot has been refused again and again.
//
// Level-23 round 2026-12-18, Deadmines step 225 (the ship's deck): one bot stood 50.3 yd from the lead bot for
// minutes. Every summon ("dead, in combat, on a taxi or teleporting") and every walk to the lead was refused, the run
// waited on its gather, and nothing short of a GM got the group moving. With 200 groups that stall is common.
//
// The verdict is a pure function of a snapshot the glue reads (commands/Commander.cpp, ForceReturnMember):
//  - Wait: not refused often enough yet.
//  - Skip: not this rule's case, or not safe to touch. A dead bot is the rez hold's; a bot on another map is the
//    off-map return's; a bot that is not in the world or has no map is between maps (the 2026-12-17 21:59 crash
//    class: WorldObject::GetMap asserts there) and is never touched; nor is one a summon or a move already holds.
//  - CompleteTeleport: the core says it is teleporting. Another TeleportTo on top of a set teleport flag is refused
//    (the GM teleport of 00:55 changed nothing), so the glue only runs the bot's own acknowledgement
//    (PlayerbotAI::HandleTeleportAck, what BotManager does on the bot's turn) and looks again at the next refusal.
//    A far teleport still in the core's pending queue (teleporting, neither near nor far yet) is left alone.
//  - Force: alive, in the world, on the lead bot's map, not teleporting and in combat: what refuses the summon is a
//    fight the bot cannot leave. Out of combat, then to the lead bot (the off-map return's own steps).

#include <cstdint>

namespace TortoiseBots
{
namespace RegroupForceReturn
{

constexpr std::uint32_t kRefusals = 3; // summons of one bot refused in a row before the rule looks at it

enum class Verdict : std::uint8_t
{
    Wait,
    Skip,
    CompleteTeleport,
    Force,
};

struct Facts
{
    std::uint32_t refusals = 0; // this bot's summons refused in a row
    bool leadReady = false;     // the lead bot: alive, in the world with a map, not teleporting, not on a taxi
    bool isBot = false;         // a module-owned headless bot (never a player)
    // BotManager's record of the bot is InWorld and the bot has its AI: the condition under which BotManager itself
    // acknowledges a teleport. A record that is Removing has its session stop pending: an ack there could install
    // a player on a map while its session is torn down (wow's review of bd356383d).
    bool managerInWorld = false;
    bool inCombat = false;
    bool inWorld = false;
    bool hasMap = false;        // FindMap() is not null
    bool alive = false;
    bool sameMap = false;       // on the lead bot's map and instance
    bool teleporting = false;   // the core's IsBeingTeleported(): near, far, or a far teleport still pending
    bool teleportingNear = false;
    bool teleportingFar = false;
    bool taxi = false;
    bool busy = false;          // a summon or a move of the module holds it already (PlayerConvenience::IsBusy)
};

inline const char* VerdictName(Verdict v)
{
    switch (v)
    {
        case Verdict::Wait: return "wait";
        case Verdict::Skip: return "skip";
        case Verdict::CompleteTeleport: return "complete the teleport";
        case Verdict::Force: return "force";
    }
    return "?";
}

// `why` names the reason of a Skip (never null).
inline Verdict Decide(const Facts& f, const char*& why)
{
    why = "";
    if (f.refusals < kRefusals)
        return Verdict::Wait;
    if (!f.isBot)
    {
        why = "not a module bot";
        return Verdict::Skip;
    }
    if (!f.managerInWorld)
    {
        why = "not in world for the bot manager (its record is not InWorld)";
        return Verdict::Skip;
    }
    if (f.teleporting)
    {
        // Acknowledge only an actual near or far transfer, as BotManager does: acknowledging the pending marker
        // would reset state before the destination has been installed.
        if (f.teleportingNear || f.teleportingFar)
            return Verdict::CompleteTeleport;
        why = "a far teleport is still pending in the core";
        return Verdict::Skip;
    }
    if (!f.inWorld || !f.hasMap)
    {
        why = "between maps";
        return Verdict::Skip;
    }
    if (!f.alive)
    {
        why = "dead (the rez hold's)";
        return Verdict::Skip;
    }
    if (f.taxi)
    {
        why = "on a taxi";
        return Verdict::Skip;
    }
    if (!f.sameMap)
    {
        why = "on another map (the off-map return's)";
        return Verdict::Skip;
    }
    if (f.busy)
    {
        why = "a summon or a move holds it already";
        return Verdict::Skip;
    }
    if (!f.leadReady)
    {
        why = "the lead bot is not ready";
        return Verdict::Skip;
    }
    // Force is for the fight the bot cannot leave, nothing else. The summon's own refusal (dead, in combat, a taxi,
    // teleporting) should not leave another case; if one shows up, a log line beats a blind teleport.
    if (!f.inCombat)
    {
        why = "no cause seen (not in combat, not teleporting)";
        return Verdict::Skip;
    }
    return Verdict::Force;
}

} // namespace RegroupForceReturn
} // namespace TortoiseBots
