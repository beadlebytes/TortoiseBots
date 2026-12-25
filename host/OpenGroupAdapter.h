#pragma once
// pi-lens-ignore: clang:pp_file_not_found
#include "ScriptObjects.h"

class Unit;

namespace TortoiseBots
{

// AiPlayerbot.OpenGroupQuest (runtime/OpenGroupService.h): the kills and deaths of a pair's bots, for its rows and its
// stall clock. Runs on the map's thread and returns at once while no pair is open.
class OpenGroupDeathAdapter final : public UnitScript
{
public:
    OpenGroupDeathAdapter();

    void OnUnitDeath(Unit* unit, Unit* killer) override;
};

} // namespace TortoiseBots
