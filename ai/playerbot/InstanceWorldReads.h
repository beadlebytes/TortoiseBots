#pragma once
#include "playerbot/WorldPosition.h"

// S-d (symptom of: per-map reads from a global). WorldPosition carries no instance id, so its dynamic reads
// (line of sight with gameobjects, height with gameobject models) go to getMap(getFirstInstanceId()): instance copy
// #1 of the map. Static terrain and vmaps are per map id and the same in every copy; the dynamic tree is not: a door
// open in copy #1 and shut in ours (or the reverse) decided our line of sight. These read the bot's own copy.
// Outside an instance, or without a bot on that map, they are the old WorldPosition call unchanged.
// The header-wide fix (an instance id in WorldPosition) waits for the next deliberate full rebuild; until then
// AiPlayerbot.WposCopyOneCount counts the reads that still go to copy #1 while another copy exists
// (WorldPosition::loadMapAndVMap).
namespace ai
{
namespace InstanceReads
{
    // The bot's own map copy for a read at `pos`: its map when it is in the world on the same map id, else null.
    inline Map* BotCopy(WorldPosition const& pos, Player const* bot)
    {
        if (!bot || !bot->IsInWorld() || bot->GetMapId() != pos.getMapId())
            return nullptr;
        return bot->FindMap();
    }

    // WorldPosition::IsInLineOfSight, in the bot's copy (both ends raised by heightMod; gameobjects included).
    inline bool Los(WorldPosition const& from, WorldPosition const& to, Player const* bot, float heightMod = 0.5f)
    {
        if (from.getMapId() != to.getMapId())
            return false;
        if (Map* const map = BotCopy(from, bot))
            return map->isInLineOfSight(from.getX(), from.getY(), from.getZ() + heightMod,
                to.getX(), to.getY(), to.getZ() + heightMod, true);
        return from.IsInLineOfSight(to, heightMod);
    }

    // WorldPosition::getHeight, in the bot's copy (terrain and vmaps, and the copy's gameobject models).
    inline float Height(WorldPosition const& pos, Player const* bot)
    {
        if (Map* const map = BotCopy(pos, bot))
            return map->GetHeight(pos.getX(), pos.getY(), pos.getZ(), true);
        return pos.getHeight();
    }
}
}
