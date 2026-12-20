#pragma once

// Solo pool bots and roaming elites: the switch, and the one pick the trigger and the action share.

#include "playerbot/RunTuningConfig.h"
#include "playerbot/policy/travel/EliteMeetingPolicy.h"

class Creature;
class PlayerbotAI;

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
                "roaming elite before its aggro radius, in combat too, and avoid elites of every level)",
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

    // The closest roaming elite, when it is in its start range and not on the bot yet; else no elite. Writes the
    // EliteAvoid rows "seen" and "onbot". With the switch at 0 only the rows count: nothing may act on the pick.
    EliteAvoidPick PickRoamingElite(PlayerbotAI* ai);

    // One EliteAvoid row in bot_events.csv, at most one of a kind per meeting. "moved" counts the steps away.
    void NoteEliteMeeting(PlayerbotAI* ai, Creature* elite, EliteMeetingRow row);
}
