#pragma once
// pi-lens-ignore: clang:pp_file_not_found
#include "ScriptObjects.h"

class Player;
class Unit;

namespace TortoiseBots
{

// AiPlayerbot.TownDuels (runtime/TownDuelService.h): the core's word on how a pair's duel ended, and who killed one of
// its bots. Both run on the map's thread and return at once while no pair is open.
class TownDuelEndAdapter final : public PlayerScript
{
public:
    TownDuelEndAdapter();

    void OnDuelEnd(Player* winner, Player* loser, uint32 type) override;
};

class TownDuelDeathAdapter final : public UnitScript
{
public:
    TownDuelDeathAdapter();

    void OnUnitDeath(Unit* unit, Unit* killer) override;
};

} // namespace TortoiseBots
