
#include "playerbot/playerbot.h"
#include "GrindTargetValue.h"
#include "playerbot/GroupMembers.h"
#include "RtiTargetValue.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/RandomBotFacade.h"
#include "playerbot/ServerFacade.h"
#include "playerbot/WorldPosition.h"
#include "AttackersValue.h"
#include "WorldPvpSeekChecks.h"
#include "PossibleAttackTargetsValue.h"
#include "PossibleTargetsValue.h"
#include "playerbot/strategy/actions/ChooseTargetActions.h"
#include "playerbot/strategy/values/FreeMoveValues.h"
#include "playerbot/policy/pull/PullRegenPolicy.h"
#include "playerbot/policy/travel/PointDangerPolicy.h"
#include "playerbot/EliteAvoidEarly.h"
#include "playerbot/GrindSpotPolicy.h"
#include "playerbot/TurnProfile.h"
#include "../../../../runtime/AltBotService.h"
#include "../../../../runtime/AltBotPolicy.h"
#include "../../../../runtime/EventEnemies.h"
#include "../../../../runtime/OpenGroupQuery.h"
#include "../../../../runtime/WorldPvpPolicy.h"
#include "Maps/GridNotifiers.h"
#include "Maps/GridNotifiersImpl.h"
#include "Maps/CellImpl.h"

#include <algorithm>
#include <iomanip>
#include <sstream>
#include <utility>
#include <vector>

namespace
{
    bool EliteDangerApplies(PlayerbotAI* ai, Player* bot)
    {
        return ai::EliteCampDangerApplies(sRandomBotFacade.IsFreeBot(bot) && !ai->HasRealPlayerMaster(),
            ai->HasRealPlayerMaster(), TortoiseBots::HasStrongParty(bot), bot->GetLevel());
    }

    // Does the unit belong to the timed event this bot helps at?
    TortoiseBots::EventEnemies::Touch EventTouch(Player* bot, Unit* unit)
    {
        return TortoiseBots::EventEnemies::Instance().Of(bot->GetGUIDLow(), unit->GetObjectGuid().GetRawValue());
    }

    bool IsEliteRank(Creature const* creature)
    {
        if (!creature->GetCreatureInfo())
            return false;
        uint32 const rank = creature->GetCreatureInfo()->rank;
        return rank == CREATURE_ELITE_ELITE || rank == CREATURE_ELITE_RAREELITE || rank == CREATURE_ELITE_WORLDBOSS;
    }

    template <class Accept>
    Creature* ClosestHostileElite(PlayerbotAI* ai, Player* bot, std::list<ObjectGuid> const& guids, bool everyLevel,
        Accept accept)
    {
        Creature* closest = nullptr;
        float closestDist = 0.0f;
        for (ObjectGuid const& guid : guids)
        {
            Creature* creature = dynamic_cast<Creature*>(ai->GetUnit(guid));
            if (!creature || !creature->IsAlive() || !IsEliteRank(creature))
                continue;
            if (!ai::EliteCampDangerous(true, (int)creature->GetLevel(), bot->GetLevel(), everyLevel))
                continue;
            if (!accept(creature) || !sServerFacade.IsHostileTo(creature, bot))
                continue;
            if (EventTouch(bot, creature) != TortoiseBots::EventEnemies::Touch::None)
                continue; // it waits near these, and fights them
            float const dist = bot->GetDistance(creature);
            if (!closest || dist < closestDist)
            {
                closest = creature;
                closestDist = dist;
            }
        }
        return closest;
    }

    bool IsRoaming(Creature const* creature)
    {
        return creature->GetDefaultMovementType() != IDLE_MOTION_TYPE;
    }

    // The units around the bot that its grind or its fight already keeps a list of. validated: they passed
    // PossibleTargetsValue::IsValid; the fight's list did not, so its reader asks that.
    std::list<ObjectGuid> KeptUnitsNear(PlayerbotAI* ai, bool& validated)
    {
        validated = !ai->IsStateActive(BotState::BOT_STATE_COMBAT);
        if (validated)
            return ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid>>("possible targets")->Get();

        // Nothing refreshes the plain list for a solo bot in a fight, so reading it would add a scan. AttackersValue keeps
        // this one (same qualifier as its AddTargetsOf) unvalidated.
        std::string const qualifier = Qualified::MultiQualify(
            { std::to_string((int32)sPlayerbotAIConfig.sightDistance), std::to_string(true) }, ":");
        return ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid>>("possible targets", qualifier)->LazyGet();
    }

    // What a grind candidate was let through for (EliteAvoidEarly), for the rows of the mob that is picked in the end.
    struct PickBehindWall
    {
        Creature* elite = nullptr; // in range of the mob, and does not see it
        uint32 campLevel = 0;      // highest elite spawn in the camp range, none of which sees the mob
    };

    void NotePickBehindWall(PlayerbotAI* ai, Unit* mob, PickBehindWall const& free)
    {
        if (free.elite)
            ai::NoteEliteMeeting(ai, free.elite, ai::EliteMeetingRow::PickFree, mob);
        if (free.campLevel)
            ai::NoteCampFree(ai, mob, free.campLevel);
    }

    // EliteAvoidEarly: a solo pool bot picks no elite of any level, and no mob that an elite near it can see: inside the
    // range the bot would step away from (it would walk back into it), or 30 yd for one that stands.
    bool EliteBarsPick(PlayerbotAI* ai, Player* bot, Unit* unit, PickBehindWall& free)
    {
        if (EventTouch(bot, unit) == TortoiseBots::EventEnemies::Touch::Fighting)
            return false; // elite or not
        if (!EliteDangerApplies(ai, bot))
            return false;
        Creature* creature = dynamic_cast<Creature*>(unit);
        if (creature && IsEliteRank(creature))
            return true;
        for (ObjectGuid const& guid : ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid>>("hostile elites")->Get())
        {
            Creature* elite = dynamic_cast<Creature*>(ai->GetUnit(guid));
            if (!elite || !elite->IsAlive())
                continue;
            float const range = IsRoaming(elite) ? ai::EliteAvoidStartYd(elite->GetAttackDistance(bot))
                : ai::ROAMING_ELITE_AVOID_YD;
            if (!unit->IsWithinDist(elite, range))
                continue;
            static uint16_t profRaySlot = 0;
            ai::turnprof::SectionScope profRay(profRaySlot, "elite pick rays");
            if (elite->IsWithinLOSInMap(unit))
                return true;
            if (!free.elite)
                free.elite = elite;
        }
        return false;
    }

    // The elite camp rule of both grind picks, for a bot EliteCampDangerApplies to.
    bool EliteCampBarsPick(Player* bot, WorldPosition const& mobPos, PickBehindWall& free)
    {
        if (ai::EliteAvoidEarlyOn())
        {
            static uint16_t profCampSlot = 0;
            ai::turnprof::SectionScope profCamp(profCampSlot, "elite camp rays");
            return mobPos.EliteCampBars(ai::POINT_DANGER_RADIUS_YD, bot->GetTeam(), bot->GetLevel(), &free.campLevel);
        }

        uint32 const highestEliteNear = mobPos.GetHighestHostileEliteLevelNear(
            ai::POINT_DANGER_RADIUS_YD, bot->GetTeam());
        return highestEliteNear != 0 && ai::EliteCampDangerous(true, (int)highestEliteNear, bot->GetLevel());
    }
}

namespace
{
// Highest level above the bot a grind target may have. A character below level 10 has
// weapon skill 5 and no abilities, so of the orders it placed on a mob two or more levels
// above it about 1% ended in a kill (0.3% for melee) against 16-28% at the bot's own
// level - and those orders were 15% of all grind orders in a measured level-1 pool. Only
// the solo grind is restricted: a bot following a real player is told what to fight, and
// the battleground exemption stays where it always was, on the check itself.
// The numbers live in PullRegenPolicy.h (PullGrindLevelCap) next to the
// pull-regen gate so the cap stays testable on its own.
int MaxGrindLevelOverBot(Player* bot, PlayerbotAI* ai)
{
    return ai::PullGrindLevelCap(bot->GetLevel(), ai->HasRealPlayerMaster());
}

// AiPlayerbot.GrindPathCheckCap (default 0): 1 = the grind pick's path checks are bounded. The
// winner's check and the idle fallback's checks asked WorldPosition::canPathTo, which chains up to
// 40 pathfinder steps (each up to three navmesh queries) while a step still gets somewhere; for a
// mob the bot cannot reach, that is the dearest answer there is. The fallback asked it of every
// candidate nearer than the best so far, in grid order, so a bot that could reach none of the mobs
// within 150 yd paid it for all of them: "grind target" took 747 ms of one bot's turn in the think
// A/B of 2026-12-17 (955 ms in the run before), all self time. With 1 each check takes at most
// kGrindPathSteps steps (a mob within 150 yd that needs more is no grind target), and the fallback
// asks its candidates nearest first and stops at the first reachable one, after at most
// kGrindFallbackPathChecks checks. Same pick as before when one of the nearest three is
// reachable in four steps. Read once like TravelLinkFloor (FindConfigEntries, then mangosd.conf),
// not a PlayerbotAIConfig member; a change needs a restart.
bool GrindPathCheckCapped()
{
    static bool const on = []()
    {
        std::string value;
        for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries("GrindPathCheckCap"))
            if (entry.first == "AiPlayerbot.GrindPathCheckCap")
                value = entry.second;
        if (value.empty())
            value = sConfig.GetStringDefault("AiPlayerbot.GrindPathCheckCap", "0");
        return !value.empty() && std::atoi(value.c_str()) > 0;
    }();
    return on;
}
constexpr uint8 kGrindPathSteps = 4;
constexpr uint32 kGrindFallbackPathChecks = 3;

// canPathTo as before, or the bounded check (same path, at most kGrindPathSteps steps).
bool GrindCanPathTo(Player* bot, Unit* unit, bool capped)
{
    WorldPosition const from(bot);
    WorldPosition const to(unit);
    if (!capped)
        return from.canPathTo(to, bot);
    return to.isPathTo(to.getPathFromPath({ from }, bot, kGrindPathSteps));
}
}

bool GrindTargetValue::IsAllowedInstanceTarget(PlayerbotAI* ai, Unit* target)
{
    if (!target) return false;
    Player* bot = ai->GetBot();
    Group* group = bot->GetGroup();
    Player* master = ai->GetMaster();
    if (!group || !ai->HasRealPlayerMaster() || !master || master->GetGroup() != group ||
        !bot->IsInWorld() || !bot->GetMap()->IsDungeon())
        return true;

    AiObjectContext* context = ai->GetAiObjectContext();
    if (AI_VALUE(ObjectGuid, "explicit attack target") == target->GetObjectGuid()) return true;
    int const mark = RtiTargetValue::GetRtiIndex(AI_VALUE(std::string, "rti"));
    if (mark >= 0 && ObjectGuid(group->GetTargetIcon(mark)) == target->GetObjectGuid()) return true;

    // A global combat flag can belong to another party. Require this group's
    // actual victim/threat relationship, never a stale autonomous attack order.
    if (!target->IsInCombat() || !target->IsInMap(bot)) return false;
    for (Player* member : LiveGroupMembers(group))
    {
        if (!member->IsInWorld() || !member->IsAlive() || !member->IsInMap(bot)) continue;
        auto engaged = [target](Unit* unit)
        {
            return unit && (target->GetVictim() == unit || unit->GetVictim() == target ||
                target->GetThreatManager().getThreat(unit) > 0.0f);
        };
        if (engaged(member) || engaged(member->GetPet())) return true;
    }
    return false;
}

Unit* GrindTargetValue::Calculate()
{
    uint32 memberCount = 1;
    Group* group = bot->GetGroup();
    if (group)
        memberCount = group->GetMembersCount();

    Unit* target = NULL;
    uint32 assistCount = 0;
    while (!target && assistCount < memberCount)
    {
        target = FindTargetForGrinding(assistCount++);
    }

    // Idle-starter fallback: the normal scan found nothing and the bot holds
    // no travel destination, so without this it idles until a mob wanders
    // into the 60 yd scan. A low-level masterless bot then walks to the
    // nearest in-cap XP mob instead of gossip-touring the camp.
    if (!target)
        target = FindIdleFallbackTarget();

    return target;
}

Unit* GrindTargetValue::FindTargetForGrinding(int assistCount)
{
    Group* group = bot->GetGroup();

    // TEMP-DEBUG(grind-target): the existing "debug grind" strategy only reaches a
    // real player master via TellPlayer, which silently no-ops for random bots (no
    // master to tell) - mirror the same verdict to a file so masterless random bots
    // are traceable too, tagging the reaction (hostile/neutral/friendly) to see if
    // neutral starting-zone wildlife is being systematically skipped. Remove once
    // the "bots not picking fights" investigation concludes.
    auto logGrind = [&](Unit* u, const std::string& reason)
    {
        if (ai->HasStrategy("debug grind", BotState::BOT_STATE_NON_COMBAT))
            ai->TellPlayer(GetMaster(), chat->formatWorldobject(u) + " " + reason);

        if (sPlayerbotAIConfig.hasLog("grind_target.csv"))
        {
            std::ostringstream out;
            out << sPlayerbotAIConfig.GetTimestampStr() << "+00,";
            out << bot->GetName() << ",\"" << u->GetName() << "\"," << u->GetEntry() << ",";
            out << (int)sServerFacade.IsHostileTo(bot, u) << "," << (int)sServerFacade.IsFriendlyTo(bot, u) << ",";
            out << bot->GetDistance(u) << ",\"" << reason << "\"";
            sPlayerbotAIConfig.log("grind_target.csv", out.str().c_str());
        }
    };

    int const maxLevelOver = MaxGrindLevelOverBot(bot, ai);

    // A mob an active quest asks for is skipped by the level cap while the
    // bot is below level 10 without a real player master: a level-2 bot on a
    // quest trip still cannot kill a level-5+ mob, and ordering it only
    // produces the corpse the destination gate above now refuses to walk to
    // (62% of level 1-4 pool deaths were by mobs 2+ levels above). From level
    // 10, or with a real player master, quest work keeps the old exemption.
    bool const questWorkCapped = bot->GetLevel() < 10 && !ai->HasRealPlayerMaster();
    auto levelTooHigh = [&](Unit* unit)
    {
        if (bot->InBattleGround() || unit->getObjectGuid().IsPlayer() ||
            (int)unit->GetLevel() - (int)bot->GetLevel() <= maxLevelOver)
            return false;

        if (questWorkCapped)
            return true;

        return !AI_VALUE2(bool, "need for quest", std::to_string(unit->GetEntry()));
    };

    std::list<ObjectGuid> attackers = context->GetValue<std::list<ObjectGuid>>("possible attack targets")->Get();
    for (std::list<ObjectGuid>::iterator i = attackers.begin(); i != attackers.end(); i++)
    {
        Unit* unit = ai->GetUnit(*i);
        if (!unit || !sServerFacade.IsAlive(unit) || !IsAllowedInstanceTarget(ai, unit))
            continue;

        // Belt and braces: "possible attack targets" is built from "attackers", which
        // already refuses an evading creature, but this loop trusts a cached list and
        // returns on the first hit - so the one predicate that decides whether the mob
        // can be hurt at all is applied here as well, with a reason in the grind log.
        // The core flags a creature it cannot path to long before it walks home:
        // m_TargetNotReachableTimer > 3 s (IsEvadeBecauseTargetNotReachable) while the
        // full evade reset takes 24 s. An order placed in that window never lands.
        if (unit->IsCreature() && static_cast<Creature*>(unit)->IsEvadeBecauseTargetNotReachable())
        {
            logGrind(unit, "(hostile) ignored (unreachable).");
            continue;
        }
        if (unit->IsCreature() && static_cast<Creature*>(unit)->IsInEvadeMode())
        {
            logGrind(unit, "(hostile) ignored (evading).");
            continue;
        }

        // Solo bots (no master at all) are bounded by scan radius only; any
        // follower keeps the free-move leash so grind never picks a target the
        // follow strategy would immediately pull it back from.
        if (!bot->InBattleGround() && ai->GetMaster() && !CanFreeMoveValue::CanFreeTarget(ai, GuidPosition(unit)))
        {
            logGrind(unit, "(hostile) ignored (out of free range).");
            continue;
        }

        // Self-defence has no level cap (donor mod-playerbots
        // GrindTargetValue::FindTargetForGrinding returns the first live
        // attacker unconditionally): a mob already fighting the bot must be
        // answered however far above it stands. The +1 grind cap stays on
        // NEW pulls in the possible-targets loop below (levelTooHigh there
        // is untouched); evade/unreachable and follower-leash guards above
        // stay. Without this the pick comes back null on a taker corridor,
        // AttackAnythingAction::isUseful bails before its revenge block, and
        // the bot walks through +2 mobs without a swing (Renees hand-ins:
        // 3/83 fought back vs 48% on grind trips, Oct 2026 pool).
        logGrind(unit, "(hostile) selected.");
        return unit;
    }

    std::list<ObjectGuid> targets = *context->GetValue<std::list<ObjectGuid> >("possible targets");

    if (targets.empty())
        return NULL;

    float distance = 0;
    Unit* result = NULL;

    bool travelTargetWorking = AI_VALUE(bool, "travel target working");
    bool travelTargetTraveling = AI_VALUE(bool, "travel target traveling");
    TravelTarget* travelTarget = AI_VALUE(TravelTarget*, "travel target");
    bool isGrindTravelDest = travelTarget && typeid(travelTarget->GetDestination()) == typeid(GrindTravelDestination);

    struct MemberInfo {
        Player* player;
        float x, y;
    };
    std::vector<MemberInfo> groupMembers;
    if (group)
    {
        Group::MemberSlotList const& groupSlot = group->GetMemberSlots();
        groupMembers.reserve(groupSlot.size());
        for (Group::member_citerator itr = groupSlot.begin(); itr != groupSlot.end(); itr++)
        {
            Player* member = sObjectMgr.GetPlayer(itr->guid);
            if (member && sServerFacade.IsAlive(member))
                groupMembers.push_back({ member, member->getPositionX(), member->getPositionY() });
        }
    }

    std::unordered_map<uint32, bool> needForQuestCache;
    PickBehindWall resultFree;

    for (std::list<ObjectGuid>::iterator tIter = targets.begin(); tIter != targets.end(); tIter++)
    {
        Unit* unit = ai->GetUnit(*tIter);
        if (!unit || !IsAllowedInstanceTarget(ai, unit))
            continue;

        // AiPlayerbot.GrindSkipPlayers: a fight with a player is begun by "attack enemy player" and its rules (no
        // graveyard, level odds, one answer per meeting), never by the search for a mob. A player's pet would start
        // the same fight. One that already fights the bot is no new target: the attackers loop above misses casters.
        Player* const ownerPlayer = unit->GetCharmerOrOwnerPlayerOrPlayerItself();
        if (TortoiseBots::GrindPassesOver(TortoiseBots::GrindSkipPlayers().load(std::memory_order_relaxed),
            bot->InBattleGround(), ownerPlayer != nullptr,
            [&] { return WorldPvpSeekChecks::Fights(ai, bot, ownerPlayer); }))
        {
            ++TortoiseBots::PvpStartsCounts().grindPlayers;
            logGrind(unit, "ignored (a player or a player's pet).");
            continue;
        }

        if (abs(bot->getPositionZ() - unit->getPositionZ()) > sPlayerbotAIConfig.spellDistance)
        {
            logGrind(unit, "ignored (to far above/below).");
            continue;
        }

        // As above: solo bots skip, followers keep the leash. The old "far from
        // master" block is gone: it was unreachable (the master local was nulled
        // for real players, which never have an AI), and CanFreeTarget already
        // bounds followers to free-move range around the follow target.
        if (!bot->InBattleGround() && ai->GetMaster() && !CanFreeMoveValue::CanFreeTarget(ai, GuidPosition(unit))) //Do not grind mobs far away from master.
        {
            logGrind(unit, "ignored (out of free range).");
            continue;
        }

        if (levelTooHigh(unit))
        {
            logGrind(unit, std::to_string((int)unit->GetLevel() - (int)bot->GetLevel()) + " levels above bot).");
            continue;
        }

        // No player pull while either side is fresh from a revive: pool bots of
        // both factions revived at one shared spirit healer and killed each
        // other in a loop. Self-defence (the attackers loop above) still fights.
        if (Player* victim = unit->ToPlayer())
        {
            PlayerbotAI* victimAi = PlayerbotAIStorage::Instance().GetAI(victim);
            if (ai->InReviveGrace() || (victimAi && victimAi->InReviveGrace()) ||
                victim->HasAura(SPELL_ID_PASSIVE_RESURRECTION_SICKNESS))
            {
                logGrind(unit, "ignored (revive grace).");
                continue;
            }
        }

        Creature* creature = dynamic_cast<Creature*>(unit);
        if (creature && creature->GetCreatureInfo() && creature->GetCreatureInfo()->rank > CREATURE_ELITE_NORMAL && !AI_VALUE(bool, "can fight elite"))
        {
            logGrind(unit, "ignored (can not fight elites currently).");
            continue;
        }

        if (!AttackersValue::IsValid(unit, bot, nullptr, false, false))
        {
            logGrind(unit, "ignored (is pet or evading/unkillable).");
            continue;
        }
        // Issue #872: an autonomous alt never PICKS a target whose kill
        // lowers a reputation on its own. Self-defence (the attackers loop
        // above) still answers anything that attacks it, and rep lost in a
        // group fight is accepted. The core's ReputationOnKill table says
        // whose kill moves which standing and by how much.
        if (TortoiseBots::AltBotService::Instance().IsAutonomous(bot->GetObjectGuid()) &&
            unit->IsCreature())
        {
            Creature const* creature = static_cast<Creature const*>(unit);
            ReputationOnKillEntry const* rep = sObjectMgr.GetReputationOnKillEntry(creature->GetEntry());
            bool killLowersRep = rep && (rep->repvalue1 < 0 || rep->repvalue2 < 0);
            if (!TortoiseBots::AltBotMayPickTarget(killLowersRep))
            {
                logGrind(unit, "ignored (kill lowers reputation).");
                continue;
            }
        }

        if (!PossibleAttackTargetsValue::IsPossibleTarget(unit, bot, sPlayerbotAIConfig.sightDistance, false))
        {
            logGrind(unit, "ignored (tapped, cced or out of range).");
            continue;
        }

        // Wild XP-granting type-8 beasts (Deer/Cow) are fair game, not critter
        // skips: gate the skip on the grey-level/no-XP verdict. Pre-attack
        // MaNGOS::XP::Gain is 0 for any creature nobody has damaged yet.
        if (creature && creature->GetCreatureType() == CREATURE_TYPE_CRITTER && !bot->IsHonorOrXPTarget(unit) && urand(0, 10))
        {
            logGrind(unit, "ignored (ignore critters).");
            continue;
        }

        float newdistance = sServerFacade.getDistance2d(bot, unit);

        uint32 entry = unit->GetEntry();
        bool needForQuest = false;
        if (entry)
        {
            auto cacheIt = needForQuestCache.find(entry);
            if (cacheIt != needForQuestCache.end())
            {
                needForQuest = cacheIt->second;
            }
            else
            {
                needForQuest = AI_VALUE2(bool, "need for quest", std::to_string(entry));
                needForQuestCache[entry] = needForQuest;
            }
        }

        if (entry && !needForQuest)
        {
            // Was < 99 (99% skip chance for anything not tied to an active quest
            // objective) - with grind_target.csv logging live, this was confirmed as
            // the dominant reason bots weren't engaging: 23,863 "no grind target
            // found" against only 664 successful selections in one run, and the
            // rejected candidates were overwhelmingly real, appropriate-level,
            // killable mobs (Rat, Ragged Young Wolf, Duskbat, Defias Cutpurse, etc.),
            // not grey/no-XP ones - bots were holding out for quest-specific kills
            // almost exclusively instead of grinding on anything nearby. Lowered so
            // bots still lean toward quest-relevant kills when traveling somewhere
            // specific, but no longer skip everything else 99% of the time.
            if (urand(0, 100) < 20 && travelTargetWorking && !isGrindTravelDest)
            {
                logGrind(unit, "ignored (not needed for active quest).");
                continue;
            }
            // A grey (no-XP) creature is never worth starting a fight over (issue
            // #396): an autonomous pool bot skips it outright, mirroring the donor
            // mod-playerbots hard gate (!bot->isHonorOrXPTarget). Self-defence still
            // applies (the attackers loop above returns before this), quest-objective
            // kills stay allowed (needForQuest branch), and bots with a real-player
            // master keep the old probabilistic lean so explicit orders are unchanged.
            else if (creature && !bot->IsHonorOrXPTarget(unit))
            {
                if (!ai->HasRealPlayerMaster() && !bot->InBattleGround())
                {
                    logGrind(unit, "ignored (grey, no xp).");
                    continue;
                }
                if (urand(0, 50))
                {
                    logGrind(unit, "ignored (not xp and not needed for quest).");
                    continue;
                }
            }
            else if (urand(0, 100) < 75)
            {
                logGrind(unit, "increased distance (not needed for quest).");
                newdistance += 20;
            }
        }

        if (!bot->InBattleGround() && GetTargetingPlayerCount(unit) > assistCount)
        {
            logGrind(unit, std::to_string(GetTargetingPlayerCount(unit)) + " bots already targeting).");
            newdistance =+ GetTargetingPlayerCount(unit) * 5;
        }

        // Elite camps: same data-only gate as the idle fallback below — a
        // mob standing next to a near-level elite is skipped for a
        // solo masterless pool bot before it becomes the best candidate
        // (the elite social-aggros into the "fair" fight). Candidate-gated
        // like the fallback (only a mob nearer than the current best pays
        // the index query); groups and real-player-mastered bots keep
        // today's behaviour. Self-defence (the attackers loop above) still
        // answers anything already fighting the bot.
        if (EventTouch(bot, unit) == TortoiseBots::EventEnemies::Touch::Waiting)
        {
            logGrind(unit, "ignored (its event's fight is not on yet).");
            continue;
        }
        PickBehindWall free;
        bool const nearerThanBest = !result || newdistance < distance;
        if (nearerThanBest &&
            ai::EliteCampDangerApplies(sRandomBotFacade.IsFreeBot(bot) && !ai->HasRealPlayerMaster(),
                ai->HasRealPlayerMaster(), TortoiseBots::HasStrongParty(bot), bot->GetLevel()))
        {
            if (EliteCampBarsPick(bot, WorldPosition(unit), free))
            {
                logGrind(unit, "ignored (elite camp).");
                continue;
            }
        }

        if (ai::EliteAvoidEarlyOn())
        {
            // Its rays are for a mob that can still win: a solo bot never picks one that is not nearer.
            if (nearerThanBest && EliteBarsPick(ai, bot, unit, free))
            {
                logGrind(unit, "ignored (an elite, or an elite near sees it).");
                continue;
            }
        }
        else if (Unit* elite = AI_VALUE(Unit*, "dangerous elite"))
        {
            if (elite != unit && unit->IsWithinDist(elite, ai::ROAMING_ELITE_AVOID_YD))
            {
                logGrind(unit, "ignored (roaming elite near).");
                continue;
            }
        }

        if (group)
        {
            Group::MemberSlotList const& groupSlot = group->GetMemberSlots();
            for (Group::member_citerator itr = groupSlot.begin(); itr != groupSlot.end(); itr++)
            {
                Player* member = sObjectMgr.GetPlayer(itr->guid);
                if (!member || !sServerFacade.IsAlive(member))
                    continue;

                newdistance = sServerFacade.getDistance2d(member, unit);
                if (!result || newdistance < distance)
                {
                    distance = newdistance;
                    result = unit;
                    resultFree = free;
                }
            }
        }
        else
        {
            if (!result || (newdistance < distance && urand(0, abs(distance - newdistance)) > sPlayerbotAIConfig.sightDistance * 0.1))
            {
                distance = newdistance;
                result = unit;
                resultFree = free;
            }
        }
    }

    // One pathfind per pick, on the winner only: a candidate across a mine shaft or
    // cliff walls the bot (bot spends 24 s attacking air, the core evades the mob).
    if (result && result->IsCreature())
    {
        Creature* picked = static_cast<Creature*>(result);
        bool reachable = !picked->IsEvadeBecauseTargetNotReachable();
        if (reachable)
        {
            static uint16_t profPathSlot = 0;
            ai::turnprof::SectionScope profPath(profPathSlot, "grind pick path check");
            reachable = GrindCanPathTo(bot, result, GrindPathCheckCapped());
        }
        if (!reachable)
        {
            logGrind(result, "ignored (no path).");
            result = NULL;
        }
    }
    if (result)
    {
        logGrind(result, "selected.");
        NotePickBehindWall(ai, result, resultFree);
    }
    else if (sPlayerbotAIConfig.hasLog("grind_target.csv"))
    {
        std::ostringstream out;
        out << sPlayerbotAIConfig.GetTimestampStr() << "+00,";
        out << bot->GetName() << ",\"none\",0,0,0,0,\"no grind target found\"";
        sPlayerbotAIConfig.log("grind_target.csv", out.str().c_str());
    }
    if (!result && ai->HasStrategy("debug grind", BotState::BOT_STATE_NON_COMBAT))
    {
        ai->TellPlayer(GetMaster(), "No grind target found.");
    }

    return result;
}

Unit* GrindTargetValue::FindIdleFallbackTarget()
{
    // Gate first, scan never: the wider grid visit only runs for an idle
    // bot with no journey and an empty normal pick (see
    // GrindIdleFallbackAllowed in GrindSpotPolicy.h). Everything else keeps
    // today's behaviour. Called only when the normal pick came back empty,
    // so normalPickEmpty is true by construction.
    TravelTarget* travelTarget = AI_VALUE(TravelTarget*, "travel target");
    if (!ai::GrindIdleFallbackAllowed(sRandomBotFacade.IsFreeBot(bot) && !ai->HasRealPlayerMaster(),
        bot->GetLevel(), travelTarget && travelTarget->IsActive(),
        sServerFacade.IsInCombat(bot), bot->InBattleGround(),
        WorldPosition(bot).isOverworld(), AI_VALUE(bool, "can move around"), true))
        return nullptr;

    uint32 const nowMs = WorldTimer::getMSTime();
    if (lastIdleFallbackMs && nowMs - lastIdleFallbackMs < ai::GRIND_IDLE_FALLBACK_INTERVAL_MS)
        return nullptr;
    lastIdleFallbackMs = nowMs;
    // The normal 60 yd scan is empty by construction here: look a little
    // wider for the nearest mob the bot can actually fight. Every per-mob
    // gate mirrors the normal pick - in-cap only (PullGrindLevelCap, never
    // loosened), XP-paying only (no greys), attackable, unclaimed - plus a
    // path check per candidate so the order never becomes the 50 yd stare
    // the reach action then has to give up on.
    std::list<Unit*> units;
    MaNGOS::AnyUnfriendlyUnitInObjectRangeCheck u_check(bot, bot, ai::GRIND_IDLE_FALLBACK_RANGE_YD);
    MaNGOS::UnitListSearcher<MaNGOS::AnyUnfriendlyUnitInObjectRangeCheck> searcher(units, u_check);
    Cell::VisitAllObjects(bot, searcher, ai::GRIND_IDLE_FALLBACK_RANGE_YD);

    int const maxLevelOver = MaxGrindLevelOverBot(bot, ai);
    Unit* best = nullptr;
    float bestDist = 0.0f;
    bool const capped = GrindPathCheckCapped();
    // capped: the candidates that pass the cheap gates, asked nearest first after the scan.
    std::vector<std::pair<float, Unit*>> nearestFirst;

    // Above the starter band the fallback walks into real camps, so the
    // travel layer's own survival gates apply: no mob inside a camp the
    // bot keeps dying in (issue #398), and no mob whose surroundings
    // hold hostiles past the grind cap (PointDangerPolicy.h, #418).
    // Both are data-only reads (avoidance list, static spawn index),
    // run only for a candidate nearer than the current best.
    PickBehindWall bestFree;
    auto const dangerous = [&](Unit* unit, PickBehindWall& free)
    {
        WorldPosition mobPos(unit);
        if (ai->IsDeathSpotAvoided(mobPos.GetMapId(), mobPos.getX(), mobPos.getY(), nowMs))
            return true;
        bool const eliteCampRule = ai::EliteCampDangerApplies(sRandomBotFacade.IsFreeBot(bot) && !ai->HasRealPlayerMaster(),
            ai->HasRealPlayerMaster(), TortoiseBots::HasStrongParty(bot), bot->GetLevel());
        uint32 const highestNear = mobPos.GetHighestHostileLevelNear(ai::POINT_DANGER_RADIUS_YD, bot->GetTeam(),
            ai::LevelRuleCountsElites(ai::EliteAvoidEarlyOn(), eliteCampRule));
        if (highestNear != 0 && ai::PointDangerous((int)highestNear, bot->GetLevel()))
            return true;
        // Elite camps: skip a mob camped next to a near-level
        // rank-1 elite for a solo masterless pool bot (fair-fight losses).
        // Groups and real-player-mastered bots keep today's behaviour.
        if (eliteCampRule)
        {
            if (EliteCampBarsPick(bot, mobPos, free))
                return true;
        }
        if (ai::EliteAvoidEarlyOn())
            return EliteBarsPick(ai, bot, unit, free);
        if (Unit* elite = AI_VALUE(Unit*, "dangerous elite"))
        {
            if (elite != unit && unit->IsWithinDist(elite, ai::ROAMING_ELITE_AVOID_YD))
                return true;
        }
        return false;
    };
    static uint16_t profPathSlot = 0;

    for (Unit* unit : units)
    {
        if (!unit || !sServerFacade.IsAlive(unit) || !IsAllowedInstanceTarget(ai, unit))
            continue;

        Creature* creature = dynamic_cast<Creature*>(unit);
        if (!creature)
            continue;
        if (EventTouch(bot, unit) == TortoiseBots::EventEnemies::Touch::Waiting)
            continue;

        if (creature->IsEvadeBecauseTargetNotReachable())
            continue;
        if (creature->IsInEvadeMode())
            continue;

        if ((int)unit->GetLevel() - (int)bot->GetLevel() > maxLevelOver)
            continue;

        if (creature->GetCreatureInfo() && creature->GetCreatureInfo()->rank > CREATURE_ELITE_NORMAL &&
            !AI_VALUE(bool, "can fight elite"))
            continue;

        if (!AttackersValue::IsValid(unit, bot, nullptr, false, false))
            continue;

        if (!PossibleAttackTargetsValue::IsPossibleTarget(unit, bot, ai::GRIND_IDLE_FALLBACK_RANGE_YD, false))
            continue;

        // Grey (no-XP) creatures are never worth starting a fight over, and
        // critters only when they pay XP (issue #396). Revenge still applies
        // through the attackers loop, which runs before this.
        if (!bot->IsHonorOrXPTarget(unit))
            continue;

        float const dist = sServerFacade.GetDistance2d(bot, unit);
        if (capped)
        {
            nearestFirst.emplace_back(dist, unit);
            continue;
        }
        if (best && !(dist < bestDist))
            continue;

        PickBehindWall free;
        if (dangerous(unit, free))
            continue;

        bool reachable;
        {
            ai::turnprof::SectionScope profPath(profPathSlot, "grind fallback path check");
            reachable = GrindCanPathTo(bot, unit, false);
        }
        if (!reachable)
            continue;

        best = unit;
        bestDist = dist;
        bestFree = free;
    }

    if (capped)
    {
        // The old loop ends on the nearest candidate that passes the danger gates and the path
        // check; asked nearest first, that is the first one to pass both. Stable, so equal
        // distances keep the grid's order.
        std::stable_sort(nearestFirst.begin(), nearestFirst.end(),
            [](std::pair<float, Unit*> const& a, std::pair<float, Unit*> const& b) { return a.first < b.first; });
        uint32 pathChecks = 0;
        for (auto const& candidate : nearestFirst)
        {
            PickBehindWall free;
            if (dangerous(candidate.second, free))
                continue;
            if (pathChecks >= kGrindFallbackPathChecks)
            {
                static uint16_t profCapSlot = 0;
                ai::turnprof::SectionScope profCap(profCapSlot, "count grind fallback path checks capped");
                break;
            }
            ++pathChecks;
            bool reachable;
            {
                ai::turnprof::SectionScope profPath(profPathSlot, "grind fallback path check");
                reachable = GrindCanPathTo(bot, candidate.second, true);
            }
            if (reachable)
            {
                best = candidate.second;
                bestFree = free;
                break;
            }
        }
    }

    if (best)
        NotePickBehindWall(ai, best, bestFree);
    return best;
}

int GrindTargetValue::GetTargetingPlayerCount( Unit* unit )
{
    Group* group = bot->GetGroup();
    if (!group)
        return 0;

    int count = 0;
    Group::MemberSlotList const& groupSlot = group->GetMemberSlots();
    for (Group::member_citerator itr = groupSlot.begin(); itr != groupSlot.end(); itr++)
    {
        Player *member = sObjectMgr.GetPlayer(itr->guid);
        if( !member || !sServerFacade.IsAlive(member) || member == bot)
            continue;

        PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(member);
        if ((ai && *ai->GetAiObjectContext()->GetValue<Unit*>("current target") == unit) ||
            (!ai && member->GetSelectionGuid() == unit->getObjectGuid()))
            count++;
    }

    return count;
}

Unit* DangerousEliteValue::Calculate()
{
    if (!EliteDangerApplies(ai, bot))
        return nullptr;

    return ClosestHostileElite(ai, bot, AI_VALUE(std::list<ObjectGuid>, "possible targets"), ai::EliteAvoidEarlyOn(),
        [](Creature*) { return true; });
}

Unit* RoamingEliteValue::Calculate()
{
    if (!EliteDangerApplies(ai, bot))
        return nullptr;

    bool validated = false;
    std::list<ObjectGuid> const units = KeptUnitsNear(ai, validated);
    return ClosestHostileElite(ai, bot, units, true, [&](Creature* creature)
    {
        return IsRoaming(creature) && (validated || PossibleTargetsValue::IsValid(creature, bot));
    });
}

std::list<ObjectGuid> HostileElitesValue::Calculate()
{
    std::list<ObjectGuid> elites;
    if (!EliteDangerApplies(ai, bot))
        return elites;

    bool validated = false;
    for (ObjectGuid const& guid : KeptUnitsNear(ai, validated))
    {
        Creature* creature = dynamic_cast<Creature*>(ai->GetUnit(guid));
        if (creature && creature->IsAlive() && IsEliteRank(creature) &&
            (validated || PossibleTargetsValue::IsValid(creature, bot)) && sServerFacade.IsHostileTo(creature, bot) &&
            EventTouch(bot, creature) == TortoiseBots::EventEnemies::Touch::None)
            elites.push_back(guid);
    }
    return elites;
}

ai::EliteAvoidPick ai::PickRoamingElite(PlayerbotAI* ai)
{
    EliteAvoidPick pick;
    if (!EliteAvoidEarlyOn() && !sPlayerbotAIConfig.hasLog("bot_events.csv"))
        return pick;

    Player* bot = ai->GetBot();
    bool const early = EliteAvoidEarlyOn();
    std::vector<std::pair<float, Creature*>> nearestFirst;
    auto const add = [&](Creature* elite)
    {
        if (elite && elite->IsAlive() && bot->IsWithinDist(elite, EliteAvoidStartYd(elite->GetAttackDistance(bot))))
            nearestFirst.emplace_back(bot->GetDistance(elite), elite);
    };
    if (!early)
        add(dynamic_cast<Creature*>(ai->GetAiObjectContext()->GetValue<Unit*>("roaming elite")->Get()));
    else
        for (ObjectGuid const& guid : ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid>>("hostile elites")->Get())
        {
            Creature* elite = dynamic_cast<Creature*>(ai->GetUnit(guid));
            if (elite && IsRoaming(elite))
                add(elite);
        }
    std::stable_sort(nearestFirst.begin(), nearestFirst.end(),
        [](std::pair<float, Creature*> const& a, std::pair<float, Creature*> const& b) { return a.first < b.first; });

    for (auto const& entry : nearestFirst)
    {
        Creature* elite = entry.second;
        NoteEliteMeeting(ai, elite, EliteMeetingRow::Seen);
        Unit* victim = elite->GetVictim();
        if (victim && (victim == bot || victim->GetCharmerOrOwnerGuid() == bot->GetObjectGuid()))
        {
            NoteEliteMeeting(ai, elite, EliteMeetingRow::OnBot);
            return pick;
        }

        if (early)
        {
            bool los = false;
            {
                static uint16_t profRaySlot = 0;
                turnprof::SectionScope profRay(profRaySlot, "elite step-away rays");
                los = elite->IsWithinLOSInMap(bot);
            }
            if (!ai->GetAiObjectContext()->GetValue<EliteMeetings&>("elite meetings")->Get().sight.Sees(
                elite->GetObjectGuid().GetRawValue(), los, WorldTimer::getMSTime()))
            {
                NoteEliteMeeting(ai, elite, EliteMeetingRow::Hidden);
                continue;
            }
        }

        pick.elite = elite;
        pick.startYd = EliteAvoidStartYd(elite->GetAttackDistance(bot));
        pick.stepYd = EliteAvoidStepYd(pick.startYd);
        return pick;
    }
    return pick;
}

void ai::NoteCampFree(PlayerbotAI* ai, Unit* mob, uint32 campLevel)
{
    if (!mob || !sPlayerbotAIConfig.hasLog("bot_events.csv"))
        return;
    if (!ai->GetAiObjectContext()->GetValue<EliteMeetings&>("elite meetings")->Get().NoteCampFree(WorldTimer::getMSTime()))
        return;

    Player* bot = ai->GetBot();
    std::ostringstream out;
    out << std::fixed << std::setprecision(1) << "mob=" << mob->GetEntry() << " mobguid=" << mob->GetGUIDLow()
        << " mobdist=" << bot->GetDistance(mob) << " camplevel=" << campLevel << " botlevel=" << bot->GetLevel()
        << " switch=" << (EliteAvoidEarlyOn() ? 1 : 0) << " los=0";
    sPlayerbotAIConfig.logEvent(ai, "EliteAvoid", "campfree", out.str());
}

void ai::NoteEliteMeeting(PlayerbotAI* ai, Creature* elite, EliteMeetingRow row, Unit* mob)
{
    if (!elite || !sPlayerbotAIConfig.hasLog("bot_events.csv"))
        return;
    if (!ai->GetAiObjectContext()->GetValue<EliteMeetings&>("elite meetings")->Get().Note(elite->GetObjectGuid().GetRawValue(), row, WorldTimer::getMSTime()))
        return;

    Player* bot = ai->GetBot();
    float const aggroYd = elite->GetAttackDistance(bot);
    std::ostringstream out;
    out << std::fixed << std::setprecision(1) << "entry=" << elite->GetEntry() << " guid=" << elite->GetGUIDLow()
        << " dist=" << bot->GetDistance(elite) << " aggro=" << aggroYd << " start=" << EliteAvoidStartYd(aggroYd)
        << " botlevel=" << bot->GetLevel() << " elitelevel=" << elite->GetLevel()
        << " gap=" << (int)elite->GetLevel() - (int)bot->GetLevel()
        << " combat=" << (ai->IsStateActive(BotState::BOT_STATE_COMBAT) ? 1 : 0)
        << " switch=" << (EliteAvoidEarlyOn() ? 1 : 0) << " los=" << (elite->IsWithinLOSInMap(bot) ? 1 : 0);
    if (mob)
        out << " mob=" << mob->GetEntry() << " mobguid=" << mob->GetGUIDLow() << " mobdist=" << bot->GetDistance(mob);
    sPlayerbotAIConfig.logEvent(ai, "EliteAvoid", EliteMeetingRowName(row), out.str());
}
