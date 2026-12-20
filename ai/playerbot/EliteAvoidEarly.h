#pragma once

// Solo pool bots and elites: the switch, the one pick the trigger and the action share, and the EliteAvoid rows.

#include "playerbot/RunTuningConfig.h"
#include "playerbot/policy/travel/EliteMeetingPolicy.h"

class Creature;
class PlayerbotAI;
class Unit;

namespace ai
{
    // AiPlayerbot.EliteAvoidEarly (default 0): read once (RunTuningConfFlag), not a PlayerbotAIConfig member; a change
    // needs a restart. AiFactory reads it first, before any travel search thread can.
    inline bool EliteAvoidEarlyOn()
    {
        static bool const on = []()  // T4: read-only (magic static)
        {
            bool const read = TortoiseBots::RunTuningConfFlag("EliteAvoidEarly") != 0;
            sLog.outString("TortoiseBots: run switch AiPlayerbot.EliteAvoidEarly: %s (solo pool bots step away from a "
                "roaming elite before its aggro radius, in combat too, and avoid elites of every level, when it sees them)",
                read ? "on" : "off");
            return read;
        }();
        return on;
    }

    struct EliteAvoidPick
    {
        Creature* elite = nullptr;
        float startYd = 0.0f; // step away when it is this close
        float stepYd = 0.0f;  // to this far from it
    };

    // The closest roaming elite that is in its start range and sees the bot (or did up to 3 s ago), unless a closer or
    // equal one is on the bot already; else no elite. Writes the EliteAvoid rows "seen", "onbot" and "hidden". With the
    // switch at 0 it looks at the closest one only, seen or not, and only the rows count: nothing may act on the pick.
    EliteAvoidPick PickRoamingElite(PlayerbotAI* ai);

    // One EliteAvoid row in bot_events.csv, at most one of a kind per meeting. "moved" counts the steps away. los= is the
    // elite's line to the bot at that moment, without the hold. mob: the picked mob of a "pickfree" row.
    void NoteEliteMeeting(PlayerbotAI* ai, Creature* elite, EliteMeetingRow row, Unit* mob = nullptr);

    // The EliteAvoid row "campfree", at most one per bot a minute: mob was picked to grind although an elite spawns in
    // the camp range, because no such spawn point sees the mob (so los=0). campLevel: the highest of those spawns.
    void NoteCampFree(PlayerbotAI* ai, Unit* mob, uint32 campLevel);
}
