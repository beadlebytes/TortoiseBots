
#include "playerbot/MountDismountPolicy.h"
#include "playerbot/InstanceWorldReads.h"
#include "playerbot/policy/travel/MountShopPolicy.h"
#include "playerbot/GroupMembers.h"
#include "playerbot/playerbot.h"
#include "CheckMountStateAction.h"
#include "playerbot/strategy/values/PositionValue.h"
#include "playerbot/ServerFacade.h"
#include "playerbot/strategy/values/MountValues.h"
#include "Battlegrounds/BattleGroundWS.h"
#include "playerbot/TravelMgr.h"
#include "runtime/T4ParallelAudit.h"
#include "runtime/TownVisitPolicy.h"
#include "host/ModuleLog.h"

using namespace ai;

namespace
{
    // The bot's own listed mount (LowLevelMountShare) goes before every other mount of the same speed; it is
    // 0 from level 40 on, so the racial order is untouched.
    int MountPreference(Player* bot, uint32 ownLowLevelSpell, MountValue const& mount)
    {
        if (ownLowLevelSpell && mount.GetSpellId() == ownLowLevelSpell)
            return 3;
        return MountShopPolicy::GetMountPreference(bot->GetRace(), bot->GetLevel(), mount.GetItemId(), mount.GetSpellId());
    }

    struct BestMount
    {
        uint32 speed = 0; // 0: nothing usable here
        uint32 spell = 0;
    };

    // Best mount usable HERE at the rider's real speed: one SKILL_RIDING
    // lookup, then bot-aware scoring (turtle 9% at 18, 60 at 75, 100 at
    // 150). Same usability gates as Mount(): location first, then item
    // presence and spell ownership, so an AQ-only 99% mount outside AQ (or
    // a missing item) cannot collapse the threshold.
    BestMount BestMountHere(Player* bot, PlayerbotAI* ai, std::vector<MountValue> mounts)
    {
        uint32 riderSpeed = MountValue::GetRiderMountSpeed(bot);
        BestMount best;
        int bestPreference = -1;
        uint32 const ownLowLevelSpell = MountValue::GetLowLevelMountSpell(bot);
        for (auto& mount : mounts)
        {
            if (!mount.IsValidLocation(bot))
                continue;
            if (mount.IsItem() && !FindItemByEntryCompat(bot, mount.GetItemProto()->ItemId))
                continue;
            if (!mount.IsItem() && !ai->HasSpell(mount.GetSpellId()))
                continue;
            uint32 speed = mount.GetSpeedFor(bot, riderSpeed);
            int pref = MountPreference(bot, ownLowLevelSpell, mount);
            if (speed > best.speed || (speed == best.speed && pref > bestPreference))
            {
                best.speed = speed;
                best.spell = mount.GetSpellId();
                bestPreference = pref;
            }
        }
        return best;
    }

    float BreakEvenYd(Player* bot, BestMount const& best)
    {
        // Real cast time of the winning mount: instant forms (travel form 783)
        // report 0 ms (usable on the move) and mount for any trip. Only when
        // the DBC entry is missing do we fall back to 3000 ms.
        float castSec = 3.0f;
        if (SpellEntry const* spellInfo = sServerFacade.LookupSpellInfo(best.spell))
            castSec = GetSpellCastTime(spellInfo, bot) / 1000.0f;
        // breakEven = runSpeed * castTime / (mountBonus), where mountBonus is
        // the fractional gain (speed % / 100). Base run is 7 y/s in 1.12.
        return 7.0f * castSec / (best.speed / 100.0f) * sPlayerbotAIConfig.mountBreakEvenFactor;
    }

    // Holds a value the rule read in the last kFreshSec: an older one held nothing back.
    constexpr uint32 kFreshSec = 10;
    template <class T>
    bool HoldsFresh(AiObjectContext* context, char const* name)
    {
        auto* const value = dynamic_cast<CalculatedValue<T>*>(context->GetValue<T>(name));
        return value && value->HasCachedValue() && !value->Expired(kFreshSec) && value->LazyGet();
    }
    // The same for a value that says no.
    bool SaysNoFresh(AiObjectContext* context, char const* name)
    {
        auto* const value = dynamic_cast<CalculatedValue<bool>*>(context->GetValue<bool>(name));
        return value && value->HasCachedValue() && !value->Expired(kFreshSec) && !value->LazyGet();
    }
}

uint64 extractGuid(WorldPacket& packet);

bool CheckMountStateAction::Execute(Event& event)
{
    Player* requester = event.GetOwner() ? event.GetOwner() : GetMaster();
    bool const acted = Decide(requester);
    safeMountRoll = -1;
    return acted;
}

bool CheckMountStateAction::DebugMount() const
{
    return !planOnly && ai->HasStrategy("debug mount", BotState::BOT_STATE_NON_COMBAT);
}

bool CheckMountStateAction::Decide(Player* requester)
{
    Player* groupMaster = ai->GetGroupMaster();

    if (bot->IsMounted() && (bot->GetTransport() || bot->IsTaxiFlying() || bot->IsBeingTeleported()))
    {
        if (DebugMount())
            ai->TellPlayerNoFacing(requester, "Unmount. On a taxi or a boat/zeppelin.");

        return UnMount();
    }

    bool hasAttackers = AI_VALUE(bool, "has attackers");
    bool hasEnemy = AI_VALUE(bool, "has enemy player targets") || AI_VALUE(Unit*, "dps target");

    bool farFromMaster = false;

    if(groupMaster)
        farFromMaster = bot->GetMapId() != groupMaster->GetMapId() || bot->GetDistance(groupMaster) > sPlayerbotAIConfig.sightDistance;

    bool canAttackTarget = false;
    bool shouldChaseTarget = false;
    bool farFromTarget = false;
    // The target the combat decision below can dismount for (a dps pick the
    // engine holds, or an enemy player pick). Null when there is no enemy.
    Unit* fightTarget = AI_VALUE(Unit*, "dps target");
    if (!fightTarget)
        fightTarget = AI_VALUE(Unit*, "enemy player target");

    if (hasEnemy)
    {
        float distToTarget = AI_VALUE(Unit*, "current target") ? AI_VALUE2(float, "distance", "current target") : 0;
        canAttackTarget = sServerFacade.IsDistanceLessThan(distToTarget, GetAttackDistance());
        shouldChaseTarget = sServerFacade.IsDistanceGreaterThan(distToTarget, 45.0f) && AI_VALUE2(bool, "moving", "current target");
        farFromTarget = sServerFacade.IsDistanceGreaterThan(distToTarget, 40.0f);
    }

    bool IsMounted = AI_VALUE2(uint32, "current mount speed", "self target");
    bool IsLeaderMounted = groupMaster && AI_VALUE2(uint32, "current mount speed", "master target");

    //Mount up in battle grounds
    if (bot->InBattleGround())
    {
        if ((bot->GetPositionZ() - ai::InstanceReads::Height(WorldPosition(bot), bot)) < -5.0f)
            return UnMount();

        if (!canAttackTarget)
        {
            if (!hasAttackers || (farFromTarget && !bot->IsInCombat()))
            {
                if (CanMountInBg())
                {
                    if (DebugMount() && !IsMounted)
                        ai->TellPlayerNoFacing(requester, "Mount in bg. No attackers or far from target and not in combat.");

                    return Mount(requester);
                }
            }
        }
    }

    //Unmounted when able to attack a target the bot is actually fighting or
    // pulling - not for a dps pick the travelling engine merely holds. A
    // masterless bot riding past a nearby hostile (dps target set, nobody
    // fighting anybody) kept dismounting every tick and re-mounting on the
    // next one (issue #1097: same-spot mount rows for 10+ min). The donor
    // (mod-playerbots) only dismounts within reach while in combat with
    // attackers or for an engaged enemy/dps pick.
    if (canAttackTarget && fightTarget)
    {
        bool const targetFightsBot = fightTarget->GetVictim() == bot ||
            fightTarget->GetThreatManager().getThreat(bot) > 0.0f;
        ObjectGuid const orderedAttack = AI_VALUE(ObjectGuid, "attack target");
        ObjectGuid const orderedExplicit = AI_VALUE(ObjectGuid, "explicit attack target");
        Unit* const orderedPull = AI_VALUE(Unit*, "pull target");
        bool const botOrderedToAttack = (!orderedAttack.IsEmpty() && orderedAttack == fightTarget->getObjectGuid()) ||
            (!orderedExplicit.IsEmpty() && orderedExplicit == fightTarget->getObjectGuid()) ||
            (orderedPull && orderedPull == fightTarget);
        if (!ai::CombatDismountAllowed(bot->IsInCombat(), targetFightsBot, botOrderedToAttack))
            canAttackTarget = false;
    }
    if (canAttackTarget)
    {
        if (DebugMount() && IsMounted)
            ai->TellPlayerNoFacing(requester, "Unmount. Able to attack target.");
        return UnMount();
    }

    //No more logic needed in bg.
    if (bot->InBattleGround())
        return false;

    //Chase to current target.
    if (!canAttackTarget && (farFromTarget || shouldChaseTarget))
    {
        if (DebugMount() && !IsMounted)
            ai->TellPlayerNoFacing(requester, "Mount. Unable to attack target and target is far or chaseable.");

        return Mount(requester);
    }

    //Following master and close to master that is unmounted.
    if ((ai->HasStrategy("follow", BotState::BOT_STATE_NON_COMBAT) ||
        ai->HasStrategy("wander", BotState::BOT_STATE_NON_COMBAT)) &&
        groupMaster && groupMaster != bot &&
        !farFromMaster && !IsLeaderMounted)
    {
        if (DebugMount() && IsMounted)
            ai->TellPlayerNoFacing(requester, "Unmount. Near umounted group master.");

        return UnMount();
    }

    //Near guard position
    if (ai->HasStrategy("guard", ai->GetState()))
    {
        PositionMap& posMap = AI_VALUE(PositionMap&, "position");
        PositionEntry guardPosition = posMap["guard"];

        float distance = AI_VALUE2(float, "distance", "position_guard");

        if (guardPosition.isSet() && distance < ai->GetRange("follow"))
        {
            if (DebugMount() && IsMounted)
                ai->TellPlayerNoFacing(requester, "Unmount. Near umounted guard position.");

            return UnMount();
        }
    }

    //Near stay position
    if (ai->HasStrategy("stay", ai->GetState()))
    {
        PositionMap& posMap = AI_VALUE(PositionMap&, "position");
        PositionEntry stayPosition = posMap["stay"];

        float distance = AI_VALUE2(float, "distance", "position_stay");

        if (stayPosition.isSet() && distance < ai->GetRange("follow"))
        {
            if (DebugMount() && IsMounted)
                ai->TellPlayerNoFacing(requester, "Unmount. Near stay location.");

            return UnMount();
        }
    }

    // At a herb/ore node: the gather cast needs the bot on foot, and a gather trip
    // can stop a few yards short of the node while its status still reads
    // TRAVEL, so the "working" rule below never dismounted it (live 2026-10-09:
    // bots mounted 3-14 yd from their node until the 5-min move-stuck reset).
    // No mount rule below may fire here either: "rpg target far away" re-mounted
    // a bot standing at its node every tick (issue #1097).
    {
        TravelTarget* gatherTarget = AI_VALUE(TravelTarget*, "travel target");
        if (gatherTarget && dynamic_cast<GatherTravelDestination*>(gatherTarget->GetDestination()) &&
            AI_VALUE2(float, "distance", "travel target") < 20.0f)
            return IsMounted ? UnMount() : false;
    }

    //Doing stuff nearby.
    if (AI_VALUE(bool, "travel target working"))
    {
        if (DebugMount() && IsMounted)
            ai->TellPlayerNoFacing(requester, "Unmount. Near travel target.");

        return UnMount();
    }

    //Rping nearby.
    if (AI_VALUE(GuidPosition, "rpg target") && sServerFacade.IsDistanceLessThan(AI_VALUE2(float, "distance", "rpg target"), sPlayerbotAIConfig.farDistance))
    {
        if (DebugMount() && IsMounted)
            ai->TellPlayerNoFacing(requester, "Unmount. Near rpg target.");

        return UnMount();
    }

    if ((ai->HasStrategy("follow", BotState::BOT_STATE_NON_COMBAT) ||
        ai->HasStrategy("wander", BotState::BOT_STATE_NON_COMBAT)) &&
        groupMaster && groupMaster != bot)
    {
        //Mounting with master.
        if (IsLeaderMounted && !hasAttackers)
        {
            if (DebugMount() && !IsMounted)
                ai->TellPlayerNoFacing(requester, "Mount. Group master mounted and no attackers.");

            return Mount(requester);
        }

        //Mounting to move to master.
        if (farFromMaster && !bot->IsInCombat())
        {
            if (DebugMount() && !IsMounted)
                ai->TellPlayerNoFacing(requester, "Mount. Far from group master and not in combat.");

            return Mount(requester);
        }
    }

    if (!ai->IsStateActive(BotState::BOT_STATE_COMBAT) && !hasEnemy)
    {
        //Mounting to travel: only when the remaining trip is long enough
        // for the cast to pay off (see MountBreakEvenDistance), and only while
        // the bot is already walking to the target (or already mounted). A 3 s
        // mount cast consumes the whole tick - it always beats "move to travel
        // target" on relevance ties - so a standing bot whose cast never sticks
        // re-casts instead of walking: 63 same-spot repeat groups live
        // (Oct 2026, e.g. a shaman casting every ~31 s for 14 min with zero
        // displacement). Walking first means a failed cast degrades to run-speed
        // travel instead of a standstill, and a wedged walk counts toward the
        // travel move-failure drop instead of being starved by re-casts.
        if (AI_VALUE(bool, "travel target traveling") && AI_VALUE(bool, "can move around") &&
            AI_VALUE2(float, "distance", "travel target") > MountBreakEvenDistance() &&
            (bot->IsMounted() || sServerFacade.isMoving(bot)))
        {
            if (DebugMount() && !IsMounted)
                ai->TellPlayerNoFacing(requester, "Mount. Traveling some place.");

            return Mount(requester, true);
        }
        else if (!hasAttackers)
        {
            //Mounting to move to rpg target.
            if (AI_VALUE(GuidPosition, "rpg target") && sServerFacade.IsDistanceGreaterThan(AI_VALUE2(float, "distance", "rpg target"), std::max(sPlayerbotAIConfig.sightDistance, MountBreakEvenDistance())))
            {
                if (DebugMount() && !IsMounted)
                    ai->TellPlayerNoFacing(requester, "Mount. Rpg target far away.");

                return Mount(requester, true);
            }

            //Mounting in safe place: only for bots with a real-player master
            // (pre-mounted so they can follow when the party moves). Random
            // masterless bots never coin-flip a mount here: a 3 s cast for a
            // speculative hop is pure loss.
            if (ai->HasRealPlayerMaster() && !ai->HasStrategy("guard", ai->GetState()) && !ai->HasStrategy("stay", ai->GetState()) && !AI_VALUE(std::list<ObjectGuid>, "possible rpg targets").empty() && SafeMountRoll())
            {
                if (DebugMount() && !IsMounted)
                    ai->TellPlayerNoFacing(requester, "Mount. Near rpg targets.");

                return Mount(requester, true);
            }
        }

        //Far from guard position
        if (ai->HasStrategy("guard", ai->GetState()))
        {
            PositionMap& posMap = AI_VALUE(PositionMap&, "position");
            PositionEntry guardPosition = posMap["guard"];

            float distance = AI_VALUE2(float, "distance", "position_guard");

            if (guardPosition.isSet() && distance > 40.0f)
            {
                if (DebugMount() && !IsMounted)
                    ai->TellPlayerNoFacing(requester, "Mount. Move to guard.");

                return Mount(requester);
            }
        }

        //Far from stay position
        if (ai->HasStrategy("stay", ai->GetState()))
        {
            PositionMap& posMap = AI_VALUE(PositionMap&, "position");
            PositionEntry guardPosition = posMap["stay"];

            float distance = AI_VALUE2(float, "distance", "position_stay");

            if (guardPosition.isSet() && distance > 40.0f)
            {
                if (DebugMount() && !IsMounted)
                    ai->TellPlayerNoFacing(requester, "Mount. Move to stay.");

                return Mount(requester);
            }
        }
    }

    return false;
}

bool CheckMountStateAction::isUseful()
{
    if (bot->IsDead())
        return false;

    if (!bot->IsInWorld())
        return false;

    bool isOutdoor = bot->GetMap()->GetTerrain()->IsOutdoors(bot->getPositionX(), bot->getPositionY(), bot->getPositionZ());
    if (!isOutdoor)
        return false;

    if (bot->IsTaxiFlying())
        return false;

    if (bot->GetClass() == CLASS_ROGUE && bot->InBattleGround() && (ai->HasAura("stealth", bot) || ai->HasAura("sprint", bot)))
        return false;

    if (bot->GetClass() == CLASS_DRUID && bot->InBattleGround() && (ai->HasAura("prowl", bot) || ai->HasAura("dash", bot)))
        return false;


    if (!ai->HasStrategy("mount", BotState::BOT_STATE_NON_COMBAT) && !bot->IsMounted())
        return false;

    if (!bot->IsMounted() && bot->IsInWater())
        return false;

    // Do not use with BG Flags, except forms like "Travel Form" and "Ghost Wolf"
    if (bot->HasAura(23333) || bot->HasAura(23335))
{
    if (!bot->HasSpell(783) && !bot->HasSpell(2645))
        return false;
}


    // Only mount if BG starts in less than 30 sec
    if (bot->InBattleGround())
    {
        BattleGround* bg = bot->GetBattleGround();
        if (bg && bg->GetStatus() == STATUS_WAIT_JOIN)
        {
            if (bg->GetStartDelayTime() > BG_START_DELAY_30S)
                return false;
        }
    }

    MapEntry const* mapEntry = sMapStorage.LookupEntry<MapEntry>(bot->GetMapId());
    if ((!mapEntry || !mapEntry->IsMountAllowed()) && bot->GetMapId() != 531)
        return false;

    if (AI_VALUE(std::vector<MountValue>, "mount list").empty())
        return false;

    // Useful only when the decision would change something. Execute returns
    // false whenever the bot is already in the wanted state (mounted at its
    // best speed on a trip, on foot where it would dismount), and every
    // trigger re-queues it each tick: a riding bot moves, which clears the
    // failure backoff, so those no-ops ran as failures every tick (live
    // 2026-10-12: 58 ACTION_LOOP anomalies from 47 pool bots in 50 min, the
    // sampled ones mounted at ~11-13 y/s on "travel target traveling").
    planOnly = true;
    safeMountRoll = -1;
    bool const wouldAct = Decide(GetMaster());
    planOnly = false;
    return wouldAct;
}

bool CheckMountStateAction::SafeMountRoll()
{
    if (planOnly || safeMountRoll < 0)
        safeMountRoll = urand(0, 100) > 50 ? 1 : 0;
    return safeMountRoll == 1;
}

bool CheckMountStateAction::CanMountInBg() const
{
    //Do not mount with or near flag.
    if (bot->GetBattleGroundTypeId() == BattleGroundTypeId::BATTLEGROUND_WS)
    {
        BattleGroundWS* bg = (BattleGroundWS*)ai->GetBot()->GetBattleGround();

        if (bot->HasAura(23333) || bot->HasAura(23335))
        {
            return false;
        }
        //check near A Flag
        uint32 lowguid = 90000;
        uint32 id = 179830;
        if (!bg)
            return false;
        GameObject* AllianceflagStand = bg->GetBgMap()->GetGameObject(ObjectGuid(HIGHGUID_GAMEOBJECT, id, lowguid));

        if (bot->IsWithinDistInMap(AllianceflagStand, 3.0f))
            return false;

        //check near H Flag
        lowguid = 90001;
        id = 179831;
        GameObject* HordeflagStand = bg->GetBgMap()->GetGameObject(ObjectGuid(HIGHGUID_GAMEOBJECT, id, lowguid));

        if (bot->IsWithinDistInMap(HordeflagStand, 3.0f))
            return false;
    }
    return true;
}

float CheckMountStateAction::GetAttackDistance() const
{
    switch (bot->GetClass())
    {
    case CLASS_WARRIOR:
    case CLASS_PALADIN:
        return 10.0f;
    case CLASS_ROGUE:
        return 50.0f;
    }
    /*if (enemy)
    attack_distance /= 2;*/

    if (ai->IsHeal(bot) || ai->IsRanged(bot))
        return 40.0f;

    return 35.0f;
}

float CheckMountStateAction::MountBreakEvenDistance() const
{
    // 0 disables the threshold (mount for any travel/RPG trip).
    if (sPlayerbotAIConfig.mountBreakEvenFactor <= 0.0f)
        return 0.0f;
    BestMount const best = BestMountHere(bot, ai, AI_VALUE(std::vector<MountValue>, "mount list"));
    return best.speed ? BreakEvenYd(bot, best) : FLT_MAX;
}

TortoiseBots::TownVisit::FootFacts ai::ReadFootFacts(PlayerbotAI* ai)
{
    TortoiseBots::TownVisit::FootFacts facts;
    Player* const bot = ai ? ai->GetBot() : nullptr;
    AiObjectContext* const context = ai ? ai->GetAiObjectContext() : nullptr;
    if (!bot || !context)
        return facts;

    facts.form = bot->HasAura(783) || bot->HasAura(2645);
    BestMount const best = BestMountHere(bot, ai, context->GetValue<std::vector<MountValue>>("mount list")->LazyGet());
    facts.canMount = best.speed != 0;
    if (best.speed && sPlayerbotAIConfig.mountBreakEvenFactor > 0.0f)
        facts.breakEvenYd = BreakEvenYd(bot, best);

    facts.enemy = ai->IsStateActive(BotState::BOT_STATE_COMBAT) || HoldsFresh<bool>(context, "has attackers") ||
        HoldsFresh<bool>(context, "has enemy player targets") || HoldsFresh<Unit*>(context, "dps target");
    facts.barred = !ai->HasStrategy("mount", BotState::BOT_STATE_NON_COMBAT) || bot->IsInWater();

    // No group: the bot's own travel target is the "leader travel target" the rule asks.
    if (TravelTarget* const goal = context->GetValue<TravelTarget*>("travel target")->LazyGet())
    {
        TravelStatus const status = goal->GetStatus();
        facts.working = status == TravelStatus::TRAVEL_STATUS_WORK;
        facts.hasGoal = status == TravelStatus::TRAVEL_STATUS_READY || status == TravelStatus::TRAVEL_STATUS_TRAVEL;
        if (facts.hasGoal)
            facts.goalYd = goal->Distance(bot);
        facts.goalHeld = SaysNoFresh(context, "can move around");
    }
    if (GuidPosition const rpg = context->GetValue<GuidPosition>("rpg target")->LazyGet())
    {
        facts.hasRpg = true;
        facts.rpgYd = rpg.distance(bot);
    }
    facts.rpgNearYd = sPlayerbotAIConfig.farDistance;
    facts.rpgRideYd = sPlayerbotAIConfig.sightDistance;
    return facts;
}

bool CheckMountStateAction::Mount(Player* requester, bool limitSpeedToGroup)
{
    uint32 currentSpeed = AI_VALUE2(uint32, "current mount speed", "self target");

    uint32 maxSpeed = 9999;

    if (limitSpeedToGroup && bot->GetGroup() && ai->IsGroupLeader())
    {
        for (Player* member : LiveGroupMembers(bot->GetGroup()))
        {
            if (member == bot)
                continue;

            if (!ai->IsSafe(member))
                continue;

            if (!PlayerbotAIStorage::Instance().GetAI(member))
                continue;

            if (!member->IsAlive())
                continue;

            PlayerbotAI* memberAi = PlayerbotAIStorage::Instance().GetAI(member);
            if (!memberAi)
                continue;

            if (!(memberAi->HasStrategy("follow", BotState::BOT_STATE_NON_COMBAT) ||
                memberAi->HasStrategy("wander", BotState::BOT_STATE_NON_COMBAT)))
                continue;

            if (WorldPosition(bot).distance(member) > sPlayerbotAIConfig.reactDistance * 5)
                continue;

            if (auto* speedValue = memberAi->GetAiObjectContext()->GetValue<uint32>(
                    "max mount speed"))
                maxSpeed = std::min(maxSpeed, speedValue->Get());
        }
    }

    // LowLevelMountShare: a bot of 18 to 39 learns its listed mount the first time it is about to mount, so bots that
    // existed before the setting get theirs too. Learning runs script hooks, so in a parallel phase the bot asks for
    // a serial turn and mounts then.
    uint32 const ownLowLevelSpell = MountValue::GetLowLevelMountSpell(bot);
    if (ownLowLevelSpell && !planOnly && !currentSpeed && !bot->HasSpell(ownLowLevelSpell))
    {
        if (TortoiseBots::T4::InParallelBotPhase())
        {
            TortoiseBots::T4::RequestSerialTurn(bot->GetGUIDLow(), "low level mount");
            return false;
        }
        bot->LearnSpell(ownLowLevelSpell, false);
        RESET_AI_VALUE(std::vector<MountValue>, "mount list");
        TB_LOG_BASIC("TortoiseBots: LOWLEVELMOUNT learning bot=%s level=%u item=%u spell=%u %s", bot->GetName(),
            uint32(bot->GetLevel()), MountValue::GetMountItem(ownLowLevelSpell), ownLowLevelSpell,
            bot->HasSpell(ownLowLevelSpell) ? "result=learned" : "result=failed");
    }

    std::vector<MountValue> mountList = AI_VALUE(std::vector<MountValue>, "mount list");

    // One SKILL_RIDING lookup per mount attempt; the sort must not probe
    // the skill map on every comparison.
    uint32 riderSpeed = MountValue::GetRiderMountSpeed(bot);
    Player* sortBot = bot;
    // Stable per-bot choice at equal speed: no reshuffle (issue #1097:
    // Warhorse vs Stag alternation was pure shuffle noise), and ties break
    // by a hash of bot guid + spell id - one bot always rides the same
    // mount while bots differ from each other (a global spell-id order
    // would put every bot on the same mount). std::sort is not stable, so
    // the tie-break is explicit and deterministic.
    uint32 const sortGuid = bot->GetGUIDLow();
    std::sort(mountList.begin(), mountList.end(), [sortBot, riderSpeed, sortGuid, ownLowLevelSpell](MountValue const& i, MountValue const& j)
        {
            uint32 const si = i.GetSpeedFor(sortBot, riderSpeed);
            uint32 const sj = j.GetSpeedFor(sortBot, riderSpeed);
            if (si != sj)
                return si > sj;
            int const pi = MountPreference(sortBot, ownLowLevelSpell, i);
            int const pj = MountPreference(sortBot, ownLowLevelSpell, j);
            if (pi != pj)
                return pi > pj;
            return ai::StableMountTieBreak(sortGuid, i.GetSpellId()) < ai::StableMountTieBreak(sortGuid, j.GetSpellId());
        });
    for (auto& mount : mountList)
    {
        uint32 mountSpeed = mount.GetSpeedFor(bot, riderSpeed);
        if (mountSpeed > maxSpeed)
            continue;

        if (currentSpeed > maxSpeed)
        {
            if (DebugMount())
                ai->TellPlayerNoFacing(requester, "Mounted, unmount to mount slower next time.");
            return UnMount();
        }

        if (DebugMount())
            ai->TellPlayerNoFacing(requester, "Try to mount with " + chat->formatSpell(mount.GetSpellId()));

        if (currentSpeed >= mountSpeed)
        {
            if (DebugMount())
                ai->TellPlayerNoFacing(requester, "Speed not faster than current.");

            return false;
        }

        if (currentSpeed) //Already mounted
        {
            if (DebugMount())
                ai->TellPlayerNoFacing(requester, "Mounted, unmount to mount faster next time.");
            return UnMount();
        }

        // Usability first, so an unusable mount neither cancels a form nor
        // stops the bot, and planOnly can answer without side effects.
        if (!mount.IsValidLocation(bot))
        {
            if (DebugMount())
                ai->TellPlayerNoFacing(requester, "Bot can not use this mount here.", PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, true, false);
            continue;
        }

        if (mount.IsItem() && !FindItemByEntryCompat(bot, mount.GetItemProto()->ItemId))
        {
            if (DebugMount())
                ai->TellPlayerNoFacing(requester, "Bot does not have this mount.", PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, true, false);
            continue;
        }

        if (!mount.IsItem() && !ai->HasSpell(mount.GetSpellId()))
        {
            if (DebugMount())
                ai->TellPlayerNoFacing(requester, "Bot does not have this mount spell.", PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, true, false);
            continue;
        }

        if (planOnly)
            return true;

        ai->RemoveShapeshift();

        bool wasMoving = sServerFacade.isMoving(bot);

        if (wasMoving)
        {
            ai->StopMoving();
        }
        // A standing bot keeps its follow generator, and with it the on-foot
        // follow offset, through the mount cast. Drop it so "update follow"
        // re-issues the follow with the mounted spacing.
        else if (bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == FOLLOW_MOTION_TYPE)
        {
            ai->StopMoving();
        }

        bool didMount = false;

        if (mount.IsItem())
        {
            if (UseItem(requester, mount.GetItemProto()->ItemId))
            {
                SetDuration(3000U); // 3s
                didMount = true;
            }
            else
            {
                if (DebugMount())
                    ai->TellPlayerNoFacing(requester, "Mounting failed.", PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, true, false);
            }
        }
        else
        {
            uint32 castDuration;
            if (ai->CastSpell(mount.GetSpellId(), bot, nullptr, true, &castDuration))
            {
                sPlayerbotAIConfig.logEvent(ai, "CheckMountStateAction", sServerFacade.LookupSpellInfo(mount.GetSpellId())->SpellName[0], std::to_string(mountSpeed));
                SetDuration(castDuration);
                didMount = true;
            }
            else
            {
                if (DebugMount())
                    ai->TellPlayerNoFacing(requester, "Mounting spell failed.", PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, true, false);
            }
        }

        if (didMount)
        {
            // Which mounts players really see, by bot level (travel forms too, spell 783 and 2645). Near = within
            // sight of a real player or a test anchor.
            if (MountValue::LogsMounting(bot) && ai->HasPlayerNearby(0.0f))
                TB_LOG_BASIC("TortoiseBots: LOWLEVELMOUNT mounting bot=%s guid=%u level=%u spell=%u item=%u listed=%u",
                    bot->GetName(), bot->GetGUIDLow(), uint32(bot->GetLevel()), mount.GetSpellId(), mount.GetItemId(),
                    uint32(ownLowLevelSpell && mount.GetSpellId() == ownLowLevelSpell));
            if (wasMoving)
            {
                ai->HandleCommand(CHAT_MSG_WHISPER, "queue do check mount state", *bot);
                ai->TellDebug(requester, "was moving trying to mount again.", "debug mount");
            }

            if (DebugMount())
                ai->TellPlayerNoFacing(requester, "Mounting.");

            return didMount;
        }
    }

    return false;
}

bool CheckMountStateAction::UnMount() const
{
    if (!AI_VALUE2(uint32, "current mount speed", "self target"))
        return false;

    if (bot->IsFlying() && (bot->GetPositionZ() - ai::InstanceReads::Height(WorldPosition(bot), bot)) > 10.0f)
    {
        return false;
    }

    if (planOnly)
        return true;

    if (bot->IsMounted())
    {
        ai->Unmount();

        // Back to the on-foot follow offset (see Mount()).
        if (bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == FOLLOW_MOTION_TYPE)
            ai->StopMoving();
    }

    ai->RemoveShapeshift();

    return true;
}
