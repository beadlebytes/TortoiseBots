#pragma once

#include "playerbot/PlayerbotAIConfig.h"
#include "Config/Config.h"

#include <cstdlib>
#include <string>

class Player;

namespace ai
{
    // AiPlayerbot.UndercityLiftTops: 1 = bots cross the shaft at the top of the Undercity lifts in a
    // straight line between a fixed point at the door and the car (MesaLiftPolicy.h, kUndercityTopDoors),
    // and three travel nodes at the doors, linked to the ruins' front gate, are made in memory at startup.
    // 0 = old. Read once at the first use (FindConfigEntries, then mangosd.conf), not a PlayerbotAIConfig member.
    inline bool UndercityLiftTopsOn()
    {
        static bool const on = []()
        {
            std::string value;
            for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries("UndercityLiftTops"))
                if (entry.first == "AiPlayerbot.UndercityLiftTops")
                    value = entry.second;
            if (value.empty())
                value = sConfig.GetStringDefault("AiPlayerbot.UndercityLiftTops", "0");
            return !value.empty() && std::atoi(value.c_str()) > 0;
        }();
        return on;
    }

    // The straight run between a lift door and its car, over the shaft where the navmesh has no
    // floor. Only for the fixed points of kUndercityTopDoors and their cars: nothing checks the
    // ground. False when the bot cannot move now. In MovementActions.cpp, for its magma check.
    bool LaunchLiftCrossing(Player* bot, float x, float y, float z);
}
