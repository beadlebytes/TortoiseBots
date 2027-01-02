
#include "playerbot/playerbot.h"
#include "PossibleRpgTargetsValue.h"

#include "playerbot/ServerFacade.h"
#include "Maps/GridNotifiers.h"
#include "Maps/GridNotifiersImpl.h"
#include "Maps/CellImpl.h"
#include "NearestUnitsValue.h"
#include "playerbot/TravelMgr.h"
#include "playerbot/policy/rpg/CheapLookupsPolicy.h"

using namespace ai;
using namespace MaNGOS;

namespace
{
    // One unit as cheaplookups::AcceptRpgTarget asks about it: the entry read once per search, the flags in one test.
    struct UnitFacts
    {
        static constexpr uint32 RPG_FLAGS = UNIT_NPC_FLAG_INNKEEPER | UNIT_NPC_FLAG_GOSSIP | UNIT_NPC_FLAG_QUESTGIVER |
            UNIT_NPC_FLAG_FLIGHTMASTER | UNIT_NPC_FLAG_BANKER | UNIT_NPC_FLAG_AUCTIONEER | UNIT_NPC_FLAG_STABLEMASTER |
            UNIT_NPC_FLAG_PETITIONER | UNIT_NPC_FLAG_TABARDDESIGNER | UNIT_NPC_FLAG_BATTLEMASTER |
            UNIT_NPC_FLAG_TRAINER | UNIT_NPC_FLAG_VENDOR | UNIT_NPC_FLAG_REPAIR;

        Unit* unit;
        Player* bot;
        bool matchEntry;
        uint32 targetEntry;

        bool EntryMatches() const { return matchEntry && unit->GetEntry() == targetEntry; }
        bool IsPlayer() const { return unit->GetTypeId() == TYPEID_PLAYER; }
        bool IsSpiritHealer() const { return unit->HasFlag(UNIT_NPC_FLAGS, UNIT_NPC_FLAG_SPIRITHEALER); }
        bool HasRpgFlag() const { return unit->HasFlag(UNIT_NPC_FLAGS, RPG_FLAGS); }
        bool IsHostile() const { return sServerFacade.IsHostileTo(unit, bot); }
        bool IsFriendly() const { return sServerFacade.IsFriendlyTo(unit, bot); }
    };

    bool RollFriend() { return urand(1, 100) < 25; }
    bool RollAny() { return urand(1, 100) < 5; }
}

PossibleRpgTargetsValue::PossibleRpgTargetsValue(PlayerbotAI* ai, float range) :
        NearestUnitsValue(ai, "possible rpg targets", range, true)
{
}

std::list<ObjectGuid> PossibleRpgTargetsValue::Calculate()
{
    std::list<ObjectGuid> results = NearestUnitsValue::Calculate();
    cheaplookups::TheStats().rpgTargets.Count(!results.empty());
    use.Made();
    return results;
}

std::list<ObjectGuid> PossibleRpgTargetsValue::Get()
{
    std::list<ObjectGuid> results = NearestUnitsValue::Get();
    use.Read();
    return results;
}

std::list<ObjectGuid> PossibleRpgTargetsValue::AskedBy(cheaplookups::ListAsker asker, AiObjectContext* context)
{
    cheaplookups::AskingList const asking(asker);
    return AI_VALUE(std::list<ObjectGuid>, "possible rpg targets");
}

void PossibleRpgTargetsValue::FindUnits(std::list<Unit*> &targets)
{
    bool const skipPlayers = cheaplookups::SkipPlayers().load(std::memory_order_relaxed) != 0;
    TravelTarget* travelTarget = context->GetValue<TravelTarget*>("travel target")->Get();
    matchEntry = travelTarget->GetDestination() != nullptr;
    targetEntry = matchEntry ? travelTarget->GetDestination()->GetEntry() : 0;
    if (matchEntry && !targetEntry)
    {
        cheaplookups::TheStats().entryZero.fetch_add(1, std::memory_order_relaxed);
        matchEntry = !skipPlayers;
    }

    if (matchEntry && !targetEntry)
        FindPlayersToo(targets); // entry 0 is every player's entry
    else
    {
        // No player can be a target, so none is searched.
        AnyUnitInObjectRangeCheck u_check(bot, range);
        std::list<Creature*> creatures;
        CreatureListSearcher<AnyUnitInObjectRangeCheck> searcher(creatures, u_check);
        Cell::VisitAllObjects(bot, searcher, range);
        targets.assign(creatures.begin(), creatures.end());
    }
}

void PossibleRpgTargetsValue::FindPlayersToo(std::list<Unit*>& targets)
{
    AnyUnitInObjectRangeCheck u_check(bot, range);
    UnitListSearcher<AnyUnitInObjectRangeCheck> searcher(targets, u_check);
    Cell::VisitAllObjects(bot, searcher, range);
}

bool PossibleRpgTargetsValue::AcceptUnit(Unit* unit)
{
    bool const accepted = cheaplookups::AcceptRpgTarget(UnitFacts{ unit, bot, matchEntry, targetEntry }, RollFriend, RollAny);
    if (accepted && unit->GetTypeId() == TYPEID_PLAYER)
        cheaplookups::TheStats().playersLetIn.fetch_add(1, std::memory_order_relaxed);
    return accepted;
}
