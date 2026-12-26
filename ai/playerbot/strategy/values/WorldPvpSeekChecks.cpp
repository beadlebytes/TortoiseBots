
#include "playerbot/playerbot.h"
#include "playerbot/ServerFacade.h"
#include "../../../runtime/OpenGroupQuery.h"
#include "../../../runtime/PlayerbotAIStorage.h"
#include "WorldPvpSeekChecks.h"
#include "EnemyPlayerValue.h"
#include "PossibleTargetsValue.h"
#include "../../../runtime/WorldPvpPolicy.h"
#include "../../../runtime/policy/pvp/WorldPvpFightPolicy.h"
#include "host/ModuleLog.h"

using namespace ai;

static bool IsChallengeModeTarget(Player* target)
{
    return target->HasChallenge(CHALLENGE_SLOW_AND_STEADY) || target->HasChallenge(CHALLENGE_EXHAUSTION_MODE) ||
        target->HasChallenge(CHALLENGE_HARDCORE) || target->HasChallenge(CHALLENGE_VAGRANT_MODE) ||
        target->HasChallenge(CHALLENGE_BOARING_MODE) || target->HasChallenge(CHALLENGE_CRAFTMASTER) ||
        target->HasChallenge(CHALLENGE_LUNATIC) || target->HasChallenge(CHALLENGE_BREWMASTER) ||
        target->HasChallenge(CHALLENGE_HEROIC);
}

// Near a spirit healer of either faction. A fight started there turned into
// an endless revive-and-kill loop (Raven Hill Cemetery), and bots kept
// fighting just past 40 yd as they walked away from it.
static bool NearGraveyard(Player* player)
{
    for (Team team : { ALLIANCE, HORDE })
    {
        WorldSafeLocsEntry const* grave = sObjectMgr.GetClosestGraveYard(
            player->GetPositionX(), player->GetPositionY(), player->GetPositionZ(), player->GetMapId(), team);
        if (grave && grave->map_id == player->GetMapId() && player->GetDistance2d(grave->x, grave->y) < 80.0f)
            return true;
    }
    return false;
}

static bool NearNeutralGuard(Player* player, uint32 yd)
{
    return WorldPosition(player).IsNearNeutralGuardPost(float(yd));
}

bool WorldPvpSeekChecks::IsSeeking(PlayerbotAI* ai, Player* bot)
{
    if (!ai || !bot)
        return false;
    if (!sPlayerbotAIConfig.worldPvpSeek)
        return false;
    if (bot->InBattleGround())
        return false;
    return ai->HasStrategy("world pvp", BotState::BOT_STATE_NON_COMBAT) ||
        ai->HasStrategy("world pvp", BotState::BOT_STATE_COMBAT);
}

// The target (or its pet) is fighting the bot or its pet. A caster is nobody's
// melee attacker, so the last damage counts too.
static bool FightsBot(PlayerbotAI* ai, Player* bot, Player* target, uint32 nowMs)
{
    static constexpr uint32 kLastHitMs = 10 * IN_MILLISECONDS;
    Pet* const botPet = bot->GetPet();
    auto const attacks = [&](Unit* unit)
    {
        Unit* const victim = unit->GetVictim();
        return (victim && (victim == bot || victim == botPet)) ||
            ai->DamagedLatelyBy(unit->GetObjectGuid().GetRawValue(), nowMs, kLastHitMs);
    };
    if (attacks(target))
        return true;
    // Not target->GetPet(): that one clears the other player's pet when it is missing.
    ObjectGuid const petGuid = target->GetPetGuid();
    Map* const map = petGuid.IsEmpty() ? nullptr : bot->FindMap();
    Pet* const targetPet = map ? map->GetPet(petGuid) : nullptr;
    return targetPet && attacks(targetPet);
}

// AiPlayerbot.WorldPvpOdds*: one roll per meeting, asked after every other check.
static bool AskMeeting(PlayerbotAI* ai, Player* bot, Player* target, uint32 nowMs, uint32 keepSec, bool assist)
{
    TortoiseBots::WorldPvpOddsConfig const& conf = TortoiseBots::WorldPvpOdds();
    std::int32_t const gap = std::int32_t(target->GetLevel()) - std::int32_t(bot->GetLevel());
    // A duel is no meeting: "attack duel opponent" fights it. A yes here would start a chase that goes on after the duel.
    if (bot->m_duel && bot->m_duel->opponent == target->GetObjectGuid())
        return false;
    // Fighting back is no choice to start a fight: no roll, and no answer kept. The chase it starts can leave a yes behind.
    if (gap < TortoiseBots::kWorldPvpNeverAbove && FightsBot(ai, bot, target, nowMs))
        return true;

    std::uint32_t const odds = TortoiseBots::WorldPvpCurveOdds(gap, std::max(0, conf.sameLevel.load()),
        conf.perLevel.load(), conf.floor.load());
    uint32 const targetLow = target->GetGUIDLow();
    // Only a chase within its time: the marks of one that just stopped stay until the bot looks at an enemy player again.
    bool const chasing = ai->worldPvpPursuitGuidLow_ == targetLow &&
        TortoiseBots::WorldPvpPursuitHolds(ai->worldPvpPursuitStartMs_, nowMs, true);
    TortoiseBots::WorldPvpAnswer const answer = TortoiseBots::WorldPvpAskMeeting(ai->worldPvpGapDecisions_,
        PlayerbotAI::kWorldPvpGapDecisions, targetLow, nowMs / 1000, keepSec, gap, odds, chasing,
        [] { return urand(0, 99); });

    TortoiseBots::WorldPvpMinute& counts = TortoiseBots::WorldPvpCounts();
    if (answer.dropped)
        ++counts.dropped;
    if (answer.rolled)
    {
        ++counts.rolls;
        if (answer.accept)
            ++counts.yes;
        TB_LOG_BASIC("TortoiseBots: pvp roll bot=%s botLevel=%u target=%s targetLevel=%u real=%d gap=%d odds=%u yes=%d why=%s",
            bot->GetName(), bot->GetLevel(), target->GetName(), target->GetLevel(),
            PlayerbotAIStorage::Instance().GetAI(target) ? 0 : 1, gap, odds, answer.accept ? 1 : 0, assist ? "assist" : "own");
    }
    return answer.accept;
}

bool WorldPvpSeekChecks::IsSeekTarget(PlayerbotAI* ai, Player* bot, Player* target, bool assist)
{
    if (!ai || !bot || !target || target == bot)
        return false;
    if (bot->InBattleGround())
        return false;
    if (!sPlayerbotAIConfig.worldPvpSeek)
        return false;
    if (sPlayerbotAIConfig.worldPvpSeek < 2 && PlayerbotAIStorage::Instance().GetAI(target))
        return false;

    // One answer per meeting: seeing the target keeps the answer, also while a check below refuses it.
    bool const oncePerMeeting = TortoiseBots::WorldPvpOdds().sameLevel.load() >= 0;
    uint32 const keepSec = uint32(TortoiseBots::WorldPvpOdds().keepMinutes.load()) * MINUTE;
    if (oncePerMeeting && target->IsInWorld() && target->GetMapId() == bot->GetMapId())
        TortoiseBots::WorldPvpMeetingSeen(ai->worldPvpGapDecisions_, PlayerbotAI::kWorldPvpGapDecisions,
            target->GetGUIDLow(), WorldTimer::getMSTime() / 1000, keepSec);

    if (!target->IsPvP())
        return false;
    if (target->IsGameMaster() && !target->IsGMVisible())
        return false;
    if (IsChallengeModeTarget(target))
        return false;
    if (sPlayerbotAIConfig.IsInPvpProhibitedZone(sServerFacade.GetAreaId(target)))
        return false;
    if (!target->IsInWorld() || target->IsBeingTeleported() || !target->IsAlive())
        return false;
    if (target->GetMapId() != bot->GetMapId())
        return false;

    uint32 const nowMs = WorldTimer::getMSTime();
    // In an open-world group or at an event it only fights back: it stays with the others.
    if (TortoiseBots::InOpenGroup(bot->GetGUIDLow()) && !FightsBot(ai, bot, target, nowMs))
        return false;
    uint32 const targetLow = target->GetGUIDLow();
    if (ai->worldPvpIgnoreGuidLow_ == targetLow &&
        TortoiseBots::WorldPvpIgnoreFresh(ai->worldPvpIgnoreStartMs_, nowMs))
        return false;

    float const aggroDistance = bot->GetHealth() > target->GetHealth() ?
        EnemyPlayerValue::GetMaxAttackDistance(bot) : 20.0f;
    if (!bot->IsWithinDist(target, aggroDistance))
        return false;
    if (fabs(bot->GetPositionZ() - target->GetPositionZ()) >= 30.0f)
        return false;
    if (NearGraveyard(bot) || NearGraveyard(target))
        return false;
    // AiPlayerbot.PvpKeepFromGuardsYd: a neutral town's guards kill whoever fights near them.
    uint32 const guardsYd = TortoiseBots::PvpKeepFromGuardsYd().load(std::memory_order_relaxed);
    if (TortoiseBots::PvpTooNearGuards(guardsYd, [&] { return NearNeutralGuard(bot, guardsYd); },
        [&] { return NearNeutralGuard(target, guardsYd); }, [&] { return FightsBot(ai, bot, target, nowMs); }))
    {
        ++TortoiseBots::PvpStartsCounts().guardsNear;
        return false;
    }
    if (!bot->IsWithinLOSInMap(target, true))
        return false;

    if (oncePerMeeting)
        return AskMeeting(ai, bot, target, nowMs, keepSec, assist);

    std::int32_t const gap = std::int32_t(target->GetLevel()) - std::int32_t(bot->GetLevel());
    std::uint32_t const odds = TortoiseBots::WorldPvpLevelGapOdds(gap);
    if (odds == 0)
        return false;
    if (odds >= 100)
        return true;

    uint32 const nowSec = nowMs / 1000;
    bool known = false;
    if (ai->WorldPvpGapAccepted(targetLow, nowSec, known))
        return true;
    if (known)
        return false;
    if (ai->worldPvpPursuitGuidLow_ == targetLow && ai->worldPvpPursuitStartMs_)
    {
        ai->WorldPvpNoteGapDecision(targetLow, nowSec, true);
        return true;
    }
    bool const accept = urand(0, 99) < odds;
    ai->WorldPvpNoteGapDecision(targetLow, nowSec, accept);
    return accept;
}

bool WorldPvpSeekChecks::Fights(PlayerbotAI* ai, Player* bot, Player* target)
{
    return ai && bot && target && FightsBot(ai, bot, target, WorldTimer::getMSTime());
}

void WorldPvpSeekChecks::CountStart(PlayerbotAI* ai, Player* bot, Player* target)
{
    if (!ai || !bot || !target || target->GetMapId() != bot->GetMapId())
        return;
    bool const attacked = Fights(ai, bot, target);
    uint32 const guardsYd = TortoiseBots::PvpGuardsCountYd(TortoiseBots::PvpKeepFromGuardsYd().load(std::memory_order_relaxed));
    TortoiseBots::PvpStartsNoteHunter(TortoiseBots::PvpStartsCounts(), attacked,
        !attacked && (NearGraveyard(bot) || NearGraveyard(target)),
        !attacked && (NearNeutralGuard(bot, guardsYd) || NearNeutralGuard(target, guardsYd)));
}

Unit* WorldPvpSeekChecks::FindAssistTarget(PlayerbotAI* ai, Player* bot)
{
    if (!IsSeeking(ai, bot))
        return nullptr;

    std::list<ObjectGuid> candidates = ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid>>("nearest friendly players")->Get();
    for (ObjectGuid const& guid : candidates)
    {
        Unit* unit = ai->GetUnit(guid);
        Player* victim = dynamic_cast<Player*>(unit);
        if (!victim || victim == bot)
            continue;
        if (!sServerFacade.IsFriendlyTo(victim, bot))
            continue;
        if (!bot->IsWithinDist(victim, 30.0f))
            continue;

        if (Unit* victimTarget = victim->GetVictim())
        {
            if (Player* enemy = dynamic_cast<Player*>(victimTarget))
            {
                if (!sServerFacade.IsFriendlyTo(enemy, bot) &&
                    EnemyPlayersValue::IsValid(enemy, bot) && IsSeekTarget(ai, bot, enemy, true))
                    return enemy;
            }
        }
        for (Unit* attacker : victim->GetAttackers())
        {
            Player* enemy = dynamic_cast<Player*>(attacker);
            if (!enemy)
                continue;
            if (sServerFacade.IsFriendlyTo(enemy, bot))
                continue;
            if (EnemyPlayersValue::IsValid(enemy, bot) && IsSeekTarget(ai, bot, enemy, true))
                return enemy;
        }
    }

    return nullptr;
}
