// pi-lens-ignore-file: clang:pp_file_not_found,clang:unknown_typename,clang:use_of_undeclared_identifier,clang:unknown_type_name,clang:undeclared_var_use,clang:incomplete_member_access
#include "TownDuelAdapter.h"
#include "../runtime/TownDuelService.h"
#include "../ai/playerbot/playerbot.h"

#include "ScriptObjects.h"
#include "Player.h"

namespace TortoiseBots
{

TownDuelEndAdapter::TownDuelEndAdapter()
    : PlayerScript("tortoisebots_town_duel_end", { PLAYERHOOK_ON_DUEL_END })
{
}

void TownDuelEndAdapter::OnDuelEnd(Player* winner, Player* loser, uint32 type)
{
    if (winner && loser && TownDuelService::Watching())
        TownDuelService::NoteDuelEnd(winner->GetGUIDLow(), loser->GetGUIDLow(), type);
}

TownDuelDeathAdapter::TownDuelDeathAdapter()
    : UnitScript("tortoisebots_town_duel_death", { UNITHOOK_ON_UNIT_DEATH })
{
}

void TownDuelDeathAdapter::OnUnitDeath(Unit* unit, Unit* killer)
{
    if (!unit || !unit->IsPlayer() || !TownDuelService::Watching())
        return;
    // A pet's blow is its owner's.
    Player* const owner = killer ? killer->GetCharmerOrOwnerPlayerOrPlayerItself() : nullptr;
    TownDuelService::NoteDeath(unit->GetGUIDLow(), owner ? owner->GetGUIDLow() : 0, killer && !owner,
        killer ? killer->GetName() : "");
}

} // namespace TortoiseBots
