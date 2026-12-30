#pragma once

#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/policy/travel/MesaLiftPolicy.h"
#include "Config/Config.h"

#include <cstdlib>
#include <string>

class Player;

namespace ai
{
    // A switch for the lift doors: FindConfigEntries, then mangosd.conf; not a PlayerbotAIConfig member.
    inline bool ReadLiftDoorSwitch(char const* name)
    {
        std::string const key = std::string("AiPlayerbot.") + name;
        std::string value;
        for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries(name))
            if (entry.first == key)
                value = entry.second;
        if (value.empty())
            value = sConfig.GetStringDefault(key.c_str(), "0");
        return !value.empty() && std::atoi(value.c_str()) > 0;
    }

    // AiPlayerbot.UndercityLiftTops: 1 = bots cross the shaft at the top of the Undercity lifts in a
    // straight line between a fixed point at the door and the car (MesaLiftPolicy.h, kLiftDoors),
    // and three travel nodes at the doors, linked to the ruins' front gate, are made in memory at startup.
    // 0 = old. Read once at the first use.
    inline bool UndercityLiftTopsOn()
    {
        static bool const on = ReadLiftDoorSwitch("UndercityLiftTops");
        return on;
    }

    // AiPlayerbot.MesaLiftTops: the same crossing at the lifts of Freewind Post, the Great Lift and
    // Thunder Bluff, and the new borders (MesaLiftFor). 0 = old: Freewind Post and the Great Lift only up,
    // Thunder Bluff not at all. Read once at the first use.
    inline bool MesaLiftTopsOn()
    {
        static bool const on = ReadLiftDoorSwitch("MesaLiftTops");
        return on;
    }

    // The door point of a car at a level, null when there is none or its switch is off.
    inline LiftDoor const* LiftDoorInUse(LiftCar const& car, bool top)
    {
        LiftDoor const* const door = LiftDoorFor(car, top);
        if (!door)
            return nullptr;
        return (door->set == LiftDoorSet::Undercity ? UndercityLiftTopsOn() : MesaLiftTopsOn()) ? door : nullptr;
    }

    // The straight run between a lift door and its car, over the shaft where the navmesh has no
    // floor. Only for the fixed points of kLiftDoors and their cars: nothing checks the
    // ground. False when the bot cannot move now. In MovementActions.cpp, for its magma check.
    bool LaunchLiftCrossing(Player* bot, float x, float y, float z);
}
