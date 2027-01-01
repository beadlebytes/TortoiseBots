
#include "playerbot/playerbot.h"
#include "NearestFriendlyPlayersValue.h"

#include "Maps/GridNotifiers.h"
#include "Maps/GridNotifiersImpl.h"
#include "Maps/CellImpl.h"
#include "playerbot/policy/rpg/CheapLookupsPolicy.h"

using namespace ai;
using namespace MaNGOS;

std::list<ObjectGuid> NearestFriendlyPlayersValue::Calculate()
{
    std::list<ObjectGuid> results = NearestUnitsValue::Calculate();
    cheaplookups::TheStats().friendly.Count(!results.empty());
    return results;
}

void NearestFriendlyPlayersValue::FindUnits(std::list<Unit*> &targets)
{
    // Only players count (AcceptUnit), so only players are searched and checked, not every creature in range.
    AnyFriendlyUnitInObjectRangeCheck u_check(bot, range);
    std::list<Player*> players;
    PlayerListSearcher<AnyFriendlyUnitInObjectRangeCheck> searcher(players, u_check);
    Cell::VisitWorldObjects(bot, searcher, range);
    targets.assign(players.begin(), players.end());
}

bool NearestFriendlyPlayersValue::AcceptUnit(Unit* unit)
{
    ObjectGuid guid = unit->getObjectGuid();
    return guid.IsPlayer() && guid != ai->GetBot()->getObjectGuid();
}
