// pi-lens-ignore-file: clang:pp_file_not_found,clang:unknown_typename,clang:use_of_undeclared_identifier,clang:unknown_type_name,clang:undeclared_var_use,clang:incomplete_member_access
#include "OpenGroupAdapter.h"
#include "../runtime/OpenGroupService.h"
#include "../ai/playerbot/playerbot.h"

#include "ScriptObjects.h"
#include "Creature.h"
#include "Player.h"

namespace TortoiseBots
{

OpenGroupDeathAdapter::OpenGroupDeathAdapter()
    : UnitScript("tortoisebots_open_group_death", { UNITHOOK_ON_UNIT_DEATH })
{
}

void OpenGroupDeathAdapter::OnUnitDeath(Unit* unit, Unit* killer)
{
    if (!unit || !OpenGroupService::Watching())
        return;
    if (unit->IsPlayer())
    {
        OpenGroupService::NoteDeath(unit->GetGUIDLow());
        return;
    }
    // A pet's blow is its owner's. A critter on the way is no kill.
    Player* const owner = killer ? killer->GetCharmerOrOwnerPlayerOrPlayerItself() : nullptr;
    Creature const* const creature = unit->ToCreature();
    if (!owner || !creature || !creature->GetCreatureInfo() || creature->GetCreatureType() == CREATURE_TYPE_CRITTER)
        return;
    uint32 const rank = creature->GetCreatureInfo()->rank;
    OpenGroupService::NoteKill(owner->GetGUIDLow(), rank != CREATURE_ELITE_NORMAL && rank != CREATURE_ELITE_RARE);
}

} // namespace TortoiseBots
