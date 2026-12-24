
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
    uint32 const mode = cheaplookups::Mode().load(std::memory_order_relaxed);
    if (mode == cheaplookups::MODE_OFF)
    {
        FindUnitsOld(targets);
        return;
    }

    // Only players count (AcceptUnit), so only players are searched and checked, not every creature in range.
    AnyFriendlyUnitInObjectRangeCheck u_check(bot, range);
    std::list<Player*> players;
    PlayerListSearcher<AnyFriendlyUnitInObjectRangeCheck> searcher(players, u_check);
    Cell::VisitWorldObjects(bot, searcher, range);
    targets.assign(players.begin(), players.end());

    cheaplookups::Lookup& counts = cheaplookups::TheStats().friendly;
    if (!counts.TakeSample(mode))
        return;

    std::list<Unit*> oldTargets;
    FindUnitsOld(oldTargets);
    auto const accepted = [this](std::list<Unit*> const& units)
    {
        std::vector<ObjectGuid> guids;
        for (Unit* unit : units)
            if (AcceptUnit(unit))
                guids.push_back(unit->getObjectGuid());
        return guids;
    };
    std::vector<ObjectGuid> const now = accepted(targets);
    std::vector<ObjectGuid> const old = accepted(oldTargets);
    if (counts.Compared(now == old))
        sLog.outBasic("BOTPERF cheapLookups differ: friendly bot=%s new=%u old=%u",
            bot->GetName(), uint32(now.size()), uint32(old.size()));
}

void NearestFriendlyPlayersValue::FindUnitsOld(std::list<Unit*>& targets)
{
    AnyFriendlyUnitInObjectRangeCheck u_check(bot, range);
    UnitListSearcher<AnyFriendlyUnitInObjectRangeCheck> searcher(targets, u_check);
    Cell::VisitAllObjects(bot, searcher, range);
}

bool NearestFriendlyPlayersValue::AcceptUnit(Unit* unit)
{
    ObjectGuid guid = unit->getObjectGuid();
    return guid.IsPlayer() && guid != ai->GetBot()->getObjectGuid();
}
