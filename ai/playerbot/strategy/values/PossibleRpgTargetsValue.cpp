
#include "playerbot/playerbot.h"
#include <mutex>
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

std::vector<uint32> PossibleRpgTargetsValue::allowedNpcFlags;

namespace
{
    // One unit as cheaplookups::AcceptRpgTargetOld asks about it: everything read again for each unit.
    struct OldUnitFacts
    {
        Unit* unit;
        Player* bot;
        AiObjectContext* context;
        bool skipPlayers;

        bool EntryMatches() const
        {
            TravelTarget* travelTarget = context->GetValue<TravelTarget*>("travel target")->Get();
            return travelTarget->GetDestination() && travelTarget->GetDestination()->GetEntry() == unit->GetEntry() &&
                !(skipPlayers && !unit->GetEntry());
        }
        bool IsPlayer() const { return dynamic_cast<Player*>(unit) != nullptr; }
        bool IsSpiritHealer() const { return unit->HasFlag(UNIT_NPC_FLAGS, UNIT_NPC_FLAG_SPIRITHEALER); }
        bool HasRpgFlag() const
        {
            for (uint32 flag : PossibleRpgTargetsValue::allowedNpcFlags)
                if (unit->HasFlag(UNIT_NPC_FLAGS, flag))
                    return true;
            return false;
        }
        bool IsHostile() const { return sServerFacade.IsHostileTo(unit, bot); }
        bool IsFriendly() const { return sServerFacade.IsFriendlyTo(unit, bot); }
    };

    // And as cheaplookups::AcceptRpgTarget does: the entry read once per search, the flags in one test.
    struct UnitFacts
    {
        // The flags in allowedNpcFlags.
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
    // T5 scan: a lazy fill of a static, now once for the process (two first users could fill it at the same time).
    static std::once_flag s_npcFlagsOnce;
    std::call_once(s_npcFlagsOnce, [&]()
    {
        if (!allowedNpcFlags.size())
        {
            allowedNpcFlags.push_back(UNIT_NPC_FLAG_INNKEEPER);
            allowedNpcFlags.push_back(UNIT_NPC_FLAG_GOSSIP);
            allowedNpcFlags.push_back(UNIT_NPC_FLAG_QUESTGIVER);
            allowedNpcFlags.push_back(UNIT_NPC_FLAG_FLIGHTMASTER);
            allowedNpcFlags.push_back(UNIT_NPC_FLAG_BANKER);
            allowedNpcFlags.push_back(UNIT_NPC_FLAG_AUCTIONEER);
            allowedNpcFlags.push_back(UNIT_NPC_FLAG_STABLEMASTER);
            allowedNpcFlags.push_back(UNIT_NPC_FLAG_PETITIONER);
            allowedNpcFlags.push_back(UNIT_NPC_FLAG_TABARDDESIGNER);
            allowedNpcFlags.push_back(UNIT_NPC_FLAG_BATTLEMASTER);

            allowedNpcFlags.push_back(UNIT_NPC_FLAG_TRAINER);
            allowedNpcFlags.push_back(UNIT_NPC_FLAG_VENDOR);
            allowedNpcFlags.push_back(UNIT_NPC_FLAG_REPAIR);
        }
    });
}

std::list<ObjectGuid> PossibleRpgTargetsValue::Calculate()
{
    std::list<ObjectGuid> results = NearestUnitsValue::Calculate();
    cheaplookups::TheStats().rpgTargets.Count(!results.empty());
    return results;
}

void PossibleRpgTargetsValue::FindUnits(std::list<Unit*> &targets)
{
    mode = cheaplookups::Mode().load(std::memory_order_relaxed);
    skipPlayers = cheaplookups::SkipPlayers().load(std::memory_order_relaxed) != 0;
    TravelTarget* travelTarget = context->GetValue<TravelTarget*>("travel target")->Get();
    matchEntry = travelTarget->GetDestination() != nullptr;
    targetEntry = matchEntry ? travelTarget->GetDestination()->GetEntry() : 0;
    if (matchEntry && !targetEntry)
    {
        cheaplookups::TheStats().entryZero.fetch_add(1, std::memory_order_relaxed);
        matchEntry = !skipPlayers;
    }

    if (mode == cheaplookups::MODE_OFF)
    {
        FindUnitsOld(targets);
        return;
    }

    if (matchEntry && !targetEntry)
        FindUnitsOld(targets); // entry 0 is every player's entry
    else
    {
        // No player can be a target, so none is searched.
        AnyUnitInObjectRangeCheck u_check(bot, range);
        std::list<Creature*> creatures;
        CreatureListSearcher<AnyUnitInObjectRangeCheck> searcher(creatures, u_check);
        Cell::VisitAllObjects(bot, searcher, range);
        targets.assign(creatures.begin(), creatures.end());
    }

    if (cheaplookups::TheStats().rpgTargets.TakeSample(mode))
        CompareWithOld(targets);
}

// Compares each found unit before the dice: always a target, one with luck, or never.
void PossibleRpgTargetsValue::CompareWithOld(std::list<Unit*> const& targets)
{
    std::list<Unit*> oldTargets;
    FindUnitsOld(oldTargets);
    std::vector<std::pair<ObjectGuid, uint8>> now, old;
    for (Unit* unit : targets)
        if (uint8 const odds = cheaplookups::RpgTargetOdds<false>(UnitFacts{ unit, bot, matchEntry, targetEntry }))
            now.emplace_back(unit->getObjectGuid(), odds);
    for (Unit* unit : oldTargets)
        if (uint8 const odds = cheaplookups::RpgTargetOdds<true>(OldUnitFacts{ unit, bot, context, skipPlayers }))
            old.emplace_back(unit->getObjectGuid(), odds);
    if (cheaplookups::TheStats().rpgTargets.Compared(now == old))
        sLog.outBasic("BOTPERF cheapLookups differ: rpgTargets bot=%s entry=%d new=%u old=%u",
            bot->GetName(), matchEntry ? int32(targetEntry) : -1, uint32(now.size()), uint32(old.size()));
}

void PossibleRpgTargetsValue::FindUnitsOld(std::list<Unit*>& targets)
{
    AnyUnitInObjectRangeCheck u_check(bot, range);
    UnitListSearcher<AnyUnitInObjectRangeCheck> searcher(targets, u_check);
    Cell::VisitAllObjects(bot, searcher, range);
}

bool PossibleRpgTargetsValue::AcceptUnit(Unit* unit)
{
    bool const accepted = mode == cheaplookups::MODE_OFF ?
        cheaplookups::AcceptRpgTargetOld(OldUnitFacts{ unit, bot, context, skipPlayers }, RollFriend, RollAny) :
        cheaplookups::AcceptRpgTarget(UnitFacts{ unit, bot, matchEntry, targetEntry }, RollFriend, RollAny);
    if (accepted && unit->GetTypeId() == TYPEID_PLAYER)
        cheaplookups::TheStats().playersLetIn.fetch_add(1, std::memory_order_relaxed);
    return accepted;
}
